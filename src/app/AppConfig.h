/**
 * @file AppConfig.h
 * @brief 应用配置读取（config.ini）
 *
 * 阅读提示：
 * 这个文件是"所有可调参数的字典"。程序里任何地方需要阈值、路径、开关，
 * 都通过 AppConfig::Instance().GetXxx() 取，不在代码里写死。
 * 每个配置结构体对应 config.ini 里的一个 [节]，字段名与键的对应关系见 AppConfig.cpp。
 */

#pragma once

#include <QString>

/**
 * @brief 摄像头配置（对应 config.ini 的 [camera] 节）
 */
struct CameraConfig
{
    QString type = QStringLiteral("csi");  ///< 采集方式：csi=GStreamer libcamerasrc；usb=GStreamer v4l2src；rpicam=rpicam-vid 子进程
    int width = 1280;                      ///< 采集画面宽度（像素）
    int height = 720;                      ///< 采集画面高度（像素）
    int fps = 30;                          ///< 期望采集帧率
    int usbIndex = 0;                      ///< USB 摄像头设备号，对应 /dev/videoN 里的 N
    int rotation = 0;                      ///< 画面旋转角度：0/90/180/270，摄像头倒装时设 180
    int mjpegQuality = 90;                 ///< rpicam 模式输出 MJPEG 的质量，1-100，越大越清晰也越占带宽
    QString pipelineOverride;              ///< 非空时直接使用这条完整的 GStreamer 管道，忽略上面的宽高/帧率参数
};

/**
 * @brief 界面配置（对应 config.ini 的 [ui] 节）
 */
struct UiConfig
{
    bool isFullscreen = false;                                ///< 启动后是否直接全屏（考勤机通常设 true）
    QString windowTitle = QStringLiteral("人脸识别考勤系统"); ///< 窗口标题栏文字
};

/**
 * @brief 人体闸门配置（对应 config.ini 的 [gate] 节）
 *
 * "闸门"的作用：先用便宜的人体检测判断画面里有没有人。
 * 没人就跳过整条人脸链路（检测/识别/活体都省掉），用来降低空闲时的 CPU 占用。
 */
struct GateConfig
{
    bool isEnabled = true;                                                  ///< 是否启用人体闸门；false 时人脸链路一直运行
    QString modelPath = QStringLiteral("models/object_detection_nanodet_2022nov.onnx"); ///< NanoDet-Plus 人体检测模型路径（相对可执行文件目录）
    int intervalFrames = 5;          ///< 每隔多少帧才跑一次人体检测（越小越灵敏，但越耗 CPU）
    float scoreThreshold = 0.35f;    ///< 人体框置信度阈值：低于它的框直接丢弃
    float nmsThreshold = 0.6f;       ///< 非极大值抑制阈值：合并重叠的人体框（0-1，越大越宽松）
};

/**
 * @brief 模型配置（对应 config.ini 的 [model] 节）
 */
struct ModelConfig
{
    QString faceDetectorPath = QStringLiteral("models/face_detection_yunet_2023mar.onnx");        ///< YuNet 人脸检测模型路径
    QString faceRecognizerPath = QStringLiteral("models/face_recognition_sface_2021dec.onnx");   ///< SFace 人脸特征模型路径
    int inputWidth = 320;          ///< 检测网络输入宽（320×320 是速度与精度的折中）
    int inputHeight = 320;         ///< 检测网络输入高
    float scoreThreshold = 0.6f;   ///< 人脸检测置信度阈值：低于它的人脸框不输出
    float nmsThreshold = 0.3f;     ///< 人脸框 NMS 阈值：重叠框只保留一个
};

/**
 * @brief 跟踪配置（对应 config.ini 的 [track] 节）
 *
 * 跟踪器给每张脸一个稳定编号（trackId），这样"第几帧看到的是同一个人"就知道，
 * 不用每一帧都重新跑识别。
 */
struct TrackConfig
{
    float iouThreshold = 0.3f;   ///< 新旧人脸框重叠度（IoU）至少要达到这个值才认为是同一目标
    int maxMissedFrames = 15;    ///< 连续多少帧没匹配上就删除该目标（约半秒，可容忍短暂遮挡）
};

/**
 * @brief 人脸识别配置（对应 config.ini 的 [recognize] 节）
 */
struct RecognizeConfig
{
    float similarityThreshold = 0.45f;  ///< 1:N 检索命中阈值：余弦相似度达到它才算"像库里的人"
    float marginThreshold = 0.05f;      ///< 第一名与第二名的最小分差：太小说明分不清是谁，宁可不认
    int voteFrames = 5;                 ///< 每个跟踪目标最多采样多少帧特征来投票
    int minConfirmVotes = 3;            ///< 同一人累计得到多少票才确认身份（防单帧误认）
    int intervalFrames = 5;             ///< 每隔多少帧提取一次特征（特征提取较贵）
    int minFaceWidth = 100;             ///< 参与识别的人脸最小宽度（像素），太小特征不可靠
    double minBlurScore = 60.0;         ///< 参与识别的最小清晰度（Laplacian 方差，越大越清晰）
};

/**
 * @brief 数据库配置（对应 config.ini 的 [database] 节）
 */
struct DatabaseConfig
{
    QString path = QStringLiteral("data/faces.db");   ///< SQLite 文件路径；人员、特征、考勤、班次都在这一个文件里
};

/**
 * @brief 录入配置（对应 config.ini 的 [enroll] 节）
 *
 * 录入比识别的要求更严，因为特征库一旦录脏，后面每次识别都会受它影响。
 */
struct EnrollConfig
{
    int maxSamples = 5;                 ///< 每个人最多采集几张人脸样本（建议 3-5 张，覆盖不同角度）
    int minFaceWidth = 120;             ///< 录入时人脸最小宽度（像素），比识别阈值更严格
    double minBlurScore = 100.0;        ///< 录入时最小清晰度，比识别阈值更严格
    float duplicateThreshold = 0.55f;   ///< 与已有人脸相似度超过它时，提示"疑似重复注册"
};

/**
 * @brief 考勤配置（对应 config.ini 的 [attendance] 节）
 *
 * 这些是"默认班次"的参数；如果给人员单独配了班次，以班次表里的时间为准。
 */
struct AttendanceConfig
{
    int dedupMinutes = 5;                          ///< 同一个人多少分钟内重复识别只记一次卡（防站在镜头前反复刷）
    QString workStart = QStringLiteral("09:00");   ///< 默认上班时间（HH:mm）
    QString workEnd = QStringLiteral("18:00");     ///< 默认下班时间（HH:mm）
    int lateGraceMinutes = 5;                      ///< 迟到宽限：上班后多少分钟内仍算正常
    int recentCount = 5;                           ///< 主界面"最近打卡"列表显示多少条
};

/**
 * @brief 活体防伪配置（对应 config.ini 的 [liveness] 节）
 *
 * 活体 = 判断镜头前是真人而不是手机里的照片/屏幕。
 * 只有"识别出是谁"且"活体通过"才允许写考勤。
 */
struct LivenessConfig
{
    bool isEnabled = true;                                           ///< 是否启用活体校验；false 时任何识别结果都视为真人
    QString modelPath = QStringLiteral("models/minifasnet_v2.onnx"); ///< MiniFASNetV2 活体模型路径
    float threshold = 0.6f;              ///< 真人概率达到它才算通过
    int realClassIndex = 1;              ///< 模型 3 类输出里"真人"对应的下标（官方模型是 1）
    float cropScale = 2.7f;              ///< 以人脸为中心向外扩多少倍再送模型；必须与训练时的裁剪倍数一致
    int retryIntervalFrames = 10;        ///< 活体没通过后，隔多少帧再试一次
    int maxAttempts = 5;                 ///< 单个目标最多复检多少次，超过就放弃（本次）
    bool isInputBgr = true;              ///< 送入模型前是否保持 BGR 通道顺序（官方预处理就是 BGR）
    bool isDebugDump = false;            ///< 调试开关：把送进活体模型的 80×80 裁剪图存到 data/debug/
};

/**
 * @brief 日志配置（对应 config.ini 的 [log] 节）
 */
struct LogConfig
{
    QString directory = QStringLiteral("logs");  ///< 日志目录（相对可执行文件目录）
    QString level = QStringLiteral("info");      ///< 最低记录级别：debug / info / warning / error
    int keepDays = 7;                            ///< 日志保留天数，超期文件启动时自动删除
};

/**
 * @brief 运行监控配置（对应 config.ini 的 [app] 节）
 *
 * 看门狗：摄像头正常情况下每秒应有 30 帧；如果连续若干秒一帧都没有，
 * 说明采集卡死，自动重启摄像头；多次重启仍失败就退出进程交给 systemd 拉起。
 */
struct RuntimeConfig
{
    bool isWatchdogEnabled = true;     ///< 是否启用看门狗
    int watchdogTimeoutSeconds = 10;   ///< 超过多少秒没有新帧就判定采集异常
    int watchdogMaxRestarts = 3;       ///< 连续重启多少次仍无帧就退出进程
};

/**
 * @brief 全局配置单例
 *
 * 整个程序只读一次 config.ini，之后所有模块共享同一份配置（只读）。
 * 用法：AppConfig::Instance().GetCamera().width
 */
class AppConfig
{
public:
    /**
     * @brief 获取全局唯一实例（C++11 静态局部变量，首次调用时构造）
     */
    static AppConfig &Instance();

    /**
     * @brief 加载配置文件；必须在 main() 中、创建窗口之前调用
     * @param filePath 配置文件路径；相对路径按可执行文件目录解析
     * @return 文件存在且成功读取返回 true；失败时各字段保持默认值
     */
    bool Load(const QString &filePath);

    /** @brief 摄像头参数（type/宽高/帧率/旋转等） */
    const CameraConfig &GetCamera() const;

    /** @brief 界面参数（全屏/标题） */
    const UiConfig &GetUi() const;

    /** @brief 人体闸门参数（开关/模型/间隔帧） */
    const GateConfig &GetGate() const;

    /** @brief 模型参数（检测/特征模型路径、输入尺寸、阈值） */
    const ModelConfig &GetModel() const;

    /** @brief 跟踪参数（IoU 阈值、最大丢失帧数） */
    const TrackConfig &GetTrack() const;

    /** @brief 识别参数（相似度阈值、投票帧数等） */
    const RecognizeConfig &GetRecognize() const;

    /** @brief 数据库参数（SQLite 文件路径） */
    const DatabaseConfig &GetDatabase() const;

    /** @brief 录入参数（样本上限、质量门槛、查重阈值） */
    const EnrollConfig &GetEnroll() const;

    /** @brief 考勤参数（去重窗口、默认上下班时间等） */
    const AttendanceConfig &GetAttendance() const;

    /** @brief 活体参数（开关、阈值、裁剪倍数等） */
    const LivenessConfig &GetLiveness() const;

    /** @brief 日志参数（目录、级别、保留天数） */
    const LogConfig &GetLog() const;

    /** @brief 运行监控参数（看门狗开关与超时） */
    const RuntimeConfig &GetRuntime() const;

    /**
     * @brief 把配置里的相对路径（如 models/xxx.onnx）转成绝对路径
     *
     * 依次尝试：可执行文件同目录 → 可执行文件的上一级目录（兼容 bin/ 与 config/ 的安装布局）。
     * @param pathRef 配置中写的原始路径
     * @return 可直接传给 OpenCV/Qt 的绝对路径；已是绝对路径时原样返回
     */
    QString ResolvePath(const QString &pathRef) const;

    /**
     * @brief 实际加载的配置文件绝对路径（看日志排查"读的是哪份配置"时用）
     */
    const QString &GetConfigPath() const;

private:
    AppConfig() = default;                              ///< 单例：构造函数私有
    AppConfig(const AppConfig &) = delete;              ///< 禁止拷贝，避免出现两份配置
    AppConfig &operator=(const AppConfig &) = delete;

    CameraConfig m_camera;              ///< [camera] 节参数
    UiConfig m_ui;                      ///< [ui] 节参数
    GateConfig m_gate;                  ///< [gate] 节参数
    ModelConfig m_model;                ///< [model] 节参数
    TrackConfig m_track;                ///< [track] 节参数
    RecognizeConfig m_recognize;        ///< [recognize] 节参数
    DatabaseConfig m_database;          ///< [database] 节参数
    EnrollConfig m_enroll;              ///< [enroll] 节参数
    AttendanceConfig m_attendance;      ///< [attendance] 节参数
    LivenessConfig m_liveness;          ///< [liveness] 节参数
    LogConfig m_log;                    ///< [log] 节参数
    RuntimeConfig m_runtime;            ///< [app] 节参数
    QString m_configPath;               ///< 本次实际加载的配置文件的绝对路径
};
