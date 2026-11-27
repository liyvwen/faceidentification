/**
 * @file IouTracker.h
 * @brief 基于 IoU 贪心匹配的轻量跟踪器
 *
 * 阅读提示：跟踪解决的问题是——"这一帧检测到的脸，和上一帧的是不是同一个人？"
 * 有了稳定的 trackId，推理线程就能把多帧的识别结果累加成"投票"，
 * 而不是每帧都从零开始认人。
 *
 * 这里的算法很简单：前后两帧的人脸框重叠度（IoU）够大，就认为是同一个目标。
 * 不涉及卡尔曼滤波、不预测运动，够用且几乎不耗 CPU。
 */

#pragma once

#include <vector>

#include "infer/FaceTypes.h"

/**
 * @brief 单个跟踪目标的状态
 */
struct TrackState
{
    int trackId = 0;        ///< 目标编号（程序内自增，从 1 开始）
    cv::Rect2f rect;        ///< 最近一次匹配到的人脸框
    int missedFrames = 0;   ///< 连续未匹配帧数（超过上限就删除）
    int hitFrames = 0;      ///< 累计匹配帧数（可用来判断目标是否稳定）
};

/**
 * @brief IoU 跟踪器
 *
 * 用于在检测帧之间维持目标 ID，避免每帧都重新识别。
 * 匹配策略：旧的每个目标找当前帧里 IoU 最大且未被占用的检测框（贪心），
 * 剩下的检测框新建目标，长期匹配不上的旧目标删除。
 */
class IouTracker
{
public:
    /**
     * @brief 构造函数
     * @param iouThreshold 关联所需的最小 IoU（0.3 表示重叠 30% 就算同一人）
     * @param maxMissedFrames 连续丢失多少帧后删除目标
     */
    explicit IouTracker(float iouThreshold = 0.3f, int maxMissedFrames = 15);

    /**
     * @brief 用当前帧检测结果更新跟踪状态
     * @param detectionsRef 检测结果，函数内会回填每张脸的 trackId
     * @return 更新后的跟踪列表（含刚被删除判断前的存活目标）
     */
    std::vector<TrackState> Update(std::vector<FaceBox> &detectionsRef);

    /**
     * @brief 清空所有跟踪状态，编号从 1 重新开始
     *
     * 重新加载模型/重启推理时调用，避免旧编号残留。
     */
    void Reset();

private:
    /**
     * @brief 计算两个矩形的交并比（Intersection over Union）
     *
     * IoU = 交集面积 / 并集面积，范围 0-1；1 表示完全重合。
     */
    static float ComputeIou(const cv::Rect2f &lhsRef, const cv::Rect2f &rhsRef);

    float m_iouThreshold;        ///< 关联阈值
    int m_maxMissedFrames;       ///< 丢失容忍帧数
    int m_nextTrackId = 1;       ///< 下一个可用编号
    std::vector<TrackState> m_tracks; ///< 当前存活的跟踪目标
};
