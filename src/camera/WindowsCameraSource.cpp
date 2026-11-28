/**
 * @file WindowsCameraSource.cpp
 * @brief Windows 摄像头采集实现
 */

#include "camera/WindowsCameraSource.h"

#include <QDebug>

#include <vector>

#include <opencv2/imgproc.hpp>

#include "camera/FrameUtils.h"

namespace
{
constexpr int MAX_READ_FAILED_COUNT = 100;   ///< 连续读取失败上限
constexpr int READ_RETRY_INTERVAL_MS = 10;   ///< 读取失败重试间隔
}

WindowsCameraSource::WindowsCameraSource(QObject *parentPtr)
    : CameraSourceBase(parentPtr)
{
}

WindowsCameraSource::~WindowsCameraSource()
{
    // 先停线程再销毁 cv::VideoCapture，否则 run() 会访问已释放对象
    Stop();
    wait(3000);
}

bool WindowsCameraSource::Open(const CameraConfig &configRef)
{
    if (isRunning()) {
        return false;
    }

    const int deviceIndex = configRef.usbIndex;

    // 依次尝试 DirectShow / Media Foundation / 自动选择
    const std::vector<cv::VideoCaptureAPIs> backends = {
        cv::CAP_DSHOW,
        cv::CAP_MSMF,
        cv::CAP_ANY
    };

    for (cv::VideoCaptureAPIs backend : backends) {
        auto capturePtr = std::make_unique<cv::VideoCapture>(deviceIndex, backend);
        if (!capturePtr->isOpened()) {
            continue;
        }

        capturePtr->set(cv::CAP_PROP_FRAME_WIDTH, configRef.width);
        capturePtr->set(cv::CAP_PROP_FRAME_HEIGHT, configRef.height);
        capturePtr->set(cv::CAP_PROP_FPS, configRef.fps);

        m_capturePtr = std::move(capturePtr);
        qInfo().noquote() << QStringLiteral("Windows 摄像头已打开: 设备 %1，后端 %2")
                                 .arg(deviceIndex)
                                 .arg(static_cast<int>(backend));
        break;
    }

    if (!m_capturePtr) {
        emit ErrorSignal(QStringLiteral(
            "Windows 摄像头打开失败。请依次检查：\n"
            "1) 系统设置 → 隐私 → 摄像头：打开“允许桌面应用访问你的摄像头”；\n"
            "2) 笔记本是否有摄像头隐私开关/热键（部分 Lenovo 机型为 Fn+F4/F9）或 BIOS 关闭了摄像头；\n"
            "3) 摄像头是否被其它程序占用（微信/钉钉/浏览器/相机应用）；\n"
            "4) camera/usb_index 是否正确（内置摄像头通常为 0）。"));
        return false;
    }

    m_isRunning = true;
    m_rotation = configRef.rotation;
    emit OpenedSignal(configRef.width, configRef.height);
    start();
    return true;
}

void WindowsCameraSource::run()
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

        m_mailbox.Push(ownedImage);
        emit FrameReadySignal(ownedImage);
    }

    m_isRunning = false;
    if (m_capturePtr) {
        m_capturePtr->release();
    }
}