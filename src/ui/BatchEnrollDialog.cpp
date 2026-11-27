/**
 * @file BatchEnrollDialog.cpp
 * @brief 批量录入实现
 *
 * 阅读提示：这个文件比单人录入多出的部分只有"名单"和"保存后跳转"，
 * 采脸本身的规则（质量/活体/特征）与 EnrollDialog 相同，集中在 CaptureFeature()。
 *
 * 两种模式的心智模型：
 *   m_selectedPersonId > 0  -> 名单模式：表单只读，保存 = 给这个人追加特征
 *   m_selectedPersonId < 0  -> 新建模式：表单可编辑，保存 = 新建一个人
 */

#include "ui/BatchEnrollDialog.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QDateTime>
#include <QDebug>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

#include <opencv2/imgproc.hpp>

#include "app/AppConfig.h"
#include "infer/FaceQuality.h"
#include "ui/VideoCanvas.h"

/**
 * @brief 构造
 *
 * 与单人录入相同的模型加载逻辑，然后：
 * - 刷新名单；
 * - 名单非空时默认选中第一行（通常是待录入的人）；
 * - 保存按钮初始不可用（还没采样本）。
 */
BatchEnrollDialog::BatchEnrollDialog(FaceDatabase *databasePtr, QWidget *parentPtr)
    : QDialog(parentPtr),
      m_databasePtr(databasePtr)
{
    InitUi();

    const ModelConfig &modelConfigRef = AppConfig::Instance().GetModel();
    const QString modelPath = AppConfig::Instance().ResolvePath(modelConfigRef.faceRecognizerPath);
    const bool isRecognizerLoaded =
        QFileInfo::exists(modelPath) && m_recognizer.Load(modelPath.toStdString());

    const LivenessConfig &livenessConfigRef = AppConfig::Instance().GetLiveness();
    bool isLivenessLoaded = true;
    if (livenessConfigRef.isEnabled) {
        const QString livenessPath =
            AppConfig::Instance().ResolvePath(livenessConfigRef.modelPath);
        isLivenessLoaded =
            QFileInfo::exists(livenessPath) &&
            m_livenessDetector.Load(livenessPath.toStdString());
        if (isLivenessLoaded) {
            m_livenessDetector.SetOptions(livenessConfigRef.isInputBgr,
                                          livenessConfigRef.isDebugDump);
        }
    }

    m_isReady = isRecognizerLoaded &&
                (!livenessConfigRef.isEnabled || isLivenessLoaded);

    if (!isRecognizerLoaded) {
        UpdateHint(QStringLiteral("特征模型未加载：%1").arg(modelPath), 100000);
        m_captureButtonPtr->setEnabled(false);
    } else if (livenessConfigRef.isEnabled && !isLivenessLoaded) {
        UpdateHint(QStringLiteral("活体模型未加载，无法录入"), 100000);
        m_captureButtonPtr->setEnabled(false);
    } else {
        UpdateHint(QStringLiteral("从左侧选择人员，或点击「新建人员」"), 3000);
    }

    RefreshRoster();
    if (m_rosterTablePtr->rowCount() > 0) {
        SelectRow(0);
    }
    UpdateSampleLabel();
    m_saveButtonPtr->setEnabled(false);
}

BatchEnrollDialog::~BatchEnrollDialog() = default;

/**
 * @brief 搭建界面（左右分栏）
 *
 * 左侧：搜索框 + "只看未录入" + 名单表格 + 统计 + 新建按钮；
 * 右侧：预览画布 + 姓名/工号/部门 + 当前模式 + 样本计数/提示
 *        + 采集/删除/保存并下一位/跳过/关闭。
 * 表格每行的第 0 列用 Qt::UserRole 存放 personId（界面上不显示 ID）。
 */
void BatchEnrollDialog::InitUi()
{
    setWindowTitle(QStringLiteral("批量录入"));
    resize(1180, 780);

    auto *mainLayoutPtr = new QVBoxLayout(this);

    auto *splitterPtr = new QSplitter(Qt::Horizontal, this);

    // 左侧：名单
    auto *leftWidgetPtr = new QWidget(splitterPtr);
    auto *leftLayoutPtr = new QVBoxLayout(leftWidgetPtr);
    leftLayoutPtr->setContentsMargins(0, 0, 6, 0);

    auto *searchLayoutPtr = new QHBoxLayout();
    m_searchEditPtr = new QLineEdit(leftWidgetPtr);
    m_searchEditPtr->setPlaceholderText(QStringLiteral("按姓名或工号搜索"));
    m_searchEditPtr->setClearButtonEnabled(true);
    m_onlyPendingPtr = new QCheckBox(QStringLiteral("只看未录入"), leftWidgetPtr);
    m_onlyPendingPtr->setChecked(true);
    searchLayoutPtr->addWidget(m_searchEditPtr, 1);
    searchLayoutPtr->addWidget(m_onlyPendingPtr);
    leftLayoutPtr->addLayout(searchLayoutPtr);

    m_rosterTablePtr = new QTableWidget(leftWidgetPtr);
    m_rosterTablePtr->setColumnCount(4);
    m_rosterTablePtr->setHorizontalHeaderLabels({QStringLiteral("工号"),
                                                  QStringLiteral("姓名"),
                                                  QStringLiteral("部门"),
                                                  QStringLiteral("样本")});
    m_rosterTablePtr->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_rosterTablePtr->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_rosterTablePtr->setSelectionMode(QAbstractItemView::SingleSelection);
    m_rosterTablePtr->horizontalHeader()->setStretchLastSection(true);
    m_rosterTablePtr->verticalHeader()->setVisible(false);
    leftLayoutPtr->addWidget(m_rosterTablePtr, 1);

    m_rosterSummaryPtr = new QLabel(leftWidgetPtr);
    m_rosterSummaryPtr->setStyleSheet(QStringLiteral("color:#666;"));
    leftLayoutPtr->addWidget(m_rosterSummaryPtr);

    auto *newButtonPtr = new QPushButton(QStringLiteral("新建人员（连续录入）"), leftWidgetPtr);
    leftLayoutPtr->addWidget(newButtonPtr);

    splitterPtr->addWidget(leftWidgetPtr);

    // 右侧：预览 + 表单 + 操作
    auto *rightWidgetPtr = new QWidget(splitterPtr);
    auto *rightLayoutPtr = new QVBoxLayout(rightWidgetPtr);
    rightLayoutPtr->setContentsMargins(6, 0, 0, 0);

    m_previewCanvasPtr = new VideoCanvas(rightWidgetPtr);
    m_previewCanvasPtr->setMinimumHeight(380);
    rightLayoutPtr->addWidget(m_previewCanvasPtr, 1);

    auto *formLayoutPtr = new QFormLayout();
    m_nameEditPtr = new QLineEdit(rightWidgetPtr);
    m_employeeNoEditPtr = new QLineEdit(rightWidgetPtr);
    m_departmentEditPtr = new QLineEdit(rightWidgetPtr);
    formLayoutPtr->addRow(QStringLiteral("姓名"), m_nameEditPtr);
    formLayoutPtr->addRow(QStringLiteral("工号"), m_employeeNoEditPtr);
    formLayoutPtr->addRow(QStringLiteral("部门"), m_departmentEditPtr);
    rightLayoutPtr->addLayout(formLayoutPtr);

    m_selectedLabelPtr = new QLabel(rightWidgetPtr);
    m_selectedLabelPtr->setStyleSheet(QStringLiteral("color:#2a6;"));
    rightLayoutPtr->addWidget(m_selectedLabelPtr);

    auto *infoLayoutPtr = new QHBoxLayout();
    m_sampleLabelPtr = new QLabel(rightWidgetPtr);
    m_hintLabelPtr = new QLabel(rightWidgetPtr);
    m_hintLabelPtr->setStyleSheet(QStringLiteral("color:#666;"));
    m_hintLabelPtr->setWordWrap(true);
    infoLayoutPtr->addWidget(m_sampleLabelPtr);
    infoLayoutPtr->addWidget(m_hintLabelPtr, 1);
    rightLayoutPtr->addLayout(infoLayoutPtr);

    auto *buttonLayoutPtr = new QHBoxLayout();
    m_captureButtonPtr = new QPushButton(QStringLiteral("采集样本"), rightWidgetPtr);
    auto *removeButtonPtr = new QPushButton(QStringLiteral("删除最后一张"), rightWidgetPtr);
    m_saveButtonPtr = new QPushButton(QStringLiteral("保存并下一位"), rightWidgetPtr);
    auto *skipButtonPtr = new QPushButton(QStringLiteral("跳过"), rightWidgetPtr);
    auto *closeButtonPtr = new QPushButton(QStringLiteral("关闭"), rightWidgetPtr);

    m_captureButtonPtr->setMinimumHeight(36);
    m_saveButtonPtr->setMinimumHeight(36);

    buttonLayoutPtr->addWidget(m_captureButtonPtr);
    buttonLayoutPtr->addWidget(removeButtonPtr);
    buttonLayoutPtr->addWidget(m_saveButtonPtr);
    buttonLayoutPtr->addWidget(skipButtonPtr);
    buttonLayoutPtr->addStretch(1);
    buttonLayoutPtr->addWidget(closeButtonPtr);
    rightLayoutPtr->addLayout(buttonLayoutPtr);

    splitterPtr->addWidget(rightWidgetPtr);
    splitterPtr->setStretchFactor(0, 0);
    splitterPtr->setStretchFactor(1, 1);
    splitterPtr->setSizes({360, 760});
    mainLayoutPtr->addWidget(splitterPtr, 1);

    connect(newButtonPtr, &QPushButton::clicked, this, &BatchEnrollDialog::Click_newButton);
    connect(m_captureButtonPtr, &QPushButton::clicked, this, &BatchEnrollDialog::Click_captureButton);
    connect(removeButtonPtr, &QPushButton::clicked, this, &BatchEnrollDialog::Click_removeButton);
    connect(m_saveButtonPtr, &QPushButton::clicked, this, &BatchEnrollDialog::Click_saveButton);
    connect(skipButtonPtr, &QPushButton::clicked, this, &BatchEnrollDialog::Click_skipButton);
    connect(closeButtonPtr, &QPushButton::clicked, this, &QDialog::accept);
    connect(m_searchEditPtr, &QLineEdit::textChanged, this, &BatchEnrollDialog::RefreshRoster);
    connect(m_onlyPendingPtr, &QCheckBox::stateChanged, this, &BatchEnrollDialog::RefreshRoster);
    // 表格选中行变化 -> 载入该人员信息
    connect(m_rosterTablePtr, &QTableWidget::itemSelectionChanged, this, [this]() {
        const QList<QTableWidgetItem *> selectedItems = m_rosterTablePtr->selectedItems();
        if (!selectedItems.isEmpty()) {
            SelectRow(selectedItems.first()->row());
        }
    });
}

/**
 * @brief 名单模式禁用表单编辑
 */
void BatchEnrollDialog::SetFieldsEditable(bool isEditable)
{
    m_nameEditPtr->setReadOnly(!isEditable);
    m_employeeNoEditPtr->setReadOnly(!isEditable);
    m_departmentEditPtr->setReadOnly(!isEditable);
}

/**
 * @brief 重建左侧名单
 *
 * 过滤逻辑：
 * 1) 从库里读所有启用人员（ListPersons(false)）；
 * 2) "只看未录入"勾选时，跳过 featureCount > 0 的人；
 * 3) 搜索词非空时，姓名或工号包含它才显示；
 * 4) 重建完成后尝试保持原选中；若原选中已不在列表，退回新建模式。
 *
 * 注意：统计里的"待录入"是全部名单中 featureCount==0 的人数，不受搜索影响。
 */
void BatchEnrollDialog::RefreshRoster()
{
    m_records = m_databasePtr ? m_databasePtr->ListPersons(false) : QVector<PersonRecord>();

    // 重建列表期间屏蔽选择信号，避免触发 SelectRow 重入
    QSignalBlocker blocker(m_rosterTablePtr);
    m_rosterTablePtr->setRowCount(0);

    const QString keyword = m_searchEditPtr->text().trimmed();
    const bool onlyPending = m_onlyPendingPtr->isChecked();
    int pendingCount = 0;
    int visibleCount = 0;
    int selectedRowIndex = -1;

    for (const PersonRecord &recordRef : m_records) {
        if (recordRef.featureCount == 0) {
            ++pendingCount;
        }
        if (onlyPending && recordRef.featureCount > 0) {
            continue;
        }
        if (!keyword.isEmpty() && !recordRef.name.contains(keyword) &&
            !recordRef.employeeNo.contains(keyword)) {
            continue;
        }

        const int rowIndex = m_rosterTablePtr->rowCount();
        m_rosterTablePtr->insertRow(rowIndex);

        // personId 藏在第 0 列的 UserRole 里，显示的是工号
        QTableWidgetItem *idItemPtr = new QTableWidgetItem(recordRef.employeeNo);
        idItemPtr->setData(Qt::UserRole, recordRef.personId);
        m_rosterTablePtr->setItem(rowIndex, 0, idItemPtr);
        m_rosterTablePtr->setItem(rowIndex, 1, new QTableWidgetItem(recordRef.name));
        m_rosterTablePtr->setItem(rowIndex, 2, new QTableWidgetItem(recordRef.department));

        QTableWidgetItem *sampleItemPtr =
            new QTableWidgetItem(QString::number(recordRef.featureCount));
        sampleItemPtr->setTextAlignment(Qt::AlignCenter);
        m_rosterTablePtr->setItem(rowIndex, 3, sampleItemPtr);
        ++visibleCount;

        if (recordRef.personId == m_selectedPersonId) {
            selectedRowIndex = rowIndex;
        }
    }

    m_rosterTablePtr->resizeColumnsToContents();
    m_rosterSummaryPtr->setText(
        QStringLiteral("共 %1 人，待录入 %2 人，当前显示 %3 行")
            .arg(m_records.size())
            .arg(pendingCount)
            .arg(visibleCount));

    // 保持原选中；若已不在列表，退回新建模式
    if (m_selectedPersonId > 0) {
        if (selectedRowIndex >= 0) {
            QSignalBlocker blocker(m_rosterTablePtr);
            m_rosterTablePtr->selectRow(selectedRowIndex);
        } else {
            m_selectedPersonId = -1;
            m_selectedLabelPtr->setText(QStringLiteral("新建人员"));
            SetFieldsEditable(true);
            m_nameEditPtr->clear();
            m_employeeNoEditPtr->clear();
            m_departmentEditPtr->clear();
        }
    }
}

/**
 * @brief 选中名单里的一行
 *
 * 从表格第 0 列的 UserRole 取 personId，再到 m_records 里找到完整记录；
 * 填表单、设为只读、清空上一人的已采集样本。
 */
void BatchEnrollDialog::SelectRow(int rowIndex)
{
    if (rowIndex < 0 || rowIndex >= m_rosterTablePtr->rowCount()) {
        return;
    }

    QTableWidgetItem *idItemPtr = m_rosterTablePtr->item(rowIndex, 0);
    if (!idItemPtr) {
        return;
    }
    const qint64 personId = idItemPtr->data(Qt::UserRole).toLongLong();

    const PersonRecord *recordPtr = nullptr;
    for (const PersonRecord &recordRef : m_records) {
        if (recordRef.personId == personId) {
            recordPtr = &recordRef;
            break;
        }
    }
    if (!recordPtr) {
        return;
    }

    m_selectedPersonId = personId;
    m_nameEditPtr->setText(recordPtr->name);
    m_employeeNoEditPtr->setText(recordPtr->employeeNo);
    m_departmentEditPtr->setText(recordPtr->department);
    SetFieldsEditable(false);

    m_selectedLabelPtr->setText(
        QStringLiteral("已选择：%1（%2）").arg(recordPtr->name, recordPtr->employeeNo));

    // 切换人员时丢弃上一个人的样本，避免张冠李戴
    m_features.clear();
    UpdateSampleLabel();
    m_saveButtonPtr->setEnabled(false);
    m_captureButtonPtr->setEnabled(m_isReady);

    {
        QSignalBlocker blocker(m_rosterTablePtr);
        m_rosterTablePtr->selectRow(rowIndex);
    }
}

/**
 * @brief 进入新建人员模式
 *
 * 清空选中与表单、恢复可编辑、清空样本；之后保存会新建人员。
 */
void BatchEnrollDialog::Click_newButton()
{
    m_selectedPersonId = -1;
    m_rosterTablePtr->clearSelection();

    SetFieldsEditable(true);
    m_nameEditPtr->clear();
    m_employeeNoEditPtr->clear();
    m_departmentEditPtr->clear();
    m_selectedLabelPtr->setText(QStringLiteral("新建人员（连续录入）"));

    m_features.clear();
    UpdateSampleLabel();
    m_saveButtonPtr->setEnabled(false);
    m_captureButtonPtr->setEnabled(m_isReady);
    m_nameEditPtr->setFocus();
}

/**
 * @brief 收到新帧
 */
void BatchEnrollDialog::UpdateFrame(QImage image)
{
    m_frame = image;
    m_previewCanvasPtr->UpdateFrame(image);
}

/**
 * @brief 收到检测结果
 *
 * 批量录入不做实时质量提示（避免干扰连续操作），只画框。
 */
void BatchEnrollDialog::UpdateResults(const DetectionResult &resultRef)
{
    m_result = resultRef;
    m_previewCanvasPtr->SetResults(resultRef);
}

/**
 * @brief 显示提示并锁定
 */
void BatchEnrollDialog::UpdateHint(const QString &textRef, int holdMs)
{
    m_hintLabelPtr->setText(textRef);
    m_hintLockUntilMs = QDateTime::currentMSecsSinceEpoch() + holdMs;
}

/**
 * @brief 刷新样本计数
 */
void BatchEnrollDialog::UpdateSampleLabel()
{
    const EnrollConfig &configRef = AppConfig::Instance().GetEnroll();
    m_sampleLabelPtr->setText(
        QStringLiteral("样本 %1/%2").arg(m_features.size()).arg(configRef.maxSamples));
}

/**
 * @brief 挑面积最大的人脸
 */
const FaceResult *BatchEnrollDialog::PickPrimaryFace() const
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

/**
 * @brief 采集一张样本的核心校验
 *
 * 与单人录入完全相同的四道关：
 * 1) 有脸；2) 质量达标；3) 活体达标（配置启用时）；4) 能提取特征。
 * 任何一关失败都把原因写进 reasonRef，由调用方显示。
 */
bool BatchEnrollDialog::CaptureFeature(cv::Mat &featureRef, QString &reasonRef)
{
    reasonRef.clear();

    const FaceResult *facePtr = PickPrimaryFace();
    if (!facePtr) {
        reasonRef = QStringLiteral("未检测到人脸，请正对摄像头");
        return false;
    }
    if (m_frame.isNull()) {
        reasonRef = QStringLiteral("画面未就绪");
        return false;
    }

    const cv::Mat frame(m_frame.height(), m_frame.width(), CV_8UC3,
                        const_cast<uchar *>(m_frame.constBits()),
                        static_cast<size_t>(m_frame.bytesPerLine()));

    const EnrollConfig &enrollConfigRef = AppConfig::Instance().GetEnroll();
    const QualityResult quality = EvaluateFaceQuality(
        frame, facePtr->box, enrollConfigRef.minFaceWidth, enrollConfigRef.minBlurScore);
    if (!quality.isUsable) {
        reasonRef = quality.reason;
        return false;
    }

    if (m_isReady) {
        const LivenessConfig &livenessConfigRef = AppConfig::Instance().GetLiveness();
        if (livenessConfigRef.isEnabled) {
            float livenessScore = 0.0f;
            std::array<float, 3> probabilities{};
            const bool isChecked = m_livenessDetector.CheckWithProbs(
                frame, facePtr->box, livenessConfigRef.cropScale, livenessScore,
                probabilities, livenessConfigRef.realClassIndex);

            qInfo().noquote() << "批量录入活体分:" << livenessScore
                              << "三类概率: [0]" << probabilities[0]
                              << "[1]" << probabilities[1]
                              << "[2]" << probabilities[2];

            if (!isChecked || livenessScore < livenessConfigRef.threshold) {
                reasonRef = QStringLiteral("疑似翻拍（活体分 %1），请本人正对摄像头")
                                .arg(livenessScore, 0, 'f', 2);
                return false;
            }
        }
    }

    if (!m_recognizer.Extract(frame, facePtr->box, featureRef)) {
        reasonRef = QStringLiteral("特征提取失败，请重试");
        return false;
    }
    return true;
}

/**
 * @brief 采集按钮
 *
 * 前置检查（就绪/样本未满）→ CaptureFeature → 加入样本列表并更新按钮状态。
 */
void BatchEnrollDialog::Click_captureButton()
{
    if (!m_isReady || m_frame.isNull()) {
        UpdateHint(QStringLiteral("画面未就绪"), 2000);
        return;
    }

    const EnrollConfig &configRef = AppConfig::Instance().GetEnroll();
    if (static_cast<int>(m_features.size()) >= configRef.maxSamples) {
        UpdateHint(QStringLiteral("样本已满，可删除后重采"), 2000);
        return;
    }

    cv::Mat featureRef;
    QString reason;
    if (!CaptureFeature(featureRef, reason)) {
        UpdateHint(reason, 5000);
        return;
    }

    m_features.push_back(featureRef);
    UpdateSampleLabel();
    UpdateHint(QStringLiteral("已采集第 %1 张").arg(m_features.size()), 2000);

    m_captureButtonPtr->setEnabled(static_cast<int>(m_features.size()) < configRef.maxSamples);
    m_saveButtonPtr->setEnabled(!m_features.empty());
}

/**
 * @brief 删除最后一张样本
 */
void BatchEnrollDialog::Click_removeButton()
{
    if (m_features.empty()) {
        return;
    }

    m_features.pop_back();
    UpdateSampleLabel();
    m_captureButtonPtr->setEnabled(true);
    m_saveButtonPtr->setEnabled(!m_features.empty());
    UpdateHint(QStringLiteral("已删除最后一张样本"), 2000);
}

/**
 * @brief 保存并跳到下一位
 *
 * 流程：
 * 1) 必须有样本；
 * 2) 查重（如果最像的人不是当前正在录入的人，才提示确认）；
 * 3) 名单模式 -> AddFeaturesToPerson（给已有人员追加）；
 *    新建模式 -> 校验姓名/工号唯一 -> AddPerson；
 * 4) 清空样本、刷新名单；
 * 5) 名单模式 -> 自动选名单第一行（未录入的排前面），全录完则回到新建模式；
 *    新建模式 -> 工号末位 +1、清空姓名，准备连续录下一个。
 */
void BatchEnrollDialog::Click_saveButton()
{
    if (!m_databasePtr || !m_isReady) {
        return;
    }
    if (m_features.empty()) {
        UpdateHint(QStringLiteral("请先采集人脸样本"), 2500);
        return;
    }

    const EnrollConfig &configRef = AppConfig::Instance().GetEnroll();

    // 查重（与当前选中的是同一人时不算重复）
    PersonInfo similarPerson;
    float bestSimilarity = 0.0f;
    bool hasSimilar = false;
    for (const cv::Mat &featureRef : m_features) {
        PersonInfo person;
        float similarity = 0.0f;
        if (m_databasePtr->HasSimilar(featureRef, configRef.duplicateThreshold,
                                      person, similarity) &&
            similarity > bestSimilarity) {
            bestSimilarity = similarity;
            similarPerson = person;
            hasSimilar = true;
        }
    }

    if (hasSimilar && similarPerson.personId != m_selectedPersonId) {
        const auto answer = QMessageBox::question(
            this, QStringLiteral("疑似重复"),
            QStringLiteral("该人脸与已登记的「%1」相似度 %2%，是否仍要继续？")
                .arg(similarPerson.name)
                .arg(bestSimilarity * 100.0, 0, 'f', 0),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes) {
            return;
        }
    }

    if (m_selectedPersonId > 0) {
        // 名单模式：追加特征
        if (!m_databasePtr->AddFeaturesToPerson(m_selectedPersonId, m_features, 0.0f)) {
            QMessageBox::warning(this, QStringLiteral("失败"),
                                 QStringLiteral("保存失败，请查看日志"));
            return;
        }
        UpdateHint(QStringLiteral("已保存：%1").arg(m_nameEditPtr->text()), 3000);
    } else {
        // 新建模式：先校验姓名与工号唯一
        const QString name = m_nameEditPtr->text().trimmed();
        if (name.isEmpty()) {
            UpdateHint(QStringLiteral("请填写姓名"), 2500);
            m_nameEditPtr->setFocus();
            return;
        }
        const QString employeeNo = m_employeeNoEditPtr->text().trimmed();
        if (!employeeNo.isEmpty() && m_databasePtr->HasEmployeeNo(employeeNo)) {
            UpdateHint(QStringLiteral("工号 %1 已存在").arg(employeeNo), 3000);
            m_employeeNoEditPtr->setFocus();
            return;
        }

        PersonInfo person;
        person.name = name;
        person.employeeNo = employeeNo;
        person.department = m_departmentEditPtr->text().trimmed();
        if (m_databasePtr->AddPerson(person, m_features, 0.0f) < 0) {
            QMessageBox::warning(this, QStringLiteral("失败"),
                                 QStringLiteral("保存失败，请查看日志"));
            return;
        }
        UpdateHint(QStringLiteral("已保存：%1").arg(name), 3000);
    }

    m_features.clear();
    UpdateSampleLabel();
    m_saveButtonPtr->setEnabled(false);

    // 先记住刚才是不是名单模式（下面会把 m_selectedPersonId 清成 -1）
    const bool isRosterMode = (m_selectedPersonId > 0);
    m_selectedPersonId = -1;
    RefreshRoster();

    if (isRosterMode) {
        if (m_rosterTablePtr->rowCount() > 0) {
            SelectRow(0);  // 自动跳到名单里的下一位
        } else {
            Click_newButton();
            UpdateHint(QStringLiteral("名单已全部录入完成"), 5000);
        }
    } else {
        // 新建模式连续录入：工号 +1，清姓名
        SetFieldsEditable(true);
        m_employeeNoEditPtr->setText(NextEmployeeNo(m_employeeNoEditPtr->text().trimmed()));
        m_nameEditPtr->clear();
        m_nameEditPtr->setFocus();
        m_selectedLabelPtr->setText(QStringLiteral("新建人员（连续录入）"));
        m_rosterTablePtr->clearSelection();
    }
}

/**
 * @brief 跳过当前人员
 *
 * 名单模式：选中下一行；已在最后一行则提示。
 * 新建模式：清空当前填写的内容与样本。
 */
void BatchEnrollDialog::Click_skipButton()
{
    if (m_selectedPersonId > 0) {
        const int currentRow = m_rosterTablePtr->currentRow();
        if (currentRow + 1 < m_rosterTablePtr->rowCount()) {
            SelectRow(currentRow + 1);
        } else {
            UpdateHint(QStringLiteral("已经是名单最后一位"), 2500);
        }
        return;
    }

    m_features.clear();
    UpdateSampleLabel();
    m_saveButtonPtr->setEnabled(false);
    m_nameEditPtr->clear();
    m_employeeNoEditPtr->clear();
    UpdateHint(QStringLiteral("已跳过当前编辑"), 2000);
}

/**
 * @brief 工号末位数字 +1
 *
 * 用正则 (\d+)$ 找到末尾连续数字：
 * - "1023" -> "1024"
 * - "A012" -> "A013"（保留前导零，位数不变）
 * - 没有数字 -> 末尾追加 "1"
 * - 空串 -> "1"
 */
QString BatchEnrollDialog::NextEmployeeNo(const QString &currentRef) const
{
    const QString trimmed = currentRef.trimmed();
    if (trimmed.isEmpty()) {
        return QStringLiteral("1");
    }

    static const QRegularExpression NUMBER_AT_END(QStringLiteral("(\\d+)$"));
    const QRegularExpressionMatch match = NUMBER_AT_END.match(trimmed);
    if (!match.hasMatch()) {
        return trimmed + QStringLiteral("1");
    }

    const QString digits = match.captured(1);
    const int value = digits.toInt() + 1;
    const QString newDigits =
        QString::number(value).rightJustified(digits.size(), QLatin1Char('0'));
    return trimmed.left(match.capturedStart(1)) + newDigits;
}
