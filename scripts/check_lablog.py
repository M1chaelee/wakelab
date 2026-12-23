#!/usr/bin/env python3
"""回归测试 tools/lablog.py 的轨迹完整性判定。

覆盖：完整轨迹、真实溢出、缺少结束标记、缺少中间事件、
首尾 dropped 不一致、字段缺失/非法/重复、序号不连续、事件越界、无轨迹用例。
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import lablog  # noqa: E402

FIXTURES = ROOT / "tests/lablog"


def main():
    failures = []

    def check(name, complete, errors_contain=(), errors_empty=None,
              dropped=None, trace_present=True, count=None, records=None):
        verdict, _ = lablog.parse_serial(FIXTURES / name)
        problems = []
        if verdict["complete"] is not complete:
            problems.append(f"complete={verdict['complete']} expected {complete}")
        if errors_empty is True and verdict["errors"]:
            problems.append(f"errors={verdict['errors']} expected none")
        if errors_empty is False and not verdict["errors"]:
            problems.append("expected errors, got none")
        for text in errors_contain:
            if not any(text in error for error in verdict["errors"]):
                problems.append(
                    f"missing error containing '{text}': {verdict['errors']}")
        if dropped is not None and verdict["dropped"] != dropped:
            problems.append(f"dropped={verdict['dropped']} expected {dropped}")
        if verdict["trace_present"] is not trace_present:
            problems.append(
                f"trace_present={verdict['trace_present']} expected {trace_present}")
        if count is not None and verdict["count"] != count:
            problems.append(f"count={verdict['count']} expected {count}")
        if records is not None and verdict["records_received"] != records:
            problems.append(
                f"records={verdict['records_received']} expected {records}")
        if problems:
            failures.append(name)
            print(f"FAIL {name}: " + "; ".join(problems))
        else:
            print(f"PASS {name}")

    check("complete.log", True, errors_empty=True, dropped=0, count=3, records=3)
    check("overflow.log", False, errors_empty=True, dropped=5, count=2, records=2)
    check("missing_end.log", False, errors_contain=("LAB_END missing",),
          trace_present=False, count=3, records=3)
    check("missing_middle.log", False,
          errors_contain=("LAB_END count 3 != received 2",))
    check("dropped_mismatch.log", False,
          errors_contain=("LAB_BEGIN dropped 1", "LAB_END dropped 0"), dropped=1)
    check("missing_dropped.log", False,
          errors_contain=("LAB_BEGIN: missing dropped",))
    check("invalid_count.log", False,
          errors_contain=("LAB_BEGIN: invalid count 'abc'",))
    check("seq_gap.log", False, errors_contain=("seq 2 != 1",))
    check("no_trace.log", False, errors_empty=True, trace_present=False, dropped=0)
    check("event_after_end.log", False,
          errors_contain=("line 5 LAB_EVENT: after LAB_END at line 4",),
          dropped=0, count=3, records=3)
    check("duplicate_field.log", False,
          errors_contain=("line 1 LAB_BEGIN: duplicate field 'dropped'",),
          dropped=1, count=3, records=3)

    if failures:
        print(f"{len(failures)} lablog regression case(s) failed")
        return 1
    print("all lablog regression cases passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
