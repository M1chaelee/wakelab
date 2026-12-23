#!/usr/bin/env python3
"""重复关键交错若干次，每次使用新的 QEMU 快照并统计通过率。

覆盖 T02（消费者先等）、T04（两消费者一元素）、T05（双队列隔离）、
T08（槽位复用）以及 M1 修正版的两个消费者路径。
"""
import argparse
import json
import hashlib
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


CASES = [
    ("t02", "lab_t01_t02"),
    ("t04", "lab_t04"),
    ("t05", "lab_t05"),
    ("t08", "lab_t08"),
    ("m1_fixed", "lab_m1"),
]


def build():
    process = subprocess.run(["bash", str(ROOT / "scripts/build.sh")],
                             capture_output=True, text=True, check=True)
    lines = [line for line in process.stdout.splitlines() if line.strip()]
    return Path(lines[-1].strip())


def verify(evidence, count):
    """每条汇总须唯一指向同次启动的原始证据。"""
    groups = json.loads((evidence / "results.json").read_text())
    if [(g["case"], g["program"]) for g in groups] != CASES:
        raise ValueError("stress group mismatch")
    expected = set()
    for g in groups:
        if g["runs"] != count or len(g["records"]) != count:
            raise ValueError("stress run count mismatch")
        failures = []
        for index, record in enumerate(g["records"]):
            path = evidence / g["case"] / f"run{index}"
            serial = path / "serial.log"
            expected.add(serial)
            manifest = json.loads((path / "manifest.json").read_text())
            verdict = json.loads((path / "verdict.json").read_text())
            if (path != evidence / record["path"] or manifest["run"] != index
                    or manifest["case"] != g["case"] or manifest["program"] != g["program"]
                    or manifest["variant"] != record["variant"] or record["run"] != index
                    or manifest["serial_sha256"] != hashlib.sha256(serial.read_bytes()).hexdigest()
                    or any(verdict[k] != v for k, v in record.items() if k != "path")
                    or not (path / "report.html").is_file()):
                raise ValueError(f"stress evidence mismatch: {path}")
            if record["status"] != "PASS":
                failures.append(index)
        if g["failed"] != failures or g["passed"] != count - len(failures):
            raise ValueError("stress summary mismatch")
    if set(evidence.rglob("serial.log")) != expected:
        raise ValueError("unexpected stress serials")
    print(f"verified {len(expected)} serials")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--runs", type=int, default=20)
    parser.add_argument("--timeout", type=float, default=90)
    parser.add_argument("--verify", type=Path, help="verify an existing stress directory")
    args = parser.parse_args()

    if args.runs < 1 or args.timeout <= 0:
        parser.error("runs and timeout must be positive")
    if args.verify:
        verify(args.verify, args.runs)
        return
    (ROOT / "logs").mkdir(exist_ok=True)
    evidence = Path(tempfile.mkdtemp(prefix="stress-evidence-", dir=ROOT / "logs"))
    serial_tmp = Path(tempfile.mkdtemp(
        prefix="stress-serial-", dir=os.environ.get("TMPDIR", "/tmp")))
    results = []
    work = build()

    try:
        env = check_lab.environment(work, "W1")
        for name, program in CASES:
            check_lab.write_initcode(work, program, ("", "", ""))
            (work / "target/kernel/proc/proc.o").unlink(missing_ok=True)
            with (evidence / f"{name}-build.log").open("wb") as log:
                subprocess.run(["make", "-j1", "build"], cwd=work,
                               stdout=log, stderr=subprocess.STDOUT, check=True)

            passed = 0
            failures = []
            records = []
            for index in range(args.runs):
                serial = serial_tmp / f"{name}-{index}.log"
                relative = f"{name}/run{index}"
                run = check_lab.run_case(work, evidence / relative, serial, env, name,
                                         program, args.timeout,
                                         {"t08": "pass_t08", "m1_fixed": "fixed_trace"}.get(name, "pass"),
                                         index)
                records.append(dict(run, path=relative))
                if run["status"] == "PASS":
                    passed += 1
                else:
                    failures.append(index)

            result = {
                "case": name,
                "program": program,
                "runs": args.runs,
                "passed": passed,
                "failed": failures,
            }
            print(result, flush=True)
            results.append(dict(result, records=records))
    finally:
        shutil.rmtree(work, ignore_errors=True)
        shutil.rmtree(serial_tmp, ignore_errors=True)
        (evidence / "results.json").write_text(
            json.dumps(results, indent=2, ensure_ascii=False), encoding="utf-8")
        print(evidence)

    verify(evidence, args.runs)
    ok = len(results) == len(CASES) and all(
        r["passed"] == r["runs"] for r in results)
    raise SystemExit(0 if ok else 1)


if __name__ == "__main__":
    main()
