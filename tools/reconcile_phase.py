"""Rebuild the PR #25 comparison tables from the original local evidence."""
import argparse
import contextlib
import hashlib
import io
import json
from pathlib import Path
import re
import sys

import paired_analysis as pa
import run_ab_matrix as matrix

ROOT = Path(__file__).resolve().parents[1]
# Byte pins taken at reconciliation time. They detect subsequent edits, not provenance.
PINS = {
    "20261215-200055-phase_p0_abc_primary": (
        3965156792, "ABC",
        "46a116de17315176fde08d8db4661214e123b77f7479191a17d63676324c2543",
        "33ca546e570335c0c107bc33ee6cb8248e7852a3007032114d7ae235ef890dab"),
    "20261215-202619-phase_p0_ac_confirm": (
        855040707, "AC",
        "e406552aad2ec69ba27bba4ac2782a66df334fa5d46b6e52a1b543c277e9e639",
        "2eaa917dc40048e64ee4b8ea00caa8ca5e4c3f9931fde33ffc83b84f03ee47df"),
}
LABELS = {
    "avg_fps": "avg_fps (primary)", "low_1pct_fps": "1% low FPS",
    "low_0_1pct_fps": "0.1% low FPS", "frame_time_p99_ms": "frame p99 ms",
    "gpu_avg_ms": "GPU avg ms", "render_cpu_avg_ms": "render CPU avg ms",
}


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def pinned(path, digest):
    data = path.read_bytes()
    require(hashlib.sha256(data).hexdigest() == digest, f"changed {path.name}")
    return json.loads(data)


def verify(folder, manifest, schedule, seed, variants):
    planned = matrix.build_schedule(seed, list(variants), 3)
    for source in (manifest["config"], manifest["schedule"], schedule):
        require(source["seed"] == seed and source["blocks"] == 3
                and source["variants"] == list(variants), "protocol mismatch")
    require(schedule["launches"] == planned == manifest["schedule"]["launches"], "schedule")
    require(manifest["status"] == "completed" and not manifest["exclusions"]["count"]
            and not manifest["not_run_launches"], "incomplete matrix")
    seen = set()
    for expected, attempt in zip(planned, manifest["attempts"], strict=True):
        require(attempt["valid"] is True and attempt["status"] == "valid", "invalid attempt")
        require(all(attempt[k] == v for k, v in expected.items() if k != "status"), "order")
        ref = attempt["raw_result"]
        path = (folder / ref["path"]).resolve()
        require(path.is_relative_to((folder / "raw").resolve()), "outside raw")
        raw = pinned(path, ref["sha256"])
        run, = raw["runs"]
        bid = run["result"]["benchmark_id"]
        require(bid and bid not in seen and bid == run["benchmark_id"], "duplicate or invalid job")
        seen.add(bid)
    return "".join(item["variant"] for item in planned)


def analyze(paths):
    buffer = io.StringIO()
    with contextlib.redirect_stdout(buffer):
        code = pa.main([str(paths[0]), "--confirmation", str(paths[1]), "--format", "json",
                        "--compare", "A:B", "--compare", "A:C", "--compare", "B:C",
                        "--bootstrap-seed", "20261215", "--bootstrap-resamples", "5000"])
    require(code == pa.EXIT_INVESTIGATE, "unexpected analysis outcome")
    return json.loads(buffer.getvalue())["analyses"]


def fmt(value):
    return f"{value:+.2f}".replace("-", "−")


def rebuild(base):
    summary = ROOT / "reports/benchmarks/next_phase_summary_20261215.json"
    report = ROOT / "reports/next-phase-report-2026-12-15.md"
    ledger = ROOT / "EXPERIMENTS.md"
    doc = json.loads(summary.read_bytes())
    paths = []
    for key, (name, (seed, variants, mh, sh)) in zip(
            ("primary_matrix", "confirmation_matrix"), PINS.items(), strict=True):
        folder = base / name
        paths.append(folder / "manifest.json")
        m = pinned(paths[-1], mh)
        s = pinned(folder / "schedule.json", sh)
        item = doc[key]
        require(name == item["matrix_id"] == m["matrix_id"], "matrix ID")
        item["launch_order"] = verify(folder, m, s, seed, variants)
        item["seed"] = seed
    primary = doc["primary_matrix"]
    rows = []
    for a in analyze(paths):
        require(a["raw_data_checks"]["raw_files_verified"] == 18 and not a["setup_mismatches"]
                and a["n_pairs"] == 6 and a["decision"] == "INVESTIGATE", "invalid pairs")
        pair = a["baseline_variant"] + ":" + a["candidate_variant"]
        metrics = primary["comparisons"][pair]["metrics"]
        require(set(metrics) == set(LABELS) | {"frame_time_avg_ms"}, "metric set")
        for key in metrics:
            x = a["metrics"][key]
            b = x["bootstrap"]
            require(b["ci_level"] == x["ci_level"] == 1 - .05 / 3, "confidence level")
            point = x["improvement_pct"]
            lo, hi = x["improvement_pct_ci_low"], x["improvement_pct_ci_high"]
            bl, bh = b["improvement_pct_ci_low"], b["improvement_pct_ci_high"]
            metrics[key] = dict(n_pairs=x["n_pairs"], improvement_pct=round(point, 4),
                                ci_low_pct=round(lo, 4), ci_high_pct=round(hi, 4),
                                bootstrap=b, status=x["status"])
            if key in LABELS and (key != "render_cpu_avg_ms" or pair == "A:C"):
                decision = a["decision"] if key == "avg_fps" else x["status"]
                rows.append(f"| {pair.replace(':', ' → ')} | {LABELS[key]} | 6 | {fmt(point)} | "
                            f"{fmt(lo)} | {fmt(hi)} | {fmt(bl)}..{fmt(bh)} | {decision} |")
    require(len(rows) == 16, "missing rows")
    md = report.read_text(encoding="utf8")
    start = md.index("| A → B | avg_fps (primary)")
    end = md.index("\n\n- Schedule/order", start)
    md = (md[:start] + "\n".join(rows) + md[end:]).replace("Bootstrap 95%", "Bootstrap 98.33%")
    md = re.sub(r"schedule seed `[0-9]+`(?:, order `[ABC]+`)?",
                f"schedule seed `{primary['seed']}`, order `{primary['launch_order']}`", md)
    require(primary["launch_order"] in md, "missing protocol")
    log = ledger.read_text(encoding="utf8").replace("2037975981", str(primary["seed"]))
    return {summary: json.dumps(doc, indent=2, ensure_ascii=False, allow_nan=False) + "\n",
            report: md, ledger: log}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", type=Path, default=ROOT / "reports/local/ab_matrices")
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    try:
        changes = {p: t for p, t in rebuild(args.base).items() if p.read_text(encoding="utf8") != t}
        if changes and not args.write:
            print("Stale:", *(p.name for p in changes))
            return 1
        for path, content in changes.items():
            matrix.write_text_atomic(path, content)
        print("Verified 18 primary and 12 confirmation launches.")
        return 0
    except (OSError, ValueError, TypeError, KeyError, IndexError) as exc:
        print(f"Refused: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
