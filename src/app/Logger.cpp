/**
 * @file Logger.cpp
 * @brief 日志器实现
 */

#include "app/Logger.h"

#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QSocketNotifier>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>

#ifdef Q_OS_UNIX
#include <csignal>
#include <unistd.h>
#endif

namespace
{
constexpr int SEVERITY_DEBUG = 0;     ///< 调试
constexpr int SEVERITY_INFO = 1;      ///< 常规信息
constexpr int SEVERITY_WARNING = 2;   ///< 警告
constexpr int SEVERITY_CRITICAL = 3;  ///< 严重错误

std::mutex g_logMutex;        ///< 保护下面几个全局变量的锁（日志可能从多个线程写）
std::ofstream g_logStream;    ///< 当前打开的日志文件
QString g_logDirectory;       ///< 日志目录
QString g_currentDate;        ///< 当前日志文件对应的日期（yyyyMMdd），用于跨天切换
int g_minSeverity = SEVERITY_INFO;  ///< 低于该级别的消息直接丢弃
int g_keepDays = 7;                 ///< 日志保留天数

/**
 * @brief 把 Qt 消息类型转成日志行里的级别文字
 */
const char *LevelTag(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg:
        return "DEBUG";
    case QtInfoMsg:
        return "INFO";
    case QtWarningMsg:
        return "WARN";
    case QtCriticalMsg:
        return "ERROR";
    case QtFatalMsg:
        return "FATAL";
    }
    return "INFO";
}

/**
 * @brief 把 Qt 消息类型转成内部严重度（用于级别过滤）
 */
int SeverityOf(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg:
        return SEVERITY_DEBUG;
    case QtInfoMsg:
        return SEVERITY_INFO;
    case QtWarningMsg:
        return SEVERITY_WARNING;
    case QtCriticalMsg:
    case QtFatalMsg:
        return SEVERITY_CRITICAL;
    }
    return SEVERITY_INFO;
}

/**
 * @brief 需要时打开当天的日志文件；跨天时自动关闭旧文件、打开新文件
 *
 * 调用方必须已持有 g_logMutex。
 */
void OpenLogFileIfNeeded()
{
    const QString dateText = QDate::currentDate().toString(QStringLiteral("yyyyMMdd"));
    if (g_logStream.is_open() && dateText == g_currentDate) {
        return;
    }

    if (g_logStream.is_open()) {
        g_logStream.close();
    }

    QDir().mkpath(g_logDirectory);
    g_currentDate = dateText;

    const QString filePath =
        QDir(g_logDirectory).filePath(QStringLiteral("app_%1.log").arg(dateText));
    g_logStream.open(filePath.toStdString(), std::ios::app);
}
}

/**
 * @brief 安装日志处理器
 *
 * 先给一个默认目录（可执行文件旁的 logs/），保证配置文件读取失败时也有日志可看。
 */
void Logger::Install()
{
    g_logDirectory =
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("logs"));
    g_minSeverity = SEVERITY_INFO;
    qInstallMessageHandler(&Logger::HandleMessage);
}

/**
 * @brief 应用配置文件里的日志参数
 *
 * 关闭已打开的旧文件，下次写日志时按新目录重新打开；然后立即清理过期日志。
 */
void Logger::Configure(const QString &directory, const QString &level, int keepDays)
{
    {
        std::lock_guard<std::mutex> lockRef(g_logMutex);
        if (g_logStream.is_open()) {
            g_logStream.close();
        }
        g_logDirectory = directory;
        g_currentDate.clear();
        g_minSeverity = SeverityFromLevel(level);
        g_keepDays = (keepDays > 0) ? keepDays : 7;
    }
    CleanupOldLogs();
}

/**
 * @brief 当前日志文件路径
 *
 * 未真正写过日志时流还没打开，此时返回空串。
 */
QString Logger::CurrentFilePath()
{
    std::lock_guard<std::mutex> lockRef(g_logMutex);
    if (!g_logStream.is_open()) {
        return QString();
    }
    return QDir(g_logDirectory).filePath(QStringLiteral("app_%1.log").arg(g_currentDate));
}

/**
 * @brief 配置项 level 的文字 -> 内部严重度
 *
 * 无法识别时按 info 处理，避免用户把 level 写错导致一条日志都看不到。
 */
int Logger::SeverityFromLevel(const QString &levelStr)
{
    const QString lower = levelStr.trimmed().toLower();
    if (lower == QStringLiteral("debug")) {
        return SEVERITY_DEBUG;
    }
    if (lower == QStringLiteral("warning") || lower == QStringLiteral("warn")) {
        return SEVERITY_WARNING;
    }
    if (lower == QStringLiteral("error") || lower == QStringLiteral("critical")) {
        return SEVERITY_CRITICAL;
    }
    return SEVERITY_INFO;
}

/**
 * @brief 删除过期日志
 *
 * 文件名约定为 app_yyyyMMdd.log，从文件名里取日期，和今天相差超过 keepDays 就删。
 * 不符合命名规则的文件一律不碰。
 */
void Logger::CleanupOldLogs()
{
    QDir dir(g_logDirectory);
    if (!dir.exists()) {
        return;
    }

    const QDate today = QDate::currentDate();
    const QStringList files =
        dir.entryList({QStringLiteral("app_*.log")}, QDir::Files, QDir::Name);

    for (const QString &fileNameRef : files) {
        if (fileNameRef.size() < 12) {
            continue;
        }
        const QDate fileDate =
            QDate::fromString(fileNameRef.mid(4, 8), QStringLiteral("yyyyMMdd"));
        if (!fileDate.isValid()) {
            continue;
        }
        if (fileDate.daysTo(today) > g_keepDays) {
            dir.remove(fileNameRef);
        }
    }
}

/**
 * @brief 所有 qInfo/qWarning 等调用的最终落点
 *
 * 输出格式：`2026-11-27 20:00:00.123 [INFO] 消息`
 * - 低于配置级别的消息直接 return（不写 stderr 也不写文件）；
 * - stderr 每行立刻 flush，systemd/journalctl 能实时看到；
 * - 文件写入加锁并 flush，进程被 kill 时也不丢最后几行。
 */
void Logger::HandleMessage(QtMsgType type,
                           const QMessageLogContext &context,
                           const QString &message)
{
    Q_UNUSED(context);

    if (SeverityOf(type) < g_minSeverity) {
        return;
    }

    const QString timeText = QDateTime::currentDateTime().toString(
        QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
    const QString line =
        QStringLiteral("%1 [%2] %3").arg(timeText, QString::fromLatin1(LevelTag(type)), message);

    std::fprintf(stderr, "%s\n", line.toUtf8().constData());
    std::fflush(stderr);

    {
        std::lock_guard<std::mutex> lockRef(g_logMutex);
        OpenLogFileIfNeeded();
        if (g_logStream.is_open()) {
            g_logStream << line.toStdString() << '\n';
            g_logStream.flush();
        }
    }

    // Fatal 级别：写完日志后终止进程，行为和 Qt 默认一致
    if (type == QtFatalMsg) {
        std::abort();
    }
}

#ifdef Q_OS_UNIX
namespace
{
int g_signalPipe[2] = {-1, -1};   ///< 自管道：信号处理函数写、Qt 事件循环读

/**
 * @brief 真正的信号处理函数（只能是异步信号安全的操作）
 */
void SignalHandler(int /*signalNumber*/)
{
    if (g_signalPipe[1] >= 0) {
        const char value = 1;
        ::write(g_signalPipe[1], &value, 1);
    }
}
}
#endif

/**
 * @brief 把 SIGTERM/SIGINT 转成 Qt 的 quit()，让主窗口正常析构
 *
 * systemctl stop 发的是 SIGTERM；如果不处理，进程会被直接杀掉，
 * SQLite 事务和采集线程来不及收尾。
 */
void InstallSignalHandlers(QObject *parentPtr)
{
#ifdef Q_OS_UNIX
    if (::pipe(g_signalPipe) != 0) {
        return;
    }

    std::signal(SIGTERM, SignalHandler);
    std::signal(SIGINT, SignalHandler);

    auto *notifierPtr = new QSocketNotifier(g_signalPipe[0], QSocketNotifier::Read, parentPtr);
    QObject::connect(notifierPtr, &QSocketNotifier::activated, notifierPtr, [notifierPtr]() {
        notifierPtr->setEnabled(false);
        char value = 0;
        (void)::read(g_signalPipe[0], &value, 1);
        qInfo().noquote() << "收到退出信号，正在优雅关闭…";
        QCoreApplication::quit();
    });
#else
    Q_UNUSED(parentPtr);
#endif
}
