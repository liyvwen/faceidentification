/**
 * @file FaceDatabase.h
 * @brief SQLite 人脸库：人员、特征、1:N 检索、人员管理
 *
 * 阅读提示：识别的最后一环是"拿这 128 维特征去库里找最像的人"。
 * 本类负责：
 * - 存：人员基本信息 + 多张人脸特征（BLOB，每张 128 个 float，不存照片）；
 * - 查：启动/变更时把全部特征载入内存缓存，推理线程用带锁的内存检索，
 *   识别时不需要查 SQLite（千人级也只有几千次点积，很快）；
 * - 管：列表、编辑、停用、清空特征、工号查重。
 *
 * 线程约定：
 * - 数据库的读写（增删改查 SQL）都在 GUI 线程；
 * - 推理线程只调用 Search()/HasSimilar()/PersonCount()，读的是内存缓存（有锁）。
 */

#pragma once

#include <QObject>
#include <QSqlDatabase>
#include <QString>
#include <QVector>

#include <mutex>
#include <vector>

#include <opencv2/core.hpp>

/**
 * @brief 人员信息（写入用）
 */
struct PersonInfo
{
    qint64 personId = -1;   ///< 人员 ID；-1 表示尚未入库
    QString name;           ///< 姓名（必填）
    QString employeeNo;     ///< 工号（用于列表/导入导出）
    QString department;     ///< 部门
    qint64 shiftId = 0;     ///< 班次 ID；0 表示用默认班次
};

/**
 * @brief 人员记录（管理界面用：比 PersonInfo 多了样本数/状态/时间）
 */
struct PersonRecord
{
    qint64 personId = -1;   ///< 人员 ID
    QString name;           ///< 姓名
    QString employeeNo;     ///< 工号
    QString department;     ///< 部门
    qint64 shiftId = 0;     ///< 班次 ID（0=默认班次）
    int featureCount = 0;   ///< 当前模型版本下的人脸样本数
    QString createdAt;      ///< 注册时间（ISO 字符串）
    bool isActive = true;   ///< 是否启用；停用后不参与识别，但数据保留
};

/**
 * @brief 1:N 检索结果
 */
struct MatchResult
{
    bool isValid = false;          ///< 是否通过"相似度阈值 + Top1/Top2 间隔"两道关
    qint64 personId = -1;          ///< 最相似的人员 ID
    QString name;                  ///< 最相似的人员姓名
    QString employeeNo;            ///< 最相似的人员工号
    float similarity = 0.0f;       ///< 与 Top1 的余弦相似度
    float secondSimilarity = 0.0f; ///< 与 Top2 的余弦相似度（-1 表示库里只有一个候选）
};

/**
 * @brief 人脸库
 *
 * 数据库读写在 GUI 线程完成；推理线程只读内存缓存（带锁）。
 */
class FaceDatabase : public QObject
{
    Q_OBJECT

public:
    /**
     * @brief 构造：只初始化 QObject，不打开文件
     */
    explicit FaceDatabase(QObject *parentPtr = nullptr);

    /**
     * @brief 析构：关闭并移除 SQLite 连接
     *
     * 必须在推理线程停止后析构，否则推理线程可能正在读缓存。
     */
    ~FaceDatabase() override;

    /**
     * @brief 打开/创建数据库，建表、做结构迁移、载入特征缓存
     * @param filePath SQLite 文件路径（data/faces.db）
     * @return 成功返回 true；目录不可创建、文件打不开、建表失败都返回 false
     */
    bool Open(const QString &filePath);

    /**
     * @brief 新增人员及其多张特征（单人录入的保存）
     * @param personRef 人员信息
     * @param featuresRef 采集到的多张人脸特征
     * @param quality 质量分（当前传 0，预留）
     * @return 新人员 ID；失败返回 -1
     *
     * 人员行和特征行在同一个事务里写，任何一步失败都整体回滚。
     */
    qint64 AddPerson(const PersonInfo &personRef,
                     const std::vector<cv::Mat> &featuresRef,
                     float quality);

    /**
     * @brief 新增人员但不带特征（名单导入）
     * @return 新人员 ID；失败返回 -1
     *
     * 导入名单后，人员在"批量录入"里才会采集人脸。
     */
    qint64 AddPersonWithoutFeatures(const PersonInfo &personRef);

    /**
     * @brief 给已有人员追加特征（批量录入的保存）
     */
    bool AddFeaturesToPerson(qint64 personId,
                             const std::vector<cv::Mat> &featuresRef,
                             float quality);

    /**
     * @brief 清空某人所有特征（重新录入用）
     */
    bool RemoveAllFeatures(qint64 personId);

    /**
     * @brief 1:N 检索
     *
     * 两道门槛：
     * - 相似度 ≥ threshold（默认 0.45）才可能是库里的人；
     * - 第一名要比第二名高出 marginThreshold（默认 0.05），
     *   否则说明两个人太像、分不清，宁可不认。
     * @param featureRef 查询特征（已 L2 归一化）
     * @param threshold 相似度阈值
     * @param marginThreshold Top1/Top2 最小分差
     * @param resultRef 输出结果
     * @return 满足两道门槛返回 true
     */
    bool Search(const cv::Mat &featureRef,
                float threshold,
                float marginThreshold,
                MatchResult &resultRef) const;

    /**
     * @brief 查库里是否已有相似人脸（录入防重复）
     * @param threshold 判"像同一个人"的阈值（比识别阈值更宽松）
     * @param personRef 输出最相似的人
     * @param similarityRef 输出相似度
     * @return 找到相似的人返回 true
     */
    bool HasSimilar(const cv::Mat &featureRef,
                    float threshold,
                    PersonInfo &personRef,
                    float &similarityRef) const;

    /**
     * @brief 人员列表（管理界面/批量录入左侧名单）
     * @param includeInactive 是否包含已停用人员
     */
    QVector<PersonRecord> ListPersons(bool includeInactive) const;

    /**
     * @brief 修改人员基础信息（姓名/工号/部门/班次）
     */
    bool UpdatePerson(const PersonRecord &recordRef);

    /**
     * @brief 停用/恢复人员（停用后不参与识别，特征保留）
     */
    bool SetPersonActive(qint64 personId, bool isActive);

    /**
     * @brief 工号是否已存在
     * @param excludePersonId 编辑场景排除自己
     */
    bool HasEmployeeNo(const QString &employeeNo, qint64 excludePersonId = -1) const;

    /**
     * @brief 可参与识别的人数（启用且有特征）
     */
    int PersonCount() const;

    /**
     * @brief 特征模型版本（换模型后旧特征不会误用）
     */
    const QString &GetModelVersion() const;

private:
    /**
     * @brief 内存缓存里的一条特征
     *
     * 同一个人有多条（多个角度）；按 personId 升序排列，
     * 检索时把同一人的多条取最大值，再在人与人之间排名。
     */
    struct CachedFeature
    {
        qint64 personId = -1;   ///< 所属人员
        QString name;           ///< 姓名（缓存一份，免查库）
        QString employeeNo;     ///< 工号
        std::vector<float> values; ///< 128 维特征
    };

    /**
     * @brief 检索排名中的一行（某个人 + 他的最高分）
     */
    struct Rank
    {
        qint64 personId = -1;   ///< 人员 ID
        QString name;           ///< 姓名
        QString employeeNo;     ///< 工号
        float score = -1.0f;    ///< 该人的最高相似度
    };

    /** @brief 建表（person / face_feature / 索引） */
    bool CreateTables();
    /** @brief 老库升级：缺 is_active/shift_id 列时补上 */
    bool MigrateSchema();
    /** @brief 从 SQLite 重新载入内存特征缓存（增删改后调用） */
    void ReloadCache();
    /**
     * @brief 在缓存中找出 Top1/Top2 两个不同的人
     * @param queryPtr 查询特征（128 float 的裸指针）
     * @param bestRef/secondRef 输出
     *
     * 注意：调用方必须已持有 m_cacheMutex。
     */
    void FindTopTwoLocked(const float *queryPtr, Rank &bestRef, Rank &secondRef) const;
    /** @brief cv::Mat 特征 -> 512 字节 BLOB（128 个 float） */
    static QByteArray FeatureToBlob(const cv::Mat &featureRef);

    QSqlDatabase m_database;           ///< SQLite 连接（仅供 GUI 线程使用）
    QString m_modelVersion = QStringLiteral("sface_2021dec"); ///< 特征模型版本标签；换模型时旧特征自动不参与检索
    mutable std::mutex m_cacheMutex;   ///< 保护 m_cache / m_personCount（推理线程会读）
    std::vector<CachedFeature> m_cache;///< 全部启用人员的全部特征（内存副本）
    int m_personCount = 0;             ///< 可识别人数
};
