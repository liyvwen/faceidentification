/**
 * @file EnrollDialog.cpp
 * @brief 人员录入对话框实现
 *
 * 阅读提示：最关键的是 Click_captureSampleButton()——它把"能不能录"的规则
 * 全串起来了：人脸存在 → 尺寸/清晰度/正脸 → 活体 → 提特征。
 * 想改录入门槛，去 config.ini 的 [enroll] 节，不用改这里。
 */

#include "ui/EnrollDialog.h"

#include <QDateTime>
#include <QDebug>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

#include <opencv2/imgproc.hpp>

#include "app/AppConfig.h"
#include "db/FaceDatabase.h"
#include "infer/FaceQuality.h"
#include "ui/VideoCanvas.h"

namespace
{
constexpr qint64 HINT_INTERVAL_MS = 200;  ///< 质量提示刷新间隔（每帧都刷会闪）
}

/**
 * @brief 构造
 *
 * 模型加载失败的三种情况：
 * - 特征模型缺失 -> 不能采集（没法生成特征）；
 * - 配置开启了活体但模型缺失 -> 也不能采集（否则可能用照片注册）；
 * - 都正常 -> m_isReady=true，提示用户正对镜头。
 */
EnrollDialog::EnrollDialog(FaceDatabase *databasePtr, QWidget *parentPtr)
    : QDialog(parentPtr),
      m_databasePtr(databasePtr)
{
    InitUi();

    const ModelConfig &modelConfigRef = AppConfig::Instance().GetModel();
    const QString modelPath = AppConfig::Instance().ResolvePath(modelConfigRef.faceRecognizerPath);
    m_isModelLoaded =
        QFileInfo::exists(modelPath) && m_recognizer.Load(modelPath.toStdString());

    const LivenessConfig &livenessConfigRef = AppConfig::Instance().GetLiveness();
    if (livenessConfigRef.isEnabled) {
        const QString livenessPath =
            AppConfig::Instance().ResolvePath(livenessConfigRef.modelPath);
        m_isLivenessEnabled =
            QFileInfo::exists(livenessPath) &&
            m_livenessDetector.Load(livenessPath.toStdString());
        if (m_isLivenessEnabled) {
            m_livenessDetector.SetOptions(livenessConfigRef.isInputBgr,
                                          livenessConfigRef.isDebugDump);
        }
    }

    if (!m_isModelLoaded) {
        m_hintLabelPtr->setText(QStringLiteral("特征模型未加载：%1").arg(modelPath));
        m_captureButtonPtr->setEnabled(false);
    } else if (livenessConfigRef.isEnabled && !m_isLivenessEnabled) {
        m_hintLabelPtr->setText(
            QStringLiteral("活体模型未加载，无法录入：%1")
                .arg(AppConfig::Instance().ResolvePath(livenessConfigRef.modelPath)));
        m_captureButtonPtr->setEnabled(false);
    } else {
        m_isReady = true;
        m_hintLabelPtr->setText(QStringLiteral("请正对摄像头，点击「采集样本」"));
    }

    UpdateSampleLabel();
    m_removeButtonPtr->setEnabled(false);
    m_saveButtonPtr->setEnabled(false);
}

EnrollDialog::~EnrollDialog() = default;

/**
 * @brief 搭建界面
 *
 * 上半部分：预览画布；中间：姓名/工号/部门表单；
 * 下面一行：样本计数 + 提示文字；底部：采集/删除/保存/取消。
 */
void EnrollDialog::InitUi()
{
    setWindowTitle(QStringLiteral("人员录入"));
    resize(900, 760);

    auto *mainLayoutPtr = new QVBoxLayout(this);
    mainLayoutPtr->setContentsMargins(12, 12, 12, 12);
    mainLayoutPtr->setSpacing(10);

    m_previewCanvasPtr = new VideoCanvas(this);
    m_previewCanvasPtr->setMinimumHeight(420);
    mainLayoutPtr->addWidget(m_previewCanvasPtr, 1);

    auto *formLayoutPtr = new QFormLayout();
    m_nameEditPtr = new QLineEdit(this);
    m_nameEditPtr->setPlaceholderText(QStringLiteral("必填"));
    m_employeeNoEditPtr = new QLineEdit(this);
    m_departmentEditPtr = new QLineEdit(this);
    formLayoutPtr->addRow(QStringLiteral("姓名"), m_nameEditPtr);
    formLayoutPtr->addRow(QStringLiteral("工号"), m_employeeNoEditPtr);
    formLayoutPtr->addRow(QStringLiteral("部门"), m_departmentEditPtr);
    mainLayoutPtr->addLayout(formLayoutPtr);

    auto *infoLayoutPtr = new QHBoxLayout();
    m_sampleLabelPtr = new QLabel(this);
    m_hintLabelPtr = new QLabel(this);
    m_hintLabelPtr->setStyleSheet(QStringLiteral("color:#c8c8c8;"));
    m_hintLabelPtr->setWordWrap(true);
    infoLayoutPtr->addWidget(m_sampleLabelPtr);
    infoLayoutPtr->addWidget(m_hintLabelPtr, 1);
    mainLayoutPtr->addLayout(infoLayoutPtr);

    auto *buttonLayoutPtr = new QHBoxLayout();
    m_captureButtonPtr = new QPushButton(QStringLiteral("采集样本"), this);
    m_removeButtonPtr = new QPushButton(QStringLiteral("删除最后一张"), this);
    auto *saveButtonPtr = new QPushButton(QStringLiteral("保存"), this);
    auto *cancelButtonPtr = new QPushButton(QStringLiteral("取消"), this);

    m_captureButtonPtr->setMinimumHeight(36);
    saveButtonPtr->setMinimumHeight(36);
    cancelButtonPtr->setMinimumHeight(36);

    buttonLayoutPtr->addWidget(m_captureButtonPtr);
    buttonLayoutPtr->addWidget(m_removeButtonPtr);
    buttonLayoutPtr->addStretch(1);
    buttonLayoutPtr->addWidget(saveButtonPtr);
    buttonLayoutPtr->addWidget(cancelButtonPtr);
    mainLayoutPtr->addLayout(buttonLayoutPtr);

    m_saveButtonPtr = saveButtonPtr;

    connect(m_captureButtonPtr, &QPushButton::clicked,
            this, &EnrollDialog::Click_captureSampleButton);
    connect(m_removeButtonPtr, &QPushButton::clicked,
            this, &EnrollDialog::Click_removeSampleButton);
    connect(m_saveButtonPtr, &QPushButton::clicked,
            this, &EnrollDialog::Click_saveButton);
    connect(cancelButtonPtr, &QPushButton::clicked,
            this, &EnrollDialog::Click_cancelButton);
}

/**
 * @brief 收到新帧
 *
 * 首帧到达时清掉画布上的"等待画面"提示。
 */
void EnrollDialog::UpdateFrame(QImage image)
{
    m_frame = image;
    if (!m_hasPreviewFrame) {
        m_hasPreviewFrame = true;
        m_previewCanvasPtr->SetStatusText(QString());
    }
    m_previewCanvasPtr->UpdateFrame(image);
}

/**
 * @brief 收到检测结果
 *
 * 立刻画框，然后（有节流地）更新质量提示。
 */
void EnrollDialog::UpdateResults(const DetectionResult &resultRef)
{
    m_result = resultRef;
    m_previewCanvasPtr->SetResults(resultRef);
    UpdateHint();
}

/**
 * @brief 实时质量提示
 *
 * 三种情况下不更新：
 * - 模型没就绪（构造时已显示固定原因）；
 * - 操作提示锁定期内（例如"已采集第 1 张"要停留一会）；
 * - 距上次更新不足 200 ms（避免文字频繁跳动）。
 *
 * 显示内容：无人脸 / 质量不合格的具体原因 / "可以采集"+活体分。
 */
void EnrollDialog::UpdateHint()
{
    if (!m_isReady) {
        return;
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (nowMs < m_hintLockUntilMs) {
        return;  // 操作结果提示优先
    }
    if (nowMs - m_lastHintMs < HINT_INTERVAL_MS) {
        return;
    }
    m_lastHintMs = nowMs;

    const FaceResult *facePtr = PickPrimaryFace();
    if (!facePtr) {
        m_hintLabelPtr->setText(QStringLiteral("未检测到人脸，请正对摄像头"));
        return;
    }
    if (m_frame.isNull()) {
        return;
    }

    // QImage 只读转 cv::Mat，供质量评估使用
    const cv::Mat frame(m_frame.height(), m_frame.width(), CV_8UC3,
                        const_cast<uchar *>(m_frame.constBits()),
                        static_cast<size_t>(m_frame.bytesPerLine()));

    const EnrollConfig &configRef = AppConfig::Instance().GetEnroll();
    const QualityResult quality = EvaluateFaceQuality(
        frame, facePtr->box, configRef.minFaceWidth, configRef.minBlurScore);
    if (!quality.isUsable) {
        m_hintLabelPtr->setText(quality.reason);
        return;
    }

    QString hintText = QStringLiteral("可以采集：%1").arg(quality.reason);
    if (m_isLivenessEnabled) {
        const LivenessConfig &livenessConfigRef = AppConfig::Instance().GetLiveness();
        float livenessScore = 0.0f;
        if (m_livenessDetector.Check(frame, facePtr->box,
                                     livenessConfigRef.cropScale, livenessScore,
                                     livenessConfigRef.realClassIndex)) {
            hintText += QStringLiteral("，活体 %1").arg(livenessScore, 0, 'f', 2);
        } else {
            hintText += QStringLiteral("，活体检测失败");
        }
    }
    m_hintLabelPtr->setText(hintText);
}

/**
 * @brief 显示一条提示并锁定一段时间
 */
void EnrollDialog::ShowHint(const QString &textRef, int holdMs)
{
    m_hintLabelPtr->setText(textRef);
    m_hintLockUntilMs = QDateTime::currentMSecsSinceEpoch() + holdMs;
}

/**
 * @brief 刷新样本计数
 */
void EnrollDialog::UpdateSampleLabel()
{
    const EnrollConfig &configRef = AppConfig::Instance().GetEnroll();
    m_sampleLabelPtr->setText(
        QStringLiteral("样本 %1/%2").arg(m_features.size()).arg(configRef.maxSamples));
}

/**
 * @brief 采集一张样本
 *
 * 依次检查：
 * 1) 模型就绪、画面存在；
 * 2) 画面里有脸；
 * 3) 样本数未超过上限；
 * 4) 质量达标（尺寸/清晰度/正脸）；
 * 5) 活体达标（防止照片注册）；
 * 6) 提取 128 维特征并加入列表。
 * 任何一步失败都只提示原因、不改变状态，用户可以调整姿势后重试。
 */
void EnrollDialog::Click_captureSampleButton()
{
    if (!m_isReady || m_frame.isNull()) {
        return;
    }

    const FaceResult *facePtr = PickPrimaryFace();
    if (!facePtr) {
        ShowHint(QStringLiteral("未检测到人脸，请正对摄像头"), 2000);
        return;
    }

    const EnrollConfig &configRef = AppConfig::Instance().GetEnroll();
    if (static_cast<int>(m_features.size()) >= configRef.maxSamples) {
        ShowHint(QStringLiteral("样本已满，可删除后重采"), 2000);
        return;
    }

    const cv::Mat frame(m_frame.height(), m_frame.width(), CV_8UC3,
                        const_cast<uchar *>(m_frame.constBits()),
                        static_cast<size_t>(m_frame.bytesPerLine()));

    const QualityResult quality = EvaluateFaceQuality(
        frame, facePtr->box, configRef.minFaceWidth, configRef.minBlurScore);
    if (!quality.isUsable) {
        ShowHint(quality.reason, 2500);
        return;
    }

    // 活体校验：防止用照片/屏幕翻拍注册
    if (m_isLivenessEnabled) {
        const LivenessConfig &livenessConfigRef = AppConfig::Instance().GetLiveness();
        float livenessScore = 0.0f;
        std::array<float, 3> probabilities{};
        const bool isChecked = m_livenessDetector.CheckWithProbs(
            frame, facePtr->box, livenessConfigRef.cropScale, livenessScore, probabilities,
            livenessConfigRef.realClassIndex);

        qInfo().noquote() << "录入采集活体分:" << livenessScore
                          << "三类概率: [0]" << probabilities[0]
                          << "[1]" << probabilities[1]
                          << "[2]" << probabilities[2]
                          << "阈值:" << livenessConfigRef.threshold
                          << (isChecked ? QStringLiteral("评估成功")
                                        : QStringLiteral("评估失败"));

        if (!isChecked || livenessScore < livenessConfigRef.threshold) {
            ShowHint(
                QStringLiteral("疑似翻拍（活体分 %1，需 ≥ %2），请本人正对摄像头")
                    .arg(livenessScore, 0, 'f', 2)
                    .arg(livenessConfigRef.threshold, 0, 'f', 2),
                6000);
            return;
        }
    }

    cv::Mat featureRef;
    if (!m_recognizer.Extract(frame, facePtr->box, featureRef)) {
        qWarning().noquote() << "录入特征提取失败";
        ShowHint(QStringLiteral("特征提取失败，请重试"), 3000);
        return;
    }

    m_features.push_back(featureRef);
    UpdateSampleLabel();

    ShowHint(QStringLiteral("已采集第 %1 张").arg(m_features.size()), 2000);
    m_captureButtonPtr->setEnabled(static_cast<int>(m_features.size()) < configRef.maxSamples);
    m_removeButtonPtr->setEnabled(!m_features.empty());
    m_saveButtonPtr->setEnabled(!m_features.empty());
}

/**
 * @brief 删除最后一张样本
 */
void EnrollDialog::Click_removeSampleButton()
{
    if (m_features.empty()) {
        return;
    }

    m_features.pop_back();
    UpdateSampleLabel();
    m_captureButtonPtr->setEnabled(true);
    m_removeButtonPtr->setEnabled(!m_features.empty());
    m_saveButtonPtr->setEnabled(!m_features.empty());
    m_hintLabelPtr->setText(QStringLiteral("已删除最后一张样本"));
    m_hintLockUntilMs = QDateTime::currentMSecsSinceEpoch() + 2000;
}

/**
 * @brief 保存入库
 *
 * 校验顺序：姓名非空 → 至少一张样本 → 人脸库可用 → 与已登记人员查重
 * （相似度超过 duplicate_threshold 时弹窗确认）→ AddPerson（事务写入）。
 * 查重取所有样本里的最高相似度，避免"某一张角度特别像别人"被漏掉。
 */
void EnrollDialog::Click_saveButton()
{
    const QString name = m_nameEditPtr->text().trimmed();
    if (name.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("请填写姓名"));
        m_nameEditPtr->setFocus();
        return;
    }
    if (m_features.empty()) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("请至少采集一张人脸样本"));
        return;
    }
    if (!m_databasePtr) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("人脸库不可用"));
        return;
    }

    const EnrollConfig &configRef = AppConfig::Instance().GetEnroll();

    // 对所有样本做查重，取最高相似度
    PersonInfo similarPerson;
    float bestSimilarity = 0.0f;
    bool hasSimilar = false;
    for (const cv::Mat &featureRef : m_features) {
        PersonInfo person;
        float similarity = 0.0f;
        if (m_databasePtr->HasSimilar(featureRef, configRef.duplicateThreshold, person, similarity) &&
            similarity > bestSimilarity) {
            bestSimilarity = similarity;
            similarPerson = person;
            hasSimilar = true;
        }
    }

    if (hasSimilar) {
        const auto answer = QMessageBox::question(
            this, QStringLiteral("疑似重复"),
            QStringLiteral("该人脸与已登记的「%1」相似度 %2%，是否仍要新增？")
                .arg(similarPerson.name)
                .arg(bestSimilarity * 100.0, 0, 'f', 0),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes) {
            return;
        }
    }

    PersonInfo person;
    person.name = name;
    person.employeeNo = m_employeeNoEditPtr->text().trimmed();
    person.department = m_departmentEditPtr->text().trimmed();

    const qint64 personId = m_databasePtr->AddPerson(person, m_features, 0.0f);
    if (personId < 0) {
        QMessageBox::warning(this, QStringLiteral("失败"), QStringLiteral("保存失败，请查看日志"));
        return;
    }

    QMessageBox::information(
        this, QStringLiteral("完成"),
        QStringLiteral("已登记：%1（%2 张样本）").arg(name).arg(m_features.size()));
    accept();
}

/** @brief 取消：关闭窗口，采集的样本丢弃 */
void EnrollDialog::Click_cancelButton()
{
    reject();
}

/**
 * @brief 挑面积最大的人脸
 *
 * 面积 = 框宽 × 框高；遍历所有检测结果取最大。
 */
const FaceResult *EnrollDialog::PickPrimaryFace() const
{
    const FaceResult *bestPtr = nullptr;
    float bestArea = 0.0f;

    for (const FaceResult &faceRef : m_result.faces) {
        const float area = faceRef.box.rect.width * faceRef.box.rect.height;
        if (area > bestArea) {
            bestArea = area;
            bestPtr = &faceRef;
        }
    }
    return bestPtr;
}
