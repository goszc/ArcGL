#!/usr/bin/env python3
"""Paired run-level analysis for ArcGL headless A/B matrices (stdlib only).

Reads one or more primary ``arcgl.ab.matrix.v1`` manifests produced by
``tools/run_ab_matrix.py`` and optional independent confirmation manifests.
Runs, not frames, are the experimental unit: each valid launch contributes one
observation per metric, and baseline/candidate launches matched inside the
mirrored schedule blocks form run-level pairs. Analysis is performed on log
ratios (geometric ratios) with a paired Student-t confidence interval and a
deterministic paired bootstrap sensitivity interval.

Predeclared decision policy (all thresholds configurable):
  * REVERT      - correctness FAIL on baseline/candidate, or any metric has a
                  supported regression beyond the regression threshold
                  (paired CI upper bound < -regression_threshold_pct), or a
                  confirmation matrix reports correctness FAIL / supported
                  regression.
  * KEEP        - correctness PASS for both sides; at least --min-pairs valid
                  matched pairs; raw-data checks and setup/metadata matching
                  pass; schedule/order balanced; primary avg_fps point estimate
                  AND paired CI lower bound both exceed +keep_threshold_pct
                  (default 3%); no metric point-regresses beyond the regression
                  threshold; and at least one independent confirmation matrix
                  (same scenario/setup) confirms a positive primary effect
                  (paired CI lower bound > 0, point > 0, no supported
                  regression). Without confirmation KEEP is downgraded to
                  INVESTIGATE.
  * INVESTIGATE - everything else: insufficient pairs, uncertain or mixed
                  signal, CI not excluding a <= threshold effect, setup or
                  attribute mismatch, raw-data check failure, drift/order
                  imbalance, correctness not reported, missing/invalid
                  confirmation.

Multiple primary manifests (scenarios) are never pooled: each manifest/scenario
is analyzed separately and confidence intervals / KEEP decisions use a
Bonferroni-adjusted alpha = alpha / (primary manifests * comparisons). The
bootstrap is reported as a small-sample sensitivity check only; with very few
pairs its percentile interval is optimistic and the paired-t interval governs.

Exit codes: 0 KEEP, 1 REVERT, 2 INVESTIGATE, 3 usage/data error.
"""
from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import math
import random
import statistics
import sys
from pathlib import Path
from typing import Any, Mapping, Sequence

SCHEMA_ANALYSIS = "arcgl.ab.analysis.v1"
TOOL_NAME = "paired_analysis.py"
TOOL_VERSION = "1.0.0"
MANIFEST_SCHEMA = "arcgl.ab.matrix.v1"
RUNNER_SCHEMA = "arcgl.benchmark.run.v1"
RESULT_SCHEMA = "arcgl.benchmark.result.v1"

EXIT_KEEP = 0
EXIT_REVERT = 1
EXIT_INVESTIGATE = 2
EXIT_ERROR = 3

DEFAULT_KEEP_PCT = 3.0
DEFAULT_REGRESSION_PCT = 3.0
DEFAULT_ALPHA = 0.05
DEFAULT_MIN_PAIRS = 5
DEFAULT_BOOTSTRAP_RESAMPLES = 5000
DEFAULT_BOOTSTRAP_SEED = 20261215
DEFAULT_DRIFT_WARN_PCT = 3.0

SOFTWARE_MARKERS = ("gdi generic", "warp", "llvmpipe", "swiftshader", "microsoft basic render")

METRICS: tuple[dict[str, Any], ...] = (
    {"key": "avg_fps", "label": "avg FPS", "higher_is_better": True, "primary": True},
    {"key": "low_1pct_fps", "label": "1% low FPS", "higher_is_better": True, "primary": False},
    {"key": "low_0_1pct_fps", "label": "0.1% low FPS", "higher_is_better": True, "primary": False},
    {"key": "frame_time_p99_ms", "label": "frametime p99 (ms)", "higher_is_better": False, "primary": False},
    {"key": "frame_time_avg_ms", "label": "frametime avg (ms)", "higher_is_better": False, "primary": False},
    {"key": "gpu_avg_ms", "label": "GPU time avg (ms)", "higher_is_better": False, "primary": False},
    {"key": "render_cpu_avg_ms", "label": "render CPU avg (ms)", "higher_is_better": False, "primary": False},
)
METRIC_KEYS = tuple(m["key"] for m in METRICS)
PRIMARY_KEY = "avg_fps"


class AnalysisError(Exception):
    """Input or usage error (exit code 3)."""


class _ArgumentParser(argparse.ArgumentParser):
    def error(self, message: str) -> None:  # pragma: no cover - exercised via CLI
        self.print_usage(sys.stderr)
        self.exit(EXIT_ERROR, f"{self.prog}: error: {message}\n")


# ---------------------------------------------------------------------------
# Small numeric helpers (stdlib-only Student-t + bootstrap)
# ---------------------------------------------------------------------------


def is_number(value: Any) -> bool:
    return isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(float(value))


def canonical(value: Any) -> str:
    try:
        return json.dumps(value, sort_keys=True, separators=(",", ":"), ensure_ascii=False)
    except (TypeError, ValueError):
        return str(value)


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def _betacf(a: float, b: float, x: float) -> float:
    """Continued fraction for the incomplete beta function (Lentz method)."""
    max_iter = 200
    eps = 3.0e-14
    fpmin = 1.0e-300
    qab = a + b
    qap = a + 1.0
    qam = a - 1.0
    c = 1.0
    d = 1.0 - qab * x / qap
    if abs(d) < fpmin:
        d = fpmin
    d = 1.0 / d
    h = d
    for m in range(1, max_iter + 1):
        m2 = 2 * m
        aa = m * (b - m) * x / ((qam + m2) * (a + m2))
        d = 1.0 + aa * d
        if abs(d) < fpmin:
            d = fpmin
        c = 1.0 + aa / c
        if abs(c) < fpmin:
            c = fpmin
        d = 1.0 / d
        h *= d * c
        aa = -(a + m) * (qab + m) * x / ((a + m2) * (qap + m2))
        d = 1.0 + aa * d
        if abs(d) < fpmin:
            d = fpmin
        c = 1.0 + aa / c
        if abs(c) < fpmin:
            c = fpmin
        d = 1.0 / d
        delta = d * c
        h *= delta
        if abs(delta - 1.0) < eps:
            break
    return h


def _betai(a: float, b: float, x: float) -> float:
    if x <= 0.0:
        return 0.0
    if x >= 1.0:
        return 1.0
    bt = math.exp(
        math.lgamma(a + b) - math.lgamma(a) - math.lgamma(b) + a * math.log(x) + b * math.log(1.0 - x)
    )
    if x < (a + 1.0) / (a + b + 2.0):
        return bt * _betacf(a, b, x) / a
    return 1.0 - bt * _betacf(b, a, 1.0 - x) / b


def t_cdf(t: float, df: int) -> float:
    if df <= 0:
        raise ValueError("df must be positive")
    if t == 0.0:
        return 0.5
    x = df / (df + t * t)
    ib = _betai(df / 2.0, 0.5, x)
    if t > 0:
        return 1.0 - 0.5 * ib
    return 0.5 * ib


def t_critical_two_sided(alpha: float, df: int) -> float:
    """Student-t critical value for a two-sided CI at level 1-alpha."""
    if not (0.0 < alpha < 1.0) or df <= 0:
        raise ValueError("alpha must be in (0,1) and df >= 1")
    target = 1.0 - alpha / 2.0
    lo, hi = 0.0, 1.0
    while t_cdf(hi, df) < target:
        hi *= 2.0
        if hi > 1.0e9:
            raise ValueError("failed to bracket t critical value")
    for _ in range(120):
        mid = (lo + hi) / 2.0
        if t_cdf(mid, df) < target:
            lo = mid
        else:
            hi = mid
        if hi - lo <= 1.0e-12 * max(1.0, hi):
            break
    return (lo + hi) / 2.0


def _quantile_linear(sorted_values: Sequence[float], q: float) -> float:
    if not sorted_values:
        raise ValueError("empty sample")
    if len(sorted_values) == 1:
        return float(sorted_values[0])
    pos = q * (len(sorted_values) - 1)
    lo = int(math.floor(pos))
    hi = int(math.ceil(pos))
    if lo == hi:
        return float(sorted_values[lo])
    frac = pos - lo
    return float(sorted_values[lo] * (1.0 - frac) + sorted_values[hi] * frac)


def bootstrap_mean_ci(values: Sequence[float], alpha: float, resamples: int, seed: int) -> tuple[float, float] | None:
    n = len(values)
    if n == 0 or resamples < 1:
        return None
    rng = random.Random(int(seed))
    means: list[float] = []
    for _ in range(resamples):
        total = 0.0
        for _ in range(n):
            total += values[rng.randrange(n)]
        means.append(total / n)
    means.sort()
    return _quantile_linear(means, alpha / 2.0), _quantile_linear(means, 1.0 - alpha / 2.0)


# ---------------------------------------------------------------------------
# Metric extraction / raw-data checks
# ---------------------------------------------------------------------------


def extract_metrics(result: Mapping[str, Any]) -> dict[str, Any]:
    frame_time = result.get("frame_time_ms") if isinstance(result.get("frame_time_ms"), Mapping) else {}
    render_cpu = result.get("render_cpu_ms") if isinstance(result.get("render_cpu_ms"), Mapping) else {}
    gpu = result.get("gpu_time_ms") if isinstance(result.get("gpu_time_ms"), Mapping) else {}
    gpu_avg = gpu.get("avg_ms") if gpu.get("available") is True else None
    return {
        "avg_fps": result.get("avg_fps"),
        "median_fps": result.get("median_fps"),
        "low_1pct_fps": result.get("low_1pct_fps"),
        "low_0_1pct_fps": result.get("low_0_1pct_fps"),
        "frame_time_p99_ms": frame_time.get("p99"),
        "frame_time_avg_ms": frame_time.get("avg"),
        "gpu_avg_ms": gpu_avg,
        "render_cpu_avg_ms": render_cpu.get("avg"),
    }


def _float_close(a: Any, b: Any, rel: float = 1.0e-7, abs_tol: float = 1.0e-9) -> bool:
    if a is None and b is None:
        return True
    if not is_number(a) or not is_number(b):
        return False
    return abs(float(a) - float(b)) <= max(abs_tol, rel * max(abs(float(a)), abs(float(b)), 1.0))


def normalize_yaw_deg(yaw: float) -> float:
    value = (float(yaw) + 180.0) % 360.0 - 180.0
    return -180.0 if value == -180.0 else value


def mods_digest(mods: Sequence[Mapping[str, Any]]) -> str:
    canonical_mods = [{"id": m.get("id"), "version": m.get("version")} for m in mods if isinstance(m, Mapping)]
    canonical_mods.sort(key=lambda item: (str(item.get("id")), str(item.get("version"))))
    return hashlib.sha256(canonical(canonical_mods).encode("utf-8")).hexdigest()


def mod_versions(mods: Sequence[Mapping[str, Any]]) -> dict[str, str]:
    wanted = ("arcgl-diagnostics", "fabricloader", "fabric-api", "iris", "minecraft", "sodium", "voxy")
    out: dict[str, str] = {}
    for mod in mods:
        if mod.get("id") in wanted:
            out[str(mod.get("id"))] = str(mod.get("version"))
    return out


def classify_iris(mods: Sequence[Mapping[str, Any]], iris_shader_pack: Any) -> dict[str, Any]:
    iris_mod = next(({"id": "iris", "version": m.get("version")} for m in mods if m.get("id") == "iris"), None)
    pack_text = "" if iris_shader_pack is None else str(iris_shader_pack).strip()
    if iris_mod is None:
        return {"state": "absent", "iris_mod": None, "shader_pack": iris_shader_pack}
    if pack_text.lower() in ("", "(off)", "off", "(none)", "none", "disabled", "(disabled)"):
        return {"state": "loaded_shaders_disabled", "iris_mod": iris_mod, "shader_pack": iris_shader_pack}
    return {"state": "named_shader_pack", "iris_mod": iris_mod, "shader_pack": iris_shader_pack, "pack_name": pack_text}


def _resolve_inside(base: Path, rel: Any) -> Path | None:
    if not isinstance(rel, str) or not rel.strip():
        return None
    text = rel.strip()
    if "\x00" in text:
        return None
    p = Path(text)
    if p.is_absolute() or p.drive:
        return None
    parts = [part for part in text.replace("\\", "/").split("/") if part not in ("", ".")]
    if not parts or any(part == ".." for part in parts):
        return None
    candidate = (base / Path(*parts)).resolve()
    try:
        candidate.relative_to(base.resolve())
    except ValueError:
        return None
    return candidate


def verify_variant_applied(manifest: Mapping[str, Any], attempt: Mapping[str, Any]) -> list[str]:
    issues: list[str] = []
    variant = attempt.get("variant")
    expected = (manifest.get("variants") or {}).get(variant)
    applied = attempt.get("variant_applied")
    if not isinstance(expected, Mapping):
        return [f"variant_{variant}_missing_in_manifest"]
    if not isinstance(applied, Mapping):
        return ["variant_applied_missing"]
    if bool(applied.get("libname_present")) != bool(expected.get("libname_present")):
        issues.append("variant_libname_mismatch")
    if applied.get("arcgl_cfg") != expected.get("arcgl_cfg"):
        issues.append("variant_arcgl_cfg_mismatch")
    return issues


def verify_raw_attempt(
    manifest_dir: Path, manifest: Mapping[str, Any], attempt: Mapping[str, Any]
) -> tuple[dict[str, Any] | None, list[str]]:
    """Verify raw runner result file, hashes, metrics and readiness invariants."""
    issues: list[str] = []
    issues.extend(verify_variant_applied(manifest, attempt))
    raw_ref = attempt.get("raw_result")
    if not isinstance(raw_ref, Mapping):
        return None, issues + ["raw_result_reference_missing"]
    rel = raw_ref.get("path")
    path = _resolve_inside(manifest_dir, rel)
    if path is None:
        return None, issues + ["raw_result_path_invalid"]
    if not path.is_file():
        return None, issues + ["raw_result_file_missing"]
    try:
        data = path.read_bytes()
    except OSError:
        return None, issues + ["raw_result_unreadable"]
    recorded_sha = raw_ref.get("sha256")
    if not isinstance(recorded_sha, str) or recorded_sha.lower() != sha256_bytes(data).lower():
        issues.append("raw_result_sha256_mismatch")
    try:
        raw = json.loads(data.decode("utf-8-sig"))
    except Exception:  # noqa: BLE001
        return None, issues + ["raw_result_invalid_json"]
    if not isinstance(raw, Mapping):
        return None, issues + ["raw_result_not_object"]
    if raw.get("schema") != RUNNER_SCHEMA:
        issues.append("raw_runner_schema_mismatch")
    if manifest.get("identity_required") or "runtime_identity" in raw or "runtime_identity" in attempt:
        import runtime_identity
        record = raw.get("runtime_identity")
        inputs = manifest.get("inputs") or {}
        dll_hash = (inputs.get("dll") or {}).get("sha256")
        jar_hash = (inputs.get("mod_jar") or {}).get("sha256")
        applied = attempt.get("variant_applied") or {}
        raster = (manifest.get("variants") or {}).get(attempt.get("variant"), {}).get("raster_election", False)
        if (not runtime_identity.validate(record, attempt.get("variant"), dll_hash, applied.get("arcgl_cfg_sha256"), raster)
                or record != attempt.get("runtime_identity")
                or (jar_hash and record["common"]["diagnostics"] != jar_hash)):
            issues.append("runtime_identity_mismatch")
        if raw.get("git") != manifest.get("git") or (raw.get("git") or {}).get("dirty") is not False:
            issues.append("runtime_source_dirty_or_changed")
    runs = raw.get("runs")
    if not isinstance(runs, list) or len(runs) != 1:
        issues.append("raw_expected_single_run")
        return None, issues
    run = runs[0] if isinstance(runs[0], Mapping) else {}
    res = run.get("result")
    if not isinstance(res, Mapping):
        issues.append("raw_run_result_missing")
        return None, issues
    if res.get("schema") != RESULT_SCHEMA:
        issues.append("raw_result_schema_mismatch")
    raw_metrics = extract_metrics(res)
    summary = attempt.get("result_summary") if isinstance(attempt.get("result_summary"), Mapping) else {}
    sum_metrics = summary.get("metrics") if isinstance(summary.get("metrics"), Mapping) else {}
    for key in METRIC_KEYS:
        if not _float_close(raw_metrics.get(key), sum_metrics.get(key)):
            issues.append(f"raw_metric_mismatch:{key}")
    if run.get("index") != 1:
        issues.append("raw_run_index_not_1")
    for key in ("frames", "ended_naturally", "frames_dropped_buffer_full", "scenario", "warmup_ms", "requested_duration_ms"):
        if res.get(key) != summary.get(key):
            issues.append(f"raw_summary_mismatch:{key}")
    if not isinstance(res.get("frames"), (int, float)) or not isinstance(res.get("frames"), int) or res.get("frames") <= 0:
        issues.append("raw_no_frames")
    if res.get("ended_naturally") is not True:
        issues.append("raw_not_ended_naturally")
    if res.get("frames_dropped_buffer_full") != 0:
        issues.append("raw_frames_dropped")
    gpu = res.get("gpu_time_ms") if isinstance(res.get("gpu_time_ms"), Mapping) else {}
    if not (
        gpu.get("available") is True
        and is_number(gpu.get("samples"))
        and float(gpu.get("samples", 0)) > 0
        and is_number(gpu.get("avg_ms"))
        and float(gpu.get("avg_ms")) > 0
    ):
        issues.append("raw_gpu_timer_unavailable")
    voxy = res.get("voxy") if isinstance(res.get("voxy"), Mapping) else {}
    if not (voxy.get("mod_loaded") is True and voxy.get("render_system_present") is True):
        issues.append("raw_voxy_not_present")
    camera_start = res.get("camera_start") if isinstance(res.get("camera_start"), Mapping) else {}
    if camera_start.get("available") is not True:
        issues.append("raw_camera_unavailable")
    metrics_after = run.get("metrics_after") if isinstance(run.get("metrics_after"), Mapping) else {}
    chunks = metrics_after.get("loaded_chunks")
    if not is_number(chunks) or float(chunks) <= 0:
        issues.append("raw_world_not_loaded")

    # Cross-check metadata between raw manifest and summary.
    hw = raw.get("hardware") if isinstance(raw.get("hardware"), Mapping) else {}
    win = raw.get("window") if isinstance(raw.get("window"), Mapping) else {}
    settings = raw.get("settings") if isinstance(raw.get("settings"), Mapping) else {}
    rendering = raw.get("rendering_before") if isinstance(raw.get("rendering_before"), Mapping) else {}
    renderer = str(hw.get("gl_renderer") or "")
    if not renderer:
        issues.append("raw_renderer_missing")
    if any(marker in renderer.lower() for marker in SOFTWARE_MARKERS):
        issues.append("raw_software_renderer")
    if win.get("glfw_visible") is not False:
        issues.append("raw_window_not_hidden")
    if win.get("glfw_monitor") not in (0, None):
        issues.append("raw_window_has_monitor")
    if win.get("glfw_iconified") is True:
        issues.append("raw_window_iconified")
    mods = [m for m in (hw.get("mods") or []) if isinstance(m, Mapping)]
    hw_summary = summary.get("hardware") if isinstance(summary.get("hardware"), Mapping) else {}
    if renderer != hw_summary.get("gl_renderer"):
        issues.append("raw_metadata_mismatch:gl_renderer")
    if str(hw.get("gl_vendor") or "") != hw_summary.get("gl_vendor"):
        issues.append("raw_metadata_mismatch:gl_vendor")
    if str(hw.get("gl_version") or "") != hw_summary.get("gl_version"):
        issues.append("raw_metadata_mismatch:gl_version")
    if mods_digest(mods) != hw_summary.get("mods_digest"):
        issues.append("raw_metadata_mismatch:mods_digest")
    if mod_versions(mods) != hw_summary.get("mod_versions"):
        issues.append("raw_metadata_mismatch:mod_versions")
    if canonical(settings) != canonical(summary.get("settings")):
        issues.append("raw_metadata_mismatch:settings")
    if canonical(win) != canonical(summary.get("window")):
        issues.append("raw_metadata_mismatch:window")
    raw_iris = classify_iris(mods, rendering.get("iris_shader_pack"))
    if canonical(raw_iris.get("state")) != canonical((summary.get("iris") or {}).get("state")):
        issues.append("raw_metadata_mismatch:iris_state")

    # Cross-check the run against the matrix scenario/expectations so runs from
    # a different scene/settings profile cannot silently enter a comparison.
    config = manifest.get("config") if isinstance(manifest.get("config"), Mapping) else {}
    expected = config.get("expected") if isinstance(config.get("expected"), Mapping) else {}
    if config.get("scenario") is not None and res.get("scenario") != config.get("scenario"):
        issues.append("raw_config_mismatch:scenario")
    if config.get("warmup_ms") is not None and res.get("warmup_ms") != config.get("warmup_ms"):
        issues.append("raw_config_mismatch:warmup_ms")
    if config.get("duration_ms") is not None and res.get("requested_duration_ms") != config.get("duration_ms"):
        issues.append("raw_config_mismatch:duration_ms")
    if canonical(res.get("options") or {}) != canonical(config.get("options") or {}):
        issues.append("raw_config_mismatch:options")
    requested_camera = config.get("camera") if isinstance(config.get("camera"), Mapping) else None
    if requested_camera:
        for key, tol in (("x", 0.02), ("y", 0.02), ("z", 0.02), ("yaw", 0.05), ("pitch", 0.05)):
            want = requested_camera.get(key)
            got = camera_start.get(key)
            if not is_number(want) or not is_number(got):
                issues.append(f"raw_camera_mismatch:{key}")
                continue
            if key == "yaw":
                diff = abs(((float(got) - float(want) + 180.0) % 360.0) - 180.0)
            else:
                diff = abs(float(got) - float(want))
            if diff > tol:
                issues.append(f"raw_camera_mismatch:{key}")
    exp_renderer = expected.get("renderer")
    if isinstance(exp_renderer, str) and exp_renderer and exp_renderer.lower() not in renderer.lower():
        issues.append("raw_unexpected_renderer")
    exp_vendor = expected.get("vendor")
    if isinstance(exp_vendor, str) and exp_vendor and exp_vendor.lower() not in str(hw.get("gl_vendor") or "").lower():
        issues.append("raw_unexpected_vendor")
    exp_driver = expected.get("driver")
    if isinstance(exp_driver, str) and exp_driver and exp_driver.lower() not in str(hw.get("gl_version") or "").lower():
        issues.append("raw_unexpected_driver")
    exp_resolution = expected.get("resolution")
    if isinstance(exp_resolution, (list, tuple)) and len(exp_resolution) == 2:
        if win.get("width") != exp_resolution[0] or win.get("height") != exp_resolution[1]:
            issues.append("raw_unexpected_resolution")
    exp_iris = expected.get("iris_state")
    if isinstance(exp_iris, str) and exp_iris and raw_iris.get("state") != exp_iris:
        issues.append("raw_unexpected_iris_state")
    exp_settings = expected.get("settings") if isinstance(expected.get("settings"), Mapping) else {}
    for key, want in exp_settings.items():
        if want is None:
            continue
        if key not in settings or settings.get(key) is None:
            issues.append(f"raw_setting_missing:{key}")
            continue
        got = settings.get(key)
        if isinstance(want, bool) or isinstance(got, bool):
            if bool(got) != bool(want):
                issues.append(f"raw_setting_mismatch:{key}")
        elif is_number(want) and is_number(got):
            if abs(float(got) - float(want)) > 1e-6:
                issues.append(f"raw_setting_mismatch:{key}")
        elif str(got).strip().lower() != str(want).strip().lower():
            issues.append(f"raw_setting_mismatch:{key}")
    return res, sorted(set(issues))


# ---------------------------------------------------------------------------
# Dataset preparation: exclusions, raw checks, attributes, schedule balance
# ---------------------------------------------------------------------------


def scenario_key_from_config(config: Mapping[str, Any]) -> str:
    return canonical(
        {
            "scenario": config.get("scenario"),
            "options": config.get("options") or {},
            "world": config.get("world"),
            "world_state": config.get("world_state"),
            "camera": config.get("camera"),
            "warmup_ms": config.get("warmup_ms"),
            "duration_ms": config.get("duration_ms"),
        }
    )


def verify_schedule(manifest: Mapping[str, Any]) -> dict[str, Any]:
    issues: list[str] = []
    schedule = manifest.get("schedule") if isinstance(manifest.get("schedule"), Mapping) else {}
    launches = schedule.get("launches") if isinstance(schedule.get("launches"), list) else []
    config = manifest.get("config") if isinstance(manifest.get("config"), Mapping) else {}
    variants = list(config.get("variants") or [])
    blocks = config.get("blocks")
    if not isinstance(blocks, int) or blocks < 1:
        issues.append("schedule_blocks_missing")
        return {"balanced": False, "issues": issues, "blocks": None, "launches": len(launches)}
    if len(set(launches and [l.get("launch_index") for l in launches if isinstance(l, Mapping)])) != len(launches):
        issues.append("schedule_duplicate_launch_index")
    expected_indices = list(range(1, len(variants) * 2 * blocks + 1))
    actual_indices = sorted(l.get("launch_index") for l in launches if isinstance(l, Mapping))
    if actual_indices != expected_indices:
        issues.append("schedule_launch_indices_not_sequential")
    for block in range(1, blocks + 1):
        first = sorted(
            [l for l in launches if isinstance(l, Mapping) and l.get("block") == block and l.get("half") == "first"],
            key=lambda l: l.get("position_in_half", 0),
        )
        second = sorted(
            [l for l in launches if isinstance(l, Mapping) and l.get("block") == block and l.get("half") == "second"],
            key=lambda l: l.get("position_in_half", 0),
        )
        first_variants = [l.get("variant") for l in first]
        second_variants = [l.get("variant") for l in second]
        if sorted(first_variants) != sorted(variants):
            issues.append(f"schedule_block_{block}_first_half_not_permutation")
        if second_variants != list(reversed(first_variants)):
            issues.append(f"schedule_block_{block}_second_half_not_mirror")
        if len(first) + len(second) != 2 * len(variants):
            issues.append(f"schedule_block_{block}_wrong_launch_count")
    return {"balanced": not issues, "issues": issues, "blocks": blocks, "launches": len(launches)}


def build_attempt_attributes(attempt: Mapping[str, Any], manifest: Mapping[str, Any]) -> dict[str, Any]:
    summary = attempt.get("result_summary") if isinstance(attempt.get("result_summary"), Mapping) else {}
    hw = summary.get("hardware") if isinstance(summary.get("hardware"), Mapping) else {}
    iris = summary.get("iris") if isinstance(summary.get("iris"), Mapping) else {}
    voxy = summary.get("voxy") if isinstance(summary.get("voxy"), Mapping) else {}
    camera = summary.get("camera_start") if isinstance(summary.get("camera_start"), Mapping) else {}
    camera_norm: dict[str, Any] = {}
    for key in ("x", "y", "z", "yaw", "pitch"):
        value = camera.get(key)
        if is_number(value):
            if key == "yaw":
                camera_norm[key] = round(normalize_yaw_deg(float(value)), 4)
            else:
                camera_norm[key] = round(float(value), 4)
        else:
            camera_norm[key] = value
    iris_attr = {"state": iris.get("state")}
    if iris.get("state") == "named_shader_pack":
        iris_attr["pack_name"] = iris.get("pack_name")
    config = manifest.get("config") if isinstance(manifest.get("config"), Mapping) else {}
    git = manifest.get("git") if isinstance(manifest.get("git"), Mapping) else {}
    return {
        "renderer": hw.get("gl_renderer"),
        "vendor": hw.get("gl_vendor"),
        "driver": hw.get("gl_version"),
        "mods_digest": hw.get("mods_digest"),
        "mod_versions": hw.get("mod_versions"),
        "settings": summary.get("settings"),
        "window": summary.get("window"),
        "iris": iris_attr,
        "voxy_render_properties": voxy.get("render_properties"),
        "voxy_pipeline_class": voxy.get("pipeline_class"),
        "voxy_mod_version": voxy.get("mod_version"),
        "scenario": summary.get("scenario"),
        "options": summary.get("options"),
        "camera_start": camera_norm,
        "warmup_ms": summary.get("warmup_ms"),
        "duration_ms": summary.get("requested_duration_ms"),
        "world": config.get("world"),
        "world_state": config.get("world_state"),
        # Retain strict commit matching for legacy evidence. Verified v2 runs compare
        # the non-documentation tree plus loaded code and effective scene instead.
        "git_commit": None if attempt.get("runtime_identity") else git.get("commit"),
        "runtime_common": (attempt.get("runtime_identity") or {}).get("common"),
        "runtime_lane": (attempt.get("runtime_identity") or {}).get("lane"),
    }


def compare_attribute_sets(items: Sequence[tuple[str, Mapping[str, Any]]]) -> list[dict[str, Any]]:
    """Return attribute mismatches across labeled attribute dictionaries."""
    if not items:
        return []
    keys = sorted({key for _, attrs in items for key in attrs.keys()})
    mismatches: list[dict[str, Any]] = []
    for key in keys:
        if key == "runtime_lane":
            # A is native. B/C/D intentionally differ in configuration. Each
            # lane must reproduce its own binary/config in every confirmation.
            lanes = {}
            for label, attrs in items:
                variant = label.split("#")[0].split(":")[-1]
                lane = attrs.get(key)
                if lanes.setdefault(variant, lane) != lane:
                    mismatches.append({"attribute": "runtime_lane_" + variant, "values": []})
            continue
        by_value: dict[str, list[str]] = {}
        for label, attrs in items:
            canon = canonical(attrs.get(key))
            by_value.setdefault(canon, []).append(label)
        if len(by_value) > 1:
            mismatches.append(
                {
                    "attribute": key,
                    "values": [
                        {"canonical": value, "runs": labels[:6], "run_count": len(labels)}
                        for value, labels in sorted(by_value.items())
                    ],
                }
            )
    return mismatches


def prepare_dataset(manifest_path: Path, manifest: Mapping[str, Any]) -> dict[str, Any]:
    manifest_dir = manifest_path.parent
    attempts = [a for a in (manifest.get("attempts") or []) if isinstance(a, Mapping)]
    schedule = manifest.get("schedule") if isinstance(manifest.get("schedule"), Mapping) else {}
    launches = schedule.get("launches") if isinstance(schedule.get("launches"), list) else []
    attempts_by_index = {a.get("launch_index"): a for a in attempts if isinstance(a.get("launch_index"), int)}
    raw_ok: dict[int, dict[str, Any]] = {}
    raw_failures: list[dict[str, Any]] = []
    excluded_attempts: list[dict[str, Any]] = []
    usable_attempts: list[Mapping[str, Any]] = []
    raw_data_issues: list[dict[str, Any]] = []
    for attempt in attempts:
        launch_index = attempt.get("launch_index")
        variant = attempt.get("variant")
        if not attempt.get("valid") or attempt.get("status") != "valid":
            excluded_attempts.append(
                {
                    "launch_index": launch_index,
                    "variant": variant,
                    "status": attempt.get("status"),
                    "reasons": attempt.get("exclusion_reasons") or ["excluded"],
                }
            )
            continue
        raw_result, issues = verify_raw_attempt(manifest_dir, manifest, attempt)
        if issues or raw_result is None:
            failure = {"launch_index": launch_index, "variant": variant, "issues": issues or ["raw_result_missing"]}
            raw_failures.append(failure)
            raw_data_issues.append(failure)
            excluded_attempts.append(
                {
                    "launch_index": launch_index,
                    "variant": variant,
                    "status": "raw_check_failed",
                    "reasons": ["raw_check_failed:" + issue for issue in (issues or ["raw_result_missing"])],
                }
            )
            continue
        raw_ok[int(launch_index)] = {"result": raw_result, "metrics": extract_metrics(raw_result)}
        usable_attempts.append(attempt)
    attempted_indices = set(attempts_by_index.keys())
    not_attempted = []
    for launch in launches:
        if isinstance(launch, Mapping) and launch.get("launch_index") not in attempted_indices:
            not_attempted.append(
                {"launch_index": launch.get("launch_index"), "variant": launch.get("variant"), "block": launch.get("block"), "half": launch.get("half")}
            )
    attr_items = [
        (f"{a.get('variant')}#{a.get('launch_index')}", build_attempt_attributes(a, manifest)) for a in usable_attempts
    ]
    attribute_mismatches = compare_attribute_sets(attr_items)
    schedule_check = verify_schedule(manifest)
    by_reason: dict[str, int] = {}
    for item in excluded_attempts:
        for reason in item["reasons"]:
            key = str(reason).split(":", 1)[0]
            by_reason[key] = by_reason.get(key, 0) + 1
    for item in not_attempted:
        key = "not_attempted"
        by_reason[key] = by_reason.get(key, 0) + 1
    return {
        "manifest_path": str(manifest_path),
        "manifest": manifest,
        "manifest_dir": manifest_dir,
        "scenario_key": scenario_key_from_config(manifest.get("config") or {}),
        "attempts_by_index": attempts_by_index,
        "raw_ok": raw_ok,
        "raw_failures": raw_failures,
        "raw_data_issues": raw_data_issues,
        "excluded_attempts": excluded_attempts,
        "not_attempted": not_attempted,
        "usable_attempts": usable_attempts,
        "attribute_mismatches": attribute_mismatches,
        "schedule_balance": schedule_check,
        "exclusions": {
            "scheduled_launches": len(launches),
            "attempted_launches": len(attempts),
            "valid_manifest_attempts": sum(1 for a in attempts if a.get("valid") and a.get("status") == "valid"),
            "usable_attempts": len(usable_attempts),
            "excluded_attempts": excluded_attempts,
            "not_attempted_launches": not_attempted,
            "raw_check_failures": raw_failures,
            "by_reason": by_reason,
        },
        "attributes_by_label": dict(attr_items),
    }


# ---------------------------------------------------------------------------
# Pairing and metrics
# ---------------------------------------------------------------------------


def build_pairs(dataset: Mapping[str, Any], baseline: str, candidate: str) -> tuple[list[dict[str, Any]], list[dict[str, Any]]]:
    manifest = dataset["manifest"]
    attempts_by_index: Mapping[int, Mapping[str, Any]] = dataset["attempts_by_index"]
    raw_ok: Mapping[int, dict[str, Any]] = dataset["raw_ok"]
    raw_failure_indices = {item["launch_index"] for item in dataset["raw_failures"]}
    launches = [l for l in ((manifest.get("schedule") or {}).get("launches") or []) if isinstance(l, Mapping)]
    blocks = sorted({l.get("block") for l in launches if isinstance(l.get("block"), int)})
    pairs: list[dict[str, Any]] = []
    incomplete: list[dict[str, Any]] = []
    for block in blocks:
        for half in ("first", "second"):
            half_launches = sorted(
                [l for l in launches if l.get("block") == block and l.get("half") == half],
                key=lambda l: l.get("position_in_half", 0),
            )
            b_slots = [l for l in half_launches if l.get("variant") == baseline]
            c_slots = [l for l in half_launches if l.get("variant") == candidate]
            if len(b_slots) != 1 or len(c_slots) != 1:
                incomplete.append({"block": block, "half": half, "reasons": ["schedule_slot_missing_for_comparison"]})
                continue
            b_launch, c_launch = b_slots[0], c_slots[0]
            b_idx, c_idx = b_launch.get("launch_index"), c_launch.get("launch_index")
            reasons: list[str] = []
            for side, idx in (("baseline", b_idx), ("candidate", c_idx)):
                att = attempts_by_index.get(idx)
                if att is None:
                    reasons.append(f"{side}:not_attempted")
                elif not att.get("valid") or att.get("status") != "valid":
                    reasons.append(f"{side}:" + ",".join(att.get("exclusion_reasons") or [str(att.get("status"))]))
                elif idx in raw_failure_indices:
                    detail = next((f["issues"] for f in dataset["raw_failures"] if f["launch_index"] == idx), [])
                    reasons.append(f"{side}:raw_check_failed:" + ";".join(str(x) for x in detail))
                elif idx not in raw_ok:
                    reasons.append(f"{side}:raw_result_unusable")
            if reasons:
                incomplete.append(
                    {
                        "block": block,
                        "half": half,
                        "baseline_launch_index": b_idx,
                        "candidate_launch_index": c_idx,
                        "reasons": reasons,
                    }
                )
                continue
            b_metrics = raw_ok[int(b_idx)]["metrics"]
            c_metrics = raw_ok[int(c_idx)]["metrics"]
            pairs.append(
                {
                    "pair_index": len(pairs) + 1,
                    "block": block,
                    "half": half,
                    "baseline_launch_index": b_idx,
                    "candidate_launch_index": c_idx,
                    "order": "baseline_first" if int(b_idx) < int(c_idx) else "candidate_first",
                    "baseline_metrics": b_metrics,
                    "candidate_metrics": c_metrics,
                }
            )
    return pairs, incomplete


def analyze_metric(
    spec: Mapping[str, Any],
    pairs: Sequence[Mapping[str, Any]],
    *,
    alpha_adjusted: float,
    alpha_unadjusted: float,
    keep_threshold_pct: float,
    regression_threshold_pct: float,
    min_pairs: int,
    bootstrap_resamples: int,
    bootstrap_seed: int,
) -> dict[str, Any]:
    key = spec["key"]
    higher_is_better = bool(spec["higher_is_better"])
    sign = 1.0 if higher_is_better else -1.0
    rows: list[dict[str, Any]] = []
    improvement_logs: list[float] = []
    log_ratios: list[float] = []
    baseline_values: list[float] = []
    candidate_values: list[float] = []
    missing_reasons: list[str] = []
    for pair in pairs:
        base_val = (pair.get("baseline_metrics") or {}).get(key)
        cand_val = (pair.get("candidate_metrics") or {}).get(key)
        if not (is_number(base_val) and is_number(cand_val) and float(base_val) > 0 and float(cand_val) > 0):
            missing_reasons.append(f"pair_{pair.get('pair_index')}:missing_or_non_positive")
            continue
        b = float(base_val)
        c = float(cand_val)
        ratio = c / b
        log_ratio = math.log(ratio)
        improvement_log = sign * log_ratio
        rows.append(
            {
                "pair_index": pair["pair_index"],
                "block": pair["block"],
                "half": pair["half"],
                "order": pair["order"],
                "baseline_launch_index": pair["baseline_launch_index"],
                "candidate_launch_index": pair["candidate_launch_index"],
                "baseline_value": b,
                "candidate_value": c,
                "delta": c - b,
                "ratio_candidate_over_baseline": ratio,
                "log_ratio_candidate_over_baseline": log_ratio,
                "improvement_log": improvement_log,
            }
        )
        improvement_logs.append(improvement_log)
        log_ratios.append(log_ratio)
        baseline_values.append(b)
        candidate_values.append(c)
    n = len(improvement_logs)
    report: dict[str, Any] = {
        "key": key,
        "label": spec["label"],
        "higher_is_better": higher_is_better,
        "primary": bool(spec["primary"]),
        "n_pairs": n,
        "n_pairs_requested": len(pairs),
        "min_pairs": min_pairs,
        "sufficient_pairs": n >= min_pairs,
        "alpha_adjusted": alpha_adjusted,
        "alpha_unadjusted": alpha_unadjusted,
        "ci_level": 1.0 - alpha_adjusted,
        "ci_level_unadjusted": 1.0 - alpha_unadjusted,
        "ci_method": "paired_t_two_sided_log_scale",
        "improvement_pct": None,
        "improvement_pct_ci_low": None,
        "improvement_pct_ci_high": None,
        "improvement_pct_ci_low_unadjusted": None,
        "improvement_pct_ci_high_unadjusted": None,
        "geometric_ratio_candidate_over_baseline": None,
        "baseline_geomean": None,
        "candidate_geomean": None,
        "mean_improvement_log": None,
        "sd_improvement_log": None,
        "se_improvement_log": None,
        "df": None,
        "t_critical": None,
        "bootstrap": None,
        "order_counts": {},
        "order_effect_pct": None,
        "claims": {
            "keep_threshold_pct": keep_threshold_pct,
            "regression_threshold_pct": regression_threshold_pct,
            "keep_threshold_supported": False,
            "regression_threshold_supported": False,
        },
        "status": "not_available",
        "reason": None,
        "pairs": rows,
    }
    if n == 0:
        report["reason"] = "; ".join(missing_reasons) if missing_reasons else "no pairs available"
        return report
    mean_imp = statistics.fmean(improvement_logs)
    mean_log_ratio = statistics.fmean(log_ratios)
    report["mean_improvement_log"] = mean_imp
    report["geometric_ratio_candidate_over_baseline"] = math.exp(mean_log_ratio)
    report["baseline_geomean"] = math.exp(statistics.fmean([math.log(v) for v in baseline_values]))
    report["candidate_geomean"] = math.exp(statistics.fmean([math.log(v) for v in candidate_values]))
    report["improvement_pct"] = (math.exp(mean_imp) - 1.0) * 100.0
    order_counts: dict[str, int] = {"baseline_first": 0, "candidate_first": 0}
    for row in rows:
        order_counts[row["order"]] = order_counts.get(row["order"], 0) + 1
    report["order_counts"] = order_counts
    bf = [r["improvement_log"] for r in rows if r["order"] == "baseline_first"]
    cf = [r["improvement_log"] for r in rows if r["order"] == "candidate_first"]
    if bf and cf:
        report["order_effect_pct"] = (math.exp(statistics.fmean(bf)) - math.exp(statistics.fmean(cf))) * 100.0
    if n >= 2:
        sd = statistics.stdev(improvement_logs)
        se = sd / math.sqrt(n)
        df = n - 1
        t_adj = t_critical_two_sided(alpha_adjusted, df)
        t_unadj = t_critical_two_sided(alpha_unadjusted, df)
        report["sd_improvement_log"] = sd
        report["se_improvement_log"] = se
        report["df"] = df
        report["t_critical"] = t_adj
        report["improvement_pct_ci_low"] = (math.exp(mean_imp - t_adj * se) - 1.0) * 100.0
        report["improvement_pct_ci_high"] = (math.exp(mean_imp + t_adj * se) - 1.0) * 100.0
        report["improvement_pct_ci_low_unadjusted"] = (math.exp(mean_imp - t_unadj * se) - 1.0) * 100.0
        report["improvement_pct_ci_high_unadjusted"] = (math.exp(mean_imp + t_unadj * se) - 1.0) * 100.0
        boot = bootstrap_mean_ci(improvement_logs, alpha_adjusted, bootstrap_resamples, bootstrap_seed)
        if boot is not None:
            lo, hi = boot
            report["bootstrap"] = {
                "method": "paired_percentile_bootstrap_mean_log_improvement",
                "resamples": bootstrap_resamples,
                "seed": bootstrap_seed,
                "ci_level": 1.0 - alpha_adjusted,
                "improvement_pct_ci_low": (math.exp(lo) - 1.0) * 100.0,
                "improvement_pct_ci_high": (math.exp(hi) - 1.0) * 100.0,
                "note": "small-sample percentile bootstrap is optimistic; paired-t CI governs decisions",
            }
    ci_low = report["improvement_pct_ci_low"]
    ci_high = report["improvement_pct_ci_high"]
    if n < 2 or ci_low is None or ci_high is None:
        report["status"] = "insufficient_pairs"
        report["reason"] = "fewer than 2 complete pairs; confidence interval undefined"
    else:
        report["claims"]["keep_threshold_supported"] = bool(n >= min_pairs and ci_low > keep_threshold_pct)
        report["claims"]["regression_threshold_supported"] = bool(n >= min_pairs and ci_high < -regression_threshold_pct)
        if n < min_pairs:
            report["status"] = "insufficient_pairs"
        elif ci_low > 0:
            report["status"] = "supported_improvement"
        elif ci_high < 0:
            report["status"] = "supported_regression"
        else:
            report["status"] = "uncertain"
    return report


def compute_drift(
    dataset: Mapping[str, Any],
    pairs: Sequence[Mapping[str, Any]],
    *,
    warn_pct: float,
    primary_metric_key: str = PRIMARY_KEY,
) -> dict[str, Any]:
    usable = dataset["usable_attempts"]
    raw_ok = dataset["raw_ok"]
    points: list[dict[str, Any]] = []
    for att in usable:
        idx = att.get("launch_index")
        if idx not in raw_ok:
            continue
        value = raw_ok[idx]["metrics"].get(primary_metric_key)
        if is_number(value) and float(value) > 0:
            points.append(
                {
                    "launch_index": int(idx),
                    "variant": att.get("variant"),
                    "half": att.get("half"),
                    "value": float(value),
                    "log_value": math.log(float(value)),
                }
            )
    points.sort(key=lambda p: p["launch_index"])
    drift: dict[str, Any] = {
        "metric": primary_metric_key,
        "n_runs": len(points),
        "warn_threshold_pct_total": warn_pct,
        "linear_slope_log_per_launch": None,
        "linear_slope_pct_per_launch": None,
        "predicted_change_pct_over_sequence": None,
        "r_squared": None,
        "first_half_vs_second_half_pct": None,
        "drift_warning": False,
        "order_counts": {"baseline_first": 0, "candidate_first": 0},
        "order_balanced": None,
        "order_effect_pct": None,
        "order_imbalance": None,
        "note": "descriptive sequence-order diagnostics; runs (not frames) are observations; paired mirrored blocks cancel linear drift",
    }
    if len(points) >= 2:
        xs = [float(p["launch_index"]) for p in points]
        ys = [p["log_value"] for p in points]
        x_mean = statistics.fmean(xs)
        y_mean = statistics.fmean(ys)
        sxx = sum((x - x_mean) ** 2 for x in xs)
        sxy = sum((x - x_mean) * (y - y_mean) for x, y in zip(xs, ys))
        slope = sxy / sxx if sxx > 0 else 0.0
        intercept = y_mean - slope * x_mean
        ss_tot = sum((y - y_mean) ** 2 for y in ys)
        ss_res = sum((y - (intercept + slope * x)) ** 2 for x, y in zip(xs, ys))
        r2 = 1.0 - ss_res / ss_tot if ss_tot > 0 else 0.0
        span = max(xs) - min(xs)
        predicted_pct = (math.exp(slope * span) - 1.0) * 100.0
        drift.update(
            {
                "linear_slope_log_per_launch": slope,
                "linear_slope_pct_per_launch": (math.exp(slope) - 1.0) * 100.0,
                "predicted_change_pct_over_sequence": predicted_pct,
                "r_squared": r2,
                "span_launches": span,
            }
        )
        first_values = [p["log_value"] for p in points if p["half"] == "first"]
        second_values = [p["log_value"] for p in points if p["half"] == "second"]
        if first_values and second_values:
            drift["first_half_vs_second_half_pct"] = (
                math.exp(statistics.fmean(second_values) - statistics.fmean(first_values)) - 1.0
            ) * 100.0
        drift["drift_warning"] = bool(abs(predicted_pct) >= warn_pct)
    if pairs:
        order_counts = {"baseline_first": 0, "candidate_first": 0}
        for pair in pairs:
            order_counts[pair["order"]] = order_counts.get(pair["order"], 0) + 1
        drift["order_counts"] = order_counts
        imbalance = abs(order_counts["baseline_first"] - order_counts["candidate_first"])
        drift["order_imbalance"] = imbalance
        drift["order_balanced"] = imbalance <= 1
        if order_counts["baseline_first"] and order_counts["candidate_first"]:
            bf, cf = [], []
            for pair in pairs:
                b = (pair.get("baseline_metrics") or {}).get(primary_metric_key)
                c = (pair.get("candidate_metrics") or {}).get(primary_metric_key)
                if is_number(b) and is_number(c) and float(b) > 0 and float(c) > 0:
                    log_imp = math.log(float(c) / float(b))
                    (bf if pair["order"] == "baseline_first" else cf).append(log_imp)
            if bf and cf:
                drift["order_effect_pct"] = (math.exp(statistics.fmean(bf)) - math.exp(statistics.fmean(cf))) * 100.0
    return drift


# ---------------------------------------------------------------------------
# Correctness / gates
# ---------------------------------------------------------------------------


def parse_gate_value(value: Any) -> str | None:
    pass_strings = {"pass", "passed", "ok", "success", "successful", "true", "yes", "green"}
    fail_strings = {"fail", "failed", "failure", "error", "false", "no", "red"}
    if value is None:
        return None
    if isinstance(value, bool):
        return "PASS" if value else "FAIL"
    if isinstance(value, str):
        lowered = value.strip().lower()
        if lowered in pass_strings:
            return "PASS"
        if lowered in fail_strings:
            return "FAIL"
        return None
    if isinstance(value, Mapping):
        for key in ("status", "result", "passed", "ok", "success", "correctness", "valid"):
            if key in value:
                parsed = parse_gate_value(value[key])
                if parsed is not None:
                    return parsed
    return None


def load_correctness_map(args: argparse.Namespace, manifest: Mapping[str, Any], variants: Sequence[str]) -> dict[str, str]:
    correctness: dict[str, str] = {v: "NOT_REPORTED" for v in variants}
    embedded = manifest.get("correctness")
    if isinstance(embedded, Mapping):
        for variant, value in embedded.items():
            parsed = parse_gate_value(value)
            if variant in correctness and parsed:
                correctness[variant] = parsed
    if args.correctness_json:
        path = Path(args.correctness_json)
        if not path.is_file():
            raise AnalysisError(f"--correctness-json file not found: {path}")
        try:
            data = json.loads(path.read_text(encoding="utf-8-sig"))
        except Exception as exc:  # noqa: BLE001
            raise AnalysisError(f"--correctness-json is not valid JSON: {exc}") from None
        if not isinstance(data, Mapping):
            raise AnalysisError("--correctness-json must be a JSON object mapping variant -> PASS/FAIL")
        for variant, value in data.items():
            parsed = parse_gate_value(value)
            if parsed is None:
                raise AnalysisError(f"invalid correctness status for variant {variant!r}: {value!r}")
            correctness[str(variant)] = parsed
    return correctness


def combine_correctness(correctness: Mapping[str, str], baseline: str, candidate: str, args: argparse.Namespace) -> dict[str, Any]:
    base = parse_gate_value(args.baseline_correctness) if args.baseline_correctness else correctness.get(baseline, "NOT_REPORTED")
    cand = parse_gate_value(args.candidate_correctness) if args.candidate_correctness else correctness.get(candidate, "NOT_REPORTED")
    base = base or "NOT_REPORTED"
    cand = cand or "NOT_REPORTED"
    if base == "FAIL" or cand == "FAIL":
        status = "FAIL"
    elif base == "PASS" and cand == "PASS":
        status = "PASS"
    elif base == "PASS" or cand == "PASS":
        status = "PARTIAL"
    else:
        status = "NOT_REPORTED"
    return {"baseline": base, "candidate": cand, "status": status}


# ---------------------------------------------------------------------------
# Core comparison analysis
# ---------------------------------------------------------------------------


def analyze_confirmation(
    confirmation_dataset: Mapping[str, Any],
    primary_dataset: Mapping[str, Any],
    *,
    baseline: str,
    candidate: str,
    correctness: Mapping[str, str],
    args: argparse.Namespace,
    thresholds: Mapping[str, Any],
) -> dict[str, Any]:
    manifest = confirmation_dataset["manifest"]
    config = manifest.get("config") or {}
    variants = list(config.get("variants") or [])
    corr_map = load_correctness_map(args, manifest, variants)
    correctness_result = combine_correctness(corr_map, baseline, candidate, args)
    dataset = confirmation_dataset
    pairs, incomplete = build_pairs(dataset, baseline, candidate)
    primary_spec = next(m for m in METRICS if m["primary"])
    metrics: dict[str, Any] = {}
    for idx, spec in enumerate(METRICS):
        metrics[spec["key"]] = analyze_metric(
            spec,
            pairs,
            alpha_adjusted=thresholds["alpha_adjusted"],
            alpha_unadjusted=thresholds["alpha"],
            keep_threshold_pct=thresholds["keep_threshold_pct"],
            regression_threshold_pct=thresholds["regression_threshold_pct"],
            min_pairs=thresholds["min_pairs"],
            bootstrap_resamples=thresholds["bootstrap_resamples"],
            bootstrap_seed=int(thresholds["bootstrap_seed"]) + 1009 * (idx + 1),
        )
    primary = metrics[PRIMARY_KEY]
    drift = compute_drift(dataset, pairs, warn_pct=thresholds["drift_warn_pct"])
    # Cross-matrix attribute matching with the primary dataset.
    combined_items = list((dataset.get("attributes_by_label") or {}).items())
    primary_items = list((primary_dataset.get("attributes_by_label") or {}).items())
    cross_mismatches = compare_attribute_sets(
        [("confirmation:" + label, attrs) for label, attrs in combined_items]
        + [("primary:" + label, attrs) for label, attrs in primary_items]
    )
    setup_mismatches = list(dataset.get("attribute_mismatches") or []) + cross_mismatches
    raw_failures = list(dataset.get("raw_failures") or [])
    schedule_balanced = bool((dataset.get("schedule_balance") or {}).get("balanced"))
    order_balanced = bool(drift.get("order_balanced"))
    supported_regressions = [
        key
        for key, item in metrics.items()
        if item.get("claims", {}).get("regression_threshold_supported")
    ]
    reasons: list[str] = []
    revert = False
    if correctness_result["status"] == "FAIL":
        revert = True
        reasons.append(
            f"confirmation correctness FAIL (baseline={correctness_result['baseline']}, candidate={correctness_result['candidate']})"
        )
    if supported_regressions:
        revert = True
        reasons.append("confirmation supported regression beyond threshold: " + ", ".join(supported_regressions))
    blockers: list[str] = []
    if raw_failures:
        blockers.append(f"confirmation raw-data checks failed ({len(raw_failures)})")
    if setup_mismatches:
        blockers.append("confirmation setup/attribute mismatch: " + ", ".join(m["attribute"] for m in setup_mismatches))
    if not schedule_balanced:
        blockers.append("confirmation schedule is not balanced")
    if not order_balanced:
        blockers.append("confirmation pair order imbalance")
    if correctness_result["status"] != "PASS" and not revert:
        blockers.append(
            f"confirmation correctness must be PASS (baseline={correctness_result['baseline']}, candidate={correctness_result['candidate']})"
        )
    if primary.get("n_pairs", 0) < thresholds["min_pairs"]:
        blockers.append(f"confirmation insufficient pairs ({primary.get('n_pairs', 0)} < {thresholds['min_pairs']})")
    ci_low = primary.get("improvement_pct_ci_low")
    point = primary.get("improvement_pct")
    if point is None or ci_low is None:
        blockers.append("confirmation primary avg_fps CI unavailable")
    else:
        if not (point > 0 and ci_low > 0):
            blockers.append(
                f"confirmation did not support a positive avg_fps effect (point {point:+.2f}%, CI lower {ci_low:+.2f}%)"
            )
    if revert:
        outcome = "revert"
        reasons = reasons + blockers
    elif blockers:
        outcome = "not_confirmed"
        reasons = blockers
    else:
        outcome = "confirmed"
        reasons = [
            f"confirmation avg_fps improvement {point:+.2f}% (CI lower {ci_low:+.2f}% > 0), "
            f"{primary.get('n_pairs')} pairs, correctness PASS, setup matched"
        ]
    return {
        "manifest": dataset["manifest_path"],
        "matrix_id": manifest.get("matrix_id"),
        "outcome": outcome,
        "confirmed": outcome == "confirmed",
        "revert": outcome == "revert",
        "reasons": reasons,
        "warnings": [],
        "correctness": correctness_result,
        "n_pairs": primary.get("n_pairs", 0),
        "incomplete_pairs": incomplete,
        "primary_metric": {
            "improvement_pct": point,
            "improvement_pct_ci_low": ci_low,
            "improvement_pct_ci_high": primary.get("improvement_pct_ci_high"),
            "n_pairs": primary.get("n_pairs"),
        },
        "setup_mismatches": setup_mismatches,
        "raw_failures": raw_failures,
        "schedule_balanced": schedule_balanced,
        "drift": drift,
    }


def analyze_dataset_comparison(
    dataset: Mapping[str, Any],
    *,
    baseline: str,
    candidate: str,
    manifest_index: int,
    correctness_map: Mapping[str, str],
    args: argparse.Namespace,
    thresholds: Mapping[str, Any],
    confirmation_datasets: Sequence[Mapping[str, Any]],
) -> dict[str, Any]:
    manifest = dataset["manifest"]
    config = manifest.get("config") or {}
    variants = list(config.get("variants") or [])
    if baseline not in variants or candidate not in variants:
        raise AnalysisError(
            f"comparison {baseline}:{candidate} requires both variants in manifest {dataset['manifest_path']} (has {', '.join(variants)})"
        )
    correctness = combine_correctness(correctness_map, baseline, candidate, args)
    pairs, incomplete = build_pairs(dataset, baseline, candidate)
    metrics: dict[str, Any] = {}
    for idx, spec in enumerate(METRICS):
        metrics[spec["key"]] = analyze_metric(
            spec,
            pairs,
            alpha_adjusted=thresholds["alpha_adjusted"],
            alpha_unadjusted=thresholds["alpha"],
            keep_threshold_pct=thresholds["keep_threshold_pct"],
            regression_threshold_pct=thresholds["regression_threshold_pct"],
            min_pairs=thresholds["min_pairs"],
            bootstrap_resamples=thresholds["bootstrap_resamples"],
            bootstrap_seed=int(thresholds["bootstrap_seed"]) + 1009 * (idx + 1) + 7919 * manifest_index,
        )
    primary = metrics[PRIMARY_KEY]
    drift = compute_drift(dataset, pairs, warn_pct=thresholds["drift_warn_pct"])
    setup_mismatches = list(dataset.get("attribute_mismatches") or [])
    raw_failures = list(dataset.get("raw_failures") or [])
    schedule_balanced = bool((dataset.get("schedule_balance") or {}).get("balanced"))
    order_balanced = bool(drift.get("order_balanced"))
    schedule_issues = list((dataset.get("schedule_balance") or {}).get("issues") or [])

    scenario_key = dataset["scenario_key"]
    matched_confirmations = [
        cd for cd in confirmation_datasets if cd.get("scenario_key") == scenario_key
    ]
    confirmation_results: list[dict[str, Any]] = []
    for cd in matched_confirmations:
        confirmation_results.append(
            analyze_confirmation(
                cd,
                dataset,
                baseline=baseline,
                candidate=candidate,
                correctness=correctness_map,
                args=args,
                thresholds=thresholds,
            )
        )

    reasons: list[str] = []
    warnings: list[str] = []
    decision = "INVESTIGATE"

    # 1) Hard REVERT conditions: correctness failure or confirmed regression.
    revert_reasons: list[str] = []
    if correctness["status"] == "FAIL":
        revert_reasons.append(
            f"correctness FAIL (baseline={correctness['baseline']}, candidate={correctness['candidate']})"
        )
    confirmed_regressions: list[str] = []
    for key, item in metrics.items():
        if item.get("claims", {}).get("regression_threshold_supported"):
            confirmed_regressions.append(key)
            revert_reasons.append(
                f"{key} supported regression: improvement {item['improvement_pct']:+.2f}% "
                f"(CI upper {item['improvement_pct_ci_high']:+.2f}% < -{thresholds['regression_threshold_pct']:.2f}%)"
            )
    confirmation_reverts = [c for c in confirmation_results if c.get("revert")]
    for c in confirmation_reverts:
        revert_reasons.append(f"confirmation {c.get('matrix_id')}: " + "; ".join(c.get("reasons") or ["revert"]))
    if revert_reasons:
        decision = "REVERT"
        reasons = revert_reasons

    # 2) KEEP criteria / blockers otherwise.
    blockers: list[str] = []
    if raw_failures:
        blockers.append(f"raw-data verification failed for {len(raw_failures)} attempt(s)")
    if setup_mismatches:
        blockers.append(
            "setup/attribute mismatch: " + ", ".join(m.get("attribute", "?") for m in setup_mismatches)
        )
    if not schedule_balanced:
        blockers.append("schedule is not a balanced mirrored block schedule" + (f" ({'; '.join(schedule_issues)})" if schedule_issues else ""))
    if not order_balanced:
        blockers.append(
            f"pair order imbalance (baseline_first={drift['order_counts'].get('baseline_first')}, "
            f"candidate_first={drift['order_counts'].get('candidate_first')})"
        )
    if drift.get("drift_warning") and not order_balanced:
        blockers.append(
            f"drift {drift.get('predicted_change_pct_over_sequence'):+.2f}% over sequence with unbalanced pair order"
        )
    if correctness["status"] != "PASS":
        blockers.append(
            f"correctness PASS required for KEEP (baseline={correctness['baseline']}, candidate={correctness['candidate']})"
        )
    if primary.get("n_pairs", 0) < thresholds["min_pairs"]:
        blockers.append(f"insufficient valid matched pairs ({primary.get('n_pairs', 0)} < {thresholds['min_pairs']})")
    if primary.get("improvement_pct") is None or primary.get("improvement_pct_ci_low") is None:
        blockers.append("primary avg_fps paired estimate/CI unavailable")
    else:
        point = primary["improvement_pct"]
        ci_low = primary["improvement_pct_ci_low"]
        ci_high = primary["improvement_pct_ci_high"]
        if not point > thresholds["keep_threshold_pct"]:
            blockers.append(
                f"primary avg_fps point gain {point:+.2f}% does not exceed +{thresholds['keep_threshold_pct']:.2f}%"
            )
        if not ci_low > thresholds["keep_threshold_pct"]:
            blockers.append(
                f"primary avg_fps CI lower bound {ci_low:+.2f}% (level {thresholds['alpha_adjusted'] and (1 - thresholds['alpha_adjusted']) * 100:.1f}%) "
                f"does not support +{thresholds['keep_threshold_pct']:.2f}% effect (CI [{ci_low:+.2f}%, {ci_high:+.2f}%])"
            )
    # Secondary point regressions beyond threshold block KEEP (CI support -> REVERT above).
    if primary.get("improvement_pct") is not None and primary["improvement_pct"] < -thresholds["regression_threshold_pct"]:
        blockers.append(
            f"primary avg_fps point estimate regressed {primary['improvement_pct']:+.2f}% beyond -{thresholds['regression_threshold_pct']:.2f}% (regression not CI-confirmed)"
        )
    for key, item in metrics.items():
        if key == PRIMARY_KEY:
            continue
        value = item.get("improvement_pct")
        if value is not None and value < -thresholds["regression_threshold_pct"]:
            blockers.append(
                f"{key} point estimate regressed {value:+.2f}% beyond -{thresholds['regression_threshold_pct']:.2f}% (regression not CI-confirmed)"
            )
    # Confirmation requirement.
    if not thresholds.get("require_confirmation", True):
        warnings.append("confirmation requirement disabled by caller")
    elif not confirmation_results:
        blockers.append(
            "independent confirmation matrix required for KEEP (pass --confirmation MANIFEST with matching scenario/setup)"
        )
    else:
        for c in confirmation_results:
            if c["outcome"] != "confirmed":
                blockers.append(
                    f"confirmation {c.get('matrix_id')} {c['outcome']}: " + "; ".join(c.get("reasons") or [])
                )
    if warnings:
        pass
    if decision != "REVERT":
        if blockers:
            decision = "INVESTIGATE"
            reasons = blockers
        else:
            decision = "KEEP"
            point = primary.get("improvement_pct")
            ci_low = primary.get("improvement_pct_ci_low")
            reasons = [
                f"correctness PASS; {primary.get('n_pairs')} matched pairs; setup and raw-data checks passed; order balanced",
                f"avg_fps improvement {point:+.2f}% with {thresholds['alpha_adjusted'] and (1 - thresholds['alpha_adjusted']) * 100:.1f}% paired-t CI lower bound {ci_low:+.2f}% > +{thresholds['keep_threshold_pct']:.2f}%",
                f"confirmation confirmed by {len(confirmation_results)} independent matrix(es)",
            ]
    # Warnings (never silently hide uncertainty).
    if drift.get("drift_warning") and order_balanced:
        warnings.append(
            f"drift warning: predicted {drift.get('predicted_change_pct_over_sequence'):+.2f}% change over sequence "
            f"(paired mirrored design cancels linear drift; pair order balanced)"
        )
    for c in confirmation_results:
        if c.get("outcome") == "confirmed" and c.get("drift", {}).get("drift_warning") and c.get("drift", {}).get("order_balanced"):
            warnings.append(f"confirmation {c.get('matrix_id')} drift warning")
    if any(not item.get("sufficient_pairs") for item in metrics.values() if item.get("n_pairs", 0) > 0):
        warnings.append("one or more secondary metrics have fewer than --min-pairs observations")

    return {
        "manifest": dataset["manifest_path"],
        "matrix_id": manifest.get("matrix_id"),
        "scenario_key": scenario_key,
        "scenario": config.get("scenario"),
        "options": config.get("options"),
        "world": config.get("world"),
        "camera": config.get("camera"),
        "variants_present": variants,
        "baseline_variant": baseline,
        "candidate_variant": candidate,
        "decision": decision,
        "reasons": reasons,
        "warnings": warnings,
        "correctness": correctness,
        "n_pairs": len(pairs),
        "n_pairs_requested": len(pairs) + len(incomplete),
        "pairs": [
            {
                "pair_index": p["pair_index"],
                "block": p["block"],
                "half": p["half"],
                "order": p["order"],
                "baseline_launch_index": p["baseline_launch_index"],
                "candidate_launch_index": p["candidate_launch_index"],
                "baseline_metrics": {k: p["baseline_metrics"].get(k) for k in METRIC_KEYS},
                "candidate_metrics": {k: p["candidate_metrics"].get(k) for k in METRIC_KEYS},
            }
            for p in pairs
        ],
        "incomplete_pairs": incomplete,
        "metrics": metrics,
        "drift": drift,
        "setup_mismatches": setup_mismatches,
        "raw_data_checks": {
            "checked_attempts": len(dataset["usable_attempts"]),
            "raw_files_verified": len(dataset["raw_ok"]),
            "failures": raw_failures,
            "issues": dataset["raw_data_issues"],
        },
        "exclusions": dataset["exclusions"],
        "schedule_balance": dataset["schedule_balance"],
        "confirmations": confirmation_results,
    }


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------


def load_manifest(path: Path) -> dict[str, Any]:
    if not path.is_file():
        raise AnalysisError(f"manifest not found: {path}")
    try:
        data = json.loads(path.read_text(encoding="utf-8-sig"))
    except Exception as exc:  # noqa: BLE001
        raise AnalysisError(f"invalid JSON in {path}: {exc}") from None
    if not isinstance(data, dict):
        raise AnalysisError(f"manifest must be a JSON object: {path}")
    if data.get("schema") != MANIFEST_SCHEMA:
        raise AnalysisError(f"unsupported manifest schema {data.get('schema')!r} in {path} (expected {MANIFEST_SCHEMA!r})")
    return data


def parse_comparison(text: str) -> tuple[str, str]:
    if ":" not in text:
        raise AnalysisError(f"--compare must look like BASELINE:CANDIDATE, got {text!r}")
    base, cand = [part.strip().upper() for part in text.split(":", 1)]
    if not base or not cand or base == cand:
        raise AnalysisError(f"--compare needs two distinct variants, got {text!r}")
    for variant in (base, cand):
        if variant not in ("A", "B", "C", "D"):
            raise AnalysisError(f"unknown variant {variant!r} in --compare")
    return base, cand


def build_parser() -> argparse.ArgumentParser:
    epilog = """\
exit codes: 0 KEEP, 1 REVERT, 2 INVESTIGATE, 3 usage/data error.

policy summary:
  REVERT      correctness FAIL (either side or confirmation), or any metric has
              a paired CI upper bound below -regression-threshold.
  KEEP        correctness PASS both sides, >= --min-pairs valid matched pairs,
              raw-data and setup checks pass, schedule/order balanced, primary
              avg_fps point AND paired CI lower bound > +keep-threshold, no
              metric point-regresses beyond -regression-threshold, AND at least
              one independent --confirmation matrix with the same scenario/setup
              confirms positive effect (CI lower > 0).
  INVESTIGATE everything else (insufficient pairs, wide CI, missing
              confirmation, mismatches, raw check failures, drift imbalance).

multiple scenarios: each primary manifest is analyzed separately and never
pooled; alpha is Bonferroni-adjusted by (primary manifests * comparisons).

examples:
  python tools/paired_analysis.py reports/local/ab_matrices/<id>/manifest.json --compare A:C --correctness-json correctness.json
  python tools/paired_analysis.py primary/manifest.json --confirmation confirm/manifest.json --baseline A --candidate C --candidate-correctness PASS --baseline-correctness PASS
"""
    parser = _ArgumentParser(
        prog="paired_analysis.py",
        description="Paired run-level analysis and KEEP/REVERT/INVESTIGATE decision for ArcGL headless A/B matrix manifests.",
        epilog=epilog,
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument("manifests", nargs="+", metavar="MANIFEST", help="primary matrix manifest.json file(s); multiple manifests are separate scenarios and never pooled")
    parser.add_argument("--confirmation", action="append", default=[], metavar="MANIFEST", help="independent confirmation matrix manifest.json (repeatable; required for KEEP; matched by scenario/setup)")
    parser.add_argument("--compare", action="append", default=None, metavar="BASE:CAND", help="variant comparison, e.g. A:C (repeatable; default A:C)")
    parser.add_argument("--baseline", default=None, help="baseline variant when --compare is not given (default A)")
    parser.add_argument("--candidate", default=None, help="candidate variant when --compare is not given (default C)")
    parser.add_argument("--correctness-json", default=None, metavar="PATH", help="JSON object mapping variant -> PASS/FAIL (or {status: ...}); embedded manifest.correctness also read")
    parser.add_argument("--baseline-correctness", choices=("PASS", "FAIL", "NOT_REPORTED"), default=None, help="override baseline correctness status")
    parser.add_argument("--candidate-correctness", choices=("PASS", "FAIL", "NOT_REPORTED"), default=None, help="override candidate correctness status")
    parser.add_argument("--keep-threshold", type=float, default=DEFAULT_KEEP_PCT, metavar="PCT", help=f"primary avg_fps KEEP threshold in percent (default {DEFAULT_KEEP_PCT:g})")
    parser.add_argument("--regression-threshold", type=float, default=DEFAULT_REGRESSION_PCT, metavar="PCT", help=f"supported regression threshold in percent (default {DEFAULT_REGRESSION_PCT:g})")
    parser.add_argument("--alpha", type=float, default=DEFAULT_ALPHA, metavar="A", help=f"family-wise alpha before Bonferroni adjustment (default {DEFAULT_ALPHA:g})")
    parser.add_argument("--min-pairs", type=int, default=DEFAULT_MIN_PAIRS, metavar="N", help=f"minimum valid matched pairs per comparison (default {DEFAULT_MIN_PAIRS})")
    parser.add_argument("--bootstrap-resamples", type=int, default=DEFAULT_BOOTSTRAP_RESAMPLES, metavar="N", help=f"paired bootstrap resamples (default {DEFAULT_BOOTSTRAP_RESAMPLES})")
    parser.add_argument("--bootstrap-seed", type=int, default=DEFAULT_BOOTSTRAP_SEED, metavar="N", help=f"paired bootstrap RNG seed (default {DEFAULT_BOOTSTRAP_SEED})")
    parser.add_argument("--drift-warn-pct", type=float, default=DEFAULT_DRIFT_WARN_PCT, metavar="PCT", help=f"descriptive drift warning threshold for predicted change over sequence (default {DEFAULT_DRIFT_WARN_PCT:g}%%)")
    parser.add_argument("--output-json", default=None, metavar="PATH", help="write full analysis JSON to PATH")
    parser.add_argument("--format", choices=("both", "summary", "json"), default="both", help="stdout format (default: both = summary then JSON)")
    return parser


def _fmt(value: Any, digits: int = 2, signed: bool = False) -> str:
    if value is None or not is_number(value):
        return "n/a"
    return f"{float(value):+.{digits}f}" if signed else f"{float(value):.{digits}f}"


def format_summary(result: Mapping[str, Any]) -> str:
    lines: list[str] = []
    thresholds = result["thresholds"]
    lines.append("ArcGL paired A/B analysis")
    lines.append(
        f"Thresholds: keep > +{thresholds['keep_threshold_pct']:.2f}% (point AND CI lower), "
        f"regression < -{thresholds['regression_threshold_pct']:.2f}% (CI confirmed), "
        f"min_pairs={thresholds['min_pairs']}, alpha={thresholds['alpha']:g}, "
        f"hypotheses={thresholds['hypotheses']}, alpha_adjusted={thresholds['alpha_adjusted']:.4g}, "
        f"CI level={thresholds['ci_level'] * 100:.2f}%, bootstrap={thresholds['bootstrap_resamples']} resamples"
    )
    lines.append(
        f"Primary manifests: {len(result['inputs']['primary'])}; confirmations: {len(result['inputs']['confirmation'])}; "
        f"policy: runs are observations; frames are not independent experiments; multiple scenarios are never pooled."
    )
    for analysis in result["analyses"]:
        lines.append("")
        lines.append(
            f"Scenario: {analysis.get('scenario')} ({analysis.get('manifest')}) "
            f"[{analysis['baseline_variant']} vs {analysis['candidate_variant']}]"
        )
        lines.append(
            f"  correctness: baseline={analysis['correctness']['baseline']} candidate={analysis['correctness']['candidate']} "
            f"-> {analysis['correctness']['status']}; pairs={analysis['n_pairs']} (incomplete={len(analysis['incomplete_pairs'])})"
        )
        lines.append(
            f"  schedule balanced={analysis['schedule_balance']['balanced']}; "
            f"order balanced={analysis['drift'].get('order_balanced')}; "
            f"drift={_fmt(analysis['drift'].get('predicted_change_pct_over_sequence'), 2, True)}% "
            f"over sequence (warning={analysis['drift'].get('drift_warning')})"
        )
        header = f"  {'Metric':22} {'n':>3} {'Improve%':>10} {'CI low':>9} {'CI high':>9} {'Boot low':>9} {'Boot high':>9}  Status"
        lines.append(header)
        lines.append("  " + "-" * (len(header) - 2))
        for key, item in analysis["metrics"].items():
            boot = item.get("bootstrap") or {}
            lines.append(
                f"  {key:22} {item.get('n_pairs', 0):>3} {_fmt(item.get('improvement_pct'), 2, True):>10} "
                f"{_fmt(item.get('improvement_pct_ci_low'), 2, True):>9} {_fmt(item.get('improvement_pct_ci_high'), 2, True):>9} "
                f"{_fmt(boot.get('improvement_pct_ci_low'), 2, True):>9} {_fmt(boot.get('improvement_pct_ci_high'), 2, True):>9}  {item.get('status')}"
            )
        lines.append(f"  Decision: {analysis['decision']}")
        for reason in analysis["reasons"]:
            lines.append(f"    - {reason}")
        for warning in analysis["warnings"]:
            lines.append(f"    warning: {warning}")
        if analysis["setup_mismatches"]:
            lines.append(
                "  Setup mismatches: " + ", ".join(m.get("attribute", "?") for m in analysis["setup_mismatches"])
            )
        if analysis["exclusions"].get("by_reason"):
            lines.append(f"  Exclusions/not-run: {analysis['exclusions']['by_reason']}")
        for conf in analysis.get("confirmations", []):
            lines.append(
                f"  Confirmation {conf.get('matrix_id')}: {conf.get('outcome')} "
                f"(n={conf.get('n_pairs')}, improvement={_fmt(conf.get('primary_metric', {}).get('improvement_pct'), 2, True)}%, "
                f"CI low={_fmt(conf.get('primary_metric', {}).get('improvement_pct_ci_low'), 2, True)}%)"
            )
            for reason in conf.get("reasons") or []:
                lines.append(f"    - {reason}")
    lines.append("")
    lines.append(f"OVERALL DECISION: {result['decisions']['overall']}")
    for reason in result["decisions"]["reasons"]:
        lines.append(f"  - {reason}")
    return "\n".join(lines)


def main(argv: Sequence[str] | None = None) -> int:
    parser = build_parser()
    try:
        args = parser.parse_args(argv)
    except SystemExit as exc:
        return int(exc.code) if isinstance(exc.code, int) else EXIT_ERROR
    try:
        if args.keep_threshold < 0 or not math.isfinite(args.keep_threshold):
            raise AnalysisError("--keep-threshold must be a finite number >= 0")
        if args.regression_threshold < 0 or not math.isfinite(args.regression_threshold):
            raise AnalysisError("--regression-threshold must be a finite number >= 0")
        if not (0 < args.alpha < 1) or not math.isfinite(args.alpha):
            raise AnalysisError("--alpha must be in (0, 1)")
        if args.min_pairs < 2:
            raise AnalysisError("--min-pairs must be >= 2")
        if args.bootstrap_resamples < 1:
            raise AnalysisError("--bootstrap-resamples must be >= 1")
        if args.drift_warn_pct < 0 or not math.isfinite(args.drift_warn_pct):
            raise AnalysisError("--drift-warn-pct must be a finite number >= 0")

        if args.compare:
            comparisons = [parse_comparison(text) for text in args.compare]
        else:
            baseline = (args.baseline or "A").strip().upper()
            candidate = (args.candidate or "C").strip().upper()
            comparisons = [parse_comparison(f"{baseline}:{candidate}")]

        primary_paths = [Path(p) for p in args.manifests]
        confirmation_paths = [Path(p) for p in args.confirmation]
        primary_manifests = [load_manifest(p) for p in primary_paths]
        confirmation_manifests = [load_manifest(p) for p in confirmation_paths]
        primary_datasets = [
            prepare_dataset(path, manifest) for path, manifest in zip(primary_paths, primary_manifests)
        ]
        confirmation_datasets = [
            prepare_dataset(path, manifest) for path, manifest in zip(confirmation_paths, confirmation_manifests)
        ]
        hypotheses = len(primary_datasets) * len(comparisons)
        alpha_adjusted = args.alpha / hypotheses
        thresholds = {
            "alpha": args.alpha,
            "alpha_adjusted": alpha_adjusted,
            "hypotheses": hypotheses,
            "ci_level": 1.0 - alpha_adjusted,
            "keep_threshold_pct": args.keep_threshold,
            "regression_threshold_pct": args.regression_threshold,
            "min_pairs": args.min_pairs,
            "bootstrap_resamples": args.bootstrap_resamples,
            "bootstrap_seed": args.bootstrap_seed,
            "drift_warn_pct": args.drift_warn_pct,
            "require_confirmation": True,
            "ci_method": "paired_t_two_sided_log_scale",
            "multiple_comparison_correction": "bonferroni_over_primary_manifests_x_comparisons",
        }
        analyses: list[dict[str, Any]] = []
        for manifest_index, dataset in enumerate(primary_datasets):
            manifest = dataset["manifest"]
            config = manifest.get("config") or {}
            variants = list(config.get("variants") or [])
            correctness_map = load_correctness_map(args, manifest, variants)
            for baseline, candidate in comparisons:
                analysis = analyze_dataset_comparison(
                    dataset,
                    baseline=baseline,
                    candidate=candidate,
                    manifest_index=manifest_index,
                    correctness_map=correctness_map,
                    args=args,
                    thresholds=thresholds,
                    confirmation_datasets=confirmation_datasets,
                )
                analyses.append(analysis)
        revert_analyses = [a for a in analyses if a["decision"] == "REVERT"]
        keep_analyses = [a for a in analyses if a["decision"] == "KEEP"]
        if revert_analyses:
            overall = "REVERT"
            overall_reasons = [
                f"{a['scenario']} [{a['baseline_variant']}:{a['candidate_variant']}]: " + "; ".join(a["reasons"])
                for a in revert_analyses
            ]
        elif len(keep_analyses) == len(analyses):
            overall = "KEEP"
            overall_reasons = [
                f"all {len(analyses)} scenario/comparison hypotheses passed predeclared KEEP criteria including confirmation"
            ]
        else:
            overall = "INVESTIGATE"
            overall_reasons = [
                f"{a['scenario']} [{a['baseline_variant']}:{a['candidate_variant']}]: " + "; ".join(a["reasons"])
                for a in analyses
                if a["decision"] != "KEEP"
            ]
        result = {
            "schema": SCHEMA_ANALYSIS,
            "generated_at_utc": dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
            "tool": {"name": TOOL_NAME, "version": TOOL_VERSION},
            "inputs": {
                "primary": [str(p) for p in primary_paths],
                "confirmation": [str(p) for p in confirmation_paths],
                "comparisons": [f"{b}:{c}" for b, c in comparisons],
            },
            "thresholds": thresholds,
            "multiple_scenarios": {
                "primary_datasets": len(primary_datasets),
                "comparisons_per_dataset": len(comparisons),
                "hypotheses": hypotheses,
                "correction": "bonferroni",
                "alpha": args.alpha,
                "alpha_adjusted": alpha_adjusted,
                "pooled": False,
                "note": "Each primary manifest/scenario is analyzed separately; no pooling across scenarios or matrices.",
            },
            "decisions": {"overall": overall, "reasons": overall_reasons, "hypotheses": [a["decision"] for a in analyses]},
            "analyses": analyses,
            "warnings": [],
        }
    except AnalysisError as exc:
        print(f"{TOOL_NAME}: error: {exc}", file=sys.stderr)
        return EXIT_ERROR
    except OSError as exc:
        print(f"{TOOL_NAME}: error: {exc}", file=sys.stderr)
        return EXIT_ERROR

    summary = format_summary(result)
    json_text = json.dumps(result, indent=2, ensure_ascii=False, allow_nan=False)
    try:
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
    except OSError as exc:
        print(f"{TOOL_NAME}: error: {exc}", file=sys.stderr)
        return EXIT_ERROR
    overall = result["decisions"]["overall"]
    return {"KEEP": EXIT_KEEP, "REVERT": EXIT_REVERT, "INVESTIGATE": EXIT_INVESTIGATE}[overall]


if __name__ == "__main__":
    raise SystemExit(main())
