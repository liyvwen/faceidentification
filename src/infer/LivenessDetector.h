/**
 * @file LivenessDetector.h
 * @brief MiniFASNetV2 静默活体检测
 *
 * 阅读提示：活体检测回答的是"镜头前是真人，还是一张照片/一块屏幕？"
 * 它是考勤写入前的最后一道关卡：识别出是谁之后，还要活体通过才记考勤。
 * 所谓"静默"是指不需要用户配合（不用眨眼、摇头），单帧就能判断。
 */

#pragma once

#include <array>
#include <string>

#include <QtGlobal>

#include <opencv2/core.hpp>
#include <opencv2/dnn.hpp>

#include "infer/FaceTypes.h"

/**
 * @brief 单目静默活体检测器
 *
 * 输入为人脸框放大 2.7 倍后的 80×80 区域，输出 3 类概率（官方模型的
 * 下标 1 是真人，0/2 是各类攻击）。放大倍数是训练时就定死的，不能随意改。
 *
 * 注意：cv::dnn::Net 不可跨线程共享，每个使用方（推理线程、录入窗口）
 * 各自持有一个实例。
 */
class LivenessDetector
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
     * @brief 设置调试选项（需在 Load 之后、Check 之前调用）
     * @param useBgr true 时按 BGR 送入模型（默认按训练使用 RGB）
     * @param debugDump true 时把送入模型的 80×80 裁剪图保存到 data/debug/
     */
    void SetOptions(bool useBgr, bool debugDump);

    /**
     * @brief 评估一张人脸的活体分数（只要真人概率）
     * @param imageRef BGR 原图
     * @param boxRef 人脸检测结果（坐标位于原图）
     * @param cropScale 人脸框放大倍数（训练时为 2.7）
     * @param scoreRef 输出真人概率 [0,1]
     * @param realClassIndex 真人对应的输出下标
     * @return 评估成功返回 true
     */
    bool Check(const cv::Mat &imageRef,
               const FaceBox &boxRef,
               float cropScale,
               float &scoreRef,
               int realClassIndex = 1);

    /**
     * @brief 评估活体并输出三类概率（调试/标定阈值时用）
     * @param probabilitiesRef 输出三类概率（顺序：0,1,2）
     * @param realClassIndex 真人对应的输出下标
     */
    bool CheckWithProbs(const cv::Mat &imageRef,
                        const FaceBox &boxRef,
                        float cropScale,
                        float &scoreRef,
                        std::array<float, 3> &probabilitiesRef,
                        int realClassIndex = 1);

private:
    /**
     * @brief 以人脸为中心裁剪正方形区域
     *
     * 与官方训练脚本 generate_patches.py 的 _get_new_box 保持一致：
     * 宽高分别放大 cropScale 倍，并整体夹紧在图像内（越界就平移，不补边）。
     */
    static cv::Mat CropFace(const cv::Mat &imageRef, const cv::Rect2f &boxRef, float cropScale);

    /**
     * @brief 预处理为网络输入 blob（RGB/BGR、不除 255、NCHW、80×80）
     */
    cv::Mat BuildBlob(const cv::Mat &cropRef) const;

    /**
     * @brief 调试：保存送入模型的裁剪图（限频 1 张/秒）
     */
    void DumpCrop(const cv::Mat &cropRef);

    cv::dnn::Net m_net;                ///< OpenCV DNN 网络
    bool m_isLoaded = false;           ///< 模型是否可用
    bool m_useBgr = false;             ///< 是否保持 BGR（false 时转 RGB）
    bool m_isDebugDump = false;        ///< 是否保存调试裁剪图
    int m_debugCounter = 0;            ///< 调试图文件序号
    qint64 m_lastDumpMs = 0;           ///< 上次保存调试图的时间，用于限频
};
