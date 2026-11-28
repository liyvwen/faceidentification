/**
 * @file main.cpp
 * @brief 程序入口：日志 → 配置 → 自检 → 信号处理 → 主窗口
 *
 * 阅读提示：这是整条主线的起点。按下面的注释顺序读，就能知道
 * "程序启动后先做了什么、参数从哪来、界面在哪创建"。
 */

#include <QApplication>
#include <QColor>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QPalette>
#include <QStringList>
#include <QStyleFactory>

#include "app/AppConfig.h"
#include "app/Logger.h"
#include "app/StartupCheck.h"
#include "infer/FaceTypes.h"
#include "ui/MainWindow.h"

namespace
{
/**
 * @brief 深色调色板
 *
 * QSS 覆盖不到的控件（下拉箭头、微调按钮、复选框勾选标记、日历弹窗等）
 * 由 Fusion 风格按调色板绘制，这里给出与 style.qss 一致的深色取值。
 */
QPalette BuildDarkPalette()
{
    QPalette palette;
    palette.setColor(QPalette::Window, QColor(27, 30, 36));
    palette.setColor(QPalette::WindowText, QColor(215, 219, 224));
    palette.setColor(QPalette::Base, QColor(31, 35, 41));
    palette.setColor(QPalette::AlternateBase, QColor(35, 40, 48));
    palette.setColor(QPalette::Text, QColor(215, 219, 224));
    palette.setColor(QPalette::Button, QColor(42, 47, 55));
    palette.setColor(QPalette::ButtonText, QColor(215, 219, 224));
    palette.setColor(QPalette::BrightText, QColor(255, 255, 255));
    palette.setColor(QPalette::Highlight, QColor(49, 72, 94));
    palette.setColor(QPalette::HighlightedText, QColor(255, 255, 255));
    palette.setColor(QPalette::ToolTipBase, QColor(42, 47, 55));
    palette.setColor(QPalette::ToolTipText, QColor(227, 231, 236));
    palette.setColor(QPalette::PlaceholderText, QColor(130, 138, 148));

    palette.setColor(QPalette::Disabled, QPalette::Text, QColor(107, 114, 128));
    palette.setColor(QPalette::Disabled, QPalette::WindowText, QColor(107, 114, 128));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(107, 114, 128));
    return palette;
}
}

int main(int argc, char *argv[])
{
    // 1) 创建 Qt 应用对象（必须有它才能用窗口、事件循环、QSettings）
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("faceidentification"));
    QApplication::setApplicationVersion(QStringLiteral(APP_VERSION));

    // 2) 注册自定义类型，跨线程信号槽（queued connection）传 DetectionResult 时需要
    qRegisterMetaType<DetectionResult>("DetectionResult");

    // 3) 先装日志处理器：后续任何一步失败都能留下日志
    Logger::Install();

    // 3.5) 统一界面风格：Fusion 风格 + 深色调色板 + 全局 QSS（resources/style.qss）
    QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    QApplication::setPalette(BuildDarkPalette());

    QFile styleFile(QStringLiteral(":/style.qss"));
    if (styleFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        app.setStyleSheet(QString::fromUtf8(styleFile.readAll()));
        styleFile.close();
    } else {
        qWarning().noquote() << "样式表加载失败: :/style.qss";
    }

    // 4) 解析命令行，只支持 --config/-c 指定配置文件
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("树莓派人脸识别考勤系统"));
    parser.addHelpOption();
    parser.addVersionOption();

    const QCommandLineOption configOption(
        QStringList() << QStringLiteral("c") << QStringLiteral("config"),
        QStringLiteral("配置文件路径"),
        QStringLiteral("path"),
        QStringLiteral("config/config.ini"));
    parser.addOption(configOption);
    parser.process(app);

    // 5) 读取配置；成功后按配置里的日志目录/级别重新配置日志
    const QString configPath = parser.value(configOption);
    const bool isConfigLoaded = AppConfig::Instance().Load(configPath);

    if (isConfigLoaded) {
        const LogConfig &logConfigRef = AppConfig::Instance().GetLog();
        Logger::Configure(AppConfig::Instance().ResolvePath(logConfigRef.directory),
                          logConfigRef.level,
                          logConfigRef.keepDays);
        qInfo().noquote() << "配置文件:" << AppConfig::Instance().GetConfigPath();
    } else {
        // 配置读不到不算致命：所有字段有默认值，程序仍可启动（但模型路径多半不对）
        qWarning().noquote() << "配置文件不存在或读取失败，使用默认配置:" << configPath;
        Logger::Configure(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("logs")),
                          QStringLiteral("info"),
                          7);
    }

    // 6) 打印启动自检（配置、模型、数据库、日志、阈值）
    StartupCheck::Run();

    // 7) 让 SIGTERM/SIGINT 走 Qt 的正常退出流程（systemctl stop 时能优雅收尾）
    InstallSignalHandlers(&app);

    // 8) 创建主窗口并进入事件循环；窗口自己会在 300 ms 后启动摄像头
    MainWindow window;
    window.show();

    return app.exec();
}
