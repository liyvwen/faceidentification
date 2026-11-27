# 交叉编译说明

本文档用于指导开发者将本地代码同步到 Linux 服务器，并在服务器上执行交叉编译。

## 文件说明

### build_3576.sh

- Linux 服务器执行的 RK3576 交叉编译脚本。
- 工具链前缀：`aarch64-embedsky-linux-gnu`。
- TQ3576 SDK 路径：`/opt/EmbedSky/TQ3576`。
- 输出目录：`build-3576/`、`bin-3576/`、`lib-3576/`、`install-3576/`。

### build_3588.sh

- Linux 服务器执行的 RK3588 交叉编译脚本。
- 工具链前缀：`aarch64-buildroot-linux-gnu`。
- TQ3588 SDK 路径：`/opt/EmbedSky/TQ3588/toolchain`。
- 输出目录：`build-3588/`、`bin-3588/`、`lib-3588/`、`install-3588/`。

## 通用参数

三个脚本均支持以下参数：

### `--src-dir DIR`

指定 CMakeLists.txt 所在目录，默认使用工程根目录。build/bin/lib/install 目录将与 CMakeLists.txt 位于同一层级。

示例：
```bash
# 构建全部目标（默认行为）
./build_3576.sh
# → 产出在 platform/build-3576/ platform/bin-3576/ platform/lib-3576/

# 只构建 BOSON1000 及其依赖库
./build_3576.sh --target BOSON1000

# 编译 test/ 子工程（需存在 test/CMakeLists.txt）
./build_3576.sh --src-dir test
# → 产出在 platform/test/build-3576/ platform/test/bin-3576/

# 编译其他目录的工程
./build_3588.sh --src-dir /path/to/custom
# → 产出在 /path/to/custom/build-3588/ ...
```

### `--target NAME`

指定要构建的 CMake 目标，默认 `all`（构建全部目标）。传入名称须与 CMakeLists.txt 中 `project()` / `add_executable()` 定义一致，例如 `BOSON1000`、`StartProcess`、`LogProcess`、`UpdateProcess`、`UpdateBaseProcess`。

不传 `--target` 时构建全部目标；传 `--target NAME` 时只构建指定目标及其依赖库，不会编译无关的目标。

示例：
```bash
# 构建全部目标（默认行为）
./build_3576.sh

# 只构建 BOSON1000 及其依赖库
./build_3576.sh --target BOSON1000

# 只构建 UpdateProcess 及其依赖库
./build_3588.sh --target UpdateProcess
```

### `MCU_TARGET_VERSION`

下位机硬件版本选择环境变量（默认 V1）：
```bash
# V2 硬件
MCU_TARGET_VERSION=2 ./build_3576.sh
MCU_TARGET_VERSION=2 ./build_3588.sh
```

## 脚本执行过程说明

### build_3576.sh / build_3588.sh

1. 设置对应平台的交叉编译环境变量。
2. 解析 `--src-dir`、`--target` 参数（若有）。
3. 校验 SDK、sysroot、编译器、CMakeLists.txt 是否存在。
4. 自动选择 Ninja 或 Make 作为 CMake 生成器。
5. 保留构建目录执行 CMake 配置（自动传入 `PLATFORM_TARGET`），实现跨次增量构建。
6. 默认编译全部目标；指定 `--target` 时仅编译该目标及其依赖库。
7. 若工程定义 install 目标则执行安装；否则提示产物目录。

## 版本变更

| 变更 | 说明 |
|------|------|
| 旧版（build-unix） | 输出目录为 `build-unix/`、`bin-unix/`、`lib-unix/`，3588 仅支持 test/ 子项目 |
| 新版（build-3576） | 输出目录为 `build-3576/`、`bin-3576/`、`lib-3576/`，支持 `--src-dir` 参数 |
| 新增 build_3588.sh | 通用 3588 构建脚本，支持 `--src-dir` 参数 |
| 增量构建 + `--target` | 三个脚本默认构建全部目标，保留构建目录实现增量；传 `--target NAME` 只构建指定目标及其依赖库 |
