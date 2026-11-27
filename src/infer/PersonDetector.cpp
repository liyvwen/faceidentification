/**
 * @file PersonDetector.cpp
 * @brief NanoDet-Plus 人体检测实现
 *
 * 阅读提示：这是全项目最"算法向"的文件。如果你只想懂业务流程，可以跳过；
 * 只需知道：Detect() 输入原图，输出若干人体框，没人时返回空列表。
 * 想深入时重点看三件事——letterbox 预处理、多尺度输出配对、分箱距离解码。
 */

#include "infer/PersonDetector.h"

#include <QDebug>

#include <algorithm>
#include <cmath>
#include <map>

#include <opencv2/imgproc.hpp>

namespace
{
constexpr int INPUT_SIZE = 416;      ///< 模型输入边长
constexpr int NUM_CLASSES = 80;      ///< COCO 类别数（第 0 类是 person）
constexpr int REG_MAX = 7;           ///< 回归分箱数（4*(REG_MAX+1)=32）
constexpr int BINS = REG_MAX + 1;    ///< 每条边 8 个分箱
constexpr int PERSON_CLASS_INDEX = 0;///< person 在 COCO 类别中的下标
}

/**
 * @brief 加载人体模型
 *
 * 只是为了闸门降耗，加载失败不应影响主流程；调用方会降级为"人脸链路常开"。
 */
bool PersonDetector::Load(const std::string &modelPath,
                          float scoreThreshold,
                          float nmsThreshold)
{
    m_isLoaded = false;
    m_scoreThreshold = scoreThreshold;
    m_nmsThreshold = nmsThreshold;

    try {
        m_net = cv::dnn::readNetFromONNX(modelPath);
    } catch (const cv::Exception &exception) {
        qWarning().noquote() << "人体检测模型加载失败:"
                             << QString::fromStdString(exception.what());
        return false;
    }

    if (m_net.empty()) {
        return false;
    }

    m_net.setPreferableBackend(cv::dnn::DNN_BACKEND_OPENCV);
    m_net.setPreferableTarget(cv::dnn::DNN_TARGET_CPU);
    m_isLoaded = true;
    return true;
}

/** @brief 模型是否可用 */
bool PersonDetector::IsLoaded() const
{
    return m_isLoaded;
}

/** @brief 画面中的人数（闸门只需要"有没有人/几个人"） */
int PersonDetector::CountPersons(const cv::Mat &imageRef)
{
    return static_cast<int>(Detect(imageRef).size());
}

/**
 * @brief 人体检测主流程
 *
 * 1) letterbox 到 416×416（保持比例，黑边填充）；
 * 2) BGR→RGB，按 ImageNet 均值方差归一化；
 * 3) 前向得到多尺度输出，按特征图尺寸成对匹配"分类头(80通道)"与"回归头(32通道)"；
 * 4) 每层解码出候选框，合并后统一做 NMS；
 * 5) 把框从 416 坐标换算回原图坐标，并裁剪到图像范围内。
 */
std::vector<cv::Rect2f> PersonDetector::Detect(const cv::Mat &imageRef)
{
    std::vector<cv::Rect2f> results;
    if (!m_isLoaded || imageRef.empty()) {
        return results;
    }

    cv::Point pad;
    cv::Point2f ratio;
    const cv::Mat canvasRef = Letterbox(imageRef, pad, ratio);

    // 官方预处理：BGR→RGB，按通道做 (x - mean) / std
    cv::Mat rgbRef;
    cv::cvtColor(canvasRef, rgbRef, cv::COLOR_BGR2RGB);

    cv::Mat floatRef;
    rgbRef.convertTo(floatRef, CV_32FC3);

    const double meanValues[3] = {103.53, 116.28, 123.675};
    const double stdValues[3] = {57.375, 57.12, 58.395};

    std::vector<cv::Mat> channels;
    cv::split(floatRef, channels);
    for (int channelIndex = 0; channelIndex < 3; ++channelIndex) {
        cv::Mat &channelRef = channels[static_cast<size_t>(channelIndex)];
        channelRef = (channelRef - meanValues[channelIndex]) / stdValues[channelIndex];
    }
    cv::merge(channels, floatRef);

    const cv::Mat blobRef = cv::dnn::blobFromImage(
        floatRef, 1.0, cv::Size(INPUT_SIZE, INPUT_SIZE), cv::Scalar(), false, false);

    m_net.setInput(blobRef);

    std::vector<cv::Mat> outputs;
    try {
        m_net.forward(outputs, m_net.getUnconnectedOutLayersNames());
    } catch (const cv::Exception &exception) {
        qWarning().noquote() << "人体检测推理失败:"
                             << QString::fromStdString(exception.what());
        return results;
    }

    // 按特征图尺寸配对分类/回归输出：80 通道为分类，32 通道为回归
    // 3 个尺度（stride 8/16/32）各自输出一对 [1,N,C] 张量
    struct LevelOutput
    {
        cv::Mat cls;      ///< 分类头
        cv::Mat bbox;     ///< 回归头
        int stride = 0;   ///< 下采样倍数
    };
    std::map<int, LevelOutput> levels;

    for (const cv::Mat &outputRef : outputs) {
        if (outputRef.dims != 3 || outputRef.size[0] != 1) {
            continue;
        }
        const int count = outputRef.size[1];          // 网格点数量
        const int channelsCount = outputRef.size[2];  // 通道数
        const int featureSize =
            static_cast<int>(std::round(std::sqrt(static_cast<double>(count))));
        if (featureSize <= 0) {
            continue;
        }

        LevelOutput &levelRef = levels[featureSize];
        levelRef.stride = INPUT_SIZE / featureSize;
        if (channelsCount == NUM_CLASSES) {
            levelRef.cls = outputRef;
        } else if (channelsCount == 4 * BINS) {
            levelRef.bbox = outputRef;
        }
    }

    std::vector<cv::Rect> boxes;
    std::vector<float> scores;

    // 每层各自解码，之后所有层一起 NMS
    for (const auto &pairRef : levels) {
        const LevelOutput &levelRef = pairRef.second;
        if (levelRef.cls.empty() || levelRef.bbox.empty() || levelRef.stride <= 0) {
            continue;
        }
        DecodeLevel(levelRef.cls, levelRef.bbox, levelRef.stride,
                    m_scoreThreshold, boxes, scores);
    }

    std::vector<int> indices;
    if (!boxes.empty()) {
        cv::dnn::NMSBoxes(boxes, scores, m_scoreThreshold, m_nmsThreshold, indices);
    }

    // 416 画布坐标 -> 去黑边 -> 按缩放比还原 -> 裁剪到原图
    for (int index : indices) {
        const cv::Rect &boxRef = boxes[static_cast<size_t>(index)];
        const float x1 = (boxRef.x - pad.x) / ratio.x;
        const float y1 = (boxRef.y - pad.y) / ratio.y;
        const float x2 = (boxRef.x + boxRef.width - pad.x) / ratio.x;
        const float y2 = (boxRef.y + boxRef.height - pad.y) / ratio.y;

        const float clippedX1 = std::max(0.0f, std::min(x1, static_cast<float>(imageRef.cols - 1)));
        const float clippedY1 = std::max(0.0f, std::min(y1, static_cast<float>(imageRef.rows - 1)));
        const float clippedX2 = std::max(0.0f, std::min(x2, static_cast<float>(imageRef.cols - 1)));
        const float clippedY2 = std::max(0.0f, std::min(y2, static_cast<float>(imageRef.rows - 1)));
        if (clippedX2 <= clippedX1 || clippedY2 <= clippedY1) {
            continue;
        }
        results.emplace_back(clippedX1, clippedY1,
                             clippedX2 - clippedX1, clippedY2 - clippedY1);
    }

    return results;
}

/**
 * @brief 等比缩放 + 居中黑边
 *
 * 例如 1280×720 -> 416×234，上下各补 91 像素黑边。
 * pad 和 ratio 会返回给调用方，用于坐标反算。
 */
cv::Mat PersonDetector::Letterbox(const cv::Mat &imageRef,
                                  cv::Point &padRef,
                                  cv::Point2f &ratioRef)
{
    const float ratio = std::min(static_cast<float>(INPUT_SIZE) / static_cast<float>(imageRef.cols),
                                 static_cast<float>(INPUT_SIZE) / static_cast<float>(imageRef.rows));
    const int newWidth = cvRound(static_cast<float>(imageRef.cols) * ratio);
    const int newHeight = cvRound(static_cast<float>(imageRef.rows) * ratio);

    cv::Mat resizedRef;
    cv::resize(imageRef, resizedRef, cv::Size(newWidth, newHeight));

    const int left = (INPUT_SIZE - newWidth) / 2;
    const int top = (INPUT_SIZE - newHeight) / 2;

    cv::Mat canvasRef(INPUT_SIZE, INPUT_SIZE, CV_8UC3, cv::Scalar(0, 0, 0));
    resizedRef.copyTo(canvasRef(cv::Rect(left, top, newWidth, newHeight)));

    padRef = cv::Point(left, top);
    ratioRef = cv::Point2f(static_cast<float>(newWidth) / static_cast<float>(imageRef.cols),
                           static_cast<float>(newHeight) / static_cast<float>(imageRef.rows));
    return canvasRef;
}

/**
 * @brief 解码一个特征层
 *
 * 枚举每个网格点：
 * 1) 取 person 类分数，低于阈值直接跳过；
 * 2) 四个边各 8 个分箱 logits，softmax 得到"距离落在各分箱的概率"，
 *    再求期望（Σ bin*prob）* stride，得到像素距离；
 * 3) 网格中心 ± 四边距离 = 框的左上/右下；
 * 4) 裁剪到 416 画布内，宽高为正才加入候选列表。
 */
void PersonDetector::DecodeLevel(const cv::Mat &clsRef,
                                 const cv::Mat &bboxRef,
                                 int stride,
                                 float threshold,
                                 std::vector<cv::Rect> &boxesRef,
                                 std::vector<float> &scoresRef)
{
    const int count = clsRef.size[1];
    const int featureSize =
        static_cast<int>(std::round(std::sqrt(static_cast<double>(count))));
    if (featureSize <= 0) {
        return;
    }

    // 输出为 3 维 [1, N, C]，用 ptr(float) 取 0 号切片
    const float *clsPtr = clsRef.ptr<float>(0, 0);
    const float *bboxPtr = bboxRef.ptr<float>(0, 0);
    const float halfStride = 0.5f * static_cast<float>(stride - 1);

    for (int index = 0; index < count; ++index) {
        const float score =
            clsPtr[static_cast<size_t>(index) * NUM_CLASSES + PERSON_CLASS_INDEX];
        if (score < threshold) {
            continue;
        }

        float distances[4] = {0.0f, 0.0f, 0.0f, 0.0f};   // 网格中心到左/上/右/下边的距离
        for (int side = 0; side < 4; ++side) {
            const float *logits =
                bboxPtr + static_cast<size_t>(index) * (4 * BINS) + static_cast<size_t>(side) * BINS;

            // 数值稳定的 softmax：先减最大值
            float maxLogit = logits[0];
            for (int bin = 1; bin < BINS; ++bin) {
                maxLogit = std::max(maxLogit, logits[bin]);
            }

            float exponential[BINS];
            float sum = 0.0f;
            for (int bin = 0; bin < BINS; ++bin) {
                exponential[bin] = std::exp(logits[bin] - maxLogit);
                sum += exponential[bin];
            }
            if (sum <= 0.0f) {
                continue;
            }

            float expected = 0.0f;
            for (int bin = 0; bin < BINS; ++bin) {
                expected += static_cast<float>(bin) * exponential[bin] / sum;
            }
            distances[side] = expected * static_cast<float>(stride);
        }

        // 网格点中心坐标
        const int row = index / featureSize;
        const int column = index % featureSize;
        const float centerX = static_cast<float>(column * stride) + halfStride;
        const float centerY = static_cast<float>(row * stride) + halfStride;

        float x1 = centerX - distances[0];
        float y1 = centerY - distances[1];
        float x2 = centerX + distances[2];
        float y2 = centerY + distances[3];

        x1 = std::max(0.0f, x1);
        y1 = std::max(0.0f, y1);
        x2 = std::min(static_cast<float>(INPUT_SIZE), x2);
        y2 = std::min(static_cast<float>(INPUT_SIZE), y2);
        if (x2 <= x1 || y2 <= y1) {
            continue;
        }

        boxesRef.emplace_back(cvRound(x1), cvRound(y1),
                              cvRound(x2 - x1), cvRound(y2 - y1));
        scoresRef.push_back(score);
    }
}
