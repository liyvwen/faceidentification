/**
 * @file VideoCanvas.cpp
 * @brief 视频显示画布实现
 *
 * 阅读提示：这是 Qt 的 paintEvent 模板代码。重点看三件事：
 * 1) ComputeDrawRect 如何等比缩放（避免画面被拉伸变形）；
 * 2) DrawFaces 如何把"原图坐标"换算成"控件坐标"，以及三种颜色；
 * 3) HUD/状态/Toast 三层文字的位置。
 */

#include "ui/VideoCanvas.h"

#include <QColor>
#include <QDateTime>
#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPen>
#include <QPointF>

#include <algorithm>

/**
 * @brief 构造
 *
 * WA_OpaquePaintEvent：每帧整块重绘，跳过背景擦除，减少闪烁与开销。
 */
VideoCanvas::VideoCanvas(QWidget *parentPtr)
    : QWidget(parentPtr),
      m_statusText(QStringLiteral("等待摄像头画面…"))
{
    setMinimumSize(640, 480);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    m_fpsWindowStartMs = QDateTime::currentMSecsSinceEpoch();
}

/**
 * @brief 更新画面
 *
 * QImage 隐式共享，赋值本身没有像素拷贝。
 */
void VideoCanvas::UpdateFrame(const QImage &imageRef)
{
    m_frameImage = imageRef;
    UpdateFpsCounter();
    update();   // 请求 Qt 稍后调用 paintEvent
}

/**
 * @brief 更新检测结果
 *
 * 注意两路数据由不同线程/信号到达，帧和结果可能相差一帧，这在画面上
 * 几乎察觉不到，不必强行同步。
 */
void VideoCanvas::SetResults(const DetectionResult &resultRef)
{
    m_faces = resultRef.faces;
    m_processMs = resultRef.processMs;
    update();
}

/**
 * @brief 清空所有显示状态
 */
void VideoCanvas::Clear()
{
    m_frameImage = QImage();
    m_faces.clear();
    m_frameCounter = 0;
    m_processMs = 0.0;
    m_fps = 0.0;
    m_toastText.clear();
    m_toastUntilMs = 0;
    m_fpsWindowStartMs = QDateTime::currentMSecsSinceEpoch();
    update();
}

/**
 * @brief 设置底部状态文字
 */
void VideoCanvas::SetStatusText(const QString &textRef)
{
    m_statusText = textRef;
    update();
}

/**
 * @brief 显示居中提示（3 秒）
 */
void VideoCanvas::ShowToast(const QString &textRef)
{
    m_toastText = textRef;
    m_toastUntilMs = QDateTime::currentMSecsSinceEpoch() + 3000;
    update();
}

/**
 * @brief FPS 统计
 *
 * 累积帧数，每满 1 秒结算一次：fps = 帧数*1000/经过毫秒。
 * 然后清零并重新开始计时。
 */
void VideoCanvas::UpdateFpsCounter()
{
    ++m_frameCounter;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const qint64 elapsedMs = nowMs - m_fpsWindowStartMs;
    if (elapsedMs < 1000) {
        return;
    }

    m_fps = static_cast<qreal>(m_frameCounter) * 1000.0 / static_cast<qreal>(elapsedMs);
    m_frameCounter = 0;
    m_fpsWindowStartMs = nowMs;
}

/**
 * @brief 计算等比缩放后的绘制区域
 *
 * 比较控件宽高比与画面宽高比：
 * - 控件更宽 -> 高度撑满，左右留边；
 * - 控件更高 -> 宽度撑满，上下留边。
 * 这样画面不会被拉伸变形。
 */
QRect VideoCanvas::ComputeDrawRect() const
{
    if (m_frameImage.isNull() || width() <= 0 || height() <= 0) {
        return rect();
    }

    const qreal imageRatio =
        static_cast<qreal>(m_frameImage.width()) / static_cast<qreal>(m_frameImage.height());
    const qreal widgetRatio = static_cast<qreal>(width()) / static_cast<qreal>(height());

    int drawWidth = width();
    int drawHeight = height();
    if (widgetRatio > imageRatio) {
        drawWidth = static_cast<int>(static_cast<qreal>(height()) * imageRatio);
    } else {
        drawHeight = static_cast<int>(static_cast<qreal>(width()) / imageRatio);
    }

    const int offsetX = (width() - drawWidth) / 2;
    const int offsetY = (height() - drawHeight) / 2;
    return QRect(offsetX, offsetY, drawWidth, drawHeight);
}

/**
 * @brief 画人脸框、关键点和文字标签
 *
 * 坐标换算：scaleX = 绘制区宽/原图宽，scaleY = 绘制区高/原图高。
 * 每个点的控件坐标 = drawRect 左上角 + 原图坐标 × scale。
 *
 * 颜色：
 *   未确认身份 -> 橙 (240,170,60)
 *   已确认 + 活体通过 -> 绿 (80,220,120)
 *   已确认 + 活体未过 -> 红 (230,80,80)
 * 标签同理：未注册 / "姓名 相似度%" / "姓名 待验证 活体分"。
 */
void VideoCanvas::DrawFaces(QPainter &painterRef, const QRect &drawRect) const
{
    if (m_frameImage.isNull() || m_faces.isEmpty()) {
        return;
    }

    const qreal scaleX = static_cast<qreal>(drawRect.width()) / static_cast<qreal>(m_frameImage.width());
    const qreal scaleY = static_cast<qreal>(drawRect.height()) / static_cast<qreal>(m_frameImage.height());

    const QPen pointPen(QColor(255, 210, 80), 1.5);   // 关键点：黄色小圆

    for (const FaceResult &faceRef : m_faces) {
        const QRectF boxRect(drawRect.left() + faceRef.box.rect.x * scaleX,
                             drawRect.top() + faceRef.box.rect.y * scaleY,
                             faceRef.box.rect.width * scaleX,
                             faceRef.box.rect.height * scaleY);

        QColor boxColor;
        if (!faceRef.isKnown) {
            boxColor = QColor(240, 170, 60);        // 未注册：橙
        } else if (faceRef.isLive) {
            boxColor = QColor(80, 220, 120);        // 识别 + 活体通过：绿
        } else {
            boxColor = QColor(230, 80, 80);         // 识别但活体未通过：红
        }
        painterRef.setPen(QPen(boxColor, 2.0));
        painterRef.drawRect(boxRect);

        // 5 个关键点
        painterRef.setPen(pointPen);
        for (const cv::Point2f &pointRef : faceRef.box.landmarks) {
            painterRef.drawEllipse(QPointF(drawRect.left() + pointRef.x * scaleX,
                                           drawRect.top() + pointRef.y * scaleY),
                                   2.5, 2.5);
        }

        // 框上方标签：根据状态显示不同内容
        QString label;
        if (!faceRef.isKnown) {
            label = QStringLiteral("未注册");
        } else if (faceRef.isLive) {
            label = QStringLiteral("%1  %2%")
                        .arg(faceRef.name)
                        .arg(faceRef.similarity * 100.0, 0, 'f', 0);
        } else {
            label = QStringLiteral("%1  待验证 %2")
                        .arg(faceRef.name)
                        .arg(faceRef.livenessScore, 0, 'f', 2);
        }

        // 标签背景框：宽度按文字实际宽度算，位置尽量在框上方（顶到边界时贴顶）
        const qreal labelHeight = 22.0;
        const qreal labelWidth =
            QFontMetricsF(painterRef.font()).horizontalAdvance(label) + 14.0;
        const QRectF labelRect(boxRect.left(),
                               std::max<qreal>(0.0, boxRect.top() - labelHeight),
                               labelWidth,
                               labelHeight);

        painterRef.fillRect(labelRect, QColor(0, 0, 0, 170));
        painterRef.setPen(QColor(230, 230, 230));
        painterRef.drawText(labelRect, Qt::AlignCenter, label);
    }
}

/**
 * @brief 整帧绘制
 *
 * 层次（从下到上）：
 * 1) 深色背景；
 * 2) 无画面时居中显示状态文字；
 * 3) 画面；
 * 4) 人脸框/关键点/标签；
 * 5) 左上角 HUD：分辨率、FPS、人脸数、推理耗时；
 * 6) 底部状态条；
 * 7) 居中 Toast（打卡提示，3 秒后自动不再绘制）。
 */
void VideoCanvas::paintEvent(QPaintEvent *eventPtr)
{
    Q_UNUSED(eventPtr);

    QPainter painterRef(this);
    painterRef.fillRect(rect(), QColor(16, 18, 22));

    if (m_frameImage.isNull()) {
        QFont fontRef = painterRef.font();
        fontRef.setPointSize(18);
        painterRef.setFont(fontRef);
        painterRef.setPen(QColor(200, 200, 200));
        painterRef.drawText(rect(), Qt::AlignCenter, m_statusText);
        return;
    }

    const QRect drawRect = ComputeDrawRect();
    painterRef.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painterRef.drawImage(drawRect, m_frameImage);

    // 人脸框与关键点
    painterRef.setRenderHint(QPainter::Antialiasing, true);
    DrawFaces(painterRef, drawRect);
    painterRef.setRenderHint(QPainter::Antialiasing, false);

    QFont hudFontRef = painterRef.font();
    hudFontRef.setPointSize(12);
    painterRef.setFont(hudFontRef);

    // 左上角：分辨率 + 帧率 + 人脸数 + 推理耗时
    const QString hudText = QStringLiteral("%1×%2  %3 FPS  人脸 %4  %5 ms")
                                .arg(m_frameImage.width())
                                .arg(m_frameImage.height())
                                .arg(m_fps, 0, 'f', 1)
                                .arg(m_faces.size())
                                .arg(m_processMs, 0, 'f', 1);
    const QRect hudRect(drawRect.left() + 12, drawRect.top() + 12, 400, 28);
    painterRef.fillRect(hudRect, QColor(0, 0, 0, 140));
    painterRef.setPen(QColor(120, 230, 140));
    painterRef.drawText(hudRect.adjusted(8, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, hudText);

    // 底部：状态文字
    if (!m_statusText.isEmpty()) {
        const QRect statusRect(drawRect.left() + 12, drawRect.bottom() - 40,
                               drawRect.width() - 24, 28);
        painterRef.fillRect(statusRect, QColor(0, 0, 0, 120));
        painterRef.setPen(QColor(220, 220, 220));
        painterRef.drawText(statusRect.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft,
                            m_statusText);
    }

    // 居中提示（打卡结果）
    if (!m_toastText.isEmpty() && QDateTime::currentMSecsSinceEpoch() < m_toastUntilMs) {
        QFont toastFontRef = painterRef.font();
        toastFontRef.setPointSize(22);
        toastFontRef.setBold(true);
        painterRef.setFont(toastFontRef);

        const QRect toastRect(drawRect.left() + drawRect.width() / 4,
                              drawRect.bottom() - 150,
                              drawRect.width() / 2,
                              64);
        painterRef.fillRect(toastRect, QColor(0, 0, 0, 190));
        painterRef.setPen(QColor(120, 255, 160));
        painterRef.drawText(toastRect, Qt::AlignCenter, m_toastText);
    }
}
