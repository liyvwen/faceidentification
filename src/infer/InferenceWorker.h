/**
 * @file InferenceWorker.h
 * @brief 推理线程：检测 + 跟踪 + 特征提取 + 1:N 检索
 *
 * 阅读提示：这是全项目的"大脑"，主流程几乎都在这个类的 run() 里。
 * 建议按这个顺序看：
 *   1) run()            —— 每帧的调度顺序（闸门 → 检测 → 跟踪 → 识别 → 发结果）
 *   2) TrackRecognition —— 每个跟踪目标自己的"投票与活体状态机"
 *   3) BuildResultWithRecognition() —— 投票确认身份、活体复检的具体逻辑
 *   4) LoadModels()     —— 三个模型各自加载失败时如何降级
 *
 * 线程模型：
 *   - 本类是一个 QThread，在独立线程里循环。
 *   - 从 FrameMailbox 取帧（不拷贝，直接引用 QImage 内存）。
 *   - 人脸库只读内存缓存（FaceDatabase 内部有锁），数据库写在 GUI 线程。
 *   - 结果通过 Qt 信号排队送回主线程（UI 绝不在此线程直接操作控件）。
 */

#pragma once

#include <QHash>
#include <QString>
#include <QThread>
#include <QVector>
#include <atomic>
#include <map>
#include <vector>

#include <opencv2/core.hpp>

#include "infer/FaceDetector.h"
#include "infer/FaceRecognizer.h"
#include "infer/FaceTypes.h"
#include "infer/LivenessDetector.h"
#include "infer/PersonDetector.h"
#include "track/IouTracker.h"

class FaceDatabase;
class FrameMailbox;

/**
 * @brief 推理线程
 *
 * 生命周期由 MainWindow 管理：StartCamera → new → LoadModels → AttachMailbox → Start；
 * StopCamera → Stop → wait → delete。
 */
class InferenceWorker : public QThread
{
    Q_OBJECT

public:
    /**
     * @brief 构造：不加载模型、不启动线程
     */
    explicit InferenceWorker(QObject *parentPtr = nullptr);

    /**
     * @brief 析构：请求停止并最多等 3 秒
     */
    ~InferenceWorker() override;

    /**
     * @brief 绑定采集源的帧信箱
     * @param mailboxPtr 帧信箱指针（生命周期由采集源管理；采集源必须先于本线程销毁）
     */
    void AttachMailbox(FrameMailbox *mailboxPtr);

    /**
     * @brief 绑定人脸库（未绑定时只做检测，不做识别）
     * @param databasePtr 人脸库指针（MainWindow 持有）
     */
    void AttachDatabase(FaceDatabase *databasePtr);

    /**
     * @brief 按配置加载模型（在启动线程之前调用）
     *
     * 分级策略：
     * - 人脸检测模型：必需，失败返回 false（整个推理不启动）；
     * - 人脸特征模型：可选，失败则只画框不认人；
     * - 活体模型：可选，失败则打卡不做活体校验；
     * - 人体闸门模型：可选，失败则人脸链路常开。
     * @return 人脸检测模型加载成功返回 true
     */
    bool LoadModels();

    /**
     * @brief 启动推理循环（线程真正开始跑）
     */
    void Start();

    /**
     * @brief 请求停止推理循环（不阻塞，下次 Take 超时后退出）
     */
    void Stop();

signals:
    /**
     * @brief 一帧处理完成（主线程收到后画框、更新 HUD）
     */
    void ResultSignal(DetectionResult result);

    /**
     * @brief 模型或推理异常（致命，推理不可用）
     */
    void ErrorSignal(QString message);

    /**
     * @brief 非致命警告（功能降级，例如活体模型缺失）
     */
    void WarningSignal(QString message);

    /**
     * @brief 某个跟踪目标首次确认身份（每个目标只发一次）
     *
     * 主线程收到后写考勤（除非正在录入）。活体未启用时在确认身份时发；
     * 启用活体时在活体通过后才发。
     */
    void RecognizedSignal(qint64 personId, QString name, QString employeeNo, float similarity);

protected:
    /**
     * @brief 推理主循环（运行在独立线程）
     */
    void run() override;

private:
    /**
     * @brief 单个跟踪目标的识别状态（关键状态机）
     *
     * 一个 trackId 对应一个人。从"刚出现"到"确认身份"再到"活体通过"，
     * 状态都在这里累积；目标消失 3 秒后整条状态被删除。
     */
    struct TrackRecognition
    {
        int framesSinceExtract = 0;      ///< 距上次提取特征的帧数（控制提取频率）
        QVector<cv::Mat> features;       ///< 已采样的特征（用于调试；投票其实看 votes）
        QHash<qint64, int> votes;         ///< 人员 ID → 命中票数（票数达标才确认身份）
        bool isIdentityConfirmed = false;///< 身份已确认（票数达标）
        bool isLive = false;             ///< 活体已通过
        float similarity = 0.0f;         ///< 确认时记录的相似度
        float livenessScore = 0.0f;      ///< 最近一次活体分数
        qint64 personId = -1;            ///< 确认后的人员 ID
        QString name;                    ///< 确认后的姓名
        QString employeeNo;              ///< 确认后的工号
        int livenessAttempts = 0;        ///< 已做过的活体复检次数
        int framesSinceLiveness = 0;     ///< 距上次活体检测的帧数（控制复检频率）
        qint64 lastSeenMs = 0;           ///< 最后一次出现在画面里的时间
        qint64 lastResetMs = 0;          ///< 上次清空投票的时间（防止陌生人无限累积）
    };

    /**
     * @brief 检测 + 识别，填充结果
     *
     * 对每个跟踪目标：按间隔提特征 → 检索人脸库 → 投票 → 达标确认身份 → 限频做活体。
     * @param frameRef BGR 原图
     * @param facesRef 本帧检测结果（会被读取 trackId）
     * @param resultRef 输出：本帧结果
     * @param nowMs 当前时间戳（用于限频/过期）
     */
    void BuildResultWithRecognition(const cv::Mat &frameRef,
                                    std::vector<FaceBox> &facesRef,
                                    DetectionResult &resultRef,
                                    qint64 nowMs);

    /**
     * @brief 清理已消失目标的识别状态
     *
     * 某 trackId 超过 3 秒没出现在检测结果里，就删除它的投票/活体状态，
     * 否则内存会随人数无限增长，且同一个人再出现时会带着旧状态。
     */
    void CleanupRecognitions(const std::vector<FaceBox> &facesRef, qint64 nowMs);

    FrameMailbox *m_mailboxPtr = nullptr;    ///< 帧来源（采集线程写入）
    FaceDatabase *m_databasePtr = nullptr;   ///< 人脸库（只读内存缓存）
    
    PersonDetector m_personDetector;         ///< NanoDet 人体闸门
    FaceDetector m_faceDetector;             ///< YuNet 人脸检测
    FaceRecognizer m_faceRecognizer;         ///< SFace 特征提取
    LivenessDetector m_livenessDetector;     ///< MiniFASNet 活体
    
    IouTracker m_tracker;                    ///< IoU 跟踪，给每张脸稳定 trackId
    std::map<int, TrackRecognition> m_recognitions; ///< trackId → 识别状态
    bool m_isRecognitionEnabled = false;     ///< 特征模型 + 人脸库都就绪时才为 true
    bool m_isLivenessEnabled = false;        ///< 活体模型可用且配置开启
    bool m_isGateEnabled = false;            ///< 人体闸门模型可用且配置开启
    bool m_hasPersonInFrame = true;          ///< 闸门上一次判断结果（true 表示画面有人）
    int m_gateIntervalFrames = 5;            ///< 闸门检测间隔（至少 1）
    int m_frameCounter = 0;                  ///< 帧计数，用于"每 N 帧跑一次闸门"
    bool m_hasLoggedLiveness = false;        ///< 是否已打印过首次活体分数（调试用，只打一次）
    std::atomic<bool> m_isRunning{false};    ///< 推理循环开关
};
