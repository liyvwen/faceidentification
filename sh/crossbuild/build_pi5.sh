#!/usr/bin/env bash

set -euo pipefail

# ==========================================
# Pi5 交叉编译脚本（Linux 服务器执行）
# 作用：
# 1) 设置 Raspberry Pi 5 工具链环境（GCC 14.2.0 + Qt5 5.15.15）
# 2) 配置并增量构建目标（默认构建全部目标）
# 3) 若工程存在 install 目标则执行安装
#
# 用法：
#   ./build_pi5.sh                            # 构建全部目标（默认行为）
#   ./build_pi5.sh --src-dir test             # 构建 test/ 子工程
#   ./build_pi5.sh --target BOSON1000         # 只构建指定程序及其依赖库
#   ./build_pi5.sh --target UpdateProcess     # 只构建指定程序及其依赖库
#
# 参数：
#   --src-dir DIR   CMakeLists.txt 所在目录（默认：工程根目录）
#   --target NAME   CMake 目标名（默认：all，构建全部目标）
#                   传入名称须与 CMakeLists.txt 中 project()/add_executable() 定义一致：
#                   BOSON1000 / StartProcess / LogProcess / UpdateProcess / UpdateBaseProcess
#                   可用 ninja -C build_pi5 -t targets 查看全部目标
#   -h, --help      显示帮助信息
# ==========================================

# ---- 工具链配置 ----
PI5_SDK=/opt/Pi5

# ---- 加载交叉编译环境（toolchain.cmake + 环境变量） ----
if [[ -f "${PI5_SDK}/environment-setup" ]]; then
    source "${PI5_SDK}/environment-setup"
else
    echo "ERROR: environment-setup not found: ${PI5_SDK}/environment-setup" >&2
    exit 1
fi

# ---- 路径定位 ----
SCRIPT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
PLATFORM_DIR=$(cd "$SCRIPT_DIR/../.." && pwd)

# ---- 参数解析 ----
SOURCE_DIR="$PLATFORM_DIR"
BUILD_TARGET="${BUILD_TARGET:-all}"
show_help() {
    sed -n '5,25p' "$0"
    exit 0
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --src-dir) SOURCE_DIR="$2"; shift 2 ;;
        --target) BUILD_TARGET="$2"; shift 2 ;;
        -h|--help) show_help ;;
        *) echo "ERROR: unknown option: $1" >&2; exit 1 ;;
    esac
done

# 解析为绝对路径
SOURCE_DIR=$(cd "$SOURCE_DIR" 2>/dev/null && pwd) || {
    echo "ERROR: source directory not accessible: $SOURCE_DIR" >&2
    exit 1
}

BUILD_DIR="$SOURCE_DIR/build_pi5"
INSTALL_DIR="$SOURCE_DIR/install_pi5"

# ---- 前置校验 ----
if [[ ! -d "$PI5_SDK" ]]; then
    echo "ERROR: PI5_SDK not found: $PI5_SDK" >&2
    echo "Please run: sudo bash /tmp/setup-opt_pi5.sh" >&2
    exit 1
fi

if [[ ! -d "$SYSROOT" ]]; then
    echo "ERROR: SYSROOT not found: $SYSROOT" >&2
    exit 1
fi

if [[ ! -x "$CC" || ! -x "$CXX" ]]; then
    echo "ERROR: cross compiler not found: $CC or $CXX" >&2
    exit 1
fi

if [[ ! -f "$SOURCE_DIR/CMakeLists.txt" ]]; then
    echo "ERROR: CMake source not found: $SOURCE_DIR/CMakeLists.txt" >&2
    exit 1
fi

# ---- 自动选择 CMake 生成器 ----
if command -v ninja >/dev/null 2>&1; then
    CMAKE_GENERATOR="Ninja"
elif command -v make >/dev/null 2>&1; then
    CMAKE_GENERATOR="Unix Makefiles"
else
    echo "ERROR: no build tool found. Install make or ensure ninja is in PATH." >&2
    exit 1
fi

# ---- 配置阶段（保留构建目录，实现跨次增量构建）----
mkdir -p "$BUILD_DIR"
cd "$BUILD_DIR"

# 使用 cmake-pi5 函数（由 environment-setup 定义）
# 该函数自动带入 -DCMAKE_TOOLCHAIN_FILE=/opt/Pi5/toolchain.cmake
cmake-pi5 \
    -G "$CMAKE_GENERATOR" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$INSTALL_DIR" \
    -DPLATFORM_TARGET=pi5 \
    -DBOSON_PRODUCTION=1 \
    "$SOURCE_DIR"

# ---- 编译阶段（默认构建全部目标；指定 --target 时仅构建该目标及其依赖库）----
cmake --build . -j"$(nproc)" --target "$BUILD_TARGET"

# ---- 安装阶段 ----
if cmake --build . --target help 2>/dev/null | grep -Eq '(^|[[:space:]])install([[:space:]]|$|:)'; then
    cmake --build . --target install
    echo "Build finished. Install dir: $INSTALL_DIR"
else
    echo "Build finished. No install target defined by project."
    echo "Artifacts are typically under: $SOURCE_DIR/bin_pi5"
fi
