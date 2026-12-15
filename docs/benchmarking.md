# Benchmarking Methodology

## Principles

- Only real measurements from the actual B580 and isolated configurations.
- Never claim hardware validation without execution on B580 with verified vendor
  and renderer strings; reject GDI Generic, WARP, llvmpipe, SwiftShader.
- Separate diagnostic runs from clean measurements; warm up before measuring.
- At least five clean measured runs for important comparisons; report variance
  and raw data; keep raw files local and publish sanitized summaries tied to a
  commit SHA.
- No competing GPU benchmarks or duplicate game processes.
- Fixed resolution, settings, seed, camera path, Java memory, paths and cache
  conditions for A/B comparisons. Disable caps/VSync only in the test profile.

## Metrics

- Average FPS, median FPS, 1% lows and 0.1% lows. Initial definition: sort frame
  intervals ascending, mean FPS = N / sum(intervals); low FPS values are derived
  from the mean of the worst 1%/0.1% frames (implemented in analysis script and
  documented with rounding). Frametime percentiles p50/p95/p99/p99.9 and
  distribution/histogram.
- CPU/GPU frame timing, GPU busy/utilization when reliably available, VRAM/RAM,
  temperatures/clocks subject to telemetry availability, shader compilation
  counts/timings, streaming behavior, stutters, GL errors and crashes.
- PresentMon CSV/ETW for game runs; delayed GL timer queries for native
  microbenchmarks; `glFinish` avoided outside explicit sync tests.

## Matrix

| Config | Purpose |
|---|---|
| Vanilla (isolated copy) | baseline |
| Sodium | renderer baseline |
| Sodium + Voxy | primary target |
| Multiple LOD distances | scaling and streaming |
| Heavy terrain + deterministic camera path | stress / stutter capture |
| Iris/shaders when compatible | visual/performance compatibility |
| Extended soak | stability/leaks |

## Native microbenchmarks

`benchmarks/` provides standalone WGL x64 executables with hidden windows or
hardware-accelerated offscreen contexts. Every run prints vendor, renderer,
version, driver build and validates output data so silent no-ops are detected
rather than counted as performance. Workload sizes and cold/warm cache states
are recorded. GPU timer queries are collected asynchronously after workloads to
avoid perturbing submission timing.

## Analysis and artifacts

- Raw data: `reports/local/benchmarks/<timestamp>/` (git-ignored).
- Sanitized summaries: `reports/benchmarks/` and `reports/latest-summary.md`.
- Acceptance thresholds are predeclared per experiment based on baseline noise;
  regressions disable the optimization.
- Controlled paired headless A/B matrices and run-level statistics are
  specified in [paired-benchmarking.md](paired-benchmarking.md).
