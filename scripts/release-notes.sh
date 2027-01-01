#!/usr/bin/env bash
# 从两个 tag 之间的提交生成发布说明，按前缀分组。
# 用法：bash scripts/release-notes.sh <当前 tag>
# 没有上一个 tag 时取该 tag 之前的全部提交。
set -euo pipefail

TAG="${1:-}"
if [ -z "$TAG" ]; then
    echo "usage: $0 <tag>" >&2
    exit 2
fi

PREVIOUS="$(git tag --merged "$TAG" --sort=-creatordate | grep -v "^$TAG\$" | head -n 1 || true)"
if [ -n "$PREVIOUS" ]; then
    RANGE="$PREVIOUS..$TAG"
else
    RANGE="$TAG"
fi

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
