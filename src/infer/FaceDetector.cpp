/**
 * @file FaceDetector.cpp
 * @brief YuNet 人脸检测实现
 *
 * 阅读提示：最容易看晕的是"坐标换算"。
 * 网络在 320×320 的缩略图上找脸，但我们要在 1280×720 的原图上画框，
 * 所以检测完要把 x/y/宽/高/关键点按缩放比例乘回去（见 Detect 里的 scaleX/scaleY）。
 */

#include "infer/FaceDetector.h"

#include <opencv2/imgproc.hpp>

/**
 * @brief 创建 YuNet 检测器
 *
 * OpenCV 的 create 在模型文件损坏时会抛异常，这里捕获后返回 false，
 * 让上层走"模型加载失败"的分支，而不是直接崩溃。
 */
bool FaceDetector::Load(const std::string &modelPath,
                        const cv::Size &inputSize,
                        float scoreThreshold,
                        float nmsThreshold)
{
    m_inputSize = inputSize;
    m_detectorPtr.reset();

    try {
        m_detectorPtr = cv::FaceDetectorYN::create(
            modelPath, "", m_inputSize, scoreThreshold, nmsThreshold, 5000);
    } catch (const cv::Exception &exception) {
        (void)exception;
        m_detectorPtr.reset();
        return false;
    }

    return !m_detectorPtr.empty();
}

/** @brief 模型是否加载成功 */
bool FaceDetector::IsLoaded() const
{
    return !m_detectorPtr.empty();
}

/**
 * @brief 检测人脸并换算回原图坐标
 *
 * 处理步骤：
 * 1) 缩放到 320×320（不缩放会让动态输入模型直接跑 1280×720，慢 10 倍以上）；
 * 2) 调 detect，得到 N×15 矩阵：x y w h | 5 组关键点 | score；
 * 3) 把前 4 列和 10 个关键点坐标乘回缩放比例；
 * 4) 逐行组装成 FaceBox（宽或高 ≤0 的坏行跳过）。
 */
std::vector<FaceBox> FaceDetector::Detect(const cv::Mat &imageRef)
{
    m_lastRawRows.release();

    std::vector<FaceBox> boxes;
    if (m_detectorPtr.empty() || imageRef.empty()) {
        return boxes;
    }

    // 必须由调用方缩放到固定输入尺寸：FaceDetectorYN 在动态输入模型下会把网络
    // 实际分辨率拉到输入图大小，1280×720 输入会慢 10 倍以上。
    cv::Mat resizedRef;
    if (imageRef.size() == m_inputSize) {
        resizedRef = imageRef;
    } else {
        cv::resize(imageRef, resizedRef, m_inputSize);
    }

    cv::Mat rawRows;
    m_detectorPtr->setInputSize(m_inputSize);
    m_detectorPtr->detect(resizedRef, rawRows);
    if (rawRows.empty()) {
        return boxes;
    }

    // 检测结果位于输入尺寸坐标系，映射回原图
    const float scaleX = static_cast<float>(imageRef.cols) / static_cast<float>(m_inputSize.width);
    const float scaleY = static_cast<float>(imageRef.rows) / static_cast<float>(m_inputSize.height);

    // 深拷贝后原地修改，保证 LastRawRows() 返回的也是原图坐标
    m_lastRawRows = rawRows.clone();
    for (int rowIndex = 0; rowIndex < m_lastRawRows.rows; ++rowIndex) {
        float *rowPtr = m_lastRawRows.ptr<float>(rowIndex);
        rowPtr[0] *= scaleX;
        rowPtr[1] *= scaleY;
        rowPtr[2] *= scaleX;
        rowPtr[3] *= scaleY;
        for (int pointIndex = 0; pointIndex < 5; ++pointIndex) {
            rowPtr[4 + pointIndex * 2] *= scaleX;
            rowPtr[5 + pointIndex * 2] *= scaleY;
        }
    }

    boxes.reserve(static_cast<size_t>(m_lastRawRows.rows));

    // 每行 15 列：x y w h | 5 组关键点 (x,y) | score
    // 注意：FaceDetectorYN 输出的是左上角 + 宽高，不是 x1y1x2y2
    for (int rowIndex = 0; rowIndex < m_lastRawRows.rows; ++rowIndex) {
        const float *rowPtr = m_lastRawRows.ptr<float>(rowIndex);
        if (rowPtr[2] <= 0.0f || rowPtr[3] <= 0.0f) {
            continue;
        }

        FaceBox box;
        box.rect = cv::Rect2f(rowPtr[0], rowPtr[1], rowPtr[2], rowPtr[3]);
        for (int pointIndex = 0; pointIndex < 5; ++pointIndex) {
            box.landmarks[pointIndex] =
                cv::Point2f(rowPtr[4 + pointIndex * 2], rowPtr[5 + pointIndex * 2]);
        }
        box.score = rowPtr[14];
        boxes.push_back(box);
    }

    return boxes;
}

/**
 * @brief 返回最近一次检测的原始 N×15 矩阵（原图坐标）
 *
 * 返回的是 cv::Mat 浅拷贝（共享数据），仅用于调试或对齐裁剪。
 */
cv::Mat FaceDetector::LastRawRows() const
{
    return m_lastRawRows;
}
