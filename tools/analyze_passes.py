#!/usr/bin/env python3
"""Summarize ArcGL Diagnostics raw per-pass profiling data (standard library only).

Inputs are raw files written by ArcGL Diagnostics at benchmark finalization
under ``<gameDir>/arcgl-passes/`` (or test fixtures):

* ``*.jsonl``: line 1 ``arcgl.pass.meta.v1`` (metadata, hooks, gaps, query
  stats); ``arcgl.pass.sample.v1`` pass interval rows; optional
  ``arcgl.pass.counters.v1`` CPU-side Voxy counter snapshots.
* ``*.csv``: pass interval rows equivalent to JSONL sample rows (no meta or
  counter rows).

Output schema: ``arcgl.pass.analysis.v1`` (JSON by default, optional text).
The tool computes counts, min/median/p95/p99/max/mean, coverage, dropped query /
invalid sample counters from meta, per-pass inclusive and estimated exclusive
CPU wall / GPU costs, unexplained residual frame CPU/GPU time, counter
summaries, and ranked pass costs with deterministic bootstrap 95% confidence
intervals. Nested inclusive intervals are NEVER added as if exclusive:
exclusive cost = inclusive interval minus the sum of direct children inclusive
intervals for the same frame/parent instance, clamped at zero.

Exit codes:
    0  success (including valid input with zero usable samples)
    2  input/IO/schema/analysis error (missing file, malformed JSON/CSV, bad schema)
    4  invalid command-line usage

Safety: the tool never prints or embeds file contents into error messages,
does not need network access, and does not include input paths in its JSON
output. Treat raw pass files as local diagnostic data.
"""
from __future__ import annotations

import argparse
import csv
import json
import math
import random
import statistics
import sys
from pathlib import Path
from typing import Any, Iterable

VERSION = "0.1.0"

EXIT_OK = 0
EXIT_INPUT = 2
EXIT_USAGE = 4

META_SCHEMA = "arcgl.pass.meta.v1"
SAMPLE_SCHEMA = "arcgl.pass.sample.v1"
COUNTERS_SCHEMA = "arcgl.pass.counters.v1"
ANALYSIS_SCHEMA = "arcgl.pass.analysis.v1"
META_SCHEMAS = (META_SCHEMA, SAMPLE_SCHEMA, COUNTERS_SCHEMA)

CSV_COLUMNS = [
    "schema", "frame_id", "frame_sample_index", "benchmark_id", "scenario_id", "phase_id",
    "phase", "context_id", "pass", "pass_id", "parent_pass", "parent_instance", "instance",
    "depth", "gpu_ns", "cpu_wall_ns", "frame_period_ns", "frame_cpu_ns", "frame_gpu_ns",
]

NUMERIC_COUNTER_KEYS = [
    "active_sections", "geometry_section_count", "geometry_max_section_count",
    "geometry_used_bytes", "geometry_capacity_bytes", "render_gen_tasks", "model_processing",
    "viewport_frame_id", "viewport_width", "viewport_height",
]
BOOL_COUNTER_KEYS = ["voxy_present", "node_manager_has_work", "model_queues_empty"]
REQUIRED_SAMPLE_INTS = ("frame_id", "pass_id", "gpu_ns", "cpu_wall_ns", "frame_period_ns", "frame_cpu_ns")
OPTIONAL_SAMPLE_INTS = ("frame_sample_index", "phase_id", "context_id", "parent_instance", "instance", "depth")


class AnalysisError(Exception):
    """Input or schema error mapped to exit code 2."""


class _ArgumentParser(argparse.ArgumentParser):
    def error(self, message: str) -> None:  # type: ignore[override]
        self.print_usage(sys.stderr)
        self.exit(EXIT_USAGE, f"{self.prog}: error: {message}\n")


# ---------------------------------------------------------------------------
# Input loading
# ---------------------------------------------------------------------------


def _detect_format(path: Path) -> str:
    try:
        with path.open("r", encoding="utf-8-sig", newline="") as fh:
            for line in fh:
                if not line.strip():
                    continue
                return "jsonl" if line.lstrip().startswith("{") else "csv"
    except OSError as exc:
        raise AnalysisError(f"cannot read input file: {exc.strerror or exc.__class__.__name__}") from None
    raise AnalysisError("input file is empty")


def _as_int(value: Any, field: str, *, required: bool = True) -> int | None:
    if value is None or value == "":
        if required:
            raise AnalysisError(f"missing required integer field {field!r}")
        return None
    if isinstance(value, bool) or isinstance(value, float) and not value.is_integer():
        raise AnalysisError(f"field {field!r} must be an integer")
    try:
        return int(value)
    except (TypeError, ValueError):
        raise AnalysisError(f"field {field!r} must be an integer") from None


def _as_str(value: Any, field: str, *, required: bool = True) -> str | None:
    if value is None or value == "":
        if required:
            raise AnalysisError(f"missing required string field {field!r}")
        return None
    if not isinstance(value, str):
        raise AnalysisError(f"field {field!r} must be a string")
    return value


def _normalize_sample(obj: dict[str, Any], where: str) -> dict[str, Any]:
    schema = obj.get("schema")
    if schema != SAMPLE_SCHEMA:
        raise AnalysisError(f"{where}: unexpected pass sample schema")
    row: dict[str, Any] = {"schema": SAMPLE_SCHEMA}
    for k in REQUIRED_SAMPLE_INTS:
        row[k] = _as_int(obj.get(k), k)
    for k in OPTIONAL_SAMPLE_INTS:
        row[k] = _as_int(obj.get(k), k, required=False)
    row["frame_gpu_ns"] = _as_int(obj.get("frame_gpu_ns"), "frame_gpu_ns", required=False)
    row["benchmark_id"] = _as_str(obj.get("benchmark_id"), "benchmark_id", required=False)
    row["scenario_id"] = _as_str(obj.get("scenario_id"), "scenario_id", required=False)
    row["phase"] = _as_str(obj.get("phase"), "phase", required=True)
    row["pass"] = _as_str(obj.get("pass"), "pass", required=True)
    row["parent_pass"] = _as_str(obj.get("parent_pass"), "parent_pass", required=False)
    return row


def load_input(path: Path) -> dict[str, Any]:
    fmt = _detect_format(path)
    meta: dict[str, Any] | None = None
    samples: list[dict[str, Any]] = []
    counters: list[dict[str, Any]] = []
    unknown_schema_lines = 0
    if fmt == "jsonl":
        try:
            text = path.read_text(encoding="utf-8-sig")
        except OSError as exc:
            raise AnalysisError(f"cannot read input file: {exc.strerror or exc.__class__.__name__}") from None
        for line_no, line in enumerate(text.splitlines(), start=1):
            if not line.strip():
                continue
            try:
                obj = json.loads(line)
            except json.JSONDecodeError as exc:
                raise AnalysisError(f"line {line_no}: invalid JSON ({exc.msg})") from None
            if not isinstance(obj, dict):
                raise AnalysisError(f"line {line_no}: expected a JSON object")
            schema = obj.get("schema")
            if schema == META_SCHEMA:
                if meta is not None:
                    raise AnalysisError(f"line {line_no}: duplicate meta record")
                meta = obj
            elif schema == SAMPLE_SCHEMA:
                samples.append(_normalize_sample(obj, f"line {line_no}"))
            elif schema == COUNTERS_SCHEMA:
                counters.append(_normalize_counter(obj, f"line {line_no}"))
            else:
                unknown_schema_lines += 1
    else:
        try:
            with path.open("r", encoding="utf-8-sig", newline="") as fh:
                reader = csv.DictReader(fh)
                if reader.fieldnames is None or "schema" not in reader.fieldnames:
                    raise AnalysisError("CSV header missing schema column")
                for row_no, raw in enumerate(reader, start=2):
                    if not raw or not any((v or "").strip() for v in raw.values()):
                        continue
                    if raw.get("schema") != SAMPLE_SCHEMA:
                        unknown_schema_lines += 1
                        continue
                    samples.append(_normalize_sample(raw, f"row {row_no}"))
        except OSError as exc:
            raise AnalysisError(f"cannot read input file: {exc.strerror or exc.__class__.__name__}") from None
    if meta is None and not samples and not counters:
        raise AnalysisError("no arcgl.pass.* records found")
    return {
        "format": fmt,
        "meta": meta,
        "samples": samples,
        "counters": counters,
        "unknown_schema_lines": unknown_schema_lines,
    }


def _normalize_counter(obj: dict[str, Any], where: str) -> dict[str, Any]:
    row: dict[str, Any] = {
        "schema": COUNTERS_SCHEMA,
        "frame_id": _as_int(obj.get("frame_id"), "frame_id"),
        "frame_sample_index": _as_int(obj.get("frame_sample_index"), "frame_sample_index", required=False),
        "benchmark_id": _as_str(obj.get("benchmark_id"), "benchmark_id", required=False),
        "scenario_id": _as_str(obj.get("scenario_id"), "scenario_id", required=False),
        "phase_id": _as_int(obj.get("phase_id"), "phase_id", required=False),
        "phase": _as_str(obj.get("phase"), "phase", required=False),
        "context_id": _as_int(obj.get("context_id"), "context_id", required=False),
        "available": bool(obj.get("available", False)),
        "unavailable_reason": obj.get("unavailable_reason") if isinstance(obj.get("unavailable_reason"), str) else None,
    }
    c = obj.get("counters")
    if not isinstance(c, dict):
        raise AnalysisError(f"{where}: counters record missing counters object")
    clean: dict[str, Any] = {}
    for k in NUMERIC_COUNTER_KEYS:
        v = c.get(k)
        if v is None:
            clean[k] = None
        else:
            clean[k] = _as_int(v, f"counters.{k}")
    for k in BOOL_COUNTER_KEYS:
        v = c.get(k)
        clean[k] = v if isinstance(v, bool) else None
    row["counters"] = clean
    return row


# ---------------------------------------------------------------------------
# Statistics helpers (linear-interpolated percentiles, matching StatsUtil)
# ---------------------------------------------------------------------------


def percentile(sorted_values: list[float], q: float) -> float | None:
    n = len(sorted_values)
    if n == 0:
        return None
    if n == 1:
        return sorted_values[0]
    pos = q * (n - 1)
    lo = int(math.floor(pos))
    hi = int(math.ceil(pos))
    if lo == hi:
        return sorted_values[lo]
    frac = pos - lo
    return sorted_values[lo] + (sorted_values[hi] - sorted_values[lo]) * frac


def _r(value: float | None, digits: int = 6) -> float | None:
    if value is None or not math.isfinite(value):
        return None
    return round(value, digits)


def stats_ms(values_ms: Iterable[float]) -> dict[str, Any]:
    vals = sorted(float(v) for v in values_ms)
    n = len(vals)
    if n == 0:
        return {"samples": 0, "min": None, "median": None, "p95": None, "p99": None, "max": None, "mean": None}
    return {
        "samples": n,
        "min": _r(vals[0]),
        "median": _r(percentile(vals, 0.50)),
        "p95": _r(percentile(vals, 0.95)),
        "p99": _r(percentile(vals, 0.99)),
        "max": _r(vals[-1]),
        "mean": _r(statistics.fmean(vals)),
    }


def stats_raw(values: Iterable[float]) -> dict[str, Any]:
    vals = sorted(float(v) for v in values)
    n = len(vals)
    if n == 0:
        return {"samples": 0, "min": None, "median": None, "p95": None, "p99": None, "max": None, "mean": None}
    return {
        "samples": n,
        "min": _r(vals[0]),
        "median": _r(percentile(vals, 0.50)),
        "p95": _r(percentile(vals, 0.95)),
        "p99": _r(percentile(vals, 0.99)),
        "max": _r(vals[-1]),
        "mean": _r(statistics.fmean(vals), 6),
    }


def bootstrap_mean_ci(values: list[float], iterations: int, rng: random.Random) -> dict[str, Any]:
    n = len(values)
    if n == 0:
        return {"estimate_mean": None, "ci95_low": None, "ci95_high": None}
    mean = statistics.fmean(values)
    if iterations <= 0:
        return {"estimate_mean": _r(mean), "ci95_low": None, "ci95_high": None}
    means: list[float] = []
    for _ in range(iterations):
        total = 0.0
        for _ in range(n):
            total += values[rng.randrange(n)]
        means.append(total / n)
    means.sort()
    return {
        "estimate_mean": _r(mean),
        "ci95_low": _r(percentile(means, 0.025)),
        "ci95_high": _r(percentile(means, 0.975)),
    }


# ---------------------------------------------------------------------------
# Analysis
# ---------------------------------------------------------------------------


def analyze(data: dict[str, Any], *, benchmark_filter: str | None, bootstrap: int, seed: int) -> dict[str, Any]:
    meta = data.get("meta")
    samples_all: list[dict[str, Any]] = data["samples"]
    counters_all: list[dict[str, Any]] = data["counters"]

    expected_benchmark = benchmark_filter
    if expected_benchmark is None and isinstance(meta, dict):
        mb = meta.get("benchmark_id")
        if isinstance(mb, str) and mb:
            expected_benchmark = mb

    filtered = {"other_benchmark_id": 0, "other_phase": 0, "missing_identity": 0}
    rows: list[dict[str, Any]] = []
    for row in samples_all:
        if expected_benchmark is not None and row.get("benchmark_id") != expected_benchmark:
            filtered["other_benchmark_id"] += 1
            continue
        if row.get("phase") != "measure":
            filtered["other_phase"] += 1
            continue
        if row.get("benchmark_id") is None and expected_benchmark is not None:
            filtered["missing_identity"] += 1
            continue
        rows.append(row)

    counter_rows: list[dict[str, Any]] = []
    counters_filtered = {"other_benchmark_id": 0, "other_phase": 0}
    for row in counters_all:
        if expected_benchmark is not None and row.get("benchmark_id") != expected_benchmark:
            counters_filtered["other_benchmark_id"] += 1
            continue
        if row.get("phase") not in (None, "measure"):
            counters_filtered["other_phase"] += 1
            continue
        counter_rows.append(row)

    # Child exclusive sums keyed by the parent interval instance.
    child_sum_gpu_ms: dict[tuple[int, str, int | None], float] = {}
    child_sum_cpu_ms: dict[tuple[int, str, int | None], float] = {}
    for row in rows:
        parent = row.get("parent_pass")
        if parent:
            key = (row["frame_id"], parent, row.get("parent_instance"))
            child_sum_gpu_ms[key] = child_sum_gpu_ms.get(key, 0.0) + row["gpu_ns"] / 1e6
            child_sum_cpu_ms[key] = child_sum_cpu_ms.get(key, 0.0) + row["cpu_wall_ns"] / 1e6

    per_pass: dict[str, dict[str, Any]] = {}
    frames_pass: dict[str, set[int]] = {}
    parents_pass: dict[str, set[str]] = {}
    clamped_components = 0
    for row in rows:
        name = row["pass"]
        entry = per_pass.setdefault(name, {
            "pass": name,
            "pass_id": row["pass_id"],
            "inclusive": True,
            "samples": 0,
            "gpu_ms": [],
            "cpu_wall_ms": [],
            "exclusive_gpu_ms": [],
            "exclusive_cpu_wall_ms": [],
            "parents_observed": set(),
        })
        key = (row["frame_id"], name, row.get("instance"))
        eg = row["gpu_ns"] / 1e6 - child_sum_gpu_ms.get(key, 0.0)
        ec = row["cpu_wall_ns"] / 1e6 - child_sum_cpu_ms.get(key, 0.0)
        if eg < 0:
            eg = 0.0
            clamped_components += 1
        if ec < 0:
            ec = 0.0
            clamped_components += 1
        entry["samples"] += 1
        entry["gpu_ms"].append(row["gpu_ns"] / 1e6)
        entry["cpu_wall_ms"].append(row["cpu_wall_ns"] / 1e6)
        entry["exclusive_gpu_ms"].append(eg)
        entry["exclusive_cpu_wall_ms"].append(ec)
        frames_pass.setdefault(name, set()).add(row["frame_id"])
        if row.get("parent_pass"):
            parents_pass.setdefault(name, set()).add(row["parent_pass"])

    # Frame-level residual analysis.
    frames: dict[int, dict[str, Any]] = {}
    for row in rows:
        f = frames.setdefault(row["frame_id"], {
            "frame_cpu_ns": row["frame_cpu_ns"],
            "frame_period_ns": row["frame_period_ns"],
            "frame_gpu_ns": None,
            "top_cpu_ms": 0.0,
            "top_gpu_ms": 0.0,
            "gpu_inconsistent": False,
        })
        if row.get("frame_gpu_ns") is not None:
            if f["frame_gpu_ns"] is None:
                f["frame_gpu_ns"] = row["frame_gpu_ns"]
            elif f["frame_gpu_ns"] != row["frame_gpu_ns"]:
                f["gpu_inconsistent"] = True
        if not row.get("parent_pass"):
            f["top_cpu_ms"] += row["cpu_wall_ns"] / 1e6
            f["top_gpu_ms"] += row["gpu_ns"] / 1e6

    frame_cpu_ms: list[float] = []
    unattr_cpu_ms: list[float] = []
    frame_gpu_ms: list[float] = []
    unattr_gpu_ms: list[float] = []
    frame_period_ms: list[float] = []
    neg_cpu = 0
    neg_gpu = 0
    inconsistent_gpu_frames = 0
    for f in frames.values():
        fc = f["frame_cpu_ns"] / 1e6
        uc = fc - f["top_cpu_ms"]
        frame_cpu_ms.append(fc)
        unattr_cpu_ms.append(uc)
        if uc < 0:
            neg_cpu += 1
        frame_period_ms.append(f["frame_period_ns"] / 1e6)
        if f["gpu_inconsistent"]:
            inconsistent_gpu_frames += 1
        if f["frame_gpu_ns"] is not None and f["frame_gpu_ns"] > 0:
            fg = f["frame_gpu_ns"] / 1e6
            ug = fg - f["top_gpu_ms"]
            frame_gpu_ms.append(fg)
            unattr_gpu_ms.append(ug)
            if ug < 0:
                neg_gpu += 1

    # Coverage from meta hooks/gaps if present.
    meta_hooks: dict[str, Any] = {}
    meta_gaps: list[Any] = []
    if isinstance(meta, dict):
        if isinstance(meta.get("hooks"), dict):
            meta_hooks = meta["hooks"]
        if isinstance(meta.get("gaps"), list):
            meta_gaps = meta["gaps"]

    passes_entries: list[dict[str, Any]] = []
    observed_names = set(per_pass.keys())
    all_names = list(observed_names)
    for name in meta_hooks:
        if name not in observed_names:
            all_names.append(name)
    all_names.sort(key=lambda n: (per_pass[n]["pass_id"] if n in per_pass else 10**9, n))

    for name in all_names:
        if name in per_pass:
            e = per_pass[name]
            parents = sorted(parents_pass.get(name, set()))
            frames_n = len(frames_pass.get(name, set()))
            hook = meta_hooks.get(name) if isinstance(meta_hooks.get(name), dict) else None
            passes_entries.append({
                "pass": name,
                "pass_id": e["pass_id"],
                "inclusive": True,
                "samples": e["samples"],
                "frames_observed": frames_n,
                "invocations_per_frame_mean": _r(e["samples"] / frames_n) if frames_n else None,
                "parents_observed": parents,
                "gpu_ms": stats_ms(e["gpu_ms"]),
                "cpu_wall_ms": stats_ms(e["cpu_wall_ms"]),
                "exclusive_gpu_ms": stats_ms(e["exclusive_gpu_ms"]),
                "exclusive_cpu_wall_ms": stats_ms(e["exclusive_cpu_wall_ms"]),
                "hook_status": hook.get("status") if hook else None,
                "hook_reason": hook.get("reason") if hook else None,
                "observed": True,
                "coverage_reason": None,
            })
        else:
            hook = meta_hooks.get(name) if isinstance(meta_hooks.get(name), dict) else {}
            status = hook.get("status")
            reason = hook.get("reason")
            if not reason:
                reason = ("hook registered but not observed in analyzed rows"
                          if status == "hooked" else "hook not available/applied (see meta hooks/gaps)")
            passes_entries.append({
                "pass": name,
                "pass_id": None,
                "inclusive": True,
                "samples": 0,
                "frames_observed": 0,
                "invocations_per_frame_mean": None,
                "parents_observed": [],
                "gpu_ms": None,
                "cpu_wall_ms": None,
                "exclusive_gpu_ms": None,
                "exclusive_cpu_wall_ms": None,
                "hook_status": status,
                "hook_reason": reason,
                "observed": False,
                "coverage_reason": reason,
            })

    # Ranked costs with deterministic bootstrap uncertainty.
    rng = random.Random(seed)
    top_level_total_gpu = 0.0
    top_level_total_cpu = 0.0
    for row in rows:
        if not row.get("parent_pass"):
            top_level_total_gpu += row["gpu_ns"] / 1e6
            top_level_total_cpu += row["cpu_wall_ns"] / 1e6

    def ranking(kind: str, field: str, total_top: float) -> list[dict[str, Any]]:
        items = []
        for name, e in per_pass.items():
            vals = e[field]
            if not vals:
                continue
            ci = bootstrap_mean_ci(vals, bootstrap, rng)
            sorted_vals = sorted(vals)
            total = sum(vals)
            items.append({
                "pass": name,
                "metric": kind,
                "estimate_mean_ms": ci["estimate_mean"],
                "median_ms": _r(percentile(sorted_vals, 0.50)),
                "ci95_low_ms": ci["ci95_low"],
                "ci95_high_ms": ci["ci95_high"],
                "samples": len(vals),
                "frames_observed": len(frames_pass.get(name, set())),
                "total_ms": _r(total),
                "share_of_top_level_pct": _r(100.0 * total / total_top) if total_top > 0 else None,
            })
        items.sort(key=lambda x: (-(x["estimate_mean_ms"] or 0.0), x["pass"]))
        for i, item in enumerate(items, start=1):
            item["rank"] = i
        return items

    ranked_gpu = ranking("gpu_exclusive", "exclusive_gpu_ms", top_level_total_gpu)
    ranked_cpu = ranking("cpu_wall_exclusive", "exclusive_cpu_wall_ms", top_level_total_cpu)

    # Counters summary.
    counters_summary: dict[str, Any] | None = None
    if counter_rows:
        avail = sum(1 for r in counter_rows if r.get("available"))
        reasons: dict[str, int] = {}
        for r in counter_rows:
            reason = r.get("unavailable_reason")
            if reason and len(reasons) < 8:
                reasons[reason] = reasons.get(reason, 0) + 1
        metrics: dict[str, Any] = {}
        for k in NUMERIC_COUNTER_KEYS:
            vals = [r["counters"][k] for r in counter_rows if r["counters"].get(k) is not None]
            metrics[k] = stats_raw(vals)
        for k in BOOL_COUNTER_KEYS:
            vals = [r["counters"][k] for r in counter_rows if isinstance(r["counters"].get(k), bool)]
            t = sum(1 for v in vals if v)
            metrics[k] = {
                "samples": len(vals),
                "true_count": t,
                "false_count": len(vals) - t,
                "true_fraction": _r(t / len(vals)) if vals else None,
            }
        counters_summary = {
            "observations": len(counter_rows),
            "available_observations": avail,
            "unavailable_reason_counts": reasons,
            "metrics": metrics,
        }

    # Coverage / query stats.
    query_stats = meta.get("query_stats") if isinstance(meta, dict) and isinstance(meta.get("query_stats"), dict) else None
    pass_q = (query_stats or {}).get("pass_timestamp_queries") if isinstance(query_stats, dict) else None
    whole_gpu = (query_stats or {}).get("whole_frame_gpu") if isinstance(query_stats, dict) else None
    frames_observed = len(frames)
    frames_recorded = meta.get("frames_recorded") if isinstance(meta, dict) else None
    if not isinstance(frames_recorded, int) or isinstance(frames_recorded, bool) or frames_recorded < 0:
        frames_recorded = None
    coverage = {
        "meta_present": meta is not None,
        "benchmark_id": expected_benchmark,
        "scenario_id": meta.get("scenario_id") if isinstance(meta, dict) else None,
        "mode": meta.get("mode") if isinstance(meta, dict) else None,
        "sample_every": meta.get("sample_every") if isinstance(meta, dict) else None,
        "frames_observed": frames_observed,
        "frames_recorded_in_job": frames_recorded,
        "coverage_fraction": _r(frames_observed / frames_recorded) if frames_recorded else None,
        "rows_analyzed": len(rows),
        "rows_filtered_out": filtered,
        "counter_rows_analyzed": len(counter_rows),
        "counter_rows_filtered_out": counters_filtered,
        "unknown_schema_lines": data.get("unknown_schema_lines", 0),
        "passes_observed": [p["pass"] for p in passes_entries if p["observed"]],
        "passes_not_observed": [
            {"pass": p["pass"], "hook_status": p.get("hook_status"), "reason": p.get("coverage_reason")}
            for p in passes_entries if not p["observed"]
        ],
        "hooks": meta_hooks or None,
        "gaps": meta_gaps,
        "query_stats": query_stats,
        "dropped_queries": pass_q.get("dropped_queries") if isinstance(pass_q, dict) else None,
        "dropped_frames": pass_q.get("dropped_frames") if isinstance(pass_q, dict) else None,
        "invalid_samples": pass_q.get("invalid_samples") if isinstance(pass_q, dict) else None,
        "submitted_markers": pass_q.get("submitted_markers") if isinstance(pass_q, dict) else None,
        "completed_markers": pass_q.get("completed_markers") if isinstance(pass_q, dict) else None,
        "pending_frames_at_finalize": pass_q.get("pending_frames") if isinstance(pass_q, dict) else None,
        "whole_frame_gpu": whole_gpu,
        "rows_dropped_buffer_full": meta.get("rows_dropped_buffer_full") if isinstance(meta, dict) else None,
        "counter_rows_dropped_buffer_full": meta.get("counter_rows_dropped_buffer_full") if isinstance(meta, dict) else None,
    }

    residuals = {
        "formula": (
            "unattributed_frame_cpu_ms = frame_cpu_ms - sum(top-level pass cpu_wall_ms for that frame); "
            "unattributed_frame_gpu_ms = frame_gpu_ms - sum(top-level pass gpu_ms for that frame). "
            "Only instrumented Voxy passes are subtracted, so the residual includes non-Voxy engine work, "
            "gaps between Voxy passes and uninstrumented Voxy work; it is not attributed to any pass."
        ),
        "frames_analyzed": len(frames),
        "frames_with_frame_gpu": len(frame_gpu_ms),
        "inconsistent_frame_gpu_frames": inconsistent_gpu_frames,
        "frame_period_ms": stats_ms(frame_period_ms),
        "frame_cpu_ms": stats_ms(frame_cpu_ms),
        "unattributed_frame_cpu_ms": stats_ms(unattr_cpu_ms),
        "negative_cpu_residual_frames": neg_cpu,
        "frame_gpu_ms": stats_ms(frame_gpu_ms),
        "unattributed_frame_gpu_ms": stats_ms(unattr_gpu_ms),
        "negative_gpu_residual_frames": neg_gpu,
        "clamped_exclusive_components": clamped_components,
    }

    out = {
        "schema": ANALYSIS_SCHEMA,
        "tool_version": VERSION,
        "input_format": data["format"],
        "benchmark_id": expected_benchmark,
        "scenario_id": coverage["scenario_id"],
        "mode": coverage["mode"],
        "sample_every": coverage["sample_every"],
        "rows_analyzed": len(rows),
        "frames_observed": frames_observed,
        "passes": passes_entries,
        "coverage": coverage,
        "residuals": residuals,
        "ranked_costs": {
            "method": (
                "ranked by estimated exclusive mean ms per invocation; 95% confidence interval is a deterministic "
                "percentile bootstrap of the mean over pass interval samples (statistical uncertainty only; "
                "does not cover systematic timing/overhead error). Inclusive values are not added as exclusive."
            ),
            "bootstrap_iterations": bootstrap,
            "seed": seed,
            "gpu": ranked_gpu,
            "cpu_wall": ranked_cpu,
        },
        "counters": counters_summary,
        "limitations": [
            "Only Voxy 0.2.19-beta render-thread passes hooked by ArcGL Diagnostics are represented; non-Voxy engine work stays in the frame residual.",
            "GPU intervals are GL_TIMESTAMP marker deltas (inclusive); exclusive values subtract direct children per frame/parent instance and clamp at zero.",
            "CPU wall values are render-thread monotonic durations between hook entry/exit markers (inclusive; include nested child CPU time).",
            "Pass timing overhead is not measured by this tool; validate pass mode against frame-only on B580 before accepting clean performance comparisons.",
            "Dropped/invalid/pending query counters are session-scoped snapshots from the raw meta line; CSV input lacks meta/query counters.",
        ],
    }
    return out


# ---------------------------------------------------------------------------
# Rendering
# ---------------------------------------------------------------------------


def _fmt(v: Any) -> str:
    if v is None:
        return "-"
    if isinstance(v, float):
        return f"{v:.3f}"
    return str(v)


def render_text(analysis: dict[str, Any], top: int) -> str:
    lines: list[str] = []
    lines.append(f"ArcGL pass analysis ({analysis['schema']})")
    lines.append(f"benchmark_id: {_fmt(analysis.get('benchmark_id'))}  scenario: {_fmt(analysis.get('scenario_id'))}  "
                 f"mode: {_fmt(analysis.get('mode'))}  sample_every: {_fmt(analysis.get('sample_every'))}")
    cov = analysis["coverage"]
    lines.append(f"rows_analyzed: {analysis['rows_analyzed']}  frames_observed: {analysis['frames_observed']}  "
                 f"coverage_fraction: {_fmt(cov.get('coverage_fraction'))}")
    fo = cov.get("rows_filtered_out") or {}
    lines.append(f"filtered_out: other_benchmark={fo.get('other_benchmark_id', 0)} other_phase={fo.get('other_phase', 0)}")
    lines.append(f"query_stats: dropped_queries={_fmt(cov.get('dropped_queries'))} dropped_frames={_fmt(cov.get('dropped_frames'))} "
                 f"invalid_samples={_fmt(cov.get('invalid_samples'))} pending_frames_at_finalize={_fmt(cov.get('pending_frames_at_finalize'))}")
    lines.append("")
    lines.append(f"{'pass':34s} {'samples':>7s} {'frames':>7s} {'gpu_mean':>10s} {'gpu_p95':>10s} {'excl_gpu':>10s} {'cpu_mean':>10s} {'excl_cpu':>10s}")
    for p in sorted(analysis["passes"], key=lambda x: x.get("pass_id") or 999):
        g = p.get("gpu_ms") or {}
        eg = p.get("exclusive_gpu_ms") or {}
        c = p.get("cpu_wall_ms") or {}
        ec = p.get("exclusive_cpu_wall_ms") or {}
        lines.append(
            f"{p['pass']:34s} {p['samples']:7d} {p['frames_observed']:7d} "
            f"{_fmt(g.get('mean')):>10s} {_fmt(g.get('p95')):>10s} {_fmt(eg.get('mean')):>10s} "
            f"{_fmt(c.get('mean')):>10s} {_fmt(ec.get('mean')):>10s}"
        )
    lines.append("")
    lines.append(f"Top {top} passes by exclusive GPU mean (ms/invocation, 95% CI):")
    for item in analysis["ranked_costs"]["gpu"][:top]:
        lines.append(f"  #{item['rank']:2d} {item['pass']:34s} mean={_fmt(item['estimate_mean_ms'])} "
                     f"median={_fmt(item['median_ms'])} CI=[{_fmt(item['ci95_low_ms'])}, {_fmt(item['ci95_high_ms'])}] "
                     f"share={_fmt(item.get('share_of_top_level_pct'))}%")
    lines.append("")
    res = analysis["residuals"]
    lines.append("Residual frame time (ms):")
    for key in ("frame_cpu_ms", "unattributed_frame_cpu_ms", "frame_gpu_ms", "unattributed_frame_gpu_ms"):
        st = res.get(key) or {}
        lines.append(f"  {key:28s} mean={_fmt(st.get('mean'))} median={_fmt(st.get('median'))} p99={_fmt(st.get('p99'))}")
    lines.append(f"  negative_cpu_residual_frames={res.get('negative_cpu_residual_frames')} "
                 f"negative_gpu_residual_frames={res.get('negative_gpu_residual_frames')} "
                 f"clamped_exclusive_components={res.get('clamped_exclusive_components')}")
    not_obs = cov.get("passes_not_observed") or []
    if not_obs:
        lines.append("")
        lines.append("Not observed / gaps:")
        for item in not_obs:
            lines.append(f"  {item.get('pass')}: {item.get('hook_status')} - {item.get('reason')}")
    return "\n".join(lines) + "\n"


def build_parser() -> argparse.ArgumentParser:
    epilog = """\
input:
  raw JSONL (arcgl.pass.meta.v1 + arcgl.pass.sample.v1 + optional
  arcgl.pass.counters.v1) or CSV (arcgl.pass.sample.v1 columns) produced by
  ArcGL Diagnostics under <gameDir>/arcgl-passes/ or synthetic fixtures.

output:
  JSON schema arcgl.pass.analysis.v1 by default (--format text for humans).

exit codes:
  0 success (valid input, including zero usable samples)
  2 input/IO/schema/analysis error
  4 invalid command-line usage

examples:
  python tools/analyze_passes.py reports/local/arcgl-passes/bench_0123456789abcdef.jsonl
  python tools/analyze_passes.py raw.jsonl --format text --top 8
  python tools/analyze_passes.py raw.jsonl --out reports/local/analysis.json --bootstrap 2000 --seed 1
"""
    parser = _ArgumentParser(
        prog="analyze_passes.py",
        description="Summarize ArcGL raw per-pass profiling data (nested inclusive/exclusive pass costs, coverage and residuals).",
        epilog=epilog,
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument("--version", action="version", version=f"analyze_passes.py {VERSION}")
    parser.add_argument("input", metavar="INPUT", help="raw pass JSONL or CSV file")
    parser.add_argument("--format", choices=("json", "text"), default="json", help="output format (default: json)")
    parser.add_argument("--out", metavar="FILE", default=None, help="also write output to FILE")
    parser.add_argument("--bootstrap", type=int, default=1000, metavar="N", help="bootstrap resamples for 95%% CI (default: 1000; 0 disables CI)")
    parser.add_argument("--seed", type=int, default=20261215, metavar="N", help="deterministic bootstrap seed (default: 20261215)")
    parser.add_argument("--top", type=int, default=10, metavar="N", help="entries in text ranking (default: 10)")
    parser.add_argument("--benchmark-id", default=None, metavar="ID", help="only analyze rows for this benchmark id (default: meta benchmark_id)")
    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    if args.bootstrap < 0 or args.bootstrap > 100000:
        parser.error("--bootstrap must be in [0, 100000]")
    if args.top < 1:
        parser.error("--top must be >= 1")
    try:
        data = load_input(Path(args.input))
        analysis = analyze(data, benchmark_filter=args.benchmark_id, bootstrap=args.bootstrap, seed=args.seed)
        if args.format == "json":
            text = json.dumps(analysis, indent=2, ensure_ascii=False, allow_nan=False) + "\n"
        else:
            text = render_text(analysis, args.top)
    except AnalysisError as exc:
        sys.stderr.write(f"analyze_passes.py: error: {exc}\n")
        return EXIT_INPUT
    if args.out:
        try:
            out_path = Path(args.out)
            out_path.parent.mkdir(parents=True, exist_ok=True)
            out_path.write_text(text, encoding="utf-8")
        except OSError as exc:
            sys.stderr.write(f"analyze_passes.py: error: cannot write output: {exc.strerror or exc.__class__.__name__}\n")
            return EXIT_INPUT
    sys.stdout.write(text)
    sys.stdout.flush()
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
