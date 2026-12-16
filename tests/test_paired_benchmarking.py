#!/usr/bin/env python3
"""Synthetic fixture tests for tools/run_ab_matrix.py and tools/paired_analysis.py.

Standard library only; no Minecraft/Prism launch and no GPU usage. Fixtures
write realistic manifest/raw-result documents into temporary directories and
exercise schedule balance, lab config switching/restore, exclusions, drift,
paired confidence intervals, attribute mismatch, raw-data checks, confirmation
and insufficient-pairs handling.
"""
from __future__ import annotations

import contextlib
import hashlib
import io
import json
import math
import os
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"
sys.path.insert(0, str(TOOLS))
import paired_analysis as pa  # noqa: E402
import run_ab_matrix as ram  # noqa: E402

DEFAULT_CAMERA = dict(ram.DEFAULT_CAMERA)
MODS = [
    {"id": "arcgl-diagnostics", "name": "ArcGL Diagnostics", "version": "0.1.0"},
    {"id": "fabric-api", "name": "Fabric API", "version": "0.161.0+26.2"},
    {"id": "fabricloader", "name": "Fabric Loader", "version": "0.19.5"},
    {"id": "iris", "name": "Iris", "version": "1.11.2"},
    {"id": "minecraft", "name": "Minecraft", "version": "26.2"},
    {"id": "sodium", "name": "Sodium", "version": "0.9.1"},
    {"id": "voxy", "name": "Voxy", "version": "0.2.19-beta"},
]
SETTINGS = {
    "render_distance_chunks": 8,
    "effective_render_distance_chunks": 8,
    "simulation_distance_chunks": 8,
    "framerate_limit": 260,
    "vsync": False,
    "fullscreen_option": False,
    "gui_scale": 2,
    "fov": 92,
}
WINDOW = {
    "width": 1280,
    "height": 720,
    "screen_width": 854,
    "screen_height": 480,
    "fullscreen": False,
    "refresh_rate_hz": 60,
    "glfw_visible": False,
    "glfw_focused": False,
    "glfw_iconified": False,
    "glfw_visible_attrib": "GLFW_FALSE",
    "glfw_focused_attrib": "GLFW_FALSE",
    "glfw_iconified_attrib": "GLFW_FALSE",
    "glfw_monitor": 0,
}
HARDWARE_BASE = {
    "gl_vendor": "Intel",
    "gl_renderer": "Intel(R) Arc(TM) B580 Graphics",
    "gl_version": "3.3.0 - Build 32.0.101.8991",
    "extension_count": 245,
}


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def make_schedule_override(variants: tuple[str, ...], blocks: int = 1, perm: tuple[str, ...] | None = None) -> dict:
    perm = tuple(perm or variants)
    launches = []
    idx = 0
    for block in range(1, blocks + 1):
        for half, seq in (("first", perm), ("second", tuple(reversed(perm)))):
            for pos, variant in enumerate(seq):
                idx += 1
                launches.append(
                    {"launch_index": idx, "block": block, "half": half, "position_in_half": pos, "variant": variant, "status": "pending"}
                )
    return {"schema": "arcgl.ab.schedule.v1", "seed": 1, "blocks": blocks, "variants": list(variants), "launches": launches}


def summary_from_raw(raw: dict, variant_applied: dict, definition: dict) -> dict:
    run = raw["runs"][0]
    res = run["result"]
    metrics = pa.extract_metrics(res)
    frame_time = res.get("frame_time_ms") or {}
    render_cpu = res.get("render_cpu_ms") or {}
    gpu = res.get("gpu_time_ms") or {}
    voxy = res.get("voxy") or {}
    geometry = voxy.get("geometry") or {}
    mods = raw["hardware"]["mods"]
    iris_pack = (raw.get("rendering_before") or {}).get("iris_shader_pack")
    iris = pa.classify_iris(mods, iris_pack)
    return {
        "metrics": metrics,
        "frame_time_ms": dict(frame_time),
        "render_cpu_ms": dict(render_cpu),
        "gpu_time_ms": dict(gpu),
        "frames": res.get("frames"),
        "frames_dropped_buffer_full": res.get("frames_dropped_buffer_full"),
        "measured_elapsed_ms": res.get("measured_elapsed_ms"),
        "ended_naturally": res.get("ended_naturally"),
        "scenario": res.get("scenario"),
        "warmup_ms": res.get("warmup_ms"),
        "requested_duration_ms": res.get("requested_duration_ms"),
        "options": res.get("options"),
        "camera_start": res.get("camera_start"),
        "camera_end": res.get("camera_end"),
        "lod_toggles": res.get("lod_toggles"),
        "voxy": {
            "mod_loaded": voxy.get("mod_loaded"),
            "mod_version": voxy.get("mod_version"),
            "render_system_present": voxy.get("render_system_present"),
            "render_properties": voxy.get("render_properties"),
            "pipeline_class": voxy.get("pipeline_class"),
            "section_renderer_class": voxy.get("section_renderer_class"),
            "geometry_section_count": geometry.get("section_count"),
            "active_lod_distance_sections": voxy.get("active_lod_distance_sections"),
            "config": voxy.get("config"),
        },
        "settings": dict(raw["settings"]),
        "window": dict(raw["window"]),
        "iris": iris,
        "hardware": {
            "gl_vendor": raw["hardware"]["gl_vendor"],
            "gl_renderer": raw["hardware"]["gl_renderer"],
            "gl_version": raw["hardware"]["gl_version"],
            "mods_digest": pa.mods_digest(mods),
            "mod_versions": pa.mod_versions(mods),
        },
    }


def build_raw_result(
    *,
    launch: dict,
    variant: str,
    settings: dict,
    window: dict,
    mods: list[dict],
    camera: dict,
    duration_ms: int,
    warmup_ms: int,
    scenario: str,
    options: dict,
    metrics: dict,
    iris_shader_pack: str = "(off)",
    world: str = "New World",
) -> dict:
    avg = float(metrics["avg_fps"])
    frames = max(1, int(round(avg * duration_ms / 1000.0)))
    frame_avg = 1000.0 / avg
    cam_snapshot = {
        "available": True,
        "x": camera["x"],
        "y": camera["y"],
        "z": camera["z"],
        "eye_y": camera["y"] + 1.62,
        "yaw": ram.normalize_yaw_deg(camera["yaw"]),
        "pitch": camera["pitch"],
        "eye_x": camera["x"],
        "eye_y_exact": camera["y"] + 1.62,
        "eye_z": camera["z"],
    }
    result = {
        "schema": "arcgl.benchmark.result.v1",
        "benchmark_id": f"bench_{launch['launch_index']:016x}",
        "scenario": scenario,
        "warmup_ms": warmup_ms,
        "requested_duration_ms": duration_ms,
        "measured_elapsed_ms": warmup_ms + duration_ms,
        "frames": frames,
        "frames_dropped_buffer_full": 0,
        "ended_naturally": True,
        "avg_fps": avg,
        "median_fps": float(metrics.get("median_fps", avg * 1.01)),
        "low_1pct_fps": float(metrics.get("low_1pct_fps", avg * 0.72)),
        "low_0_1pct_fps": float(metrics.get("low_0_1pct_fps", avg * 0.66)),
        "frame_time_ms": {
            "avg": float(metrics.get("frame_time_avg_ms", frame_avg)),
            "median": frame_avg * 0.99,
            "p95": frame_avg * 1.2,
            "p99": float(metrics.get("frame_time_p99_ms", frame_avg * 1.3)),
            "p999": frame_avg * 1.6,
            "min": frame_avg * 0.8,
            "max": frame_avg * 2.0,
        },
        "render_cpu_ms": {
            "avg": float(metrics.get("render_cpu_avg_ms", frame_avg * 0.95)),
            "median": frame_avg * 0.94,
            "p95": frame_avg * 1.1,
            "p99": frame_avg * 1.2,
            "p999": frame_avg * 1.3,
            "min": frame_avg * 0.7,
            "max": frame_avg * 1.5,
        },
        "gpu_time_ms": {
            "available": True,
            "samples": max(1, frames - 1),
            "avg_ms": float(metrics.get("gpu_avg_ms", frame_avg * 0.87)),
            "p50_ms": frame_avg * 0.86,
            "p95_ms": frame_avg * 1.05,
            "p99_ms": frame_avg * 1.15,
            "method": "asynchronous GL_TIME_ELAPSED query pool around Minecraft.renderFrame; no glFinish",
        },
        "camera_start": cam_snapshot,
        "camera_end": cam_snapshot,
        "options": options,
        "lod_toggles": 0,
        "voxy": {
            "mod_loaded": True,
            "mod_version": "0.2.19-beta",
            "render_system_present": True,
            "render_properties": "RenderProperties[isZero2One=true, isReverseZ=true]",
            "pipeline_class": "me.cortex.voxy.client.core.NormalRenderPipeline",
            "section_renderer_class": "me.cortex.voxy.client.core.rendering.section.backend.mdic.MDICSectionRenderer",
            "geometry": {"section_count": 5419, "max_section_count": 1048576},
            "active_lod_distance_sections": 9,
            "config": {"enabled": True, "enable_rendering": True, "section_render_distance": 12.25},
        },
    }
    return {
        "schema": "arcgl.benchmark.run.v1",
        "run_id": f"fixture-{launch['launch_index']:02d}-{variant}",
        "tag": f"fixture_l{launch['launch_index']:02d}_{variant}",
        "created_at_utc": "2026-12-15T20:00:00Z",
        "git": {"commit": "abc1234567890abcdef1234567890abcdef12345", "branch": "test", "dirty": False},
        "runner": {"script": "tools/run_benchmark.py", "version": "1", "launch": True, "attach": False},
        "instance": {"name": "ArcGL Lab", "world": world},
        "session": {"session_id": f"ses_{launch['launch_index']:024x}", "port": 8765, "pid": 12345, "mod_version": "0.1.0"},
        "hardware": {
            **HARDWARE_BASE,
            "gl_version": HARDWARE_BASE["gl_version"],
            "mods": mods,
        },
        "window": window,
        "settings": settings,
        "rendering_before": {"iris_shader_pack": iris_shader_pack, "backend_description": "LWJGL version 3.4.1-snapshot"},
        "status_before": None,
        "runs": [
            {
                "index": 1,
                "benchmark_id": f"bench_{launch['launch_index']:016x}",
                "scenario": scenario,
                "warmup_ms": warmup_ms,
                "duration_ms": duration_ms,
                "options": options,
                "job": {"schema": "arcgl.benchmark.job.v1", "state": "completed"},
                "result": result,
                "metrics_after": {
                    "frame_stats": {"samples": frames},
                    "loaded_chunks": 329,
                    "gpu_timer_queries": {"available": True},
                },
                "capture": None,
                "presentmon": {"requested": False},
                "errors_snapshot": {"count": 0, "entries": []},
            }
        ],
        "captures": [],
        "errors": [],
    }


def build_matrix_fixture(
    root: Path,
    *,
    matrix_id: str = "matrix_primary",
    scenario: str = "static_terrain",
    options: dict | None = None,
    world: str = "New World",
    camera: dict | None = None,
    variants: tuple[str, ...] = ("A", "C"),
    blocks: int = 3,
    seed: int = 42,
    warmup_ms: int = 5000,
    duration_ms: int = 40000,
    base_fps: float = 130.0,
    ratio_by_variant: dict | None = None,
    pair_noise_log: float = 0.0,
    noise_seed: int = 7,
    per_launch_log_fn=None,
    metrics_override_fn=None,
    exclude: dict | None = None,
    correctness: dict | None = None,
    git_commit: str = "abc1234567890abcdef1234567890abcdef12345",
    schedule_override: dict | None = None,
    mutate_raw=None,
    mutate_attempt=None,
    iris_shader_pack: str = "(off)",
    mods: list[dict] | None = None,
    settings: dict | None = None,
    window: dict | None = None,
) -> Path:
    """Create a synthetic matrix manifest + raw result files under root; return manifest path."""
    root.mkdir(parents=True, exist_ok=True)
    camera = dict(camera or DEFAULT_CAMERA)
    options = dict(options or {})
    settings = json.loads(json.dumps(settings or SETTINGS))
    window = json.loads(json.dumps(window or WINDOW))
    mods = json.loads(json.dumps(mods if mods is not None else MODS))
    ratio_by_variant = dict(ratio_by_variant or {})
    ratios = {v: float(ratio_by_variant.get(v, 1.05 if v != variants[0] else 1.0)) for v in variants}
    dll_path = root / "fake_build" / "arcgl_gl.dll"
    d_flag = {"alias": "state_cache", "key": "state_cache", "value": "1", "description": "fixture"} if "D" in variants else None
    definitions = ram.build_variant_definitions(variants, dll_path, d_flag=d_flag, c_workaround="auto")
    schedule = schedule_override or ram.build_schedule_document(seed, variants, blocks)
    launches = schedule["launches"]
    for launch in launches:
        launch["variant"] = str(launch.get("variant"))
    # Reset status fields for clean fixture schedule documents.
    for launch in launches:
        launch["status"] = "pending"

    rng = __import__("random").Random(noise_seed)
    pair_noise: dict[tuple[int, str], float] = {}
    attempts = []
    raw_root = root / "raw" / matrix_id
    for launch in launches:
        idx = launch["launch_index"]
        variant = launch["variant"]
        key = (launch.get("block", 1), launch.get("half", "first"))
        if pair_noise_log:
            if key not in pair_noise:
                pair_noise[key] = rng.gauss(0.0, pair_noise_log)
            # Matched-pair noise is applied to the non-baseline variant so the
            # run-level paired log ratio carries that noise (it does not cancel).
            noise = 0.0 if variant == variants[0] else pair_noise[key]
        else:
            noise = 0.0
        avg = base_fps * ratios.get(variant, 1.0) * math.exp(noise)
        if per_launch_log_fn is not None:
            avg *= math.exp(float(per_launch_log_fn(launch)))
        metrics = {
            "avg_fps": avg,
            "median_fps": avg * 1.01,
            "low_1pct_fps": avg * 0.72,
            "low_0_1pct_fps": avg * 0.66,
            "frame_time_avg_ms": 1000.0 / avg,
            "frame_time_p99_ms": 1000.0 / avg * 1.3,
            "gpu_avg_ms": 1000.0 / avg * 0.87,
            "render_cpu_avg_ms": 1000.0 / avg * 0.95,
        }
        if metrics_override_fn is not None:
            override = metrics_override_fn(launch) or {}
            metrics.update({k: float(v) for k, v in override.items()})
        attempt = {
            "launch_index": idx,
            "attempt": 1,
            "block": launch.get("block"),
            "half": launch.get("half"),
            "position_in_half": launch.get("position_in_half"),
            "variant": variant,
            "valid": True,
            "status": "valid",
            "exclusion_reasons": [],
            "warnings": [],
            "variant_applied": {
                "variant": variant,
                "libname_present": bool(definitions[variant]["libname_present"]),
                "arcgl_cfg": definitions[variant]["arcgl_cfg"],
            },
        }
        excluded_spec = (exclude or {}).get(idx)
        if excluded_spec is not None:
            if isinstance(excluded_spec, str):
                reasons = [excluded_spec]
                status = "failed" if excluded_spec.startswith("runner_") or excluded_spec == "runner_timeout" else "excluded"
            else:
                reasons = list(excluded_spec.get("reasons") or ["excluded"])
                status = excluded_spec.get("status", "excluded")
            attempt.update({"valid": False, "status": status, "exclusion_reasons": reasons, "raw_result": None, "result_summary": None})
            attempts.append(attempt)
            continue
        raw = build_raw_result(
            launch=launch,
            variant=variant,
            settings=settings,
            window=window,
            mods=mods,
            camera=camera,
            duration_ms=duration_ms,
            warmup_ms=warmup_ms,
            scenario=scenario,
            options=options,
            metrics=metrics,
            iris_shader_pack=iris_shader_pack,
            world=world,
        )
        if mutate_raw is not None:
            mutate_raw(raw, launch, variant)
        summary = summary_from_raw(raw, attempt["variant_applied"], definitions[variant])
        raw_path = raw_root / f"r{idx:02d}" / "result.json"
        raw_path.parent.mkdir(parents=True, exist_ok=True)
        raw_bytes = (json.dumps(raw, indent=2) + "\n").encode("utf-8")
        raw_path.write_bytes(raw_bytes)
        attempt["raw_result"] = {
            "path": raw_path.relative_to(root).as_posix(),
            "sha256": sha256_bytes(raw_bytes),
            "bytes": len(raw_bytes),
            "schema": raw.get("schema"),
        }
        attempt["result_summary"] = summary
        if mutate_attempt is not None:
            mutate_attempt(attempt, launch, raw, raw_path)
        attempts.append(attempt)

    manifest = {
        "schema": "arcgl.ab.matrix.v1",
        "matrix_id": matrix_id,
        "tool": {"name": "run_ab_matrix.py", "version": "1.0.0"},
        "created_at_utc": "2026-12-15T20:00:00Z",
        "updated_at_utc": "2026-12-15T20:10:00Z",
        "status": "completed",
        "dry_run": False,
        "git": {"commit": git_commit, "branch": "test", "dirty": False},
        "config": {
            "tag": matrix_id,
            "seed": schedule.get("seed", seed),
            "blocks": schedule.get("blocks", blocks),
            "variants": list(variants),
            "c_workaround": "auto",
            "d_flag": d_flag,
            "scenario": scenario,
            "options": options,
            "world": world,
            "world_state": None,
            "camera": camera,
            "warmup_ms": warmup_ms,
            "duration_ms": duration_ms,
            "settle_seconds": 20.0,
            "expected": {
                "renderer": "Intel(R) Arc(TM) B580 Graphics",
                "vendor": "Intel",
                "driver": None,
                "resolution": [1280, 720],
                "settings": ram.DEFAULT_EXPECTED_SETTINGS,
                "iris_state": None,
            },
        },
        "variants": {v: definitions[v] for v in variants},
        "schedule": {
            "schema": "arcgl.ab.schedule.v1",
            "seed": schedule.get("seed", seed),
            "blocks": schedule.get("blocks", blocks),
            "variants": list(variants),
            "total_launches": len(launches),
            "launches": launches,
        },
        "attempts": attempts,
    }
    if correctness is not None:
        manifest["correctness"] = correctness
    manifest_path = root / "manifest.json"
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    return manifest_path


def run_analysis_cli(argv: list[str]) -> tuple[int, dict | None, str, str]:
    out, err = io.StringIO(), io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        code = pa.main(argv)
    stdout = out.getvalue()
    parsed = None
    if "--format" in argv:
        fmt = argv[argv.index("--format") + 1]
        if fmt == "json":
            try:
                parsed = json.loads(stdout)
            except Exception:
                parsed = None
    elif stdout.strip().startswith("{"):
        try:
            parsed = json.loads(stdout)
        except Exception:
            parsed = None
    return code, parsed, stdout, err.getvalue()


def analyze_args(manifest: Path, *extra: str) -> list[str]:
    return [str(manifest), "--format", "json", "--bootstrap-resamples", "300", *extra]


class ScheduleAndConfigTests(unittest.TestCase):
    def test_t_critical_values(self):
        cases = [(1, 0.05, 12.7062), (4, 0.05, 2.7764), (5, 0.05, 2.5706), (9, 0.05, 2.2622), (30, 0.05, 2.0423), (4, 0.025, 3.4954)]
        for df, alpha, expected in cases:
            self.assertAlmostEqual(pa.t_critical_two_sided(alpha, df), expected, places=3)

    def test_build_schedule_balanced_and_reproducible(self):
        schedule1 = ram.build_schedule(123, ["A", "C"], 4)
        schedule2 = ram.build_schedule(123, ["A", "C"], 4)
        self.assertEqual(schedule1, schedule2)
        self.assertEqual(len(schedule1), 16)
        doc = ram.build_schedule_document(123, ["A", "C"], 4)
        self.assertEqual(doc["schema"], "arcgl.ab.schedule.v1")
        self.assertEqual(doc["seed"], 123)
        self.assertEqual(len(doc["launches"]), 16)
        for block in range(1, 5):
            first = [l["variant"] for l in schedule1 if l["block"] == block and l["half"] == "first"]
            second = [l["variant"] for l in schedule1 if l["block"] == block and l["half"] == "second"]
            self.assertEqual(sorted(first), ["A", "C"])
            self.assertEqual(second, list(reversed(first)))
            pattern = "".join(first + second)
            self.assertIn(pattern, ("ACCA", "CAAC"))
        for variant in ("A", "C"):
            self.assertEqual(sum(1 for l in schedule1 if l["variant"] == variant), 8)
        patterns = set()
        for seed in range(1, 15):
            s = ram.build_schedule(seed, ["A", "C"], 1)
            patterns.add("".join(l["variant"] for l in s))
        self.assertGreater(len(patterns), 1)
        # Three-variant mirrored blocks.
        schedule3 = ram.build_schedule(9, ["A", "B", "C"], 2)
        self.assertEqual(len(schedule3), 12)
        for block in (1, 2):
            first = [l["variant"] for l in schedule3 if l["block"] == block and l["half"] == "first"]
            second = [l["variant"] for l in schedule3 if l["block"] == block and l["half"] == "second"]
            self.assertEqual(sorted(first), ["A", "B", "C"])
            self.assertEqual(second, list(reversed(first)))

    def test_verify_schedule_detects_malformed(self):
        manifest = {"config": {"variants": ["A", "C"], "blocks": 1}, "schedule": {"launches": make_schedule_override(("A", "C"), perm=("A", "C"))["launches"]}}
        self.assertTrue(pa.verify_schedule(manifest)["balanced"])
        bad = make_schedule_override(("A", "C"))
        # Swap second-half order so it is no longer the reverse mirror.
        bad["launches"][3]["variant"] = "C"
        bad["launches"][2]["variant"] = "A"
        manifest_bad = {"config": {"variants": ["A", "C"], "blocks": 1}, "schedule": {"launches": bad["launches"]}}
        check = pa.verify_schedule(manifest_bad)
        self.assertFalse(check["balanced"])
        self.assertTrue(any("not_mirror" in issue for issue in check["issues"]))

    def test_arcgl_cfg_variants_complete_and_single_d_flag(self):
        self.assertIsNone(ram.build_arcgl_cfg("A"))
        cfg_b = ram.build_arcgl_cfg("B")
        self.assertEqual(set(cfg_b.keys()), set(ram.CFG_KEYS))
        self.assertEqual(cfg_b["safe_mode"], "1")
        self.assertEqual(cfg_b["framebuffer_clear_workaround"], "off")
        for key in ram.EXPERIMENTAL_FLAG_KEYS:
            self.assertEqual(cfg_b[key], "0")
        cfg_c = ram.build_arcgl_cfg("C")
        self.assertEqual(cfg_c["safe_mode"], "0")
        self.assertEqual(cfg_c["framebuffer_clear_workaround"], "auto")
        for key in ram.EXPERIMENTAL_FLAG_KEYS:
            self.assertEqual(cfg_c[key], "0")
        cfg_c_on = ram.build_arcgl_cfg("C", c_workaround="on")
        self.assertEqual(cfg_c_on["framebuffer_clear_workaround"], "on")
        for flag in ("state_cache", "indirect_draw_workaround", "shader_cache", "experimental"):
            chosen = ram.resolve_d_flag(flag, None)
            cfg_d = ram.build_arcgl_cfg("D", d_flag=chosen)
            self.assertEqual(set(cfg_d.keys()), set(ram.CFG_KEYS))
            diff = [k for k in ram.CFG_KEYS if cfg_d[k] != cfg_c[k]]
            self.assertEqual(diff, [flag])
            self.assertEqual(cfg_d[flag], "1")
        # d-flag map file with custom alias.
        with tempfile.TemporaryDirectory() as td:
            mapping = Path(td) / "map.json"
            mapping.write_text(json.dumps({"fast_cache": {"key": "shader_cache", "value": "1"}}), encoding="utf-8")
            resolved = ram.resolve_d_flag("fast_cache", str(mapping))
            self.assertEqual(resolved["key"], "shader_cache")
            with self.assertRaises(ram.UsageError):
                ram.resolve_d_flag("safe_mode=1", None)
            bad_map = Path(td) / "bad.json"
            bad_map.write_text(json.dumps({"bad": {"key": "safe_mode", "value": "1"}}), encoding="utf-8")
            with self.assertRaises(ram.UsageError):
                ram.resolve_d_flag("bad", str(bad_map))
        with self.assertRaises(ram.UsageError):
            ram.build_arcgl_cfg("D", d_flag=None)

    def test_variant_definitions_libname(self):
        with tempfile.TemporaryDirectory() as td:
            dll = Path(td) / "arcgl_gl.dll"
            dll.write_bytes(b"MZ")
            d_flag = ram.resolve_d_flag("state_cache", None)
            defs = ram.build_variant_definitions(["A", "B", "C", "D"], dll, d_flag=d_flag, c_workaround="auto")
            self.assertFalse(defs["A"]["libname_present"])
            self.assertIsNone(defs["A"]["jvm_libname_arg"])
            for v in ("B", "C", "D"):
                self.assertTrue(defs[v]["libname_present"])
                self.assertTrue(defs[v]["jvm_libname_arg"].startswith(ram.LIBNAME_PREFIX))
                self.assertIn("/arcgl_gl.dll", defs[v]["jvm_libname_arg"])
            self.assertIsNone(defs["B"]["experimental_perf_flag"])
            self.assertIsNone(defs["C"]["experimental_perf_flag"])
            self.assertEqual(defs["D"]["experimental_perf_flag"]["key"], "state_cache")

    def test_instance_cfg_update_and_restore_roundtrip(self):
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            lab = tmp / "instances" / "ArcGL Lab"
            (lab / "minecraft" / "mods").mkdir(parents=True)
            cfg_path = lab / "instance.cfg"
            original_text = (
                "[General]\r\n"
                "name=ArcGL Lab\r\n"
                "OverrideJavaArgs=true\r\n"
                "JvmArgs=\"-Dorg.lwjgl.opengl.libname=C:/old/arcgl_gl.dll -Darcgl.headless=true -Darcgl.headless.width=1280 -Darcgl.headless.height=720\"\r\n"
                "lastLaunchTime=1\r\n"
                "\r\n"
                "[mods_Page]\r\n"
                "ColumnsOverride=false\r\n"
            )
            cfg_path.write_bytes(original_text.encode("utf-8"))
            with self.assertRaises(ram.UsageError):
                ram.assert_lab_instance_dir(tmp / "instances" / "Everything Voxy")
            self.assertEqual(ram.assert_lab_instance_dir(lab), lab)
            # Variant A removes only the libname token.
            text_a = ram.update_instance_cfg_text(original_text, None, set_override_java_args=False)
            tokens_a = ram.split_command_line_tokens(ram.get_instance_cfg_jvm_args(text_a))
            self.assertFalse(any(t.startswith(ram.LIBNAME_PREFIX) for t in tokens_a))
            self.assertIn("-Darcgl.headless=true", tokens_a)
            self.assertIn("-Darcgl.headless.width=1280", tokens_a)
            self.assertIn("-Darcgl.headless.height=720", tokens_a)
            self.assertIn("[mods_Page]", text_a)
            self.assertIn("lastLaunchTime=1", text_a)
            self.assertIn("OverrideJavaArgs=true", text_a)
            # Variant B/C/D adds libname, preserves options, even with spaces in path.
            dll_dir = tmp / "ArcGL Test Dir"
            dll_dir.mkdir()
            dll = dll_dir / "arcgl_gl.dll"
            dll.write_bytes(b"fake-dll")
            arcgl_cfg = dll_dir / "arcgl.cfg"
            arcgl_cfg.write_bytes(b"# original custom config\r\nsafe_mode=1\r\n")
            original_cfg_bytes = arcgl_cfg.read_bytes()
            d_flag = ram.resolve_d_flag("state_cache", None)
            defs = ram.build_variant_definitions(["A", "B", "C", "D"], dll, d_flag=d_flag, c_workaround="auto")
            backup = ram.backup_lab_files(cfg_path, arcgl_cfg, tmp / "backups")
            self.assertEqual(backup["instance_cfg"]["sha256"], sha256_bytes(cfg_path.read_bytes()))
            self.assertTrue(backup["arcgl_cfg"]["existed"])
            applied_c = ram.apply_lab_variant(cfg_path, arcgl_cfg, "C", defs["C"])
            self.assertTrue(applied_c["libname_present"])
            tokens_c = ram.split_command_line_tokens(ram.get_instance_cfg_jvm_args(cfg_path.read_bytes().decode("utf-8")))
            lib_tokens = [t for t in tokens_c if t.startswith(ram.LIBNAME_PREFIX)]
            self.assertEqual(len(lib_tokens), 1)
            expected_lib_token = ram.LIBNAME_PREFIX + ram.forward_slash_path(dll)
            self.assertEqual(lib_tokens[0], expected_lib_token)
            self.assertNotIn(ram.LIBNAME_PREFIX, lib_tokens[0][len(ram.LIBNAME_PREFIX):])
            self.assertEqual(sum(t.startswith(ram.LIBNAME_PREFIX) for t in tokens_c), 1)
            self.assertIn("-Darcgl.headless=true", tokens_c)
            summary_c = ram.summarize_planned_variant(original_text, defs["C"])
            self.assertEqual(summary_c["jvm_args_tokens"].count(expected_lib_token), 1)
            self.assertFalse(any(t.startswith(ram.LIBNAME_PREFIX + ram.LIBNAME_PREFIX) for t in summary_c["jvm_args_tokens"]))
            written_cfg = ram.parse_arcgl_cfg_text(arcgl_cfg.read_bytes().decode("utf-8"))
            self.assertEqual(written_cfg, defs["C"]["arcgl_cfg"])
            self.assertEqual(written_cfg["framebuffer_clear_workaround"], "auto")
            # Switch to D (single flag) and A, then restore exact originals.
            applied_d = ram.apply_lab_variant(cfg_path, arcgl_cfg, "D", defs["D"])
            self.assertTrue(applied_d["libname_present"])
            written_d = ram.parse_arcgl_cfg_text(arcgl_cfg.read_bytes().decode("utf-8"))
            diff = [k for k in ram.CFG_KEYS if written_d[k] != written_cfg[k]]
            self.assertEqual(diff, ["state_cache"])
            applied_a = ram.apply_lab_variant(cfg_path, arcgl_cfg, "A", defs["A"])
            self.assertFalse(applied_a["libname_present"])
            tokens_a2 = ram.split_command_line_tokens(ram.get_instance_cfg_jvm_args(cfg_path.read_bytes().decode("utf-8")))
            self.assertNotIn("-Dorg.lwjgl.opengl.libname=x", tokens_a2)
            restore = ram.restore_lab_files(cfg_path, arcgl_cfg, backup)
            self.assertTrue(restore["ok"], restore)
            self.assertEqual(cfg_path.read_bytes(), original_text.encode("utf-8"))
            self.assertEqual(arcgl_cfg.read_bytes(), original_cfg_bytes)
            self.assertTrue(restore["instance_cfg_matches_original"])
            self.assertTrue(restore["arcgl_cfg_matches_original"])
            # Non-existing arcgl.cfg is created for provider variants and removed on restore.
            arcgl_cfg.unlink()
            backup2 = ram.backup_lab_files(cfg_path, arcgl_cfg, tmp / "backups2")
            self.assertFalse(backup2["arcgl_cfg"]["existed"])
            ram.apply_lab_variant(cfg_path, arcgl_cfg, "C", defs["C"])
            self.assertTrue(arcgl_cfg.is_file())
            restore2 = ram.restore_lab_files(cfg_path, arcgl_cfg, backup2)
            self.assertTrue(restore2["ok"], restore2)
            self.assertFalse(arcgl_cfg.exists())
            self.assertEqual(cfg_path.read_bytes(), original_text.encode("utf-8"))

    def test_dry_run_manifest_and_lab_untouched(self):
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            lab = tmp / "instances" / "ArcGL Lab"
            lab.mkdir(parents=True)
            cfg_path = lab / "instance.cfg"
            original = (
                "[General]\n"
                "OverrideJavaArgs=true\n"
                'JvmArgs="-Darcgl.headless=true -Darcgl.headless.width=1280 -Darcgl.headless.height=720"\n'
            )
            cfg_path.write_text(original, encoding="utf-8")
            dll_dir = tmp / "build"
            dll_dir.mkdir()
            dll = dll_dir / "arcgl_gl.dll"
            dll.write_bytes(b"MZ-fake")
            prism = tmp / "prismlauncher.exe"
            prism.write_bytes(b"MZ-prism")
            out = tmp / "out"
            argv = [
                "--dry-run", "--tag", "dry", "--variants", "A,B,C,D", "--d-flag", "state_cache",
                "--blocks", "2", "--seed", "77", "--dll", str(dll), "--prism-exe", str(prism),
                "--instance-dir", str(lab), "--out-dir", str(out),
            ]
            stdout, stderr = io.StringIO(), io.StringIO()
            with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
                code = ram.main(argv)
            self.assertEqual(code, 0, stderr.getvalue())
            self.assertIn("dry-run", stdout.getvalue())
            self.assertEqual(cfg_path.read_text(encoding="utf-8"), original)
            self.assertFalse((dll_dir / "arcgl.cfg").exists())
            run_dirs = list(out.glob("*-dry"))
            self.assertEqual(len(run_dirs), 1)
            manifest = json.loads((run_dirs[0] / "manifest.json").read_text(encoding="utf-8"))
            schedule = json.loads((run_dirs[0] / "schedule.json").read_text(encoding="utf-8"))
            self.assertEqual(manifest["schema"], "arcgl.ab.matrix.v1")
            self.assertEqual(manifest["status"], "dry_run")
            self.assertTrue(manifest["dry_run"])
            self.assertEqual(manifest["config"]["seed"], 77)
            self.assertEqual(manifest["config"]["blocks"], 2)
            self.assertEqual(len(schedule["launches"]), 16)
            self.assertEqual(schedule["seed"], 77)
            self.assertEqual(manifest["variants"]["C"]["arcgl_cfg"]["framebuffer_clear_workaround"], "auto")
            self.assertEqual(manifest["variants"]["D"]["arcgl_cfg"]["state_cache"], "1")
            self.assertEqual(manifest["variants"]["B"]["arcgl_cfg"]["safe_mode"], "1")
            self.assertFalse(manifest["variants"]["A"]["libname_present"])
            self.assertTrue(manifest["variants"]["C"]["libname_present"])
            # Usage errors exit 4.
            bad_cases = [
                ["--dry-run", "--dll", str(dll), "--prism-exe", str(prism), "--instance-dir", str(lab), "--out-dir", str(out), "--variants", "A,D"],
                ["--dry-run", "--dll", str(dll), "--prism-exe", str(prism), "--instance-dir", str(lab), "--out-dir", str(out), "--variants", "A,C", "--duration-ms", "1000"],
                ["--dry-run", "--dll", str(dll), "--prism-exe", str(prism), "--instance-dir", str(tmp / "instances" / "Everything Voxy"), "--out-dir", str(out)],
                ["--dry-run", "--dll", str(dll), "--prism-exe", str(prism), "--instance-dir", str(lab), "--out-dir", str(out), "--arcgl-cfg", str(tmp / "elsewhere.cfg")],
                ["--dry-run", "--dll", str(dll), "--prism-exe", str(prism), "--instance-dir", str(lab), "--out-dir", str(out), "--session", str(tmp / "other-session.json")],
                ["--dry-run", "--dll", str(dll), "--prism-exe", str(prism), "--instance-dir", str(lab), "--out-dir", str(out), "--d-flag-map", str(tmp / "nope.json")],
            ]
            for case in bad_cases:
                err = io.StringIO()
                with contextlib.redirect_stderr(err):
                    code_bad = ram.main(case)
                self.assertEqual(code_bad, 4, case)
            # Short duration allowed only explicitly (still dry-run, no launch).
            with contextlib.redirect_stdout(io.StringIO()):
                code_short = ram.main(
                    ["--dry-run", "--dll", str(dll), "--prism-exe", str(prism), "--instance-dir", str(lab), "--out-dir", str(out), "--variants", "A,C", "--duration-ms", "1000", "--allow-short-duration"]
                )
            self.assertEqual(code_short, 0)

    def test_iris_classification(self):
        self.assertEqual(ram.classify_iris([m for m in MODS if m["id"] != "iris"], None)["state"], "absent")
        self.assertEqual(ram.classify_iris(MODS, "(off)")["state"], "loaded_shaders_disabled")
        self.assertEqual(ram.classify_iris(MODS, "BSL_v8.5.zip")["state"], "named_shader_pack")
        self.assertEqual(ram.classify_iris(MODS, "BSL_v8.5.zip")["pack_name"], "BSL_v8.5.zip")

    def test_real_loop_mock_runner_switches_variants_and_restores(self):
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            lab = tmp / "instances" / "ArcGL Lab"
            lab.mkdir(parents=True)
            cfg_path = lab / "instance.cfg"
            original_text = (
                "[General]\r\n"
                "name=ArcGL Lab\r\n"
                "OverrideJavaArgs=true\r\n"
                "JvmArgs=\"-Darcgl.headless=true -Darcgl.headless.width=1280 -Darcgl.headless.height=720\"\r\n"
                "lastLaunchTime=1\r\n"
            )
            cfg_path.write_bytes(original_text.encode("utf-8"))
            dll_dir = tmp / "build"
            dll_dir.mkdir()
            dll = dll_dir / "arcgl_gl.dll"
            dll.write_bytes(b"MZ-fake-dll")
            arcgl_cfg = dll_dir / "arcgl.cfg"
            original_cfg = b"# pre-existing lab cfg\r\nsafe_mode=0\r\nframebuffer_clear_workaround=auto\r\n"
            arcgl_cfg.write_bytes(original_cfg)
            prism = tmp / "prismlauncher.exe"
            prism.write_bytes(b"MZ-prism")
            out = tmp / "out"
            calls: list[dict] = []

            def fake_invoke_runner(mock_args, launch, run_tag, raw_root, *, script_timeout):
                variant = launch["variant"]
                cfg_text = cfg_path.read_bytes().decode("utf-8")
                tokens = ram.split_command_line_tokens(ram.get_instance_cfg_jvm_args(cfg_text))
                lib_tokens = [t for t in tokens if t.startswith(ram.LIBNAME_PREFIX)]
                disk_cfg = ram.parse_arcgl_cfg_text(arcgl_cfg.read_bytes().decode("utf-8")) if arcgl_cfg.exists() else None
                calls.append({"launch_index": launch["launch_index"], "variant": variant, "lib_tokens": lib_tokens, "disk_cfg": disk_cfg, "tokens": tokens})
                raw = build_raw_result(
                    launch=launch,
                    variant=variant,
                    settings=dict(SETTINGS),
                    window=dict(WINDOW),
                    mods=json.loads(json.dumps(MODS)),
                    camera=dict(DEFAULT_CAMERA),
                    duration_ms=mock_args.duration_ms,
                    warmup_ms=mock_args.warmup_ms,
                    scenario=mock_args.scenario,
                    options=dict(mock_args.options),
                    metrics={
                        "avg_fps": 130.0,
                        "median_fps": 131.3,
                        "low_1pct_fps": 93.6,
                        "low_0_1pct_fps": 85.8,
                        "frame_time_avg_ms": 1000.0 / 130.0,
                        "frame_time_p99_ms": 10.0,
                        "gpu_avg_ms": 6.5,
                        "render_cpu_avg_ms": 7.1,
                    },
                )
                raw["runs"][0]["warmup_ms"] = mock_args.warmup_ms
                raw["runs"][0]["duration_ms"] = mock_args.duration_ms
                raw["runs"][0]["result"]["requested_duration_ms"] = mock_args.duration_ms
                raw["runs"][0]["result"]["warmup_ms"] = mock_args.warmup_ms
                import runtime_identity as identity
                common = dict.fromkeys(identity.COMMON, "a" * 64)
                lane = (dict.fromkeys(identity.LANE, "native") if launch["variant"] == "A" else
                        dict(provider=identity.file_hash(dll),
                             provider_config=identity.file_hash(dll.with_name("arcgl.cfg"))))
                raw["runtime_identity"] = dict(common=common, lane=lane, sha256=identity.digest([common, lane]))
                saved = raw_root / run_tag / "result.json"
                saved.parent.mkdir(parents=True, exist_ok=True)
                saved.write_text(json.dumps(raw, indent=2) + "\n", encoding="utf-8")
                return {
                    "command": ["mock"],
                    "exit_code": 0,
                    "timed_out": False,
                    "wall_seconds": 0.01,
                    "stdout_tail": "saved: " + str(saved),
                    "stderr_tail": "",
                    "saved_path": str(saved),
                    "failure_path": None,
                    "run_tag": run_tag,
                }

            old_invoke = ram.invoke_runner
            old_alive = ram.pid_alive
            ram.invoke_runner = fake_invoke_runner  # type: ignore[assignment]
            ram.pid_alive = lambda pid: False  # type: ignore[assignment]
            try:
                stdout, stderr = io.StringIO(), io.StringIO()
                with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
                    code = ram.main(
                        [
                            "--tag", "mock", "--variants", "A,B,C,D", "--d-flag", "state_cache",
                            "--blocks", "1", "--seed", "5", "--dll", str(dll), "--prism-exe", str(prism),
                            "--instance-dir", str(lab), "--out-dir", str(out), "--warmup-ms", "0",
                            "--duration-ms", "30000", "--settle-seconds", "0",
                        ]
                    )
            finally:
                ram.invoke_runner = old_invoke  # type: ignore[assignment]
                ram.pid_alive = old_alive  # type: ignore[assignment]
            self.assertEqual(code, ram.EXIT_OK, stderr.getvalue())
            self.assertEqual(cfg_path.read_bytes(), original_text.encode("utf-8"))
            self.assertEqual(arcgl_cfg.read_bytes(), original_cfg)
            self.assertEqual(len(calls), 8)
            self.assertEqual([c["variant"] for c in calls], [l["variant"] for l in ram.build_schedule(5, ["A", "B", "C", "D"], 1)])
            by_variant = {c["variant"]: c for c in calls}
            self.assertEqual(by_variant["A"]["lib_tokens"], [])
            self.assertIn("-Darcgl.headless=true", by_variant["A"]["tokens"])
            for v in ("B", "C", "D"):
                self.assertEqual(len(by_variant[v]["lib_tokens"]), 1)
                self.assertIn(ram.LIBNAME_PREFIX, by_variant[v]["lib_tokens"][0])
                self.assertIn("-Darcgl.headless=true", by_variant[v]["tokens"])
            self.assertEqual(by_variant["B"]["disk_cfg"]["safe_mode"], "1")
            self.assertEqual(by_variant["C"]["disk_cfg"]["framebuffer_clear_workaround"], "auto")
            for key in ram.EXPERIMENTAL_FLAG_KEYS:
                self.assertEqual(by_variant["C"]["disk_cfg"][key], "0")
            self.assertEqual(by_variant["D"]["disk_cfg"]["state_cache"], "1")
            for key in ("indirect_draw_workaround", "shader_cache", "experimental"):
                self.assertEqual(by_variant["D"]["disk_cfg"][key], "0")
            run_dir = list(out.glob("*-mock"))[0]
            manifest = json.loads((run_dir / "manifest.json").read_text(encoding="utf-8"))
            self.assertEqual(manifest["status"], "completed")
            self.assertEqual(manifest["summary"]["valid_launches"], 8)
            self.assertEqual(manifest["summary"]["excluded_launches"], 0)
            self.assertTrue(manifest["lab"]["restore"]["ok"])
            self.assertTrue(manifest["lab"]["restore"]["instance_cfg_matches_original"])
            self.assertTrue(manifest["lab"]["restore"]["arcgl_cfg_matches_original"])
            self.assertTrue(manifest["cleanup"]["final_session_absent"])
            self.assertEqual(len(manifest["attempts"]), 8)
            for attempt in manifest["attempts"]:
                self.assertTrue(attempt["valid"], attempt.get("exclusion_reasons"))
                self.assertTrue(attempt["result_summary"]["iris"]["state"] == "loaded_shaders_disabled")
                self.assertTrue(attempt["raw_result"]["path"].startswith("raw/"))
                self.assertTrue((run_dir / attempt["raw_result"]["path"]).is_file())
            self.assertEqual(manifest["runtime"]["iris"]["state"], "loaded_shaders_disabled")
            self.assertNotIn("secret", json.dumps(manifest).lower())
            # Dry-run/lab safety: no secret token was ever stored.

    def test_real_loop_mock_runner_records_exclusion_and_restores(self):
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            lab = tmp / "instances" / "ArcGL Lab"
            lab.mkdir(parents=True)
            cfg_path = lab / "instance.cfg"
            original_text = (
                "[General]\n"
                "OverrideJavaArgs=true\n"
                'JvmArgs="-Darcgl.headless=true -Darcgl.headless.width=1280 -Darcgl.headless.height=720"\n'
            )
            cfg_path.write_bytes(original_text.encode("utf-8"))
            dll_dir = tmp / "build"
            dll_dir.mkdir()
            dll = dll_dir / "arcgl_gl.dll"
            dll.write_bytes(b"MZ-fake-dll")
            prism = tmp / "prismlauncher.exe"
            prism.write_bytes(b"MZ-prism")
            out = tmp / "out"

            def fake_invoke_runner(mock_args, launch, run_tag, raw_root, *, script_timeout):
                raw = build_raw_result(
                    launch=launch,
                    variant=launch["variant"],
                    settings=dict(SETTINGS),
                    window=dict(WINDOW, glfw_visible=(launch["launch_index"] == 2)),
                    mods=json.loads(json.dumps(MODS)),
                    camera=dict(DEFAULT_CAMERA),
                    duration_ms=mock_args.duration_ms,
                    warmup_ms=mock_args.warmup_ms,
                    scenario=mock_args.scenario,
                    options=dict(mock_args.options),
                    metrics={
                        "avg_fps": 130.0, "median_fps": 131.3, "low_1pct_fps": 93.6,
                        "low_0_1pct_fps": 85.8, "frame_time_avg_ms": 1000.0 / 130.0,
                        "frame_time_p99_ms": 10.0, "gpu_avg_ms": 6.5, "render_cpu_avg_ms": 7.1,
                    },
                )
                raw["runs"][0]["warmup_ms"] = mock_args.warmup_ms
                raw["runs"][0]["duration_ms"] = mock_args.duration_ms
                raw["runs"][0]["result"]["requested_duration_ms"] = mock_args.duration_ms
                raw["runs"][0]["result"]["warmup_ms"] = mock_args.warmup_ms
                import runtime_identity as identity
                common = dict.fromkeys(identity.COMMON, "a" * 64)
                lane = (dict.fromkeys(identity.LANE, "native") if launch["variant"] == "A" else
                        dict(provider=identity.file_hash(dll),
                             provider_config=identity.file_hash(dll.with_name("arcgl.cfg"))))
                raw["runtime_identity"] = dict(common=common, lane=lane, sha256=identity.digest([common, lane]))
                saved = raw_root / run_tag / "result.json"
                saved.parent.mkdir(parents=True, exist_ok=True)
                saved.write_text(json.dumps(raw, indent=2) + "\n", encoding="utf-8")
                return {
                    "command": ["mock"], "exit_code": 0, "timed_out": False, "wall_seconds": 0.01,
                    "stdout_tail": "saved: " + str(saved), "stderr_tail": "", "saved_path": str(saved),
                    "failure_path": None, "run_tag": run_tag,
                }

            old_invoke = ram.invoke_runner
            old_alive = ram.pid_alive
            ram.invoke_runner = fake_invoke_runner  # type: ignore[assignment]
            ram.pid_alive = lambda pid: False  # type: ignore[assignment]
            try:
                with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                    code = ram.main(
                        [
                            "--tag", "mock_excl", "--variants", "A,C", "--blocks", "1", "--seed", "5",
                            "--dll", str(dll), "--prism-exe", str(prism), "--instance-dir", str(lab),
                            "--out-dir", str(out), "--warmup-ms", "0", "--duration-ms", "30000", "--settle-seconds", "0",
                        ]
                    )
            finally:
                ram.invoke_runner = old_invoke  # type: ignore[assignment]
                ram.pid_alive = old_alive  # type: ignore[assignment]
            self.assertEqual(code, ram.EXIT_PARTIAL)
            self.assertEqual(cfg_path.read_bytes(), original_text.encode("utf-8"))
            run_dir = list(out.glob("*-mock_excl"))[0]
            manifest = json.loads((run_dir / "manifest.json").read_text(encoding="utf-8"))
            self.assertEqual(manifest["status"], "incomplete")
            self.assertEqual(manifest["summary"]["valid_launches"], 3)
            self.assertEqual(manifest["summary"]["excluded_launches"], 1)
            self.assertEqual(manifest["exclusions"]["by_reason"].get("headless_window_visible"), 1)
            bad = [a for a in manifest["attempts"] if not a["valid"]]
            self.assertEqual(len(bad), 1)
            self.assertIn("headless_window_visible", bad[0]["exclusion_reasons"])
            self.assertTrue(manifest["lab"]["restore"]["ok"])

    def test_preflight_session_refuses_active_and_removes_stale(self):
        with tempfile.TemporaryDirectory() as td:
            session = Path(td) / "session.json"
            session.write_text(json.dumps({"pid": os.getpid(), "token": "secret-not-copied"}), encoding="utf-8")
            with self.assertRaises(ram.UsageError):
                ram.preflight_session(session)
            self.assertTrue(session.exists())
            session.write_text(json.dumps({"pid": 999999, "token": "secret"}), encoding="utf-8")
            info = ram.preflight_session(session)
            self.assertTrue(info["stale_removed"])
            self.assertFalse(session.exists())


class AnalysisTests(unittest.TestCase):
    def test_keep_requires_confirmation_and_ci(self):
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            primary = build_matrix_fixture(
                tmp / "primary", matrix_id="primary", variants=("A", "C"), blocks=3, seed=11,
                ratio_by_variant={"A": 1.0, "C": 1.05}, pair_noise_log=0.0, correctness={"A": "PASS", "C": "PASS"},
            )
            # No confirmation -> INVESTIGATE even with a huge clean gain.
            code, res, _, err = run_analysis_cli(analyze_args(primary))
            self.assertEqual(code, pa.EXIT_INVESTIGATE, err)
            self.assertEqual(res["decisions"]["overall"], "INVESTIGATE")
            analysis = res["analyses"][0]
            self.assertTrue(any("confirmation" in r for r in analysis["reasons"]))
            metric = analysis["metrics"]["avg_fps"]
            self.assertEqual(metric["n_pairs"], 6)
            self.assertAlmostEqual(metric["improvement_pct"], 5.0, places=6)
            self.assertAlmostEqual(metric["geometric_ratio_candidate_over_baseline"], 1.05, places=6)
            self.assertAlmostEqual(metric["improvement_pct_ci_low"], 5.0, places=6)
            self.assertAlmostEqual(metric["improvement_pct_ci_high"], 5.0, places=6)
            self.assertAlmostEqual(metric["t_critical"], pa.t_critical_two_sided(0.05, 5), places=6)
            self.assertEqual(metric["df"], 5)
            self.assertTrue(metric["claims"]["keep_threshold_supported"])
            self.assertIsNotNone(metric["bootstrap"])
            self.assertTrue(analysis["drift"]["order_balanced"])
            self.assertEqual(analysis["drift"]["order_imbalance"], 0)
            # With an independent confirmation matrix -> KEEP.
            confirmation = build_matrix_fixture(
                tmp / "confirmation", matrix_id="confirmation", variants=("A", "C"), blocks=3, seed=23,
                ratio_by_variant={"A": 1.0, "C": 1.04}, pair_noise_log=0.0, correctness={"A": "PASS", "C": "PASS"},
            )
            code, res, _, err = run_analysis_cli(analyze_args(primary, "--confirmation", str(confirmation)))
            self.assertEqual(code, pa.EXIT_KEEP, err)
            self.assertEqual(res["decisions"]["overall"], "KEEP")
            analysis = res["analyses"][0]
            self.assertEqual(analysis["decision"], "KEEP")
            self.assertEqual(len(analysis["confirmations"]), 1)
            self.assertEqual(analysis["confirmations"][0]["outcome"], "confirmed")
            self.assertTrue(analysis["confirmations"][0]["confirmed"])
            # Without correctness PASS -> INVESTIGATE even with confirmation.
            code, res, _, _ = run_analysis_cli(
                analyze_args(
                    primary, "--confirmation", str(confirmation),
                    "--baseline-correctness", "NOT_REPORTED", "--candidate-correctness", "NOT_REPORTED",
                )
            )
            self.assertEqual(code, pa.EXIT_INVESTIGATE)
            self.assertTrue(any("correctness PASS required" in r for r in res["analyses"][0]["reasons"]))
            # Correctness PASS via CLI flags is accepted.
            code, res, _, err = run_analysis_cli(
                analyze_args(primary, "--confirmation", str(confirmation), "--baseline-correctness", "PASS", "--candidate-correctness", "PASS")
            )
            self.assertEqual(code, pa.EXIT_KEEP, err)
            # Candidate correctness FAIL -> REVERT even with confirmation and gain.
            code, res, _, _ = run_analysis_cli(
                analyze_args(primary, "--confirmation", str(confirmation), "--baseline-correctness", "PASS", "--candidate-correctness", "FAIL")
            )
            self.assertEqual(code, pa.EXIT_REVERT)
            self.assertEqual(res["decisions"]["overall"], "REVERT")

    def test_paired_ci_matches_manual_calculation_and_runs_not_frames(self):
        baseline = [100.0, 102.0, 98.0, 105.0, 101.0, 99.0]
        candidate = [105.0, 108.0, 102.0, 112.0, 107.0, 104.0]
        pairs = []
        for i, (b, c) in enumerate(zip(baseline, candidate), start=1):
            pairs.append(
                {
                    "pair_index": i,
                    "block": (i + 1) // 2,
                    "half": "first" if i % 2 else "second",
                    "order": "baseline_first" if i % 2 else "candidate_first",
                    "baseline_launch_index": i * 2 - 1,
                    "candidate_launch_index": i * 2,
                    "baseline_metrics": {"avg_fps": b},
                    "candidate_metrics": {"avg_fps": c},
                }
            )
        spec = next(m for m in pa.METRICS if m["primary"])
        report = pa.analyze_metric(
            spec, pairs, alpha_adjusted=0.05, alpha_unadjusted=0.05, keep_threshold_pct=3.0,
            regression_threshold_pct=3.0, min_pairs=5, bootstrap_resamples=400, bootstrap_seed=1,
        )
        logs = [math.log(c / b) for b, c in zip(baseline, candidate)]
        mean_log = sum(logs) / len(logs)
        sd = math.sqrt(sum((v - mean_log) ** 2 for v in logs) / (len(logs) - 1))
        se = sd / math.sqrt(len(logs))
        tcrit = pa.t_critical_two_sided(0.05, len(logs) - 1)
        self.assertAlmostEqual(report["improvement_pct"], (math.exp(mean_log) - 1) * 100, places=9)
        self.assertAlmostEqual(report["geometric_ratio_candidate_over_baseline"], math.exp(mean_log), places=9)
        self.assertAlmostEqual(report["improvement_pct_ci_low"], (math.exp(mean_log - tcrit * se) - 1) * 100, places=9)
        self.assertAlmostEqual(report["improvement_pct_ci_high"], (math.exp(mean_log + tcrit * se) - 1) * 100, places=9)
        self.assertEqual(report["n_pairs"], 6)
        self.assertIsNotNone(report["bootstrap"])
        self.assertLessEqual(report["bootstrap"]["improvement_pct_ci_low"], report["bootstrap"]["improvement_pct_ci_high"])
        # One pair has no CI and is insufficient.
        one = pa.analyze_metric(
            spec, pairs[:1], alpha_adjusted=0.05, alpha_unadjusted=0.05, keep_threshold_pct=3.0,
            regression_threshold_pct=3.0, min_pairs=5, bootstrap_resamples=100, bootstrap_seed=1,
        )
        self.assertEqual(one["n_pairs"], 1)
        self.assertEqual(one["status"], "insufficient_pairs")
        self.assertIsNone(one["improvement_pct_ci_low"])
        # Analysis uses 6 run pairs even though each synthetic run has ~5000 frames.
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            primary = build_matrix_fixture(tmp / "p", variants=("A", "C"), blocks=3, seed=5, base_fps=130.0, ratio_by_variant={"A": 1.0, "C": 1.05}, correctness={"A": "PASS", "C": "PASS"})
            confirmation = build_matrix_fixture(tmp / "c", matrix_id="confirmation", variants=("A", "C"), blocks=3, seed=6, base_fps=130.0, ratio_by_variant={"A": 1.0, "C": 1.05}, correctness={"A": "PASS", "C": "PASS"})
            code, res, _, _ = run_analysis_cli(analyze_args(primary, "--confirmation", str(confirmation)))
            self.assertEqual(code, pa.EXIT_KEEP)
            metric = res["analyses"][0]["metrics"]["avg_fps"]
            self.assertEqual(metric["n_pairs"], 6)
            self.assertEqual(len(metric["pairs"]), 6)
            frames = [p["baseline_metrics"]["avg_fps"] for p in res["analyses"][0]["pairs"]]
            self.assertEqual(len(frames), 6)

    def test_wide_ci_or_small_gain_investigates_not_keep(self):
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            # Point gain > 3% but noisy: CI lower bound does not support a 3% claim.
            primary = build_matrix_fixture(
                tmp / "p", variants=("A", "C"), blocks=3, seed=31, ratio_by_variant={"A": 1.0, "C": 1.045},
                pair_noise_log=0.05, noise_seed=6, correctness={"A": "PASS", "C": "PASS"},
            )
            confirmation = build_matrix_fixture(
                tmp / "c", matrix_id="confirmation", variants=("A", "C"), blocks=3, seed=32, ratio_by_variant={"A": 1.0, "C": 1.05},
                pair_noise_log=0.01, noise_seed=9, correctness={"A": "PASS", "C": "PASS"},
            )
            code, res, _, _ = run_analysis_cli(analyze_args(primary, "--confirmation", str(confirmation)))
            analysis = res["analyses"][0]
            metric = analysis["metrics"]["avg_fps"]
            self.assertGreater(metric["improvement_pct"], 3.0)
            self.assertLess(metric["improvement_pct_ci_low"], 3.0)
            self.assertEqual(code, pa.EXIT_INVESTIGATE)
            self.assertEqual(analysis["decision"], "INVESTIGATE")
            self.assertTrue(any("CI lower bound" in r for r in analysis["reasons"]))
            # Fixed +2% gain (below threshold) never KEEP even with confirmation.
            primary2 = build_matrix_fixture(
                tmp / "p2", variants=("A", "C"), blocks=3, seed=41, ratio_by_variant={"A": 1.0, "C": 1.02},
                correctness={"A": "PASS", "C": "PASS"},
            )
            confirmation2 = build_matrix_fixture(
                tmp / "c2", matrix_id="confirmation", variants=("A", "C"), blocks=3, seed=42, ratio_by_variant={"A": 1.0, "C": 1.02},
                correctness={"A": "PASS", "C": "PASS"},
            )
            code, res, _, _ = run_analysis_cli(analyze_args(primary2, "--confirmation", str(confirmation2)))
            self.assertEqual(code, pa.EXIT_INVESTIGATE)
            self.assertTrue(any("does not exceed" in r for r in res["analyses"][0]["reasons"]))

    def test_supported_regression_reverts(self):
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            # Primary FPS regression (-15%) -> REVERT.
            primary = build_matrix_fixture(
                tmp / "p", variants=("A", "C"), blocks=3, seed=51, ratio_by_variant={"A": 1.0, "C": 0.85},
                correctness={"A": "PASS", "C": "PASS"},
            )
            code, res, _, _ = run_analysis_cli(analyze_args(primary))
            self.assertEqual(code, pa.EXIT_REVERT)
            self.assertEqual(res["decisions"]["overall"], "REVERT")
            self.assertTrue(any("avg_fps supported regression" in r for r in res["analyses"][0]["reasons"]))
            # Primary gain +8% but frametime p99 regresses > 3% (lower is better) -> REVERT.
            def p99_regression(launch):
                if launch["variant"] == "C":
                    return {"frame_time_p99_ms": (1000.0 / (130.0 * 1.08)) * 1.3 * 1.20}
                return {}

            primary2 = build_matrix_fixture(
                tmp / "p2", variants=("A", "C"), blocks=3, seed=52, ratio_by_variant={"A": 1.0, "C": 1.08},
                metrics_override_fn=p99_regression, correctness={"A": "PASS", "C": "PASS"},
            )
            code, res, _, _ = run_analysis_cli(analyze_args(primary2))
            analysis = res["analyses"][0]
            self.assertEqual(code, pa.EXIT_REVERT)
            self.assertTrue(analysis["metrics"]["frame_time_p99_ms"]["claims"]["regression_threshold_supported"])
            self.assertTrue(any("frame_time_p99_ms supported regression" in r for r in analysis["reasons"]))
            # Secondary point regression with wide CI (not CI-confirmed) -> INVESTIGATE (not KEEP, not REVERT).
            def p99_noisy(launch):
                # Baseline p99 default is 1000/130*1.3 = 10.0 ms. Candidate C alternates
                # 9.0 ms (better) and 12.0 ms (worse) across the two halves: mean log
                # improvement is negative (~ -3.8%) while the CI is wide/unconfirmed.
                if launch["variant"] == "C":
                    return {"frame_time_p99_ms": 9.0 if launch["half"] == "first" else 12.0}
                return {}

            primary3 = build_matrix_fixture(
                tmp / "p3", variants=("A", "C"), blocks=3, seed=53, ratio_by_variant={"A": 1.0, "C": 1.08},
                metrics_override_fn=p99_noisy, correctness={"A": "PASS", "C": "PASS"},
            )
            confirmation3 = build_matrix_fixture(
                tmp / "c3", matrix_id="confirmation", variants=("A", "C"), blocks=3, seed=54, ratio_by_variant={"A": 1.0, "C": 1.08},
                correctness={"A": "PASS", "C": "PASS"},
            )
            code, res, _, _ = run_analysis_cli(analyze_args(primary3, "--confirmation", str(confirmation3)))
            self.assertEqual(code, pa.EXIT_INVESTIGATE)
            self.assertTrue(any("frame_time_p99_ms point estimate regressed" in r for r in res["analyses"][0]["reasons"]))

    def test_exclusions_and_insufficient_pairs_investigate(self):
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            # Exclude all but 2 candidate launches (leave 2 complete pairs while 6 scheduled).
            schedule = ram.build_schedule_document(61, ["A", "C"], 3)
            c_indices = [l["launch_index"] for l in schedule["launches"] if l["variant"] == "C"]
            exclude = {idx: "gpu_timer_unavailable" for idx in c_indices[2:]}
            exclude[c_indices[0] + 0] = exclude.get(c_indices[0], "gpu_timer_unavailable")
            # Keep only one C valid -> at most 1 complete pair.
            exclude = {idx: {"status": "excluded", "reasons": ["gpu_timer_unavailable"]} for idx in c_indices[1:]}
            primary = build_matrix_fixture(
                tmp / "p", variants=("A", "C"), blocks=3, seed=61, ratio_by_variant={"A": 1.0, "C": 1.25},
                exclude=exclude, correctness={"A": "PASS", "C": "PASS"}, schedule_override=schedule,
            )
            confirmation = build_matrix_fixture(
                tmp / "c", matrix_id="confirmation", variants=("A", "C"), blocks=3, seed=62, ratio_by_variant={"A": 1.0, "C": 1.25},
                correctness={"A": "PASS", "C": "PASS"},
            )
            code, res, _, _ = run_analysis_cli(analyze_args(primary, "--confirmation", str(confirmation)))
            analysis = res["analyses"][0]
            self.assertEqual(code, pa.EXIT_INVESTIGATE)
            self.assertEqual(analysis["metrics"]["avg_fps"]["n_pairs"], 1)
            self.assertEqual(analysis["exclusions"]["by_reason"].get("gpu_timer_unavailable"), 5)
            self.assertEqual(len(analysis["incomplete_pairs"]), 5)
            self.assertTrue(any("insufficient valid matched pairs" in r for r in analysis["reasons"]))
            self.assertEqual(analysis["decision"], "INVESTIGATE")
            # One excluded launch leaves 5 complete pairs of 6: not KEEP with raw exclusion, but report incomplete.
            exclude_one = {c_indices[0]: {"status": "failed", "reasons": ["runner_timeout"]}}
            primary2 = build_matrix_fixture(
                tmp / "p2", variants=("A", "C"), blocks=3, seed=63, ratio_by_variant={"A": 1.0, "C": 1.05},
                exclude=exclude_one, correctness={"A": "PASS", "C": "PASS"},
            )
            code, res, _, _ = run_analysis_cli(analyze_args(primary2, "--confirmation", str(confirmation)))
            analysis2 = res["analyses"][0]
            self.assertEqual(analysis2["metrics"]["avg_fps"]["n_pairs"], 5)
            self.assertEqual(analysis2["exclusions"]["by_reason"].get("runner_timeout"), 1)
            self.assertEqual(analysis2["metrics"]["avg_fps"]["n_pairs"], 5)
            # Order imbalance is 1 (5 pairs odd) -> allowed, but confirmation ratio 1.25 vs primary 1.05 still passes.
            self.assertEqual(analysis2["drift"]["order_imbalance"], 1)
            self.assertTrue(analysis2["drift"]["order_balanced"])

    def test_drift_balanced_cancels_and_unbalanced_blocks_keep(self):
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            # Linear drift +1% per launch; mirrored blocks cancel it in the paired ratio.
            primary = build_matrix_fixture(
                tmp / "p", variants=("A", "C"), blocks=3, seed=71, ratio_by_variant={"A": 1.0, "C": 1.05},
                per_launch_log_fn=lambda launch: 0.01 * launch["launch_index"],
                correctness={"A": "PASS", "C": "PASS"},
            )
            confirmation = build_matrix_fixture(
                tmp / "c", matrix_id="confirmation", variants=("A", "C"), blocks=3, seed=72, ratio_by_variant={"A": 1.0, "C": 1.05},
                per_launch_log_fn=lambda launch: 0.01 * launch["launch_index"],
                correctness={"A": "PASS", "C": "PASS"},
            )
            code, res, _, err = run_analysis_cli(analyze_args(primary, "--confirmation", str(confirmation)))
            analysis = res["analyses"][0]
            self.assertEqual(code, pa.EXIT_KEEP, err)
            metric = analysis["metrics"]["avg_fps"]
            self.assertAlmostEqual(metric["improvement_pct"], 5.0, places=6)
            self.assertLess(metric["improvement_pct_ci_low"], 5.0 + 1e-6)
            self.assertTrue(analysis["drift"]["drift_warning"])
            self.assertAlmostEqual(analysis["drift"]["linear_slope_log_per_launch"], 0.01, places=6)
            self.assertTrue(analysis["drift"]["order_balanced"])
            self.assertGreater(analysis["drift"]["predicted_change_pct_over_sequence"], 3.0)
            self.assertTrue(any("drift warning" in w for w in analysis["warnings"]))

            # Unbalanced schedule (second half not mirrored) with drift and zero true effect -> INVESTIGATE.
            bad_schedule = {
                "schema": "arcgl.ab.schedule.v1",
                "seed": 73,
                "blocks": 3,
                "variants": ["A", "C"],
                "launches": [],
            }
            idx = 0
            for block in range(1, 4):
                for half, seq in (("first", ("A", "C")), ("second", ("A", "C"))):
                    for pos, variant in enumerate(seq):
                        idx += 1
                        bad_schedule["launches"].append(
                            {"launch_index": idx, "block": block, "half": half, "position_in_half": pos, "variant": variant, "status": "pending"}
                        )
            primary_bad = build_matrix_fixture(
                tmp / "bad", matrix_id="bad", variants=("A", "C"), blocks=3, seed=73,
                ratio_by_variant={"A": 1.0, "C": 1.0},
                per_launch_log_fn=lambda launch: 0.01 * launch["launch_index"],
                correctness={"A": "PASS", "C": "PASS"}, schedule_override=bad_schedule,
            )
            confirmation_bad = build_matrix_fixture(
                tmp / "badc", matrix_id="confirmation", variants=("A", "C"), blocks=3, seed=74,
                ratio_by_variant={"A": 1.0, "C": 1.0},
                correctness={"A": "PASS", "C": "PASS"},
            )
            code, res, _, _ = run_analysis_cli(analyze_args(primary_bad, "--confirmation", str(confirmation_bad)))
            analysis_bad = res["analyses"][0]
            self.assertFalse(analysis_bad["schedule_balance"]["balanced"])
            self.assertEqual(analysis_bad["decision"], "INVESTIGATE")
            self.assertTrue(any("not a balanced mirrored block schedule" in r for r in analysis_bad["reasons"]))
            self.assertEqual(code, pa.EXIT_INVESTIGATE)

    def test_attribute_mismatch_investigates(self):
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            def mutate_settings(raw, launch, variant):
                if launch["launch_index"] == 2:
                    # gui_scale is not part of the predeclared expected settings
                    # checks, so this is an attribute mismatch (raw checks pass).
                    raw["settings"] = dict(raw["settings"], gui_scale=3)

            primary = build_matrix_fixture(
                tmp / "p", variants=("A", "C"), blocks=3, seed=81, ratio_by_variant={"A": 1.0, "C": 1.06},
                correctness={"A": "PASS", "C": "PASS"}, mutate_raw=mutate_settings,
            )
            confirmation = build_matrix_fixture(
                tmp / "c", matrix_id="confirmation", variants=("A", "C"), blocks=3, seed=82, ratio_by_variant={"A": 1.0, "C": 1.05},
                correctness={"A": "PASS", "C": "PASS"},
            )
            code, res, _, _ = run_analysis_cli(analyze_args(primary, "--confirmation", str(confirmation)))
            analysis = res["analyses"][0]
            self.assertEqual(code, pa.EXIT_INVESTIGATE)
            self.assertEqual(analysis["decision"], "INVESTIGATE")
            attrs = {m["attribute"] for m in analysis["setup_mismatches"]}
            self.assertIn("settings", attrs)
            self.assertTrue(any("setup/attribute mismatch" in r for r in analysis["reasons"]))
            # Raw-data checks passed (settings mismatch is an attribute mismatch, not raw failure).
            self.assertEqual(analysis["raw_data_checks"]["failures"], [])
            # Confirmation with different duration/git commit -> cross-matrix mismatch -> not confirmed.
            primary2 = build_matrix_fixture(
                tmp / "p2", variants=("A", "C"), blocks=3, seed=83, ratio_by_variant={"A": 1.0, "C": 1.06},
                correctness={"A": "PASS", "C": "PASS"},
            )
            confirmation2 = build_matrix_fixture(
                tmp / "c2", matrix_id="confirmation", variants=("A", "C"), blocks=3, seed=84, ratio_by_variant={"A": 1.0, "C": 1.06},
                correctness={"A": "PASS", "C": "PASS"}, git_commit="differentcommit0000000000000000000000000000",
            )
            code, res, _, _ = run_analysis_cli(analyze_args(primary2, "--confirmation", str(confirmation2)))
            analysis2 = res["analyses"][0]
            self.assertEqual(code, pa.EXIT_INVESTIGATE)
            self.assertEqual(analysis2["confirmations"][0]["outcome"], "not_confirmed")
            self.assertTrue(any(m["attribute"] == "git_commit" for m in analysis2["confirmations"][0]["setup_mismatches"]))

    def test_raw_data_checks_detect_tampering_and_missing_files(self):
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)

            def tamper_summary(attempt, launch, raw, raw_path):
                if launch["launch_index"] == 1:
                    attempt["result_summary"]["metrics"]["avg_fps"] += 10.0

            primary = build_matrix_fixture(
                tmp / "p", variants=("A", "C"), blocks=3, seed=91, ratio_by_variant={"A": 1.0, "C": 1.06},
                correctness={"A": "PASS", "C": "PASS"}, mutate_attempt=tamper_summary,
            )
            confirmation = build_matrix_fixture(
                tmp / "c", matrix_id="confirmation", variants=("A", "C"), blocks=3, seed=92, ratio_by_variant={"A": 1.0, "C": 1.05},
                correctness={"A": "PASS", "C": "PASS"},
            )
            code, res, _, _ = run_analysis_cli(analyze_args(primary, "--confirmation", str(confirmation)))
            analysis = res["analyses"][0]
            self.assertEqual(code, pa.EXIT_INVESTIGATE)
            self.assertTrue(analysis["raw_data_checks"]["failures"])
            issues = analysis["raw_data_checks"]["failures"][0]["issues"]
            self.assertIn("raw_metric_mismatch:avg_fps", issues)
            self.assertEqual(analysis["raw_data_checks"]["checked_attempts"], 11)
            self.assertTrue(any("raw-data verification failed" in r for r in analysis["reasons"]))
            self.assertTrue(any("raw_check_failed" in str(r) for r in analysis["reasons"]) or analysis["exclusions"]["by_reason"].get("raw_check_failed") == 1)
            # Tampered variant_applied config.
            def tamper_variant(attempt, launch, raw, raw_path):
                if launch["launch_index"] == 2:
                    attempt["variant_applied"]["arcgl_cfg"] = dict(attempt["variant_applied"]["arcgl_cfg"] or {}, safe_mode="1")

            primary2 = build_matrix_fixture(
                tmp / "p2", variants=("A", "C"), blocks=3, seed=93, ratio_by_variant={"A": 1.0, "C": 1.06},
                correctness={"A": "PASS", "C": "PASS"}, mutate_attempt=tamper_variant,
            )
            code, res, _, _ = run_analysis_cli(analyze_args(primary2, "--confirmation", str(confirmation)))
            analysis2 = res["analyses"][0]
            self.assertEqual(code, pa.EXIT_INVESTIGATE)
            issues2 = analysis2["raw_data_checks"]["failures"][0]["issues"]
            self.assertIn("variant_arcgl_cfg_mismatch", issues2)
            # Missing raw result file.
            primary3 = build_matrix_fixture(
                tmp / "p3", variants=("A", "C"), blocks=3, seed=94, ratio_by_variant={"A": 1.0, "C": 1.06},
                correctness={"A": "PASS", "C": "PASS"},
            )
            manifest3 = json.loads(primary3.read_text(encoding="utf-8"))
            target = manifest3["attempts"][0]["raw_result"]["path"]
            (primary3.parent / target).unlink()
            code, res, _, _ = run_analysis_cli(analyze_args(primary3, "--confirmation", str(confirmation)))
            analysis3 = res["analyses"][0]
            self.assertEqual(code, pa.EXIT_INVESTIGATE)
            self.assertIn("raw_result_file_missing", analysis3["raw_data_checks"]["failures"][0]["issues"])

    def test_multiple_scenarios_never_pooled_and_bonferroni_adjusted(self):
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            primary1 = build_matrix_fixture(
                tmp / "p1", matrix_id="p1", scenario="static_terrain", variants=("A", "C"), blocks=3, seed=101,
                ratio_by_variant={"A": 1.0, "C": 1.06}, correctness={"A": "PASS", "C": "PASS"},
            )
            primary2 = build_matrix_fixture(
                tmp / "p2", matrix_id="p2", scenario="rotation_360", options={"degrees_per_second": 90}, variants=("A", "C"), blocks=3, seed=102,
                ratio_by_variant={"A": 1.0, "C": 1.06}, correctness={"A": "PASS", "C": "PASS"},
            )
            conf1 = build_matrix_fixture(
                tmp / "c1", matrix_id="c1", scenario="static_terrain", variants=("A", "C"), blocks=3, seed=103,
                ratio_by_variant={"A": 1.0, "C": 1.05}, correctness={"A": "PASS", "C": "PASS"},
            )
            conf2 = build_matrix_fixture(
                tmp / "c2", matrix_id="c2", scenario="rotation_360", options={"degrees_per_second": 90}, variants=("A", "C"), blocks=3, seed=104,
                ratio_by_variant={"A": 1.0, "C": 1.05}, correctness={"A": "PASS", "C": "PASS"},
            )
            code, res, summary, err = run_analysis_cli(
                [str(primary1), str(primary2), "--confirmation", str(conf1), "--confirmation", str(conf2), "--format", "json", "--bootstrap-resamples", "100"]
            )
            self.assertEqual(code, pa.EXIT_KEEP, err)
            self.assertEqual(res["multiple_scenarios"]["primary_datasets"], 2)
            self.assertEqual(res["multiple_scenarios"]["hypotheses"], 2)
            self.assertFalse(res["multiple_scenarios"]["pooled"])
            self.assertAlmostEqual(res["thresholds"]["alpha_adjusted"], 0.025)
            self.assertEqual(len(res["analyses"]), 2)
            self.assertEqual([a["scenario"] for a in res["analyses"]], ["static_terrain", "rotation_360"])
            for analysis in res["analyses"]:
                self.assertEqual(analysis["metrics"]["avg_fps"]["n_pairs"], 6)
                self.assertAlmostEqual(analysis["metrics"]["avg_fps"]["ci_level"], 0.975)
                self.assertEqual(analysis["decision"], "KEEP")
            self.assertEqual(res["decisions"]["overall"], "KEEP")
            # Summary rendering includes both separate scenario sections and overall decision.
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                code_s = pa.main([str(primary1), str(primary2), "--confirmation", str(conf1), "--confirmation", str(conf2), "--format", "summary", "--bootstrap-resamples", "50"])
            self.assertEqual(code_s, pa.EXIT_KEEP)
            text = out.getvalue()
            self.assertIn("Scenario: static_terrain", text)
            self.assertIn("Scenario: rotation_360", text)
            self.assertIn("OVERALL DECISION: KEEP", text)
            # If one scenario is weak -> overall INVESTIGATE (no pooling to hide it).
            primary_weak = build_matrix_fixture(
                tmp / "p3", matrix_id="p3", scenario="water", variants=("A", "C"), blocks=3, seed=105,
                ratio_by_variant={"A": 1.0, "C": 1.01}, correctness={"A": "PASS", "C": "PASS"},
            )
            conf_weak = build_matrix_fixture(
                tmp / "c3", matrix_id="c3", scenario="water", variants=("A", "C"), blocks=3, seed=106,
                ratio_by_variant={"A": 1.0, "C": 1.01}, correctness={"A": "PASS", "C": "PASS"},
            )
            code, res, _, _ = run_analysis_cli(
                [str(primary1), str(primary_weak), "--confirmation", str(conf1), "--confirmation", str(conf_weak), "--format", "json", "--bootstrap-resamples", "50"]
            )
            self.assertEqual(code, pa.EXIT_INVESTIGATE)
            self.assertEqual(res["decisions"]["hypotheses"], ["KEEP", "INVESTIGATE"])
            # Bonferroni effect on CI: same noisy data has narrower unadjusted CI than adjusted.
            spec = next(m for m in pa.METRICS if m["primary"])
            pairs = [
                {"pair_index": i + 1, "block": (i + 2) // 2, "half": "first" if i % 2 == 0 else "second", "order": "baseline_first" if i % 2 == 0 else "candidate_first",
                 "baseline_launch_index": 2 * i + 1, "candidate_launch_index": 2 * i + 2,
                 "baseline_metrics": {"avg_fps": 130.0 * (1 + 0.01 * ((i % 3) - 1))},
                 "candidate_metrics": {"avg_fps": 130.0 * 1.045 * (1 + 0.012 * ((i % 3) - 1))}}
                for i in range(6)
            ]
            unadj = pa.analyze_metric(spec, pairs, alpha_adjusted=0.05, alpha_unadjusted=0.05, keep_threshold_pct=3.0, regression_threshold_pct=3.0, min_pairs=5, bootstrap_resamples=100, bootstrap_seed=1)
            adj = pa.analyze_metric(spec, pairs, alpha_adjusted=0.025, alpha_unadjusted=0.05, keep_threshold_pct=3.0, regression_threshold_pct=3.0, min_pairs=5, bootstrap_resamples=100, bootstrap_seed=1)
            self.assertLess(adj["improvement_pct_ci_low"], unadj["improvement_pct_ci_low"])
            self.assertGreater(adj["improvement_pct_ci_high"], unadj["improvement_pct_ci_high"])
            self.assertAlmostEqual(adj["improvement_pct_ci_low_unadjusted"], unadj["improvement_pct_ci_low"], places=9)

    def test_cli_errors_and_help(self):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = pa.main(["--help"])
        # argparse help raises SystemExit(0) which main converts to its code.
        self.assertEqual(code, 0)
        self.assertIn("exit codes: 0 KEEP", out.getvalue())
        with tempfile.TemporaryDirectory() as td:
            err = io.StringIO()
            with contextlib.redirect_stderr(err):
                code_missing = pa.main([str(Path(td) / "missing.json"), "--format", "json"])
            self.assertEqual(code_missing, pa.EXIT_ERROR)
            self.assertIn("manifest not found", err.getvalue())
            manifest = build_matrix_fixture(Path(td) / "m", variants=("A", "C"), blocks=1, seed=1)
            err = io.StringIO()
            with contextlib.redirect_stderr(err):
                code_bad_compare = pa.main([str(manifest), "--compare", "A:A", "--format", "json"])
            self.assertEqual(code_bad_compare, pa.EXIT_ERROR)
            bad = Path(td) / "bad.json"
            bad.write_text("{not json", encoding="utf-8")
            err = io.StringIO()
            with contextlib.redirect_stderr(err):
                code_bad_json = pa.main([str(bad), "--format", "json"])
            self.assertEqual(code_bad_json, pa.EXIT_ERROR)
            # Output-json writes the full document and exit code follows decision.
            out_json = Path(td) / "analysis.json"
            out, err = io.StringIO(), io.StringIO()
            with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                code_one_block = pa.main([str(manifest), "--format", "summary", "--output-json", str(out_json), "--bootstrap-resamples", "20"])
            self.assertEqual(code_one_block, pa.EXIT_INVESTIGATE)
            self.assertTrue(out_json.is_file())
            saved = json.loads(out_json.read_text(encoding="utf-8"))
            self.assertEqual(saved["schema"], "arcgl.ab.analysis.v1")
            self.assertEqual(saved["decisions"]["overall"], "INVESTIGATE")


if __name__ == "__main__":
    unittest.main(verbosity=2)
