/**
 * @file EnrollDialog.h
 * @brief 人员录入对话框：采脸样、质量校验、防重复、入库
 *
 * 阅读提示：单人录入的完整流程都在本类里：
 *   主窗口转发帧 → 本窗口预览 → 从最近一帧结果里挑"最大的一张脸"
 *   → 质量检查 → 活体检查 → 提取特征 → 存进 m_features
 *   → 点保存时查重 → FaceDatabase::AddPerson 入库
 *
 * 为什么录入窗口自己加载模型？
 * 推理线程里的模型实例不能跨线程使用；录入要在 GUI 线程里再做一次
 * 特征提取和活体判断，所以这里各持一份。
 */

#pragma once

#include <QDialog>
#include <QImage>

#include <vector>

#include <opencv2/core.hpp>

#include "infer/FaceRecognizer.h"
#include "infer/FaceTypes.h"
#include "infer/LivenessDetector.h"

class FaceDatabase;
class QLabel;
class QLineEdit;
class QPushButton;
class VideoCanvas;

/**
 * @brief 人员录入对话框
 */
class EnrollDialog : public QDialog
{
    Q_OBJECT

public:
    /**
     * @brief 构造：搭界面、加载特征/活体模型、根据模型可用性决定能否采集
     * @param databasePtr 人脸库指针（不拥有）
     */
    explicit EnrollDialog(FaceDatabase *databasePtr, QWidget *parentPtr = nullptr);

    /** @brief 析构 */
    ~EnrollDialog() override;

    /**
     * @brief 更新预览画面（由 MainWindow 每帧调用）
     * @param image BGR888 帧图像
     */
    void UpdateFrame(QImage image);

    /**
     * @brief 更新检测结果（用于画框与质量提示）
     */
    void UpdateResults(const DetectionResult &resultRef);

private:
    /** @brief 搭建界面：预览画布 + 姓名/工号/部门 + 提示 + 按钮 */
    void InitUi();

    /**
     * @brief 刷新质量提示（限频 200 ms，且被操作结果提示临时锁定）
     *
     * 实时显示"未检测到人脸/人脸太小/请正对摄像头/可以采集"，
     * 让用户知道现在能不能按下采集。
     */
    void UpdateHint();

    /** @brief 刷新"样本 x/5" */
    void UpdateSampleLabel();

    /**
     * @brief 显示操作结果提示，并在 holdMs 内阻止质量提示覆盖
     *
     * 例如"已采集第 1 张"需要停留 2 秒，不能被下一帧的质量提示立刻冲掉。
     */
    void ShowHint(const QString &textRef, int holdMs);

    /** @brief 槽：采集一张样本（质量 + 活体 + 提特征） */
    void Click_captureSampleButton();

    /** @brief 槽：删除最后一张已采集样本 */
    void Click_removeSampleButton();

    /** @brief 槽：校验姓名/样本/查重后入库 */
    void Click_saveButton();

    /** @brief 槽：关闭窗口，不保存 */
    void Click_cancelButton();

    /**
     * @brief 选取画面中面积最大的人脸
     *
     * 画面里可能有多个人；录入时以"离镜头最近的那张脸"为准。
     * @return 人脸结果指针；无人脸返回 nullptr
     */
    const FaceResult *PickPrimaryFace() const;

    FaceDatabase *m_databasePtr = nullptr;  ///< 人脸库（不拥有）
    FaceRecognizer m_recognizer;            ///< 本窗口自己的特征提取器
    LivenessDetector m_livenessDetector;    ///< 本窗口自己的活体检测器
    bool m_isModelLoaded = false;           ///< 特征模型是否加载成功
    bool m_isLivenessEnabled = false;       ///< 活体模型是否加载成功且配置启用
    bool m_isReady = false;                 ///< 是否可以开始采集（模型齐备）
    bool m_hasPreviewFrame = false;         ///< 是否收到过第一帧

    VideoCanvas *m_previewCanvasPtr = nullptr;  ///< 预览画布
    QLineEdit *m_nameEditPtr = nullptr;         ///< 姓名输入框
    QLineEdit *m_employeeNoEditPtr = nullptr;   ///< 工号输入框
    QLineEdit *m_departmentEditPtr = nullptr;   ///< 部门输入框
    QLabel *m_sampleLabelPtr = nullptr;         ///< "样本 x/5"
    QLabel *m_hintLabelPtr = nullptr;           ///< 质量/操作提示
    QPushButton *m_captureButtonPtr = nullptr;  ///< "采集样本"
    QPushButton *m_removeButtonPtr = nullptr;   ///< "删除最后一张"
    QPushButton *m_saveButtonPtr = nullptr;     ///< "保存"

    QImage m_frame;                     ///< 最近一帧画面
    DetectionResult m_result;           ///< 最近一帧检测结果
    std::vector<cv::Mat> m_features;    ///< 已采集的人脸特征（保存时一起入库）
    qint64 m_lastHintMs = 0;            ///< 上次刷新质量提示的时间（限频）
    qint64 m_hintLockUntilMs = 0;       ///< 操作提示锁定到何时
};
