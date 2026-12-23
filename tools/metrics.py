#!/usr/bin/env python3
"""Validate and aggregate one WakeLab run per serial file.

样本是整次运行，统计量按 (variant, mode) 分组。
tick 分辨率约为 1e6 个 CLINT 计时单位（QEMU virt 为 10 MHz，约 0.1 秒客体时间），
不是 CPU 周期；主指标为 scanned / visits / notifies / ready 的计数。
"""
import argparse
import csv
import json
import statistics
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from lablog import parse_serial  # noqa: E402


# 每个模式的实际等待者、无关进程、使用通道数（含确认）和发送前空转次数。
LOADS = {
    "solo": (0, 0, 1, 0), "pair": (1, 0, 2, 0), "base": (1, 0, 2, 0),
    "multi": (3, 0, 2, 0), "two": (2, 0, 2, 0), "active": (1, 2, 2, 0), "dual": (2, 0, 3, 0),
    "gap": (1, 0, 2, 10000), "trace": (1, 0, 2, 0),
}


def latencies(events):
    pending, values = {}, []
    for e in events:
        key = e["pid"], e["gen"]
        if e["ev"] == 6:
            if key in pending or e["st"] != 1:
                raise ValueError("duplicate or invalid WAKE_READY")
            pending[key] = e
        elif e["ev"] == 7 and key in pending:
            wake = pending.pop(key)
            if e["seq"] <= wake["seq"] or e["time"] < wake["time"] or e["st"] != 2:
                raise ValueError("invalid DISPATCH")
            values.append(e["time"] - wake["time"])
    return values, len(pending)


def read_sample(serial, *, variant=None, mode=None, rounds=None, require_ready=False):
    """Read a single successful boot, checking expected settings when supplied."""
    try:
        verdict, events = parse_serial(serial)
    except OSError as error:
        raise ValueError(f"{serial}: cannot read serial log: {error.strerror}") from error
    markers = verdict["markers"]
    records = markers["perf"]
    if not records:
        raise ValueError(f"{serial}: missing PERF record")
    if len(records) != 1:
        raise ValueError(f"{serial}: expected one PERF record, found {len(records)}")
    if markers["perf_errors"]:
        raise ValueError(f"{serial}: " + "; ".join(markers["perf_errors"]))
    if markers["test_fail"] or markers["panic"] or markers["lab_fail"]:
        raise ValueError(f"{serial}: serial contains a test failure marker")
    if not markers["test_sucess"]:
        raise ValueError(f"{serial}: missing 'test sucess' marker")

    perf = records[0]
    for key, allowed, expected in (("variant", ("0", "10"), variant),
                                   ("mode", LOADS, mode)):
        value = perf.get(key)
        if value is None:
            raise ValueError(f"{serial}: PERF missing {key}")
        if value not in allowed:
            raise ValueError(f"{serial}: PERF invalid {key} {value!r}")
        if expected is not None and value != expected:
            raise ValueError(f"{serial}: PERF {key} {value!r}, expected {expected!r}")

    def number(key):
        value = perf.get(key)
        if value is None:
            raise ValueError(f"{serial}: PERF missing {key}")
        if not value.isascii() or not value.isdecimal():
            raise ValueError(f"{serial}: PERF invalid {key} {value!r}")
        return int(value)

    sample = {"variant": perf["variant"], "mode": perf["mode"]}
    for key in ("rounds", "ticks", "scanned", "visits"):
        sample[key] = number(key)
    if sample["rounds"] == 0:
        raise ValueError(f"{serial}: PERF rounds must be positive")
    if rounds is not None and sample["rounds"] != rounds:
        raise ValueError(f"{serial}: PERF rounds {sample['rounds']}, expected {rounds}")
    notify_key = "wakes" if "notifies" not in perf and "wakes" in perf else "notifies"
    notifies = sample["notifies"] = number(notify_key)
    ready = sample["ready"] = (
        None if notify_key == "wakes" and "ready" not in perf and not require_ready
        else number("ready"))
    kind = sample["mode"]
    count = sample["rounds"]
    limit = count * {"multi": 4, "two": 3}.get(kind, 1 if kind == "solo" else 2)
    if notifies != count * (1 if kind == "solo" else 2):
        raise ValueError(f"{serial}: invalid notification count")
    if ready is not None and (ready > limit or (kind == "solo" and ready)):
        raise ValueError(f"{serial}: invalid ready count")
    if perf["variant"] == "0":
        if sample["scanned"] or sample["visits"] > limit or (
                ready is not None and sample["visits"] != ready):
            raise ValueError(f"{serial}: W1 scan/visit mismatch")
    elif sample["scanned"] != 32 * notifies or sample["visits"] != 0:
        raise ValueError(f"{serial}: B1 PERF requires scanned=32*notifies and visits=0")

    if markers["kernel_variants"] and markers["kernel_variants"] != [int(perf["variant"])]:
        raise ValueError(f"{serial}: kernel variant mismatch")
    if "elapsed" in perf or "warm" in perf or kind not in ("solo", "pair"):
        params = ("waiters", "active", "queues", "gap")
        for key in (*params, "warm", "elapsed", "notify", "read1024", "errors", "completed"):
            sample[key] = number(key)
        if (tuple(sample[k] for k in params) != LOADS[kind] or sample["warm"] != 64
                or sample["completed"] != count or ready is None
                or markers["kernel_variants"] != [int(perf["variant"])]
                or (kind != "solo" and ready < 1000)
                or (kind in ("multi", "two") and ready <= notifies)):
            raise ValueError(f"{serial}: workload, version or completion mismatch")
        if (sample["errors"] or not sample["read1024"] or not sample["elapsed"]
                or not 0 < sample["notify"] <= sample["elapsed"]):
            raise ValueError(f"{serial}: UNVERIFIED guest clock")
        if kind == "trace":
            if (not verdict["complete"] or verdict["schema_version"] != 2
                    or verdict["variant"] != int(perf["variant"])):
                raise ValueError(f"{serial}: UNVERIFIED incomplete or mismatched trace")
            values, missed = latencies(events)
            if len(values) + missed != ready or missed:
                raise ValueError(f"{serial}: UNVERIFIED {len(values)}/{ready} dispatches")
            sample.update(paired=len(values), missed=missed,
                          delay_median=statistics.median(values), delay_p95=p95(values))
    return sample


def p95(values):
    if not values:
        return 0
    ordered = sorted(values)
    index = min(len(ordered) - 1, int(round(0.95 * (len(ordered) - 1))))
    return ordered[index]


def summarize(samples):
    groups = {}
    for sample in samples:
        groups.setdefault((sample["variant"], sample["mode"]), []).append(sample)

    rows = []
    for (variant, mode), samples in sorted(groups.items()):
        rounds = [s["rounds"] for s in samples]
        if len(set(rounds)) != 1 or len({"warm" in s for s in samples}) != 1:
            raise ValueError(f"mixed workload parameters for {variant}/{mode}")
        ticks = [s["ticks"] for s in samples]
        ready = [s["ready"] for s in samples]
        rows.append({
            "variant": variant,
            "mode": mode,
            "runs": len(samples),
            "rounds": int(statistics.median(rounds)),
            "ticks_median": statistics.median(ticks),
            "ticks_p95": p95(ticks),
            "ticks_max": max(ticks),
            "scanned_median": statistics.median(s["scanned"] for s in samples),
            "visits_median": statistics.median(s["visits"] for s in samples),
            "notifies_median": statistics.median(s["notifies"] for s in samples),
            "ready_median": statistics.median(ready) if None not in ready else None,
            "rounds_per_tick_median": round(
                statistics.median([r / t for r, t in zip(rounds, ticks) if t > 0]), 2)
            if any(t > 0 for t in ticks) else None,
        })
        if "elapsed" in samples[0]:
            for key, values in {
                "elapsed": [s["elapsed"] for s in samples],
                "notify": [s["notify"] / s["notifies"] for s in samples],
                "rate": [s["completed"] * 1e6 / s["elapsed"] for s in samples],
                "read": [s["read1024"] / 1024 for s in samples],
                "frequency": [s["notifies"] * 1e6 / s["elapsed"] for s in samples],
            }.items():
                rows[-1][key] = [round(v, 3) for v in (
                    statistics.median(values), p95(values), min(values), max(values))]
            if mode == "trace":
                rows[-1].update(paired=sum(s["paired"] for s in samples),
                                missed=sum(s["missed"] for s in samples),
                                delay=statistics.median(s["delay_median"] for s in samples),
                                tail=statistics.median(s["delay_p95"] for s in samples))
    return rows


def render_table(rows):
    lines = [
        "| variant | mode | runs | 轮数 | tick 中位数 | tick P95 | tick 最大 | 扫描槽中位数 | 访问节点中位数 | 通知次数中位数 | 置就绪次数中位数 |",
        "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |",
    ]
    for row in rows:
        ready = row["ready_median"] if row["ready_median"] is not None else "—"
        lines.append(
            f"| {row['variant']} | {row['mode']} | {row['runs']} | {row['rounds']} | "
            f"{row['ticks_median']} | {row['ticks_p95']} | {row['ticks_max']} | "
            f"{row['scanned_median']} | {row['visits_median']} | "
            f"{row['notifies_median']} | {ready} |")
    return "\n".join(lines)


def write_outputs(rows, out):
    out.parent.mkdir(parents=True, exist_ok=True)
    with out.with_suffix(".csv").open("w", newline="", encoding="utf-8") as f:
        writer = csv.DictWriter(f, fieldnames=list(dict.fromkeys(k for row in rows for k in row)))
        writer.writeheader()
        writer.writerows(rows)

    lines = [
        "# B1/W1 性能对照汇总",
        "",
        render_table(rows),
        "",
        "说明：",
        "- variant=0 为 W1 等待队列版，variant=10 为 `-DLAB_B1_WAKEUP=1` 的扫描对照组。",
        "- notifies 是通知调用次数；ready 是实际被置为 RUNNABLE 的等待者数。",
        "- 旧格式缺少 ready 时，置就绪次数记为 —。",
        "- scanned 是 B1 唤醒路径访问的进程槽数；visits 是 W1 唤醒路径遍历的等待节点数。",
        "- tick 分辨率约 1e6 个 CLINT 计时单位（QEMU virt 为 10 MHz，约 0.1 秒客体时间），不是 CPU 周期，只适合同环境相对参考。",
        "- 样本为整次运行，报告中位数与 P95；不要从截断轨迹推导完整分布。",
    ]
    md = "\n".join(lines) + "\n"
    out.write_text(md, encoding="utf-8")
    (out.parent / "metrics.json").write_text(
        json.dumps(rows, indent=2, ensure_ascii=False), encoding="utf-8")
    return md


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("serials", nargs="+", type=Path)
    parser.add_argument("-o", "--out", type=Path, required=True)
    args = parser.parse_args()
    try:
        samples = []
        seen = set()
        for serial in args.serials:
            resolved = serial.resolve()
            if resolved in seen:
                raise ValueError(f"{serial}: serial log supplied more than once")
            seen.add(resolved)
            samples.append(read_sample(serial))
        print(write_outputs(summarize(samples), args.out), end="")
    except (OSError, ValueError) as error:
        print(error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
