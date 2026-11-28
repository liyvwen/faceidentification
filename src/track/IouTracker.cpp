/**
 * @file IouTracker.cpp
 * @brief IoU 跟踪器实现
 *
 * 阅读提示：Update() 分三步，注释里标了 1/2/3：
 * 旧目标找匹配 → 剩余检测建新目标 → 清理掉线太久的旧目标。
 * 这是"每帧都要跑"的轻量代码，没有复杂数学。
 */

#include "track/IouTracker.h"

#include <algorithm>

/**
 * @brief 构造：只保存两个参数
 */
IouTracker::IouTracker(float iouThreshold, int maxMissedFrames)
    : m_iouThreshold(iouThreshold),
      m_maxMissedFrames(maxMissedFrames)
{
}

/**
 * @brief 用当前帧检测结果更新跟踪
 *
 * 贪心匹配的细节：
 * - 对每个旧目标，在所有"尚未被占用"的检测框里挑 IoU 最大的；
 * - 达到阈值才算匹配上，更新框位置、清零丢失计数、hitFrames+1；
 * - 匹配不上则 missedFrames+1（目标可能暂时被遮挡或已离开）。
 *
 * 注意：这是一个简化实现，不保证全局最优，但人脸场景下足够稳定。
 */
std::vector<TrackState> IouTracker::Update(std::vector<FaceBox> &detectionsRef)
{
    //创建n个元素初始化为false
    std::vector<bool> isDetectionMatched(detectionsRef.size(), false);

    // 1. 已存在的目标优先关联
    for (TrackState &trackRef : m_tracks) {
        int bestIndex = -1;
        float bestIou = m_iouThreshold;

        for (size_t index = 0; index < detectionsRef.size(); ++index) {
            if (isDetectionMatched[index]) {
                continue;
            }
            //交并比
            /**
             * 一句话：两个框重叠得有多厉害，用「重叠部分的面积」除以「两个框合起来的总面积」。
             这个词你其实在评测指标里见过类似的（目标检测的 mAP 就是用 IoU 判定的），这里它被拿来干另一件事：判断前后两帧里的是不是同一张脸
             * 
             */
            const float iou = ComputeIou(trackRef.rect, detectionsRef[index].rect);
            if (iou > bestIou) {
                bestIou = iou;
                bestIndex = static_cast<int>(index);
            }
        }

        if (bestIndex >= 0) {
            // 匹配成功：沿用旧 trackId，让识别状态能延续
            isDetectionMatched[static_cast<size_t>(bestIndex)] = true;
            trackRef.rect = detectionsRef[static_cast<size_t>(bestIndex)].rect;
            trackRef.missedFrames = 0;
            ++trackRef.hitFrames;
            detectionsRef[static_cast<size_t>(bestIndex)].trackId = trackRef.trackId;
        } else {
            ++trackRef.missedFrames;
        }
    }

    // 2. 未被关联的检测创建新目标
    for (size_t index = 0; index < detectionsRef.size(); ++index) {
        if (isDetectionMatched[index]) {
            continue;
        }

        TrackState track;
        track.trackId = m_nextTrackId++;
        track.rect = detectionsRef[index].rect;
        track.hitFrames = 1;
        detectionsRef[index].trackId = track.trackId;
        m_tracks.push_back(track);
    }

    // 3. 清理长时间丢失的目标
    // 这些目标的 trackId 不会再出现在检测结果里，对应的识别状态由 InferenceWorker 超时回收
    m_tracks.erase(std::remove_if(m_tracks.begin(), m_tracks.end(),
                                  [this](const TrackState &trackRef) {
                                      return trackRef.missedFrames > m_maxMissedFrames;
                                  }),
                   m_tracks.end());

    return m_tracks;
}

/**
 * @brief 清空跟踪状态
 */
void IouTracker::Reset()
{
    m_tracks.clear();
    m_nextTrackId = 1;
}

/**
 * @brief 计算 IoU
 *
 * 先求两框交集：左/上取最大值，右/下取最小值；
 * 交集宽高为负说明不相交，用 max(0,...) 兜住；
 * 并集 = 面积A + 面积B - 交集；并集为 0 时返回 0，避免除零。
 */
float IouTracker::ComputeIou(const cv::Rect2f &lhsRef, const cv::Rect2f &rhsRef)
{
    // 求交集：左边界取两个框「更靠右」的那个 → max
    const float interLeft = std::max(lhsRef.x, rhsRef.x);
    const float interTop = std::max(lhsRef.y, rhsRef.y);
    // 求交集：右边界取两个框「更靠左」的那个 → min
    const float interRight = std::min(lhsRef.x + lhsRef.width, rhsRef.x + rhsRef.width);
    const float interBottom = std::min(lhsRef.y + lhsRef.height, rhsRef.y + rhsRef.height);
    // 不相交时右边界会跑到左边界左边，相减为负 → 用 max(0,...) 归零
    const float interWidth = std::max(0.0f, interRight - interLeft);
    const float interHeight = std::max(0.0f, interBottom - interTop);
    const float interArea = interWidth * interHeight;
    // 并集 = 面积A + 面积B − 交集（交集被加了两次，减掉一次）
    const float unionArea = lhsRef.width * lhsRef.height + rhsRef.width * rhsRef.height - interArea;
    if (unionArea <= 0.0f) {
        return 0.0f; // 保护：零面积框或退化框，避免除零
    }
    // ←  IoU 
    return interArea / unionArea;
}
