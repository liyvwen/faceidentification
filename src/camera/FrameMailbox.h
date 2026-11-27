/**
 * @file FrameMailbox.h
 * @brief 单槽帧信箱：始终只保留最新一帧，消费端永不积压
 *
 * 阅读提示：这是采集线程与推理线程之间的"传送门"。
 * 想象一个只有 1 个格子的信箱：采集线程放进去，如果推理线程还没取走，
 * 新帧直接把旧帧顶掉。这样推理永远处理"最新的画面"，不会因为处理慢
 * 而积压几十帧、延迟越拖越大。
 */

#pragma once

#include <QImage>
#include <condition_variable>
#include <mutex>

/**
 * @brief 单槽帧信箱
 *
 * 生产者：采集线程（Push）
 * 消费者：推理线程（Take）
 * 线程安全：内部用 mutex + condition_variable，跨线程直接用。
 */
class FrameMailbox
{
public:
    /**
     * @brief 写入一帧（覆盖尚未取走的旧帧），并唤醒等待中的消费者
     * @param image 帧图像（调用方应传入已深拷贝、可长期持有的 QImage）
     */
    void Push(QImage image);

    /**
     * @brief 取出最新一帧；信箱为空时最多等待 timeoutMs 毫秒
     * @param imageRef 输出图像
     * @param timeoutMs 等待超时（毫秒）
     * @return 成功取出返回 true；超时、信箱已关闭或没有新帧返回 false
     */
    bool Take(QImage &imageRef, int timeoutMs);

    /**
     * @brief 关闭信箱，唤醒所有等待者
     *
     * 关闭后 Take() 立即返回 false，推理线程据此退出循环。
     */
    void Close();

private:
    std::mutex m_mutex;              ///< 保护下面所有字段
    std::condition_variable m_condition; ///< 有新帧/关闭时唤醒等待者
    QImage m_pendingImage;           ///< 当前待取走的那一帧（只有一个槽）
    quint64 m_sequence = 0;          ///< 未取帧计数：>0 表示"有新帧"，取走后归零
    bool m_isClosed = false;         ///< 是否已关闭
};
