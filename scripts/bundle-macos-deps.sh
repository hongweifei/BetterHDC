#!/usr/bin/env bash
# 把 macOS 产物需要的 Homebrew 动态库收进发布包，并把安装名改成相对路径。
# 用法：bash scripts/bundle-macos-deps.sh <可执行文件>
# 产物目录结构：可执行文件与 lib/ 同级，安装名指向 @executable_path/lib/。
set -euo pipefail

BINARY="${1:-}"
if [ -z "$BINARY" ] || [ ! -f "$BINARY" ]; then
    echo "usage: $0 <可执行文件>" >&2
    exit 2
fi

ROOT="$(cd "$(dirname "$BINARY")" && pwd)"
LIB_DIR="$ROOT/lib"
mkdir -p "$LIB_DIR"

# 只处理指向 Homebrew 前缀的依赖，系统框架保持不动。
PREFIXES=("/opt/homebrew" "/usr/local")
COLLECTED=0

for prefix in "${PREFIXES[@]}"; do
    while IFS= read -r dependency; do
        [ -f "$dependency" ] || continue
        name="$(basename "$dependency")"
        if [ ! -f "$LIB_DIR/$name" ]; then
            cp -p "$dependency" "$LIB_DIR/$name"
            chmod u+w "$LIB_DIR/$name"
        fi
        install_name_tool -change "$dependency" "@executable_path/lib/$name" "$BINARY" 2>/dev/null || true
        COLLECTED=$((COLLECTED + 1))
    done < <(otool -L "$BINARY" | awk 'NR > 1 {print $1}' | grep "^$prefix/" || true)
done

# 复制进来的库自身也可能依赖 Homebrew 前缀，逐个改写。
for library in "$LIB_DIR"/*.dylib; do
    [ -f "$library" ] || continue
    while IFS= read -r dependency; do
        [ -f "$dependency" ] || continue
        name="$(basename "$dependency")"
        if [ ! -f "$LIB_DIR/$name" ]; then
            cp -p "$dependency" "$LIB_DIR/$name"
            chmod u+w "$LIB_DIR/$name"
        fi
        install_name_tool -change "$dependency" "@executable_path/lib/$name" "$library" 2>/dev/null || true
    done < <(otool -L "$library" | awk 'NR > 1 {print $1}' | grep -E "^/opt/homebrew/|^/usr/local/" || true)
    install_name_tool -id "@executable_path/lib/$(basename "$library")" "$library" 2>/dev/null || true
done

if [ "$COLLECTED" -eq 0 ]; then
    echo "没有找到需要打包的 Homebrew 依赖" >&2
fi
echo "bundled: $LIB_DIR"
