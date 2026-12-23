#!/usr/bin/env python3
"""Build an offline HTML report from verdict.json and events.jsonl."""
import argparse
import html
import json
from pathlib import Path

EVENT_NAMES = {
    1: "CONDITION_CHECK",
    2: "WAIT_ENQUEUE",
    3: "SLEEP",
    4: "PRODUCE",
    5: "WAKE_ATTEMPT",
    6: "WAKE_READY",
    7: "DISPATCH",
    8: "CONSUME",
    9: "EXIT",
    10: "CHECKPOINT",
    11: "ASSERT_FAIL",
}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("package", type=Path, help="目录，含 verdict.json/events.jsonl")
    parser.add_argument("-o", "--out", type=Path)
    args = parser.parse_args()

    verdict_path = args.package / "verdict.json"
    verdict = json.loads(verdict_path.read_text(encoding="utf-8")) if verdict_path.exists() else {}
    events_path = args.package / "events.jsonl"
    events = []
    if events_path.exists():
        for line in events_path.read_text(encoding="utf-8").splitlines():
            if line.strip():
                events.append(json.loads(line))

    out = args.out or (args.package / "report.html")
    complete = verdict.get("complete")
    if not verdict or not events_path.exists() or len(events) != verdict["records_received"]:
        raise ValueError("missing verdict or inconsistent events.jsonl")
    banner = ("未请求导出" if verdict.get("trace_status") == "NOT_REQUESTED" else
              "完整轨迹" if complete else "轨迹不完整（丢失、截断或字段错误）")

    rows = []
    for event in events:
        name = EVENT_NAMES.get(event.get("ev"), str(event.get("ev")))
        rows.append(
            "<tr>"
            f"<td>{event.get('seq', '')}</td><td>{event.get('time', '')}</td>"
            f"<td>{event.get('pid', '')}</td>"
            f"<td>{event.get('gen', '')}</td>"
            f"<td>{event.get('q', '')}</td>"
            f"<td>{html.escape(name)}</td>"
            f"<td>{event.get('st', '')}</td>"
            f"<td>0x{event.get('a0', 0):x}</td>"
            f"<td>0x{event.get('a1', 0):x}</td>"
            "</tr>")

    markers = verdict.get("markers", {})
    marker_lines = []
    for key in ("test_sucess", "test_fail", "panic", "waitq_selftest",
                "trace_overflow", "m1_stale_detected", "m1_double_consume"):
        marker_lines.append(f"<li>{html.escape(key)} = {markers.get(key, 0)}</li>")

    doc = f"""<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>WakeLab 运行报告</title>
<style>
:root {{ color-scheme: light dark; }}
body {{ font-family: system-ui, sans-serif; margin: 2rem auto; max-width: 1100px; padding: 0 1rem; }}
table {{ border-collapse: collapse; width: 100%; font-size: 13px; }}
th, td {{ border: 1px solid #8884; padding: 4px 6px; text-align: left; }}
th {{ background: #8881; }}
.banner {{ padding: .6rem 1rem; border-radius: 6px; background: #8881; margin: 1rem 0; }}
.bad {{ background: #c332; }}
</style>
</head>
<body>
<h1>WakeLab 运行报告</h1>
<div class="banner{'' if complete else ' bad'}">{html.escape(banner)}</div>
<ul>
<li>判定 = {html.escape(verdict.get("status", "未判定"))}</li>
<li>schema_version = {verdict.get('schema_version')}</li>
<li>variant = {verdict.get('variant')}</li>
<li>记录数 = {verdict.get('records_received')} / 声明 {verdict.get('count')}</li>
<li>dropped = {verdict.get('dropped')}</li>
<li>错误 = {html.escape('; '.join(verdict.get('errors', [])) or '无')}</li>
</ul>
<h2>标记</h2>
<ul>{''.join(marker_lines)}</ul>
<h2>事件</h2>
<table>
<thead><tr><th>seq</th><th>mtime</th><th>pid</th><th>gen</th><th>queue</th><th>event</th><th>state</th><th>arg0</th><th>arg1</th></tr></thead>
<tbody>{''.join(rows)}</tbody>
</table>
</body>
</html>
"""
    out.write_text(doc, encoding="utf-8")
    print(out)


if __name__ == "__main__":
    main()
