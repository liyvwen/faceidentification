/**
 * @file FaceTypes.h
 * @brief 人脸检测与识别的公共数据结构
 *
 * 阅读提示：先看懂这 3 个结构体，后面所有推理代码都在围着它们转。
 * 数据流：FaceBox（检测阶段） → FaceResult（加上姓名/相似度/活体） → DetectionResult（一帧的整体结果）。
 * 所有坐标都是"原图坐标系"（帧图像的像素坐标），不是网络输入尺寸的坐标。
 */

#pragma once

#include <QMetaType>
#include <QString>
#include <QVector>
#include <array>

#include <opencv2/core.hpp>

/**
 * @brief 单张人脸的检测结果（图像坐标系）
 *
 * 由 FaceDetector 产出，IouTracker 会给它填 trackId。
 */
struct FaceBox
{
    cv::Rect2f rect;                        ///< 人脸框：左上角 + 宽高（注意不是右下角坐标）
    std::array<cv::Point2f, 5> landmarks;   ///< 5 个关键点：左眼、右眼、鼻尖、左嘴角、右嘴角
    float score = 0.0f;                     ///< 检测置信度 0-1，越高越确定是脸
    int trackId = -1;                       ///< 跟踪编号；-1 表示这一帧还没被跟踪器分配（新出现的人脸）
};

/**
 * @brief 单张人脸的识别结果（M3 起填充姓名与相似度）
 *
 * 由 InferenceWorker 在检测结果基础上补齐；UI 直接用这些字段画框和标签。
 */
struct FaceResult
{
    FaceBox box;                ///< 检测框与关键点
    QString name;               ///< 识别出的姓名；未注册或未确认时为空
    float similarity = 0.0f;    ///< 与库中该人的最高余弦相似度（0-1 左右）
    bool isKnown = false;       ///< 是否已确认是库里的人（投票达标）
    bool isLive = true;         ///< 活体是否通过；未启用活体时恒为 true
    float livenessScore = 0.0f; ///< 最近一次得到的真人概率（0-1）
};

/**
 * @brief 一帧的检测结果集合
 *
 * 推理线程处理完一帧后，通过 ResultSignal 发给主线程。
 * 跨线程传递，所以需要在 main.cpp 里 qRegisterMetaType。
 */
struct DetectionResult
{
    QVector<FaceResult> faces;  ///< 本帧检测到的所有人脸
    qint64 timestampMs = 0;     ///< 结果生成时间戳（毫秒，用于过期/限频）
    qreal processMs = 0.0;      ///< 本帧检测+识别总耗时（毫秒），显示在 HUD 上
};

Q_DECLARE_METATYPE(DetectionResult)
