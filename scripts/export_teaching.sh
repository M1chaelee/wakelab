#!/usr/bin/env bash
# 从固定提交导出两套独立、自包含、可构建的教学交付目录。
# 用法：bash scripts/export_teaching.sh [输出目录]
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)
out=${1:-"$root/dist/teaching"}

if ! git -C "$root" rev-parse --is-inside-work-tree >/dev/null 2>&1; then
    echo "错误：需要在 Git 仓库内运行导出脚本" >&2
    exit 2
fi

commit=$(git -C "$root" rev-parse HEAD)
if [[ -n $(git -C "$root" status --porcelain -- . ':(exclude)docs/evidence' 2>/dev/null) ]]; then
    echo "警告：工作树有未提交改动；导出内容只来自 HEAD $commit" >&2
fi

# 同时检查工作树与真正被导出的提交，避免未跟踪的样本掩盖缺失。
for name in {B1,W1}-{solo,pair}-{0..4}.log environment.json SHA256SUMS; do
    file="tests/perf/$name"
    if [[ ! -f "$root/$file" ]] || ! git -C "$root" cat-file -e "$commit:$file"; then
        echo "缺少固定样本 $file" >&2
        exit 1
    fi
done
mkdir -p -- "$out"

for variant in 题目版 参考答案; do
    dest="$out/$variant"
    rm -rf -- "$dest"
    mkdir -p -- "$dest"
    # 固定导出行尾，避免宿主的 autocrlf 设置改变归档字节。
    git -C "$root" -c core.autocrlf=false -c core.eol=lf archive --format=tar "$commit" | tar -C "$dest" -xf -

    (cd "$dest/tests/perf" && sha256sum --quiet -c SHA256SUMS)

    # 交付树不携带历史、日志、验收产物和图片归档。
    rm -rf -- "$dest/.git" "$dest/logs" "$dest/target" "$dest/dist" \
        "$dest/docs/evidence" "$dest/picture" "$dest/pictures"

    # 教师验收脚本包含对参考补丁的变异测试，仅保留在来源仓库。
    rm -f -- "$dest/scripts/check_lessons.py" "$dest/scripts/check_teaching.sh" "$dest/scripts/check_delivery.py"
    if [[ "$variant" == "题目版" ]]; then
        # 学生题目版不包含答案正文，只保留目录占位以维持指导书的相对链接。
        rm -rf -- "$dest/docs/teaching/参考答案"
        mkdir -p -- "$dest/docs/teaching/参考答案"
        cat > "$dest/docs/teaching/参考答案/README.md" <<'EOF'
# 参考答案

参考答案与批改说明随教师答案版单独交付，不包含在学生题目版中。
EOF
    fi

    printf 'source_commit=%s\nvariant=%s\ngenerated=%s\ngenerator=scripts/export_teaching.sh\n' \
        "$commit" "$variant" "$(date -u +%Y-%m-%dT%H:%M:%SZ)" > "$dest/SOURCE_COMMIT"

    cat > "$dest/EXPORT_INFO.md" <<EOF
# WakeLab 教学交付：$variant

- 来源提交：\`$commit\`
- 导出命令：\`bash scripts/export_teaching.sh\`
- 本目录是独立、自包含的构建树，不依赖来源仓库或网络。

## 从这里开始

先按[环境搭建](docs/ENVIRONMENT.md)安装依赖。依赖就绪后，在包根目录核验原包并运行演示。

\`\`\`bash
set -euo pipefail
sha256sum --quiet -c SHA256SUMS
bash scripts/check_env.sh --smoke
\`\`\`

接下来阅读[实验指导书](docs/teaching/实验指导书.md)。[教师手册](docs/teaching/README.md)说明如何独立批改。两版均保留起始代码，教师版另含参考补丁。历史批次仅存于来源仓库。
EOF

    ( cd -- "$dest" && find . -type f ! -path ./SHA256SUMS -print0 \
        | sort -z | xargs -0 sha256sum > SHA256SUMS )
    echo "$dest"
done
