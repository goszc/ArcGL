"""Join timestamped LWJGL calls to measured render intervals in the same JVM."""
import argparse
from bisect import bisect_left
from collections import Counter, defaultdict
import csv
import json
import statistics


def analyze(frames, calls):
    windows = list(csv.DictReader(frames))
    ends = [int(f["end_ns"]) for f in windows]
    if not ends or ends != sorted(set(ends)):
        raise ValueError("invalid frame timeline")
    status = calls.readline().strip()
    if not status.endswith(" dropped=0 transform_errors=0"):
        raise ValueError(status)
    data = defaultdict(list)
    draws = Counter()
    total = 0
    for row in csv.DictReader(calls):
        total += 1
        ts = int(row["start_ns"])
        i = bisect_left(ends, ts)
        if i >= len(ends) or ts < ends[i] - int(windows[i]["render_wall_ns"]):
            continue
        api = row["api"]
        duration = int(row["wall_ns"]) / 1e6
        data[api].append(duration)
        if api.startswith("glMultiDrawElementsIndirectCount"):
            draws[i] += 1
            data[api + "#" + str(draws[i])].append(duration)
    if not data or status.split()[1] != f"count={total}":
        raise ValueError("missing or truncated call data")
    return {k: {"count": len(v), "mean_ms": statistics.mean(v), "median_ms": statistics.median(v),
                "p95_ms": sorted(v)[int(len(v)*.95)]} for k, v in sorted(data.items())}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("frames", type=argparse.FileType("r"))
    parser.add_argument("calls", type=argparse.FileType("r"))
    args = parser.parse_args()
    print(json.dumps(analyze(args.frames, args.calls), indent=2))
