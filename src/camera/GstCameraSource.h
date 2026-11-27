/**
 * @file GstCameraSource.h
 * @brief 基于 GStreamer 的摄像头采集（CSI 走 libcamerasrc，USB 走 v4l2src）
 *
 * 阅读提示：如果你只关心"人脸是怎么识别出来的"，可以把这个文件当成
 * "画面从哪来"的一个黑盒：Open() 里拼一条 GStreamer 管道交给 OpenCV，
 * run() 里不停 read() 出 cv::Mat，转成 QImage 后同时发给 UI 和推理线程。
 *
 * 选择哪个采集源由 config.ini 的 camera/type 决定（见 MainWindow::StartCamera）：
 *   csi/usb -> 本文件；rpicam -> RpicamPipeSource。
 */

#pragma once

#include <memory>

#include <opencv2/videoio.hpp>

#include "camera/CameraSourceBase.h"

/**
 * @brief GStreamer 采集源
 *
 * 关键点：OpenCV 的 VideoCapture 必须编译了 GStreamer 后端（CAP_GSTREAMER），
 * 并且树莓派 rootfs 里要有对应插件。Open() 会先自检并打印日志，
 * 把"后端缺失"和"摄像头坏了"区分开，排查时看那行自检日志即可。
 */
class GstCameraSource : public CameraSourceBase
{
    Q_OBJECT

public:
    /**
     * @brief 构造：不打开摄像头，只初始化线程对象
     */
    explicit GstCameraSource(QObject *parentPtr = nullptr);

    /**
     * @brief 析构：先停线程再释放 VideoCapture（顺序不能反，否则 run() 会访问已释放对象）
     */
    ~GstCameraSource() override;

    /**
     * @brief 按配置构建管道并打开摄像头
     * @param configRef 摄像头配置
     * @return 打开成功返回 true；失败会发 ErrorSignal（含排查提示）
     *
     * 成功时：保存旋转角度、发 OpenedSignal、启动采集线程。
     */
    bool Open(const CameraConfig &configRef) override;

protected:
    /**
     * @brief 采集主循环（运行在独立线程里）
     *
     * while (运行中):
     *   read 一帧 -> 失败计数，连续失败 100 次报错退出
     *   统一成 BGR 三通道 -> 转 QImage（深拷贝）-> 旋转 -> 投信箱 + 发信号
     */
    void run() override;

private:
    /**
     * @brief 根据配置生成 GStreamer 管道字符串
     * @param configRef 摄像头配置
     * @return 管道字符串；配置里写了 camera/pipeline 时直接返回它
     *
     * 默认两条管道：
     *   USB:  v4l2src（读 /dev/videoN 的 MJPEG）-> jpegdec -> BGR -> appsink
     *   CSI:  libcamerasrc -> NV12 -> videoconvert -> BGR -> appsink
     * appsink 的 drop=true、max-buffers=1 保证只留最新帧，不积压。
     */
    static QString BuildPipeline(const CameraConfig &configRef);

    std::unique_ptr<cv::VideoCapture> m_capturePtr;   ///< OpenCV 的取流对象，Open() 创建，析构时释放
};
