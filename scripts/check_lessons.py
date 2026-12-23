"""Exercise the published Markdown commands on fresh, disposable teaching trees."""
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys


TEACHING = Path("docs/teaching")
QUESTIONS = TEACHING / "题目版"
ANSWERS = TEACHING / "参考答案"


def check_links(root):
    count = 0
    docs = [root / "README.md", root / "EXPORT_INFO.md", root / "tests/perf/README.md"]
    for doc in docs + sorted((root / "docs").rglob("*.md")):
        for url in re.findall(r"\]\(([^)]+)\)", doc.read_text()):
            if url.startswith(("https://", "http://")):
                continue
            target = (doc.parent / url.split("#")[0]).resolve()
            if not target.is_relative_to(root) or not target.exists():
                raise ValueError(f"broken link in {doc}: {url}")
            count += 1
    print(root.name, count, "local links OK", flush=True)


def execute(root, doc, expected):
    blocks = re.findall(r"^```bash\n(.*?)\n```$", doc.read_text(), re.M | re.S)
    if len(blocks) != expected:
        raise ValueError(f"expected {expected} bash blocks in {doc}")
    for index, commands in enumerate(blocks, 1):
        print(f"RUN {root.name} {doc.name} #{index}", flush=True)
        subprocess.run(["bash", "-euo", "pipefail", "-c", commands], cwd=root, check=True)


def negative(root, lesson, expected):
    run = subprocess.run(["bash", "scripts/grade.sh", str(lesson)], cwd=root,
                         stdout=subprocess.PIPE, text=True)
    print(run.stdout, flush=True)
    if run.returncode != 1:
        raise RuntimeError(f"unexpected grade exit {run.returncode}")
    evidence = Path(run.stdout.splitlines()[-1])
    rows = json.loads((evidence / "results.json").read_text())
    got = {r["case"]: r["status"] for r in rows if r["status"] != "PASS"}
    if got != expected:
        raise RuntimeError(f"expected {expected}, got {got}")


def check_lesson(student, teacher, lesson, prefix):
    work = student.parent / f"lesson{lesson}"
    shutil.copytree(student, work, ignore=shutil.ignore_patterns("logs", "__pycache__"))
    failure = "PROGRAM_FAILURE"
    audit = "LESSON_AUDIT_FAILURE"
    initial = (dict.fromkeys(("t01_t02", "t04", "demo", "m1_fixed"), failure)
               if lesson == 2 else {"t04": failure, "t08": audit, "t09": audit})
    negative(work, lesson, initial)

    patch = teacher / ANSWERS / "patches" / f"lesson{lesson}.patch"
    for flags in (["--check"], []):
        subprocess.run(["git", "apply", *flags, str(patch)], cwd=work, check=True)
    execute(work, next((work / QUESTIONS).glob(prefix)), 2 if lesson == 2 else 1)
    execute(teacher, next((teacher / ANSWERS).glob(prefix)), 1)

    # Break one property at a time. Reject infrastructure failures and timeouts.
    if lesson == 2:
        mistakes = [
            ("resume.h", "return sleeps;", "return sleeps * 0;", {"m1_fixed": "LESSON_SLEEP_COUNT"}),
            ("resume.h", "while (lesson_count", "if (lesson_count",
             {"t04": failure, "demo": "FAIL", "m1_fixed": failure}),
        ]
    else:
        mistakes = [
            ("audit.h", "p->sleep_space != NULL", "0", dict.fromkeys(initial, audit)),
            ("audit.h", "other->pid == p->pid", "0", dict.fromkeys(initial, audit)),
            ("probe.h", "st.consumed == consumed", "consumed < 100", {"t04": failure}),
        ]
    for name, before, after, expected in mistakes:
        header = work / "lessons" / str(lesson) / name
        body = header.read_text()
        if body.count(before) != 1:
            raise ValueError(f"cannot inject {before} in {header}")
        print("MUTATION", name, before, "=>", after, flush=True)
        header.write_text(body.replace(before, after))
        try:
            negative(work, lesson, expected)
        finally:
            header.write_text(body)


def main(out):
    student, teacher = out / "题目版", out / "参考答案"
    for tree in (student, teacher):
        check_links(tree)
    if list(student.rglob("*.patch")) or (student / "scripts/check_lessons.py").exists():
        raise ValueError("grading material leaked into student tree")
    execute(student, student / "EXPORT_INFO.md", 1)
    execute(student, student / TEACHING / "实验指导书.md", 1)
    execute(student, next((student / QUESTIONS).glob("实验一*.md")), 1)
    check_lesson(student, teacher, 2, "实验二*.md")
    check_lesson(student, teacher, 3, "实验三*.md")
    execute(student, next((student / QUESTIONS).glob("实验四*.md")), 1)
    execute(student, next((student / QUESTIONS).glob("分析*.md")), 1)
    print("Teaching commands, patches and negative controls passed.")


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve())
