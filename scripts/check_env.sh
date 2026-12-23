#!/usr/bin/env bash
# 离线自检。只在临时目录编译探针，不安装软件或改动系统配置。
set -euo pipefail
cd -- "$(dirname -- "$0")/.."
case "$#:$*" in
    0:|1:--smoke) ;;
    *) echo "用法：bash scripts/check_env.sh [--smoke]" >&2; exit 2 ;;
esac

failed=0
for tool in bash git make gcc xxd python3 qemu-system-riscv64 \
    riscv64-linux-gnu-{gcc,ld,objcopy,objdump,nm} \
    tar gzip find sort xargs sha256sum sed grep diff cmp mktemp; do
    if ! command -v "$tool" >/dev/null; then
        echo "缺少命令：$tool" >&2
        failed=1
    fi
done
if (( failed )); then
    echo "请参照 docs/ENVIRONMENT.md 安装缺失的依赖，检查 PATH 后重试。" >&2
    exit 1
fi
for tool in gcc make git python3 riscv64-linux-gnu-gcc riscv64-linux-gnu-ld qemu-system-riscv64; do
    info=$("$tool" --version 2>&1)
    printf '%s  %s\n' "$(command -v "$tool")" "${info%%$'\n'*}"
done
python3 -c 'import sys
if sys.version_info < (3, 10):
    sys.exit("需要 Python 3.10 或更高版本")'
if [[ $(riscv64-linux-gnu-gcc -dumpmachine) != riscv64-linux-gnu ]]; then
    echo "交叉编译器目标应为 riscv64-linux-gnu" >&2
    exit 1
fi
machines=$(qemu-system-riscv64 -machine help)
if ! grep -Eq '^virt[[:space:]]' <<<"$machines"; then
    echo "QEMU 缺少 RISC-V virt 机型" >&2
    exit 1
fi

temp=${TMPDIR:-/tmp}
if [[ ! -d $temp || ! -w $temp || ! -w . || ( -e logs && ! -w logs ) ]]; then
    echo "请检查项目目录、logs 和临时目录 $temp 的写权限。" >&2
    exit 1
fi
probe=$(mktemp -d "$temp/wakelab-env.XXXXXXXX")
trap 'rm -f -- "$probe/host" "$probe/rv64.o" "$probe/sparse"; rmdir -- "$probe"' EXIT
printf '%s\n' '#include <stdio.h>' 'int main(void) { return 0; }' |
    gcc -x c - -o "$probe/host"
"$probe/host" || { echo "宿主程序无法执行，请检查 TMPDIR 的 noexec 挂载选项。" >&2; exit 1; }
printf '%s\n' 'void test(void) { __asm__ volatile("csrr t0, mhartid"); }' |
    riscv64-linux-gnu-gcc -ffreestanding -x c -c - -o "$probe/rv64.o"
python3 - "$probe/sparse" <<'PY'
import os, sys
with open(sys.argv[1], "wb") as f:
    f.seek(8 * 1024**2)
    f.write(b"x")
s = os.stat(sys.argv[1])
if s.st_blocks * 512 >= s.st_size:
    sys.exit("TMPDIR 未保留稀疏文件空洞。请改用 Linux 本地文件系统。")
PY
echo "环境自检通过。临时目录 $temp"
if [[ ${1:-} == --smoke ]]; then
    work=$(bash scripts/build.sh)
    echo "W1 构建目录 $work"
    python3 scripts/check_lab.py "$work" --cases demo
fi
