---
name: Performance report
about: Report a reproducible performance issue or regression with benchmark evidence
title: "[performance] "
labels: performance
assignees: ''
---

## Problem / hypothesis
<!-- What is slow or regressing? State whether the bottleneck is confirmed or a hypothesis. -->

## Environment
- ArcGL commit / branch and comparison baseline commit:
- GPU + driver / GL strings (state if not B580; CI runners cannot validate B580 performance):
- Windows build, CPU, RAM:
- Minecraft / Fabric / LWJGL / Voxy / Sodium / Iris / shader pack versions:
- Resolution, render distance, LOD distances, Java memory, vsync/frame cap, background activity:
- ArcGL flags (`arcgl.cfg` / `ARCGL_*`), benchmark runner and diagnostics mod versions:

## Methodology
- Scenario(s) and deterministic seed / world / camera path:
- Warmup and measured duration:
- Clean measured runs per side (target: at least 5):
- Cache conditions (cold/warm shaders, pre-generated terrain):
- Metrics definition (avg FPS, 1% / 0.1% lows, frametime p50/p95/p99/p99.9, GPU/CPU timing, VRAM/RAM):

## Evidence
<!-- Raw data stays local under reports/local/. Paste sanitized comparator output or summary and reference raw paths. Screenshots only for visual correctness, never FPS extraction. -->

| Metric | Baseline | Candidate | Delta | Delta % | Status |
|---|---:|---:|---:|---:|---|
| avg FPS | | | | | |
| 1% low FPS | | | | | |
| 0.1% low FPS | | | | | |
| frametime p99 (ms) | | | | | |
| GPU time (ms) | | | | | |

- Correctness: PASS / FAIL / NOT REPORTED (evidence):
- Stability / crashes / GL errors:
- Variance (stddev / CV / run count):
- Raw results path (local, not committed):
- `compare_results.py` decision and output JSON:

## Setup comparability
<!-- Confirm GPU, driver, scenario, settings, and benchmark version match; list any differences. -->

## Acceptance thresholds and decision
<!-- Predeclared thresholds (default noise 3%): KEEP / REVERT / INVESTIGATE with reasoning. -->

## Risks and rollback
<!-- Risk of regression, correctness impact, flags to disable, restart/uninstall rollback. -->
