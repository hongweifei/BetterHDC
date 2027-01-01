#!/usr/bin/env bash
# 生成发布说明：取上一个发布 tag 到当前 tag 之间的提交，按前缀分组。
# 用法：bash scripts/release-notes.sh <当前 tag>
# 第一个发布 tag 没有上一个发布 tag，此时用环境变量 RELEASE_BASE 指定的基线提交作为起点；
# 基线取上游仓库的合并基点，避免把上游提交写进本项目的发布说明。
set -euo pipefail

TAG="${1:-}"
if [ -z "$TAG" ]; then
    echo "usage: $0 <tag>" >&2
    exit 2
fi

if ! git rev-parse -q --verify "refs/tags/$TAG" > /dev/null; then
    echo "tag 不存在：$TAG" >&2
    exit 2
fi

PREVIOUS="$(git tag --merged "$TAG" --sort=-creatordate | grep -E '^v[0-9]' | grep -vx "$TAG" | head -n 1 || true)"
if [ -n "$PREVIOUS" ]; then
    RANGE="$PREVIOUS..$TAG"
elif [ -n "${RELEASE_BASE:-}" ]; then
    if ! git merge-base --is-ancestor "$RELEASE_BASE" "$TAG"; then
        echo "基线 $RELEASE_BASE 不在 $TAG 的历史上" >&2
        exit 1
    fi
    RANGE="$RELEASE_BASE..$TAG"
else
    echo "没有上一个发布 tag，也没有给出 RELEASE_BASE，无法确定发布说明的范围" >&2
    exit 1
fi

COUNT="$(git rev-list --count "$RANGE")"
echo "# $TAG 覆盖 $COUNT 个提交（起点 $RANGE）" >&2

declare -A TITLES=(
    [feat]="新增"
    [fix]="修复"
    [docs]="文档"
    [build]="构建"
    [chore]="杂项"
    [refactor]="重构"
    [test]="测试"
)

ORDER=(feat fix docs build chore refactor test)

echo "## 变更"
echo
for prefix in "${ORDER[@]}"; do
    lines="$(git log --format='%s' "$RANGE" | grep "^$prefix: " | sed "s/^$prefix: //" || true)"
    [ -n "$lines" ] || continue
    echo "### ${TITLES[$prefix]}"
    echo
    while IFS= read -r line; do
        [ -n "$line" ] && echo "- $line"
    done <<< "$lines"
    echo
done
