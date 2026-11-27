/**
 * @file FaceQuality.cpp
 * @brief 人脸质量评估实现
 *
 * 阅读提示：三个指标都不涉及神经网络，计算量很小：
 * 尺寸直接量框；清晰度用 Laplacian 方差；偏转用关键点的几何关系。
 */

#include "infer/FaceQuality.h"

#include <algorithm>
#include <cmath>

#include <opencv2/imgproc.hpp>

namespace
{
constexpr float MIN_DETECTION_SCORE = 0.7f;   ///< 低于该置信度不参与识别（宁缺毋滥）
constexpr double MAX_YAW_RATIO = 0.15;        ///< 偏转超过人脸宽度的 15% 视为侧脸
}

/**
 * @brief 评估人脸质量
 *
 * 关键步骤：
 * - 人脸框先与图像边界求交集，防止后续裁剪越界；
 * - 清晰度：转灰度 -> Laplacian（边缘检测）-> 求标准差 -> 平方。
 *   画面越糊，边缘越少，Laplacian 方差越小；
 * - 偏转：正脸时鼻尖应位于"双眼中点"和"嘴角中点"的连线中间。
 *   鼻尖横向偏离越多，说明脸转得越多。
 */
QualityResult EvaluateFaceQuality(const cv::Mat &imageRef,
                                  const FaceBox &boxRef,
                                  int minFaceWidth,
                                  double minBlurScore)
{
    QualityResult result;

    if (imageRef.empty()) {
        result.reason = QStringLiteral("无效画面");
        return result;
    }

    // 框与图像求交集，越界部分裁掉
    const cv::Rect faceRect =
        cv::Rect(static_cast<int>(boxRef.rect.x), static_cast<int>(boxRef.rect.y),
                 static_cast<int>(boxRef.rect.width), static_cast<int>(boxRef.rect.height)) &
        cv::Rect(0, 0, imageRef.cols, imageRef.rows);

    if (faceRect.width <= 0 || faceRect.height <= 0) {
        result.reason = QStringLiteral("人脸框无效");
        return result;
    }

    result.faceWidth = faceRect.width;

    if (result.faceWidth < minFaceWidth) {
        result.reason = QStringLiteral("人脸太小（%1 px，需 ≥ %2 px）")
                            .arg(result.faceWidth)
                            .arg(minFaceWidth);
        return result;
    }

    if (boxRef.score < MIN_DETECTION_SCORE) {
        result.reason = QStringLiteral("检测置信度偏低（%1）").arg(boxRef.score, 0, 'f', 2);
        return result;
    }

    // 清晰度：人脸区域 Laplacian 方差
    cv::Mat grayRef;
    cv::cvtColor(imageRef(faceRect), grayRef, cv::COLOR_BGR2GRAY);
    cv::Mat laplacianRef;
    cv::Laplacian(grayRef, laplacianRef, CV_64F);

    cv::Scalar meanRef;
    cv::Scalar stddevRef;
    cv::meanStdDev(laplacianRef, meanRef, stddevRef);
    result.blurScore = stddevRef[0] * stddevRef[0];

    if (result.blurScore < minBlurScore) {
        result.reason = QStringLiteral("画面偏模糊（清晰度 %1，需 ≥ %2）")
                            .arg(result.blurScore, 0, 'f', 0)
                            .arg(minBlurScore, 0, 'f', 0);
        return result;
    }

    // 偏转：鼻尖相对双眼中点与嘴角中点的横向偏差
    const auto &landmarksRef = boxRef.landmarks;
    const float eyeMidX = (landmarksRef[0].x + landmarksRef[1].x) * 0.5f;
    const float mouthMidX = (landmarksRef[3].x + landmarksRef[4].x) * 0.5f;
    const float expectedNoseX = (eyeMidX + mouthMidX) * 0.5f;
    const float faceWidth = std::max(1.0f, boxRef.rect.width);
    result.yawRatio = std::fabs(landmarksRef[2].x - expectedNoseX) / faceWidth;

    if (result.yawRatio > MAX_YAW_RATIO) {
        result.reason = QStringLiteral("请正对摄像头（偏转 %1%）")
                            .arg(result.yawRatio * 100.0, 0, 'f', 0);
        return result;
    }

    result.isUsable = true;
    result.reason = QStringLiteral("可用（%1 px，清晰度 %2）")
                        .arg(result.faceWidth)
                        .arg(result.blurScore, 0, 'f', 0);
    return result;
}
