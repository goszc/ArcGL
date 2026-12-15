# Next Steps

_Updated 2026-12-15 after Gate C headless PASS and first microbenchmark/baseline groups._

1. **CI + MSVC artifact validation (active gate)**
   - Verify PR #15 CI: MSVC Debug/Release, CTest (hardware tests skip), Fabric diagnostics mod job, CodeQL.
   - Download MSVC Release `arcgl_gl.dll` artifact from the green run; run `arcgl_proxy_selftest.exe` on B580 with it; replace local diagnostic DLL and repeat a headless smoke run. Record artifact SHA-256 and commit SHA.
2. **Headless A/B alternated runs**
   - Run 5+ separate-launch alternated groups (native vs ArcGL workaround; Iris off and on) via `tools/run_benchmark.py`, same 1280x720 hidden profile, compare with `tools/compare_results.py`, record KEEP/REVERT/INVESTIGATE in EXPERIMENTS.md. Current non-alternated groups (EXP-0005) are confounded by warm-up order.
3. **Voxy #656 reproduction scope**
   - Installed Voxy 0.2.19-beta rendered equivalent captures natively and with ArcGL in the no-Iris lane; do not claim visual fix until a failing configuration is reproduced headlessly (e.g., isolate call-bound state / older user-supplied Voxy build only if license permits local use and without redistribution). Standalone driver defect remains confirmed (EXP-0001/0004).
4. **Benchmark scenarios A–L + external telemetry**
   - Use runner scenarios (`rotation_360`, `high_speed_flight`, `terrain_streaming`, `rapid_lod_changes`, static/large_lod/shader packs), PresentMon CSV capture and WPR/ETW correlation; separate diagnostic captures from clean measurements; 5 runs for important comparisons.
5. **Optional driver telemetry / depth visuals**
   - Raw hidden back-buffer `glReadPixels` and Voxy depth `glGetTexImage` crashed `igxe2hpgicd64.dll+0x60058`; keep disabled. Explore only safe Blaze3D render-target/depth-copy paths in a separate debug pass; never reintroduce crashing raw calls in routine tests.
6. **Packaging / dashboard / draft release**
   - Generate dashboard with real summaries (`tools/generate_dashboard.py`), sanitize, prepare draft v0.0.1 release with binaries/SHA-256/notices/rollback; publishing and public repo/upstream posts remain approval-gated.
7. **Approval-gated items**
   - Windows admin install of local MSVC Build Tools (optional now that CI provides MSVC build), driver updates, public upstream comments/issues (drafts ready in `reports/upstream-*.md`), public release.
