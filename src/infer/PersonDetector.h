/**
 * @file PersonDetector.h
 * @brief NanoDet-Plus 人体检测（只取 person 类），用于人脸链路闸门
 *
 * 阅读提示：这是"省电开关"的一部分，不是识别主线。
 * 它只在画面里找"人形"，不找人脸。没人时推理线程就跳过昂贵的人脸检测/特征提取。
 * 如果 config.ini 里 gate/enabled=false，整个类不会被使用。
 */

#pragma once

#include <string>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/dnn.hpp>

/**
 * @brief 人体检测器
 *
 * OpenCV DNN 运行 OpenCV Zoo 的 NanoDet-Plus-416，输出原图坐标系的人形框。
 * COCO 80 类中只关心下标 0（person）。
 */
class PersonDetector
{
public:
    /**
     * @brief 加载 ONNX 模型
     * @param modelPath 模型绝对路径
     * @param scoreThreshold 置信度阈值（低于它的候选框丢弃）
     * @param nmsThreshold NMS 阈值（合并同一人的多个重叠框）
     */
    bool Load(const std::string &modelPath, float scoreThreshold, float nmsThreshold);

    /**
     * @brief 模型是否已加载
     */
    bool IsLoaded() const;

    /**
     * @brief 检测画面中的人体
     * @param imageRef BGR 原图
     * @return 原图坐标系的人形框（已过滤非 person 类、已做 NMS）
     */
    std::vector<cv::Rect2f> Detect(const cv::Mat &imageRef);

    /**
     * @brief 统计画面中的人数（Detect 结果的数量）
     */
    int CountPersons(const cv::Mat &imageRef);

private:
    /**
     * @brief 等比缩放到 416×416 并居中填充黑边（letterbox）
     * @param padRef 输出：缩略图在画布里的左上偏移
     * @param ratioRef 输出：缩放后宽高与原图的比值
     *
     * 返回的 pad/ratio 用于把检测框从 416 坐标换算回原图坐标。
     */
    static cv::Mat Letterbox(const cv::Mat &imageRef,
                             cv::Point &padRef,
                             cv::Point2f &ratioRef);

    /**
     * @brief 解码单个特征层（只取 person 类）
     *
     * NanoDet 是 anchor-free 的：每个网格点预测"到框四边的距离"，
     * 但存的是 4×8 个分箱 logits，需要 softmax 求期望距离。
     * @param clsRef 分类输出 [1, N, 80]
     * @param bboxRef 回归输出 [1, N, 32]
     * @param stride 该层的下采样倍数（8/16/32）
     * @param boxesRef/scoresRef 追加解码出的框和分数
     */
    static void DecodeLevel(const cv::Mat &clsRef,
                            const cv::Mat &bboxRef,
                            int stride,
                            float threshold,
                            std::vector<cv::Rect> &boxesRef,
                            std::vector<float> &scoresRef);

    cv::dnn::Net m_net;                ///< OpenCV DNN 网络
    float m_scoreThreshold = 0.35f;    ///< 置信度阈值
    float m_nmsThreshold = 0.6f;       ///< NMS 阈值
    bool m_isLoaded = false;           ///< 模型是否可用
};
