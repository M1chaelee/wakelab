#!/usr/bin/env bash
# Ubuntu 的首次安装入口。已配好的机器可直接使用 check_env.sh。
set -euo pipefail
cd -- "$(dirname -- "$0")/.."
case "$#:$*" in
    0:|1:--dry-run) ;;
    *) echo "用法：bash scripts/setup_env.sh [--dry-run]" >&2; exit 2 ;;
esac
if [[ ! -r /etc/os-release ]] || ! command -v apt-get >/dev/null; then
    echo "需要 Ubuntu 和 APT。其他环境请参照 docs/ENVIRONMENT.md 手动安装。" >&2
    exit 1
fi
. /etc/os-release
if [[ $ID != ubuntu ]]; then
    echo "自动安装仅支持 Ubuntu。其他系统请使用 check_env.sh 核对依赖。" >&2
    exit 1
fi
if [[ $VERSION_ID != 22.04 ]]; then
    echo "提示：本项目验证环境为 Ubuntu 22.04，当前为 $VERSION_ID。安装后请跑 demo。" >&2
fi
packages=(build-essential gcc-riscv64-linux-gnu binutils-riscv64-linux-gnu
          libc6-dev-riscv64-cross qemu-system-misc git python3 xxd
          tar gzip coreutils findutils grep sed diffutils)
echo "依赖包：${packages[*]}"
if [[ ${1:-} == --dry-run ]]; then
    # 只读本机已有的软件包索引，无需 sudo。
    exec apt-get -s --no-remove --no-upgrade install "${packages[@]}"
fi

missing=()
for pkg in "${packages[@]}"; do
    if [[ $(dpkg-query -W -f='${Status}' "$pkg" 2>/dev/null || true) != "install ok installed" ]]; then
        missing+=("$pkg")
    fi
done
if (( ${#missing[@]} )); then
    admin=()
    if (( EUID != 0 )); then
        command -v sudo >/dev/null || { echo "请让管理员安装缺失包：${missing[*]}" >&2; exit 1; }
        admin=(sudo)
    fi
    "${admin[@]}" apt-get update
    "${admin[@]}" apt-get install -y --no-remove --no-upgrade "${missing[@]}"
else
    echo "依赖包均已安装，跳过 APT 更新和安装。"
fi
exec bash scripts/check_env.sh
