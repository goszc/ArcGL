#!/usr/bin/env python3
"""Compare ArcGL benchmark baseline/candidate JSON results.

Reads two benchmark result JSON files, extracts avg FPS, 1% / 0.1% low FPS,
frametime p99 and GPU frame time when present, computes deltas and applies
predeclared acceptance thresholds (default noise threshold 3%).

Predeclared decision logic (all thresholds configurable):
  * REVERT      - candidate/baseline reports a correctness or stability FAIL,
                  or any measured metric regresses by more than the regression
                  threshold (default: noise threshold, 3%).
  * KEEP        - avg FPS improves by more than the KEEP threshold (default:
                  noise threshold, 3%) with no meaningful regression in any
                  measured metric. With --correctness-fix (or metadata
                  change_type="correctness"), a correctness-only change is KEEP
                  when no metric regresses beyond the threshold, even without an
                  FPS gain. A setup mismatch (GPU/renderer, driver, scenario,
                  settings, benchmark version) downgrades KEEP to INVESTIGATE.
  * INVESTIGATE - everything else: change within noise, uncertain/mixed signal,
                  missing avg FPS, setup mismatch, or enforced run-count shortfall.

Directions: higher is better for avg FPS and low FPS; lower is better for
frametime p99 and GPU time. improvement_pct is positive when the candidate is
better (delta_pct = (candidate - baseline) / baseline * 100 as raw change).
A change counts only when its magnitude is strictly greater than the threshold.

Exit codes: 0 KEEP, 1 REVERT, 2 INVESTIGATE, 3 usage/data error.

Expected input schema (tolerant): a JSON object with metrics at top level,
under "metrics"/"summary"/"aggregate"/"result", and/or as a "runs" list of
per-run objects. Metric aliases are matched case/separator-insensitively.
Unavailable metrics are reported as null with a reason, never fabricated zero.
"""
from __future__ import annotations

import argparse
import datetime as _dt
import json
import math
import statistics
import sys
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Iterable, Mapping, Sequence

SCHEMA = "arcgl.compare.v1"
DEFAULT_NOISE_PCT = 3.0
DEFAULT_MIN_RUNS = 5

EXIT_KEEP = 0
EXIT_REVERT = 1
EXIT_INVESTIGATE = 2
EXIT_ERROR = 3


def _norm_key(key: str) -> str:
    out = []
    prev_us = False
    for ch in str(key).strip().lower():
        if ch.isalnum():
            out.append(ch)
            prev_us = False
        else:
            if not prev_us:
                out.append("_")
                prev_us = True
    return "".join(out).strip("_")


@dataclass(frozen=True)
class MetricSpec:
    key: str
    label: str
    higher_is_better: bool
    aliases: tuple[str, ...]
    primary: bool = False
    normalized_aliases: frozenset[str] = field(init=False, repr=False)

    def __post_init__(self) -> None:
        object.__setattr__(
            self,
            "normalized_aliases",
            frozenset(_norm_key(a) for a in (self.key,) + self.aliases),
        )


METRICS: tuple[MetricSpec, ...] = (
    MetricSpec(
        "avg_fps",
        "avg FPS",
        True,
        (
            "average_fps",
            "mean_fps",
            "fps_avg",
            "fps_mean",
            "fps_average",
            "avg_frame_rate",
            "average_frame_rate",
            "avg_fps",
        ),
        primary=True,
    ),
    MetricSpec(
        "fps_1pct_low",
        "1% low FPS",
        True,
        (
            "fps_1pct_low",
            "fps_1pct_lows",
            "fps_1pct_low_avg",
            "1pct_low_fps",
            "low_1pct_fps",
            "low_1_fps",
            "one_percent_low_fps",
            "one_pct_low_fps",
            "fps_1_low",
            "fps_1_percent_low",
            "1_percent_low_fps",
            "low_1pct",
            "1_low",
            "1_low_fps",
            "1pct_low",
        ),
    ),
    MetricSpec(
        "fps_0_1pct_low",
        "0.1% low FPS",
        True,
        (
            "fps_0_1pct_low",
            "fps_0_1_pct_low",
            "fps_0_1_percent_low",
            "fps_0_1pct_lows",
            "0_1pct_low_fps",
            "0_1_pct_low_fps",
            "low_0_1pct_fps",
            "low_0_1_pct_fps",
            "low_0_1_fps",
            "point_1_percent_low_fps",
            "point1_low_fps",
            "0_1_percent_low_fps",
            "fps_0_1_low",
            "fps_0_1pct_low_avg",
            "low_0_1pct",
            "0_1_low_fps",
            "0_1_low",
            "0_1pct_low",
        ),
    ),
    MetricSpec(
        "frametime_p99_ms",
        "frametime p99 (ms)",
        False,
        (
            "frametime_p99_ms",
            "frame_time_p99_ms",
            "frametime_p99",
            "frame_time_p99",
            "p99_frametime_ms",
            "p99_frame_time_ms",
            "p99_frame_time",
            "p99_frametime",
            "frametime_p99_0_ms",
            "ft_p99_ms",
        ),
    ),
    MetricSpec(
        "gpu_time_ms",
        "GPU time (ms)",
        False,
        (
            "gpu_time_ms",
            "gpu_frame_time_ms",
            "avg_gpu_time_ms",
            "average_gpu_time_ms",
            "mean_gpu_time_ms",
            "gpu_frame_time_avg_ms",
            "gpu_time_avg_ms",
            "gpu_ms",
            "gpu_frame_ms",
            "gpu_frame_time",
        ),
    ),
)

GATE_KEYS = ("correctness", "correctness_status", "correctness_passed", "validation")
STABILITY_KEYS = ("stability", "stability_status", "stability_passed")

PASS_STRINGS = {"pass", "passed", "ok", "success", "successful", "true", "yes", "green"}
FAIL_STRINGS = {"fail", "failed", "failure", "error", "false", "no", "red"}


class CompareError(Exception):
    """Input or usage error (exit code 3)."""


class _ArgumentParser(argparse.ArgumentParser):
    def error(self, message: str) -> None:  # pragma: no cover - exercised via CLI
        self.print_usage(sys.stderr)
        self.exit(EXIT_ERROR, f"{self.prog}: error: {message}\n")


def _is_number(value: Any) -> bool:
    return isinstance(value, (int, float)) and not isinstance(value, bool)


def _to_float(value: Any) -> float | None:
    if _is_number(value):
        result = float(value)
    elif isinstance(value, str):
        text = value.strip()
        if not text:
            return None
        try:
            result = float(text)
        except ValueError:
            return None
    else:
        return None
    if not math.isfinite(result):
        return None
    return result


def _numeric_values(value: Any) -> list[float]:
    """Return finite numeric values from a scalar/list/aggregate dict."""
    if value is None or isinstance(value, bool):
        return []
    if _is_number(value) or isinstance(value, str):
        parsed = _to_float(value)
        return [parsed] if parsed is not None else []
    if isinstance(value, (list, tuple)):
        out: list[float] = []
        for item in value:
            out.extend(_numeric_values(item))
        return out
    if isinstance(value, Mapping):
        for key in ("mean", "avg", "average", "value", "median"):
            if key in value:
                parsed = _numeric_values(value[key])
                if parsed:
                    return parsed
        if "runs" in value:
            return _numeric_values(value["runs"])
    return []


def _metric_containers(doc: Mapping[str, Any]) -> list[Mapping[str, Any]]:
    containers: list[Mapping[str, Any]] = [doc]
    for name in ("metrics", "summary", "aggregate", "aggregated", "result", "stats"):
        child = doc.get(name)
        if isinstance(child, Mapping):
            containers.append(child)
    return containers


def _lookup(doc: Mapping[str, Any], aliases: Iterable[str]) -> list[float]:
    wanted = {_norm_key(a) for a in aliases}
    for container in _metric_containers(doc):
        for key, value in container.items():
            if _norm_key(key) in wanted:
                parsed = _numeric_values(value)
                if parsed:
                    return parsed
    return []


def _extract_runs(doc: Any) -> list[Mapping[str, Any]]:
    if isinstance(doc, list):
        return [item for item in doc if isinstance(item, Mapping)]
    if isinstance(doc, Mapping):
        runs = doc.get("runs")
        if isinstance(runs, list):
            return [item for item in runs if isinstance(item, Mapping)]
    return []


def _lookup_in_runs(runs: Sequence[Mapping[str, Any]], spec: MetricSpec) -> list[float]:
    values: list[float] = []
    for run in runs:
        parsed = _lookup(run, (spec.key,) + spec.aliases)
        if parsed:
            values.append(parsed[0])
    return values


def _sample_stddev(values: Sequence[float]) -> float | None:
    if len(values) < 2:
        return None
    try:
        return statistics.stdev(values)
    except statistics.StatisticsError:
        return None


def _metric_observation(doc: Any, spec: MetricSpec) -> dict[str, Any]:
    """Extract one metric observation from a result document."""
    if not isinstance(doc, Mapping):
        return {
            "value": None,
            "values": [],
            "run_count": None,
            "stddev": None,
            "cv_pct": None,
            "source": None,
            "reason": "result document is not a JSON object",
        }
    runs = _extract_runs(doc)
    direct = _lookup(doc, (spec.key,) + spec.aliases)
    run_values = _lookup_in_runs(runs, spec)
    values: list[float] = []
    source: str | None = None
    if len(direct) == 1:
        values = direct
        source = "aggregate"
    elif len(direct) > 1:
        values = direct
        source = "list"
    elif run_values:
        values = run_values
        source = "runs"

    if not values:
        reason = "metric not present in result file"
        if runs and not run_values:
            reason = "metric not present in aggregate or per-run objects"
        return {
            "value": None,
            "values": [],
            "run_count": len(runs) if runs else None,
            "stddev": None,
            "cv_pct": None,
            "source": None,
            "reason": reason,
        }

    value = sum(values) / len(values)
    # For a single aggregate scalar plus a runs list, use per-run values for
    # variance/run count when available.
    variance_values = run_values if len(run_values) >= 1 and source == "aggregate" else values
    run_count = len(runs) if runs else len(values)
    if source == "list":
        run_count = len(values)
    if source == "runs":
        run_count = len(values)
    stddev = _sample_stddev(variance_values)
    cv_pct = (stddev / value * 100.0) if (stddev is not None and value != 0) else None
    return {
        "value": value,
        "values": values,
        "run_count": run_count,
        "stddev": stddev,
        "cv_pct": cv_pct,
        "source": source,
        "reason": None,
    }


def _parse_gate_value(value: Any) -> str | None:
    if value is None:
        return None
    if isinstance(value, bool):
        return "PASS" if value else "FAIL"
    if isinstance(value, str):
        lowered = value.strip().lower()
        if lowered in PASS_STRINGS:
            return "PASS"
        if lowered in FAIL_STRINGS:
            return "FAIL"
        return None
    if isinstance(value, Mapping):
        for key in ("status", "result", "passed", "ok", "success", "correctness", "stability", "valid"):
            if key in value:
                parsed = _parse_gate_value(value[key])
                if parsed is not None:
                    return parsed
        return None
    return None


def _extract_gate(doc: Any, keys: Sequence[str]) -> str | None:
    if not isinstance(doc, Mapping):
        return None
    for container in _metric_containers(doc):
        for key in keys:
            if key in container:
                parsed = _parse_gate_value(container[key])
                if parsed is not None:
                    return parsed
    # Also check metadata/validation nested dicts.
    for nested in ("metadata", "environment", "checks"):
        child = doc.get(nested)
        if isinstance(child, Mapping):
            for key in keys:
                if key in child:
                    parsed = _parse_gate_value(child[key])
                    if parsed is not None:
                        return parsed
    return None


def _meta_sources(doc: Any) -> list[Mapping[str, Any]]:
    if not isinstance(doc, Mapping):
        return []
    sources: list[Mapping[str, Any]] = [doc]
    for name in ("metadata", "meta", "environment", "run_info", "context"):
        child = doc.get(name)
        if isinstance(child, Mapping):
            sources.append(child)
    return sources


def _first_meta(doc: Any, keys: Sequence[str]) -> Any:
    for source in _meta_sources(doc):
        for key in keys:
            if key in source and source[key] not in (None, "", [], {}):
                return source[key]
    return None


def _as_text(value: Any) -> str | None:
    if value is None:
        return None
    if isinstance(value, (str, int, float)) and not isinstance(value, bool):
        text = str(value).strip()
        return text if text else None
    if isinstance(value, Mapping):
        for key in ("renderer", "name", "model", "version", "build", "value", "text"):
            if key in value:
                parsed = _as_text(value[key])
                if parsed:
                    return parsed
    if isinstance(value, (list, tuple)):
        parts = [_as_text(v) for v in value]
        parts = [p for p in parts if p]
        return ", ".join(parts) if parts else None
    return None


def _extract_metadata(doc: Any) -> dict[str, Any]:
    gpu = _as_text(
        _first_meta(
            doc,
            (
                "gpu_renderer",
                "gl_renderer",
                "renderer",
                "gpu_name",
                "gpu",
                "device",
            ),
        )
    )
    driver = _as_text(
        _first_meta(doc, ("driver_build", "driver_version", "gl_driver", "driver", "gl_version"))
    )
    meta: dict[str, Any] = {
        "commit": _as_text(
            _first_meta(doc, ("commit_sha", "git_commit", "git_sha", "arcgl_commit", "commit", "sha", "head_sha"))
        ),
        "branch": _as_text(_first_meta(doc, ("branch", "git_branch"))),
        "gpu": gpu,
        "driver": driver,
        "benchmark_version": _as_text(
            _first_meta(doc, ("benchmark_version", "runner_version", "tool_version"))
        ),
        "scenario": _as_text(
            _first_meta(doc, ("scenario", "scenario_name", "benchmark_scenario", "test_scenario", "case"))
        ),
        "change_type": _as_text(_first_meta(doc, ("change_type", "kind", "type"))),
    }
    settings = _first_meta(doc, ("settings", "benchmark_settings", "config"))
    if isinstance(settings, (Mapping, list)):
        meta["settings"] = settings
    elif isinstance(settings, str) and settings.strip():
        meta["settings"] = settings.strip()
    else:
        meta["settings"] = None
    return meta


def _canonical(value: Any) -> str | None:
    if value is None:
        return None
    try:
        return json.dumps(value, sort_keys=True, separators=(",", ":"), ensure_ascii=False).lower()
    except (TypeError, ValueError):
        return str(value).strip().lower()


def _compare_setup(base_meta: Mapping[str, Any], cand_meta: Mapping[str, Any]) -> list[str]:
    mismatches: list[str] = []
    labels = {
        "gpu": "GPU/renderer",
        "driver": "driver",
        "scenario": "scenario",
        "benchmark_version": "benchmark version",
        "settings": "settings",
    }
    for key, label in labels.items():
        left = _canonical(base_meta.get(key))
        right = _canonical(cand_meta.get(key))
        if left and right and left != right:
            mismatches.append(f"{label} differs between baseline and candidate")
    return mismatches


def _load_json(path: Path) -> Any:
    if not path.exists():
        raise CompareError(f"result file not found: {path}")
    if not path.is_file():
        raise CompareError(f"result path is not a file: {path}")
    try:
        text = path.read_text(encoding="utf-8-sig")
    except OSError as exc:
        raise CompareError(f"cannot read {path}: {exc}") from exc
    try:
        data = json.loads(text)
    except json.JSONDecodeError as exc:
        raise CompareError(f"invalid JSON in {path}: {exc}") from exc
    if not isinstance(data, (Mapping, list)):
        raise CompareError(f"result file must contain a JSON object or list of runs: {path}")
    if isinstance(data, list) and not data:
        raise CompareError(f"result file run list is empty: {path}")
    return data


def _round_or_none(value: float | None, digits: int = 6) -> float | None:
    if value is None or not math.isfinite(value):
        return None
    return round(value, digits)


def _format_number(value: Any, digits: int = 3) -> str:
    if value is None:
        return "n/a"
    if isinstance(value, (int, float)) and math.isfinite(float(value)):
        return f"{float(value):.{digits}f}"
    return str(value)


def _format_signed(value: float | None, digits: int = 2) -> str:
    if value is None:
        return "n/a"
    return f"{value:+.{digits}f}%"


def _build_metric_report(
    spec: MetricSpec,
    base_doc: Any,
    cand_doc: Any,
    noise_pct: float,
    keep_threshold_pct: float,
    regression_threshold_pct: float,
) -> dict[str, Any]:
    base_obs = _metric_observation(base_doc, spec)
    cand_obs = _metric_observation(cand_doc, spec)
    improvement_threshold = keep_threshold_pct if spec.primary else noise_pct
    report: dict[str, Any] = {
        "label": spec.label,
        "better": "higher" if spec.higher_is_better else "lower",
        "baseline": _round_or_none(base_obs["value"]),
        "candidate": _round_or_none(cand_obs["value"]),
        "delta": None,
        "delta_pct": None,
        "improvement_pct": None,
        "status": "not_available",
        "baseline_runs": base_obs["run_count"],
        "candidate_runs": cand_obs["run_count"],
        "baseline_stddev": _round_or_none(base_obs["stddev"]),
        "candidate_stddev": _round_or_none(cand_obs["stddev"]),
        "baseline_cv_pct": _round_or_none(base_obs["cv_pct"], 4),
        "candidate_cv_pct": _round_or_none(cand_obs["cv_pct"], 4),
        "improvement_threshold_pct": improvement_threshold,
        "regression_threshold_pct": regression_threshold_pct,
        "note": None,
    }
    base_val = base_obs["value"]
    cand_val = cand_obs["value"]
    if base_val is None or cand_val is None:
        missing = []
        if base_val is None:
            missing.append("baseline")
        if cand_val is None:
            missing.append("candidate")
        reasons = []
        if base_obs["reason"]:
            reasons.append(f"baseline: {base_obs['reason']}")
        if cand_obs["reason"]:
            reasons.append(f"candidate: {cand_obs['reason']}")
        report["note"] = "missing " + "/".join(missing) + " (" + "; ".join(reasons) + ")"
        return report
    if base_val == 0:
        report["note"] = "baseline value is zero; relative delta undefined"
        return report

    delta = cand_val - base_val
    delta_pct = delta / base_val * 100.0
    improvement_pct = delta_pct if spec.higher_is_better else -delta_pct
    report["delta"] = _round_or_none(delta)
    report["delta_pct"] = _round_or_none(delta_pct, 4)
    report["improvement_pct"] = _round_or_none(improvement_pct, 4)
    if improvement_pct > improvement_threshold:
        report["status"] = "improved"
    elif improvement_pct < -regression_threshold_pct:
        report["status"] = "regressed"
    else:
        report["status"] = "within_noise"
    return report


def compare_documents(
    baseline: Any,
    candidate: Any,
    *,
    baseline_path: str | None = None,
    candidate_path: str | None = None,
    noise_threshold: float = DEFAULT_NOISE_PCT,
    keep_threshold: float | None = None,
    regression_threshold: float | None = None,
    correctness_fix: bool = False,
    min_runs: int = DEFAULT_MIN_RUNS,
    enforce_min_runs: bool = False,
) -> dict[str, Any]:
    if not math.isfinite(noise_threshold) or noise_threshold < 0:
        raise CompareError("noise threshold must be a finite number >= 0")
    if keep_threshold is None:
        keep_threshold = noise_threshold
    if regression_threshold is None:
        regression_threshold = noise_threshold
    if not math.isfinite(keep_threshold) or keep_threshold < 0:
        raise CompareError("KEEP threshold must be a finite number >= 0")
    if not math.isfinite(regression_threshold) or regression_threshold < 0:
        raise CompareError("regression threshold must be a finite number >= 0")
    if min_runs < 1:
        raise CompareError("min-runs must be >= 1")

    base_meta = _extract_metadata(baseline)
    cand_meta = _extract_metadata(candidate)

    metrics: dict[str, dict[str, Any]] = {}
    for spec in METRICS:
        metrics[spec.key] = _build_metric_report(
            spec,
            baseline,
            candidate,
            noise_threshold,
            keep_threshold,
            regression_threshold,
        )

    comparable_metrics = [
        key for key, item in metrics.items() if item["delta_pct"] is not None
    ]
    avg = metrics["avg_fps"]
    avg_available = avg["improvement_pct"] is not None

    base_corr = _extract_gate(baseline, GATE_KEYS)
    cand_corr = _extract_gate(candidate, GATE_KEYS)
    base_stab = _extract_gate(baseline, STABILITY_KEYS)
    cand_stab = _extract_gate(candidate, STABILITY_KEYS)

    def gate_status(left: str | None, right: str | None) -> str:
        if left == "FAIL" or right == "FAIL":
            return "FAIL"
        if left == "PASS" and right == "PASS":
            return "PASS"
        if left == "PASS" or right == "PASS":
            return "PARTIAL"
        return "NOT_REPORTED"

    correctness = {
        "baseline": base_corr or "NOT_REPORTED",
        "candidate": cand_corr or "NOT_REPORTED",
        "status": gate_status(base_corr, cand_corr),
    }
    stability = {
        "baseline": base_stab or "NOT_REPORTED",
        "candidate": cand_stab or "NOT_REPORTED",
        "status": gate_status(base_stab, cand_stab),
    }

    effective_correctness_fix = bool(correctness_fix) or (
        (cand_meta.get("change_type") or "").strip().lower() == "correctness"
    )

    warnings: list[str] = []
    reasons: list[str] = []
    decision = "INVESTIGATE"
    revert = False

    if base_corr == "FAIL":
        revert = True
        reasons.append("baseline reports correctness FAIL")
    if cand_corr == "FAIL":
        revert = True
        reasons.append("candidate reports correctness FAIL")
    if base_stab == "FAIL":
        revert = True
        reasons.append("baseline reports stability FAIL")
    if cand_stab == "FAIL":
        revert = True
        reasons.append("candidate reports stability FAIL")

    for spec in METRICS:
        item = metrics[spec.key]
        if item["status"] == "regressed":
            revert = True
            reasons.append(
                f"{spec.key} regressed: candidate is {abs(item['improvement_pct']):.2f}% worse "
                f"(regression threshold {regression_threshold:.2f}%)"
            )

    setup_mismatches = _compare_setup(base_meta, cand_meta)

    if not comparable_metrics:
        decision = "REVERT" if revert else "INVESTIGATE"
        reasons.append("no comparable metrics could be computed from both result files")
    elif revert:
        decision = "REVERT"
    elif setup_mismatches:
        decision = "INVESTIGATE"
        for mismatch in setup_mismatches:
            reasons.append(f"setup mismatch: {mismatch}")
    elif effective_correctness_fix:
        decision = "KEEP"
        reasons.append(
            "correctness-fix run: no measured metric regressed beyond threshold "
            f"({regression_threshold:.2f}%)"
        )
        if avg_available and avg["improvement_pct"] > keep_threshold:
            reasons.append(
                f"avg_fps also improved {avg['improvement_pct']:.2f}% > {keep_threshold:.2f}%"
            )
    elif not avg_available:
        decision = "INVESTIGATE"
        reasons.append("avg_fps is unavailable; cannot establish primary improvement")
    elif avg["improvement_pct"] > keep_threshold:
        decision = "KEEP"
        reasons.append(
            f"avg_fps improved {avg['improvement_pct']:.2f}% > KEEP threshold {keep_threshold:.2f}%"
        )
        reasons.append("no measured metric regressed beyond threshold")
    else:
        decision = "INVESTIGATE"
        reasons.append(
            f"avg_fps change {avg['improvement_pct']:+.2f}% does not exceed KEEP threshold "
            f"+{keep_threshold:.2f}% and no metric regressed beyond threshold"
        )
        if any(item["status"] == "improved" for item in metrics.values()):
            reasons.append("secondary metric(s) improved, but primary avg_fps did not clear threshold")

    # Run-count warnings and optional enforcement.
    run_shortfall = False
    for key, item in metrics.items():
        if item["delta_pct"] is None:
            continue
        for side in ("baseline", "candidate"):
            count = item[f"{side}_runs"]
            if count is None:
                warnings.append(f"{key}: {side} run count not reported")
            elif count < min_runs:
                warnings.append(f"{key}: {side} has {count} run(s), fewer than recommended {min_runs}")
                run_shortfall = True
    if enforce_min_runs and run_shortfall and decision == "KEEP":
        decision = "INVESTIGATE"
        reasons.append(
            f"--enforce-min-runs: reported run count is below {min_runs}; cannot certify KEEP"
        )

    if correctness["status"] == "NOT_REPORTED":
        warnings.append("correctness not reported in result files")
    elif correctness["status"] == "PARTIAL":
        warnings.append("correctness reported for only one side")
    if stability["status"] == "NOT_REPORTED":
        warnings.append("stability not reported in result files")
    elif stability["status"] == "PARTIAL":
        warnings.append("stability reported for only one side")

    result = {
        "schema": SCHEMA,
        "generated_at_utc": _dt.datetime.now(_dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "decision": decision,
        "reasons": reasons,
        "warnings": warnings,
        "thresholds": {
            "noise_pct": noise_threshold,
            "keep_threshold_pct": keep_threshold,
            "regression_threshold_pct": regression_threshold,
            "correctness_fix": effective_correctness_fix,
            "min_runs": min_runs,
            "enforce_min_runs": bool(enforce_min_runs),
        },
        "baseline": {"path": baseline_path, "metadata": base_meta},
        "candidate": {"path": candidate_path, "metadata": cand_meta},
        "metrics": metrics,
        "correctness": correctness,
        "stability": stability,
        "setup_mismatches": setup_mismatches,
    }
    return result


def _format_summary(result: Mapping[str, Any]) -> str:
    lines: list[str] = []
    lines.append("ArcGL benchmark comparison")
    base_meta = result["baseline"]["metadata"]
    cand_meta = result["candidate"]["metadata"]
    lines.append(
        f"Baseline : {result['baseline']['path'] or '<memory>'}"
        + _format_meta_line(base_meta)
    )
    lines.append(
        f"Candidate: {result['candidate']['path'] or '<memory>'}"
        + _format_meta_line(cand_meta)
    )
    thresholds = result["thresholds"]
    lines.append(
        "Thresholds: noise +/-{noise:.2f}%, KEEP avg_fps > +{keep:.2f}%, "
        "regression > -{reg:.2f}% (any metric), correctness_fix={cfix}".format(
            noise=thresholds["noise_pct"],
            keep=thresholds["keep_threshold_pct"],
            reg=thresholds["regression_threshold_pct"],
            cfix=str(thresholds["correctness_fix"]).lower(),
        )
    )
    lines.append("")
    header = f"{'Metric':22} {'Baseline':>12} {'Candidate':>12} {'Delta':>11} {'Delta %':>9} {'Improve %':>10}  Status"
    lines.append(header)
    lines.append("-" * len(header))
    for key, item in result["metrics"].items():
        b = item["baseline"]
        c = item["candidate"]
        delta = _format_number(item["delta"], 3)
        if item["delta"] is not None and item["delta"] >= 0:
            delta = "+" + delta
        lines.append(
            f"{key:22} {_format_number(b, 3):>12} {_format_number(c, 3):>12} "
            f"{delta:>11} {_format_signed(item['delta_pct']):>9} "
            f"{_format_signed(item['improvement_pct']):>10}  {item['status']}"
        )
    lines.append("")
    lines.append(
        "Correctness: baseline={b} candidate={c} -> {s}".format(
            b=result["correctness"]["baseline"],
            c=result["correctness"]["candidate"],
            s=result["correctness"]["status"],
        )
    )
    lines.append(
        "Stability  : baseline={b} candidate={c} -> {s}".format(
            b=result["stability"]["baseline"],
            c=result["stability"]["candidate"],
            s=result["stability"]["status"],
        )
    )
    if result["warnings"]:
        lines.append("Warnings:")
        for warning in result["warnings"]:
            lines.append(f"  - {warning}")
    if result["setup_mismatches"]:
        lines.append("Setup mismatches:")
        for mismatch in result["setup_mismatches"]:
            lines.append(f"  - {mismatch}")
    lines.append(f"Decision: {result['decision']}")
    if result["reasons"]:
        lines.append("Reasons:")
        for reason in result["reasons"]:
            lines.append(f"  - {reason}")
    return "\n".join(lines)


def _format_meta_line(meta: Mapping[str, Any]) -> str:
    parts: list[str] = []
    for key, label in (
        ("commit", "commit"),
        ("branch", "branch"),
        ("gpu", "gpu"),
        ("driver", "driver"),
        ("scenario", "scenario"),
        ("benchmark_version", "bench"),
    ):
        value = meta.get(key)
        if value:
            parts.append(f"{label}={value}")
    if not parts:
        return ""
    return " (" + ", ".join(parts) + ")"


def build_parser() -> argparse.ArgumentParser:
    parser = _ArgumentParser(
        prog="compare_results.py",
        description="Compare ArcGL benchmark baseline/candidate JSON results with predeclared thresholds.",
        epilog=(
            "Exit codes: 0 KEEP, 1 REVERT, 2 INVESTIGATE, 3 usage/data error. "
            "Default thresholds: noise 3% (configurable with --noise-threshold)."
        ),
    )
    parser.add_argument("baseline", metavar="BASELINE_JSON", help="baseline benchmark result JSON")
    parser.add_argument("candidate", metavar="CANDIDATE_JSON", help="candidate benchmark result JSON")
    parser.add_argument(
        "--noise-threshold",
        type=float,
        default=DEFAULT_NOISE_PCT,
        metavar="PCT",
        help=f"noise threshold in percent for secondary metrics (default {DEFAULT_NOISE_PCT:g})",
    )
    parser.add_argument(
        "--keep-threshold",
        type=float,
        default=None,
        metavar="PCT",
        help="minimum avg FPS improvement in percent required for KEEP (default: noise threshold)",
    )
    parser.add_argument(
        "--regression-threshold",
        type=float,
        default=None,
        metavar="PCT",
        help="maximum tolerable regression in percent for any metric (default: noise threshold)",
    )
    parser.add_argument(
        "--correctness-fix",
        action="store_true",
        help="allow KEEP for a correctness-only change with no metric regression beyond threshold",
    )
    parser.add_argument(
        "--min-runs",
        type=int,
        default=DEFAULT_MIN_RUNS,
        metavar="N",
        help=f"recommended minimum clean runs per side for warnings (default {DEFAULT_MIN_RUNS})",
    )
    parser.add_argument(
        "--enforce-min-runs",
        action="store_true",
        help="downgrade KEEP to INVESTIGATE when a reported run count is below --min-runs",
    )
    parser.add_argument(
        "--output-json",
        default=None,
        metavar="PATH",
        help="write full comparison JSON to PATH",
    )
    parser.add_argument(
        "--format",
        choices=("both", "summary", "json"),
        default="both",
        help="stdout format (default: both = readable summary followed by JSON)",
    )
    return parser


def main(argv: Sequence[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        baseline_path = Path(args.baseline)
        candidate_path = Path(args.candidate)
        baseline = _load_json(baseline_path)
        candidate = _load_json(candidate_path)
        result = compare_documents(
            baseline,
            candidate,
            baseline_path=str(baseline_path),
            candidate_path=str(candidate_path),
            noise_threshold=args.noise_threshold,
            keep_threshold=args.keep_threshold,
            regression_threshold=args.regression_threshold,
            correctness_fix=args.correctness_fix,
            min_runs=args.min_runs,
            enforce_min_runs=args.enforce_min_runs,
        )
        summary = _format_summary(result)
        json_text = json.dumps(result, indent=2, ensure_ascii=False, allow_nan=False)
        if args.format == "summary":
            print(summary)
        elif args.format == "json":
            print(json_text)
        else:
            print(summary)
            print("")
            print("--- JSON ---")
            print(json_text)
        if args.output_json:
            out_path = Path(args.output_json)
            if out_path.parent and str(out_path.parent) not in ("", "."):
                out_path.parent.mkdir(parents=True, exist_ok=True)
            out_path.write_text(json_text + "\n", encoding="utf-8")
    except CompareError as exc:
        print(f"compare_results.py: error: {exc}", file=sys.stderr)
        return EXIT_ERROR
    except OSError as exc:
        print(f"compare_results.py: error: {exc}", file=sys.stderr)
        return EXIT_ERROR
    decision = result["decision"]
    return {"KEEP": EXIT_KEEP, "REVERT": EXIT_REVERT, "INVESTIGATE": EXIT_INVESTIGATE}[decision]


if __name__ == "__main__":
    sys.exit(main())
