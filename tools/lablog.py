#!/usr/bin/env python3
"""Parse WakeLab serial logs into event streams and verdicts.

解析 LAB_BEGIN / LAB_EVENT / LAB_END 包，校验序号、数量与结束标记。
输出：
    <out>/events.jsonl   每条事件一行 JSON
    <out>/verdict.json   结构校验与标记判定
"""
import argparse
import json
import re
from pathlib import Path

# 串口可能夹杂 UART 接收噪声（如 "XSR"），标记不要求出现在行首
TRACE_RE = re.compile(r"(LAB_BEGIN|LAB_EVENT|LAB_END)(?:\s+|$)")
PERF_RE = re.compile(r"PERF(?:\s+(.*)|$)")
KV_RE = re.compile(r"^[A-Za-z_][A-Za-z_0-9]*=(.*)$")


def parse_kv(text, where, errors, *, strict=False):
    fields = {}
    for token in text.split():
        match = KV_RE.match(token)
        if not match:
            if strict:
                errors.append(f"{where}: invalid field '{token}'")
            continue
        key, value = token.split("=", 1)
        if key in fields:
            errors.append(f"{where}: duplicate field '{key}'")
            continue
        fields[key] = value
    return fields


def to_int(value, default=0):
    try:
        return int(value, 0)
    except (TypeError, ValueError):
        return default


def to_int_strict(value):
    try:
        return int(value, 0)
    except (TypeError, ValueError):
        return None


def parse_field(raw, key, where, errors):
    """严格解析字段：缺失或非法都记录可定位错误，返回 None。"""
    if key not in raw:
        errors.append(f"{where}: missing {key}")
        return None
    value = to_int_strict(raw[key])
    if value is None:
        errors.append(f"{where}: invalid {key} '{raw[key]}'")
        return None
    if value < 0:
        errors.append(f"{where}: negative {key} {value}")
        return None
    return value


# Bounds from src/kernel/lab/type.h and the single-core virt configuration.
EVENT_MAX = {"seq": 4095, "pid": 2**32-1, "gen": 2**32-1, "q": 2, "ev": 11,
             "st": 4, "cpu": 0, "fl": 2**16-1, "a0": 2**64-1, "a1": 2**64-1}


def parse_serial(path):
    data = Path(path).read_bytes().decode("utf-8", "replace")
    data = data.replace("\r", "")
    clean = data.replace("XSR", "")
    lines = data.splitlines()

    markers = {
        "test_sucess": 0,
        "test_fail": 0,
        "panic": 0,
        "waitq_selftest": 0,
        "trace_overflow": 0,
        "m1_stale_detected": 0,
        "m1_stale_not_reproduced": 0,
        "m1_double_consume": 0,
        "m1_double_not_reproduced": 0,
        "t06_repeat_ok": 0,
        "t08_slot_reuse_ok": 0,
        "lab_fail": [],
        "kernel_variants": [int(v) for v in re.findall(r"LAB_KERNEL variant=(\d+)\b", data)],
        "subtests": [tag for tag in ("T01_OK", "T02_OK", "T03_OK", "T06_REPEAT_OK")
                     if tag in data],
        "m1_stale_values": clean.count("M1_STALE_DETECTED count=1 waiters=1\n"),
        "m1_double_values": clean.count("M1_DOUBLE_CONSUME produced=1 consumed=2\n"),
        "perf": [],
        "perf_errors": [],
    }
    for lineno, line in enumerate(lines, 1):
        if "test sucess" in line:
            markers["test_sucess"] += 1
        if "test fail" in line:
            markers["test_fail"] += 1
        if "panic!" in line:
            markers["panic"] += 1
        if "WAITQ_SELFTEST_OK" in line:
            markers["waitq_selftest"] += 1
        if "TRACE_OVERFLOW_DETECTED" in line:
            markers["trace_overflow"] += 1
        if "M1_STALE_DETECTED" in line:
            markers["m1_stale_detected"] += 1
        if "M1_STALE_NOT_REPRODUCED" in line:
            markers["m1_stale_not_reproduced"] += 1
        if "M1_DOUBLE_CONSUME" in line:
            markers["m1_double_consume"] += 1
        if "M1_DOUBLE_NOT_REPRODUCED" in line:
            markers["m1_double_not_reproduced"] += 1
        if "T06_REPEAT_OK" in line:
            markers["t06_repeat_ok"] += 1
        if "T08_SLOT_REUSE_OK" in line:
            markers["t08_slot_reuse_ok"] += 1
        if "LAB_FAIL" in line:
            markers["lab_fail"].append(line.strip())
        perf_match = PERF_RE.search(line)
        if perf_match:
            markers["perf"].append(parse_kv(
                perf_match.group(1) or "", f"line {lineno} PERF",
                markers["perf_errors"], strict=True))

    begin = None
    end = None
    begin_line = None
    end_line = None
    events = []
    errors = []
    begin_seen = False
    end_seen = False

    for lineno, line in enumerate(lines, 1):
        record = TRACE_RE.search(line)
        if not record:
            continue
        kind = record.group(1)
        fields = line[record.end():]
        where = f"line {lineno} {kind}"
        if TRACE_RE.search(fields):
            errors.append(f"{where}: multiple trace records on one line")
        raw = parse_kv(fields, where, errors)
        if kind == "LAB_BEGIN":
            if begin_seen:
                errors.append(f"line {lineno}: multiple LAB_BEGIN blocks")
            begin_seen = True
            begin = raw
            begin_line = lineno
            events = []
            end = None   # BEGIN 开始新块，不能与上一块的 END 配对
            end_line = None
            end_seen = False
        elif kind == "LAB_EVENT":
            if begin is None:
                errors.append(f"{where}: before LAB_BEGIN")
            elif end_seen:
                errors.append(f"{where}: after LAB_END at line {end_line}")
            event = {}
            for key, maximum in EVENT_MAX.items():
                value = parse_field(raw, key, where, errors)
                if value is not None and (value > maximum or (key == "ev" and not value)):
                    errors.append(f"{where}: out of range {key}={value}")
                event[key] = 0 if value is None else value
            if begin and to_int(begin.get("schema_version")) == 2:
                event["time"] = parse_field(raw, "time", where, errors)
                if not event["fl"] & 1 or event["time"] is None or event["time"] >= 2**64:
                    errors.append(f"{where}: time invalid")
                elif events and event["time"] < (events[-1].get("time") or 0):
                    errors.append(f"{where}: time regressed")
            expected = len(events)
            if event["seq"] != expected:
                errors.append(f"line {lineno}: seq {event['seq']} != {expected}")
            events.append(event)
        else:
            if begin is None:
                errors.append(f"line {lineno} LAB_END: LAB_BEGIN missing")
            if end_seen:
                errors.append(f"line {lineno}: multiple LAB_END markers")
            end_seen = True
            end = raw
            end_line = lineno

    event_counts = {}
    for event in events:
        key = str(event["ev"])
        event_counts[key] = event_counts.get(key, 0) + 1

    begin_count = begin_dropped = None
    end_count = end_dropped = None
    if begin is not None:
        where = f"line {begin_line} LAB_BEGIN"
        schema = parse_field(begin, "schema_version", where, errors)
        if schema not in (1, 2):
            errors.append(f"{where}: unsupported schema_version")
        variant = parse_field(begin, "variant", where, errors)
        if variant is not None and variant not in (0, 1, 2, 10):
            errors.append(f"{where}: unsupported variant {variant}")
        begin_count = parse_field(begin, "count", where, errors)
        begin_dropped = parse_field(begin, "dropped", where, errors)
    if end is not None:
        where = f"line {end_line} LAB_END"
        end_count = parse_field(end, "count", where, errors)
        end_dropped = parse_field(end, "dropped", where, errors)

    verdict = {
        "schema_version": to_int(begin.get("schema_version")) if begin else None,
        "variant": to_int(begin.get("variant")) if begin else None,
        "trace_present": begin is not None and end is not None,
        "count": begin_count if begin_count is not None else 0,
        "end_count": end_count,
        "begin_dropped": begin_dropped,
        "end_dropped": end_dropped,
        "dropped": max(v for v in (begin_dropped, end_dropped, 0)
                       if v is not None),
        "records_received": len(events),
        "event_counts": event_counts,
        "complete": False,
        "errors": errors,
        "begin_line": begin_line,
        "end_line": end_line,
        "markers": markers,
    }

    if begin is not None and end is None:
        verdict["errors"].append(f"line {begin_line}: LAB_END missing")
    elif begin is not None and end is not None:
        received = len(events)
        if begin_count is not None and begin_count != received:
            verdict["errors"].append(
                f"line {begin_line}: LAB_BEGIN count {begin_count} != received {received}")
        if end_count is not None and end_count != received:
            verdict["errors"].append(
                f"line {end_line}: LAB_END count {end_count} != received {received}")
        if (begin_dropped is not None and end_dropped is not None
                and begin_dropped != end_dropped):
            verdict["errors"].append(
                f"line {begin_line}: LAB_BEGIN dropped {begin_dropped} != "
                f"line {end_line} LAB_END dropped {end_dropped}")

    verdict["complete"] = (
        verdict["trace_present"]
        and begin_count is not None and end_count is not None
        and begin_dropped == 0 and end_dropped == 0
        and begin_count == end_count == verdict["records_received"]
        and not verdict["errors"]
    )

    verdict["trace_status"] = ("COMPLETE" if verdict["complete"] else
                               "INCOMPLETE" if begin_seen or end_seen or events or errors
                               else "NOT_REQUESTED")
    return verdict, events


def main():
    parser = argparse.ArgumentParser(description="Parse WakeLab serial log")
    parser.add_argument("serial", type=Path)
    parser.add_argument("-o", "--out", type=Path, required=True)
    args = parser.parse_args()

    verdict, events = parse_serial(args.serial)
    args.out.mkdir(parents=True, exist_ok=True)

    with (args.out / "events.jsonl").open("w", encoding="utf-8") as f:
        for event in events:
            f.write(json.dumps(event, separators=(",", ":")) + "\n")
    (args.out / "verdict.json").write_text(
        json.dumps(verdict, indent=2, ensure_ascii=False), encoding="utf-8")
    print(json.dumps(verdict, ensure_ascii=False))


if __name__ == "__main__":
    main()
