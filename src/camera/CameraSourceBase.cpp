/**
 * @file CameraSourceBase.cpp
 * @brief 摄像头采集源抽象基类实现
 *
 * 阅读提示：这里几乎没有业务逻辑，只做"停线程 + 管信箱"。
 * 真正的取流循环在 GstCameraSource::run() 和 RpicamPipeSource::run()。
 */

#include "camera/CameraSourceBase.h"

/**
 * @brief 构造：仅把父对象交给 QThread，不启动线程
 */
CameraSourceBase::CameraSourceBase(QObject *parentPtr)
    : QThread(parentPtr)
{
}

/**
 * @brief 析构：先请求停止，再等线程退出
 *
 * 等待上限 3 秒；超时也继续析构（此时子类对象已不存在，所以子类通常
 * 会在自己的析构里再处理一次）。这是"对象销毁前必须停线程"的防呆。
 */
CameraSourceBase::~CameraSourceBase()
{
    Stop();
    wait(3000);
}

/**
 * @brief 请求停止采集
 *
 * 只置标志 + 关信箱，不会阻塞等待。线程下一次循环判断 m_isRunning 时退出。
 */
void CameraSourceBase::Stop()
{
    m_isRunning = false;
    m_mailbox.Close();
}

/**
 * @brief 返回帧信箱地址
 *
 * MainWindow 在启动推理线程前调用：AttachMailbox(camera->Mailbox())。
 */
FrameMailbox *CameraSourceBase::Mailbox()
{
    return &m_mailbox;
}
