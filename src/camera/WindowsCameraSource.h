/**
 * @file WindowsCameraSource.h
 * @brief Windows 平台摄像头采集（DirectShow / Media Foundation）
 *
 * 阅读提示：Linux 用 GStreamer 或 rpicam-vid，Windows 没有这两套东西，
 * 直接用 OpenCV 的 VideoCapture 打开内置/ USB 摄像头即可。
 * 与 GstCameraSource 保持同样的行为：独立线程取帧 → 旋转 → 投递给 UI 与推理。
 */

#pragma once

#include <memory>

#include <opencv2/videoio.hpp>

#include "camera/CameraSourceBase.h"

/**
 * @brief Windows 摄像头采集源
 */
class WindowsCameraSource : public CameraSourceBase
{
    Q_OBJECT

public:
    explicit WindowsCameraSource(QObject *parentPtr = nullptr);

    ~WindowsCameraSource() override;

    /**
     * @brief 打开摄像头并启动采集线程
     * @param configRef 摄像头配置（usbIndex 作为设备序号）
     * @return 打开成功返回 true
     */
    bool Open(const CameraConfig &configRef) override;

protected:
    void run() override;

private:
    std::unique_ptr<cv::VideoCapture> m_capturePtr;
};