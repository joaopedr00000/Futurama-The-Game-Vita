"""Summarize LAB Manual swap-return intervals (not physical display timestamps)."""
import csv
import math
import sys
from collections import defaultdict
from pathlib import Path


def gameplay(path):
    previous = None
    with Path(path).open(newline="") as stream:
        reader = csv.DictReader(stream)
        if not reader.fieldnames:
            return
        stream_header_end = reader.fieldnames[-1]
        for row in reader:
            if not row.get("previous_report_us") or not row.get(stream_header_end):
                continue
            key = (row["level"], row["stage"])
            active = row["playing"] == "1" and "-" not in key
            number = int(row["frame"])
            if active and previous == (key, number - 1) and int(row["swap_interval_us"]) > 0:
                yield row
            previous = (key, number) if active else None


def summary(rows):
    times = sorted(int(r["swap_interval_us"]) for r in rows)
    n = len(times)
    if not n:
        return "no consecutive gameplay frames"
    pct = [times[math.ceil(n * p / 100) - 1] / 1000 for p in (50, 95, 99, 100)]
    return (f"{n} frames, {1e6*n/sum(times):.2f} FPS, "
            f"p50/p95/p99/max ms: {'/'.join(f'{p:.2f}' for p in pct)}, "
            f">35 ms: {sum(t > 35000 for t in times)}, >40 ms: {sum(t > 40000 for t in times)}, >50 ms: {sum(t > 50000 for t in times)}, "
            f"merged parts: {sum(int(r['merged_parts']) for r in rows)}")


def report(path):
    rows = list(gameplay(path))
    print(path, summary(rows))
    if rows and "vsync" in rows[0]:
        for mode in ("0", "1"):
            print("VSync", mode, summary([r for r in rows if r["vsync"] == mode]))
        print("Peak VBO bytes:", max(int(r["vbo_bytes"]) for r in rows),
              "tiny meshes skipped:", sum(int(r["tiny_culled"]) for r in rows))
    if rows and "missile_draws" in rows[0]:
        print("Destructor missile parts:", sum(int(r["missile_draws"]) for r in rows),
              "outline groups skipped:", sum(int(r["missile_shells"]) for r in rows))
    stages = defaultdict(list)
    for row in rows:
        stages[row["level"] + "/" + row["stage"]].append(row)
    for name, group in stages.items():
        print(name, summary(group))
    print("Longest intervals (us; waits overlap totals):")
    keys = ("frame", "level", "stage", "swap_interval_us", "work_us", "cap_us", "swap_us",
            "update_us", "render_us", "draw_wait_us", "skin_us", "stream_us",
            "audio_wait_us", "previous_report_us", "draws", "merged_parts", "steps")
    print(*keys)
    for row in sorted(rows, key=lambda r: -int(r["swap_interval_us"]))[:10]:
        print(*(row[k] for k in keys))


if __name__ == "__main__":
    for filename in sys.argv[1:]:
        report(filename)
