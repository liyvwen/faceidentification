/**
 * @file FaceDatabase.cpp
 * @brief SQLite 人脸库实现
 *
 * 阅读提示：先看 Open() 里建的表结构，再看 Search()/FindTopTwoLocked() 的检索逻辑。
 * "1:N" 指"一张脸 vs 库里 N 个人"；实现方式是内存里逐条点积，不是数据库全文检索。
 */

#include "db/FaceDatabase.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>
#include <QStringList>
#include <QVariant>

#include <algorithm>
#include <cstring>

namespace
{
constexpr int FEATURE_DIM = 128;  ///< SFace 特征维度
const QString CONNECTION_NAME = QStringLiteral("face_db_connection"); ///< Qt 数据库连接名
}

/**
 * @brief 构造：只初始化 QObject
 */
FaceDatabase::FaceDatabase(QObject *parentPtr)
    : QObject(parentPtr)
{
}

/**
 * @brief 析构：关闭连接并移除
 *
 * Qt 要求：先让 QSqlDatabase 对象离开作用域（赋默认值），再 removeDatabase，
 * 否则会打印 "connection still in use" 警告。
 */
FaceDatabase::~FaceDatabase()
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
 * @brief 打开/创建数据库
 *
 * 步骤：
 * 1) 确保目录存在（首次运行 data/ 可能不存在）；
 * 2) 用 QSQLITE 驱动打开；注意连接名固定，全类共用；
 * 3) 设置 PRAGMA：
 *    - journal_mode=WAL：允许读写并发（考勤库是另一个连接，也在读写同一文件）；
 *    - synchronous=NORMAL：WAL 下的推荐值，兼顾性能与安全；
 *    - foreign_keys=ON：删除人员时级联删除特征；
 *    - busy_timeout=3000：别人锁库时最多等 3 秒。
 * 4) 建表 + 迁移 + 载入缓存。
 */
bool FaceDatabase::Open(const QString &filePath)
{
    const QFileInfo fileInfo(filePath);
    QDir directory = fileInfo.absoluteDir();
    if (!directory.exists() && !directory.mkpath(QStringLiteral("."))) {
        qWarning().noquote() << "无法创建人脸库目录:" << directory.absolutePath();
        return false;
    }

    m_database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), CONNECTION_NAME);
    m_database.setDatabaseName(filePath);
    if (!m_database.open()) {
        qWarning().noquote() << "人脸库打开失败:" << m_database.lastError().text();
        return false;
    }

    QSqlQuery pragmaQuery(m_database);
    pragmaQuery.exec(QStringLiteral("PRAGMA journal_mode=WAL"));
    pragmaQuery.exec(QStringLiteral("PRAGMA synchronous=NORMAL"));
    pragmaQuery.exec(QStringLiteral("PRAGMA foreign_keys=ON"));
    pragmaQuery.exec(QStringLiteral("PRAGMA busy_timeout=3000"));

    if (!CreateTables() || !MigrateSchema()) {
        return false;
    }

    ReloadCache();
    qInfo().noquote() << "人脸库已打开:" << filePath << " 已登记" << PersonCount() << "人";
    return true;
}

/**
 * @brief 建表与索引
 *
 * 表结构：
 * - person：一个人一行（姓名、工号、部门、班次、启用状态、注册时间）；
 * - face_feature：一张人脸样本一行，feature 是 128 个 float 拼成的 BLOB；
 *   person_id 外键 + ON DELETE CASCADE，删人自动删特征；
 * - model_version：标记特征由哪个模型生成，换模型后旧特征不参与检索。
 *
 * 索引：按人员查特征、按版本查特征、按工号查重。
 */
bool FaceDatabase::CreateTables()
{
    const QStringList statements = {
        QStringLiteral("CREATE TABLE IF NOT EXISTS person ("
                       "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                       "name TEXT NOT NULL,"
                       "employee_no TEXT NOT NULL DEFAULT '',"
                       "department TEXT NOT NULL DEFAULT '',"
                       "shift_id INTEGER NOT NULL DEFAULT 0,"
                       "is_active INTEGER NOT NULL DEFAULT 1,"
                       "created_at TEXT NOT NULL)"),
        QStringLiteral("CREATE TABLE IF NOT EXISTS face_feature ("
                       "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                       "person_id INTEGER NOT NULL REFERENCES person(id) ON DELETE CASCADE,"
                       "feature BLOB NOT NULL,"
                       "model_version TEXT NOT NULL,"
                       "quality REAL NOT NULL DEFAULT 0)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_feature_person "
                       "ON face_feature(person_id)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_feature_version "
                       "ON face_feature(model_version)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_person_employee_no "
                       "ON person(employee_no)")
    };

    QSqlQuery query(m_database);
    for (const QString &statementRef : statements) {
        if (!query.exec(statementRef)) {
            qWarning().noquote() << "建表失败:" << query.lastError().text();
            return false;
        }
    }
    return true;
}

/**
 * @brief 老库结构迁移
 *
 * 读到 person 现有列名，缺少 is_active/shift_id 时用 ALTER TABLE 补上。
 * 这样旧版本的 data/faces.db 升级后不用手动删库。
 */
bool FaceDatabase::MigrateSchema()
{
    QStringList columns;
    {
        QSqlQuery infoQuery(m_database);
        if (!infoQuery.exec(QStringLiteral("PRAGMA table_info(person)"))) {
            return false;
        }
        while (infoQuery.next()) {
            columns.append(infoQuery.value(1).toString());
        }
    }

    QSqlQuery alterQuery(m_database);
    if (!columns.contains(QStringLiteral("is_active"))) {
        if (!alterQuery.exec(QStringLiteral(
                "ALTER TABLE person ADD COLUMN is_active INTEGER NOT NULL DEFAULT 1"))) {
            qWarning().noquote() << "迁移 is_active 失败:" << alterQuery.lastError().text();
            return false;
        }
    }
    if (!columns.contains(QStringLiteral("shift_id"))) {
        if (!alterQuery.exec(QStringLiteral(
                "ALTER TABLE person ADD COLUMN shift_id INTEGER NOT NULL DEFAULT 0"))) {
            qWarning().noquote() << "迁移 shift_id 失败:" << alterQuery.lastError().text();
            return false;
        }
    }
    return true;
}

/**
 * @brief 新增人员 + 多张特征（事务）
 *
 * 为什么用事务：如果插人员成功、插特征失败，会留下一个"没有脸"的人员。
 * 事务保证要么全部成功、要么全部回滚。
 * 成功后 ReloadCache()，推理线程下次检索就能看到新人。
 */
qint64 FaceDatabase::AddPerson(const PersonInfo &personRef,
                               const std::vector<cv::Mat> &featuresRef,
                               float quality)
{
    if (!m_database.isOpen() || featuresRef.empty()) {
        return -1;
    }

    if (!m_database.transaction()) {
        return -1;
    }

    QSqlQuery personQuery(m_database);
    personQuery.prepare(QStringLiteral(
        "INSERT INTO person(name, employee_no, department, shift_id, is_active, created_at) "
        "VALUES(?, ?, ?, ?, 1, ?)"));
    personQuery.addBindValue(personRef.name);
    personQuery.addBindValue(personRef.employeeNo);
    personQuery.addBindValue(personRef.department);
    personQuery.addBindValue(personRef.shiftId);
    personQuery.addBindValue(QDateTime::currentDateTime().toString(Qt::ISODate));

    if (!personQuery.exec()) {
        qWarning().noquote() << "写入人员失败:" << personQuery.lastError().text();
        m_database.rollback();
        return -1;
    }

    const qint64 personId = personQuery.lastInsertId().toLongLong();

    // 同一个 INSERT 语句复用，逐张特征绑定后执行
    QSqlQuery featureQuery(m_database);
    featureQuery.prepare(QStringLiteral(
        "INSERT INTO face_feature(person_id, feature, model_version, quality) "
        "VALUES(?, ?, ?, ?)"));

    for (const cv::Mat &featureRef : featuresRef) {
        featureQuery.addBindValue(personId);
        featureQuery.addBindValue(FeatureToBlob(featureRef));
        featureQuery.addBindValue(m_modelVersion);
        featureQuery.addBindValue(quality);

        if (!featureQuery.exec()) {
            qWarning().noquote() << "写入特征失败:" << featureQuery.lastError().text();
            m_database.rollback();
            return -1;
        }
    }

    if (!m_database.commit()) {
        qWarning().noquote() << "提交事务失败:" << m_database.lastError().text();
        m_database.rollback();
        return -1;
    }

    ReloadCache();
    return personId;
}

/**
 * @brief 只写人员、不写特征（名单导入）
 */
qint64 FaceDatabase::AddPersonWithoutFeatures(const PersonInfo &personRef)
{
    if (!m_database.isOpen()) {
        return -1;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "INSERT INTO person(name, employee_no, department, shift_id, is_active, created_at) "
        "VALUES(?, ?, ?, ?, 1, ?)"));
    query.addBindValue(personRef.name);
    query.addBindValue(personRef.employeeNo);
    query.addBindValue(personRef.department);
    query.addBindValue(personRef.shiftId);
    query.addBindValue(QDateTime::currentDateTime().toString(Qt::ISODate));

    if (!query.exec()) {
        qWarning().noquote() << "写入人员失败:" << query.lastError().text();
        return -1;
    }
    return query.lastInsertId().toLongLong();
}

/**
 * @brief 给已有人员追加特征（批量录入"保存并下一位"走这里）
 *
 * 同样是事务 + 成功后刷新缓存。
 */
bool FaceDatabase::AddFeaturesToPerson(qint64 personId,
                                       const std::vector<cv::Mat> &featuresRef,
                                       float quality)
{
    if (!m_database.isOpen() || featuresRef.empty() || personId <= 0) {
        return false;
    }

    if (!m_database.transaction()) {
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "INSERT INTO face_feature(person_id, feature, model_version, quality) "
        "VALUES(?, ?, ?, ?)"));

    for (const cv::Mat &featureRef : featuresRef) {
        query.addBindValue(personId);
        query.addBindValue(FeatureToBlob(featureRef));
        query.addBindValue(m_modelVersion);
        query.addBindValue(quality);

        if (!query.exec()) {
            qWarning().noquote() << "追加特征失败:" << query.lastError().text();
            m_database.rollback();
            return false;
        }
    }

    if (!m_database.commit()) {
        m_database.rollback();
        return false;
    }

    ReloadCache();
    return true;
}

/**
 * @brief 删除某人的全部特征（人员管理里的"清空人脸"）
 *
 * 只删 face_feature，person 行保留；清空后该人不参与识别。
 */
bool FaceDatabase::RemoveAllFeatures(qint64 personId)
{
    if (!m_database.isOpen() || personId <= 0) {
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral("DELETE FROM face_feature WHERE person_id = ?"));
    query.addBindValue(personId);
    if (!query.exec()) {
        qWarning().noquote() << "清空特征失败:" << query.lastError().text();
        return false;
    }

    ReloadCache();
    return true;
}

/**
 * @brief 1:N 检索
 *
 * 从缓存里找 Top1/Top2 两个人，然后判断：
 * - Top1 分数 ≥ threshold；
 * - Top1 领先 Top2 至少 marginThreshold（库里只有一个人时 margin 视为 1.0，直接通过）。
 * 两条都满足才算 valid。这个 margin 条件能显著降低"两个相似的人互相认错"。
 */
bool FaceDatabase::Search(const cv::Mat &featureRef,
                          float threshold,
                          float marginThreshold,
                          MatchResult &resultRef) const
{
    resultRef = MatchResult();

    if (featureRef.empty() || static_cast<int>(featureRef.total()) != FEATURE_DIM) {
        return false;
    }

    std::lock_guard<std::mutex> lockRef(m_cacheMutex);

    Rank bestRank;
    Rank secondRank;
    FindTopTwoLocked(featureRef.ptr<float>(0), bestRank, secondRank);

    if (bestRank.personId < 0) {
        return false;
    }

    resultRef.personId = bestRank.personId;
    resultRef.name = bestRank.name;
    resultRef.employeeNo = bestRank.employeeNo;
    resultRef.similarity = bestRank.score;
    resultRef.secondSimilarity = (secondRank.personId >= 0) ? secondRank.score : -1.0f;

    const float marginScore =
        (secondRank.personId >= 0) ? (bestRank.score - secondRank.score) : 1.0f;
    resultRef.isValid = (bestRank.score >= threshold) && (marginScore >= marginThreshold);
    return resultRef.isValid;
}

/**
 * @brief 录入查重
 *
 * 只要最相似的那个人超过阈值就提示"疑似重复"；
 * 不要求 margin，因为查重的目的是"别把同一张脸注册两遍"。
 */
bool FaceDatabase::HasSimilar(const cv::Mat &featureRef,
                              float threshold,
                              PersonInfo &personRef,
                              float &similarityRef) const
{
    personRef = PersonInfo();
    similarityRef = 0.0f;

    if (featureRef.empty() || static_cast<int>(featureRef.total()) != FEATURE_DIM) {
        return false;
    }

    std::lock_guard<std::mutex> lockRef(m_cacheMutex);

    Rank bestRank;
    Rank secondRank;
    FindTopTwoLocked(featureRef.ptr<float>(0), bestRank, secondRank);

    if (bestRank.personId < 0 || bestRank.score < threshold) {
        return false;
    }

    personRef.personId = bestRank.personId;
    personRef.name = bestRank.name;
    personRef.employeeNo = bestRank.employeeNo;
    similarityRef = bestRank.score;
    return true;
}

/**
 * @brief 人员列表
 *
 * 用 LEFT JOIN + COUNT 统计每个人在当前模型版本下有多少张特征；
 * 未录入的人也会出现（featureCount=0），方便批量录入界面筛选。
 */
QVector<PersonRecord> FaceDatabase::ListPersons(bool includeInactive) const
{
    QVector<PersonRecord> records;
    if (!m_database.isOpen()) {
        return records;
    }

    QString sql = QStringLiteral(
        "SELECT p.id, p.name, p.employee_no, p.department, p.shift_id, "
        "p.created_at, p.is_active, COUNT(f.id) "
        "FROM person p LEFT JOIN face_feature f "
        "ON f.person_id = p.id AND f.model_version = ?");
    if (!includeInactive) {
        sql += QStringLiteral(" WHERE p.is_active = 1");
    }
    sql += QStringLiteral(" GROUP BY p.id ORDER BY p.id ASC");

    QSqlQuery query(m_database);
    if (!query.prepare(sql)) {
        return records;
    }
    query.addBindValue(m_modelVersion);
    if (!query.exec()) {
        return records;
    }

    while (query.next()) {
        PersonRecord record;
        record.personId = query.value(0).toLongLong();
        record.name = query.value(1).toString();
        record.employeeNo = query.value(2).toString();
        record.department = query.value(3).toString();
        record.shiftId = query.value(4).toLongLong();
        record.createdAt = query.value(5).toString();
        record.isActive = query.value(6).toInt() != 0;
        record.featureCount = query.value(7).toInt();
        records.push_back(record);
    }
    return records;
}

/**
 * @brief 更新人员基础信息
 *
 * 工号唯一性由调用方（PersonManagerDialog）先检查，这里只管写。
 */
bool FaceDatabase::UpdatePerson(const PersonRecord &recordRef)
{
    if (!m_database.isOpen() || recordRef.personId <= 0) {
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "UPDATE person SET name = ?, employee_no = ?, department = ?, shift_id = ? "
        "WHERE id = ?"));
    query.addBindValue(recordRef.name);
    query.addBindValue(recordRef.employeeNo);
    query.addBindValue(recordRef.department);
    query.addBindValue(recordRef.shiftId);
    query.addBindValue(recordRef.personId);

    if (!query.exec()) {
        qWarning().noquote() << "更新人员失败:" << query.lastError().text();
        return false;
    }

    ReloadCache();
    return true;
}

/**
 * @brief 停用/恢复人员
 *
 * 停用只改 is_active，特征仍在库里；ReloadCache 只装载启用人员，
 * 所以停用后立刻不再参与识别，恢复后立刻恢复。
 */
bool FaceDatabase::SetPersonActive(qint64 personId, bool isActive)
{
    if (!m_database.isOpen() || personId <= 0) {
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral("UPDATE person SET is_active = ? WHERE id = ?"));
    query.addBindValue(isActive ? 1 : 0);
    query.addBindValue(personId);

    if (!query.exec()) {
        qWarning().noquote() << "更新人员状态失败:" << query.lastError().text();
        return false;
    }

    ReloadCache();
    return true;
}

/**
 * @brief 工号查重
 *
 * excludePersonId > 0 用于编辑：把自己排除掉，否则改其他字段时会误报"工号已存在"。
 */
bool FaceDatabase::HasEmployeeNo(const QString &employeeNo, qint64 excludePersonId) const
{
    const QString trimmed = employeeNo.trimmed();
    if (trimmed.isEmpty() || !m_database.isOpen()) {
        return false;
    }

    QSqlQuery query(m_database);
    if (excludePersonId > 0) {
        query.prepare(QStringLiteral(
            "SELECT COUNT(*) FROM person WHERE employee_no = ? AND id <> ?"));
        query.addBindValue(trimmed);
        query.addBindValue(excludePersonId);
    } else {
        query.prepare(QStringLiteral("SELECT COUNT(*) FROM person WHERE employee_no = ?"));
        query.addBindValue(trimmed);
    }

    if (!query.exec() || !query.next()) {
        return false;
    }
    return query.value(0).toInt() > 0;
}

/**
 * @brief 可识别人数（来自缓存，带锁）
 */
int FaceDatabase::PersonCount() const
{
    std::lock_guard<std::mutex> lockRef(m_cacheMutex);
    return m_personCount;
}

/** @brief 特征模型版本 */
const QString &FaceDatabase::GetModelVersion() const
{
    return m_modelVersion;
}

/**
 * @brief 在缓存中找 Top1/Top2（两个不同的人）
 *
 * 缓存按 personId 排序，所以用一个游标顺序扫描，每遇到一个新的 personId
 * 就把"上一个人的所有特征分数最大值"拿去和当前 best/second 比较：
 *
 *   对每个人：personBest = max(该人所有特征的 点积)
 *   personBest > best   -> 原来的 best 降为 second，此人成为 best
 *   否则 personBest > second -> 此人成为 second
 *
 * 复杂度 O(总特征数 × 128)，千人五样本约 64 万次乘加，毫秒级。
 *
 * 调用方必须已持有 m_cacheMutex。
 */
void FaceDatabase::FindTopTwoLocked(const float *queryPtr,
                                    Rank &bestRef,
                                    Rank &secondRef) const
{
    bestRef = Rank();
    secondRef = Rank();

    size_t index = 0;
    while (index < m_cache.size()) {
        const qint64 personId = m_cache[index].personId;
        const QString name = m_cache[index].name;
        const QString employeeNo = m_cache[index].employeeNo;

        float personBest = -1.0f;
        // 同一人的多条特征（不同角度）取最高分
        while (index < m_cache.size() && m_cache[index].personId == personId) {
            const std::vector<float> &valuesRef = m_cache[index].values;
            float dot = 0.0f;
            for (int dim = 0; dim < FEATURE_DIM; ++dim) {
                dot += queryPtr[dim] * valuesRef[static_cast<size_t>(dim)];
            }
            personBest = std::max(personBest, dot);
            ++index;
        }

        if (personBest > bestRef.score) {
            secondRef = bestRef;
            bestRef.personId = personId;
            bestRef.name = name;
            bestRef.employeeNo = employeeNo;
            bestRef.score = personBest;
        } else if (personBest > secondRef.score) {
            secondRef.personId = personId;
            secondRef.name = name;
            secondRef.employeeNo = employeeNo;
            secondRef.score = personBest;
        }
    }
}

/**
 * @brief 重建内存特征缓存
 *
 * 只装载：
 * - 当前模型版本的特征（换模型后旧特征自动忽略）；
 * - 启用状态的 person。
 *
 * BLOB 大小必须正好是 128×4=512 字节，否则说明数据损坏，直接跳过。
 * 组装完成后在锁内 swap，避免推理线程看到"半成品"缓存。
 */
void FaceDatabase::ReloadCache()
{
    std::vector<CachedFeature> newCache;
    int personCount = 0;
    qint64 lastPersonId = -1;

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "SELECT p.id, p.name, p.employee_no, f.feature "
        "FROM face_feature f JOIN person p ON p.id = f.person_id "
        "WHERE f.model_version = ? AND p.is_active = 1 ORDER BY p.id"));
    query.addBindValue(m_modelVersion);

    if (!query.exec()) {
        qWarning().noquote() << "加载人脸特征失败:" << query.lastError().text();
        return;
    }

    while (query.next()) {
        const QByteArray blob = query.value(3).toByteArray();
        if (blob.size() != FEATURE_DIM * static_cast<int>(sizeof(float))) {
            continue;
        }

        CachedFeature cached;
        cached.personId = query.value(0).toLongLong();
        cached.name = query.value(1).toString();
        cached.employeeNo = query.value(2).toString();
        cached.values.resize(FEATURE_DIM);
        std::memcpy(cached.values.data(), blob.constData(), static_cast<size_t>(blob.size()));
        newCache.push_back(std::move(cached));

        // ORDER BY p.id：每人第一次出现时计数 +1
        if (cached.personId != lastPersonId) {
            ++personCount;
            lastPersonId = cached.personId;
        }
    }

    {
        std::lock_guard<std::mutex> lockRef(m_cacheMutex);
        m_cache.swap(newCache);
        m_personCount = personCount;
    }
}

/**
 * @brief 特征 -> BLOB
 *
 * 维度不是 128、或数据为空时返回空 BLOB（调用方写入后会被数据库拒绝/忽略语义）。
 * 非连续内存先 clone，保证一次 memcpy 能拷完 128 个 float。
 */
QByteArray FaceDatabase::FeatureToBlob(const cv::Mat &featureRef)
{
    if (featureRef.empty() || static_cast<int>(featureRef.total()) != FEATURE_DIM) {
        return QByteArray();
    }

    cv::Mat continuousRef = featureRef.isContinuous() ? featureRef : featureRef.clone();
    return QByteArray(reinterpret_cast<const char *>(continuousRef.ptr<float>(0)),
                      FEATURE_DIM * static_cast<int>(sizeof(float)));
}
