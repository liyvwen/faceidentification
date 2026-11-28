/**
 * @file MainWindow.h
 * @brief 主窗口：视频显示、摄像头控制、人员录入、考勤打卡
 *
 * 阅读提示：这是整个程序的"总装车间"。它拥有并连接：
 *   摄像头采集线程（CameraSourceBase 子类）
 *   推理线程（InferenceWorker）
 *   人脸库（FaceDatabase） 与 考勤库（AttendanceDatabase）
 *   各个弹窗（录入 / 批量录入 / 人员管理 / 考勤）
 *
 * 建议结合 MainWindow.cpp 里的这些函数读：
 *   StartCamera()  —— 创建采集源、连接信号、启动推理
 *   StopCamera()   —— 先停推理再停采集（顺序不能反）
 *   FrameReadySlot_CameraSource() / ResultSlot_InferenceWorker() —— 两条数据流汇合点
 *   RecognizedSlot_InferenceWorker() —— 唯一写考勤的入口
 *   CheckWatchdogSlot() —— 长时间无帧时自动重启
 *
 * 线程/对象生命周期：m_cameraSourcePtr 和 m_inferenceWorkerPtr 是 unique_ptr，
 * 停止时必须先用 Stop() + wait() 让线程退出，再 reset() 释放对象。
 */

#pragma once

#include <QImage>
#include <QMainWindow>
#include <memory>

#include "infer/FaceTypes.h"

// 前置声明：头文件里只用到指针，不必引入完整定义（加快编译）
class QLabel;
class QListWidget;
class QPushButton;
class QTimer;
class AttendanceDatabase;
class BatchEnrollDialog;
class CameraSourceBase;
class EnrollDialog;
class FaceDatabase;
class InferenceWorker;
class VideoCanvas;

/**
 * @brief 应用主窗口
 */
class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    /**
     * @brief 构造：搭界面 → 开数据库 → 启看门狗 → 300 ms 后自动开摄像头
     */
    explicit MainWindow(QWidget *parentPtr = nullptr);

    /**
     * @brief 析构：停止采集与推理
     */
    ~MainWindow() override;

    /**
     * @brief 创建采集源 + 启动推理线程
     * @return 摄像头启动成功返回 true（模型加载失败时也会返回 true，只是仅预览）
     */
    bool StartCamera();

    /**
     * @brief 先停推理、再停采集，清空画面
     */
    void StopCamera();

private:
    /** @brief 搭建界面：视频画布、最近打卡列表、底部按钮栏 */
    void InitUi();

    /** @brief 打开人脸库与考勤库（同一个 SQLite 文件、两个连接） */
    void OpenDatabase();

    /** @brief 刷新"已登记 N 人" */
    void UpdatePersonCount();

    /** @brief 刷新底部"最近打卡"列表 */
    void RefreshRecentChecks();

    /** @brief 启动看门狗定时器（检查间隔为超时时间的一半） */
    void StartWatchdog();

    /** @brief 看门狗检查：超过设定秒数没有新帧就重启摄像头，连续失败则退出进程 */
    void CheckWatchdogSlot();

    /** @brief 加载模型、绑定信箱、启动推理线程 */
    bool StartInference();

    /** @brief 停止推理线程（最多等 3 秒，必要时强制终止） */
    void StopInference();

    /** @brief 槽：点击"启动" */
    void Click_startCameraButton();

    /** @brief 槽：点击"停止" */
    void Click_stopCameraButton();

    /** @brief 槽：点击"重启摄像头"（停止后立即启动） */
    void Click_restartCameraButton();

    /** @brief 槽：打开单人录入窗口（要求人脸库可用且摄像头在跑） */
    void Click_enrollButton();

    /** @brief 槽：打开批量录入窗口 */
    void Click_batchEnrollButton();

    /** @brief 槽：打开人员管理窗口 */
    void Click_personManagerButton();

    /** @brief 槽：打开考勤记录窗口 */
    void Click_attendanceButton();

    /**
     * @brief 采集线程的新帧到了（主线程执行）
     *
     * 更新画布、重置看门狗计时，并把帧转发给正在打开的录入窗口做预览。
     */
    void FrameReadySlot_CameraSource(QImage image);

    /** @brief 采集错误：状态栏提示 + 日志，等待用户重启 */
    void ErrorSlot_CameraSource(QString message);

    /** @brief 采集已启动：更新状态栏分辨率 */
    void OpenedSlot_CameraSource(int width, int height);

    /**
     * @brief 推理结果到了（主线程执行）
     *
     * 把框/标签画到画布上；若录入窗口开着，同时转发给录入窗口。
     */
    void ResultSlot_InferenceWorker(DetectionResult result);

    /** @brief 推理致命错误（如检测模型缺失） */
    void ErrorSlot_InferenceWorker(QString message);

    /** @brief 推理非致命警告（如活体模型缺失） */
    void WarningSlot_InferenceWorker(QString message);

    /**
     * @brief 某人"身份确认 + 活体通过"（写考勤的唯一入口）
     *
     * 录入窗口打开期间直接忽略，避免"边录边打卡"。
     */
    void RecognizedSlot_InferenceWorker(qint64 personId,
                                        QString name,
                                        QString employeeNo,
                                        float similarity);

    // ---- 界面控件（全部由 Qt 父子关系自动释放）----
    VideoCanvas *m_videoCanvasPtr = nullptr;      ///< 视频画布（显示帧、人脸框、HUD）
    QListWidget *m_recentListPtr = nullptr;       ///< 最近打卡列表
    QPushButton *m_startCameraButtonPtr = nullptr;///< "启动"
    QPushButton *m_stopCameraButtonPtr = nullptr; ///< "停止"
    QPushButton *m_restartCameraButtonPtr = nullptr;///< "重启摄像头"
    QPushButton *m_enrollButtonPtr = nullptr;     ///< "人员录入"
    QPushButton *m_batchEnrollButtonPtr = nullptr;///< "批量录入"
    QPushButton *m_personManagerButtonPtr = nullptr;///< "人员管理"
    QPushButton *m_attendanceButtonPtr = nullptr; ///< "考勤记录"
    QLabel *m_statusLabelPtr = nullptr;           ///< 运行状态文字
    QLabel *m_personCountLabelPtr = nullptr;      ///< "已登记 N 人"

    bool m_hasReceivedFrame = false;  ///< 是否收到过第一帧（用于清掉"摄像头已连接"提示）
    bool m_isModelLoaded = false;     ///< 模型是否加载成功（false 时仅预览）
    qint64 m_lastFrameMs = 0;         ///< 上一次收到新帧的时间（看门狗用）
    int m_watchdogRestartCount = 0;   ///< 看门狗连续重启次数
    QTimer *m_watchdogTimerPtr = nullptr; ///< 看门狗定时器

    DetectionResult m_latestResult;   ///< 最近一帧推理结果（当前仅保存，扩展时可用）
    EnrollDialog *m_enrollDialogPtr = nullptr;           ///< 当前打开的单人录入窗口（未打开为 nullptr）
    BatchEnrollDialog * m_batchEnrollDialogPtr = nullptr; ///< 当前打开的批量录入窗口

    // ---- 各模块对象（unique_ptr 明确所有权）----
    std::unique_ptr<CameraSourceBase> m_cameraSourcePtr;   ///< 采集线程（Gst / Rpicam / Windows）
    std::unique_ptr<InferenceWorker> m_inferenceWorkerPtr; ///< 推理线程
    std::unique_ptr<FaceDatabase> m_databasePtr;           ///< 人脸库（可为空：打开失败时）
    std::unique_ptr<AttendanceDatabase> m_attendanceDbPtr; ///< 考勤库（可为空）
};
