/**
 * @file FaceRecognizer.cpp
 * @brief SFace 人脸特征提取实现
 */

#include "infer/FaceRecognizer.h"

#include <opencv2/core.hpp>

/**
 * @brief 加载 SFace 模型
 *
 * 失败（文件缺失/格式不对）时返回 false，上层会降级为"只检测、不识别"。
 */
bool FaceRecognizer::Load(const std::string &modelPath)
{
    m_recognizerPtr.reset();
    try {
        m_recognizerPtr = cv::FaceRecognizerSF::create(modelPath, "");
    } catch (const cv::Exception &exception) {
        (void)exception;
        m_recognizerPtr.reset();
        return false;
    }
    return !m_recognizerPtr.empty();
}

/** @brief 模型是否加载成功 */
bool FaceRecognizer::IsLoaded() const
{
    return !m_recognizerPtr.empty();
}

/**
 * @brief 提取人脸特征
 *
 * 1) BuildFaceRow：把检测框和关键点打包成 alignCrop 需要的一行；
 * 2) alignCrop：按双眼/鼻尖/嘴角的位置做仿射变换，把脸摆正到 112×112；
 * 3) feature：前向推理得到 128 维向量；
 * 4) normalize：L2 归一化，之后两向量点积就是余弦相似度。
 */
bool FaceRecognizer::Extract(const cv::Mat &imageRef, const FaceBox &boxRef,
                             cv::Mat &featureRef) const
{
    if (m_recognizerPtr.empty() || imageRef.empty()) {
        return false;
    }

    const cv::Mat faceRow = BuildFaceRow(boxRef);
    cv::Mat alignedRef;
    m_recognizerPtr->alignCrop(imageRef, faceRow, alignedRef);
    if (alignedRef.empty()) {
        return false;
    }

    m_recognizerPtr->feature(alignedRef, featureRef);
    if (featureRef.empty()) {
        return false;
    }

    cv::normalize(featureRef, featureRef, 1.0, 0.0, cv::NORM_L2);
    return true;
}

/**
 * @brief 余弦相似度
 *
 * 这两个特征提取时都做过 L2 归一化，所以直接点积即可；
 * 维度不一致返回 -1，避免拿坏数据算出"很像"的假结果。
 */
float FaceRecognizer::CosineSimilarity(const cv::Mat &lhsRef, const cv::Mat &rhsRef)
{
    if (lhsRef.empty() || rhsRef.empty() || lhsRef.total() != rhsRef.total()) {
        return -1.0f;
    }
    return static_cast<float>(lhsRef.dot(rhsRef));
}

/** @brief 特征维度常量 */
int FaceRecognizer::FeatureSize()
{
    return 128;
}

/**
 * @brief 把人脸框打包成 OpenCV 需要的 1×15 行
 *
 * 列顺序必须与 YuNet 输出一致：
 * [x y w h] + [左眼x 左眼y 右眼x 右眼y 鼻尖x 鼻尖y 左嘴角x 左嘴角y 右嘴角x 右嘴角y] + [score]
 */
cv::Mat FaceRecognizer::BuildFaceRow(const FaceBox &boxRef)
{
    cv::Mat faceRow(1, 15, CV_32F);
    float *rowPtr = faceRow.ptr<float>(0);

    rowPtr[0] = boxRef.rect.x;
    rowPtr[1] = boxRef.rect.y;
    rowPtr[2] = boxRef.rect.width;
    rowPtr[3] = boxRef.rect.height;

    for (int pointIndex = 0; pointIndex < 5; ++pointIndex) {
        rowPtr[4 + pointIndex * 2] = boxRef.landmarks[pointIndex].x;
        rowPtr[5 + pointIndex * 2] = boxRef.landmarks[pointIndex].y;
    }
    rowPtr[14] = boxRef.score;

    return faceRow;
}
