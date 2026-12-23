#!/usr/bin/env bash
# 独立评分。保持 build.sh 的原始诊断，不能把编译错误当作检出错误实现。
set -euo pipefail
cd "$(dirname "$0")/.."
case ${1:-} in
    2) cases=(t01_t02 t04 demo m1_fixed) ;;
    3) cases=(t04 t08 t09) ;;
    *) echo "用法：bash scripts/grade.sh 2|3" >&2; exit 2 ;;
esac
work=$(bash scripts/build.sh "--lesson=$1")
echo "W1-L$1  $work"
python3 scripts/check_lab.py "$work" --cases "${cases[@]}"
