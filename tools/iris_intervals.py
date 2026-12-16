"""Aggregate complete frames of asynchronous Iris debug-group timestamps."""
import collections
import json
import sys
from pathlib import Path


def analyze(lines):
    frames = collections.defaultdict(list)
    for line in lines:
        if "Iris query overflow" in line:
            raise ValueError("timestamp pool exhausted")
        if "IrisTicks " not in line:
            continue
        for item in line.split("IrisTicks ", 1)[1].strip().split("|"):
            if item:
                frame, stamp, label = item.split(",", 2)
                frames[int(frame)].append((int(stamp), label))
    if not frames:
        raise ValueError("no measured frames")
    totals = collections.Counter()
    for events in frames.values():
        if events[0][1] != "outside" or events[-1][1] != "END":
            raise ValueError("incomplete frame")
        for (start, name), (stop, _) in zip(events, events[1:]):
            if stop < start or name == "END":
                raise ValueError("nonmonotonic or duplicate frame")
            totals[name] += stop - start
    return {"frames": len(frames), "exclusive_ms_per_frame": {
        k: round(v / len(frames) / 1e6, 5) for k, v in totals.most_common()}}


if __name__ == "__main__":
    with Path(sys.argv[1]).open(encoding="utf8", errors="replace") as log:
        print(json.dumps(analyze(log), indent=2))
