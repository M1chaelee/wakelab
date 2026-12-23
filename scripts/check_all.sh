#!/usr/bin/env bash
# 一次运行完整验收：课程回归 + 实验矩阵 + M1 变体（可选性能对照）
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)
cd -- "$root"

with_perf=0
with_stress=0
for arg in "$@"; do
    case "$arg" in
        --with-perf)   with_perf=1 ;;
        --with-stress) with_stress=1 ;;
        *) echo "用法：bash scripts/check_all.sh [--with-perf] [--with-stress]" >&2; exit 2 ;;
    esac
done

work=$(bash scripts/build.sh)
trap 'rm -rf -- "$work"' EXIT

echo "== T11 课程回归 =="
python3 scripts/check.py "$work"

echo "== T01-T10 + M1 修正版 =="
python3 scripts/check_lab.py "$work"

echo "== 轨迹完整性离线回归 =="
python3 scripts/check_lablog.py

echo "== 性能统计离线回归 =="
python3 scripts/check_perf.py

echo "== T12 M1 教学错误变体 =="
python3 scripts/check_m1.py

if (( with_perf )); then
    echo "== B1/W1 性能对照 =="
    python3 scripts/perf_lab.py --report "$(mktemp -d "$root/logs/perf-report-XXXXXXXX")/performance.md"
fi

if (( with_stress )); then
    echo "== 关键交错重复验证 =="
    python3 scripts/stress_lab.py
fi

echo "== 全部通过 =="
