/**
 * @file FrameMailbox.cpp
 * @brief 单槽帧信箱实现
 *
 * 阅读提示：核心是"写覆盖、读取后清零"。
 * m_sequence 不是帧号，而是"还有没有未取走的帧"的标记：
 * Push 时 +1，Take 成功后归 0。这样即使连续 Push 很多次，消费者也只拿到最后一帧。
 */

#include "camera/FrameMailbox.h"

#include <chrono>

/**
 * @brief 写入一帧
 *
 * 先加锁替换 m_pendingImage（旧帧在这里被丢弃），+1 标记有新帧；
 * 锁外 notify_one，避免唤醒后立即又去抢锁。
 */
void FrameMailbox::Push(QImage image)
{
    {
        std::lock_guard<std::mutex> lockRef(m_mutex);
        m_pendingImage = std::move(image);
        ++m_sequence;
    }
    m_condition.notify_one();
}

/**
 * @brief 等待并取走最新一帧
 *
 * 等待条件：m_sequence > 0（有新帧）或 m_isClosed（要退出）。
 * 被唤醒后如果确实有帧就 move 出来并清空槽位；否则（超时/关闭）返回 false。
 * 注意：QImage 是隐式共享的，move 只移动指针，代价很小。
 */
bool FrameMailbox::Take(QImage &imageRef, int timeoutMs)
{
    std::unique_lock<std::mutex> lockRef(m_mutex);
    const bool hasData = m_condition.wait_for(
        lockRef,
        std::chrono::milliseconds(timeoutMs),
        [this]() { return m_sequence > 0 || m_isClosed; });

    if (!hasData || m_sequence == 0) {
        return false;
    }

    imageRef = std::move(m_pendingImage);
    m_pendingImage = QImage();
    m_sequence = 0;
    return true;
}

/**
 * @brief 关闭信箱
 *
 * 置关闭标记后唤醒所有等待者（推理线程可能正阻塞在 Take 里）。
 */
void FrameMailbox::Close()
{
    {
        std::lock_guard<std::mutex> lockRef(m_mutex);
        m_isClosed = true;
    }
    m_condition.notify_all();
}
