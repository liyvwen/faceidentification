/**
 * @file AttendanceDatabase.cpp
 * @brief 考勤数据库实现
 *
 * 阅读提示：重点看 CheckIn()（打卡规则）和 ComputeStatus()（状态判定）。
 * 其余都是常规 SQL 增删改查和 CSV 输出。
 */

#include "db/AttendanceDatabase.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>
#include <QStringList>
#include <QTextStream>
#include <QTime>
#include <QVariant>

#include "app/AppConfig.h"

namespace
{
const QString CONNECTION_NAME = QStringLiteral("attendance_db_connection"); ///< Qt 连接名（与 FaceDatabase 区分）
const QString TIME_FORMAT = QStringLiteral("HH:mm:ss");   ///< 打卡时间格式
const QString DATE_FORMAT = QStringLiteral("yyyy-MM-dd"); ///< 日期格式

/**
 * @brief CSV 字段转义
 *
 * 字段里出现逗号、引号或换行时，整段用双引号包起来，内部引号翻倍。
 * 这是 RFC 4180 的标准做法，保证 Excel 打开后列不错位。
 */
QString CsvField(const QString &valueRef)
{
    if (valueRef.contains(QLatin1Char(',')) || valueRef.contains(QLatin1Char('"')) ||
        valueRef.contains(QLatin1Char('\n'))) {
        QString escaped = valueRef;
        escaped.replace(QLatin1Char('"'), QStringLiteral("\"\""));
        return QStringLiteral("\"%1\"").arg(escaped);
    }
    return valueRef;
}
}

/**
 * @brief 构造
 */
AttendanceDatabase::AttendanceDatabase(QObject *parentPtr)
    : QObject(parentPtr)
{
}

/**
 * @brief 析构：关闭连接并移除
 */
AttendanceDatabase::~AttendanceDatabase()
{
    if (m_database.isOpen()) {
        m_database.close();
    }
    m_database = QSqlDatabase();
    if (QSqlDatabase::contains(CONNECTION_NAME)) {
        QSqlDatabase::removeDatabase(CONNECTION_NAME);
    }
}

/**
 * @brief 打开/创建考勤库
 *
 * 与人脸库同一文件、不同连接。PRAGMA 只设 WAL、synchronous、busy_timeout，
 * 不需要 foreign_keys（考勤表不依赖外键删除）。
 */
bool AttendanceDatabase::Open(const QString &filePath)
{
    const QFileInfo fileInfo(filePath);
    QDir directory = fileInfo.absoluteDir();
    if (!directory.exists() && !directory.mkpath(QStringLiteral("."))) {
        qWarning().noquote() << "无法创建考勤库目录:" << directory.absolutePath();
        return false;
    }

    m_database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), CONNECTION_NAME);
    m_database.setDatabaseName(filePath);
    if (!m_database.open()) {
        qWarning().noquote() << "考勤库打开失败:" << m_database.lastError().text();
        return false;
    }

    QSqlQuery pragmaQuery(m_database);
    pragmaQuery.exec(QStringLiteral("PRAGMA journal_mode=WAL"));
    pragmaQuery.exec(QStringLiteral("PRAGMA synchronous=NORMAL"));
    pragmaQuery.exec(QStringLiteral("PRAGMA busy_timeout=3000"));

    if (!CreateTables()) {
        return false;
    }

    qInfo().noquote() << "考勤库已打开:" << filePath;
    return true;
}

/**
 * @brief 建表
 *
 * attendance：一次打卡一行。kind 0=上班 1=下班；liveness_score/is_manual 预留。
 * shift：班次定义（名称、上下班时间、迟到宽限）。
 * 两个索引分别支持"按人+日期"和"按日期"查询。
 */
bool AttendanceDatabase::CreateTables()
{
    const QStringList statements = {
        QStringLiteral("CREATE TABLE IF NOT EXISTS attendance ("
                       "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                       "person_id INTEGER NOT NULL,"
                       "check_date TEXT NOT NULL,"
                       "check_time TEXT NOT NULL,"
                       "kind INTEGER NOT NULL DEFAULT 0,"
                       "similarity REAL NOT NULL DEFAULT 0,"
                       "liveness_score REAL NOT NULL DEFAULT 0,"
                       "is_manual INTEGER NOT NULL DEFAULT 0)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_attendance_person_date "
                       "ON attendance(person_id, check_date)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_attendance_date "
                       "ON attendance(check_date)"),
        QStringLiteral("CREATE TABLE IF NOT EXISTS shift ("
                       "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                       "name TEXT NOT NULL,"
                       "work_start TEXT NOT NULL,"
                       "work_end TEXT NOT NULL,"
                       "late_grace_minutes INTEGER NOT NULL DEFAULT 5)")
    };

    QSqlQuery query(m_database);
    for (const QString &statementRef : statements) {
        if (!query.exec(statementRef)) {
            qWarning().noquote() << "考勤表创建失败:" << query.lastError().text();
            return false;
        }
    }

    SeedDefaultShift();
    return true;
}

/**
 * @brief 首次建库时插入默认班次
 *
 * 默认班次的时间来自 config.ini 的 [attendance] 节。
 * 班次表非空就什么都不做，保证用户改过的默认班次不会在重启时被覆盖。
 */
void AttendanceDatabase::SeedDefaultShift()
{
    QSqlQuery countQuery(m_database);
    if (!countQuery.exec(QStringLiteral("SELECT COUNT(*) FROM shift")) ||
        !countQuery.next() || countQuery.value(0).toInt() > 0) {
        return;
    }

    const AttendanceConfig &configRef = AppConfig::Instance().GetAttendance();
    QSqlQuery insertQuery(m_database);
    insertQuery.prepare(QStringLiteral(
        "INSERT INTO shift(name, work_start, work_end, late_grace_minutes) VALUES(?, ?, ?, ?)"));
    insertQuery.addBindValue(QStringLiteral("默认班次"));
    insertQuery.addBindValue(configRef.workStart);
    insertQuery.addBindValue(configRef.workEnd);
    insertQuery.addBindValue(configRef.lateGraceMinutes);
    if (!insertQuery.exec()) {
        qWarning().noquote() << "初始化默认班次失败:" << insertQuery.lastError().text();
    }
}

/**
 * @brief 打卡（核心业务规则）
 *
 * 判定顺序：
 * 1) 查这个人今天最后一次打卡时间；
 * 2) 如果距现在不到 dedupMinutes 分钟 -> 判为重复，不写库，返回"刚刚已打卡"；
 * 3) 否则：今天已有记录 -> 本次是下班（kind=1）；今天没记录 -> 上班（kind=0）；
 * 4) 写入并返回可直接显示的文案。
 *
 * 注意：去重只和"当天最后一次"比较，所以"上班后 5 分钟又刷一次"会被拦；
 * 而"下班时距上班已超过 5 分钟"会正常记下班。
 */
bool AttendanceDatabase::CheckIn(qint64 personId,
                                 const QString &personName,
                                 float similarity,
                                 CheckResult &resultRef)
{
    resultRef = CheckResult();
    resultRef.personName = personName;

    if (!m_database.isOpen()) {
        return false;
    }

    const QDateTime now = QDateTime::currentDateTime();
    const QString checkDate = now.date().toString(DATE_FORMAT);
    const QString checkTime = now.time().toString(TIME_FORMAT);
    const AttendanceConfig &configRef = AppConfig::Instance().GetAttendance();

    // 查当天最后一次打卡，判断上班/下班与去重
    QSqlQuery lastQuery(m_database);
    lastQuery.prepare(QStringLiteral(
        "SELECT check_time FROM attendance "
        "WHERE person_id = ? AND check_date = ? ORDER BY check_time DESC LIMIT 1"));
    lastQuery.addBindValue(personId);
    lastQuery.addBindValue(checkDate);
    if (!lastQuery.exec()) {
        qWarning().noquote() << "查询打卡记录失败:" << lastQuery.lastError().text();
        return false;
    }

    int kind = 0;
    if (lastQuery.next()) {
        const QString lastTime = lastQuery.value(0).toString();
        const QTime lastQTime = QTime::fromString(lastTime, TIME_FORMAT);
        if (lastQTime.isValid()) {
            const int elapsedSeconds = lastQTime.secsTo(now.time());
            if (elapsedSeconds >= 0 && elapsedSeconds < configRef.dedupMinutes * 60) {
                // 去重窗口内：当作同一次打卡，不写库
                resultRef.isDuplicate = true;
                resultRef.checkTime = checkTime;
                resultRef.message = QStringLiteral("%1 刚刚已打卡").arg(personName);
                return true;
            }
        }
        kind = 1;  // 当天已有记录，本次记下班
    }

    QSqlQuery insertQuery(m_database);
    insertQuery.prepare(QStringLiteral(
        "INSERT INTO attendance(person_id, check_date, check_time, kind, similarity, "
        "liveness_score, is_manual) VALUES(?, ?, ?, ?, ?, 0, 0)"));
    insertQuery.addBindValue(personId);
    insertQuery.addBindValue(checkDate);
    insertQuery.addBindValue(checkTime);
    insertQuery.addBindValue(kind);
    insertQuery.addBindValue(similarity);

    if (!insertQuery.exec()) {
        qWarning().noquote() << "写入打卡记录失败:" << insertQuery.lastError().text();
        return false;
    }

    resultRef.isWritten = true;
    resultRef.kind = kind;
    resultRef.checkTime = checkTime;
    resultRef.message = QStringLiteral("%1  %2打卡 %3")
                            .arg(personName)
                            .arg((kind == 0) ? QStringLiteral("上班")
                                             : QStringLiteral("下班"))
                            .arg(checkTime.left(5));
    return true;
}

/**
 * @brief 日报查询
 *
 * 每人每天聚合成一行：
 * - MIN(kind=0 的时间) = 上班时间；
 * - MAX(kind=1 的时间) = 下班时间；
 * - 同时把人员所属班次的上下班时间/宽限带出来，供 ComputeStatus 使用。
 * 未配班次（shift_id=0 或班次被删）时 LEFT JOIN 得到空串/-1，回退全局配置。
 */
QVector<AttendanceRecord> AttendanceDatabase::QueryDailyRecords(const QDate &fromDate,
                                                                const QDate &toDate) const
{
    QVector<AttendanceRecord> records;
    if (!m_database.isOpen()) {
        return records;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "SELECT a.check_date, p.employee_no, p.name, p.department, "
        "MIN(CASE WHEN a.kind = 0 THEN a.check_time END) AS check_in, "
        "MAX(CASE WHEN a.kind = 1 THEN a.check_time END) AS check_out, "
        "MAX(COALESCE(s.work_start, '')) AS work_start, "
        "MAX(COALESCE(s.work_end, '')) AS work_end, "
        "MAX(COALESCE(s.late_grace_minutes, -1)) AS grace_minutes "
        "FROM attendance a "
        "JOIN person p ON p.id = a.person_id "
        "LEFT JOIN shift s ON s.id = p.shift_id "
        "WHERE a.check_date BETWEEN ? AND ? "
        "GROUP BY a.person_id, a.check_date "
        "ORDER BY a.check_date DESC, p.name ASC"));
    query.addBindValue(fromDate.toString(DATE_FORMAT));
    query.addBindValue(toDate.toString(DATE_FORMAT));

    if (!query.exec()) {
        qWarning().noquote() << "查询考勤日报失败:" << query.lastError().text();
        return records;
    }

    while (query.next()) {
        AttendanceRecord record;
        record.checkDate = query.value(0).toString();
        record.employeeNo = query.value(1).toString();
        record.personName = query.value(2).toString();
        record.department = query.value(3).toString();
        record.checkInTime = query.value(4).toString();
        record.checkOutTime = query.value(5).toString();
        record.statusText =
            ComputeStatus(query.value(6).toString(),
                          query.value(7).toString(),
                          query.value(8).toInt(),
                          record.checkInTime,
                          record.checkOutTime,
                          QDate::fromString(record.checkDate, DATE_FORMAT));
        records.push_back(record);
    }
    return records;
}

/**
 * @brief 今天的最近 N 条打卡（按写入顺序倒序）
 */
QVector<RecentCheck> AttendanceDatabase::GetRecentChecks(int limit) const
{
    QVector<RecentCheck> checks;
    if (!m_database.isOpen() || limit <= 0) {
        return checks;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "SELECT a.check_time, p.name, a.kind, a.similarity "
        "FROM attendance a JOIN person p ON p.id = a.person_id "
        "WHERE a.check_date = ? ORDER BY a.id DESC LIMIT ?"));
    query.addBindValue(QDate::currentDate().toString(DATE_FORMAT));
    query.addBindValue(limit);

    if (!query.exec()) {
        return checks;
    }

    while (query.next()) {
        RecentCheck check;
        check.checkTime = query.value(0).toString();
        check.personName = query.value(1).toString();
        check.kind = query.value(2).toInt();
        check.similarity = query.value(3).toFloat();
        checks.push_back(check);
    }
    return checks;
}

/**
 * @brief 导出 CSV
 *
 * 先写 UTF-8 BOM（三个字节），否则 Windows Excel 会把中文显示成乱码。
 * 每条记录来自 QueryDailyRecords，字段顺序与表头一致。
 */
bool AttendanceDatabase::ExportCsv(const QDate &fromDate,
                                   const QDate &toDate,
                                   const QString &filePath,
                                   QString &errorMessageRef) const
{
    errorMessageRef.clear();

    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        errorMessageRef = QStringLiteral("无法写入文件：%1").arg(file.errorString());
        return false;
    }

    // UTF-8 BOM，保证 Excel 直接打开不乱码
    file.write("\xEF\xBB\xBF");

    QTextStream stream(&file);
    stream.setCodec("UTF-8");
    stream << QStringLiteral("日期,工号,姓名,部门,上班时间,下班时间,状态\n");

    const QVector<AttendanceRecord> records = QueryDailyRecords(fromDate, toDate);
    for (const AttendanceRecord &recordRef : records) {
        stream << CsvField(recordRef.checkDate) << ','
               << CsvField(recordRef.employeeNo) << ','
               << CsvField(recordRef.personName) << ','
               << CsvField(recordRef.department) << ','
               << CsvField(recordRef.checkInTime) << ','
               << CsvField(recordRef.checkOutTime) << ','
               << CsvField(recordRef.statusText) << '\n';
    }

    stream.flush();
    if (file.error() != QFile::NoError) {
        errorMessageRef = QStringLiteral("写入失败：%1").arg(file.errorString());
        return false;
    }

    file.close();
    return true;
}

/**
 * @brief 计算考勤状态
 *
 * 参数优先级：班次参数 > 全局配置。某班次被删除后，person.shift_id 会被清 0，
 * 或者 LEFT JOIN 拿不到值（空串 / -1），此时回退到 config.ini 的默认时间。
 *
 * 判定细节：
 * - "迟到"：上班时间晚于 上班时间+宽限；
 * - "缺卡"：完全没有上班记录；
 * - "未下班"/"缺下班卡"：没有下班记录，今天的用前者、历史日期用后者；
 * - "早退"：下班时间早于规定下班时间。
 */
QString AttendanceDatabase::ComputeStatus(const QString &workStart,
                                          const QString &workEnd,
                                          int lateGraceMinutes,
                                          const QString &checkInTime,
                                          const QString &checkOutTime,
                                          const QDate &checkDate) const
{
    if (checkInTime.isEmpty()) {
        return QStringLiteral("缺卡");
    }

    const AttendanceConfig &configRef = AppConfig::Instance().GetAttendance();

    // 未配置班次（shift_id=0 或班次被删除）时回退到全局配置
    const QString startText =
        workStart.isEmpty() ? configRef.workStart : workStart;
    const QString endText = workEnd.isEmpty() ? configRef.workEnd : workEnd;
    const int graceMinutes =
        (lateGraceMinutes < 0) ? configRef.lateGraceMinutes : lateGraceMinutes;

    const QTime workStartTime = QTime::fromString(startText, QStringLiteral("HH:mm"));
    const QTime workEndTime = QTime::fromString(endText, QStringLiteral("HH:mm"));
    const QTime inTime = QTime::fromString(checkInTime, TIME_FORMAT);

    QStringList flags;

    if (workStartTime.isValid() && inTime.isValid()) {
        const QTime lateThreshold = workStartTime.addSecs(graceMinutes * 60);
        if (inTime > lateThreshold) {
            flags << QStringLiteral("迟到");
        }
    }

    if (checkOutTime.isEmpty()) {
        flags << (checkDate == QDate::currentDate() ? QStringLiteral("未下班")
                                                    : QStringLiteral("缺下班卡"));
    } else {
        const QTime outTime = QTime::fromString(checkOutTime, TIME_FORMAT);
        if (workEndTime.isValid() && outTime.isValid() && outTime < workEndTime) {
            flags << QStringLiteral("早退");
        }
    }

    return flags.isEmpty() ? QStringLiteral("正常") : flags.join(QLatin1Char('/'));
}

/**
 * @brief 班次列表
 */
QVector<ShiftRecord> AttendanceDatabase::ListShifts() const
{
    QVector<ShiftRecord> shifts;
    if (!m_database.isOpen()) {
        return shifts;
    }

    QSqlQuery query(m_database);
    if (!query.exec(QStringLiteral(
            "SELECT id, name, work_start, work_end, late_grace_minutes "
            "FROM shift ORDER BY id ASC"))) {
        return shifts;
    }

    while (query.next()) {
        ShiftRecord record;
        record.shiftId = query.value(0).toLongLong();
        record.name = query.value(1).toString();
        record.workStart = query.value(2).toString();
        record.workEnd = query.value(3).toString();
        record.lateGraceMinutes = query.value(4).toInt();
        shifts.push_back(record);
    }
    return shifts;
}

/**
 * @brief 新增班次，并回填自增 ID
 */
bool AttendanceDatabase::AddShift(ShiftRecord &recordRef)
{
    if (!m_database.isOpen()) {
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "INSERT INTO shift(name, work_start, work_end, late_grace_minutes) VALUES(?, ?, ?, ?)"));
    query.addBindValue(recordRef.name);
    query.addBindValue(recordRef.workStart);
    query.addBindValue(recordRef.workEnd);
    query.addBindValue(recordRef.lateGraceMinutes);

    if (!query.exec()) {
        qWarning().noquote() << "新增班次失败:" << query.lastError().text();
        return false;
    }

    recordRef.shiftId = query.lastInsertId().toLongLong();
    return true;
}

/**
 * @brief 修改班次
 */
bool AttendanceDatabase::UpdateShift(const ShiftRecord &recordRef)
{
    if (!m_database.isOpen() || recordRef.shiftId <= 0) {
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "UPDATE shift SET name = ?, work_start = ?, work_end = ?, late_grace_minutes = ? "
        "WHERE id = ?"));
    query.addBindValue(recordRef.name);
    query.addBindValue(recordRef.workStart);
    query.addBindValue(recordRef.workEnd);
    query.addBindValue(recordRef.lateGraceMinutes);
    query.addBindValue(recordRef.shiftId);

    if (!query.exec()) {
        qWarning().noquote() << "修改班次失败:" << query.lastError().text();
        return false;
    }
    return true;
}

/**
 * @brief 删除班次
 *
 * 先把引用该班次的人员改成 shift_id=0（默认班次），再删班次行，
 * 避免出现"指向不存在的班次"。
 */
bool AttendanceDatabase::DeleteShift(qint64 shiftId)
{
    if (!m_database.isOpen() || shiftId <= 0) {
        return false;
    }

    // 引用该班次的人员回退到默认班次
    QSqlQuery clearQuery(m_database);
    clearQuery.prepare(QStringLiteral("UPDATE person SET shift_id = 0 WHERE shift_id = ?"));
    clearQuery.addBindValue(shiftId);
    clearQuery.exec();

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral("DELETE FROM shift WHERE id = ?"));
    query.addBindValue(shiftId);
    if (!query.exec()) {
        qWarning().noquote() << "删除班次失败:" << query.lastError().text();
        return false;
    }
    return true;
}

/**
 * @brief 查询单个班次
 *
 * 不存在或 shiftId<=0 时返回默认构造的 ShiftRecord（即"默认班次"）。
 */
ShiftRecord AttendanceDatabase::GetShift(qint64 shiftId) const
{
    ShiftRecord record;
    if (!m_database.isOpen() || shiftId <= 0) {
        return record;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "SELECT name, work_start, work_end, late_grace_minutes FROM shift WHERE id = ?"));
    query.addBindValue(shiftId);
    if (!query.exec() || !query.next()) {
        return record;
    }

    record.shiftId = shiftId;
    record.name = query.value(0).toString();
    record.workStart = query.value(1).toString();
    record.workEnd = query.value(2).toString();
    record.lateGraceMinutes = query.value(3).toInt();
    return record;
}
