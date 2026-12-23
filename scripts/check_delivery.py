"""Release checks on disposable copies of HEAD. Run with python3 scripts/check_delivery.py."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

import check_lab
import collect_evidence

ROOT = Path(__file__).resolve().parents[1]


class DeliveryTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.base = Path(cls.tmp.name).resolve()
        cls.src = cls.base / "archive"
        cls.src.mkdir()
        cls.env = dict(os.environ, TMPDIR=str(cls.base))
        cls.commit = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
        archive = cls.base / "head.tar"
        subprocess.run(["git", "archive", "-o", archive, cls.commit], cwd=ROOT, check=True)
        subprocess.run(["tar", "-xf", archive], cwd=cls.src, check=True)

    def command(self, *args, error=None):
        run = subprocess.run(args, cwd=self.src, env=self.env, text=True,
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if error:
            self.assertNotEqual(run.returncode, 0, run.stdout)
            self.assertIn(error, run.stdout)
        else:
            self.assertEqual(run.returncode, 0, run.stdout)
        return run.stdout

    def smoke(self, expected):
        log = self.command("bash", "scripts/check_env.sh", "--smoke")
        demo = Path(log.splitlines()[-1]) / "demo"
        env = json.loads((demo / "manifest.json").read_text())["environment"]
        self.assertEqual(env["commit"], expected)
        return (demo / "serial.log").read_bytes()

    def test_archive_and_demo(self):
        data = self.smoke(self.commit)
        log = self.base / "mutated.log"
        for ev, key, value in [(4, "ev", 999), (8, "cpu", 9), (4, "pid", -1),
                               (8, "a0", 43), (6, "q", 1), (6, "pid", 777),
                               (1, "ev", 10), (8, "seq", 99)]:
            with self.subTest(event=ev, field=key, value=value):
                lines = data.splitlines(keepends=True)
                index = max(i for i, line in enumerate(lines) if b" ev=%d " % ev in line)
                lines[index] = re.sub(rb" " + key.encode() + rb"=\S+",
                                      b" %s=%d" % (key.encode(), value), lines[index])
                log.write_bytes(b"".join(lines))
                self.assertNotEqual(log.read_bytes(), data)
                verdict, events = check_lab.lablog.parse_serial(log)
                self.assertNotEqual(check_lab.judge("pass_with_trace", verdict, events), "PASS")

    def test_no_metadata_and_invalid_export(self):
        marker = self.src / ".git_archival.txt"
        original = marker.read_bytes()
        marker.unlink()
        try:
            self.smoke("unknown")
            source = self.src / "SOURCE_COMMIT"
            source.write_text("source_commit=invalid\n")
            self.addCleanup(source.unlink)
            self.command("bash", "scripts/build.sh", error="无效的 SOURCE_COMMIT")
        finally:
            marker.write_bytes(original)

    def test_restore_failure(self):
        work = Path(self.command("bash", "scripts/build.sh").splitlines()[-1])
        with (work / "src/user/initcode.c").open("a") as f:
            f.write("\n#error RESTORE_CHECK_ONLY\n")
        log = self.command(sys.executable, "scripts/check_lab.py", work, "--cases", "demo",
                           error="RESTORE_FAILURE")
        folder = Path(log.split("RESTORE_FAILURE: see ")[1].strip()).parent
        self.assertIn("RESTORE_CHECK_ONLY", (folder / "restore-build.log").read_text())
        self.assertNotEqual(json.loads((folder / "restore.json").read_text())["returncode"], 0)
        self.assertEqual(json.loads((folder / "results.json").read_text())[0]["status"], "PASS")

    def test_course_io_rejects_bad_output(self):
        work = Path(self.command("bash", "scripts/build.sh").splitlines()[-1])
        # Mutate only the build copy. Check both guest failures and false success banners.
        for name, before, after in (
            ("test_1.c", "stderr(input, n)", "stdout(input, n)"),
            ("test_3.c", "sys_write(fd2, sizeof(expected) - 1, expected)",
             'sys_write(fd2, sizeof(expected) - 1, "hello world?")'),
            ("initcode.c", "1, len, argv[i]", "1, len > 8 ? 8 : len, argv[i]"),
        ):
            path = work / "src/user" / name
            body = path.read_text()
            self.assertEqual(body.count(before), 1, name)
            path.write_text(body.replace(before, after))
        output = self.command(sys.executable, "scripts/check.py", work, error="'status': 'FAIL'")
        folder = Path(output.splitlines()[-1])
        results = json.loads((folder / "results.json").read_text())
        self.assertEqual({r["case"]: r["status"] for r in results}, {
            "test_1": "FAIL", "test_2": "PASS", "test_3": "FAIL",
            "test_baseline": "FAIL", "test_4": "PASS",
        })
        for case in ("test_1", "test_baseline"):
            self.assertIn(b"test sucess", (folder / f"{case}-serial.log").read_bytes())
        self.assertIn(b"read hello.txt fail", (folder / "test_3-serial.log").read_bytes())

    def test_fixed_order(self):
        # Mutate fresh, complete traces. Keep sequence numbers valid even after edits.
        def renumber(rows):
            return [dict(e, seq=i) for i, e in enumerate(rows)]

        for variant, flags in ((0, ()), (10, ("--b1",))):
            with self.subTest(variant=variant):
                work = self.command("bash", "scripts/build.sh", *flags).splitlines()[-1]
                log = self.command(sys.executable, "scripts/check_lab.py", work,
                                   "--cases", "m1_fixed")
                folder = Path(log.splitlines()[-1]) / "m1_fixed"
                verdict, events = check_lab.lablog.parse_serial(folder / "serial.log")
                self.assertTrue(verdict["complete"])
                self.assertEqual(verdict["variant"], variant)
                self.assertTrue(check_lab.fixed_order(events, variant))
                self.assertEqual(sum(e["ev"] == 2 for e in events), 0 if variant else 3)

                for ev, key in ((8, "q"), (6, "q"), (4, "pid"), (4, "gen"), (5, "gen")):
                    with self.subTest(event=ev, field=key):
                        bad = events.copy()
                        i = max(i for i, e in enumerate(events) if e["ev"] == ev)
                        bad[i] = dict(events[i], **{key: events[i][key] + 1})
                        self.assertFalse(check_lab.fixed_order(bad, variant))

                attempts = [e for e in events if e["ev"] == 5]
                expected_attempts = (2, 1) if variant == 0 else (0, 0)
                self.assertEqual([e["a0"] for e in attempts], list(expected_attempts))
                for i, bad_value in enumerate(tuple(x + 1 for x in expected_attempts)):
                    bad = events.copy()
                    j = events.index(attempts[i])
                    bad[j] = dict(events[j], a0=bad_value)
                    self.assertFalse(check_lab.fixed_order(bad, variant))
                consumes = [e for e in events if e["ev"] == 8]
                self.assertEqual([e["a1"] for e in consumes], [1, 2])
                for consume in consumes:
                    bad = events.copy()
                    j = events.index(consume)
                    bad[j] = dict(events[j], a1=0)
                    self.assertFalse(check_lab.fixed_order(bad, variant))

                # Remove every matching dispatch in each ready-to-recheck interval.
                for ready in (e for e in events if e["ev"] == 6):
                    reader = check_lab.identity(ready)
                    resume = [e for e in events if e["seq"] > ready["seq"]
                              and check_lab.identity(e) == reader]
                    check = next(e for e in resume if e["ev"] == 1)
                    dispatches = [e for e in resume if e["ev"] == 7 and e["seq"] < check["seq"]]
                    self.assertTrue(dispatches)
                    bad = [e for e in events if e not in dispatches]
                    self.assertFalse(check_lab.fixed_order(renumber(bad), variant))
                    extra = events.copy()
                    extra.insert(extra.index(check), dispatches[-1])
                    self.assertTrue(check_lab.fixed_order(renumber(extra), variant))

    def test_window_order_rejects_identity_confusion(self):
        events = [
            {"seq": 69, "pid": 4, "gen": 2, "q": 2, "ev": 1, "a0": 0, "a1": 0},
            {"seq": 81, "pid": 2, "gen": 1, "q": 2, "ev": 4, "a0": 77, "a1": 1},
            {"seq": 82, "pid": 2, "gen": 1, "q": 2, "ev": 5, "a0": 0, "a1": 0},
            {"seq": 90, "pid": 4, "gen": 2, "q": 2, "ev": 1, "a0": 1, "a1": 1},
            {"seq": 91, "pid": 4, "gen": 2, "q": 2, "ev": 10, "a0": 0xE202, "a1": 0},
            {"seq": 92, "pid": 4, "gen": 2, "q": 2, "ev": 8, "a0": 77, "a1": 1},
        ]
        self.assertTrue(check_lab.window_order(events))
        for index, changes in ((2, {"gen": 99}), (0, {"pid": 0}), (1, {"a1": 0})):
            bad = [dict(e) for e in events]
            bad[index].update(changes)
            self.assertFalse(check_lab.window_order(bad), (index, changes))

    def test_collect_rejects_tampered_events(self):
        source = ROOT / "docs/evidence/622d2a6/W1"
        copy = self.base / "events-check"
        shutil.copytree(source, copy)
        environment = json.loads((copy / "manifest.json").read_text())["environment"]
        commit, label = environment["commit"], environment["kernel_version"]
        collect_evidence.check_case(copy, label, commit)
        original = (copy / "events.jsonl").read_bytes()
        self.assertTrue(original)
        (copy / "events.jsonl").write_bytes(b"")
        with self.assertRaisesRegex(ValueError, "events.jsonl"):
            collect_evidence.check_case(copy, label, commit)

    def test_reversed_exit_values(self):
        work = Path(self.command("bash", "scripts/build.sh").splitlines()[-1])
        # Swap only the returned values, leaving the actual channel operations intact.
        for program, total in (("lab_t04", 201), ("lab_m1", 61)):
            path = work / "src/user" / (program + ".c")
            body = path.read_text()
            self.assertEqual(body.count("sys_exit((uint32)v);"), 1)
            path.write_text(body.replace("sys_exit((uint32)v);",
                                         f"sys_exit((uint32)({total} - v));"))
        log = self.command(sys.executable, "scripts/check_lab.py", work,
                           "--cases", "t04", "m1_fixed", error="PROGRAM_FAILURE")
        folder = Path(log.splitlines()[-1])
        for case, msg in (("t04", "T04 exit 1 expected 100"),
                          ("m1_fixed", "M1 fixed exit 1 expected 30")):
            serial = (folder / case / "serial.log").read_bytes().replace(b"XSR", b"")
            # stderr prefixes each write, including the %s argument of lab_fail.
            self.assertRegex(serial, rb"LAB_FAIL (?:ERROR: )?" + re.escape(msg.encode()))

    def test_crlf_and_missing_evidence(self):
        clone = self.base / "crlf"
        self.command("git", "-c", "core.autocrlf=true", "clone", "-q", ROOT, clone)
        self.assertNotIn(b"\r", (clone / "tests/perf/SHA256SUMS").read_bytes())
        subprocess.run(["sha256sum", "--quiet", "-c", "SHA256SUMS"],
                       cwd=clone / "tests/perf", check=True)
        # The teacher export must match the committed answer bytes on Windows too.
        self.command("git", "-C", clone, "config", "core.autocrlf", "true")
        out = self.base / "teaching"
        self.command("bash", clone / "scripts/export_teaching.sh", out)
        answers = "docs/teaching/参考答案"
        names = self.command("git", "-C", clone, "ls-tree", "-rz", "--name-only",
                             "HEAD", "--", answers).split("\0")
        self.assertTrue(any(name.endswith(".md") for name in names))
        for name in filter(None, names):
            expected = subprocess.check_output(["git", "show", "HEAD:" + name], cwd=clone)
            self.assertEqual((clone / name).read_bytes(), expected, name)
            self.assertEqual((out / "参考答案" / name).read_bytes(), expected, name)
        (clone / "logs").mkdir(exist_ok=True)
        dest = self.base / "empty"
        self.command("bash", clone / "scripts/collect_evidence.sh", dest, error="缺少完整批次")
        self.assertFalse(dest.exists())
        self.command("bash", clone / "scripts/collect_evidence.sh", self.base, error="尚不存在")


if __name__ == "__main__":
    unittest.main(verbosity=2)
