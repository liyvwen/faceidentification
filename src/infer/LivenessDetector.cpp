/**
 * @file LivenessDetector.cpp
 * @brief MiniFASNetV2 静默活体检测实现
 *
 * 阅读提示：流程只有 4 步——裁剪、预处理、前向、softmax 取真人概率。
 * 最容易出错的是预处理：官方的 div(255) 被注释掉了，模型期望 0-255 原始像素，
 * 若归一化到 0-1，网络输出会坍缩成常数（见 BuildBlob 的注释）。
 */

#include "infer/LivenessDetector.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>

#include <algorithm>
#include <cmath>
#include <vector>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

namespace
{
constexpr int INPUT_SIZE = 80;       ///< 模型输入边长（80×80）
constexpr int REAL_CLASS_INDEX = 1;  ///< 真人对应的输出下标（官方 3 分类模型）
}

/**
 * @brief 加载 ONNX 模型并固定用 CPU 推理
 *
 * 树莓派没有 CUDA，统一 DNN_TARGET_CPU；OPENCV 后端对 ONNX 兼容性最好。
 */
bool LivenessDetector::Load(const std::string &modelPath)
{
    m_isLoaded = false;
    try {
        m_net = cv::dnn::readNetFromONNX(modelPath);
    } catch (const cv::Exception &exception) {
        qWarning().noquote() << "活体模型加载失败:" << QString::fromStdString(exception.what());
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
bool LivenessDetector::IsLoaded() const
{
    return m_isLoaded;
}

/**
 * @brief 设置通道顺序与调试开关
 */
void LivenessDetector::SetOptions(bool useBgr, bool debugDump)
{
    m_useBgr = useBgr;
    m_isDebugDump = debugDump;
}

/**
 * @brief 只要真人概率的简化接口（内部转调 CheckWithProbs）
 */
bool LivenessDetector::Check(const cv::Mat &imageRef,
                             const FaceBox &boxRef,
                             float cropScale,
                             float &scoreRef,
                             int realClassIndex)
{
    std::array<float, 3> probabilities{};
    return CheckWithProbs(imageRef, boxRef, cropScale, scoreRef, probabilities, realClassIndex);
}

/**
 * @brief 活体推理主流程
 *
 * 1) CropFace：以脸为中心裁剪；
 * 2) BuildBlob：转 float、缩放 80×80、NCHW；
 * 3) forward：得到 3 个 logits；
 * 4) softmax（先减最大值再取 exp，防止指数溢出）；
 * 5) 取 realClassIndex 对应的概率作为"真人分"。
 */
bool LivenessDetector::CheckWithProbs(const cv::Mat &imageRef,
                                      const FaceBox &boxRef,
                                      float cropScale,
                                      float &scoreRef,
                                      std::array<float, 3> &probabilitiesRef,
                                      int realClassIndex)
{
    scoreRef = 0.0f;
    probabilitiesRef = {0.0f, 0.0f, 0.0f};
    if (!m_isLoaded || imageRef.empty()) {
        return false;
    }

    const cv::Mat cropRef = CropFace(imageRef, boxRef.rect, cropScale);
    if (cropRef.empty()) {
        return false;
    }

    if (m_isDebugDump) {
        DumpCrop(cropRef);
    }

    const cv::Mat blobRef = BuildBlob(cropRef);

    cv::Mat outputRef;
    try {
        m_net.setInput(blobRef);
        outputRef = m_net.forward();
    } catch (const cv::Exception &exception) {
        qWarning().noquote() << "活体推理失败:" << QString::fromStdString(exception.what());
        return false;
    }

    if (outputRef.empty() || outputRef.total() < 3) {
        return false;
    }

    // 3 个类别分数 -> softmax 概率
    const float *logitsPtr = outputRef.ptr<float>(0);
    const float maxLogit =
        std::max({logitsPtr[0], logitsPtr[1], logitsPtr[2]});

    float sum = 0.0f;
    for (int classIndex = 0; classIndex < 3; ++classIndex) {
        probabilitiesRef[static_cast<size_t>(classIndex)] =
            std::exp(logitsPtr[classIndex] - maxLogit);
        sum += probabilitiesRef[static_cast<size_t>(classIndex)];
    }
    if (sum <= 0.0f) {
        return false;
    }

    for (float &probabilityRef : probabilitiesRef) {
        probabilityRef /= sum;
    }

    // 配置的下标不合法时回退到官方默认（1 = 真人）
    const int classIndex =
        (realClassIndex >= 0 && realClassIndex < 3) ? realClassIndex : REAL_CLASS_INDEX;
    scoreRef = probabilitiesRef[static_cast<size_t>(classIndex)];
    return true;
}

/**
 * @brief 以人脸为中心裁剪活体区域
 *
 * 计算过程：
 * 1) scale 取 cropScale 和"不超出图像"两者中的较小值；
 * 2) 以人脸中心为中心，按 scale 放大宽高；
 * 3) 若超出左/上边界，整个框平移回图内（保持尺寸，不补边）；
 * 4) 若超出右/下边界，同样平移；
 * 5) 最后做整数化并 clone，保证返回的是独立内存。
 */
cv::Mat LivenessDetector::CropFace(const cv::Mat &imageRef,
                                   const cv::Rect2f &boxRef,
                                   float cropScale)
{
    if (imageRef.empty() || boxRef.width <= 1.0f || boxRef.height <= 1.0f) {
        return cv::Mat();
    }

    // 与官方 generate_patches.py 的 _get_new_box 保持一致：
    // 宽高分别放大 cropScale 倍，并夹紧在图像内（不做补边）
    const float srcW = static_cast<float>(imageRef.cols);
    const float srcH = static_cast<float>(imageRef.rows);

    const float scale = std::min((srcH - 1.0f) / boxRef.height,
                                 std::min((srcW - 1.0f) / boxRef.width, cropScale));

    const float newW = boxRef.width * scale;
    const float newH = boxRef.height * scale;
    const float centerX = boxRef.x + boxRef.width * 0.5f;
    const float centerY = boxRef.y + boxRef.height * 0.5f;

    float left = centerX - newW * 0.5f;
    float top = centerY - newH * 0.5f;
    float right = centerX + newW * 0.5f;
    float bottom = centerY + newH * 0.5f;

    if (left < 0.0f) {
        right -= left;
        left = 0.0f;
    }
    if (top < 0.0f) {
        bottom -= top;
        top = 0.0f;
    }
    if (right > srcW - 1.0f) {
        left -= right - srcW + 1.0f;
        right = srcW - 1.0f;
    }
    if (bottom > srcH - 1.0f) {
        top -= bottom - srcH + 1.0f;
        bottom = srcH - 1.0f;
    }

    const int x = std::max(0, static_cast<int>(left));
    const int y = std::max(0, static_cast<int>(top));
    const int width = std::min(imageRef.cols - x, static_cast<int>(right) - x + 1);
    const int height = std::min(imageRef.rows - y, static_cast<int>(bottom) - y + 1);
    if (width <= 0 || height <= 0) {
        return cv::Mat();
    }

    return imageRef(cv::Rect(x, y, width, height)).clone();
}

/**
 * @brief 预处理成 80×80 的 NCHW blob
 *
 * 关键细节：这里 convertTo(CV_32FC3) 后 scale=1.0，即保留 0-255 的像素值。
 * 官方 PyTorch 预处理里的 div(255) 被作者注释掉了，模型是按 0-255 训练的。
 * 如果这里加上 1/255，网络输出会变成常数，活体分数永远约 0.33，看起来"检测失败"。
 */
cv::Mat LivenessDetector::BuildBlob(const cv::Mat &cropRef) const
{
    // 官方预处理：BGR 原样送入。
    // 注意：官方 functional.to_tensor 里的 div(255) 被作者注释掉了，
    // 模型期望 0-255 原始像素；除以 255 会让网络坍缩成常数输出。
    cv::Mat inputRef;
    if (m_useBgr) {
        inputRef = cropRef;
    } else {
        cv::cvtColor(cropRef, inputRef, cv::COLOR_BGR2RGB);
    }

    cv::Mat floatRef;
    inputRef.convertTo(floatRef, CV_32FC3);

    return cv::dnn::blobFromImage(floatRef, 1.0, cv::Size(INPUT_SIZE, INPUT_SIZE),
                                  cv::Scalar(), false, false);
}

/**
 * @brief 保存一张送进模型的图，方便确认"活体模型到底看到了什么"
 *
 * 限频 1 张/秒，避免刷爆磁盘；文件名带时间，输出到 data/debug/。
 */
void LivenessDetector::DumpCrop(const cv::Mat &cropRef)
{
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (nowMs - m_lastDumpMs < 1000) {
        return;  // 限频，避免刷爆磁盘
    }
    m_lastDumpMs = nowMs;

    cv::Mat resizedRef;
    cv::resize(cropRef, resizedRef, cv::Size(INPUT_SIZE, INPUT_SIZE));

    const QString directory =
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("data/debug"));
    QDir().mkpath(directory);

    const QString filePath =
        QDir(directory).filePath(QStringLiteral("liveness_%1_%2.jpg")
                                     .arg(QDateTime::currentDateTime().toString(
                                         QStringLiteral("HHmmss_zzz")))
                                     .arg(m_debugCounter++));

    if (cv::imwrite(filePath.toStdString(), resizedRef)) {
        qInfo().noquote() << "活体调试图已保存:" << filePath;
    }
}
