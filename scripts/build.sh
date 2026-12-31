#!/usr/bin/env bash
# Build the BetterHDC host client for the current platform.
# Usage: bash scripts/build.sh linux|windows|macos
# Exit codes: 0 on success, 1 on a build or dependency failure, 2 on invalid usage.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PLATFORM="${1:-linux}"
cd "$ROOT"

case "$PLATFORM" in
    linux)
        cmake --preset linux
        cmake --build --preset linux
        echo "built: $ROOT/build/linux/betterhdc"
        ;;
    windows)
        if [ -n "${MINGW_PREFIX:-}" ] && [ -f "$MINGW_PREFIX/lib/libuv.a" ]; then
            deps_prefix="$MINGW_PREFIX"
        else
            if [ ! -f "$ROOT/third_party/deps/windows/lib/libuv.a" ]; then
                bash "$ROOT/scripts/build-deps.sh" windows
            fi
            deps_prefix="$ROOT/third_party/deps/windows"
        fi
        cmake --preset windows-mingw -DBETTERHDC_DEPS_PREFIX="$deps_prefix"
        cmake --build --preset windows-mingw
        echo "built: $ROOT/build/windows/betterhdc.exe"
        ;;
    macos)
        if ! pkg-config --exists libuv openssl libusb-1.0 liblz4; then
            echo "missing dependencies: brew install libuv openssl libusb lz4 pkg-config" >&2
            exit 1
        fi
        cmake --preset macos
        cmake --build --preset macos
        echo "built: $ROOT/build/macos/betterhdc"
        ;;
    *)
        echo "usage: $0 linux|windows|macos" >&2
        exit 2
        ;;
esac
