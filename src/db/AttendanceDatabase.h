/**
 * @file AttendanceDatabase.h
 * @brief 考勤数据库：打卡事件、去重、日报表、CSV 导出
 *
 * 阅读提示：只有当推理线程发出"身份确认 + 活体通过"事件后，MainWindow 才调用
 * CheckIn() 写一条考勤。本文件不参与识别，只负责"打卡规则"和"报表统计"。
 *
 * 打卡规则（都在 CheckIn 里）：
 * - 当天第一次打卡记"上班"（kind=0），之后记"下班"（kind=1）；
 * - 同一人 dedupMinutes 分钟内重复刷脸只算一次（返回 isDuplicate）；
 * - 状态（正常/迟到/早退/未下班）由 ComputeStatus 按班次时间和打卡时间算。
 *
 * 与 FaceDatabase 共用同一个 SQLite 文件，但用独立连接；
 * WAL 模式允许"一个写、多个读"同时进行。
 */

#pragma once

#include <QDate>
#include <QObject>
#include <QSqlDatabase>
#include <QString>
#include <QVector>

/**
 * @brief 单次打卡结果（直接可用于界面提示）
 */
struct CheckResult
{
    bool isWritten = false;     ///< 是否写入了一条新记录
    bool isDuplicate = false;   ///< 是否被去重窗口拦截
    int kind = 0;               ///< 0=上班 1=下班
    QString message;            ///< 可直接显示的中文提示，例如"张三  上班打卡 08:31"
    QString checkTime;          ///< 打卡时间 HH:mm:ss
    QString personName;         ///< 人员姓名
};

/**
 * @brief 某人某天的考勤汇总（日报表用）
 */
struct AttendanceRecord
{
    QString checkDate;      ///< 日期 yyyy-MM-dd
    QString employeeNo;     ///< 工号
    QString personName;     ///< 姓名
    QString department;     ///< 部门
    QString checkInTime;    ///< 当天最早一次上班打卡（可能为空）
    QString checkOutTime;   ///< 当天最晚一次下班打卡（可能为空）
    QString statusText;     ///< 正常 / 迟到 / 早退 / 未下班 / 缺卡 ...
};

/**
 * @brief 主界面"最近打卡"条目
 */
struct RecentCheck
{
    QString checkTime;      ///< HH:mm:ss
    QString personName;     ///< 姓名
    int kind = 0;           ///< 0=上班 1=下班
    float similarity = 0.0f;///< 识别相似度（显示成百分比）
};

/**
 * @brief 班次
 */
struct ShiftRecord
{
    qint64 shiftId = 0;       ///< 班次 ID；0 表示"默认班次"（不是数据库里的行）
    QString name = QStringLiteral("默认班次");  ///< 班次名称
    QString workStart = QStringLiteral("09:00");///< 上班时间 HH:mm
    QString workEnd = QStringLiteral("18:00");  ///< 下班时间 HH:mm
    int lateGraceMinutes = 5; ///< 迟到宽限（分钟）
};

/**
 * @brief 考勤数据库
 *
 * 只允许在 GUI 线程使用（与 FaceDatabase 共用同一个 SQLite 文件，
 * 但使用独立连接；WAL 模式支持一写多读）。
 */
class AttendanceDatabase : public QObject
{
    Q_OBJECT

public:
    /**
     * @brief 构造
     */
    explicit AttendanceDatabase(QObject *parentPtr = nullptr);

    /**
     * @brief 析构：关闭并移除 SQLite 连接
     */
    ~AttendanceDatabase() override;

    /**
     * @brief 打开/创建数据库并建表
     * @param filePath SQLite 文件路径（与 FaceDatabase 共用 data/faces.db）
     */
    bool Open(const QString &filePath);

    /**
     * @brief 打卡（核心规则入口）
     * @param personId 人员 ID
     * @param personName 姓名（用于提示文案）
     * @param similarity 识别相似度
     * @param resultRef 输出结果（是否已写/是否重复/上班还是下班/提示文案）
     * @return 操作成功（包括"被去重拦截"这种正常结果）返回 true
     */
    bool CheckIn(qint64 personId,
                 const QString &personName,
                 float similarity,
                 CheckResult &resultRef);

    /**
     * @brief 查询某日期范围的考勤汇总（每人每天一行）
     *
     * 上班时间取当天最早的 kind=0，下班时间取最晚的 kind=1；
     * 状态由 ComputeStatus 根据班次参数计算。
     */
    QVector<AttendanceRecord> QueryDailyRecords(const QDate &fromDate,
                                                const QDate &toDate) const;

    /**
     * @brief 查询"今天"最近若干次打卡（主界面底部列表）
     */
    QVector<RecentCheck> GetRecentChecks(int limit) const;

    /**
     * @brief 导出 CSV（UTF-8 BOM，Excel 可直接打开）
     * @param filePath 目标文件
     * @param errorMessageRef 失败原因
     * @return 成功返回 true
     */
    bool ExportCsv(const QDate &fromDate,
                   const QDate &toDate,
                   const QString &filePath,
                   QString &errorMessageRef) const;

    /**
     * @brief 班次列表（班次管理、人员编辑的下拉框）
     */
    QVector<ShiftRecord> ListShifts() const;

    /**
     * @brief 新增班次
     * @param recordRef 班次信息，成功时回填 shiftId
     */
    bool AddShift(ShiftRecord &recordRef);

    /**
     * @brief 修改班次
     */
    bool UpdateShift(const ShiftRecord &recordRef);

    /**
     * @brief 删除班次（引用该班次的人员回退到默认班次 shift_id=0）
     */
    bool DeleteShift(qint64 shiftId);

    /**
     * @brief 查询单个班次
     */
    ShiftRecord GetShift(qint64 shiftId) const;

private:
    /** @brief 建表：attendance 打卡表 + shift 班次表 + 索引 */
    bool CreateTables();

    /**
     * @brief 根据班次时间和打卡时间计算状态文字
     *
     * 规则：
     * - 没有上班卡 -> "缺卡"；
     * - 上班时间 > 上班+宽限 -> "迟到"；
     * - 当天还没下班卡 -> "未下班"（今天）/"缺下班卡"（历史日期）；
     * - 下班时间 < 规定下班 -> "早退"。
     * 多个标记用 "/" 连接。
     * @param workStart/workEnd 班次时间；为空时回退到全局配置
     * @param lateGraceMinutes 宽限分钟；-1 表示该班次不存在，回退到全局配置
     */
    QString ComputeStatus(const QString &workStart,
                          const QString &workEnd,
                          int lateGraceMinutes,
                          const QString &checkInTime,
                          const QString &checkOutTime,
                          const QDate &checkDate) const;

    /**
     * @brief 首次建库时写入默认班次（班次表为空时才会插入）
     */
    void SeedDefaultShift();

    QSqlDatabase m_database;   ///< SQLite 连接（仅供 GUI 线程使用）
};
