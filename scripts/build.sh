#!/usr/bin/env bash
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)
case ${1:-} in
    "") extra="" ;;
    --m1=1) extra="-DLAB_M1_VARIANT=1" ;;
    --m1=2) extra="-DLAB_M1_VARIANT=2" ;;
    --b1)   extra="-DLAB_B1_WAKEUP=1" ;;
    --lesson=2|--lesson=3) extra="-DLAB_LESSON=${1#*=}" ;;
    --compat) extra="-Wno-error=implicit-function-declaration" ;;
    *) echo "用法：bash scripts/build.sh [--m1=1|--m1=2|--b1|--lesson=2|--lesson=3|--compat]" >&2; exit 2 ;;
esac
# Git archive 展开 .git_archival.txt。普通文件副本可能没有任何版本元数据。
if [[ ! -e "$root/.git" ]]; then
    if [[ -f "$root/SOURCE_COMMIT" ]]; then
        revision=$(sed -n 's/^source_commit=//p' "$root/SOURCE_COMMIT")
    else
        revision=
        if [[ -f "$root/.git_archival.txt" ]]; then
            revision=$(<"$root/.git_archival.txt")
        fi
        if [[ -z $revision || $revision == '$Format:%H$' ]]; then
            echo "警告：源码无提交标识，版本标为 unknown，仅可按源码指纹复核。" >&2
            revision=unknown
        fi
    fi
    if [[ ! $revision =~ ^[0-9a-f]{40}$ && ( $revision != unknown || -f "$root/SOURCE_COMMIT" ) ]]; then
        echo "无效的 SOURCE_COMMIT 或归档版本，请重新导出工程。" >&2
        exit 2
    fi
fi

work=$(mktemp -d "${TMPDIR:-/tmp}/wakelab-b1.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
mkdir -p "$root/logs"
log=$(mktemp "$root/logs/build.XXXXXXXX.log")
echo "构建日志：$log" >&2
{
    # Include local source additions and exclude generated outputs.
    # 其他进程同时写文档时，GNU tar 可能以 1 退出（文件在读取期间变化）；
    # 只有 2 表示真正的致命错误。
    set +e
    tar -C "$root" --exclude=./.git --exclude=./target --exclude=./logs \
        --exclude=./dist --exclude=./docs/evidence --exclude='*/__pycache__' --exclude='*.pyc' \
        -cf - . | tar -C "$work" -xf -
    tar_codes=("${PIPESTATUS[@]}")
    set -e
    if (( tar_codes[0] > 1 || tar_codes[1] != 0 )); then
        echo "构建快照失败：tar 退出码 ${tar_codes[*]}" >&2
        exit 2
    fi
    cd -- "$work"

    # 变体标志写入构建目录，保留目录再次 make 时保持一致。
    printf 'EXTRA_CFLAGS := %s\n' "$extra" > build-config.mk
    sha256sum build-config.mk > build-config.sha256

    # 完整补丁：用临时索引把未跟踪文件也纳入，不触碰仓库自身的 index。
    # 排除 docs/evidence（验收产物，不属于源码）。
    # 导出的教学交付树没有 .git，此时记录固定来源提交并生成空补丁。
    if [[ -e "$root/.git" ]]; then
        patch_index=$(mktemp)
        rm -f "$patch_index"
        GIT_INDEX_FILE="$patch_index" git -C "$root" read-tree HEAD
        GIT_INDEX_FILE="$patch_index" git -C "$root" add -A -- . ':(exclude)docs/evidence'
        GIT_INDEX_FILE="$patch_index" git -C "$root" diff --cached --binary > source.patch
        rm -f "$patch_index"
        sha256sum source.patch | cut -d' ' -f1 > source.patch.sha256
        git -C "$root" rev-parse HEAD | tee source.commit
        git -C "$root" status --porcelain > worktree-status.txt
    else
        : > source.patch
        sha256sum source.patch | cut -d' ' -f1 > source.patch.sha256
        printf '%s\n' "$revision" | tee source.commit
        echo "exported-tree" > worktree-status.txt
    fi

    # 源码指纹覆盖工作树中的已跟踪与未跟踪文件（实际参与构建的快照）。
    (
        find . -type f ! -path './target/*' ! -path '*/__pycache__/*' \
            ! -name '*.pyc' ! -name 'source.sha256' -print0 \
            | sort -z | xargs -0 sha256sum | sha256sum | cut -d' ' -f1
    ) > source.sha256

    printf 'EXTRA_CFLAGS: %s\n' "$extra"
    make -j1 CPUNUM=1 build
} > "$log" 2>&1
trap - EXIT
printf '%s\n' "$work"
