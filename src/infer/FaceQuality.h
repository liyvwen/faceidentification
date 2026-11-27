/**
 * @file FaceQuality.h
 * @brief 人脸质量评估（尺寸、清晰度、偏转）
 *
 * 阅读提示：这是识别/录入之前的"守门员"。一张脸太小、太糊或侧着，
 * 提取出的特征就不可靠，强行匹配只会产生误识别。这里用三个便宜的指标
 * 先把不合格的帧挡掉，再进入昂贵的特征提取。
 */

#pragma once

#include <QString>

#include <opencv2/core.hpp>

#include "infer/FaceTypes.h"

/**
 * @brief 人脸质量评估结果
 *
 * isUsable=true 表示可以拿去识别/录入；否则 reason 里是能直接显示给用户的中文原因。
 */
struct QualityResult
{
    bool isUsable = false;  ///< 是否达标
    int faceWidth = 0;      ///< 人脸宽度（像素）
    double blurScore = 0.0; ///< 清晰度（Laplacian 方差，越大越清晰）
    double yawRatio = 0.0;  ///< 偏转比例（0 为正脸，越大越偏）
    QString reason;         ///< 不可用原因 / 可用提示
};

/**
 * @brief 评估一张人脸是否满足识别/录入要求
 *
 * 检查顺序（任一不通过就返回，节省后续计算）：
 * 1) 画面有效、人脸框非空；
 * 2) 人脸宽度 ≥ minFaceWidth；
 * 3) 检测置信度 ≥ 0.7；
 * 4) 清晰度 ≥ minBlurScore；
 * 5) 正脸程度：鼻尖横向偏差 ≤ 人脸宽的 15%。
 * @param imageRef BGR 原图
 * @param boxRef 人脸检测结果
 * @param minFaceWidth 最小人脸宽度（像素）
 * @param minBlurScore 最小清晰度
 * @return 质量评估结果
 */
QualityResult EvaluateFaceQuality(const cv::Mat &imageRef,
                                  const FaceBox &boxRef,
                                  int minFaceWidth,
                                  double minBlurScore);
