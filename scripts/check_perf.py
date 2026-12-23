#!/usr/bin/env python3
"""Offline regression tests for serial samples and the performance report."""
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ARCHIVE = ROOT / "tests/perf"
REPORT = ROOT / "docs/PERFORMANCE.md"


class PerformanceTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix="wakelab-perf-test-")
        self.addCleanup(temp.cleanup)
        self.work = Path(temp.name)
        self.raw = (ARCHIVE / "W1-pair-0.log").read_bytes()
        self.perf_line = re.search(rb"PERF [^\r\n]+", self.raw)[0]

    def invoke(self, script, *args):
        return subprocess.run(
            [sys.executable, str(ROOT / script), *map(str, args)],
            cwd=ROOT, capture_output=True, encoding="utf-8",
            env={**os.environ, "PYTHONIOENCODING": "utf-8"})

    def report(self, source, report, runs=5):
        return self.invoke("scripts/perf_lab.py", "--serial-dir", source,
                           "--report", report, "--runs", runs)

    def test_metrics_counts_one_serial_as_one_run(self):
        serial = self.work / "W1-pair-0.log"
        serial.write_bytes(self.raw)
        output = self.work / "metrics.md"
        result = self.invoke("tools/metrics.py", serial, "-o", output)
        self.assertEqual(result.returncode, 0, result.stderr)
        rows = json.loads((self.work / "metrics.json").read_text(encoding="utf-8"))
        self.assertEqual([(row["variant"], row["mode"], row["runs"]) for row in rows],
                         [("0", "pair", 1)])

    def test_metrics_rejects_invalid_records_and_markers(self):
        cases = (
            (self.raw.replace(self.perf_line, b""), "missing PERF record"),
            (self.raw + b"\n" + self.perf_line + b"\n", "found 2"),
            (self.raw.replace(b"ticks=9", b"ticks=x"), "invalid ticks"),
            (self.raw.replace(b"ticks=9", b"ticks=9 ticks=9"), "duplicate field 'ticks'"),
            (self.raw.replace(b"test sucess", b"other output"), "missing 'test sucess'"),
            (self.raw + b"\nLAB_FAIL\n", "test failure marker"),
        )
        for data, reason in cases:
            with self.subTest(reason=reason):
                serial = self.work / "W1-pair-0.log"
                serial.write_bytes(data)
                output = self.work / "metrics.md"
                result = self.invoke("tools/metrics.py", serial, "-o", output)
                self.assertEqual(result.returncode, 1, result.stderr)
                self.assertIn(serial.name, result.stderr)
                self.assertIn(reason, result.stderr)
                self.assertFalse(output.exists())

    def test_archived_table_and_prose_agree(self):
        for line in (ARCHIVE / "SHA256SUMS").read_text().splitlines():
            digest, name = line.split()
            self.assertEqual(hashlib.sha256((ARCHIVE / name).read_bytes()).hexdigest(),
                             digest, name)
        report = self.work / "archive.md"
        result = self.report(ARCHIVE, report)
        self.assertEqual(result.returncode, 0, result.stderr)
        doc = report.read_text(encoding="utf-8")
        self.assertIn("本批结果（归档串口离线重算）", doc)
        self.assertIn("较早的历史归档（2026-12-07，repair 之前）", doc)
        self.assertIn("python3 scripts/perf_lab.py --runs 5 --report /tmp/new.md", doc)
        self.assertIn('python3 scripts/perf_lab.py --runs 5 --serial-dir "$evidence"', doc)
        self.assertNotIn("--extended", doc.split("## 复算与边界", 1)[1].split("```", 2)[1])
        for row in (
            "| 0 | pair | 5 | 2000 | 9 | 9 | 9 | 0 | 3995 | 4000 | 3995 |",
            "| 0 | solo | 5 | 5000 | 11 | 11 | 11 | 0 | 0 | 5000 | 0 |",
            "| 10 | pair | 5 | 2000 | 9 | 10 | 10 | 128000 | 0 | 4000 | 3995 |",
            "| 10 | solo | 5 | 5000 | 11 | 11 | 11 | 160000 | 0 | 5000 | 0 |",
        ):
            self.assertIn(row, doc)
        self.assertIn("`solo`（B1 / W1）耗时中位数为 11 / 11 tick，P95 为 11 / 11 tick。"
                      "扫描槽数中位数为 160000 / 0，访问节点数中位数为 0 / 0，"
                      "实际置就绪次数中位数为 0 / 0。", doc)
        self.assertIn("`pair`（B1 / W1）耗时中位数为 9 / 9 tick，P95 为 10 / 9 tick。"
                      "扫描槽数中位数为 128000 / 0，访问节点数中位数为 0 / 3995，"
                      "实际置就绪次数中位数为 3995 / 3995。", doc)

    def write_batch(self):
        source = self.work / "batch"
        source.mkdir()
        for build, mode, med in (("B1", "solo", 17), ("W1", "solo", 13),
                                 ("B1", "pair", 6), ("W1", "pair", 12)):
            raw = (ARCHIVE / f"{build}-{mode}-0.log").read_bytes()
            for index, ticks in enumerate((med + 2, med - 1, med)):
                data = re.sub(rb"(?<= ticks=)\d+", str(ticks).encode(), raw)
                (source / f"{build}-{mode}-{index}.log").write_bytes(data)
        # A build log containing a successful serial record would skew the table if included.
        (source / "W1-pair-build.log").write_bytes(self.raw)
        return source

    def test_table_and_prose_change_together(self):
        source = self.write_batch()
        report = self.work / "changed.md"
        result = self.report(source, report, runs=3)
        self.assertEqual(result.returncode, 0, result.stderr)
        doc = report.read_text(encoding="utf-8")
        self.assertIn("python3 scripts/perf_lab.py --runs 3 --report /tmp/new.md", doc)
        for row in (
            "| 0 | pair | 3 | 2000 | 12 | 14 | 14 |",
            "| 0 | solo | 3 | 5000 | 13 | 15 | 15 |",
            "| 10 | pair | 3 | 2000 | 6 | 8 | 8 |",
            "| 10 | solo | 3 | 5000 | 17 | 19 | 19 |",
        ):
            self.assertIn(row, doc)
        self.assertIn("`solo`（B1 / W1）耗时中位数为 17 / 13 tick，P95 为 19 / 15 tick", doc)
        self.assertIn("`pair`（B1 / W1）耗时中位数为 6 / 12 tick，P95 为 8 / 14 tick", doc)

    def test_invalid_batch_preserves_previous_report_and_serials(self):
        source = self.write_batch()
        report = self.work / "PERFORMANCE.md"
        report.write_bytes(REPORT.read_bytes())
        expected_report = hashlib.sha256(report.read_bytes()).hexdigest()
        serial = source / "W1-pair-2.log"
        valid = serial.read_bytes()
        cases = (
            (valid + b"\n" + self.perf_line + b"\n", "found 2"),
            (valid.replace(b"variant=0", b"variant=10"), "variant '10', expected '0'"),
            (valid.replace(b"mode=pair", b"mode=solo"), "mode 'solo', expected 'pair'"),
            (valid.replace(b"rounds=2000", b"rounds=1999"), "rounds 1999, expected 2000"),
        )
        for data, reason in cases:
            with self.subTest(reason=reason):
                serial.write_bytes(data)
                original = {path.name: path.read_bytes() for path in source.iterdir()}
                result = self.report(source, report, runs=3)
                self.assertEqual(result.returncode, 1, result.stderr)
                self.assertIn(serial.name, result.stderr)
                self.assertIn(reason, result.stderr)
                self.assertEqual(hashlib.sha256(report.read_bytes()).hexdigest(), expected_report)
                self.assertEqual({path.name: path.read_bytes() for path in source.iterdir()},
                                 original)
        serial.unlink()
        result = self.report(source, report, runs=3)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn(serial.name, result.stderr)
        self.assertIn("cannot read serial log", result.stderr)
        self.assertEqual(hashlib.sha256(report.read_bytes()).hexdigest(), expected_report)


if __name__ == "__main__":
    unittest.main(verbosity=2)
