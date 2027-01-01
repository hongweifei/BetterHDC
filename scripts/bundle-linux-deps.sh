#!/usr/bin/env bash
# 把可执行文件依赖的共享库复制到旁边的 lib/，产物因此自带依赖。
# 可执行文件在链接时已经写入 RUNPATH $ORIGIN/lib，这里只负责收集依赖。
# glibc 与动态加载器随系统提供，其余依赖连同传递依赖一起随包分发。
# 用法：bash scripts/bundle-linux-deps.sh <可执行文件>
set -euo pipefail

BINARY="${1:-}"
if [ -z "$BINARY" ]; then
    echo "usage: $0 <binary>" >&2
    exit 2
fi

if [ ! -f "$BINARY" ]; then
    echo "找不到可执行文件：$BINARY" >&2
    exit 1
fi

DIR="$(cd "$(dirname "$BINARY")" && pwd)"
BINARY="$DIR/$(basename "$BINARY")"
LIBDIR="$DIR/lib"
mkdir -p "$LIBDIR"

if ! readelf -d "$BINARY" | grep -qE 'Library (r|R)path:.*\$ORIGIN/lib'; then
    echo "可执行文件没有指向 \$ORIGIN/lib 的 RPATH，产物换机器后找不到依赖" >&2
    exit 1
fi

is_system_lib() {
    case "$1" in
        libc.so.*|libm.so.*|libdl.so.*|libpthread.so.*|librt.so.*|libresolv.so.*|ld-linux*|ld64.so*)
            return 0
            ;;
    esac
    return 1
}

# 收集依赖的传递闭包，逐个复制到 lib/。
queue="$(ldd "$BINARY" | awk '/=> \// {print $3} /^\t\// {print $1}')"
while [ -n "$queue" ]; do
    next=""
    while IFS= read -r path; do
        [ -n "$path" ] || continue
        name="$(basename "$path")"
        if is_system_lib "$name"; then
            continue
        fi
        if [ ! -e "$LIBDIR/$name" ]; then
            cp -L "$path" "$LIBDIR/$name"
            echo "随包分发：$name"
            next="$next
$(ldd "$LIBDIR/$name" | awk '/=> \// {print $3} /^\t\// {print $1}')"
        fi
    done <<< "$queue"
    queue="$next"
done

missing="$(ldd "$BINARY" | grep "not found" || true)"
if [ -n "$missing" ]; then
    echo "打包后仍有找不到的依赖：" >&2
    echo "$missing" >&2
    exit 1
fi
