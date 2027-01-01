"""Summarize Vita gameplay windows (perf) or Lab per-frame CSV files."""
import csv
from pathlib import Path
import re
from statistics import mean
import sys


def manual_jumps(path):
    # The frame loop counts from zero. A jump frame starts in gameplay but
    # can finish in the next level, including time spent unloading the old one.
    if not path.name.startswith("lab_perf_"):
        return set()
    log = path.with_name(path.stem.replace("lab_perf_", "lab_decisions_", 1) + ".log")
    if not log.is_file():
        return set()
    with log.open(encoding="utf-8", errors="replace") as f:
        return {int(m[1]) for line in f if (m := re.match(r"frame=(\d+) manual_R ", line))}


def sustained(rows, length=10):
    """Lowest mean window FPS without crossing a gap, menu or stage change."""
    run = []
    worst = None
    for row in rows:
        if int(row["frames"]) < 10:
            run.clear()
            continue
        if run and row["_line"] != run[-1]["_line"] + 1:
            run.clear()
        run.append(row)
        if len(run) == length:
            fps = mean(float(r["fps"]) for r in run)
            if worst is None or fps < worst[0]:
                worst = fps, run.copy()
            run.pop(0)
    return worst


def gameplay(path, reader):
    windows = []
    panels = {"main menu": [], "submenu": [], "pause": []}
    elapsed = 0.0
    jumps = manual_jumps(path)
    frame = excluded = blocked = 0
    for row in reader:
        if None in row.values() or not row["frames"] or not row[reader.fieldnames[-1]]:
            continue
        row["_line"] = reader.line_num
        blocked += int(row.get("r_blocked_frames", 0))
        frames = int(row["frames"])
        transition = any(frame <= jump < frame + frames for jump in jumps)
        frame += frames
        if not row["fps"] or float(row["fps"]) <= 0:
            continue
        end = elapsed + frames / float(row["fps"])
        if transition:
            excluded += 1
            elapsed = end
            continue
        menu = int(row.get("menu_frames", 0))
        sub = int(row.get("submenu_frames", 0))
        pause = int(row.get("pause_frames", 0))
        for label, count in zip(panels, (menu - sub, sub, pause)):
            if frames and count == frames:
                panels[label].append((frames, end - elapsed, row))
        if frames and not (menu or pause) and frames == int(row["gameplay_frames"]):
            windows.append((elapsed, end, row))
        elapsed = end
    if excluded:
        print(f"{path.name}: excluded {excluded} manual level transition windows")
    if "r_blocked_frames" in reader.fieldnames:
        print(f"{path.name}: R blocked by load filter: {blocked} frames including loads")
    for label, samples in panels.items():
        if samples:
            n = sum(frames for frames, _, _ in samples)
            seconds = sum(duration for _, duration, _ in samples)
            hits = sum(int(r["lighting_hits"]) for _, _, r in samples)
            misses = sum(int(r["lighting_misses"]) for _, _, r in samples)
            print(f"{path.name}: {label}: {n} frames, {n/seconds:.2f} FPS, "
                  f"lighting cache {hits} hits, {misses} misses")
    if not windows:
        print(f"{path.name}: no complete gameplay windows")
        return
    n = sum(int(r["frames"]) for _, _, r in windows)
    seconds = sum(end - start for start, end, _ in windows)
    print(f"{path.name}: {len(windows)} gameplay windows, {n} frames, {seconds:.2f}s, {n/seconds:.2f} FPS")
    for kind in ("draw", "geometry", "skin", "audio"):
        key = f"pool_{kind}_worker_items"
        if key in reader.fieldnames:
            print(f"  {key}={sum(int(r[key]) for _, _, r in windows)}")
    for key in ("mix_worker_blocks", "queued_draws", "hidden_hover_groups", "platform_draws",
                "model_draws", "lighting_hits", "lighting_misses", "shadow_meshes_hidden",
                "lava_draws", "lava_updates", "sand_draws", "swamp_draws", "other_liquid_draws",
                "liquid_updates", "walker_arm_draws", "portrait_masks", "vertex_snapshots",
                "write_drains", "index_reuses", "uniform_draws", "errors", "skipped_draws",
                "pcm_underruns", "lock_held_ticks", "lock_character_ticks", "lock_object_ticks"):
        if key in reader.fieldnames:
            print(f"  {key}={sum(int(r[key]) for _, _, r in windows)}")
    if "stage" in reader.fieldnames:
        for level, stage in dict.fromkeys((r["level"], r["stage"]) for _, _, r in windows):
            group = [(end-start, r) for start, end, r in windows
                     if r["level"] == level and r["stage"] == stage]
            seconds = sum(duration for duration, _ in group)
            fps = sum(int(r["frames"]) for _, r in group) / seconds
            slow = min((r for _, r in group), key=lambda r: float(r["fps"]))
            print(f"  {level}/{stage} (window end): {fps:.2f} FPS over {seconds:.1f}s; "
                  f"lowest window {slow['fps']} FPS at ({slow['x']},{slow['y']},{slow['z']})")
            if "lock_held_ticks" in slow:
                held, characters, objects = (sum(int(r[k]) for _, r in group)
                                             for k in ("lock_held_ticks", "lock_character_ticks", "lock_object_ticks"))
                print(f"    lock ticks: held={held} character={characters} object={objects} "
                      f"no target={held-characters-objects}")
            worst = sustained(r for _, r in group)
            if worst:
                rate, run = worst
                fields = ("render_ms", "render_objects_ms", "cull_scene_ms", "draw_wait_ms",
                          "update_ms", "ai_ms", "physics_ms", "char0_ms", "char1_ms",
                          "objects_ms", "stages_ms", "script_ms", "lights_ms")
                timings = " ".join(f"{k}={mean(float(r[k]) for r in run):.2f}"
                                   for k in fields if k in slow)
                peak = f" npc_peak={max(int(r['npc_peak']) for r in run)}" if "npc_peak" in slow else ""
                print(f"    lowest 10-window mean: {rate:.2f} FPS, lines "
                      f"{run[0]['_line']}-{run[-1]['_line']}{peak} {timings}")
    for key in reader.fieldnames:
        if key.endswith("_run_clocks"):
            valid = [r for _, _, r in windows if r[key] and int(r["thread_interval_us"]) > 0]
            if valid:
                ratio = sum(int(r[key]) for r in valid) / sum(int(r["thread_interval_us"]) for r in valid)
                print(f"  {key}/interval_us={ratio:.3f}")
    for start, end, r in sorted(windows, key=lambda w: float(w[2]["fps"]))[:5]:
        area = ""
        if "level" in r:
            area = f" {r['level']}/{r['stage']} end=({r['x']},{r['y']},{r['z']})"
        print(f"  {start:.1f}-{end:.1f}s{area}: {r['fps']} FPS, draws={r['draws_per_frame']}, "
              f"render={r['render_ms']} ms, update={r['update_ms']} ms, audio={r['audio_service_ms']} ms")


def report(path):
    with path.open(encoding="utf-8") as f:
        reader = csv.DictReader(f)
        if "gameplay_frames" in (reader.fieldnames or []):
            return gameplay(path, reader)
        rows = [row for row in reader
                if None not in row.values() and 120 <= int(row["tick_start"]) < int(row["tick_end"]) <= 1020]
    if not rows:
        print(f"{path.name}: no gameplay samples")
        return
    print(f"{path.name}: {len(rows)} frames, ticks {rows[0]['tick_start']}..{rows[-1]['tick_end']}, "
          f"stages {','.join(dict.fromkeys(r['stage'] for r in rows))}")
    work = sorted(int(r["work_us"]) for r in rows)
    print(f"  FPS {1e6/mean(int(r['interval_us']) for r in rows):.2f}, work ms mean {mean(work)/1000:.2f}, "
          f"p95 {work[(len(work)*95-1)//100]/1000:.2f}, max {work[-1]/1000:.2f}, "
          f"over 33.33 ms: {sum(x>33333 for x in work)}/{len(work)}")
    for fields in (("draws", "render_ms", "update_ms", "render_objects_ms", "cull_scene_ms",
                    "gpu_drain_wait_ms", "gpu_drain_calls", "swap_wait_ms"),
                   ("mesh_hit", "mesh_bypass_small", "state_enable_writes", "state_pointer_writes",
                    "state_texture_writes", "quality_tier", "shadow_culled", "outline_skipped", "mask_draws")):
        print("  " + " ".join(f"{k}={mean(float(r[k]) for r in rows):.2f}" for k in fields if k in rows[0]))


if __name__ == "__main__":
    for filename in sys.argv[1:]:
        report(Path(filename))
