/**
 * @file BatchEnrollDialog.h
 * @brief 批量录入：按名单顺序连续采集人脸
 *
 * 阅读提示：这是单人录入的"流水线版本"，有两种模式：
 * 1) 名单模式：左侧表格是已导入的人员（未录入的排前面），选中一个人采集，
 *    保存后自动跳到下一位；
 * 2) 新建模式：不选名单，直接填姓名/工号，保存后工号末位自动 +1，可以连续录入。
 *
 * 质量检查、活体检查、查重规则与单人录入完全一致，区别只在"保存后做什么"。
 */

#pragma once

#include <QDialog>
#include <QImage>
#include <QVector>

#include <vector>

#include <opencv2/core.hpp>

#include "db/FaceDatabase.h"
#include "infer/FaceRecognizer.h"
#include "infer/FaceTypes.h"
#include "infer/LivenessDetector.h"

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;
class VideoCanvas;

/**
 * @brief 批量录入对话框
 */
class BatchEnrollDialog : public QDialog
{
    Q_OBJECT

public:
    /**
     * @brief 构造：搭界面、加载模型、刷新名单
     * @param databasePtr 人脸库指针（不拥有）
     */
    explicit BatchEnrollDialog(FaceDatabase *databasePtr, QWidget *parentPtr = nullptr);

    /** @brief 析构 */
    ~BatchEnrollDialog() override;

    /**
     * @brief 更新预览画面（MainWindow 每帧转发）
     */
    void UpdateFrame(QImage image);

    /**
     * @brief 更新检测结果
     */
    void UpdateResults(const DetectionResult &resultRef);

private:
    /** @brief 搭建界面：左侧名单 + 右侧预览/表单/按钮 */
    void InitUi();

    /**
     * @brief 重建左侧名单表格
     *
     * 支持搜索（姓名/工号）与"只看未录入"过滤；
     * 重建时屏蔽选中信号，避免递归触发 SelectRow。
     */
    void RefreshRoster();

    /**
     * @brief 显示提示并锁定一段时间
     */
    void UpdateHint(const QString &textRef, int holdMs);

    /** @brief 刷新"样本 x/5" */
    void UpdateSampleLabel();

    /** @brief 槽：进入新建人员模式（清空表单，工号可编辑） */
    void Click_newButton();

    /** @brief 槽：采集一张样本（质量 + 活体 + 提特征） */
    void Click_captureButton();

    /** @brief 槽：删除最后一张样本 */
    void Click_removeButton();

    /** @brief 槽：保存；名单模式跳下一位，新建模式工号+1 */
    void Click_saveButton();

    /** @brief 槽：跳过当前人员，名单模式跳下一位 */
    void Click_skipButton();

    /**
     * @brief 选中名单第 rowIndex 行
     *
     * 把该人员的姓名/工号/部门填进表单并设为只读，清空已采集样本。
     */
    void SelectRow(int rowIndex);

    /**
     * @brief 选取画面中面积最大的人脸
     */
    const FaceResult *PickPrimaryFace() const;

    /**
     * @brief 名单模式时姓名/工号/部门只读
     */
    void SetFieldsEditable(bool isEditable);

    /**
     * @brief 校验质量与活体后提取特征（采集按钮的核心）
     * @param featureRef 输出特征
     * @param reasonRef 失败原因（可直接显示）
     * @return 成功返回 true
     */
    bool CaptureFeature(cv::Mat &featureRef, QString &reasonRef);

    /**
     * @brief 工号末位数字加一（新建模式连续录入用）
     *
     * "1023" -> "1024"；"A12" -> "A13"；没有数字则以 "1" 作为默认。
     */
    QString NextEmployeeNo(const QString &currentRef) const;

    FaceDatabase *m_databasePtr = nullptr;  ///< 人脸库（不拥有）
    FaceRecognizer m_recognizer;            ///< 本窗口自己的特征提取器
    LivenessDetector m_livenessDetector;    ///< 本窗口自己的活体检测器
    bool m_isReady = false;                 ///< 模型是否齐备、能否采集

    VideoCanvas *m_previewCanvasPtr = nullptr;  ///< 预览画布
    QLineEdit *m_searchEditPtr = nullptr;       ///< 名单搜索框
    QCheckBox *m_onlyPendingPtr = nullptr;      ///< "只看未录入"复选框
    QTableWidget *m_rosterTablePtr = nullptr;   ///< 名单表格
    QLabel *m_rosterSummaryPtr = nullptr;       ///< 名单统计（共/待录入/显示）
    QLabel *m_selectedLabelPtr = nullptr;       ///< 当前模式/选中人员
    QLineEdit *m_nameEditPtr = nullptr;         ///< 姓名
    QLineEdit *m_employeeNoEditPtr = nullptr;   ///< 工号
    QLineEdit *m_departmentEditPtr = nullptr;   ///< 部门
    QLabel *m_sampleLabelPtr = nullptr;         ///< "样本 x/5"
    QLabel *m_hintLabelPtr = nullptr;           ///< 提示
    QPushButton *m_captureButtonPtr = nullptr;  ///< "采集样本"
    QPushButton *m_saveButtonPtr = nullptr;     ///< "保存并下一位"

    QImage m_frame;                     ///< 最近一帧画面
    DetectionResult m_result;           ///< 最近一帧检测结果
    std::vector<cv::Mat> m_features;    ///< 当前人员已采集的特征
    QVector<PersonRecord> m_records;    ///< 最近一次从库里读出的名单
    qint64 m_selectedPersonId = -1;     ///< 当前选中的人员 ID；-1 表示新建模式
    qint64 m_hintLockUntilMs = 0;       ///< 提示锁定到何时
};
