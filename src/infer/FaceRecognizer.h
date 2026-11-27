/**
 * @file FaceRecognizer.h
 * @brief SFace 人脸特征提取封装
 *
 * 阅读提示：识别的本质是"把脸变成一串数，再比较两串数的相似度"。
 * SFace 把对齐后的人脸变成 128 个浮点数（特征向量），同一张脸不同角度
 * 得到的向量很接近，不同人则差得远。数据库里存的就是这 128 个数，不存照片。
 *
 * 调用链：FaceRecognizer::Extract → 得到特征 → FaceDatabase::Search → 得到姓名。
 */

#pragma once

#include <string>

#include <opencv2/objdetect/face.hpp>

#include "infer/FaceTypes.h"

/**
 * @brief SFace 人脸特征提取器
 *
 * 输出 1×128 的 L2 归一化特征向量，余弦相似度可直接用点积计算。
 * 归一化之后，点积 = 余弦相似度，省掉除法。
 */
class FaceRecognizer
{
public:
    /**
     * @brief 加载 ONNX 模型
     * @param modelPath 模型绝对路径
     * @return 成功返回 true
     */
    bool Load(const std::string &modelPath);

    /**
     * @brief 模型是否已加载
     */
    bool IsLoaded() const;

    /**
     * @brief 提取单张人脸的特征
     *
     * 内部先根据 5 个关键点把人脸"摆正"（alignCrop），再送网络提特征。
     * 侧脸/模糊/太小的人脸得到的特征不可靠，所以调用前应先过质量检查。
     * @param imageRef BGR 原图
     * @param boxRef 人脸检测结果（坐标位于原图）
     * @param featureRef 输出 1×128 CV_32F，已 L2 归一化
     * @return 成功返回 true
     */
    bool Extract(const cv::Mat &imageRef, const FaceBox &boxRef, cv::Mat &featureRef) const;

    /**
     * @brief 余弦相似度（两个已归一化特征直接点积）
     * @return 相似度，范围约 [-1, 1]；同一人通常 > 0.45
     */
    static float CosineSimilarity(const cv::Mat &lhsRef, const cv::Mat &rhsRef);

    /**
     * @brief 特征维度（SFace 固定 128）
     */
    static int FeatureSize();

private:
    /**
     * @brief 由检测结果构造 1×15 的人脸行（x y w h + 5 关键点 + score）
     *
     * OpenCV 的 alignCrop 接口要求这种行格式；这里把 FaceBox 重新打包。
     */
    static cv::Mat BuildFaceRow(const FaceBox &boxRef);

    cv::Ptr<cv::FaceRecognizerSF> m_recognizerPtr;   ///< OpenCV 的 SFace 封装；空表示未加载
};
