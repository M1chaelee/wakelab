#!/usr/bin/env python3
"""构建 M1 教学错误变体并确认预期的失败特征（EXPECTED_FAILURE）。

- 负对照：默认 W1 构建运行 lab_m1 的修正版场景，必须通过且不出现 M1 标记。
- variant 1：过期条件判断导致的丢失唤醒
   期望标记 M1_STALE_DETECTED，且事件顺序为 CONDITION_CHECK(a0=0) -> PRODUCE -> WAIT_ENQUEUE，
   通知时 WAKE_ATTEMPT 的 a0=0（消费者尚未登记）。
- variant 2：唤醒后不复查条件
   期望标记 M1_DOUBLE_CONSUME，且恰好 1 次 PRODUCE、2 次 WAKE_READY、2 次 CONSUME。

每个变体默认独立启动 3 次；只有每次都复现才算通过。
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
sys.path.insert(0, str(ROOT / "tools"))
import check_lab  # noqa: E402
from check_lab import identity

VARIANTS = [
    (1, "M1_STALE_DETECTED"),
    (2, "M1_DOUBLE_CONSUME"),
]


def build_variant(flag=None):
    command = ["bash", str(ROOT / "scripts/build.sh")]
    if flag:
        command.append(flag)
    process = subprocess.run(command, capture_output=True, text=True, check=True)
    lines = [line for line in process.stdout.splitlines() if line.strip()]
    return Path(lines[-1].strip())


def reproduced(variant, markers, events):
    if markers["m1_stale_not_reproduced"] or markers["m1_double_not_reproduced"]:
        return False
    values = (markers["m1_stale_values"], markers["m1_double_values"])
    flags = (markers["m1_stale_detected"], markers["m1_double_consume"])
    if values != flags or flags != ((1, 0) if variant == 1 else (0, 1)):
        return False
    chain = [e for e in events if e["ev"] not in (7, 9)]
    if any(e["q"] != 0 or min(identity(e)) <= 0 for e in chain):
        return False
    if variant == 1:
        if [e["ev"] for e in chain] != [1, 4, 5, 2, 3]:
            return False
        check, produce, wake, enqueue, sleep = chain
        return (check["a0"] == wake["a0"] == 0 and produce["a0"] == 7
                and identity(check) == identity(enqueue) == identity(sleep)
                and identity(produce) == identity(wake) != identity(check)
                and (enqueue["a0"], enqueue["a1"]) == identity(check))

    if [e["ev"] for e in chain] != [1, 2, 3, 1, 2, 3, 4, 5, 6, 6, 8, 8]:
        return False
    children = {identity(chain[0]), identity(chain[3])}
    for i in (0, 3):
        check, enqueue, sleep = chain[i:i+3]
        if (check["a0"] or identity(check) != identity(enqueue)
                or identity(check) != identity(sleep)
                or (enqueue["a0"], enqueue["a1"]) != identity(check)):
            return False
    produce, wake = chain[6:8]
    return (len(children) == 2 and identity(produce) == identity(wake) not in children
            and produce["a0"] == 30 and wake["a0"] == 2
            and {identity(e) for e in chain[8:10]} == children
            and {identity(e) for e in chain[10:]} == children
            and [(e["a0"], e["a1"]) for e in chain[10:]] == [(30, 1), (30, 2)])


def run_case(work, case_dir, tag, serial_tmp, timeout, variant, index=0):
    case_dir.mkdir(parents=True, exist_ok=True)
    label = f"M1-{variant}" if variant else "W1"
    env = check_lab.environment(work, label)
    check_lab.write_initcode(work, "lab_m1", ("", "", ""))
    (work / "target/kernel/proc/proc.o").unlink(missing_ok=True)
    with (case_dir / "build.log").open("wb") as log:
        subprocess.run(["make", "-j1", "build"], cwd=work,
                       stdout=log, stderr=subprocess.STDOUT, check=True)
    return check_lab.run_case(
        work, case_dir, serial_tmp / f"{tag}.log", env, tag, "lab_m1", timeout,
        "expected_failure" if variant else "fixed_trace", index,
        (lambda m, e: reproduced(variant, m, e)) if variant else None)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--runs", type=int, default=3)
    parser.add_argument("--timeout", type=float, default=120)
    args = parser.parse_args()

    if args.runs < 1 or args.timeout <= 0:
        parser.error("runs and timeout must be positive")
    (ROOT / "logs").mkdir(exist_ok=True)
    evidence = Path(tempfile.mkdtemp(prefix="m1-evidence-", dir=ROOT / "logs"))
    serial_tmp = Path(tempfile.mkdtemp(
        prefix="m1-serial-", dir=os.environ.get("TMPDIR", "/tmp")))
    env = None
    variant_envs = {}
    results = []

    try:
        # 负对照：修正版必须通过，且不能出现 M1 标记
        work = build_variant()
        env = check_lab.environment(work)
        try:
            results.append(run_case(work, evidence / "control", "control_fixed",
                                    serial_tmp, args.timeout, 0))
            print(results[-1], flush=True)
        finally:
            shutil.rmtree(work, ignore_errors=True)

        for variant, marker_text in VARIANTS:
            work = build_variant(f"--m1={variant}")
            variant_envs[f"variant{variant}"] = check_lab.environment(
                work, kernel_version=f"M1-{variant}")
            try:
                passed = 0
                for index in range(args.runs):
                    case_dir = evidence / f"variant{variant}" / f"run{index}"
                    run = run_case(work, case_dir, f"variant{variant}-run{index}",
                                   serial_tmp, args.timeout, variant, index)
                    if run["status"] == "EXPECTED_FAILURE":
                        passed += 1
                result = {
                    "case": f"m1_variant{variant}",
                    "status": ("EXPECTED_FAILURE"
                               if passed == args.runs else "FAIL"),
                    "runs": args.runs,
                    "reproduced": passed,
                    "marker": marker_text,
                }
                results.append(result)
                print(result, flush=True)
            finally:
                shutil.rmtree(work, ignore_errors=True)
    finally:
        shutil.rmtree(serial_tmp, ignore_errors=True)
        (evidence / "results.json").write_text(
            json.dumps(results, indent=2, ensure_ascii=False), encoding="utf-8")
        (evidence / "manifest.json").write_text(
            json.dumps({"suite": "check_m1", "variants": [v[0] for v in VARIANTS],
                        "runs_per_variant": args.runs,
                        "environment": env,
                        "variant_environments": variant_envs},
                       indent=2, ensure_ascii=False), encoding="utf-8")
        print(evidence)

    ok = (len(results) == 1 + len(VARIANTS)
          and results[0]["status"] == "PASS"
          and all(r["status"] == "EXPECTED_FAILURE" for r in results[1:]))
    raise SystemExit(0 if ok else 1)


if __name__ == "__main__":
    main()
