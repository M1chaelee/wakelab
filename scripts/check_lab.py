#!/usr/bin/env python3
"""Run WakeLab lab regressions (T01-T10 + M1 修正版) in fresh QEMU snapshots.

用法：
    work=$(bash scripts/build.sh)
    python3 scripts/check_lab.py "$work"

每个用例使用新的磁盘快照；默认入口被替换为待测程序，测试结束后恢复。
证据包保存到 logs/lab-evidence-*/，含串口、事件、判定、清单与 HTML 报告。
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import lablog  # noqa: E402

INITCODE = """#include "sys.h"
int main()
{{
    char path[] = "./{prog}";
    char arg0[] = "{prog}";
    char arg1[] = "{a1}";
    char arg2[] = "{a2}";
    char arg3[] = "{a3}";
    char *argv[] = {{arg0, arg1, arg2, arg3, 0}};
    int pid = syscall(SYS_fork);
    if (pid < 0)
        syscall(SYS_exit, 1);
    if (pid == 0) {{
        int ret = (int)syscall(SYS_exec, path, argv);
        if (ret != 0)
            syscall(SYS_exit, 2);
    }}
    unsigned int exit_state = 1;
    int wait_ret = (int)syscall(SYS_wait, &exit_state);
    if (wait_ret != pid)
        exit_state = 0xdead;   /* 没有等待到目标子进程时不得判成功 */
    char ok[] = "\\n======== test sucess ========\\n";
    char bad[] = "\\n======== test fail   ========\\n";
    if (exit_state == 0)
        syscall(SYS_write, 1, sizeof(ok), ok);
    else
        syscall(SYS_write, 1, sizeof(bad), bad);
    while (1);
    return 0;
}}
"""

CASES = [
    # name, program, (a1, a2, a3), expectation, timeout
    ("t01_t02", "lab_t01_t02", ("", "", ""), "pass", 90),
    ("t03_t06", "lab_t03_t06", ("", "", ""), "pass_t06", 90),
    ("t04", "lab_t04", ("", "", ""), "pass", 90),
    ("t05", "lab_t05", ("", "", ""), "pass", 90),
    ("t07", "lab_t07", ("", "", ""), "pass", 120),
    ("t08", "lab_t08", ("", "", ""), "pass_t08", 90),
    ("t09", "lab_t09", ("", "", ""), "pass", 90),
    ("demo", "lab_demo", ("", "", ""), "pass_with_trace", 90),
    ("t10", "lab_t10", ("", "", ""), "incomplete_trace", 150),
    ("m1_fixed", "lab_m1", ("", "", ""), "fixed_trace", 90),
]

STOP_MARKERS = (b"test sucess", b"test fail", b"LAB_FAIL", b"panic!")


def command_output(command, cwd=None):
    return subprocess.run(command, capture_output=True, text=True,
                          cwd=cwd).stdout.strip()


VERSIONS = {"-DLAB_LESSON=2": (0, "W1-L2"), "-DLAB_LESSON=3": (0, "W1-L3"),
            "": (0, "W1"), "-DLAB_B1_WAKEUP=1": (10, "B1"),
            "-DLAB_M1_VARIANT=1": (1, "M1-1"), "-DLAB_M1_VARIANT=2": (2, "M1-2"),
            "-Wno-error=implicit-function-declaration": (0, "W1")}


def environment(work, kernel_version=None):
    data = (work / "build-config.mk").read_bytes()
    if hashlib.sha256(data).hexdigest() != (work / "build-config.sha256").read_text().split()[0]:
        raise ValueError("VERSION_MISMATCH: build-config.mk changed after initial build")
    config = data.decode().strip()
    prefix = "EXTRA_CFLAGS :="
    if not config.startswith(prefix) or config[len(prefix):].strip() not in VERSIONS:
        raise ValueError(f"invalid build-config.mk: {config}")
    variant, label = VERSIONS[config[len(prefix):].strip()]
    if kernel_version and kernel_version != label:
        raise ValueError(f"variant mismatch: expected {kernel_version}, got {label}")
    commit = (work / "source.commit").read_text().strip()
    exported = work / "SOURCE_COMMIT"
    if exported.exists() and re.findall(r"^source_commit=(.+)$", exported.read_text(), re.M) != [commit]:
        raise ValueError("SOURCE_COMMIT mismatch")
    status = (work / "worktree-status.txt").read_text().strip()
    if not re.fullmatch("[0-9a-f]{40}", commit):
        if commit != "unknown" or status != "exported-tree" or exported.exists():
            raise ValueError("invalid source.commit")
    return {
        "commit": commit, "variant": variant, "build_config": config,
        "source_sha256": (work / "source.sha256").read_text().strip(),
        "source_patch_sha256": (work / "source.patch.sha256").read_text().strip(),
        "worktree_dirty": status not in ("", "exported-tree"),
        "compiler": command_output(["riscv64-linux-gnu-gcc", "--version"]).splitlines()[0],
        "qemu": command_output(["qemu-system-riscv64", "--version"]).splitlines()[0],
        "cpus": 1,
        "memory": "128M",
        "trace_capacity": 4096,
        "kernel_version": label,
    }


def write_initcode(work, prog, args):
    source = INITCODE.format(prog=prog, a1=args[0], a2=args[1], a3=args[2])
    (work / "src/user/initcode.c").write_text(source, encoding="utf-8")


def run_qemu(work, serial, timeout, *, details=False):
    stop = "TIMEOUT"
    start = time.monotonic()
    with serial.open("wb") as log:
        process = subprocess.Popen(
            ["bash", str(ROOT / "scripts/run.sh"), str(work)],
            stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT)
        try:
            while time.monotonic() - start < timeout:
                data = serial.read_bytes() if serial.exists() else b""
                if any(marker in data for marker in STOP_MARKERS):
                    stop = "MARKER"
                    break
                if process.poll() is not None:
                    stop = "QEMU_EXIT"
                    break
                time.sleep(0.1)
        finally:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
    seconds = round(time.monotonic() - start, 3)
    return (seconds, stop) if details else seconds


def identity(e):
    return e["pid"], e["gen"]


def demo_order(events, variant, lesson2=False):
    """Validate the one-channel 42 handoff, allowing extra dispatches and checkpoints."""
    path = [e for e in events if e["ev"] not in (7, 9, 10)]
    queued = variant == 0
    expected = ([1, 1] if lesson2 else [1]) + ([2] if queued else []) + [3, 4, 5, 6, 1, 8]
    if [e["ev"] for e in path] != expected or any(e["q"] != 0 for e in path):
        return False
    sleep, produce, notify, ready, recheck, consume = path[-6:]
    reader, writer = identity(sleep), identity(produce)
    if (reader == writer or min(*reader, *writer) <= 0 or identity(notify) != writer
            or any(identity(e) != reader for e in path[:-6] + [ready, recheck, consume])):
        return False
    if queued and (path[-7]["a0"], path[-7]["a1"]) != reader:
        return False
    if (any(e["a0"] != 0 for e in path[:-6] if e["ev"] == 1)
            or notify["a0"] != int(queued) or recheck["a0"] != 1
            or produce["a0"] != 42 or consume["a0"] != 42
            or sleep["st"] != 3 or ready["st"] != 1):
        return False
    return resumed(events, sleep, ready, recheck)


def resumed(events, sleep, ready, recheck):
    """A reader can be dispatched more than once before it reacquires the lock."""
    reader = identity(sleep)
    if not (sleep["seq"] < ready["seq"] < recheck["seq"] and
            reader == identity(ready) == identity(recheck) and
            sleep["st"] == 3 and ready["st"] == 1):
        return False
    dispatches = [e for e in events if e["ev"] == 7 and identity(e) == reader
                  and sleep["seq"] < e["seq"] < recheck["seq"]]
    return bool(dispatches) and all(e["seq"] > ready["seq"] and e["st"] == 2
                                    for e in dispatches)


def fixed_order(events, variant, lesson2=False):
    """Verify both handoffs on channel 0 without fixing which child wins."""
    # Ignore dispatches, exits and lesson checkpoints when matching channel operations.
    path = [e for e in events if e["ev"] not in (7, 9, 10)]
    if variant not in (0, 10) or any(e["q"] != 0 for e in path):
        return False
    transfers = [e for e in path if e["ev"] in (4, 5, 6, 8)]
    if [e["ev"] for e in transfers] != [4, 5, 6, 6, 8, 4, 5, 6, 8]:
        return False
    first, notify, a, b, take30, second, again, last, take31 = transfers
    writer, winner, loser = map(identity, (first, take30, take31))
    if (len({writer, winner, loser}) != 3 or min(*writer, *winner, *loser) <= 0
            or any(identity(e) != writer for e in (notify, second, again))
            or not first["a0"] == take30["a0"] == 30
            or not second["a0"] == take31["a0"] == 31
            or {identity(a), identity(b)} != {winner, loser} or identity(last) != loser):
        return False
    # A notification belongs to the producer, and the two consumption totals
    # must advance from 1 to 2.  Without these checks a complete trace with a
    # changed producer generation or a frozen consumption count still passed.
    if (notify["a0"], again["a0"]) != ((2, 1) if variant == 0 else (0, 0)):
        return False
    if (first["a1"], take30["a1"], second["a1"], take31["a1"]) != (1, 1, 2, 2):
        return False

    # Only W1 enqueues. Lesson 2 checks once more on entry to lesson_resume.
    wait = [2, 3] if variant == 0 else [3]
    start = ([1, 1] if lesson2 else [1]) + wait
    if any(e["ev"] not in range(1, 9)
           or (e["ev"] in (1, 2, 3) and identity(e) not in (winner, loser))
           or (e["ev"] == 2 and (e["a0"], e["a1"]) != identity(e)) for e in path):
        return False
    for reader in (winner, loser):
        steps = [e for e in path if identity(e) == reader]
        retry = [6, 1] + wait if reader == loser else []
        if [e["ev"] for e in steps] != start + retry + [6, 1, 8]:
            return False
        initial = steps[:len(start)]
        if initial[-1]["seq"] >= first["seq"] or any(
                e["a0"] != 0 for e in initial if e["ev"] == 1):
            return False
        if reader == loser:
            ready, empty = steps[len(start):len(start) + 2]
            if (empty["a0"] != 0 or not take30["seq"] < empty["seq"]
                    or steps[-4]["seq"] >= second["seq"]
                    or not resumed(events, initial[-1], ready, empty)):
                return False
        sleep, ready, check, _ = steps[-4:]
        if check["a0"] != 1 or not resumed(events, sleep, ready, check):
            return False
    return True


def window_order(events):
    path = [e for e in events if e["q"] == 2]
    return ([e["ev"] for e in path] == [1, 4, 5, 1, 10, 8]
            and [e["a0"] for e in path] == [0, 77, 0, 1, 0xE202, 77]
            and path[4]["a1"] == 0 and identity(path[0]) != identity(path[1])
            and identity(path[2]) == identity(path[1])
            and all(e["pid"] > 0 and e["gen"] > 0 for e in path)
            and path[1]["a1"] == path[5]["a1"] == 1
            and all(identity(e) == identity(path[0]) for e in path[3:]))


def judge(expectation, verdict, events, lesson2=False):
    markers = verdict["markers"]
    variant = verdict["variant"]
    success = markers["test_sucess"] >= 1
    failed = (markers["test_fail"] >= 1 or markers["panic"] >= 1
              or bool(markers["lab_fail"]))

    if expectation == "pass":
        ok = success and not failed and markers["waitq_selftest"] >= 1
    elif expectation == "fixed_trace":
        ok = verdict["complete"] and fixed_order(events, variant, lesson2)
    elif expectation == "window_trace":
        ok = verdict["complete"] and window_order(events)
    elif expectation == "pass_t06":
        # T06 额外要求真实等待者摘链后重复通知的断言标记
        ok = (success and not failed
              and markers["waitq_selftest"] >= 1
              and markers["t06_repeat_ok"] >= 1)
    elif expectation == "pass_t08":
        # T08 额外要求真实入队/唤醒/回收后的槽位复用断言标记
        ok = (success and not failed
              and markers["waitq_selftest"] >= 1
              and markers["t08_slot_reuse_ok"] >= 1)
    elif expectation == "pass_with_trace":
        # 完整轨迹必须真的有内容，且包含登记与唤醒事件
        ok = (success and not failed
              and markers["waitq_selftest"] >= 1
              and verdict["trace_present"]
              and verdict["complete"] is True
              and verdict["records_received"] > 0
              and demo_order(events, variant, lesson2))
    elif expectation == "incomplete_trace":
        # 不完整必须仅由 dropped>0 造成：序号/数量/结束标记都要正确
        ok = (success and not failed
              and markers["waitq_selftest"] >= 1
              and markers["trace_overflow"] >= 1
              and verdict["trace_present"]
              and verdict["dropped"] > 0
              and verdict["complete"] is False
              and not verdict["errors"]
              and verdict["count"] == verdict["records_received"])
    else:
        ok = False

    if success and markers["test_fail"] == 0 and markers["panic"] == 0 \
            and not markers["lab_fail"]:
        status = "PASS" if ok else "FAIL"
    else:
        status = "FAIL"
    return status


def save_json(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2), encoding="utf-8")


def run_case(work, case_dir, serial, env, name, prog, timeout, expectation,
             index=0, validator=None, args=("", "", "")):
    case_dir.mkdir(parents=True, exist_ok=True)
    seconds, stop = run_qemu(work, serial, timeout, details=True)
    shutil.copyfile(serial, case_dir / "serial.log")
    verdict, events = lablog.parse_serial(serial)
    markers = verdict["markers"]
    expected = env["variant"]
    lesson = env["kernel_version"]
    if lesson == "W1-L2" and prog == "lab_t01_t02":
        expectation = "window_trace"
    requested = expectation in ("pass_with_trace", "incomplete_trace", "expected_failure",
                                "fixed_trace", "window_trace")
    if not verdict["begin_line"]:
        verdict["variant"] = expected
    if requested and not verdict["trace_present"]:
        verdict["trace_status"] = "INCOMPLETE"
    tags = {"lab_t01_t02": ["T01_OK", "T02_OK"],
            "lab_t03_t06": ["T03_OK", "T06_REPEAT_OK"]}.get(prog, [])
    subtests = {tag.split("_")[0]: "PASS" if tag in markers["subtests"] else "FAIL"
                for tag in tags}
    if markers["panic"]:
        status = "PANIC"
    elif stop != "MARKER":
        status = stop
    elif markers["kernel_variants"] != [expected] or (
            verdict["begin_line"] and verdict["variant"] != expected):
        status = "VERSION_MISMATCH"
    elif (markers["test_sucess"] != 1 or markers["test_fail"] or markers["lab_fail"]
          or markers["waitq_selftest"] != 1 or "FAIL" in subtests.values()):
        status = "PROGRAM_FAILURE"
    elif verdict["errors"] or (requested and not verdict["complete"]
                               and expectation != "incomplete_trace"):
        status = "TRACE_INCOMPLETE"
    elif validator:
        status = "EXPECTED_FAILURE" if validator(markers, events) else "FAIL"
    elif any(value for key, value in markers.items() if key.startswith("m1_")):
        status = "FAIL"
    else:
        status = judge(expectation, verdict, events, lesson == "W1-L2")
    if status == "PASS" and lesson == "W1-L2" and prog == "lab_m1":
        calls = [e["a1"] for e in events if e["ev"] == 10 and e["a0"] == 0xE202]
        if calls != [1, 2]:
            status = "LESSON_SLEEP_COUNT"
    if status == "PASS" and lesson == "W1-L3":
        raw = serial.read_bytes().replace(b"XSR", b"")
        if b"L3_AUDIT healthy=1 mixed=1 duplicate=1 restored=1" not in raw:
            status = "LESSON_AUDIT_FAILURE"
        elif prog == "lab_t04" and b"L3_PROBE_OK" not in raw:
            status = "LESSON_PROBE_FAILURE"
    manifest = dict(case=name, program=prog, args=args, variant=expected, run=index,
                    expectation=expectation, timeout_seconds=timeout, environment=env,
                    kernel_sha256=hashlib.sha256((work / "target/kernel/kernel-qemu.elf").read_bytes()).hexdigest(),
                    serial_sha256=hashlib.sha256(serial.read_bytes()).hexdigest(),
                    optimization="-O", random_seed=None,
                    trace_mode="disabled-in-hot-loop" if name == "t07" else "enabled")
    save_json(case_dir / "manifest.json", manifest)
    (case_dir / "events.jsonl").write_text(
        "".join(json.dumps(e, separators=(",", ":")) + "\n" for e in events), encoding="utf-8")
    result = dict(case=name, run=index, variant=expected, status=status, seconds=seconds,
                  complete=verdict["complete"], trace_status=verdict["trace_status"],
                  dropped=verdict["dropped"], subtests=subtests)
    verdict["trace_variant"] = verdict["variant"] if verdict["begin_line"] else None
    verdict.update(result)
    save_json(case_dir / "verdict.json", verdict)
    report = subprocess.run([sys.executable, str(ROOT / "tools/report.py"), str(case_dir)],
                            capture_output=True, text=True)
    if report.returncode or not (case_dir / "report.html").is_file():
        result.update(status="REPORT_FAILURE", report_error=report.stderr, program_status=status)
        verdict.update(result)
        save_json(case_dir / "verdict.json", verdict)
    return result


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("build", type=Path)
    parser.add_argument("--cases", nargs="*", default=None)
    parser.add_argument("--timeout-scale", type=float, default=1.0)
    args = parser.parse_args()

    if args.timeout_scale <= 0:
        parser.error("timeout scale must be positive")
    if args.cases and set(args.cases) - {c[0] for c in CASES}:
        parser.error("unknown test case")
    work = args.build.resolve()
    (ROOT / "logs").mkdir(exist_ok=True)
    try:
        env = environment(work)
    except ValueError as error:
        parser.error(str(error))
    if env["variant"] not in (0, 10):
        parser.error("use check_m1.py for teaching variants")
    evidence = Path(tempfile.mkdtemp(prefix="lab-evidence-", dir=ROOT / "logs"))
    # 串口先写到本机临时目录：共享盘（vmhgfs）逐次小写入非常慢，
    # 大段事件导出若直接落在 logs/ 会把 T10 拖到超时。
    serial_tmp = Path(tempfile.mkdtemp(
        prefix="lab-serial-", dir=os.environ.get("TMPDIR", "/tmp")))
    original = (work / "src/user/initcode.c").read_text(encoding="utf-8")
    selected = [c for c in CASES if not args.cases or c[0] in args.cases]
    results = []

    try:
        for name, prog, cargs, expectation, timeout in selected:
            case_dir = evidence / name
            case_dir.mkdir(parents=True, exist_ok=True)
            write_initcode(work, prog, cargs)
            (work / "target/kernel/proc/proc.o").unlink(missing_ok=True)
            with (case_dir / "build.log").open("wb") as log:
                subprocess.run(["make", "-j1", "build"], cwd=work,
                               stdout=log, stderr=subprocess.STDOUT, check=True)

            local_serial = serial_tmp / f"{name}.log"
            result = run_case(work, case_dir, local_serial, env, name, prog,
                              timeout * args.timeout_scale, expectation, args=cargs)
            results.append(result)
            print(result, flush=True)
    finally:
        (work / "src/user/initcode.c").write_text(original, encoding="utf-8")
        (work / "target/kernel/proc/proc.o").unlink(missing_ok=True)
        (evidence / "results.json").write_text(
            json.dumps(results, indent=2, ensure_ascii=False), encoding="utf-8")
        (evidence / "manifest.json").write_text(
            json.dumps({
                "suite": "check_lab",
                "cases": [case[0] for case in selected],
                "environment": env,
            }, indent=2, ensure_ascii=False), encoding="utf-8")
        shutil.rmtree(serial_tmp, ignore_errors=True)
        print(evidence, flush=True)
        restore_log = evidence / "restore-build.log"
        with restore_log.open("wb") as log:
            restored = subprocess.run(["make", "-j1", "build"], cwd=work,
                                      stdout=log, stderr=subprocess.STDOUT)
        save_json(evidence / "restore.json", {"returncode": restored.returncode})
        if restored.returncode:
            raise SystemExit(f"RESTORE_FAILURE: see {restore_log}")

    raise SystemExit(0 if results and all(r["status"] == "PASS" for r in results) else 1)


if __name__ == "__main__":
    main()
