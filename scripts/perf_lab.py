#!/usr/bin/env python3
"""Run the B1/W1 comparison or regenerate its report from existing serial logs."""
import argparse
import json
import hashlib
import platform
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import check_lab  # noqa: E402
import metrics  # noqa: E402


BUILDS = (("W1", "0", ""), ("B1", "10", "--b1"))
MODES = (("solo", 5000), ("pair", 2000))


EXTENDED = MODES + tuple((mode, 600) for mode in (
    "base", "two", "multi", "active", "dual", "gap", "trace"))


def link_sizes(work, evidence, label):
    elf = work / "target/kernel/kernel-qemu.elf"
    nm = subprocess.check_output(["riscv64-linux-gnu-nm", "-S", str(elf)], text=True)
    (evidence / f"{label}.nm").write_text(nm)
    sizes = {}
    for line in nm.splitlines():
        fields = line.split()
        if len(fields) == 4 and (fields[3] in ("waitqs", "wait_lock", "channels",
                                              "proc_list", "recs")
                                 or fields[3].startswith(("stat_", "rec_"))):
            sizes[fields[3]] = int(fields[1], 16)
    sizes["counters"] = sum(v for k, v in sizes.items() if k.startswith("stat_"))
    return sizes


def build(flag):
    command = ["bash", str(ROOT / "scripts/build.sh")]
    if flag:
        command.append(flag)
    process = subprocess.run(command, stdout=subprocess.PIPE, text=True, check=True)
    lines = [line for line in process.stdout.splitlines() if line.strip()]
    return Path(lines[-1].strip())


def run_experiments(evidence, runs, timeout, modes):
    durations = {}
    envs = {}
    with tempfile.TemporaryDirectory(prefix="perf-serial-") as directory:
        for label, _, flag in BUILDS:
            work = build(flag)
            try:
                envs[label] = check_lab.environment(work, kernel_version=label)
                envs[label]["sizes"] = link_sizes(work, evidence, label)
                for mode, rounds in modes:
                    for index in range(runs):
                        name = f"{label}-{mode}-{index}"
                        check_lab.write_initcode(
                            work, "lab_perf",
                            (str(rounds), mode, ""))
                        (work / "target/kernel/proc/proc.o").unlink(missing_ok=True)
                        with (evidence / f"{name}-build.log").open("wb") as log:
                            subprocess.run(["make", "-j1", "build"], cwd=work,
                                           stdout=log, stderr=subprocess.STDOUT,
                                           check=True)

                        serial = Path(directory) / f"{name}.log"
                        try:
                            durations[name] = check_lab.run_qemu(work, serial, timeout)
                        finally:
                            if serial.exists():
                                shutil.copyfile(serial, evidence / serial.name)
            finally:
                shutil.rmtree(work, ignore_errors=True)

    return durations, {"builds": envs, "runs": runs, "rounds": dict(modes), "timeout": timeout,
                       "host": platform.platform()}


def analyze_runs(serial_dir, runs, durations, modes):
    samples, results, errors = [], [], []
    for label, variant, _ in BUILDS:
        for mode, rounds in modes:
            for index in range(runs):
                name = f"{label}-{mode}-{index}"
                serial = serial_dir / f"{name}.log"
                entry = {"build": label, "mode": mode, "run": index,
                         "seconds": durations.get(name), "perf": None, "valid": False}
                try:
                    sample = metrics.read_sample(serial, variant=variant, mode=mode,
                                                 rounds=rounds, require_ready=True)
                except ValueError as error:
                    entry["error"] = str(error)
                    errors.append(str(error))
                else:
                    samples.append(sample)
                    entry.update(perf=sample, valid=True,
                                 sha256=hashlib.sha256(serial.read_bytes()).hexdigest())
                results.append(entry)
    return samples, results, errors


def describe_results(rows):
    by_config = {(row["variant"], row["mode"]): row for row in rows}
    lines = []
    for mode, _ in MODES:
        b1 = by_config["10", mode]
        w1 = by_config["0", mode]
        lines.append(
            f"- `{mode}`（B1 / W1）耗时中位数为 "
            f"{b1['ticks_median']} / {w1['ticks_median']} tick，P95 为 "
            f"{b1['ticks_p95']} / {w1['ticks_p95']} tick。"
            f"扫描槽数中位数为 {b1['scanned_median']} / {w1['scanned_median']}，"
            f"访问节点数中位数为 {b1['visits_median']} / {w1['visits_median']}，"
            f"实际置就绪次数中位数为 {b1['ready_median']} / {w1['ready_median']}。")
    return "\n".join(lines)


def timing_report(rows, environment):
    if not all("elapsed" in r for r in rows):
        return ""
    by_key = {(r["variant"], r["mode"]): r for r in rows}
    lines = ["## 客体稳态测量", "",
             "每格依次为跨启动中位数、P95、最小值和最大值。时间单位为客体 mtime 计数。",
             "每次预热 64 轮，逐轮核对序号。非空场景每次至少 1000 人次就绪。",
             "生产与确认为一轮，吞吐和通知频率均按每百万 mtime 计数计算。",
             "通知时间为持条件锁进入 lab_wake 至所有目标就绪并返回的总差除以通知数。",
             "开销未扣除。读时列取启动时 1024 次连续读数的平均间隔。",
             "最后一次状态快照的查询成本包含在窗口总长中，未计入通知耗时。",
             "", "|版本/负载|等待/背景/通道/间隔循环|窗口总长|单次通知均值|吞吐|通知频率|读时|",
             "|---|---|---|---|---|---|---|"]
    for row in rows:
        mode = row["mode"]
        params = "/".join(map(str, metrics.LOADS[mode]))
        values = [" / ".join(map(str, row[k])) for k in
                  ("elapsed", "notify", "rate", "frequency", "read")]
        lines.append(f"|{row['variant']}/{mode}|{params}|" + "|".join(values) + "|")
    lines.extend(["", "等待人数取预热结束时的睡眠快照。base、two、multi 改变等待者数，"
                  "two 和 dual 保持两人，分别共享一条数据通道和轮换两条数据通道，另有一条确认通道。"
                  "active 增加两个独立让出 CPU 的进程。gap 在发送前执行空转循环。"
                  "这些负载最多使用 6 个进程槽和 3 个静态通道。", ""])
    for v, name in (("10", "B1"), ("0", "W1")):
        if (v, "trace") in by_key:
            traced = by_key[v, "trace"]
            base = by_key[v, "base"]["elapsed"][0]
            diff = traced["elapsed"][0] - base
            rel = f"{100 * diff / base:+.2f}%" if base else "基数为零，比例不可计算"
            lines.append(f"- {name} 仅追踪就绪与调度，按 PID、代次和事件序号配对，"
                         f"有效 {traced['paired']}，遗漏 {traced['missed']}。"
                         f"各次延迟中位数和 P95 的中位数为 {traced['delay']} 和 {traced['tail']}。"
                         f"相对 base，开启追踪的窗口中位数差 {diff:+}（{rel}），不含导出。")
        sizes = environment.get("builds", {}).get(name, {}).get("sizes")
        if sizes:
            lines.append(f"- {name} 链接符号字节数，进程表 {sizes['proc_list']}，"
                         f"队列 {sizes['waitqs']}，等待锁 {sizes['wait_lock']}，"
                         f"通道 {sizes['channels']}，统计量 {sizes['counters']}，"
                         f"追踪数组 {sizes['recs']}。")
    lines.extend(["", "### 未见收益或退化的窗口", ""])
    slower = [mode for v, mode in by_key if v == "0" and
              by_key[v, mode]["elapsed"][0] >= by_key["10", mode]["elapsed"][0]]
    lines.append("W1 窗口中位数不低于 B1 的负载为 " + "、".join(slower) if slower
                 else "本批各负载的 W1 窗口中位数均小于 B1。")
    lines.append(f"仅比较对应批次的样本中位数。每组 {rows[0]['runs']} 次时 P95 取最大值，"
                 "模拟器调度、串口中断和计时本身都会引入波动。")
    return "\n".join(lines)


def write_report(report, rows, environment, serial_dir, *, offline, extended, runs):
    try:
        source = serial_dir.resolve().relative_to(ROOT).as_posix()
    except ValueError:
        source = serial_dir.resolve().as_posix()
    host = environment.get("host", "未记录宿主机版本")
    w1_env = environment.get("builds", {}).get("W1", {})
    compiler = w1_env.get("compiler", "未记录编译器版本")
    qemu = w1_env.get("qemu", "未记录 QEMU 版本")
    commit = w1_env.get("commit", "未记录")
    data_label = "归档串口离线重算" if offline else "本轮 QEMU 实测"
    selection = ("--extended " if extended else "") + f"--runs {runs}"
    mode_label = "扩展（九组）" if extended else "默认（solo、pair）"

    # Archived batches preserve the original Markdown for byte-for-byte comparison.
    history = "仅供理解旧口径，不与当前批次拼表。"


    doc = f"""# B1/W1 性能对照

数据批次：{data_label}，串口证据位于 `{source}/`。

构建提交 `{commit}`。

## 环境与方法

- {host}，{compiler}，{qemu}，单核 128 MiB，VirtIO 磁盘快照。
- W1（variant=0）使用等待队列唤醒。B1（variant=10）在同一实验接口中使用全进程表扫描（`-DLAB_B1_WAKEUP=1`）。
- 每个配置包含 {rows[0]['runs']} 次独立启动，每次使用新的 QEMU 磁盘快照，每份串口日志计为一个样本。
- `solo` 在同一进程内完成每轮的 produce 和 consume，通知时没有等待者。B1 每次通知扫描 32 个进程槽。
- `pair` 由父子进程经两个通道往返。ready 记录实际被置为 RUNNABLE 的次数。
- tick 分辨率约为 100 万个 CLINT 计时单位，按 QEMU virt 的 10 MHz 时基约为 0.1 秒客体时间。

## 本批结果（{data_label}）

{metrics.render_table(rows)}

{describe_results(rows)}

{timing_report(rows, environment)}

## 复算与边界

以下命令按本次实际使用的{mode_label}模式与 {runs} 次重复生成。在仓库根目录执行，每次实测写入独立的 logs 子目录。复算时使用同一组配置与次数。
```bash
python3 scripts/perf_lab.py {selection} --report /tmp/new.md
python3 scripts/perf_lab.py {selection} --serial-dir "$evidence" --report /tmp/recomputed.md


```

- 将 evidence 设为实测输出的 Performance evidence 目录。
- 随包的 tests/perf 为移植前的固定回归输入，不用于本版性能结论。
- 从本批次的 LAB_SIZE 行读取目标结构大小。B1 同样静态分配队列。
- 本机 QEMU virt 设备树 timebase-frequency 为 10000000。每次启动检查 1024 次读数不回退且整体有进展。时基异常、丢失事件或未配对仅作 UNVERIFIED，保留串口并拒绝覆盖有效报告。需在单调时钟和足够的追踪容量下重新采集。不同启动的调度、温度和宿主机负载未控制，不能推断硬件加速。

## 较早的历史归档（2026-12-07，repair 之前）

- 当时的耗时中位数（B1 / W1）为 `solo` 11 / 10 tick，`pair` 9 / 9 tick。pair 的 B1 扫描槽数和 W1 访问节点数中位数分别为 128000 和 3995。{history}
- 当前 W1 visits 计入遍历的节点，B1 统计 proc_wakeup_on 实际唤醒的人次。

## 解释限制

- scanned 衡量 B1 检查的进程槽，visits 衡量 W1 检查的等待节点。两个计数用于比较检查对象的数量，耗时比较使用表中的 tick。
- tick 适用于同环境下的粗粒度比较。中位数相同表示本批样本在该指标上打平。
- 结果对应单核、缓冲区容量为 1 的上述实验条件。
"""
    report.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(
            dir=report.parent, prefix=f".{report.name}.", delete=False) as temp:
        staged = Path(temp.name)
    try:
        staged.write_text(doc, encoding="utf-8", newline="\n")
        staged.replace(report)
    finally:
        staged.unlink(missing_ok=True)
    print(report)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--extended", action="store_true")
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--timeout", type=float, default=180)
    parser.add_argument("--serial-dir", type=Path,
                        help="analyze existing B1/W1 run logs without builds or QEMU")
    parser.add_argument("--report", type=Path, help="output Markdown path (default: new directory in logs/)")
    args = parser.parse_args()
    if args.runs < 1 or args.timeout <= 0:
        parser.error("--runs and --timeout must be positive")

    modes = EXTENDED if args.extended else MODES
    offline = args.serial_dir is not None
    try:
        if offline:
            evidence = args.serial_dir
            durations = {}
        else:
            logs = ROOT / "logs"
            logs.mkdir(exist_ok=True)
            evidence = Path(tempfile.mkdtemp(prefix="perf-evidence-", dir=logs))
            print(f"Performance evidence: {evidence}", flush=True)
            durations, environment = run_experiments(evidence, args.runs, args.timeout, modes)
            (evidence / "environment.json").write_text(
                json.dumps(environment, indent=2, ensure_ascii=False), encoding="utf-8")

        samples, results, errors = analyze_runs(evidence, args.runs, durations, modes)
        if not offline:
            (evidence / "results.json").write_text(
                json.dumps(results, indent=2, ensure_ascii=False), encoding="utf-8")
            for entry in results:
                print(entry, flush=True)
        if errors:
            for error in errors:
                print(error, file=sys.stderr)
            return 1

        if args.extended and not all("elapsed" in s for s in samples):
            raise ValueError("extended batch missing timing fields")
        rows = metrics.summarize(samples)
        if offline:
            metadata = evidence / "environment.json"
            environment = {}
            if metadata.exists():
                environment = json.loads(metadata.read_text(encoding="utf-8"))
        else:
            metrics.write_outputs(rows, evidence / "metrics.md")
        report = args.report
        if report is None:
            logs = ROOT / "logs"
            logs.mkdir(exist_ok=True)
            directory = Path(tempfile.mkdtemp(prefix="perf-report-", dir=logs)) if offline else evidence
            report = directory / "performance.md"
        write_report(report, rows, environment, evidence, offline=offline,
                     extended=args.extended, runs=args.runs)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
