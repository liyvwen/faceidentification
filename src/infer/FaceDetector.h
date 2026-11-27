/**
 * @file FaceDetector.h
 * @brief YuNet 人脸检测封装
 *
 * 阅读提示：OpenCV 自带 FaceDetectorYN（YuNet 模型），本类只负责三件事：
 * 加载模型、把输入图缩放到固定尺寸、把输出矩阵翻译成 FaceBox。
 * 它只回答"脸在哪"，不回答"这是谁"（认人由 FaceRecognizer + FaceDatabase 负责）。
 */

#pragma once

#include <string>
#include <vector>

#include <opencv2/objdetect/face.hpp>

#include "infer/FaceTypes.h"

/**
 * @brief YuNet 人脸检测器
 *
 * 输出每张脸：人脸框 + 5 个关键点 + 置信度。
 * 关键点后面会用于 SFace 的人脸对齐和活体裁剪。
 */
class FaceDetector
{
public:
    /**
     * @brief 加载 ONNX 模型
     * @param modelPath 模型绝对路径
     * @param inputSize 网络输入尺寸（320×320 为速度/精度平衡点）
     * @param scoreThreshold 检测置信度阈值（低置信度的框不输出）
     * @param nmsThreshold NMS 阈值（合并重叠框，0.3 比较严格）
     * @return 成功返回 true；模型损坏或路径错误时返回 false
     */
    bool Load(const std::string &modelPath,
              const cv::Size &inputSize,
              float scoreThreshold,
              float nmsThreshold);

    /**
     * @brief 模型是否已加载
     */
    bool IsLoaded() const;

    /**
     * @brief 检测一帧里的所有人脸
     * @param imageRef BGR 原图（任意分辨率，内部会缩放到 inputSize）
     * @return 人脸列表，坐标已换算回原图坐标系
     */
    std::vector<FaceBox> Detect(const cv::Mat &imageRef);

    /**
     * @brief 获取最近一次检测的原始 N×15 矩阵（原图坐标）
     *
     * 每行 15 列：x y w h + 5 组关键点(x,y) + score。
     * 保留它是为了调试/对齐裁剪时能直接交给 OpenCV 的 FaceRecognizerSF::alignCrop。
     */
    cv::Mat LastRawRows() const;

private:
    cv::Ptr<cv::FaceDetectorYN> m_detectorPtr;   ///< OpenCV 的 YuNet 检测器；空表示未加载
    cv::Size m_inputSize{320, 320};              ///< 网络固定输入尺寸
    cv::Mat m_lastRawRows;                       ///< 最近一次检测的原始输出（已换算到原图坐标）
};
