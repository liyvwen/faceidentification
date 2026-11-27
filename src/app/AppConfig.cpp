/**
 * @file AppConfig.cpp
 * @brief 应用配置读取实现
 *
 * 阅读提示：这里把 config.ini 的每个键（如 camera/width）逐条读进对应的结构体。
 * 所有 settings.value() 的第二个参数都是"配置文件缺这个键时的默认值"，
 * 所以删掉某一行配置程序也不会崩，只是回到默认值。
 */

#include "app/AppConfig.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>

/**
 * @brief 获取全局配置单例
 *
 * 静态局部变量只在首次调用时构造，天然线程安全；main() 里加载一次后不再修改。
 */
AppConfig &AppConfig::Instance()
{
    static AppConfig instance;
    return instance;
}

/**
 * @brief 读取 config.ini
 *
 * 查找顺序：
 * 1) 传入的相对路径按"可执行文件所在目录"解析（开发时就是 build/ 下的程序）；
 * 2) 如果那里没有，再试可执行文件的上一级目录（部署时程序在 bin/、配置在 ../config/）。
 * 文件不存在时返回 false，调用方会退回默认配置并打印警告。
 */
bool AppConfig::Load(const QString &filePath)
{
    const QDir appDir(QCoreApplication::applicationDirPath());
    const bool isRelative = QFileInfo(filePath).isRelative();

    QString absolutePath = isRelative ? appDir.filePath(filePath) : filePath;

    // 兼容安装布局：可执行文件在 bin/，配置在上一级 config/
    if (isRelative && !QFileInfo::exists(absolutePath)) {
        QDir parentDir(appDir);
        if (parentDir.cdUp()) {
            const QString siblingPath = parentDir.filePath(filePath);
            if (QFileInfo::exists(siblingPath)) {
                absolutePath = siblingPath;
            }
        }
    }

    m_configPath = absolutePath;

    if (!QFileInfo::exists(absolutePath)) {
        return false;
    }

    // IniFormat + UTF-8：支持中文键值和注释
    QSettings settings(absolutePath, QSettings::IniFormat);
    settings.setIniCodec("UTF-8");

    // ---- [camera] 摄像头 ----
    m_camera.type = settings.value(QStringLiteral("camera/type"), m_camera.type).toString();
    m_camera.width = settings.value(QStringLiteral("camera/width"), m_camera.width).toInt();
    m_camera.height = settings.value(QStringLiteral("camera/height"), m_camera.height).toInt();
    m_camera.fps = settings.value(QStringLiteral("camera/fps"), m_camera.fps).toInt();
    m_camera.usbIndex = settings.value(QStringLiteral("camera/usb_index"), m_camera.usbIndex).toInt();
    m_camera.rotation = settings.value(QStringLiteral("camera/rotation"), m_camera.rotation).toInt();
    m_camera.mjpegQuality =
        settings.value(QStringLiteral("camera/mjpeg_quality"), m_camera.mjpegQuality).toInt();
    m_camera.pipelineOverride =
        settings.value(QStringLiteral("camera/pipeline"), m_camera.pipelineOverride).toString();

    // ---- [ui] 界面 ----
    m_ui.isFullscreen = settings.value(QStringLiteral("ui/fullscreen"), m_ui.isFullscreen).toBool();
    m_ui.windowTitle =
        settings.value(QStringLiteral("ui/window_title"), m_ui.windowTitle).toString();

    // ---- [gate] 人体闸门 ----
    m_gate.isEnabled =
        settings.value(QStringLiteral("gate/enabled"), m_gate.isEnabled).toBool();
    m_gate.modelPath =
        settings.value(QStringLiteral("gate/model"), m_gate.modelPath).toString();
    m_gate.intervalFrames =
        settings.value(QStringLiteral("gate/interval_frames"), m_gate.intervalFrames).toInt();
    m_gate.scoreThreshold =
        settings.value(QStringLiteral("gate/score_threshold"), m_gate.scoreThreshold).toFloat();
    m_gate.nmsThreshold =
        settings.value(QStringLiteral("gate/nms_threshold"), m_gate.nmsThreshold).toFloat();

    // ---- [model] 模型 ----
    m_model.faceDetectorPath =
        settings.value(QStringLiteral("model/face_detector"), m_model.faceDetectorPath).toString();
    m_model.faceRecognizerPath =
        settings.value(QStringLiteral("model/face_recognizer"), m_model.faceRecognizerPath).toString();
    m_model.inputWidth = settings.value(QStringLiteral("model/input_width"), m_model.inputWidth).toInt();
    m_model.inputHeight =
        settings.value(QStringLiteral("model/input_height"), m_model.inputHeight).toInt();
    m_model.scoreThreshold =
        settings.value(QStringLiteral("model/score_threshold"), m_model.scoreThreshold).toFloat();
    m_model.nmsThreshold =
        settings.value(QStringLiteral("model/nms_threshold"), m_model.nmsThreshold).toFloat();

    // ---- [track] 跟踪 ----
    m_track.iouThreshold =
        settings.value(QStringLiteral("track/iou_threshold"), m_track.iouThreshold).toFloat();
    m_track.maxMissedFrames =
        settings.value(QStringLiteral("track/max_missed_frames"), m_track.maxMissedFrames).toInt();

    // ---- [recognize] 识别 ----
    m_recognize.similarityThreshold =
        settings.value(QStringLiteral("recognize/similarity_threshold"),
                       m_recognize.similarityThreshold)
            .toFloat();
    m_recognize.marginThreshold =
        settings.value(QStringLiteral("recognize/margin_threshold"), m_recognize.marginThreshold)
            .toFloat();
    m_recognize.voteFrames =
        settings.value(QStringLiteral("recognize/vote_frames"), m_recognize.voteFrames).toInt();
    m_recognize.minConfirmVotes =
        settings.value(QStringLiteral("recognize/min_confirm_votes"), m_recognize.minConfirmVotes)
            .toInt();
    m_recognize.intervalFrames =
        settings.value(QStringLiteral("recognize/interval_frames"), m_recognize.intervalFrames)
            .toInt();
    m_recognize.minFaceWidth =
        settings.value(QStringLiteral("recognize/min_face_width"), m_recognize.minFaceWidth).toInt();
    m_recognize.minBlurScore =
        settings.value(QStringLiteral("recognize/min_blur_score"), m_recognize.minBlurScore)
            .toDouble();

    // ---- [database] 数据库 ----
    m_database.path =
        settings.value(QStringLiteral("database/path"), m_database.path).toString();

    // ---- [enroll] 录入 ----
    m_enroll.maxSamples =
        settings.value(QStringLiteral("enroll/max_samples"), m_enroll.maxSamples).toInt();
    m_enroll.minFaceWidth =
        settings.value(QStringLiteral("enroll/min_face_width"), m_enroll.minFaceWidth).toInt();
    m_enroll.minBlurScore =
        settings.value(QStringLiteral("enroll/min_blur_score"), m_enroll.minBlurScore).toDouble();
    m_enroll.duplicateThreshold =
        settings.value(QStringLiteral("enroll/duplicate_threshold"), m_enroll.duplicateThreshold)
            .toFloat();

    // ---- [attendance] 考勤 ----
    m_attendance.dedupMinutes =
        settings.value(QStringLiteral("attendance/dedup_minutes"), m_attendance.dedupMinutes)
            .toInt();
    m_attendance.workStart =
        settings.value(QStringLiteral("attendance/work_start"), m_attendance.workStart).toString();
    m_attendance.workEnd =
        settings.value(QStringLiteral("attendance/work_end"), m_attendance.workEnd).toString();
    m_attendance.lateGraceMinutes =
        settings.value(QStringLiteral("attendance/late_grace_minutes"),
                       m_attendance.lateGraceMinutes)
            .toInt();
    m_attendance.recentCount =
        settings.value(QStringLiteral("attendance/recent_count"), m_attendance.recentCount).toInt();

    // ---- [liveness] 活体 ----
    m_liveness.isEnabled =
        settings.value(QStringLiteral("liveness/enabled"), m_liveness.isEnabled).toBool();
    m_liveness.modelPath =
        settings.value(QStringLiteral("liveness/model"), m_liveness.modelPath).toString();
    m_liveness.threshold =
        settings.value(QStringLiteral("liveness/threshold"), m_liveness.threshold).toFloat();
    m_liveness.realClassIndex =
        settings.value(QStringLiteral("liveness/real_class_index"), m_liveness.realClassIndex)
            .toInt();
    m_liveness.cropScale =
        settings.value(QStringLiteral("liveness/crop_scale"), m_liveness.cropScale).toFloat();
    m_liveness.retryIntervalFrames =
        settings.value(QStringLiteral("liveness/retry_interval_frames"),
                       m_liveness.retryIntervalFrames)
            .toInt();
    m_liveness.maxAttempts =
        settings.value(QStringLiteral("liveness/max_attempts"), m_liveness.maxAttempts).toInt();
    m_liveness.isInputBgr =
        settings.value(QStringLiteral("liveness/input_bgr"), m_liveness.isInputBgr).toBool();
    m_liveness.isDebugDump =
        settings.value(QStringLiteral("liveness/debug_dump"), m_liveness.isDebugDump).toBool();

    // ---- [log] 日志 ----
    m_log.directory =
        settings.value(QStringLiteral("log/directory"), m_log.directory).toString();
    m_log.level = settings.value(QStringLiteral("log/level"), m_log.level).toString();
    m_log.keepDays = settings.value(QStringLiteral("log/keep_days"), m_log.keepDays).toInt();

    // ---- [app] 运行监控 ----
    m_runtime.isWatchdogEnabled =
        settings.value(QStringLiteral("app/watchdog_enabled"), m_runtime.isWatchdogEnabled)
            .toBool();
    m_runtime.watchdogTimeoutSeconds =
        settings.value(QStringLiteral("app/watchdog_timeout_seconds"),
                       m_runtime.watchdogTimeoutSeconds)
            .toInt();
    m_runtime.watchdogMaxRestarts =
        settings.value(QStringLiteral("app/watchdog_max_restarts"),
                       m_runtime.watchdogMaxRestarts)
            .toInt();

    return true;
}

/** @brief 取摄像头配置（采集模块用） */
const CameraConfig &AppConfig::GetCamera() const
{
    return m_camera;
}

/** @brief 取界面配置（MainWindow 用） */
const UiConfig &AppConfig::GetUi() const
{
    return m_ui;
}

/** @brief 取人体闸门配置（InferenceWorker 用） */
const GateConfig &AppConfig::GetGate() const
{
    return m_gate;
}

/** @brief 取模型配置（各推理器与自检用） */
const ModelConfig &AppConfig::GetModel() const
{
    return m_model;
}

/** @brief 取跟踪配置（IouTracker 用） */
const TrackConfig &AppConfig::GetTrack() const
{
    return m_track;
}

/** @brief 取识别配置（InferenceWorker 用） */
const RecognizeConfig &AppConfig::GetRecognize() const
{
    return m_recognize;
}

/** @brief 取数据库配置（MainWindow 打开人脸库/考勤库时用） */
const DatabaseConfig &AppConfig::GetDatabase() const
{
    return m_database;
}

/** @brief 取录入配置（EnrollDialog / BatchEnrollDialog 用） */
const EnrollConfig &AppConfig::GetEnroll() const
{
    return m_enroll;
}

/** @brief 取考勤配置（AttendanceDatabase 用） */
const AttendanceConfig &AppConfig::GetAttendance() const
{
    return m_attendance;
}

/** @brief 取活体配置（InferenceWorker / 录入窗口用） */
const LivenessConfig &AppConfig::GetLiveness() const
{
    return m_liveness;
}

/** @brief 取日志配置（main.cpp 用） */
const LogConfig &AppConfig::GetLog() const
{
    return m_log;
}

/** @brief 取运行监控配置（MainWindow 看门狗用） */
const RuntimeConfig &AppConfig::GetRuntime() const
{
    return m_runtime;
}

/**
 * @brief 相对路径转绝对路径
 *
 * 先看"可执行文件目录/相对路径"是否存在；不存在再看"上一级目录/相对路径"。
 * 两处都没有时返回第一个候选路径，让后续的"文件不存在"日志能显示开发者预期的位置。
 */
QString AppConfig::ResolvePath(const QString &pathRef) const
{
    if (QFileInfo(pathRef).isAbsolute()) {
        return pathRef;
    }

    const QDir appDir(QCoreApplication::applicationDirPath());
    const QString directPath = appDir.filePath(pathRef);
    if (QFileInfo::exists(directPath)) {
        return directPath;
    }

    // 兼容安装布局：可执行文件在 bin/，模型在上一级 models/
    QDir parentDir(appDir);
    if (parentDir.cdUp()) {
        const QString parentPath = parentDir.filePath(pathRef);
        if (QFileInfo::exists(parentPath)) {
            return parentPath;
        }
    }

    return directPath;
}

/** @brief 本次实际加载的配置文件路径（启动日志会打印） */
const QString &AppConfig::GetConfigPath() const
{
    return m_configPath;
}
