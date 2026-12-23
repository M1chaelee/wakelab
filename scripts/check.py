#!/usr/bin/env python3
"""Run course regressions in fresh single-core QEMU snapshots."""
import argparse
import hashlib
import check_lab
import json
import re
import struct
from pathlib import Path
import subprocess
import tempfile
import time


def device_map(image):
    # mkfs 课程格式，小端，根目录和 /dev 均只使用首块。
    with image.open("rb") as disk:
        sb = struct.unpack("<12I", disk.read(48))
        block, first_inode = sb[1], sb[6]

        def inode(number):
            disk.seek(first_inode * block + number * 64)
            return struct.unpack("<4H14I", disk.read(64))

        def entries(number):
            info = inode(number)
            if info[0] != 1 or info[4] > block:
                raise ValueError("invalid directory")
            disk.seek(info[5] * block)
            names = {}
            for raw, num in struct.iter_unpack("<60sI", disk.read(info[4])):
                name = raw.split(b"\0")[0].decode()
                if name in names:
                    raise ValueError(f"duplicate entry {name}")
                names[name] = num
            return names

        dev = entries(0)["dev"]
        nodes = entries(dev)
        if nodes.pop(".") != dev or nodes.pop("..") != 0:
            raise ValueError("invalid /dev links")
        expected = ("stdin", "stdout", "stderr", "zero", "null", "gpt0")
        if set(nodes) != set(expected):
            raise ValueError(f"unexpected /dev entries {nodes}")
        for major, name in enumerate(expected, 2):
            if inode(nodes[name])[:2] != (2, major):
                raise ValueError(f"invalid device {name}, expected major {major}")
        return nodes


ECHO = b"WakeLab stdin 42"
QUESTIONS = (b"Hello", b"Guess who I am", b"How many free memory left", b"Good job")
FAILURE_MARKERS = (b"panic!", b"test fail", b"BASELINE_FAIL", b"[TRAP_USER] Page fault:")
INPUTS = {
    "test_1": [(b"INPUT: ", ECHO)],
    "test_4": [(b"Q%d:" % i, question) for i, question in enumerate(QUESTIONS, 1)],
}
REPLIES = (rb"Hi, I am gpt0!", rb"Your procid is [1-9]\d* and name is test_4\.",
           rb"We have \d+ free pages in kernel space, \d+ free pages in user space!",
           rb"Thanks for your kind words!")


def replies_ok(data):
    pos = 0
    for i, pattern in enumerate(REPLIES, 1):
        match = re.search(rb"Q%d:[^\n]*\n\s*A%d:\s*" % (i, i) + pattern, data[pos:])
        if not match:
            return False
        pos += match.end()
    return (b"ZERO_OK bytes=128" in data and b"NULL_OK write=128 read=0" in data
            and b"Sorry," not in data)


def course_output_ok(case, data, sent):
    # Keep NULs visible here. A pointer-sized write can truncate a long name
    # (test_baseline) or append bytes after a short argument.
    name = case.encode()
    launch = b"run ./" + name + b" " + name + b" 111 222 333"
    if [line for line in data.splitlines() if line.startswith(b"run ./")] != [launch]:
        return False
    if sent != len(INPUTS.get(case, ())):
        return False
    if case == "test_1":
        # UART and console editing can both echo keystrokes. Check the two
        # application writes separately from that noisy input line.
        prompt = (b"get 4 argument:\narg 0 = test_1\narg 1 = 111\n"
                  b"arg 2 = 222\narg 3 = 333\nINPUT: ")
        _, found, rest = data.partition(prompt)
        return bool(found) and b"\nOUTPUT: %s\nERROR: %s\n" % (ECHO, ECHO) in rest
    if case == "test_3":
        return b"read data = hello world!" in data.splitlines()
    if case == "test_4":
        return replies_ok(data)
    if case == "test_baseline":
        return b"BASELINE_PASS" in data
    return True


ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser()
parser.add_argument("build", type=Path)
parser.add_argument("--timeout", type=float, default=90)
args = parser.parse_args()
work = args.build.resolve()
env = check_lab.environment(work)
results_dir = Path(tempfile.mkdtemp(prefix="regression-", dir=ROOT / "logs"))
original = (work / "src/user/initcode.c").read_text()
results = []
(work / "src/user/test_baseline.c").unlink(missing_ok=True)
try:
    for case in ("test_1", "test_2", "test_3", "test_baseline", "test_4"):
        source = original.replace('"./test_1"', f'"./{case}"').replace('"test_1"', f'"{case}"')
        (work / "src/user/initcode.c").write_text(source)
        if case == "test_baseline":
            (work / "src/user/test_baseline.c").write_bytes(
                (ROOT / "tests/test_baseline.c").read_bytes()
            )
        (work / "target/kernel/proc/proc.o").unlink(missing_ok=True)
        with (results_dir / f"{case}-build.log").open("wb") as log:
            subprocess.run(["make", "-j1", "build"], cwd=work,
                           stdout=log, stderr=subprocess.STDOUT, check=True)
        inputs = INPUTS.get(case, ())
        sent = 0
        # lab9 creates /dev at boot. Inspect a disposable raw copy after QEMU exits.
        run = ["bash", str(ROOT / "scripts/run.sh"), str(work)]
        if case == "test_4":
            image = work / "target/mkfs/device-check.img"
            subprocess.run(["cp", "--sparse=always", work / "target/mkfs/disk.img", image], check=True)
            run.append("--device-copy")
        serial = results_dir / f"{case}-serial.log"
        start = time.monotonic()
        status = "TIMEOUT"
        with serial.open("wb") as log:
            process = subprocess.Popen(
                run, stdin=subprocess.PIPE if inputs else subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT)
            try:
                while time.monotonic() - start < args.timeout:
                    data = serial.read_bytes().replace(b"XSR", b"").replace(b"\r", b"")
                    if sent < len(inputs) and inputs[sent][0] in data:
                        process.stdin.write(inputs[sent][1] + b"\n")
                        process.stdin.flush()
                        sent += 1
                    if any(marker in data for marker in FAILURE_MARKERS):
                        status = "FAIL"
                        break
                    if b"test sucess" in data:
                        status = "PASS" if course_output_ok(case, data, sent) else "FAIL"
                        break
                    if process.poll() is not None:
                        status = "QEMU_EXIT"
                        break
                    time.sleep(0.1)
            finally:
                process.terminate()
                try:
                    process.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
        if status == "PASS" and re.findall(rb"LAB_KERNEL variant=(\d+)\b", data) != [
                str(env["variant"]).encode()]:
            status = "VERSION_MISMATCH"
        result = dict(case=case, status=status,
                      serial_sha256=hashlib.sha256(serial.read_bytes()).hexdigest(),
                      seconds=round(time.monotonic() - start, 3))
        if inputs:
            result["sent"] = sent
        if case == "test_4":
            result["devices"] = device_map(image)
            image.unlink()
        results.append(result)
        print(result, flush=True)
finally:
    (work / "src/user/initcode.c").write_text(original)
    (work / "src/user/test_baseline.c").unlink(missing_ok=True)
    (work / "target/kernel/proc/proc.o").unlink(missing_ok=True)
    (results_dir / "results.json").write_text(json.dumps(results, indent=2))
    with (results_dir / "restore-build.log").open("wb") as log:
        subprocess.run(["make", "-j1", "build"], cwd=work,
                       stdout=log, stderr=subprocess.STDOUT, check=True)
    (results_dir / "manifest.json").write_text(
        json.dumps({"suite": "course", "environment": env}, indent=2))
    print(results_dir)
raise SystemExit(0 if len(results) == 5 and all(r["status"] == "PASS" for r in results) else 1)
