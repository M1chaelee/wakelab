#!/usr/bin/env bash
set -euo pipefail
if [[ $# != 1 && ( $# != 2 || $2 != --device-copy ) ]]; then
    echo "用法：bash scripts/run.sh <build.sh 输出的目录>" >&2
    exit 2
fi
cd -- "$1"
test -s target/kernel/kernel-qemu.elf
test -s target/mkfs/disk.img
export TMPDIR=${TMPDIR:-/tmp}
disk=(-snapshot -drive file=target/mkfs/disk.img,if=none,format=raw,id=x0)
if [[ ${2:-} == --device-copy ]]; then
    disk=(-drive file=target/mkfs/device-check.img,if=none,format=raw,id=x0)
fi
exec qemu-system-riscv64 -machine virt -bios none \
    -kernel target/kernel/kernel-qemu.elf -m 128M -smp 1 -nographic \
    "${disk[@]}" \
    -device virtio-blk-device,drive=x0,bus=virtio-mmio-bus.0
