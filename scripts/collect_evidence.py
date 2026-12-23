"""Collect complete WakeLab batches without replacing a previous archive."""
import argparse
from datetime import datetime
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

import check_lab
import stress_lab

ROOT = Path(__file__).resolve().parents[1]
LOGS = ROOT / "logs"
PREFIXES = ("regression-", "lab-evidence-", "m1-evidence-", "stress-evidence-", "perf-evidence-")
REQUIRED = {"W1/course", "B1/course", "W1/lab", "B1/lab", "m1", "stress", "perf"}


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def check_case(path, label, commit, status="PASS"):
    """Re-parse the serial log instead of trusting copied derived files."""
    manifest = read(path / "manifest.json")
    environment = manifest["environment"]
    require(environment["commit"] == commit and not environment["worktree_dirty"], path)
    require(environment["kernel_version"] == label, path)
    verdict = read(path / "verdict.json")
    require(verdict["status"] == status, path)
    serial = path / "serial.log"
    require(digest(serial) == manifest["serial_sha256"], path)
    require((path / "events.jsonl").is_file() and (path / "report.html").stat().st_size, path)

    parsed, events = check_lab.lablog.parse_serial(serial)
    for key in ("trace_present", "trace_status", "complete", "count",
                "records_received", "dropped", "errors"):
        require(verdict.get(key) == parsed[key], path / "verdict.json")
    if parsed["trace_present"]:
        require(verdict.get("variant") == parsed["variant"], path / "verdict.json")
    saved = [json.loads(line) for line in
             (path / "events.jsonl").read_text(encoding="utf-8").splitlines() if line]
    require(saved == events, path / "events.jsonl")


def require(ok, path):
    if not ok:
        raise ValueError(f"缺少或不匹配的证据: {path}")


def verify(batch, commit):
    """Return the suites covered by this batch. A demo alone is not a lab suite."""
    def version(env):
        require(env["commit"] == commit and not env["worktree_dirty"], batch)
        return env["kernel_version"]

    rows = read(batch / "results.json")
    require(rows, batch)
    if batch.name.startswith("perf-evidence-"):
        env = read(batch / "environment.json")
        for label in ("W1", "B1"):
            require(version(env["builds"][label]) == label, batch)
        expected = {(label, mode, i) for label in ("B1", "W1")
                    for mode in env["rounds"] for i in range(env["runs"])}
        require({"pair", "solo"} <= set(env["rounds"]) and len(rows) == len(expected), batch)
        for row in rows:
            key = row["build"], row["mode"], row["run"]
            require(key in expected and row["valid"], batch)
            expected.remove(key)
            log = batch / ("%s-%s-%s.log" % key)
            require(digest(log) == row["sha256"], log)
        return {"perf"}

    if batch.name.startswith("regression-"):
        label = version(read(batch / "manifest.json")["environment"])
        require(label in ("B1", "W1") and [r["case"] for r in rows] == [
            "test_1", "test_2", "test_3", "test_baseline", "test_4"], batch)
        for row in rows:
            log = batch / (row["case"] + "-serial.log")
            require(row["status"] == "PASS" and digest(log) == row["serial_sha256"], log)
        return {label + "/course"}

    if batch.name.startswith("stress-evidence-"):
        count = rows[0]["runs"]
        require(count > 0 and all(g["passed"] == count for g in rows), batch)
        stress_lab.verify(batch, count)
        for manifest in batch.glob("*/run*/manifest.json"):
            require(version(read(manifest)["environment"]) == "W1", manifest)
        return {"stress"}
    if batch.name.startswith("m1-evidence-"):
        count = read(batch / "manifest.json")["runs_per_variant"]
        require(count > 0 and len(rows) == 3 and rows[0]["status"] == "PASS", batch)
        check_case(batch / "control", "W1", commit)
        for v in (1, 2):
            require(rows[v]["reproduced"] == count and rows[v]["status"] == "EXPECTED_FAILURE", batch)
            for i in range(count):
                check_case(batch / f"variant{v}" / f"run{i}", f"M1-{v}", commit,
                           "EXPECTED_FAILURE")
        return {"m1"}

    manifest = read(batch / "manifest.json")
    label = version(manifest["environment"])
    require(label in ("B1", "W1") and read(batch / "restore.json")["returncode"] == 0, batch)
    cases = [r["case"] for r in rows]
    full = [case[0] for case in check_lab.CASES]
    require(cases == manifest["cases"] and set(cases) <= set(full), batch)
    for row in rows:
        require(row["status"] == "PASS", batch)
        check_case(batch / row["case"], label, commit)
    return {label + ("/lab" if cases == full else "/partial")}


def collect(dest, commit, batches):
    if dest.exists() or dest.is_symlink() or dest.resolve().is_relative_to(LOGS.resolve()):
        raise ValueError("请使用 logs 之外尚不存在的新归档目录")
    if not re.fullmatch("[a-f0-9]{40}", commit):
        raise ValueError("正式归档需要可核验的提交号")
    dest.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent) as scratch:
        stage = Path(scratch) / "archive"
        stage.mkdir()
        covered, index = set(), {}
        for name in sorted(batches):
            src = LOGS / name
            require(Path(name).name == name and name.startswith(PREFIXES) and src.is_dir(), src)
            require(not src.is_symlink() and not any(p.is_symlink() for p in src.rglob("*")), src)
            copy = shutil.copytree(src, stage / name)
            suites = verify(copy, commit)
            index[name] = sorted(suites)
            covered.update(suites)
        if REQUIRED - covered:
            raise ValueError("缺少完整批次: " + ", ".join(sorted(REQUIRED - covered)))
        (stage / "index.json").write_text(
            json.dumps({"commit": commit, "batches": index}, indent=2) + "\n", encoding="utf-8")
        with (stage / "SHA256SUMS").open("w", encoding="utf-8", newline="\n") as out:
            for p in sorted(stage.rglob("*")):
                if p.is_file() and p != stage / "SHA256SUMS":
                    out.write(f"{digest(p)}  {p.relative_to(stage).as_posix()}\n")
        subprocess.run(["sha256sum", "--quiet", "-c", "SHA256SUMS"], cwd=stage, check=True)
        stage.rename(dest)
    print(f"证据已归档: {dest}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dest", nargs="?", type=Path)
    parser.add_argument("--batch", action="append", help="选择 logs 下的批次目录名，可重复")
    parser.add_argument("--commit", help="限定构建提交，默认读取当前 HEAD 或 SOURCE_COMMIT")
    args = parser.parse_args()
    commit = args.commit
    if not commit:
        if (ROOT / ".git").exists():
            commit = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
        elif (ROOT / "SOURCE_COMMIT").exists():
            commit = next((s.split("=", 1)[1] for s in (ROOT / "SOURCE_COMMIT").read_text().splitlines()
                           if s.startswith("source_commit=")), "")
        else:
            commit = (ROOT / ".git_archival.txt").read_text().strip()
    dest = args.dest or ROOT / "docs/evidence" / (datetime.now().strftime("%Y%m%d-%H%M%S-") + commit[:8])
    names = args.batch or [p.name for p in LOGS.iterdir() if p.name.startswith(PREFIXES)]
    collect(dest, commit, names)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, IndexError, TypeError, subprocess.CalledProcessError) as exc:
        raise SystemExit(f"归档失败: {exc}") from exc
