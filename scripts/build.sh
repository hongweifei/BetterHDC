#!/usr/bin/env bash
# Build the BetterHDC host client for the current platform and toolchain.
# Usage: bash scripts/build.sh <platform> [toolchain]
#   platform : linux | windows | macos
#   toolchain: default | clang | zig（Windows 支持 clang 与 zig，Linux 支持 clang）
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
            default) preset=windows-mingw; compiler=x86_64-w64-mingw32-g++; package=mingw-w64-x86_64-gcc ;;
            clang) preset=windows-mingw-clang; compiler=clang++; package=mingw-w64-x86_64-clang ;;
            zig) preset=windows-mingw-zig; compiler=zig; package=mingw-w64-x86_64-gcc ;;
            *) echo "usage: $0 windows [default|clang|zig]" >&2; exit 2 ;;
        esac
        # 依赖前缀从编译器的安装位置推导，MINGW_PREFIX 可能被其他软件占用。
        deps_prefix="${BHDC_DEPS_PREFIX:-}"
        if [ -z "$deps_prefix" ]; then
            compiler_path="$(command -v x86_64-w64-mingw32-g++ || true)"
            if [ -n "$compiler_path" ]; then
                deps_prefix="$(cd "$(dirname "$compiler_path")/.." && pwd -P)"
            fi
        fi
        if [ -z "$deps_prefix" ] || [ ! -f "$deps_prefix/include/uv.h" ]; then
            echo "缺少 MSYS2 依赖包，在 MinGW-w64 终端里安装：" >&2
            echo "  pacman -S --needed $package mingw-w64-x86_64-cmake \\" >&2
            echo "    mingw-w64-x86_64-libuv mingw-w64-x86_64-openssl mingw-w64-x86_64-libusb \\" >&2
            echo "    mingw-w64-x86_64-lz4 mingw-w64-x86_64-zlib" >&2
            exit 1
        fi
        if ! require "$compiler" cmake make; then
            echo "缺少编译器或构建工具，安装：" >&2
            echo "  pacman -S --needed $package mingw-w64-x86_64-cmake" >&2
            exit 1
        fi
        if [ ! -f "$deps_prefix/include/lz4.h" ] || [ ! -f "$deps_prefix/include/libusb-1.0/libusb.h" ]; then
            echo "缺少 MSYS2 依赖包，安装：" >&2
            echo "  pacman -S --needed mingw-w64-x86_64-libuv mingw-w64-x86_64-openssl \\" >&2
            echo "    mingw-w64-x86_64-libusb mingw-w64-x86_64-lz4 mingw-w64-x86_64-zlib" >&2
            exit 1
        fi
        deps_prefix_win="$(cygpath -m "$deps_prefix" 2>/dev/null || echo "$deps_prefix")"
        case "$preset" in
            windows-mingw) outdir=windows ;;
            windows-mingw-clang) outdir=windows-clang ;;
            windows-mingw-zig) outdir=windows-zig ;;
        esac
        build "$preset" "build/$outdir/bhdc.exe" -DBHDC_DEPS_PREFIX="$deps_prefix_win"
        ;;
    macos)
        if ! require cmake make pkg-config; then
            echo "安装依赖：brew install cmake pkg-config libuv openssl libusb lz4" >&2
            exit 1
        fi
        build macos build/macos/bhdc
        ;;
    *)
        echo "usage: $0 linux|windows|macos [default|clang|zig]" >&2
        exit 2
        ;;
esac
