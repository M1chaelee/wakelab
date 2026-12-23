#!/usr/bin/env bash
# 仅在来源仓库执行。两套交付树分别运行完整验收，保留输出供复核。
set -euo pipefail
cd "$(dirname "$0")/.."
out=$(mktemp -d)
echo "$out"
commit=$(git rev-parse HEAD)
bash scripts/export_teaching.sh "$out"
answers=docs/teaching/参考答案
test "$(find "$out/题目版/$answers" -type f -printf '%P')" = README.md
while IFS= read -r -d '' file; do
    git show "$commit:$file" | cmp - "$out/参考答案/$file"
done < <(git ls-tree -rz --name-only "$commit" "$answers")
test "$(find "$out/参考答案/$answers" -name '*.md' | wc -l)" -ge 5
for edition in 题目版 参考答案; do
    (
        cd "$out/$edition"
        test ! -e .git && test ! -e docs/evidence || exit 1
        cat SOURCE_COMMIT
        grep -Fxq "source_commit=$commit" SOURCE_COMMIT
        sha256sum --quiet -c SHA256SUMS
        if [[ $edition == 参考答案 ]]; then
            bash scripts/check_all.sh
        fi
    )
done
python3 scripts/check_lessons.py "$out"
