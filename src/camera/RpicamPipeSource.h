/**
 * @file RpicamPipeSource.h
 * @brief 通过 rpicam-vid 子进程取流的采集源（不依赖 GStreamer 插件）
 *
 * 阅读提示：当树莓派系统里缺 GStreamer 插件、但 rpicam-apps 可用时，
 * 用 config.ini 的 camera/type=rpicam 切到本实现。思路很朴素：
 * 启动一个命令行程序，让它把 MJPEG 吐到标准输出，我们在内存里按
 * JPEG 的"开头标记/结尾标记"把字节流切成一帧一帧，再解码成图像。
 */

#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

#include "camera/CameraSourceBase.h"

class QProcess;

/**
 * @brief rpicam-vid 管道采集源
 *
 * 适用于 rootfs 缺少 GStreamer 插件、但 rpicam-apps 可用的场景。
 * 由 rpicam-vid 输出 MJPEG 到 stdout，本类按 JPEG 起止标记切帧后解码为 BGR。
 */
class RpicamPipeSource : public CameraSourceBase
{
    Q_OBJECT

public:
    /**
     * @brief 构造：不启动子进程
     */
    explicit RpicamPipeSource(QObject *parentPtr = nullptr);

    /**
     * @brief 析构：停止线程，子进程由 run() 内的 QProcess 负责收尾
     */
    ~RpicamPipeSource() override;

    /**
     * @brief 检查可执行文件并启动采集线程
     * @param configRef 摄像头配置
     * @return 找到 rpicam-vid 并准备就绪返回 true
     *
     * 依次查找 rpicam-vid、libcamera-vid（旧版系统叫后者）。
     * 注意这里只拼好命令行参数，子进程真正在 run() 里启动。
     */
    bool Open(const CameraConfig &configRef) override;

protected:
    /**
     * @brief 采集主循环（独立线程）
     *
     * 启动子进程 -> 循环读 stdout 累积到 m_buffer -> 切帧解码
     * -> 子进程退出则报错；退出循环时 terminate/kill 子进程。
     */
    void run() override;

private:
    /**
     * @brief 从缓冲区切出完整 JPEG 并逐帧解码
     * @param processRef 采集进程（当前未使用，保留参数便于以后扩展）
     *
     * JPEG 以 FF D8 开头、FF D9 结尾。缓冲区里可能同时有多帧，
     * 循环切到不能切为止；只有开头没结尾时保留等待下一批数据。
     */
    void ProcessBuffer(QProcess &processRef);

    /**
     * @brief 解码一帧 JPEG 并投递到帧信箱与 UI
     * @param jpegRef 一帧完整的 JPEG 字节
     *
     * 解码失败（半帧/坏帧）直接丢弃；成功则转 QImage、深拷贝、按需旋转，
     * 然后和 GStreamer 采集源一样走"信箱 + 信号"双路分发。
     * 注意：180° 倒装已由 rpicam-vid 的 --hflip --vflip 完成，这里不再重复旋转。
     */
    void EmitFrame(const QByteArray &jpegRef);

    QString m_program;      ///< 可执行文件路径（rpicam-vid 或 libcamera-vid）
    QStringList m_arguments;///< 启动参数（分辨率、帧率、MJPEG 质量等）
    QByteArray m_buffer;    ///< 尚未切帧的字节缓冲
};
