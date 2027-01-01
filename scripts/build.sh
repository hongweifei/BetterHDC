#!/usr/bin/env bash
# Build the BetterHDC host client for the current platform and toolchain.
# Usage: bash scripts/build.sh <platform> [toolchain]
#   platform : linux | windows | macos
#   toolchain: default | clang（Windows 与 Linux 支持 clang）
# Dependencies come from the platform package manager, see README.md.
# Exit codes: 0 on success, 1 on a build or dependency failure, 2 on invalid usage.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PLATFORM="${1:-linux}"
TOOLCHAIN="${2:-default}"
cd "$ROOT"

have() {
    command -v "$1" > /dev/null 2>&1
}

# 依赖检查：命令是否可用、头文件是否存在，缺失时打印安装命令。
require() {
    local missing=0
    for dependency in "$@"; do
        have "$dependency" || {
            echo "缺少依赖：$dependency" >&2
            missing=1
        }
    done
    [ "$missing" -eq 0 ]
}

# MSYS2 子系统名到依赖包前缀：UCRT64 与 CLANG64 有独立仓库，MINGW64 的包名不带中缀。
package_prefix() {
    case "${MSYSTEM:-UCRT64}" in
        UCRT64) echo mingw-w64-ucrt-x86_64 ;;
        CLANG64) echo mingw-w64-clang-x86_64 ;;
        *) echo mingw-w64-x86_64 ;;
    esac
}

# 依赖包是否齐全：逐个检查头文件，缺失时打印安装命令。
require_headers() {
    local prefix="$1"
    shift
    local missing=0
    for header in "$@"; do
        [ -f "$prefix/include/$header" ] || {
            echo "缺少头文件：$prefix/include/$header" >&2
            missing=1
        }
    done
    [ "$missing" -eq 0 ]
}

build() {
    local preset="$1"
    local output="$2"
    shift 2
    cmake --preset "$preset" "$@"
    cmake --build --preset "$preset"
    echo "built: $ROOT/$output"
}

case "$PLATFORM" in
    linux)
        case "$TOOLCHAIN" in
            default) preset=linux ;;
            clang) preset=linux-clang ;;
            *) echo "usage: $0 linux [default|clang]" >&2; exit 2 ;;
        esac
        if ! require cmake make pkg-config; then
            echo "在 Debian 或 Ubuntu 上安装：sudo apt-get install build-essential cmake pkg-config \\" >&2
            echo "  libuv1-dev libssl-dev libusb-1.0-0-dev liblz4-dev zlib1g-dev curl" >&2
            exit 1
        fi
        for dependency in libuv openssl libusb-1.0 liblz4; do
            pkg-config --exists "$dependency" || {
                echo "缺少依赖：$dependency 的开发包" >&2
                exit 1
            }
        done
        build "$preset" "build/$preset/bhdc"
        ;;
    windows)
        case "$TOOLCHAIN" in
            default) preset=windows-mingw; compiler=x86_64-w64-mingw32-g++; packages=mingw-w64-ucrt-x86_64-gcc ;;
            clang) preset=windows-mingw-clang; compiler=clang++; packages=mingw-w64-clang-x86_64-clang ;;
            *) echo "usage: $0 windows [default|clang]" >&2; exit 2 ;;
        esac
        if [ -z "${MINGW_PREFIX:-}" ]; then
            echo "请在 MSYS2 的 UCRT64 或 CLANG64 终端里运行本脚本" >&2
            exit 1
        fi
        # 依赖包名跟随所在子系统：UCRT64 用 mingw-w64-ucrt-x86_64-*，CLANG64 用 mingw-w64-clang-x86_64-*。
        prefix="$(package_prefix)"
        # UCRT64 与 CLANG64 的 make 包提供 mingw32-make，MSYS2 基础环境提供 make，两者都可以。
        make_program=make
        have make || make_program=mingw32-make
        if ! require cmake "$make_program"; then
            echo "在 MSYS2 的 ${MSYSTEM:-UCRT64} 终端里安装构建工具：" >&2
            echo "  pacman -S --needed $prefix-cmake $prefix-make" >&2
            exit 1
        fi
        if ! require "$compiler"; then
            echo "缺少编译器，安装：pacman -S --needed $packages" >&2
            exit 1
        fi
        if ! require_headers "$MINGW_PREFIX" uv.h openssl/ssl.h libusb-1.0/libusb.h lz4.h zlib.h; then
            echo "缺少 MSYS2 依赖包，安装：" >&2
            echo "  pacman -S --needed $prefix-libuv $prefix-openssl $prefix-libusb $prefix-lz4 $prefix-zlib" >&2
            exit 1
        fi
        case "$preset" in
            windows-mingw) outdir=windows ;;
            windows-mingw-clang) outdir=windows-clang ;;
        esac
        make_args=()
        [ "$make_program" = "make" ] || make_args=("-DCMAKE_MAKE_PROGRAM=$(command -v "$make_program")")
        build "$preset" "build/$outdir/bhdc.exe" -DBHDC_DEPS_PREFIX="$MINGW_PREFIX" "${make_args[@]}"
        ;;
    macos)
        if ! require cmake make pkg-config; then
            echo "安装依赖：brew install cmake pkg-config libuv openssl libusb lz4" >&2
            exit 1
        fi
        build macos build/macos/bhdc
        ;;
    *)
        echo "usage: $0 linux|windows|macos [default|clang]" >&2
        exit 2
        ;;
esac
