/**
 * @file MainWindow.cpp
 * @brief 主窗口实现
 *
 * 阅读提示：这个文件是"主线控制器"。如果把项目比作一家餐厅：
 * - 采集线程是后厨进货（FrameReadySlot 收菜）；
 * - 推理线程是厨师做菜（ResultSlot 收成品）；
 * - MainWindow 是大堂经理：接菜、上菜、记录订单（写考勤）。
 *
 * 两条数据流在这里汇合：
 *   帧流：CameraSourceBase::FrameReadySignal → FrameReadySlot → VideoCanvas
 *   结果流：InferenceWorker::ResultSignal → ResultSlot → VideoCanvas
 * 另有一条事件流：
 *   InferenceWorker::RecognizedSignal → RecognizedSlot → AttendanceDatabase::CheckIn → 弹提示
 */

#include "ui/MainWindow.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include "app/AppConfig.h"
#include "camera/CameraSourceBase.h"
#ifdef Q_OS_WIN
#include "camera/WindowsCameraSource.h"
#else
#include "camera/GstCameraSource.h"
#include "camera/RpicamPipeSource.h"
#endif
#include "db/AttendanceDatabase.h"
#include "db/FaceDatabase.h"
#include "infer/InferenceWorker.h"
#include "ui/AttendanceDialog.h"
#include "ui/BatchEnrollDialog.h"
#include "ui/EnrollDialog.h"
#include "ui/PersonManagerDialog.h"
#include "ui/VideoCanvas.h"

/**
 * @brief 构造主窗口
 *
 * 顺序很重要：先搭界面（槽函数依赖控件存在），再开数据库（界面要显示人数），
 * 最后 300 ms 后启动摄像头——用 singleShot 是为了等事件循环跑起来，
 * 避免在构造函数里做打开设备这种阻塞操作。
 */
MainWindow::MainWindow(QWidget *parentPtr)
    : QMainWindow(parentPtr)
{
    InitUi();
    OpenDatabase();
    StartWatchdog();

    const UiConfig &uiConfigRef = AppConfig::Instance().GetUi();
    setWindowTitle(uiConfigRef.windowTitle);
    resize(1280, 860);
    if (uiConfigRef.isFullscreen) {
        setWindowState(windowState() | Qt::WindowFullScreen);
    }

    // 等事件循环启动后再开摄像头，避免在构造期间做阻塞操作
    QTimer::singleShot(300, this, [this]() {
        StartCamera();
    });
}

/**
 * @brief 析构：停掉两个线程，避免对象释放后线程还在用指针
 */
MainWindow::~MainWindow()
{
    StopCamera();
}

/**
 * @brief 搭建界面
 *
 * 布局从上到下：
 *   视频画布（伸缩）
 *   最近打卡列表（固定 112 px）
 *   底部控制栏（启动/停止/重启/录入/批量/人员/考勤/状态/人数）
 *
 * 所有按钮的 clicked 信号都在这里连到对应的 Click_xxx 槽。
 */
void MainWindow::InitUi()
{
    auto *centralWidgetPtr = new QWidget(this);
    auto *mainLayoutPtr = new QVBoxLayout(centralWidgetPtr);
    mainLayoutPtr->setContentsMargins(0, 0, 0, 0);
    mainLayoutPtr->setSpacing(0);

    m_videoCanvasPtr = new VideoCanvas(centralWidgetPtr);
    mainLayoutPtr->addWidget(m_videoCanvasPtr, 1);

    // 最近打卡列表
    m_recentListPtr = new QListWidget(centralWidgetPtr);
    m_recentListPtr->setObjectName(QStringLiteral("recentList"));
    m_recentListPtr->setFixedHeight(112);
    m_recentListPtr->setFocusPolicy(Qt::NoFocus);
    mainLayoutPtr->addWidget(m_recentListPtr, 0);

    auto *controlBarPtr = new QWidget(centralWidgetPtr);
    controlBarPtr->setObjectName(QStringLiteral("controlBar"));
    auto *controlLayoutPtr = new QHBoxLayout(controlBarPtr);
    controlLayoutPtr->setContentsMargins(12, 8, 12, 8);
    controlLayoutPtr->setSpacing(12);

    m_startCameraButtonPtr = new QPushButton(QStringLiteral("启动"), controlBarPtr);
    m_startCameraButtonPtr->setObjectName(QStringLiteral("startCameraButton"));
    m_stopCameraButtonPtr = new QPushButton(QStringLiteral("停止"), controlBarPtr);
    m_stopCameraButtonPtr->setObjectName(QStringLiteral("stopCameraButton"));
    m_restartCameraButtonPtr = new QPushButton(QStringLiteral("重启摄像头"), controlBarPtr);
    m_restartCameraButtonPtr->setObjectName(QStringLiteral("restartCameraButton"));
    m_enrollButtonPtr = new QPushButton(QStringLiteral("人员录入"), controlBarPtr);
    m_enrollButtonPtr->setObjectName(QStringLiteral("enrollButton"));
    m_batchEnrollButtonPtr = new QPushButton(QStringLiteral("批量录入"), controlBarPtr);
    m_batchEnrollButtonPtr->setObjectName(QStringLiteral("batchEnrollButton"));
    m_personManagerButtonPtr = new QPushButton(QStringLiteral("人员管理"), controlBarPtr);
    m_personManagerButtonPtr->setObjectName(QStringLiteral("personManagerButton"));
    m_attendanceButtonPtr = new QPushButton(QStringLiteral("考勤记录"), controlBarPtr);
    m_attendanceButtonPtr->setObjectName(QStringLiteral("attendanceButton"));
    m_statusLabelPtr = new QLabel(QStringLiteral("未启动"), controlBarPtr);
    m_statusLabelPtr->setObjectName(QStringLiteral("statusLabel"));
    m_personCountLabelPtr = new QLabel(QStringLiteral("已登记 0 人"), controlBarPtr);
    m_personCountLabelPtr->setObjectName(QStringLiteral("personCountLabel"));

    m_startCameraButtonPtr->setMinimumWidth(88);
    m_stopCameraButtonPtr->setMinimumWidth(88);
    m_restartCameraButtonPtr->setMinimumWidth(112);
    m_enrollButtonPtr->setMinimumWidth(100);
    m_batchEnrollButtonPtr->setMinimumWidth(100);
    m_personManagerButtonPtr->setMinimumWidth(100);
    m_attendanceButtonPtr->setMinimumWidth(100);
    m_stopCameraButtonPtr->setEnabled(false);   // 初始未运行，停止不可点

    controlLayoutPtr->addWidget(m_startCameraButtonPtr);
    controlLayoutPtr->addWidget(m_stopCameraButtonPtr);
    controlLayoutPtr->addWidget(m_restartCameraButtonPtr);
    controlLayoutPtr->addWidget(m_enrollButtonPtr);
    controlLayoutPtr->addWidget(m_batchEnrollButtonPtr);
    controlLayoutPtr->addWidget(m_personManagerButtonPtr);
    controlLayoutPtr->addWidget(m_attendanceButtonPtr);
    controlLayoutPtr->addWidget(m_statusLabelPtr, 1);
    controlLayoutPtr->addWidget(m_personCountLabelPtr);

    mainLayoutPtr->addWidget(controlBarPtr, 0);
    setCentralWidget(centralWidgetPtr);

    connect(m_startCameraButtonPtr, &QPushButton::clicked,
            this, &MainWindow::Click_startCameraButton);
    connect(m_stopCameraButtonPtr, &QPushButton::clicked,
            this, &MainWindow::Click_stopCameraButton);
    connect(m_restartCameraButtonPtr, &QPushButton::clicked,
            this, &MainWindow::Click_restartCameraButton);
    connect(m_enrollButtonPtr, &QPushButton::clicked,
            this, &MainWindow::Click_enrollButton);
    connect(m_batchEnrollButtonPtr, &QPushButton::clicked,
            this, &MainWindow::Click_batchEnrollButton);
    connect(m_personManagerButtonPtr, &QPushButton::clicked,
            this, &MainWindow::Click_personManagerButton);
    connect(m_attendanceButtonPtr, &QPushButton::clicked,
            this, &MainWindow::Click_attendanceButton);
}

/**
 * @brief 打开人脸库与考勤库
 *
 * 两个库指向同一个 SQLite 文件，但各自持有独立连接（WAL 模式允许这样）。
 * 任一打开失败都只置空对应指针并打警告：人脸库不可用则不能录入/识别，
 * 考勤库不可用则不能打卡/查记录，其余功能（预览/检测）仍可运行。
 */
void MainWindow::OpenDatabase()
{
    const DatabaseConfig &configRef = AppConfig::Instance().GetDatabase();
    const QString databasePath = AppConfig::Instance().ResolvePath(configRef.path);

    m_databasePtr = std::make_unique<FaceDatabase>();
    if (!m_databasePtr->Open(databasePath)) {
        qWarning().noquote() << "人脸库不可用:" << databasePath;
        m_databasePtr.reset();
    }

    m_attendanceDbPtr = std::make_unique<AttendanceDatabase>();
    if (!m_attendanceDbPtr->Open(databasePath)) {
        qWarning().noquote() << "考勤库不可用:" << databasePath;
        m_attendanceDbPtr.reset();
    }

    UpdatePersonCount();
    RefreshRecentChecks();
}

/**
 * @brief 刷新"已登记 N 人"
 */
void MainWindow::UpdatePersonCount()
{
    if (!m_personCountLabelPtr) {
        return;
    }

    if (m_databasePtr) {
        m_personCountLabelPtr->setText(
            QStringLiteral("已登记 %1 人").arg(m_databasePtr->PersonCount()));
    } else {
        m_personCountLabelPtr->setText(QStringLiteral("人脸库不可用"));
    }
}

/**
 * @brief 刷新最近打卡列表
 *
 * 每条格式：时间  姓名  上班/下班  相似度%。
 */
void MainWindow::RefreshRecentChecks()
{
    if (!m_recentListPtr) {
        return;
    }

    m_recentListPtr->clear();
    if (!m_attendanceDbPtr) {
        return;
    }

    const AttendanceConfig &configRef = AppConfig::Instance().GetAttendance();
    const QVector<RecentCheck> checks =
        m_attendanceDbPtr->GetRecentChecks(configRef.recentCount);

    for (const RecentCheck &checkRef : checks) {
        const QString kindText =
            (checkRef.kind == 0) ? QStringLiteral("上班") : QStringLiteral("下班");
        m_recentListPtr->addItem(QStringLiteral("%1    %2    %3    %4%")
                                     .arg(checkRef.checkTime)
                                     .arg(checkRef.personName)
                                     .arg(kindText)
                                     .arg(checkRef.similarity * 100.0f, 0, 'f', 0));
    }
}

/**
 * @brief 启动摄像头 + 推理
 *
 * 完整流程：
 * 1) 已在运行则直接返回；
 * 2) 先 StopCamera() 清掉旧对象（重启场景）；
 * 3) 按平台选择采集实现：
 *    Windows → WindowsCameraSource（OpenCV VideoCapture + DirectShow）；
 *    Linux   → camera/type=rpicam 时用 RpicamPipeSource，否则用 GstCameraSource；
 * 4) 连接采集的 3 个信号（帧/错误/已打开）；
 * 5) Open() 失败则复位按钮、清空对象并返回 false；
 * 6) 启动推理线程（模型失败不影响预览，只记录 m_isModelLoaded）；
 * 7) 更新按钮可用状态。
 */
bool MainWindow::StartCamera()
{
    if (m_cameraSourcePtr && m_cameraSourcePtr->isRunning()) {
        return true;
    }

    StopCamera();

    m_lastFrameMs = QDateTime::currentMSecsSinceEpoch();

    const CameraConfig &cameraConfigRef = AppConfig::Instance().GetCamera();
#ifdef Q_OS_WIN
    // Windows：没有 GStreamer / rpicam-vid，统一走 VideoCapture
    m_cameraSourcePtr = std::make_unique<WindowsCameraSource>();
#else
    if (cameraConfigRef.type.compare(QStringLiteral("rpicam"), Qt::CaseInsensitive) == 0) {
        m_cameraSourcePtr = std::make_unique<RpicamPipeSource>();
    } else {
        m_cameraSourcePtr = std::make_unique<GstCameraSource>();
    }
#endif

    // 帧信号：默认 auto 连接，跨线程会自动变成 queued（排队回主线程）
    connect(m_cameraSourcePtr.get(), &CameraSourceBase::FrameReadySignal,
            this, &MainWindow::FrameReadySlot_CameraSource);
    // 错误/打开信号显式用 QueuedConnection，确保在 GUI 线程处理
    connect(m_cameraSourcePtr.get(), &CameraSourceBase::ErrorSignal,
            this, &MainWindow::ErrorSlot_CameraSource, Qt::QueuedConnection);
    connect(m_cameraSourcePtr.get(), &CameraSourceBase::OpenedSignal,
            this, &MainWindow::OpenedSlot_CameraSource);

    m_videoCanvasPtr->SetStatusText(QStringLiteral("正在打开摄像头…"));
    m_statusLabelPtr->setText(QStringLiteral("打开中…"));

    if (!m_cameraSourcePtr->Open(cameraConfigRef)) {
        m_videoCanvasPtr->SetStatusText(
            QStringLiteral("摄像头打开失败，请查看终端日志与 README 排查"));
        m_statusLabelPtr->setText(QStringLiteral("打开失败"));
        m_cameraSourcePtr.reset();
        m_startCameraButtonPtr->setEnabled(true);
        m_stopCameraButtonPtr->setEnabled(false);
        return false;
    }

    m_isModelLoaded = StartInference();

    m_startCameraButtonPtr->setEnabled(false);
    m_stopCameraButtonPtr->setEnabled(true);
    m_restartCameraButtonPtr->setEnabled(true);

    if (!m_isModelLoaded) {
        m_statusLabelPtr->setText(QStringLiteral("运行中（模型未加载，仅预览）"));
    }
    return true;
}

/**
 * @brief 停止采集与推理
 *
 * 顺序非常关键：先 StopInference()，再停采集。
 * 因为推理线程持有采集源的信箱指针，如果先释放采集源，推理线程可能访问悬空指针。
 *
 * 采集线程的退出：Stop() 置标志 + 关信箱；wait(3000) 等它退出；
 * 若仍卡在 read() 里（驱动层阻塞），最后手段是 terminate()。
 */
void MainWindow::StopCamera()
{
    StopInference();

    if (m_cameraSourcePtr) {
        m_cameraSourcePtr->Stop();
        if (!m_cameraSourcePtr->wait(3000)) {
            // 采集线程阻塞在 read() 无法及时退出时的最后手段，避免对象被提前释放
            qWarning().noquote() << "采集线程未在 3 秒内退出，强制终止";
            m_cameraSourcePtr->terminate();
            m_cameraSourcePtr->wait(1000);
        }
        m_cameraSourcePtr.reset();
    }

    m_videoCanvasPtr->Clear();
    m_videoCanvasPtr->SetStatusText(QStringLiteral("已停止"));
    m_statusLabelPtr->setText(QStringLiteral("已停止"));
    m_startCameraButtonPtr->setEnabled(true);
    m_stopCameraButtonPtr->setEnabled(false);
}

/**
 * @brief 启动推理线程
 *
 * 1) 创建 InferenceWorker 并连接 4 个信号（结果/错误/警告/身份确认）；
 * 2) 绑定人脸库（为空则只检测）；
 * 3) LoadModels() 失败则销毁对象并返回 false（画面还能预览，只是没有框）；
 * 4) 绑定采集源的信箱，Start()。
 */
bool MainWindow::StartInference()
{
    m_inferenceWorkerPtr = std::make_unique<InferenceWorker>();

    connect(m_inferenceWorkerPtr.get(), &InferenceWorker::ResultSignal,
            this, &MainWindow::ResultSlot_InferenceWorker);
    connect(m_inferenceWorkerPtr.get(), &InferenceWorker::ErrorSignal,
            this, &MainWindow::ErrorSlot_InferenceWorker, Qt::QueuedConnection);
    connect(m_inferenceWorkerPtr.get(), &InferenceWorker::WarningSignal,
            this, &MainWindow::WarningSlot_InferenceWorker, Qt::QueuedConnection);
    connect(m_inferenceWorkerPtr.get(), &InferenceWorker::RecognizedSignal,
            this, &MainWindow::RecognizedSlot_InferenceWorker);

    m_inferenceWorkerPtr->AttachDatabase(m_databasePtr.get());

    if (!m_inferenceWorkerPtr->LoadModels()) {
        m_inferenceWorkerPtr.reset();
        return false;
    }

    m_inferenceWorkerPtr->AttachMailbox(m_cameraSourcePtr->Mailbox());
    m_inferenceWorkerPtr->Start();
    qInfo().noquote() << "推理线程已启动";
    return true;
}

/**
 * @brief 停止推理线程
 *
 * 先置停止标志，再 wait；3 秒不退则 terminate（同样是为了避免悬空指针）。
 */
void MainWindow::StopInference()
{
    if (!m_inferenceWorkerPtr) {
        return;
    }

    m_inferenceWorkerPtr->Stop();
    if (!m_inferenceWorkerPtr->wait(3000)) {
        qWarning().noquote() << "推理线程未在 3 秒内退出";
        m_inferenceWorkerPtr->terminate();
        m_inferenceWorkerPtr->wait(1000);
    }
    m_inferenceWorkerPtr.reset();
}

/** @brief 点击"启动" */
void MainWindow::Click_startCameraButton()
{
    StartCamera();
}

/** @brief 点击"停止" */
void MainWindow::Click_stopCameraButton()
{
    StopCamera();
}

/** @brief 点击"重启摄像头"：先停后启 */
void MainWindow::Click_restartCameraButton()
{
    StopCamera();
    StartCamera();
}

/**
 * @brief 打开单人录入窗口
 *
 * 前提：人脸库可用、摄像头在跑。
 * dialog.exec() 是模态阻塞，期间主窗口仍在处理事件（帧照常显示）。
 * m_enrollDialogPtr 在窗口存活期间指向栈上对象，主窗口据此把帧/结果转发过去，
 * 并在"识别到人"时跳过写考勤。
 */
void MainWindow::Click_enrollButton()
{
    if (!m_databasePtr) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("人脸库不可用，请检查日志"));
        return;
    }
    if (!m_cameraSourcePtr || !m_cameraSourcePtr->isRunning()) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("请先启动摄像头"));
        return;
    }

    EnrollDialog dialog(m_databasePtr.get(), this);
    m_enrollDialogPtr = &dialog;
    dialog.exec();
    m_enrollDialogPtr = nullptr;

    UpdatePersonCount();
}

/**
 * @brief 打开批量录入窗口（前提同单人录入）
 */
void MainWindow::Click_batchEnrollButton()
{
    if (!m_databasePtr) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("人脸库不可用，请检查日志"));
        return;
    }
    if (!m_cameraSourcePtr || !m_cameraSourcePtr->isRunning()) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("请先启动摄像头"));
        return;
    }

    BatchEnrollDialog dialog(m_databasePtr.get(), this);
    m_batchEnrollDialogPtr = &dialog;
    dialog.exec();
    m_batchEnrollDialogPtr = nullptr;

    UpdatePersonCount();
}

/**
 * @brief 打开人员管理窗口（不要求摄像头运行）
 */
void MainWindow::Click_personManagerButton()
{
    if (!m_databasePtr) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("人脸库不可用，请检查日志"));
        return;
    }

    PersonManagerDialog dialog(m_databasePtr.get(), m_attendanceDbPtr.get(), this);
    dialog.exec();

    UpdatePersonCount();
}

/**
 * @brief 打开考勤记录窗口
 */
void MainWindow::Click_attendanceButton()
{
    if (!m_attendanceDbPtr) {
        QMessageBox::warning(this, QStringLiteral("提示"),
                             QStringLiteral("考勤库不可用，请检查日志"));
        return;
    }

    AttendanceDialog dialog(m_attendanceDbPtr.get(), this);
    dialog.exec();
}

/**
 * @brief 收到采集线程的新帧
 *
 * - 记录时间戳给看门狗用；有帧就清零重启计数；
 * - 第一帧到达后清掉画布上的连接提示；
 * - 画到主画布；
 * - 若录入窗口开着，同时转发一帧给它（两个窗口共用同一路视频）。
 */
void MainWindow::FrameReadySlot_CameraSource(QImage image)
{
    m_lastFrameMs = QDateTime::currentMSecsSinceEpoch();
    m_watchdogRestartCount = 0;  // 有帧就视为恢复正常

    if (!m_hasReceivedFrame) {
        // 首帧到达后清掉"摄像头已连接"，避免提示一直压在画面上
        m_hasReceivedFrame = true;
        m_videoCanvasPtr->SetStatusText(QString());
    }
    m_videoCanvasPtr->UpdateFrame(image);

    if (m_enrollDialogPtr) {
        m_enrollDialogPtr->UpdateFrame(image);
    }
    if (m_batchEnrollDialogPtr) {
        m_batchEnrollDialogPtr->UpdateFrame(image);
    }
}

/**
 * @brief 采集错误
 *
 * 画布上只显示第一行（完整信息在日志里），状态栏提示用户重启摄像头。
 */
void MainWindow::ErrorSlot_CameraSource(QString message)
{
    qWarning().noquote() << "采集错误:" << message;

    // 画布底部只放第一行，完整信息留在日志里，避免长文本溢出
    const QString firstLine = message.section(QLatin1Char('\n'), 0, 0);
    m_videoCanvasPtr->SetStatusText(firstLine);
    m_statusLabelPtr->setText(QStringLiteral("采集错误，请重启摄像头"));
}

/**
 * @brief 摄像头打开成功
 */
void MainWindow::OpenedSlot_CameraSource(int width, int height)
{
    m_statusLabelPtr->setText(QStringLiteral("运行中 %1×%2").arg(width).arg(height));
    m_videoCanvasPtr->SetStatusText(QStringLiteral("摄像头已连接"));
}

/**
 * @brief 收到一帧推理结果
 *
 * 画布负责画框/标签；录入窗口开着时，把结果也转发过去（用于质量提示）。
 */
void MainWindow::ResultSlot_InferenceWorker(DetectionResult result)
{
    m_latestResult = result;
    m_videoCanvasPtr->SetResults(result);

    if (m_enrollDialogPtr) {
        m_enrollDialogPtr->UpdateResults(result);
    }
    if (m_batchEnrollDialogPtr) {
        m_batchEnrollDialogPtr->UpdateResults(result);
    }
}

/**
 * @brief 推理致命错误（模型缺失/加载失败/未绑定信箱）
 */
void MainWindow::ErrorSlot_InferenceWorker(QString message)
{
    qWarning().noquote() << "推理错误:" << message;

    const QString firstLine = message.section(QLatin1Char('\n'), 0, 0);
    m_videoCanvasPtr->SetStatusText(firstLine);
    m_statusLabelPtr->setText(QStringLiteral("推理不可用（模型缺失？）"));
}

/**
 * @brief 推理降级警告（活体/特征/闸门模型缺失等）
 */
void MainWindow::WarningSlot_InferenceWorker(QString message)
{
    qWarning().noquote() << "推理警告:" << message;
    m_statusLabelPtr->setText(QStringLiteral("运行中（部分功能未启用，详见日志）"));
}

/**
 * @brief 启动看门狗
 *
 * 检查间隔取超时时间的一半，保证超时后最多半个周期就能发现。
 * 最短检查间隔 1 秒，最短超时 3 秒。
 */
void MainWindow::StartWatchdog()
{
    const RuntimeConfig &configRef = AppConfig::Instance().GetRuntime();
    if (!configRef.isWatchdogEnabled) {
        qInfo().noquote() << "看门狗已关闭";
        return;
    }

    const int timeoutSeconds = qMax(3, configRef.watchdogTimeoutSeconds);
    m_watchdogTimerPtr = new QTimer(this);
    connect(m_watchdogTimerPtr, &QTimer::timeout, this, &MainWindow::CheckWatchdogSlot);
    m_watchdogTimerPtr->start(qMax(1000, timeoutSeconds * 1000 / 2));
    qInfo().noquote() << "看门狗已启动，超时" << timeoutSeconds << "秒";
}

/**
 * @brief 看门狗检查
 *
 * 只监控"摄像头正在运行"的情况：
 * - 距上一帧在超时范围内 -> 正常，返回；
 * - 超时 -> 重启次数 +1，超过上限则 exit(2) 交给 systemd；否则 Stop/Start 重启。
 *
 * 注意 m_watchdogRestartCount 会在收到新帧时清零（FrameReadySlot），
 * 所以"重启后恢复出帧"会自动重置计数。
 */
void MainWindow::CheckWatchdogSlot()
{
    if (!m_cameraSourcePtr || !m_cameraSourcePtr->isRunning()) {
        m_watchdogRestartCount = 0;
        return;
    }

    const RuntimeConfig &configRef = AppConfig::Instance().GetRuntime();
    const qint64 timeoutMs = static_cast<qint64>(qMax(3, configRef.watchdogTimeoutSeconds)) * 1000;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const qint64 elapsedMs = nowMs - m_lastFrameMs;

    if (m_lastFrameMs > 0 && elapsedMs <= timeoutMs) {
        return;  // 正常出帧
    }

    ++m_watchdogRestartCount;
    qWarning().noquote() << QStringLiteral("看门狗：超过 %1 秒无新帧（第 %2 次），重启摄像头")
                                .arg(timeoutMs / 1000)
                                .arg(m_watchdogRestartCount);

    if (m_watchdogRestartCount > qMax(1, configRef.watchdogMaxRestarts)) {
        qCritical().noquote() << "看门狗：连续重启失败，退出进程等待 systemd 重启";
        QCoreApplication::exit(2);
        return;
    }

    StopCamera();
    StartCamera();
}

/**
 * @brief 身份确认事件 → 写考勤
 *
 * 这是"识别 → 打卡"的闭环点：
 * 1) 录入窗口开着时不写（避免边录边打卡）；
 * 2) 调 AttendanceDatabase::CheckIn（内部处理上班/下班判定与去重）；
 * 3) 真正写入新记录时，在画面中央弹 3 秒提示，并刷新最近打卡列表。
 *
 * 活体未通过时推理线程不会发这个信号，所以这里不用再检查活体。
 */
void MainWindow::RecognizedSlot_InferenceWorker(qint64 personId,
                                                QString name,
                                                QString employeeNo,
                                                float similarity)
{
    Q_UNUSED(employeeNo);

    // 录入期间不写考勤，避免边录边打卡
    if (m_enrollDialogPtr || m_batchEnrollDialogPtr) {
        return;
    }

    if (!m_attendanceDbPtr) {
        return;
    }

    CheckResult result;
    if (!m_attendanceDbPtr->CheckIn(personId, name, similarity, result)) {
        qWarning().noquote() << "打卡失败:" << name;
        return;
    }

    if (result.isWritten) {
        m_videoCanvasPtr->ShowToast(result.message);
        RefreshRecentChecks();
    }
}
