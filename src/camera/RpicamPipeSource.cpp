/**
 * @file RpicamPipeSource.cpp
 * @brief rpicam-vid 管道采集实现
 *
 * 阅读提示：核心难点是"TCP 式字节流里怎么定位每一帧 JPEG"。
 * 找 FF D8（图像开始 SOI）和 FF D9（图像结束 EOI），中间那段就是一张完整图。
 */

#include "camera/RpicamPipeSource.h"

#include <QDebug>
#include <QProcess>
#include <QStandardPaths>

#include <vector>

#include <opencv2/imgcodecs.hpp>

#include "camera/FrameUtils.h"

namespace
{
constexpr int READ_TIMEOUT_MS = 100;          ///< 每次等待新数据的超时，用于让循环有机会检查停止标志
constexpr int PROCESS_STOP_TIMEOUT_MS = 1000; ///< 结束子进程时的等待上限
constexpr int MAX_BUFFER_BYTES = 8 * 1024 * 1024; ///< 缓冲上限：异常数据时防止内存无限增长
}

/**
 * @brief 构造：只初始化线程
 */
RpicamPipeSource::RpicamPipeSource(QObject *parentPtr)
    : CameraSourceBase(parentPtr)
{
}

RpicamPipeSource::~RpicamPipeSource()
{
    Stop();
    wait(3000);
}

/**
 * @brief 准备 rpicam-vid 命令行
 *
 * 参数含义：
 *   -t 0            一直录，不设时长上限
 *   -n              不显示预览窗口（无人值守设备没有桌面）
 *   --codec mjpeg   输出 MJPEG（每帧独立 JPEG，方便切帧）
 *   --width/--height/--framerate  采集规格
 *   --quality        JPEG 质量（对应配置 camera/mjpeg_quality）
 *   -o -            输出到标准输出，而不是文件
 *
 * 摄像头倒装（rotation=180）时直接让 rpicam-vid 出图前翻转：
 *   --hflip --vflip 二者同时存在等价于旋转 180°，由采集端完成，
 *   本类就不再对每一帧做软件旋转。90°/270° 没有等价的翻转组合，
 *   仍然交给 RotateFrame 处理。
 */
bool RpicamPipeSource::Open(const CameraConfig &configRef)
{
    if (isRunning()) {
        return false;
    }

    m_program = QStandardPaths::findExecutable(QStringLiteral("rpicam-vid"));
    if (m_program.isEmpty()) {
        m_program = QStandardPaths::findExecutable(QStringLiteral("libcamera-vid"));
    }
    if (m_program.isEmpty()) {
        emit ErrorSignal(QStringLiteral(
            "未找到 rpicam-vid / libcamera-vid，请确认 rpicam-apps 已安装。"));
        return false;
    }

    const int normalizedRotation = ((configRef.rotation % 360) + 360) % 360;

    m_arguments.clear();
    m_arguments << QStringLiteral("-t") << QStringLiteral("0")
                << QStringLiteral("-n")
                << QStringLiteral("--codec") << QStringLiteral("mjpeg")
                << QStringLiteral("--width") << QString::number(configRef.width)
                << QStringLiteral("--height") << QString::number(configRef.height)
                << QStringLiteral("--framerate") << QString::number(configRef.fps)
                << QStringLiteral("--quality") << QString::number(configRef.mjpegQuality);

    if (normalizedRotation == 180) {
        // 水平翻转 + 垂直翻转 = 旋转 180°，交给采集端做，避免逐帧软件旋转
        m_arguments << QStringLiteral("--hflip") << QStringLiteral("--vflip");
        m_rotation = 0;
    } else {
        m_rotation = normalizedRotation;
    }

    m_arguments << QStringLiteral("-o") << QStringLiteral("-");

    qInfo().noquote() << "rpicam 采集:" << m_program << m_arguments.join(QLatin1Char(' '));

    m_isRunning = true;
    emit OpenedSignal(configRef.width, configRef.height);
    start();
    return true;
}

/**
 * @brief 采集循环
 *
 * 子进程的 stdout/stderr 都是在"每 100 ms 检查一次"的节奏里读：
 * - stdout 是 MJPEG 数据，append 到 m_buffer 后交给 ProcessBuffer 切帧；
 * - stderr 是 rpicam 自己的日志，原样转写到本程序日志里（用 warning 级别）；
 * - 子进程意外退出且我们还在运行 -> 报采集错误；
 * - 缓冲超限 -> 直接清空，从下一个完整 JPEG 重新对齐。
 */
void RpicamPipeSource::run()
{
    QProcess processRef;
    processRef.setProgram(m_program);
    processRef.setArguments(m_arguments);

    processRef.start();
    if (!processRef.waitForStarted(3000)) {
        emit ErrorSignal(QStringLiteral("rpicam-vid 启动失败: %1").arg(processRef.errorString()));
        m_isRunning = false;
        return;
    }

    m_buffer.clear();

    while (m_isRunning) {
        processRef.waitForReadyRead(READ_TIMEOUT_MS);

        m_buffer.append(processRef.readAllStandardOutput());

        const QByteArray errorData = processRef.readAllStandardError();
        if (!errorData.isEmpty()) {
            qWarning().noquote() << "rpicam-vid:" << QString::fromLocal8Bit(errorData).trimmed();
        }

        ProcessBuffer(processRef);

        if (processRef.state() == QProcess::NotRunning) {
            if (m_isRunning) {
                emit ErrorSignal(QStringLiteral("rpicam-vid 已退出，采集停止。"));
            }
            break;
        }

        if (m_buffer.size() > MAX_BUFFER_BYTES) {
            qWarning().noquote() << "rpicam 缓冲区超限，清空重来";
            m_buffer.clear();
        }
    }

    m_isRunning = false;

    // 先礼后兵：terminate 发 SIGTERM；1 秒没退出再 kill
    if (processRef.state() != QProcess::NotRunning) {
        processRef.terminate();
        if (!processRef.waitForFinished(PROCESS_STOP_TIMEOUT_MS)) {
            processRef.kill();
            processRef.waitForFinished(PROCESS_STOP_TIMEOUT_MS);
        }
    }
}

/**
 * @brief 从字节流中切出完整 JPEG
 *
 * 三种情况：
 * 1) 找不到 SOI：说明缓冲区开头是残留垃圾，只留最后一个字节（可能是被截断的 SOI 首字节）；
 * 2) 找到 SOI 但找不到 EOI：帧还没传完，保留从 SOI 开始的部分，等地更多数据；
 * 3) SOI + EOI 都在：切出整帧，从缓冲区删除，解码，继续下一帧。
 */
void RpicamPipeSource::ProcessBuffer(QProcess &processRef)
{
    Q_UNUSED(processRef);

    static const QByteArray SOI = QByteArray::fromHex("ffd8");   ///< JPEG 图像开始标记
    static const QByteArray EOI = QByteArray::fromHex("ffd9");   ///< JPEG 图像结束标记

    while (true) {
        const int startIndex = m_buffer.indexOf(SOI);
        if (startIndex < 0) {
            // 没有帧头，保留最后 1 字节以防 SOI 被截断
            if (m_buffer.size() > 2) {
                m_buffer.remove(0, m_buffer.size() - 1);
            }
            return;
        }

        const int endIndex = m_buffer.indexOf(EOI, startIndex + SOI.size());
        if (endIndex < 0) {
            if (startIndex > 0) {
                m_buffer.remove(0, startIndex);
            }
            return;
        }

        const QByteArray jpegRef =
            m_buffer.mid(startIndex, endIndex + EOI.size() - startIndex);
        m_buffer.remove(0, endIndex + EOI.size());

        EmitFrame(jpegRef);
    }
}

/**
 * @brief JPEG 解码并投递
 *
 * 和 GStreamer 采集一样的收尾：cv::imdecode 的 Mat 随函数结束释放，
 * 所以要先 copy 成 QImage 再旋转、再送给信箱和 UI。
 * 倒装（180°）已在 rpicam-vid 参数里翻转，此时 m_rotation 为 0，无需再处理。
 */
void RpicamPipeSource::EmitFrame(const QByteArray &jpegRef)
{
    if (jpegRef.isEmpty()) {
        return;
    }

    const std::vector<uchar> encodedData(jpegRef.constData(),
                                         jpegRef.constData() + jpegRef.size());
    const cv::Mat frameRef = cv::imdecode(encodedData, cv::IMREAD_COLOR);
    if (frameRef.empty()) {
        return;
    }

    // cv::Mat 缓冲区随 frameRef 释放，必须深拷贝后再跨线程传递
    const QImage viewImage(frameRef.data, frameRef.cols, frameRef.rows,
                           static_cast<int>(frameRef.step), QImage::Format_BGR888);
    QImage ownedImage = viewImage.copy();
    ownedImage = RotateFrame(ownedImage, m_rotation);

    m_mailbox.Push(ownedImage);
    emit FrameReadySignal(ownedImage);
}
