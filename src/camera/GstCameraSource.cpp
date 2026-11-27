/**
 * @file GstCameraSource.cpp
 * @brief 基于 GStreamer 的摄像头采集实现
 *
 * 阅读提示：整个文件就三件事——拼管道、打开、循环读帧。
 * 最值得看的是 run() 里"cv::Mat -> QImage"的转换和深拷贝，这是很多初学者的坑。
 */

#include "camera/GstCameraSource.h"

#include <QDebug>
#include <QFileInfo>

#include <algorithm>
#include <vector>

#include <opencv2/imgproc.hpp>
#include <opencv2/videoio/registry.hpp>

#include "camera/FrameUtils.h"

namespace
{
constexpr int MAX_READ_FAILED_COUNT = 100;   ///< 连续读取失败上限（约 1 秒），超过就认为摄像头断开
constexpr int READ_RETRY_INTERVAL_MS = 10;   ///< 读取失败后睡 10 ms 再重试，避免空转吃满 CPU
}

/**
 * @brief 构造：只初始化 QThread，不打开设备
 */
GstCameraSource::GstCameraSource(QObject *parentPtr)
    : CameraSourceBase(parentPtr)
{
}

GstCameraSource::~GstCameraSource()
{
    // 必须先停线程再销毁 cv::VideoCapture，否则 run() 会访问已释放对象
    Stop();
    wait(3000);
}

/**
 * @brief 生成 GStreamer 管道
 *
 * 管道语法："元素 ! 能力(caps) ! 元素 ..."，数据从左流到右。
 * 末尾固定是 appsink，OpenCV 从中取帧：
 *   drop=true     队列满时丢旧帧，保证拿到的总是最新画面
 *   max-buffers=1 队列只留 1 帧
 *   sync=false    不按时间戳对齐显示时钟，降低延迟
 */
QString GstCameraSource::BuildPipeline(const CameraConfig &configRef)
{
    const QString overridePipeline = configRef.pipelineOverride.trimmed();
    if (!overridePipeline.isEmpty()) {
        return overridePipeline;
    }

    if (configRef.type.compare(QStringLiteral("usb"), Qt::CaseInsensitive) == 0) {
        // USB 摄像头：v4l2 取 MJPEG 压缩流 -> jpegdec 解码 -> 转 BGR
        return QStringLiteral(
                   "v4l2src device=/dev/video%1 ! "
                   "image/jpeg,width=%2,height=%3,framerate=%4/1 ! "
                   "jpegdec ! videoconvert ! video/x-raw,format=BGR ! "
                   "appsink drop=true max-buffers=1 sync=false")
            .arg(configRef.usbIndex)
            .arg(configRef.width)
            .arg(configRef.height)
            .arg(configRef.fps);
    }

    // CSI 摄像头（树莓派排线摄像头）：libcamera 输出 NV12 -> 转 BGR
    return QStringLiteral(
               "libcamerasrc ! "
               "video/x-raw,width=%1,height=%2,format=NV12,framerate=%3/1 ! "
               "videoconvert ! video/x-raw,format=BGR ! "
               "appsink drop=true max-buffers=1 sync=false")
        .arg(configRef.width)
        .arg(configRef.height)
        .arg(configRef.fps);
}

/**
 * @brief 打开摄像头
 *
 * 步骤：
 * 1) 若线程已在跑则直接返回失败（避免重复打开）；
 * 2) 自检 OpenCV 是否有 GStreamer 后端、USB 设备节点是否存在（只打日志，方便排查）；
 * 3) 用管道创建 VideoCapture；
 * 4) 成功则记下旋转角度、发"已打开"信号并启动线程。
 */
bool GstCameraSource::Open(const CameraConfig &configRef)
{
    if (isRunning()) {
        return false;
    }

    const QString pipeline = BuildPipeline(configRef);
    qInfo().noquote() << "GStreamer 管道:" << pipeline;

    // 启动自检：先确认 OpenCV 是否带 GStreamer 后端，避免把后端缺失误判为摄像头故障
    const std::vector<cv::VideoCaptureAPIs> streamBackends =
        cv::videoio_registry::getStreamBackends();
    const bool hasGstreamer =
        std::find(streamBackends.begin(), streamBackends.end(), cv::CAP_GSTREAMER) !=
        streamBackends.end();
    const QString usbDevice = QStringLiteral("/dev/video%1").arg(configRef.usbIndex);
    qInfo().noquote() << "自检: OpenCV GStreamer 后端 ="
                      << (hasGstreamer ? QStringLiteral("可用") : QStringLiteral("不可用"))
                      << "|" << usbDevice
                      << (QFileInfo::exists(usbDevice) ? QStringLiteral("存在")
                                                       : QStringLiteral("不存在"));

    m_capturePtr = std::make_unique<cv::VideoCapture>(pipeline.toStdString(), cv::CAP_GSTREAMER);
    if (!m_capturePtr->isOpened()) {
        m_capturePtr.reset();
        emit ErrorSignal(QStringLiteral(
            "摄像头打开失败。请检查：\n"
            "1) 是否安装了 gstreamer1.0-libcamera / gstreamer1.0-plugins-good；\n"
            "2) OpenCV 是否编译了 GStreamer 后端（cv::getBuildInformation() 中 GStreamer: YES）；\n"
            "3) 管道参数是否与摄像头支持的格式一致。"));
        return false;
    }

    m_isRunning = true;
    m_rotation = configRef.rotation;
    emit OpenedSignal(configRef.width, configRef.height);
    start();
    return true;
}

/**
 * @brief 采集循环（独立线程）
 *
 * 几个容易踩的点：
 * - read() 偶尔失败是正常的，连续失败才判定故障；
 * - 摄像头可能输出灰度/四通道，统一转成 BGR 三通道，后面所有模块按 3 通道处理；
 * - cv::Mat 的缓冲区会被下一次 read() 复用，转 QImage 时必须 copy() 深拷贝；
 * - 深拷贝之后再旋转，避免在 cv::Mat 的临时内存上操作。
 */
void GstCameraSource::run()
{
    cv::Mat frameRef;
    int failedCount = 0;

    while (m_isRunning) {
        if (!m_capturePtr || !m_capturePtr->read(frameRef) || frameRef.empty()) {
            ++failedCount;
            if (failedCount >= MAX_READ_FAILED_COUNT) {
                emit ErrorSignal(QStringLiteral("连续读取失败，摄像头可能已断开。"));
                break;
            }
            QThread::msleep(READ_RETRY_INTERVAL_MS);
            continue;
        }
        failedCount = 0;

        cv::Mat displayRef = frameRef;
        if (frameRef.type() == CV_8UC1) {
            cv::cvtColor(frameRef, displayRef, cv::COLOR_GRAY2BGR);
        } else if (frameRef.type() == CV_8UC4) {
            cv::cvtColor(frameRef, displayRef, cv::COLOR_BGRA2BGR);
        }

        // cv::Mat 缓冲区会被复用，必须深拷贝后再跨线程传递
        const QImage viewImage(displayRef.data, displayRef.cols, displayRef.rows,
                               static_cast<int>(displayRef.step), QImage::Format_BGR888);
        QImage ownedImage = viewImage.copy();
        ownedImage = RotateFrame(ownedImage, m_rotation);

        // 一份给推理线程（信箱），一份给 UI（信号）
        m_mailbox.Push(ownedImage);
        emit FrameReadySignal(ownedImage);
    }

    m_isRunning = false;
    if (m_capturePtr) {
        m_capturePtr->release();
    }
}
