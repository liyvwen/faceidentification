/**
 * @file Logger.h
 * @brief 日志落盘：按天滚动、按级别过滤、保留天数
 *
 * 阅读提示：这个文件解决两件事——
 * 1) 把 qDebug()/qInfo()/qWarning() 的输出同时写进按天滚动的文件；
 * 2) 把 SIGTERM/SIGINT 变成 Qt 的退出事件，保证线程和数据库能正常收尾。
 * 它不参与人脸识别，读主线代码时可以跳过。
 */

#pragma once

#include <QDebug>
#include <QString>
#include <QtGlobal>

class QObject;

/**
 * @brief 全局日志器（只有静态方法，不需要创建对象）
 *
 * 安装后接管 Qt 的日志回调：每条消息既写到 stderr（systemd journal 能看到），
 * 也写到 logs/app_YYYYMMDD.log，跨天自动切换文件。
 */
class Logger
{
public:
    /**
     * @brief 安装日志处理器
     *
     * 必须在 QApplication 构造之后调用（要拿 applicationDirPath()）。
     * 此时先用默认目录 logs/；等配置文件读完后可再调用 Configure() 调整。
     */
    static void Install();

    /**
     * @brief 读取配置后调整日志参数，并清理过期日志
     * @param directory 日志目录绝对路径
     * @param level 级别字符串（debug/info/warning/error）
     * @param keepDays 保留天数，≤0 时按 7 天处理
     */
    static void Configure(const QString &directory, const QString &level, int keepDays);

    /**
     * @brief 当前正在写的日志文件路径（未打开文件时返回空串）
     */
    static QString CurrentFilePath();

private:
    /**
     * @brief Qt 消息处理器：格式化、过滤、写 stderr + 文件
     * @param type 消息级别（debug/info/warning/critical/fatal）
     * @param context 源码位置等上下文（本程序未使用）
     * @param message 日志正文
     */
    static void HandleMessage(QtMsgType type,
                              const QMessageLogContext &context,
                              const QString &message);

    /**
     * @brief 级别字符串转内部严重度（0=debug, 1=info, 2=warning, 3=critical）
     */
    static int SeverityFromLevel(const QString &levelStr);

    /**
     * @brief 删除超过保留天数的旧日志文件（启动/重新配置时调用一次）
     */
    static void CleanupOldLogs();
};

/**
 * @brief 安装 SIGTERM/SIGINT 信号处理，实现优雅退出
 *
 * Linux 信号处理函数里不能直接调 Qt，所以这里用"自管道"技巧：
 * 信号 -> 往管道写 1 字节 -> QSocketNotifier 在事件循环里读到 -> 调 QCoreApplication::quit()。
 * @param parentPtr QSocketNotifier 的父对象（通常传 &app，随应用析构）
 */
void InstallSignalHandlers(QObject *parentPtr);
