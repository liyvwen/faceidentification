# 树莓派 windows人脸识别考勤系统

树莓派 5 windows + Qt 5.15 Widgets + OpenCV 的离线人脸识别考勤终端。

- 完整方案：[docs/开发方案.md](docs/开发方案.md)
- 代码阅读指南：[docs/代码阅读指南.md](docs/代码阅读指南.md)（阅读顺序、流程图、关键数据结构与常见坑）
- 当前进度：**M0 + M1 + M2 + M3 + M4 + M5 + M7 + M8 + M9** 已完成（全部功能模块）
- 技术栈：C++17 / Qt 5.15.2（Core、Gui、Widgets、Sql）/ OpenCV 4.10 / GStreamer / SQLite

---

## 1. 环境要求

| 项目   | 版本                                                    |
| ------ | ------------------------------------------------------- |
| 硬件   | Raspberry Pi 5（4 GB 推荐，最低 2 GB）+ Camera Module 3 |
| 系统   | Raspberry Pi OS Bookworm 64-bit                         |
| Qt     | 5.15.2（系统包或自编译）                                |
| OpenCV | 4.10（需带 GStreamer 后端）                             |
| 编译器 | GCC 12 / CMake ≥ 3.16                                  |

## 2. 安装依赖

```bash
sudo apt update
sudo apt install -y build-essential cmake pkg-config git \
    qtbase5-dev qtbase5-dev-tools libqt5sql5-sqlite \
    gstreamer1.0-libcamera gstreamer1.0-plugins-base \
    gstreamer1.0-plugins-good gstreamer1.0-tools \
    libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev \
    fonts-noto-cjk
```

> OpenCV 4.10 已安装的话跳过。若自行编译，必须带 `-DWITH_GSTREAMER=ON`。

### 验证 OpenCV 的 GStreamer 支持

```bash
python3 -c "import cv2; print(cv2.getBuildInformation())" | grep -i gstreamer
# 期望输出 GStreamer: YES
```

### 验证 CSI 摄像头

```bash
rpicam-hello --list-cameras
gst-launch-1.0 libcamerasrc ! video/x-raw,width=1280,height=720,format=NV12,framerate=30/1 ! videoconvert ! autovideosink
```

## 3. 编译与运行

### 3.1 下载模型（M2 检测 + M3 识别）

```bash
mkdir -p models

# 人脸检测 YuNet（约 0.3 MB）
curl -L -o models/face_detection_yunet_2023mar.onnx \
  "https://media.githubusercontent.com/media/opencv/opencv_zoo/main/models/face_detection_yunet/face_detection_yunet_2023mar.onnx"

# 人脸特征 SFace（约 37 MB）
curl -L -o models/face_recognition_sface_2021dec.onnx \
  "https://media.githubusercontent.com/media/opencv/opencv_zoo/main/models/face_recognition_sface/face_recognition_sface_2021dec.onnx"

# 人体闸门 NanoDet（约 3.8 MB）
curl -L -o models/object_detection_nanodet_2022nov.onnx \
  "https://media.githubusercontent.com/media/opencv/opencv_zoo/main/models/object_detection_nanodet/object_detection_nanodet_2022nov.onnx"

ls -lh models/
```

> YuNet 文件应在 200 KB 以上，SFace 应在 30 MB 以上。若只有几百字节，说明下到的是 Git LFS 指针文件。
> 缺少 SFace 时程序仍可运行，但只能画框、不能识别身份。

### 3.1.1 活体模型（M9，可跳过）

MiniFASNetV2 没有官方 ONNX，需要在 Linux 开发机上用 PyTorch 导出一次：

```bash
python3 -m pip install --upgrade torch onnx \
    --index-url https://download.pytorch.org/whl/cpu
git clone https://github.com/minivision-ai/Silent-Face-Anti-Spoofing.git
python3 tools/export_minifasnet_onnx.py \
    Silent-Face-Anti-Spoofing/resources/anti_spoof_models/2.7_80x80_MiniFASNetV2.pth \
    models/minifasnet_v2.onnx \
    --repo Silent-Face-Anti-Spoofing
ls -lh models/minifasnet_v2.onnx   # 约 2 MB
```

缺少活体模型时：识别与打卡照常工作，但**不做活体校验**（日志有警告）；录入窗口会禁止采集，避免用照片注册。
临时跳过活体可设 `liveness/enabled=false`。

### 3.2 编译

```bash
cd ~/faceidentification
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
./build/faceidentification
```

若 OpenCV 安装在 `/usr/local`：

```bash
cmake -S . -B build -DOpenCV_DIR=/usr/local/lib/cmake/opencv4
```

若 Qt 不是系统包安装（例如自行编译到 `/opt`），需要指定前缀：

```bash
cmake -S . -B build -DCMAKE_PREFIX_PATH=/opt/Qt5.15.2/5.15.2/gcc_64
```

运行后应看到实时画面，左上角显示分辨率与 FPS。底部按钮可启动 / 停止 / 重启摄像头。

指定其他配置文件：

```bash
./build/faceidentification --config /path/to/config.ini
```

Windows 平台的编译与运行见 [第 9 章](#9-windows-平台编译与运行)。

## 4. 配置说明（config/config.ini）

| 键                                      | 说明                                                                                                                    | 默认                                         |
| --------------------------------------- | ----------------------------------------------------------------------------------------------------------------------- | -------------------------------------------- |
| `camera/type`                         | `csi`（GStreamer libcamerasrc）/ `usb`（GStreamer v4l2src）/ `rpicam`（rpicam-vid 子进程，不依赖 GStreamer 插件） | csi                                          |
| `camera/width`、`height`            | 采集分辨率                                                                                                              | 1280×720                                    |
| `camera/fps`                          | 采集帧率                                                                                                                | 30                                           |
| `camera/usb_index`                    | USB 摄像头 `/dev/videoN` 的 N                                                                                         | 0                                            |
| `camera/rotation`                     | 画面旋转角度 0/90/180/270，倒装摄像头设 180                                                                             | 0                                            |
| `camera/pipeline`                     | 直接指定 GStreamer 管道（非空则忽略以上参数）                                                                           | 空                                           |
| `ui/fullscreen`                       | 全屏模式                                                                                                                | false                                        |
| `ui/window_title`                     | 窗口标题                                                                                                                | 人脸识别考勤系统                             |
| `gate/enabled`                        | 人体闸门开关                                                                                                            | true                                         |
| `gate/model`                          | NanoDet 模型路径                                                                                                        | models/object_detection_nanodet_2022nov.onnx |
| `gate/interval_frames`                | 每隔多少帧检测一次人体                                                                                                  | 5                                            |
| `gate/score_threshold`                | 人体置信度阈值                                                                                                          | 0.35                                         |
| `gate/nms_threshold`                  | NMS 阈值                                                                                                                | 0.6                                          |
| `model/face_detector`                 | YuNet 模型路径（相对可执行文件目录）                                                                                    | models/face_detection_yunet_2023mar.onnx     |
| `model/input_width`、`input_height` | 网络输入尺寸                                                                                                            | 320×320                                     |
| `model/score_threshold`               | 人脸检测置信度阈值                                                                                                      | 0.6                                          |
| `model/nms_threshold`                 | NMS 阈值                                                                                                                | 0.3                                          |
| `track/iou_threshold`                 | 跟踪关联 IoU 阈值                                                                                                       | 0.3                                          |
| `track/max_missed_frames`             | 连续丢失多少帧后删除跟踪目标                                                                                            | 15                                           |
| `model/face_recognizer`               | SFace 特征模型路径                                                                                                      | models/face_recognition_sface_2021dec.onnx   |
| `recognize/similarity_threshold`      | 1:N 命中阈值（余弦）                                                                                                    | 0.45                                         |
| `recognize/margin_threshold`          | Top1 与 Top2 的最小间隔                                                                                                 | 0.05                                         |
| `recognize/vote_frames`               | 单个目标最多采样帧数                                                                                                    | 5                                            |
| `recognize/min_confirm_votes`         | 确认身份所需命中票数                                                                                                    | 3                                            |
| `recognize/interval_frames`           | 每隔多少帧提取一次特征                                                                                                  | 5                                            |
| `recognize/min_face_width`            | 参与识别的最小人脸宽度                                                                                                  | 100                                          |
| `recognize/min_blur_score`            | 参与识别的最小清晰度                                                                                                    | 60                                           |
| `database/path`                       | 人脸库路径                                                                                                              | data/faces.db                                |
| `enroll/max_samples`                  | 每人最多采集样本数                                                                                                      | 5                                            |
| `enroll/min_face_width`               | 录入要求的最小人脸宽度                                                                                                  | 120                                          |
| `enroll/min_blur_score`               | 录入要求的最小清晰度                                                                                                    | 100                                          |
| `enroll/duplicate_threshold`          | 重复注册判定阈值                                                                                                        | 0.55                                         |
| `attendance/dedup_minutes`            | 同一人重复打卡抑制窗口（分钟）                                                                                          | 5                                            |
| `attendance/work_start`               | 上班时间                                                                                                                | 09:00                                        |
| `attendance/work_end`                 | 下班时间                                                                                                                | 18:00                                        |
| `attendance/late_grace_minutes`       | 迟到宽限（分钟）                                                                                                        | 5                                            |
| `attendance/recent_count`             | 主界面最近打卡条数                                                                                                      | 5                                            |
| `liveness/enabled`                    | 是否启用活体防伪                                                                                                        | true                                         |
| `liveness/model`                      | 活体模型路径                                                                                                            | models/minifasnet_v2.onnx                    |
| `liveness/threshold`                  | 真人概率阈值                                                                                                            | 0.6                                          |
| `liveness/real_class_index`           | 真人对应的模型输出下标（0/1/2）                                                                                         | 1                                            |
| `liveness/crop_scale`                 | 人脸裁剪放大倍数（与训练一致）                                                                                          | 2.7                                          |
| `liveness/retry_interval_frames`      | 活体复检间隔帧数                                                                                                        | 10                                           |
| `liveness/max_attempts`               | 单目标最多复检次数                                                                                                      | 5                                            |
| `log/directory`                       | 日志目录（相对可执行文件）                                                                                              | logs                                         |
| `log/level`                           | 日志级别 debug/info/warning/error                                                                                       | info                                         |
| `log/keep_days`                       | 日志保留天数                                                                                                            | 7                                            |
| `app/watchdog_enabled`                | 看门狗开关                                                                                                              | true                                         |
| `app/watchdog_timeout_seconds`        | 无新帧超时（秒）                                                                                                        | 10                                           |
| `app/watchdog_max_restarts`           | 连续重启上限（超过则退出等待 systemd）                                                                                  | 3                                            |

### 4.1 人员录入与识别

1. 点击底部「人员录入」打开录入窗口（需要摄像头已启动）；
2. 正对摄像头，人脸框为**橙色**表示未注册，**绿色**表示已识别；
3. 填写姓名/工号，点击「采集样本」；建议采集 3–5 张（正脸、左转 15°、右转 15°）；
4. 采集时要求人脸 ≥ 120 px、清晰度达标、正对镜头，不满足会提示具体原因；
5. 点击「保存」写入本地人脸库 `data/faces.db`；与已有人脸相似度过高时会二次确认；
6. 返回主界面，已登记人员累计 3 帧命中后显示姓名与相似度。

数据只保存 128 维特征，不保存人脸原图。

### 4.2 考勤打卡与导出

- 已登记人员被识别并确认身份后**自动做活体校验**，通过后才写考勤，画面中央弹出「张三 上班打卡 08:31」；
- 活体未通过时人脸框变红、标签显示「姓名 待验证」，**不写考勤**；系统会自动复检（默认最多 5 次）；
- 当天第一次打卡记为**上班**，之后的打卡记为**下班**；同一人 5 分钟内重复识别只记一次；
- 主界面底部的列表实时显示最近 5 条打卡记录；
- 点击「考勤记录」可以按日期范围查看日报（上班/下班/迟到/早退/未下班），并**导出 CSV**；
- CSV 为 UTF-8 BOM 编码，Excel 可直接打开；U 盘插入后默认导出目录为 `/media/pi`。

打卡与人员数据都保存在 `data/faces.db`（SQLite，WAL 模式），只存特征与打卡记录，不存人脸图片。

### 4.3 人员管理与批量录入

底部按钮：**人员录入**（单人快速录入）、**批量录入**（名单队列连续录入）、**人员管理**（列表/编辑/停用/名单导入导出/班次管理）。

**人员管理**

- 表格显示工号、姓名、部门、班次、样本数、状态、注册时间，支持按姓名/工号搜索；
- **编辑**：修改姓名、工号、部门、班次（工号查重）；
- **停用/恢复**：停用后不参与识别，但考勤记录与特征保留，可随时恢复；
- **清空人脸**：删除该人所有特征，需重新录入才能识别；
- **导入名单**：CSV 格式 `工号,姓名,部门`（UTF-8，可带表头），已存在的工号自动跳过；
- **导出名单**：导出全部人员含班次与样本数；
- **班次管理**：新增/修改/删除班次（上下班时间、迟到宽限）；人员可指定班次，未指定的用默认班次。

**批量录入**

1. 先在「人员管理」导入名单，或直接点「批量录入」→「新建人员（连续录入）」；
2. 左侧选择待录入人员（默认只显示没有样本的人），右侧实时预览；
3. 每人采集 3–5 张（正脸、左右转 15°），质量与活体校验与单人录入一致；
4. 点「保存并下一位」自动跳到名单中的下一位；「跳过」换下一位；
5. 新建模式下保存后工号末位自动 +1（如 `1023` → `1024`），姓名清空，可连续录入；
6. 录入期间不会写考勤记录，避免"边录边打卡"。

### 4.4 日志、自检与看门狗

- **启动自检**：每次启动打印版本、配置路径、摄像头参数、三个模型文件、数据库、日志目录、识别/活体阈值，缺失项以警告标出；
- **日志落盘**：`<程序目录>/logs/app_YYYYMMDD.log`，按天滚动，默认保留 7 天；同时写 stderr 供 `journalctl` 查看；
- **看门狗**：摄像头运行时若超过 `watchdog_timeout_seconds` 秒没有新帧，自动重启摄像头；连续 `watchdog_max_restarts` 次失败则退出进程（退出码 2），由 systemd 重新拉起；
- **优雅退出**：收到 SIGTERM/SIGINT 时停止采集与推理线程、关闭数据库后退出（`systemctl stop` 不会留下半写事务）。

### 4.5 systemd 部署（可选）

`deploy/` 目录提供服务和安装脚本：

```bash
# 假设程序部署在 /opt/faceidentification（bin/、config/、models/、data/）
sudo sh deploy/install_service.sh /opt/faceidentification

systemctl status faceidentification
journalctl -u faceidentification -f
```

- 若设备无桌面，将服务里的 `QT_QPA_PLATFORM=wayland` 改为 `eglfs`；
- 服务配置了 `Restart=always` 与 `StartLimitIntervalSec=0`，程序崩溃或看门狗退出后会自动重启；
- 停止服务：`sudo systemctl stop faceidentification`（会触发优雅退出）。

### 4.6 人体闸门（M4）

- 每 `gate/interval_frames` 帧（默认 5）在 416×416 缩略图上跑一次 NanoDet-Plus，检测画面里有没有人；
- **无人时不跑人脸检测、特征提取、活体**，只保留闸门检测，空场景 CPU 占用显著下降；
- 一旦检测到人，立即恢复完整人脸链路，状态切换会写日志；
- 模型缺失时自动降级为"人脸链路常开"（启动日志有警告）；
- `gate/enabled=false` 可完全关闭闸门（回到 M3 行为）。

> 注意：闸门本身有开销（416 输入约几十毫秒/次），在人一直站在镜头前的考勤场景收益有限；它的价值主要在**无人值守或人流稀疏**时降低功耗与温度。

### 4.7 界面样式（QSS）

界面统一为深色主题，样式集中在 `resources/style.qss`，编译时通过 `resources/resources.qrc` 嵌入程序，`main.cpp` 启动时加载可见。

- 基础风格：`Fusion` + 深色调色板（`main.cpp` 的 `BuildDarkPalette()`），保证 QSS 覆盖不到的控件（下拉箭头、微调按钮、复选框勾选、日历弹窗）也保持深色；
- 通用样式用父类选择器（`QPushButton`、`QLineEdit`、`QTableView` 等），个别控件用 `objectName` 覆盖；
- 代码与 `.ui` 里**不再零散写 `setStyleSheet`**，改配色只改 `style.qss` 一处。

主要 `objectName` 约定（需要在 QSS 里定制时使用）：

| 控件          | objectName                                                                    | 用途                 |
| ------------- | ----------------------------------------------------------------------------- | -------------------- |
| 主窗口控制栏  | `controlBar`                                                                | 底部按钮条背景       |
| 状态/人数标签 | `statusLabel` / `personCountLabel`                                        | 运行状态、已登记人数 |
| 最近打卡列表  | `recentList`                                                                | 主界面底部列表       |
| 主要按钮      | `startCameraButton` / `captureButton` / `saveButton` / `exportButton` | 绿色主色             |
| 危险按钮      | `deleteButton` / `clearFeaturesButton`                                    | 红色系               |
| 提示标签      | `hintLabel` / `summaryLabel` / `rosterSummary` / `selectedLabel`      | 次级文字颜色         |

## 5. 常见问题

### 5.1 打开失败：`cv::VideoCapture` 返回 false

按顺序排查：

```bash
# 1) OpenCV 是否有 GStreamer 后端
python3 -c "import cv2; print(cv2.getBuildInformation())" | grep -i gstreamer

# 2) GStreamer 插件是否存在
gst-inspect-1.0 libcamerasrc
gst-inspect-1.0 v4l2src

# 3) 手动跑一遍管道，确认摄像头本身可用
gst-launch-1.0 libcamerasrc ! video/x-raw,width=1280,height=720,format=NV12,framerate=30/1 ! videoconvert ! autovideosink
```

### 5.2 画面帧率低

- CSI 摄像头在亮光不足时会自动降低曝光帧率，属正常现象；
- 关闭桌面合成器、使用 `QT_QPA_PLATFORM=eglfs` 或降低分辨率到 960×540 可提升；
- 确认散热正常：`vcgencmd measure_temp`，持续 > 80 °C 会降频。

### 5.3 中文显示成方块

```bash
sudo apt install -y fonts-noto-cjk
```

### 5.4 USB 摄像头打不开

USB 摄像头需支持配置的 MJPEG 分辨率。先用 `v4l2-ctl --list-formats-ext -d /dev/video0` 查看支持的格式，再在 `config.ini` 中把 `type` 改成 `usb` 并设置对应的 `width` / `height` / `fps`，或直接用 `pipeline` 指定完整管道。

### 5.5 无桌面 / Lite 系统 / Wayland

- 桌面版 Bookworm 默认 Wayland：Qt5 程序若无法启动，安装 `sudo apt install qtwayland5`；
- Lite 无桌面：用 `startx` 启动 X，或设置 `QT_QPA_PLATFORM=eglfs` 全屏直出（kiosk 模式）；
- 远程 SSH 启动 UI 需要 `export DISPLAY=:0`，并且本机已登录桌面会话。

### 5.6 rootfs 缺少 GStreamer 插件（本项目实测遇到）

症状：

- `gst-inspect-1.0` / `gst-launch-1.0` 命令不存在；
- 程序日志显示 `自检: OpenCV GStreamer 后端 = 可用`，但打开摄像头仍失败；
- `rpicam-hello --list-cameras` 能正常识别摄像头。

原因：OpenCV 编译时接入了 GStreamer，但运行时 rootfs 里没有 `libcamerasrc` / `videoconvert` 等插件。
Pi 5 + IMX708 走 libcamera/ISP，直接读 `/dev/video0` 拿到的是 RAW Bayer，OpenCV 无法直接使用。

处理：把 `config.ini` 改成

```ini
[camera]
type=rpicam
```

程序会调用 `rpicam-vid` 子进程输出 MJPEG 取流，完全不依赖 GStreamer 插件。可先手动验证：

```bash
timeout 5 rpicam-vid -t 0 -n --codec mjpeg --width 1280 --height 720 --framerate 30 -o /tmp/test.mjpeg
ls -lh /tmp/test.mjpeg     # 文件应有几百 KB 以上
```

## 6. 目录结构

```
faceidentification/
├── CMakeLists.txt
├── config/config.ini          # 运行配置
├── docs/开发方案.md            # 完整开发方案
├── models/                    # ONNX 模型（不纳入版本库）
├── src/
│   ├── main.cpp
│   ├── app/AppConfig.*        # 配置读取
│   ├── camera/
│   │   ├── FrameMailbox.*     # 单槽最新帧信箱
│   │   ├── CameraSourceBase.* # 采集源抽象
│   │   └── GstCameraSource.*  # GStreamer 采集
│   └── ui/
│       ├── MainWindow.*
│       └── VideoCanvas.*
```

## 7. 路线图

| 阶段 | 内容                                | 状态    |
| ---- | ----------------------------------- | ------- |
| M0   | 工程骨架、配置、CMake               | ✅ 完成 |
| M1   | GStreamer 采集 + Widgets 显示 + FPS | ✅ 完成 |
| M2   | YuNet 人脸检测 + IoU 跟踪           | ✅ 完成 |
| M3   | SFace 特征 + SQLite 人脸库 + 录入   | ✅ 完成 |
| M4   | NanoDet 人体闸门 + 性能调优         | ✅ 完成 |
| M5   | 工程化（日志、自启、看门狗）        | ✅ 完成 |
| M7   | 考勤模块（打卡、班次、导出）        | ✅ 完成 |
| M8   | 千人级录入工作流                    | ✅ 完成 |
| M9   | MiniFASNet 活体防伪                 | ✅ 完成 |

开发顺序按方案 M0 → M1 → M2 → M3 → M7 → M8 → M4 → M9 → M5，每完成一个阶段先上树莓派实测，再做下一阶段。

## 8. 开发环境建议

工程现在同时支持 Linux（树莓派）与 Windows 两套构建。Windows 本地能编译运行时，直接用本地构建即可，clangd 会读取构建目录里的 `compile_commands.json`：

- Windows 构建目录：`build-win/compile_commands.json`
- 树莓派构建目录：`build/compile_commands.json`

若只想在 Windows 上编辑、在树莓派上运行，也可以：

1. **Remote-SSH**：VSCode 直连树莓派打开工程，先执行一次 CMake 构建，生成 `build/compile_commands.json`，clangd 会自动识别所有头文件；
2. 本地编辑 + `rsync` 同步到树莓派编译运行。

CMake 已开启 `CMAKE_EXPORT_COMPILE_COMMANDS`，构建一次即可被 clangd / ccls 使用。

## 9. Windows 平台编译与运行

### 9.1 环境

| 项       | 取值                                                                      |
| -------- | ------------------------------------------------------------------------- |
| Qt       | 5.15.2 `mingw81_64`（含 Core / Gui / Widgets / Sql）                    |
| 编译器   | MinGW GCC 13.1.0（Qt 自带 `Tools/mingw1310_64`，**不使用 MSVC**） |
| 构建工具 | Qt 自带 `Tools/CMake_64` + `Tools/Ninja`                              |
| OpenCV   | 4.10.0 MinGW 包，安装在 `D:/soft/opencv/install`                        |

CMake 在 `WIN32` 下自动做三件事：

1. `find_package(OpenCV REQUIRED PATHS D:/soft/opencv/install)`（可用 `-DOpenCV_DIR=...` 覆盖）；
2. 排除 `GstCameraSource` / `RpicamPipeSource`（Windows 没有 GStreamer / rpicam-vid）；
3. 只编译 `src/camera/WindowsCameraSource.cpp`（OpenCV `VideoCapture`，按 DirectShow → Media Foundation → 自动 的顺序打开）。

### 9.2 构建

```bash
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH=D:/soft/Qt/Qt5.12/5.15.2/mingw81_64 \
  -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++
cmake --build build-win -j8
```

构建后会自动把 `config/`、`models/` 复制到 `build-win/`，产物是 `build-win/faceidentification.exe`。

### 9.3 运行

Qt 与 OpenCV 的 DLL 需要出现在 `PATH` 里，**顺序为：MinGW 运行时 → Qt → OpenCV**：

```bash
PATH="/d/soft/Qt/Qt5.12/Tools/mingw1310_64/bin:/d/soft/Qt/Qt5.12/5.15.2/mingw81_64/bin:/d/soft/opencv/install/x64/mingw/bin:$PATH" \
  ./build-win/faceidentification.exe --config build-win/config/config-win.ini
```

`config/config-win.ini` 与 `config.ini` 的区别只有 `[camera]`：`usb_index=0`（内置摄像头）、`rotation=0`；`type` 在 Windows 下不参与选择。

### 9.4 Windows 下的差异与限制

| 项                | 说明                                                                                    |
| ----------------- | --------------------------------------------------------------------------------------- |
| 采集              | 只有 `WindowsCameraSource`，`camera/type`、`pipeline`、`mjpeg_quality` 均不生效 |
| 旋转              | `camera/rotation` 仍生效（例如外接摄像头倒装可设 180）                                |
| systemd / SIGTERM | 不适用；看门狗连续失败仍会 `exit(2)`，桌面演示可设 `watchdog_enabled=false`         |
| 日志              | 与 Linux 相同，写在可执行文件旁的 `logs/`                                             |
| 数据库            | 与 Linux 相同，`data/faces.db`（SQLite），可在两个平台间拷贝                          |

### 9.5 摄像头打不开的排查

本机 OpenCV 4.10 MinGW 包**没有** MSMF 插件（`opencv_videoio_msmf4100_64.dll` 不在 `bin/` 中），所以实际走的是 DirectShow 后端。若日志提示打开失败：

1. 系统设置 → 隐私 → 摄像头：打开「允许桌面应用访问你的摄像头」；
2. 部分 Lenovo 机型有摄像头隐私开关/热键（如 Fn+F4、Fn+F9）或 BIOS 里关闭了摄像头——此时设备管理器显示正常，但任何程序打开都会得到 `E_ACCESSDENIED`；
3. 关闭可能占用摄像头的程序（微信、钉钉、浏览器、Windows 相机）；
4. 换 `camera/usb_index`（0/1/2…）试外接或 IR 摄像头。
