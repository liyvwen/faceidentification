/**
 * @file CameraSourceBase.h
 * @brief 摄像头采集源抽象基类
 *
 * 阅读提示：采集模块有三个实现（GstCameraSource / RpicamPipeSource / WindowsCameraSource），
 * 它们都继承本类。基类把完全不同的取流方式统一成同一套接口：
 * "Open 打开 → 线程里循环读帧 → 每帧同时投递给 UI 和推理线程 → Stop 停止"。
 *
 * 数据是怎么流的（很重要）：
 *   采集线程读出一帧
 *     ├─ FrameReadySignal(QImage) ──跨线程──> 主线程 MainWindow → VideoCanvas 显示
 *     └─ FrameMailbox.Push(QImage) ─────────> 推理线程 InferenceWorker 取走做检测
 * 两条路各走各的，UI 卡顿不会拖慢推理，推理慢也不会丢 UI 帧（信箱只保留最新一帧）。
 */

#pragma once

#include <QImage>
#include <QThread>
#include <atomic>

#include "app/AppConfig.h"
#include "camera/FrameMailbox.h"

/**
 * @brief 摄像头采集源基类（本身是一个线程）
 *
 * 子类负责实现 Open() 与 run()。采集到的帧同时通过 signal 发给 UI、
 * 通过 FrameMailbox 交给推理线程。
 */
class CameraSourceBase : public QThread
{
    Q_OBJECT

public:
    /**
     * @brief 构造：只是保存父对象，不打开摄像头
     */
    explicit CameraSourceBase(QObject *parentPtr = nullptr);

    /**
     * @brief 析构：停止线程并最多等 3 秒，防止线程还活着对象就被释放
     */
    ~CameraSourceBase() override;

    /**
     * @brief 打开摄像头并启动采集线程（纯虚函数，由子类实现）
     * @param configRef 摄像头配置（类型、宽高、帧率、旋转等）
     * @return 打开成功返回 true；失败时子类会发出 ErrorSignal
     *
     * 注意：必须在主线程调用，内部会 start() 采集线程。
     */
    virtual bool Open(const CameraConfig &configRef) = 0;

    /**
     * @brief 请求停止采集（线程安全，可从任意线程调用）
     *
     * 置运行标志为 false，并关闭帧信箱，让阻塞在 Take() 的推理线程醒来退出。
     */
    void Stop();

    
    /**
     * @brief 获取帧信箱（推理线程从这里取帧）
     * @return 帧信箱指针，生命周期与本采集源一致（采集源销毁前必须停掉推理线程）
     */
    FrameMailbox *Mailbox();

signals:
    /**
     * @brief 新帧就绪（跨线程 queued 发送给 UI，主线程收到）
     * @param image BGR888 格式、已完成旋转的图像（深拷贝，调用方可以随便持有）
     */
    void FrameReadySignal(QImage image);

    /**
     * @brief 采集异常（打开失败、连续读失败、子进程退出等），消息可直接显示给用户
     */
    void ErrorSignal(QString message);

    /**
     * @brief 采集已启动，用于更新状态栏
     * @param width/height 配置的分辨率
     */
    void OpenedSignal(int width, int height);

protected:
    FrameMailbox m_mailbox;             ///< 单槽帧信箱：给推理线程传帧
    std::atomic<bool> m_isRunning{false}; ///< 采集循环开关；Stop() 置 false，run() 看到后退出
    int m_rotation = 0;   ///< 画面旋转角度（0/90/180/270），由子类在 Open() 时从配置读取
};
