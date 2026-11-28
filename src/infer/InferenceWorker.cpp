/**
 * @file InferenceWorker.cpp
 * @brief 推理线程实现
 *
 * 阅读提示：如果只看一个 .cpp 文件，就看这个。它串起了整条业务链：
 *
 *   取帧 → [可选]人体闸门 → 人脸检测 → 跟踪分配 ID
 *        → 对每个目标：质量检查 → 提取特征 → 检索人脸库 → 投票确认
 *        → [可选]活体复检 → 发出本帧结果 / "确认身份"事件
 *
 * 关键思想：
 * - 检测每帧都做，但"认人"（特征提取+检索）每 N 帧才做一次，因为后者贵；
 * - 不靠单帧下结论，而是给候选人员"投票"，票数够 3 才确认（防误认）；
 * - 确认身份后不再重复认人，只等活体通过；活体不过则限频重试。
 */

#include "infer/InferenceWorker.h"

#include <QDateTime>
#include <QDebug>
#include <QFileInfo>

#include <algorithm>
#include <chrono>
#include <set>

#include "app/AppConfig.h"
#include "camera/FrameMailbox.h"
#include "db/FaceDatabase.h"
#include "infer/FaceQuality.h"

namespace
{
constexpr int MAILBOX_WAIT_MS = 100;          ///< 取帧最多等 100 ms，用于及时响应停止请求
constexpr int IDLE_SLEEP_MS = 20;             ///< 暂时没帧时小睡，避免空转
constexpr qint64 STATE_EXPIRE_MS = 3000;      ///< 目标消失 3 秒后删除它的识别状态
constexpr qint64 RECOGNITION_RETRY_MS = 2000; ///< 陌生人投票失败后，隔 2 秒清空重试
}

/**
 * @brief 构造：只初始化线程对象
 */
InferenceWorker::InferenceWorker(QObject *parentPtr)
    : QThread(parentPtr)
{
}

InferenceWorker::~InferenceWorker()
{
    Stop();
    wait(3000);
}

/**
 * @brief 绑定帧来源
 *
 * 必须在 Start() 之前调用；否则 run() 会直接报"未绑定帧信箱"并退出。
 */
void InferenceWorker::AttachMailbox(FrameMailbox *mailboxPtr)
{
    m_mailboxPtr = mailboxPtr;
}

/**
 * @brief 绑定人脸库
 *
 * 只传指针，不拥有它；MainWindow 在推理线程停止后才释放数据库。
 */
void InferenceWorker::AttachDatabase(FaceDatabase *databasePtr)
{
    m_databasePtr = databasePtr;
}

/**
 * @brief 加载全部模型并设置降级状态
 *
 * 加载顺序与依赖关系：
 * 1) 人脸检测（必需）——没有它连框都画不出来，直接返回 false；
 * 2) 人脸特征（可选）——有它 + 有数据库才开启识别；
 * 3) 跟踪器（无模型）——用配置的 IoU 阈值初始化；
 * 4) 活体（可选）——决定"打卡前是否验证真人"；
 * 5) 人体闸门（可选）——决定"没人时是否跳过人脸链路"。
 *
 * 每次（重新）加载都会清空跟踪与投票状态，避免旧状态串到新模型。
 */
bool InferenceWorker::LoadModels()
{
    const ModelConfig &modelConfigRef = AppConfig::Instance().GetModel();

    // ---- 1) 人脸检测（硬依赖）----
    const QString detectorPath = AppConfig::Instance().ResolvePath(modelConfigRef.faceDetectorPath);
    if (!QFileInfo::exists(detectorPath)) {
        emit ErrorSignal(QStringLiteral("人脸检测模型不存在: %1").arg(detectorPath));
        return false;
    }
    if (!m_faceDetector.Load(detectorPath.toStdString(),
                             cv::Size(modelConfigRef.inputWidth, modelConfigRef.inputHeight),
                             modelConfigRef.scoreThreshold,
                             modelConfigRef.nmsThreshold)) {
        emit ErrorSignal(QStringLiteral("人脸检测模型加载失败: %1").arg(detectorPath));
        return false;
    }

    // ---- 2) 人脸特征（软依赖：缺了只画框、不认人）----
    const QString recognizerPath =
        AppConfig::Instance().ResolvePath(modelConfigRef.faceRecognizerPath);
    if (QFileInfo::exists(recognizerPath) &&
        m_faceRecognizer.Load(recognizerPath.toStdString())) {
        m_isRecognitionEnabled = true;
        qInfo().noquote() << "人脸特征模型已加载:" << recognizerPath;
    } else {
        m_isRecognitionEnabled = false;
        emit WarningSignal(QStringLiteral("人脸特征模型未加载，当前仅做检测: %1")
                               .arg(recognizerPath));
    }

    // ---- 3) 跟踪器 ----
    const TrackConfig &trackConfigRef = AppConfig::Instance().GetTrack();
    m_tracker = IouTracker(trackConfigRef.iouThreshold, trackConfigRef.maxMissedFrames);
    m_tracker.Reset();
    m_recognitions.clear();
    m_hasLoggedLiveness = false;

    // ---- 4) 活体（软依赖：缺了打卡不做防伪）----
    const LivenessConfig &livenessConfigRef = AppConfig::Instance().GetLiveness();
    if (livenessConfigRef.isEnabled) {
        const QString livenessPath =
            AppConfig::Instance().ResolvePath(livenessConfigRef.modelPath);
        if (QFileInfo::exists(livenessPath) &&
            m_livenessDetector.Load(livenessPath.toStdString())) {
            m_livenessDetector.SetOptions(livenessConfigRef.isInputBgr,
                                          livenessConfigRef.isDebugDump);
            m_isLivenessEnabled = true;
            qInfo().noquote() << "活体模型已加载:" << livenessPath;
        } else {
            m_isLivenessEnabled = false;
            emit WarningSignal(
                QStringLiteral("活体模型未加载，打卡不做活体校验: %1").arg(livenessPath));
        }
    } else {
        m_isLivenessEnabled = false;
        qInfo().noquote() << "活体检测已关闭（config.ini: liveness/enabled=false）";
    }

    // ---- 5) 人体闸门（软依赖：缺了人脸链路常开）----
    const GateConfig &gateConfigRef = AppConfig::Instance().GetGate();
    if (gateConfigRef.isEnabled) {
        const QString gatePath = AppConfig::Instance().ResolvePath(gateConfigRef.modelPath);
        if (QFileInfo::exists(gatePath) &&
            m_personDetector.Load(gatePath.toStdString(),
                                  gateConfigRef.scoreThreshold,
                                  gateConfigRef.nmsThreshold)) {
            m_isGateEnabled = true;
            m_gateIntervalFrames = std::max(1, gateConfigRef.intervalFrames);
            qInfo().noquote() << "人体闸门模型已加载:" << gatePath;
        } else {
            m_isGateEnabled = false;
            emit WarningSignal(
                QStringLiteral("人体闸门模型未加载，人脸链路常开: %1").arg(gatePath));
        }
    } else {
        m_isGateEnabled = false;
        qInfo().noquote() << "人体闸门已关闭（config.ini: gate/enabled=false）";
    }

    qInfo().noquote() << "人脸检测模型已加载:" << detectorPath;
    return true;
}

/**
 * @brief 启动推理线程
 *
 * 重复调用无副作用（线程已在跑就直接返回）。
 */
void InferenceWorker::Start()
{
    if (isRunning()) {
        return;
    }
    m_isRunning = true;
    QThread::start();
}

/**
 * @brief 请求停止
 *
 * 只置标志。线程正阻塞在 Take(100 ms) 里，最多 100 ms 后就会看到标志并退出。
 */
void InferenceWorker::Stop()
{
    m_isRunning = false;
}

/**
 * @brief 推理主循环（每帧一次）
 *
 * 帧的旅程：
 * 0) 从信箱取帧（信箱只留最新帧，自动丢旧帧）；
 * 1) QImage 只读转 cv::Mat（零拷贝）；
 * 2) 人体闸门：每 N 帧查一次"有没有人"，无人则直接发空结果，省钱省电；
 * 3) YuNet 检测所有人脸；
 * 4) 跟踪器给每张脸分配 trackId（同一个人跨帧保持同一个 ID）；
 * 5) 有特征模型 + 数据库时进入识别流程，否则只回传检测框；
 * 6) 记录本帧耗时，发结果给 UI。
 */
void InferenceWorker::run()
{
    if (!m_mailboxPtr) {
        emit ErrorSignal(QStringLiteral("推理线程未绑定帧信箱"));
        return;
    }

    // 识别需要"特征模型 + 人脸库"同时就绪
    const bool hasRecognition = m_isRecognitionEnabled && (m_databasePtr != nullptr);

    while (m_isRunning) {
        QImage image;
        //拿取新的图片 没有就休眠20ms
        if (!m_mailboxPtr->Take(image, MAILBOX_WAIT_MS)) {
            QThread::msleep(IDLE_SLEEP_MS);
            continue;
        }
        if (image.isNull() || image.format() != QImage::Format_BGR888) {
            continue;
        }

        // QImage 只读视图转 cv::Mat，不做拷贝（生命周期仅限本帧处理过程）
        const cv::Mat frame(image.height(), image.width(), CV_8UC3,
                            const_cast<uchar *>(image.constBits()),
                            static_cast<size_t>(image.bytesPerLine()));

        const auto startTime = std::chrono::steady_clock::now();

        DetectionResult result;
        result.timestampMs = QDateTime::currentMSecsSinceEpoch();

        // ---- 人体闸门：画面无人时跳过整条人脸链路 ----
        if (m_isGateEnabled) {
            ++m_frameCounter;
            if ((m_frameCounter % m_gateIntervalFrames) == 0) {
                //判断有几个人
                const int personCount = m_personDetector.CountPersons(frame);
                const bool hasPerson = personCount > 0;
                if (hasPerson != m_hasPersonInFrame) {
                    qInfo().noquote()
                        << (hasPerson ? QStringLiteral("人体闸门：检测到人员，启用人脸链路")
                                      : QStringLiteral("人体闸门：画面无人，暂停人脸链路"));
                }
                m_hasPersonInFrame = hasPerson;
            }

            if (!m_hasPersonInFrame) {
                const auto endTime = std::chrono::steady_clock::now();
                result.processMs =
                    std::chrono::duration<double, std::milli>(endTime - startTime).count();
                    //没有人在画面 直接发出结果 不做一下处理
                emit ResultSignal(result);
                continue;
            }
        }

        // ---- 人脸检测 + 跟踪 ----
        //识别图片中的人脸
        //得到脸部信息
        std::vector<FaceBox> faces = m_faceDetector.Detect(frame);
        //给画面里每一张脸发一个编号，并且让这个编号在连续多帧里保持不变——这样后面的代码才知道「刚才那一帧和这一帧是同一个人
        m_tracker.Update(faces);   // 会把 trackId 回填到每个 FaceBox
        // 识别需要"特征模型 + 人脸库"同时就绪
        if (hasRecognition) {
            BuildResultWithRecognition(frame, faces, result, result.timestampMs);
            CleanupRecognitions(faces, result.timestampMs);
        } else {
            // 只能检测、不能识别：原样把框返回给 UI
            result.faces.reserve(static_cast<int>(faces.size()));
            for (const FaceBox &faceRef : faces) {
                FaceResult faceResult;
                faceResult.box = faceRef;
                result.faces.push_back(faceResult);
            }
        }

        const auto endTime = std::chrono::steady_clock::now();
        result.processMs =
            std::chrono::duration<double, std::milli>(endTime - startTime).count();

        emit ResultSignal(result);
    }

    m_isRunning = false;
}

/**
 * @brief 逐目标识别 + 投票 + 活体
 *
 * 对每个检测到的人（每个 trackId）：
 *
 * A. 身份未确认时（每个目标每 intervalFrames 帧做一次）：
 *    质量检查 → 提特征 → 在库里搜索 → 给命中的 personId 投一票。
 *    某人的票数达到 minConfirmVotes 就确认身份，并立刻安排一次活体检测。
 *    如果已采样 voteFrames 帧仍无人达标，2 秒后清空票数与特征重新开始，
 *    避免一个陌生人永远占着状态（也能应对"换了个人站在同一位置"）。
 *
 * B. 身份已确认、但活体未通过时：
 *    每 retryIntervalFrames 帧做一次活体，最多 maxAttempts 次。
 *    活体通过才发 RecognizedSignal（MainWindow 收到后才写考勤）。
 *
 * C. 活体未启用时：
 *    确认身份的那一刻直接发 RecognizedSignal。
 *
 * 最后把该目标的当前状态装进 FaceResult，供 UI 画不同颜色的框：
 * 橙色 = 未注册，红色 = 认出来了但活体未过，绿色 = 全部通过。
 */
void InferenceWorker::BuildResultWithRecognition(const cv::Mat &frameRef,
                                                 std::vector<FaceBox> &facesRef,
                                                 DetectionResult &resultRef,
                                                 qint64 nowMs)
{
    // 人脸识别配置
    const RecognizeConfig &configRef = AppConfig::Instance().GetRecognize();
    // 活体防伪配置
    const LivenessConfig &livenessConfigRef = AppConfig::Instance().GetLiveness();
    
    resultRef.faces.reserve(static_cast<int>(facesRef.size())); //设置容器大小

    for (FaceBox &faceRef : facesRef) {
        auto stateIt = m_recognitions.find(faceRef.trackId);
        // 未找到 => 这是一个新出现的目标（首次进入画面 / 断帧后重新分配了 trackId）
        if (stateIt == m_recognitions.end()) {
            stateIt = m_recognitions.emplace(faceRef.trackId, TrackRecognition()).first;
            // 新目标首帧就提取一次，缩短首次识别延迟
            stateIt->second.framesSinceExtract = configRef.intervalFrames;
        }
        TrackRecognition &stateRef = stateIt->second;
        stateRef.lastSeenMs = nowMs;

        // ---- A. 尚未确认身份：周期性地"认人 + 投票" ----
        if (!stateRef.isIdentityConfirmed) {
            ++stateRef.framesSinceExtract;
            if (stateRef.framesSinceExtract >= configRef.intervalFrames) {
                stateRef.framesSinceExtract = 0;

                // 先过质量关：太小/太糊/侧脸不提取特征（否则污染投票）
                const QualityResult quality = EvaluateFaceQuality(
                    frameRef, faceRef, configRef.minFaceWidth, configRef.minBlurScore);

                if (quality.isUsable) {
                    cv::Mat featureRef;
                    if (m_faceRecognizer.Extract(frameRef, faceRef, featureRef)) {
                        stateRef.features.push_back(featureRef);

                        MatchResult match;
                        if (m_databasePtr->Search(featureRef,
                                                  configRef.similarityThreshold,
                                                  configRef.marginThreshold,
                                                  match)) {
                            // 命中某人 -> 给这个人加一票
                            const int votes = stateRef.votes.value(match.personId) + 1;
                            stateRef.votes[match.personId] = votes;
                            stateRef.similarity = match.similarity;
                            stateRef.name = match.name;
                            stateRef.employeeNo = match.employeeNo;
                            if (votes >= configRef.minConfirmVotes) {
                                // 票数达标：确认身份（每个目标只会走一次这里）
                                stateRef.isIdentityConfirmed = true;
                                stateRef.personId = match.personId;
                                stateRef.framesSinceLiveness =
                                    livenessConfigRef.retryIntervalFrames;  // 立即做一次活体
                                stateRef.livenessAttempts = 0;

                                // 未启用活体：确认即认作真人，直接上报
                                if (!m_isLivenessEnabled) {
                                    stateRef.isLive = true;
                                    emit RecognizedSignal(match.personId,
                                                          match.name,
                                                          match.employeeNo,
                                                          match.similarity);
                                }
                            }
                        }

                        // 采满票仍无法确认：冷却后清空重试，避免误把陌生人锁死
                        if (!stateRef.isIdentityConfirmed &&
                            stateRef.features.size() >= configRef.voteFrames &&
                            nowMs - stateRef.lastResetMs > RECOGNITION_RETRY_MS) {
                            stateRef.features.clear();
                            stateRef.votes.clear();
                            stateRef.lastResetMs = nowMs;
                        }
                    }
                }
            }
        }

        // ---- B. 身份已确认但活体未通过：限频复检 ----
        if (stateRef.isIdentityConfirmed && !stateRef.isLive && m_isLivenessEnabled) {
            ++stateRef.framesSinceLiveness;
            if (stateRef.framesSinceLiveness >= livenessConfigRef.retryIntervalFrames &&
                stateRef.livenessAttempts < livenessConfigRef.maxAttempts) {
                stateRef.framesSinceLiveness = 0;
                ++stateRef.livenessAttempts;

                float livenessScore = 0.0f;
                //活体得分检测
                if (m_livenessDetector.Check(frameRef, faceRef,
                                             livenessConfigRef.cropScale, livenessScore,
                                             livenessConfigRef.realClassIndex)) {
                    stateRef.livenessScore = livenessScore;
                    // 只打印一次，方便现场确认"模型是否正常工作/分数大概多少"
                    if (!m_hasLoggedLiveness) {
                        m_hasLoggedLiveness = true;
                        qInfo().noquote() << "首次活体分数:" << livenessScore
                                          << "（阈值" << livenessConfigRef.threshold << "）";
                    }
                    if (livenessScore >= livenessConfigRef.threshold) {
                        stateRef.isLive = true;
                        emit RecognizedSignal(stateRef.personId,
                                              stateRef.name,
                                              stateRef.employeeNo,
                                              stateRef.similarity);
                    }
                }
            }
        }

        // ---- C. 把状态打包给 UI ----
        FaceResult faceResult;
        faceResult.box = faceRef;
        faceResult.isKnown = stateRef.isIdentityConfirmed;
        faceResult.isLive = stateRef.isLive;
        faceResult.livenessScore = stateRef.livenessScore;
        faceResult.name = stateRef.name;
        faceResult.similarity = stateRef.similarity;
        resultRef.faces.push_back(faceResult);
    }
}

/**
 * @brief 回收消失目标的识别状态
 *
 * 用"本帧出现的 trackId 集合"对比状态表：
 * - 本帧还在 -> 保留；
 * - 本帧不在，但最后一次出现距今 ≤ 3 秒 -> 暂时保留（人可能只是转头/短暂遮挡）；
 * - 超过 3 秒 -> 删除（人已离开，下次再出现应重新投票）。
 */
void InferenceWorker::CleanupRecognitions(const std::vector<FaceBox> &facesRef, qint64 nowMs)
{
    std::set<int> activeIds;
    for (const FaceBox &faceRef : facesRef) {
        activeIds.insert(faceRef.trackId);
    }

    for (auto stateIt = m_recognitions.begin(); stateIt != m_recognitions.end();) {
        const bool isActive = (activeIds.count(stateIt->first) > 0);
        if (!isActive && nowMs - stateIt->second.lastSeenMs > STATE_EXPIRE_MS) {
            stateIt = m_recognitions.erase(stateIt);
        } else {
            ++stateIt;
        }
    }
}
