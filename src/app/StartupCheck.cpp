/**
 * @file StartupCheck.cpp
 * @brief 启动自检实现
 *
 * 阅读提示：这是一段"只打印、不改行为"的代码。
 * 它把关键的运行条件逐项打勾，方便现场部署时快速定位缺失的文件或参数。
 */

#include "app/StartupCheck.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFileInfo>

#include "app/AppConfig.h"

namespace
{
int g_warningCount = 0;   ///< 本次自检发现的警告数

/**
 * @brief 检查某个文件路径是否存在，并把结果写日志
 * @param titleRef 项目名称（如"模型[人脸检测]"）
 * @param pathRef 待检查的绝对路径
 *
 * 存在 -> INFO；缺失 -> WARNING 且警告数 +1。
 */
void ReportPath(const QString &titleRef, const QString &pathRef)
{
    if (QFileInfo::exists(pathRef)) {
        qInfo().noquote() << QStringLiteral("%1: OK  %2").arg(titleRef, pathRef);
    } else {
        ++g_warningCount;
        qWarning().noquote() << QStringLiteral("%1: 缺失  %2").arg(titleRef, pathRef);
    }
}
}

/** 
 * @brief 打印启动摘要
 *
 * 检查顺序与程序实际依赖一致：版本/配置 → 摄像头 → 模型 → 数据库 → 日志 → 阈值。
 */
int StartupCheck::Run()
{
    g_warningCount = 0;

    const AppConfig &configRef = AppConfig::Instance();
    const CameraConfig &cameraConfigRef = configRef.GetCamera();
    const ModelConfig &modelConfigRef = configRef.GetModel();
    const RecognizeConfig &recognizeConfigRef = configRef.GetRecognize();
    const LivenessConfig &livenessConfigRef = configRef.GetLiveness();
    const LogConfig &logConfigRef = configRef.GetLog();

    qInfo().noquote() << "========== 启动自检 ==========";
#ifndef APP_VERSION
#define APP_VERSION "unknown"
#endif
    qInfo().noquote() << "版本:" << APP_VERSION;
    qInfo().noquote() << "配置:" << configRef.GetConfigPath();

    qInfo().noquote() << QStringLiteral("摄像头: type=%1 %2x%3@%4 rotation=%5 mjpeg=%6")
                             .arg(cameraConfigRef.type)
                             .arg(cameraConfigRef.width)
                             .arg(cameraConfigRef.height)
                             .arg(cameraConfigRef.fps)
                             .arg(cameraConfigRef.rotation)
                             .arg(cameraConfigRef.mjpegQuality);

    // 人脸检测与特征是硬依赖：缺了它们，检测/识别都无法工作
    ReportPath(QStringLiteral("模型[人脸检测]"),
               configRef.ResolvePath(modelConfigRef.faceDetectorPath));
    ReportPath(QStringLiteral("模型[人脸特征]"),
               configRef.ResolvePath(modelConfigRef.faceRecognizerPath));

    // 活体与人体闸门是可选功能：关闭或缺模型时自动降级，只警告不退出
    if (livenessConfigRef.isEnabled) {
        ReportPath(QStringLiteral("模型[活体]"),
                   configRef.ResolvePath(livenessConfigRef.modelPath));
    } else {
        qInfo().noquote() << "活体: 已关闭（liveness/enabled=false）";
    }

    const GateConfig &gateConfigRef = configRef.GetGate();
    if (gateConfigRef.isEnabled) {
        ReportPath(QStringLiteral("模型[人体闸门]"),
                   configRef.ResolvePath(gateConfigRef.modelPath));
    } else {
        qInfo().noquote() << "人体闸门: 已关闭（gate/enabled=false）";
    }

    // 数据库目录若不存在，这里尝试创建；创建失败才算警告
    const QString databasePath = configRef.ResolvePath(configRef.GetDatabase().path);
    const QFileInfo databaseInfo(databasePath);
    QDir databaseDir = databaseInfo.absoluteDir();
    if (!databaseDir.exists() && !databaseDir.mkpath(QStringLiteral("."))) {
        ++g_warningCount;
        qWarning().noquote() << "数据库目录不可创建:" << databaseDir.absolutePath();
    } else {
        qInfo().noquote() << "人脸库:" << databasePath;
    }

    const QString logDirectory = configRef.ResolvePath(logConfigRef.directory);
    qInfo().noquote() << QStringLiteral("日志: %1（级别 %2，保留 %3 天）")
                             .arg(logDirectory, logConfigRef.level)
                             .arg(logConfigRef.keepDays);

    qInfo().noquote() << QStringLiteral("识别: 阈值 %1，间隔 %2，投票 %3/%4")
                             .arg(recognizeConfigRef.similarityThreshold, 0, 'f', 2)
                             .arg(recognizeConfigRef.marginThreshold, 0, 'f', 2)
                             .arg(recognizeConfigRef.minConfirmVotes)
                             .arg(recognizeConfigRef.voteFrames);

    qInfo().noquote() << QStringLiteral("活体: 阈值 %1，类别下标 %2，裁剪倍数 %3")
                             .arg(livenessConfigRef.threshold, 0, 'f', 2)
                             .arg(livenessConfigRef.realClassIndex)
                             .arg(livenessConfigRef.cropScale, 0, 'f', 1);

    if (g_warningCount > 0) {
        qWarning().noquote()
            << QStringLiteral("========== 自检结束：%1 项警告 ==========").arg(g_warningCount);
    } else {
        qInfo().noquote() << "========== 自检结束：全部正常 ==========";
    }

    return g_warningCount;
}
