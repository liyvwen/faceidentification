/**
 * @file VideoCanvas.h
 * @brief 视频显示画布：等比缩放绘制画面，叠加人脸框与关键点
 *
 * 阅读提示：这个控件是"显示器"，不做任何识别。它接收两路数据：
 *   帧（UpdateFrame）和检测结果（SetResults），在 paintEvent 里叠加绘制。
 * 主窗口、录入窗口、批量录入窗口都复用它。
 *
 * 框的颜色含义（看界面时最有用）：
 *   橙色 = 未注册 / 未确认身份
 *   绿色 = 已确认身份且活体通过
 *   红色 = 已确认身份但活体未通过（"待验证"）
 */

#pragma once

#include <QImage>
#include <QVector>
#include <QWidget>

#include "infer/FaceTypes.h"

class QPainter;

/**
 * @brief 视频画布
 */
class VideoCanvas : public QWidget
{
    Q_OBJECT

public:
    /**
     * @brief 构造：设置最小尺寸、开启不透明绘制优化
     */
    explicit VideoCanvas(QWidget *parentPtr = nullptr);

    /**
     * @brief 更新一帧画面
     * @param imageRef 帧图像（BGR888）
     *
     * 同时更新 FPS 统计，然后请求重绘。
     */
    void UpdateFrame(const QImage &imageRef);

    /**
     * @brief 更新检测结果（叠加在最近一帧画面上）
     * @param resultRef 检测结果
     */
    void SetResults(const DetectionResult &resultRef);

    /**
     * @brief 清空画面与检测结果（停止摄像头时调用）
     */
    void Clear();

    /**
     * @brief 设置底部状态文字
     * @param textRef 状态文字，空字符串表示不显示
     */
    void SetStatusText(const QString &textRef);

    /**
     * @brief 显示一条居中提示（约 3 秒后自动消失）
     * @param textRef 提示文字（通常是打卡结果）
     */
    void ShowToast(const QString &textRef);

protected:
    /**
     * @brief 绘制：背景 → 画面 → 人脸框/关键点/标签 → HUD → 状态 → 居中提示
     */
    void paintEvent(QPaintEvent *eventPtr) override;

private:
    /**
     * @brief 计算等比居中后的绘制区域（letterbox，两侧留黑边）
     */
    QRect ComputeDrawRect() const;

    /**
     * @brief 更新 FPS 统计（每秒结算一次）
     *
     * 一个统计窗口内的帧数 × 1000 / 窗口毫秒数。
     */
    void UpdateFpsCounter();

    /**
     * @brief 绘制人脸框、关键点与标签
     * @param painterRef 画笔
     * @param drawRect 画面的实际绘制区域（负责坐标缩放）
     */
    void DrawFaces(QPainter &painterRef, const QRect &drawRect) const;

    QImage m_frameImage;        ///< 最近一帧画面
    QVector<FaceResult> m_faces;///< 最近一帧的人脸结果
    QString m_statusText;       ///< 底部状态文字
    QString m_toastText;        ///< 居中提示文字
    qint64 m_toastUntilMs = 0;  ///< 提示的过期时间（毫秒）
    qreal m_processMs = 0.0;    ///< 最近一帧推理耗时（HUD 显示）
    int m_frameCounter = 0;     ///< 当前 FPS 统计窗口内的帧数
    qint64 m_fpsWindowStartMs = 0; ///< FPS 统计窗口起点
    qreal m_fps = 0.0;          ///< 最近一次统计出的帧率
};
