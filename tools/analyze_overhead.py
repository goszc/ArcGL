"""Validate the five-mode overhead study and compute paired log-ratio intervals."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import statistics as stats

from paired_analysis import t_critical_two_sided

MODES = ["frame-only", "pass-timing", "pass-timing+counters", "pass-timing", "pass-timing+counters"]
RATES = [4, 4, 4, 16, 16]
LABELS = ["frame", "timing4", "counters4", "timing16", "counters16"]
CONTRASTS = [(0, 1), (0, 2), (0, 3), (0, 4), (1, 2), (3, 4), (1, 3), (2, 4)]


def schedule():
    plan = []
    for first in (2, 0, 4, 1, 3):
        row = [(first + offset) % 5 for offset in (0, 1, 4, 2, 3)]
        plan.extend(row + row[::-1])
    return plan


def load(base):
    plan = schedule()
    if json.loads((base / "plan.json").read_bytes()) != [plan, MODES, RATES]:
        raise ValueError("schedule mismatch")
    ids = set()
    records = []
    for i, mode in enumerate(plan):
        folder = base / str(i)
        files = list(folder.glob("*/result.json"))
        if len(files) != 1 or not (folder / "verified.json").is_file():
            raise ValueError(f"expected one verified result at index {i}")
        f, = files
        raw = f.read_bytes()
        data = json.loads(raw)
        run, = data["runs"]
        r = run["result"]
        p = r["passes"]
        w = data["window"]
        bid = r["benchmark_id"]
        if json.loads((folder / "verified.json").read_bytes()) != [
                mode, r["avg_fps"], hashlib.sha256(raw).hexdigest()]:
            raise ValueError(f"hash or label mismatch at {i}")
        if not (bid and bid not in ids and data["tag"] == f"cycle_{i}" and not data["errors"]
                and p["mode"] == MODES[mode] and p["sample_every"] == RATES[mode]
                and p["available"] == (mode != 0) and r["ended_naturally"]
                and r["requested_duration_ms"] == 30000 and r["warmup_ms"] == 5000
                and r["scenario"] == "static_terrain" and r["voxy"]["render_system_present"]
                and r["gpu_time_ms"]["available"] and not r["frames_dropped_buffer_full"]
                and w["glfw_visible"] is False and w["glfw_iconified"] is False
                and (w["width"], w["height"]) == (1280, 720)
                and data["hardware"]["gl_renderer"] == "Intel(R) Arc(TM) B580 Graphics"):
            raise ValueError(f"invalid run at {i}")
        ids.add(bid)
        setup = [data["hardware"]["gl_version"], data["settings"], data["instance"],
                 r["camera_start"], r["camera_end"], r["voxy"]["config"], r["options"],
                 sorted((m["id"], m["version"]) for m in data["hardware"]["mods"])]
        if not i:
            expected = setup
        if setup != expected:
            raise ValueError(f"setup changed at {i}")
        records.append((mode, dict(fps=r["avg_fps"], p99=r["frame_time_ms"]["p99"],
                                   dropped=p.get("rows_dropped_buffer_full", 0) or 0)))
    return [dict(records[i:i+5]) for i in range(0, len(plan), 5)]


def interval(values):
    n = len(values)
    mean = stats.mean(values)
    margin = t_critical_two_sided(.05 / len(CONTRASTS), n-1) * stats.stdev(values) / math.sqrt(n)
    return [round(100 * math.expm1(x), 5) for x in (mean, mean-margin, mean+margin)]


def summarize(rows):
    result = {}
    for a, b in CONTRASTS:
        effect = {}
        for metric in ("fps", "p99"):
            logs = [math.log(row[b][metric] / row[a][metric]) for row in rows]
            effect[metric] = interval(logs)
            effect[metric + "_without_interrupted_round"] = interval(logs[:1] + logs[2:])
        result[LABELS[b] + "/" + LABELS[a]] = effect
    return {"rounds": len(rows), "ci_level": 1 - .05 / len(CONTRASTS),
            "order": ["point_pct", "lower_pct", "upper_pct"],
            "dropped_pass_rows": {name: sum(r[i]["dropped"] for r in rows)
                                  for i, name in enumerate(LABELS)},
            "comparisons": result}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    print(json.dumps(summarize(load(parser.parse_args().directory)), indent=2))
