#!/usr/bin/env python3
"""Synthetic tests for tools/analyze_passes.py (stdlib unittest, no Minecraft)."""
from __future__ import annotations

import csv
import importlib.util
import io
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOL = ROOT / "tools" / "analyze_passes.py"


def _load_tool():
    spec = importlib.util.spec_from_file_location("analyze_passes", TOOL)
    assert spec and spec.loader
    mod = importlib.util.module_from_spec(spec)
    sys.modules["analyze_passes"] = mod
    spec.loader.exec_module(mod)
    return mod


ap = _load_tool()


def sample_row(
    *,
    frame_id: int,
    sample_index: int | None,
    pass_name: str,
    pass_id: int,
    gpu_ns: int,
    cpu_ns: int,
    frame_period_ns: int = 8_000_000,
    frame_cpu_ns: int = 2_500_000,
    frame_gpu_ns: int | None = 5_500_000,
    parent_pass: str | None = None,
    parent_instance: int | None = None,
    instance: int = 0,
    depth: int = 0,
    benchmark_id: str | None = "bench_test1",
    scenario_id: str | None = "static_terrain",
    phase: str = "measure",
    phase_id: int = 20,
    context_id: int = 1,
) -> dict:
    return {
        "schema": "arcgl.pass.sample.v1",
        "frame_id": frame_id,
        "frame_sample_index": sample_index,
        "benchmark_id": benchmark_id,
        "scenario_id": scenario_id,
        "phase_id": phase_id,
        "phase": phase,
        "context_id": context_id,
        "pass": pass_name,
        "pass_id": pass_id,
        "parent_pass": parent_pass,
        "parent_instance": parent_instance,
        "instance": instance,
        "depth": depth,
        "gpu_ns": gpu_ns,
        "cpu_wall_ns": cpu_ns,
        "frame_period_ns": frame_period_ns,
        "frame_cpu_ns": frame_cpu_ns,
        "frame_gpu_ns": frame_gpu_ns,
    }


def meta_row(**overrides) -> dict:
    m = {
        "schema": "arcgl.pass.meta.v1",
        "benchmark_id": "bench_test1",
        "scenario_id": "static_terrain",
        "mode": "pass-timing",
        "sample_every": 4,
        "catalog_version": "arcgl.pass.catalog.v1",
        "target_voxy_version": "0.2.19-beta",
        "frames_recorded": 8,
        "frames_with_pass_rows": 2,
        "rows": 10,
        "counter_rows": 0,
        "rows_dropped_buffer_full": 0,
        "counter_rows_dropped_buffer_full": 0,
        "context_ids": [1],
        "query_stats": {
            "pass_timestamp_queries": {
                "pool_size": 512, "pool_ready": True, "free_queries": 500, "in_flight_queries": 0,
                "pending_frames": 0, "sampled_frames": 2, "empty_frames": 0, "submitted_frames": 2,
                "resolved_frames": 2, "dropped_frames": 0, "submitted_markers": 40,
                "completed_markers": 39, "dropped_queries": 1, "invalid_samples": 1,
                "resolved_samples": 10, "disabled_reason": None,
            },
            "whole_frame_gpu": {"submitted": 8, "completed": 7, "dropped_busy_slot": 1, "invalid": 0,
                                 "ignored_not_measure": 2, "pending_slots": 0, "available": True},
        },
        "hooks": {
            "voxy.viewport_setup": {"status": "hooked", "reason": None},
            "voxy.render_system": {"status": "hooked", "reason": None},
            "voxy.pipeline": {"status": "hooked", "reason": None},
            "voxy.opaque_terrain": {"status": "hooked", "reason": None},
            "voxy.build_draw_calls": {"status": "hooked", "reason": None},
            "voxy.translucent_terrain": {"status": "unavailable", "reason": "Voxy 0.2.19-beta missing target method(s)"},
        },
        "gaps": [
            {"surface": "voxy.gpu_statistics", "status": "unavailable", "reason": "Voxy statistics download path not enabled"}
        ],
    }
    m.update(overrides)
    return m


def write_jsonl(path: Path, records: list[dict]) -> None:
    with path.open("w", encoding="utf-8", newline="\n") as fh:
        for rec in records:
            fh.write(json.dumps(rec, separators=(",", ":")) + "\n")


class AnalyzePassesTests(unittest.TestCase):
    def test_nested_exclusive_residuals_filtering_and_coverage(self) -> None:
        rows = []
        # Frame 100 (sample index 4): render_system 5ms GPU / 2ms CPU; children pipeline 4ms/1.8ms,
        # pipeline children opaque 1ms/0.5ms and build 0.5ms/0.2ms.
        rows.append(sample_row(frame_id=100, sample_index=4, pass_name="voxy.viewport_setup", pass_id=1,
                               gpu_ns=50_000, cpu_ns=100_000))
        rows.append(sample_row(frame_id=100, sample_index=4, pass_name="voxy.render_system", pass_id=2,
                               gpu_ns=5_000_000, cpu_ns=2_000_000))
        rows.append(sample_row(frame_id=100, sample_index=4, pass_name="voxy.pipeline", pass_id=5,
                               gpu_ns=4_000_000, cpu_ns=1_800_000, parent_pass="voxy.render_system",
                               parent_instance=0, instance=0, depth=1))
        rows.append(sample_row(frame_id=100, sample_index=4, pass_name="voxy.opaque_terrain", pass_id=7,
                               gpu_ns=1_000_000, cpu_ns=500_000, parent_pass="voxy.pipeline",
                               parent_instance=0, instance=0, depth=2))
        rows.append(sample_row(frame_id=100, sample_index=4, pass_name="voxy.build_draw_calls", pass_id=12,
                               gpu_ns=500_000, cpu_ns=200_000, parent_pass="voxy.pipeline",
                               parent_instance=0, instance=0, depth=2))
        # Frame 104 (sample index 5): scaled x2 for most costs.
        rows.append(sample_row(frame_id=104, sample_index=5, pass_name="voxy.viewport_setup", pass_id=1,
                               gpu_ns=100_000, cpu_ns=200_000, frame_period_ns=10_000_000,
                               frame_cpu_ns=3_500_000, frame_gpu_ns=7_000_000))
        rows.append(sample_row(frame_id=104, sample_index=5, pass_name="voxy.render_system", pass_id=2,
                               gpu_ns=6_000_000, cpu_ns=3_000_000, frame_period_ns=10_000_000,
                               frame_cpu_ns=3_500_000, frame_gpu_ns=7_000_000))
        rows.append(sample_row(frame_id=104, sample_index=5, pass_name="voxy.pipeline", pass_id=5,
                               gpu_ns=4_500_000, cpu_ns=2_500_000, parent_pass="voxy.render_system",
                               parent_instance=0, instance=0, depth=1, frame_period_ns=10_000_000,
                               frame_cpu_ns=3_500_000, frame_gpu_ns=7_000_000))
        rows.append(sample_row(frame_id=104, sample_index=5, pass_name="voxy.opaque_terrain", pass_id=7,
                               gpu_ns=1_500_000, cpu_ns=700_000, parent_pass="voxy.pipeline",
                               parent_instance=0, instance=0, depth=2, frame_period_ns=10_000_000,
                               frame_cpu_ns=3_500_000, frame_gpu_ns=7_000_000))
        rows.append(sample_row(frame_id=104, sample_index=5, pass_name="voxy.build_draw_calls", pass_id=12,
                               gpu_ns=1_000_000, cpu_ns=400_000, parent_pass="voxy.pipeline",
                               parent_instance=0, instance=0, depth=2, frame_period_ns=10_000_000,
                               frame_cpu_ns=3_500_000, frame_gpu_ns=7_000_000))
        # Must be excluded by originating ids: warmup and previous benchmark run.
        rows.append(sample_row(frame_id=99, sample_index=None, pass_name="voxy.render_system", pass_id=2,
                               gpu_ns=99_000_000, cpu_ns=99_000_000, phase="warmup", phase_id=19))
        rows.append(sample_row(frame_id=98, sample_index=None, pass_name="voxy.render_system", pass_id=2,
                               gpu_ns=77_000_000, cpu_ns=77_000_000, benchmark_id="bench_previous", phase_id=18))
        records = [meta_row()] + rows
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "raw.jsonl"
            write_jsonl(path, records)
            data = ap.load_input(path)
            result = ap.analyze(data, benchmark_filter=None, bootstrap=200, seed=7)

        self.assertEqual(result["schema"], "arcgl.pass.analysis.v1")
        self.assertEqual(result["rows_analyzed"], 10)
        cov = result["coverage"]
        self.assertEqual(cov["rows_filtered_out"]["other_phase"], 1)
        self.assertEqual(cov["rows_filtered_out"]["other_benchmark_id"], 1)
        self.assertEqual(cov["dropped_queries"], 1)
        self.assertEqual(cov["invalid_samples"], 1)
        self.assertEqual(cov["frames_observed"], 2)
        self.assertEqual(cov["frames_recorded_in_job"], 8)
        self.assertAlmostEqual(cov["coverage_fraction"], 0.25)
        self.assertIn("voxy.translucent_terrain", [p["pass"] for p in cov["passes_not_observed"]])
        self.assertIn("voxy.gpu_statistics", [g["surface"] for g in cov["gaps"]])

        by_name = {p["pass"]: p for p in result["passes"]}
        pipeline = by_name["voxy.pipeline"]
        self.assertEqual(pipeline["samples"], 2)
        # Frame 100 exclusive = 4.0 - (1.0 + 0.5) = 2.5; frame 104 exclusive = 4.5 - (1.5 + 1.0) = 2.0.
        self.assertAlmostEqual(pipeline["exclusive_gpu_ms"]["mean"], 2.25, places=5)
        self.assertAlmostEqual(pipeline["gpu_ms"]["mean"], 4.25, places=5)
        rs = by_name["voxy.render_system"]
        # Frame 100: 5.0 - 4.0 = 1.0; frame 104: 6.0 - 4.5 = 1.5.
        self.assertAlmostEqual(rs["exclusive_gpu_ms"]["mean"], 1.25, places=5)
        opaque = by_name["voxy.opaque_terrain"]
        self.assertAlmostEqual(opaque["exclusive_gpu_ms"]["mean"], 1.25, places=5)
        # Unobserved pass from meta hooks is reported null, not zero.
        trans = by_name["voxy.translucent_terrain"]
        self.assertFalse(trans["observed"])
        self.assertIsNone(trans["gpu_ms"])
        self.assertEqual(trans["hook_status"], "unavailable")

        res = result["residuals"]
        # Frame 100: CPU residual = 2.5 - (0.1 + 2.0) = 0.4; GPU = 5.5 - (0.05 + 5.0) = 0.45.
        # Frame 104: CPU = 3.5 - (0.2 + 3.0) = 0.3; GPU = 7.0 - (0.1 + 6.0) = 0.9.
        self.assertAlmostEqual(res["unattributed_frame_cpu_ms"]["mean"], 0.35, places=5)
        self.assertAlmostEqual(res["unattributed_frame_gpu_ms"]["mean"], 0.675, places=5)
        self.assertEqual(res["negative_cpu_residual_frames"], 0)
        self.assertEqual(res["negative_gpu_residual_frames"], 0)
        self.assertEqual(res["clamped_exclusive_components"], 0)

        ranked_gpu = result["ranked_costs"]["gpu"]
        self.assertEqual(ranked_gpu[0]["pass"], "voxy.pipeline")
        self.assertEqual(ranked_gpu[0]["rank"], 1)
        top = ranked_gpu[0]
        self.assertIsNotNone(top["ci95_low_ms"])
        self.assertIsNotNone(top["ci95_high_ms"])
        self.assertLessEqual(top["ci95_low_ms"], top["estimate_mean_ms"] + 1e-9)
        self.assertGreaterEqual(top["ci95_high_ms"], top["estimate_mean_ms"] - 1e-9)
        self.assertAlmostEqual(top["estimate_mean_ms"], 2.25, places=5)

    def test_counters_and_csv_input(self) -> None:
        records = [
            meta_row(mode="pass-timing+counters", counter_rows=2),
            sample_row(frame_id=200, sample_index=1, pass_name="voxy.render_system", pass_id=2,
                       gpu_ns=2_000_000, cpu_ns=1_000_000),
            {
                "schema": "arcgl.pass.counters.v1",
                "frame_id": 200, "frame_sample_index": 1, "benchmark_id": "bench_test1",
                "scenario_id": "static_terrain", "phase_id": 20, "phase": "measure", "context_id": 1,
                "frame_period_ns": 8_000_000, "frame_cpu_ns": 2_500_000, "available": True,
                "unavailable_reason": None,
                "counters": {
                    "voxy_present": True, "active_sections": 9000, "geometry_section_count": 5400,
                    "geometry_max_section_count": 10000, "geometry_used_bytes": 1000,
                    "geometry_capacity_bytes": 2000, "node_manager_has_work": False,
                    "render_gen_tasks": 3, "model_processing": 0, "model_queues_empty": True,
                    "viewport_frame_id": 42, "viewport_width": 1280, "viewport_height": 720,
                },
            },
            {
                "schema": "arcgl.pass.counters.v1",
                "frame_id": 204, "frame_sample_index": 2, "benchmark_id": "bench_test1",
                "scenario_id": "static_terrain", "phase_id": 20, "phase": "measure", "context_id": 1,
                "frame_period_ns": 8_100_000, "frame_cpu_ns": 2_600_000, "available": False,
                "unavailable_reason": "Voxy render system not present",
                "counters": {
                    "voxy_present": None, "active_sections": None, "geometry_section_count": None,
                    "geometry_max_section_count": None, "geometry_used_bytes": None,
                    "geometry_capacity_bytes": None, "node_manager_has_work": None,
                    "render_gen_tasks": None, "model_processing": None, "model_queues_empty": None,
                    "viewport_frame_id": None, "viewport_width": None, "viewport_height": None,
                },
            },
        ]
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "raw.jsonl"
            write_jsonl(path, records)
            res = ap.analyze(ap.load_input(path), benchmark_filter=None, bootstrap=50, seed=1)
        counters = res["counters"]
        self.assertIsNotNone(counters)
        self.assertEqual(counters["observations"], 2)
        self.assertEqual(counters["available_observations"], 1)
        self.assertEqual(counters["metrics"]["active_sections"]["samples"], 1)
        self.assertAlmostEqual(counters["metrics"]["active_sections"]["mean"], 9000.0)
        self.assertEqual(counters["metrics"]["voxy_present"]["true_count"], 1)
        self.assertEqual(counters["metrics"]["voxy_present"]["false_count"], 0)
        self.assertAlmostEqual(counters["metrics"]["voxy_present"]["true_fraction"], 1.0)

        # CSV input (sample rows only, no meta).
        csv_path_rows = [
            sample_row(frame_id=300, sample_index=1, pass_name="voxy.viewport_setup", pass_id=1,
                       gpu_ns=100_000, cpu_ns=200_000, benchmark_id=None, phase="measure"),
            sample_row(frame_id=300, sample_index=1, pass_name="voxy.render_system", pass_id=2,
                       gpu_ns=1_000_000, cpu_ns=500_000, benchmark_id=None, phase="measure"),
        ]
        with tempfile.TemporaryDirectory() as td:
            csv_path = Path(td) / "raw.csv"
            with csv_path.open("w", encoding="utf-8", newline="") as fh:
                writer = csv.DictWriter(fh, fieldnames=ap.CSV_COLUMNS)
                writer.writeheader()
                for r in csv_path_rows:
                    writer.writerow({
                        k: ("" if r.get(k) is None else r.get(k))
                        for k in ap.CSV_COLUMNS
                    })
            csv_res = ap.analyze(ap.load_input(csv_path), benchmark_filter=None, bootstrap=20, seed=1)
        self.assertEqual(csv_res["input_format"], "csv")
        self.assertFalse(csv_res["coverage"]["meta_present"])
        self.assertEqual(csv_res["rows_analyzed"], 2)
        self.assertEqual(csv_res["frames_observed"], 1)

    def test_meta_only_zero_samples_is_valid(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "meta-only.jsonl"
            write_jsonl(path, [meta_row()])
            res = ap.analyze(ap.load_input(path), benchmark_filter=None, bootstrap=10, seed=1)
        self.assertEqual(res["rows_analyzed"], 0)
        self.assertEqual(res["frames_observed"], 0)
        self.assertIsNone(res["residuals"]["frame_cpu_ms"]["mean"])
        # Hook catalog from meta still exposes unobserved passes with null stats.
        self.assertTrue(any(not p["observed"] for p in res["passes"]))
        self.assertEqual(res["ranked_costs"]["gpu"], [])

    def test_cli_help_exit_codes_and_text_output(self) -> None:
        cp = subprocess.run([sys.executable, str(TOOL), "--help"], capture_output=True, text=True)
        self.assertEqual(cp.returncode, 0)
        self.assertIn("arcgl.pass.analysis.v1", cp.stdout)
        self.assertIn("exit codes", cp.stdout.lower())

        with tempfile.TemporaryDirectory() as td:
            td_path = Path(td)
            missing = subprocess.run([sys.executable, str(TOOL), str(td_path / "missing.jsonl")],
                                     capture_output=True, text=True)
            self.assertEqual(missing.returncode, 2)

            bad = td_path / "bad.jsonl"
            bad.write_text("{not json}\n", encoding="utf-8")
            malformed = subprocess.run([sys.executable, str(TOOL), str(bad)], capture_output=True, text=True)
            self.assertEqual(malformed.returncode, 2)

            usage = subprocess.run([sys.executable, str(TOOL), str(bad), "--bootstrap", "-1"],
                                   capture_output=True, text=True)
            self.assertEqual(usage.returncode, 4)

            good = td_path / "good.jsonl"
            write_jsonl(good, [
                meta_row(),
                sample_row(frame_id=400, sample_index=1, pass_name="voxy.render_system", pass_id=2,
                           gpu_ns=2_000_000, cpu_ns=1_000_000),
            ])
            out_json = td_path / "out" / "analysis.json"
            ok = subprocess.run(
                [sys.executable, str(TOOL), str(good), "--bootstrap", "25", "--seed", "3", "--out", str(out_json)],
                capture_output=True, text=True)
            self.assertEqual(ok.returncode, 0, msg=ok.stderr)
            payload = json.loads(ok.stdout)
            self.assertEqual(payload["schema"], "arcgl.pass.analysis.v1")
            self.assertTrue(out_json.exists())
            self.assertEqual(json.loads(out_json.read_text(encoding="utf-8"))["schema"], "arcgl.pass.analysis.v1")
            text = subprocess.run([sys.executable, str(TOOL), str(good), "--format", "text", "--top", "3"],
                                  capture_output=True, text=True)
            self.assertEqual(text.returncode, 0, msg=text.stderr)
            self.assertIn("Residual frame time", text.stdout)
            self.assertIn("voxy.render_system", text.stdout)


if __name__ == "__main__":
    unittest.main()
