# ArcGL Experiments

Each experiment records hypothesis, changed files, driver, settings, baseline and
candidate data, variance, correctness, stability and decision. Raw data lives in
`reports/local/experiments/` (not published).

## EXP-0001 — Reproduce DSA depth clear no-op on Intel Arc B580 / 32.0.101.8991

- **Date:** 2026-12-15 UTC
- **Hypothesis:** `glClearNamedFramebufferfv` silently fails on an Intel Windows
  driver for Voxy's reverse-Z depth framebuffer, leaving depth all zero; binding
  the FBO and using `glClearBufferfv` restores the clear.
- **Changed files:** `benchmarks/probe_dsa_clear.cpp` (new independent diagnostic).
- **Environment:** B580 12 GB, driver 32.0.101.8991, Windows 11 build 26300,
  native WGL hidden window, no game process competing.
- **Method:** Create `GL_DEPTH_COMPONENT24` target, pre-fill depth with
  `glClearBufferfv(0.25)`, then compare:
  1. bind FBO + `glClearBufferfv(1.0)`;
  2. named `glClearNamedFramebufferfv(fbo, GL_DEPTH, 0, 1.0)` with a different FBO bound;
  3. named clear while target FBO is bound.
  Read back with `glGetTextureImage` / `glGetTexImage` and classify 0 / 1 / middle.
  Matrix: GL 3.3 and 4.6 core × DSA-created immutable texture/FBO vs classic mutable objects.
- **Baseline / result:** all variants return `GL_NO_ERROR` and report
  `GL_FRAMEBUFFER_COMPLETE`. DSA-created immutable objects + named clear while
  unbound leave **all** samples at `0.25` (4096/4096 and 1,902,720/1,902,720).
  Binding + `glClearBufferfv`, named clear while bound, and classic objects all
  produce `1.0` in every sample.
- **Variance:** deterministic across the matrix; repeated across 64x64 and 1920x991.
- **Correctness:** existing reporter evidence (Voxy #656) matches; local probe
  confirms current driver 8991 still affected for DSA-created objects. The
  probe does not consume GL errors and checks `framebufferStatus=36053`.
- **Decision:** **CONFIRMED**. Implement a narrowly scoped named depth-clear
  workaround in ArcGL: only when enabled for matching hardware/profile, target is
  a non-zero valid framebuffer distinct from current draw FBO, clear through
  `glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target)` + `glClearBufferfv`, then
  restore the previous draw binding. Keep color/named paths untouched until tested.
  Open question: whether `glIsFramebuffer`/`glGetIntegerv` overhead matters;
  measure before/after and consider shadow state if justified.
- **Raw evidence (local only):** `reports/local/probe_dsa_3_3_1.json`,
  `reports/local/probe_dsa_3_3_0.json`, `reports/local/probe_dsa_4_6_1.json`,
  `reports/local/probe_dsa_4_6_0.json`.

## EXP-0002 — Headless-first ArcGL Diagnostics control and validation gate

- **Date:** 2026-12-15 UTC; **device/driver:** B580, 32.0.101.8991, Windows 11 26300.
- **Hypothesis/acceptance:** Minecraft 26.2 + Fabric + Voxy can run hidden, unfocused, unthrottled with real B580 OpenGL, direct render-target capture, GPU timer queries, automated world load/benchmark and graceful quit, without simulated input or visible window.
- **Changed files:** `integrations/minecraft/arcgl-diagnostics/**` (window/frame Mixins, HTTP server, Voxy inspector, benchmark manager, FramebufferCapture, session runtime), `tools/run_benchmark.py`, `tools/arcgl_diag.py`.
- **Method:** `python tools/run_benchmark.py --tag runner_smoke_headless --launch --quit --settle-seconds 22 --warmup-ms 3000 --duration-ms 4000 --camera=-2.4,110.0,244.9,180.0,15.0 --no-capture` (normal Prism, isolated `ArcGL Lab`, user-authorised account, `-Darcgl.headless=true -Darcgl.headless.width=1280 -Darcgl.headless.height=720`). Manual headless `headless_exp.py` adds `/framebuffer/capture` diagnostic pass.
- **Result:** PASS — window 1280x720, GLFW_VISIBLE=FALSE, FOCUSED=FALSE, ICONIFIED=FALSE, monitor 0, MainWindowHandle 0; Intel B580 GL 3.3.0 build 8991; Voxy 0.2.19-beta NormalRenderPipeline/MDICSectionRenderer ~9.2k geometry sections; capture 1.17 MB PNG non-black 0.954, 1631 sampled colors; 639 frames in 5 s, 127.38 avg FPS, 82.27/77.85 1%/0.1% lows, GPU timer 638 samples avg 6.74 ms; graceful quit exit 0; session file deleted.
- **Failed sub-experiments (documented/reverted):** (a) raw `glReadPixels` on hidden WGL back buffer at present crashed `igxe2hpgicd64.dll+0x60058` (`hs_err_pid14480.log`); (b) raw `glGetTexImage` on Voxy depthBoundingBuffer crashed same offset (`hs_err_pid21212.log`). Both paths removed/disabled; no TDR/security changes. Command-line Prism `--world` did not auto-join in hidden path; replaced by mod `/world/load`.
- **Decision:** **KEEP headless harness**, **REVERT raw depth/back-buffer readbacks**; continue with main render-target capture and metadata.

## EXP-0003 — Headless native vs ArcGL depth-clear workaround, Voxy no-Iris lane (single run)

- **Hypothesis:** ArcGL workaround restores Voxy reverse-Z distant terrain and has negligible overhead.
- **Settings:** isolated lab, 1280x720 hidden, renderDistance 8, simulation 8, Iris shaders off (`NormalRenderPipeline`, `isZero2One=true, isReverseZ=true`), Vsync off, cap 260, Dynamic FPS disabled, same camera (-2.4,110,244.9,yaw 180,pitch 15).
- **Data (single run each, NOT conclusive):** native (no ArcGL) avg 131.93 FPS / GPU 6.48 ms / frame p99 11.48 ms, 661 frames; ArcGL workaround auto avg 127.38 FPS / GPU 6.74 ms / frame p99 11.61 ms, 639 frames. Captures visually equivalent (clouds/time animation differ); mean RGB ~100.9/120.7/170.2 both; non-black 0.9544 both.
- **Observation:** standalone native probe confirms driver DSA bug on 8991, but installed Voxy 0.2.19-beta rendered equivalent captures natively in this lane; workaround adds ~3.4% avg FPS delta in this run (unpaired). Needs 5+ alternated runs before any overhead conclusion.
- **Decision:** **INVESTIGATE** with alternated runs; no performance claim from single run. Raw: `reports/local/steps/headless_*.json`.

## EXP-0004 — Native WGL microbenchmark matrix (Arc B580 / 32.0.101.8991)

- **Raw:** `reports/local/microbench/microbench_initial.json` (142 entries, 117 ok, 25 validation_failed, 0 skipped; single run, 15 samples per case, 300 ms GPU warmup).
- **Indirect draw:** in synthetic 1024/16384/65536-command loads, `glMultiDrawElementsIndirectCountARB` GPU elapsed time equals `glMultiDrawElementsIndirect` (e.g., 16384 commands: 79.16 µs vs 79.14 µs; 65536: 315.85 µs both). Difference is CPU submission: MDICount median ~2.1–3.0 µs/call (p95 50–90 µs) vs MDI 33–67 ns (p95 0.33–0.36 µs). Does **not** reproduce the 30 ms-class GPU cost reported in older driver 8425; no unsafe substitution implemented.
- **Driver/API negative finding:** passing a persistently mapped buffer as `GL_PARAMETER_BUFFER` to MDICount produced `GL_INVALID_OPERATION` and no rendered output; unmapped/PBO-style count buffers worked and validated pixels. Needs upstream/Intel review; ArcGL does not alter semantics.
- **Clear matrix:** all 24 `named_unbound_*` variants (GL 4.6/3.3 core, 64²/1024²/1920x1080, DSA/classic target configuration, default or other FBO bound) silently left depth at 0.25 with `GL_NO_ERROR`; bound named clear and bind+`glClearBufferfv` wrote 1.0. Classic-target divergence from the minimal probe is configuration-dependent and documented, not hidden.
- **Other medians:** state calls 6.7–36 ns; persistent map 16 MB ~2.97 ms; fence sync+delete 67.7 µs; explicit blocking fence wait ~490 µs; compute 64 MB 1.55 ms; shader compile 0.3–4.2 ms (no consistent cold penalty); texture alloc+upload 1024² ~2.0 µs CPU / ~70 µs GPU (DSA) and 6.49 µs CPU / ~260 µs GPU (2048²).
- **Decision:** KEEP microbenchmark suite as evidence tool; no performance workaround for MDICount on 8991.

## EXP-0005 — Headless no-Iris 5-run groups, native vs ArcGL workaround

- **Method:** `run_benchmark.py --launch --quit --runs 5 --settle-seconds 18 --warmup-ms 3000 --duration-ms 5000 --camera=-2.4,110.0,244.9,180.0,15.0`; one hidden 1280x720 process per group, all five runs sequential inside the process; groups **not alternated**.
- **Raw (local):** `reports/local/benchmarks/20261215-151730-baseline_native_headless/result.json`, `reports/local/benchmarks/20261215-151915-workaround_headless_noiris/result.json`; sanitized summary `reports/benchmarks/headless_noiris_5runs_20261215.json`.
- **Native (no ArcGL):** avg FPS mean 132.92 (sd 3.74, range 130.18–140.32); 1% low mean 92.99 (sd 3.90); 0.1% low mean 86.49; GPU avg mean 6.537 ms (sd 0.139); frame p99 mean 10.31 ms (sd 0.47).
- **ArcGL workaround:** avg FPS mean 143.37 (sd 5.78, range 135.91–150.95); 1% low mean 110.23 (sd 5.91); 0.1% low mean 104.22 (sd 10.40); GPU avg mean 6.082 ms (sd 0.202); frame p99 mean 8.79 ms (sd 0.35).
- **Correctness:** 5 captures per group (1280x720, non-black ~95.4%, opaque 1.0); native and workaround captures visually equivalent (clouds/time animation vary). ArcGL stats: 15,325/15,325 clear calls wrapped.
- **Confound / decision:** **INVESTIGATE** — workaround group ran later; runs trended upward in both groups (warm-up/clock/Voxy streaming), so the ~7.9% mean FPS difference cannot be attributed to ArcGL. Need alternated separate-launch runs before any KEEP/REVERT performance claim. Correctness of the wrapper was separately validated by proxy self-test.

## EXP-0006 — Paired separate-launch hidden A/B/C matrices after P0-A/P0-B (2026-12-15)

- **Predeclared policy:** `tools/paired_analysis.py`: KEEP requires correctness PASS on both sides, >=5 valid matched pairs, raw/setup/schedule checks, avg_fps point AND Bonferroni-adjusted paired-t CI lower > +3%, no secondary point regression beyond -3%, and an independent matching confirmation matrix with CI lower > 0; REVERT on correctness FAIL or CI-confirmed regression < -3%; otherwise INVESTIGATE.
- **Changed files:** merged PRs #20 (context-aware dispatch), #21 (DSA clear scope/counters), #22/#23 (paired runner/analysis). No performance flag was enabled; variants were A native OpenGL, B ArcGL safe/pass-through, C ArcGL Auto verified depth-fv workaround.
- **Artifacts:** candidate `arcgl_gl.dll` from PR #21 MSVC Release artifact (SHA-256 `C6DF63F21B6069BB0AA2880F46EE07ACC65ECCE9C12A548CAB3E2274AB83C5D3`); lab mod jar 0.1.0 before pass-telemetry deployment; hidden 1280x720; Iris shaders disabled; sound categories muted in isolated lab options for all runs after the confirmation matrix (confirmation ran before mute request); world `New World`, camera `-2.4,110.0,244.9,180.0,15.0`, render/sim distance 8, cap 260, VSync off.
- **Primary matrix `phase_p0_abc_primary`:** 3 mirrored randomized blocks (seed `2037975981`), 18 separate JVM launches (6 per variant), 30 s measurement / 3 s warmup / 15 s settle, 18/18 valid, 0 exclusions, lab restore OK, drift diagnostic -1.41% (no warning), raw files verified. Group means:
  - A native: 141.53 ± 9.90 avg FPS (122.84–151.38), 1% low 102.69, 0.1% low 81.27, frame avg 7.097 ms, p99 9.18 ms, GPU avg 6.172 ± 0.395 ms, render CPU 6.96 ms.
  - B safe/pass-through: 144.21 ± 8.44 avg FPS (130.95–157.38), 1% low 100.63, 0.1% low 83.57, frame avg 6.954 ms, p99 9.57 ms, GPU avg 6.058 ± 0.294 ms, render CPU 6.83 ms.
  - C workaround Auto: 145.44 ± 4.99 avg FPS (139.24–151.10), 1% low 104.57, 0.1% low 90.81, frame avg 6.883 ms, p99 9.03 ms, GPU avg 6.006 ± 0.200 ms, render CPU 6.76 ms.
  - Paired results (3 comparisons → 98.33% CI): A→B +1.96% (CI −10.03..+15.55), A→C **+2.93%** (CI **−5.21..+11.77**), B→C +0.95% (CI −4.78..+7.03); GPU avg A→C +2.64% (CI −4.33..+10.13); 0.1% low A→C +12.76% (CI −23.06..+65.25). All **INVESTIGATE**.
- **Confirmation matrix `phase_p0_ac_confirm`:** 3 mirrored blocks, 12 separate launches, A/C only, same protocol; 12/12 valid, 0 exclusions, restore OK. A 139.90 ± 7.65 avg FPS; C 153.46 ± 18.16 (one late C run 184.78 FPS, GPU 4.62 ms). Paired A→C +9.22% point, adjusted CI **−10.42..+33.16**, drift warning +14.17% predicted over sequence; `setup_mismatches: git_commit` (primary `c749ac3` vs confirmation `406f821`, because PR #24 docs/Java/analyzer merged between matrices while deployed DLL and mod jar remained unchanged); correctness NOT_REPORTED; outcome `not_confirmed`.
- **Decision:** **INVESTIGATE** (no KEEP/REVERT). The old +7.9% non-alternated difference is not reproduced as a statistically supported win; C point estimate is slightly positive but CI spans zero and confirmation is not confirmed. Correctness workaround remains justified by the driver defect, not by FPS. No performance flag is promoted.
- **Raw evidence (local):** `reports/local/ab_matrices/20261215-200055-phase_p0_abc_primary/manifest.json`, `reports/local/ab_matrices/20261215-202619-phase_p0_ac_confirm/manifest.json`, `reports/local/ab_combined_analysis.json`, `reports/local/primary_group_stats.json`, `reports/local/confirm_group_stats.json`.

## EXP-0007 — Frame-correlated Voxy pass telemetry on B580 (2026-12-15)

- **Hypothesis/acceptance:** PR #24 pass profiling must load its version-gated Voxy 0.2.19-beta hooks on the real B580, keep query drops/invalid samples zero, expose live `/passes` and per-job `result.passes`, write raw JSONL/CSV only at job finalize, and analyze pass costs with `tools/analyze_passes.py`; profiling overhead target is <2% mean frametime, otherwise label diagnostic-only.
- **Setup:** PR #24 CI mod jar SHA-256 `056083140D3A6BEE75A369C84953FEEF73F0F74CA131E691C517C004EF812DC0`, `pr21-release` DLL with Auto clear workaround, `-Darcgl.passes.mode=pass-timing+counters -Darcgl.passes.sample_every=4`, hidden 1280x720, audio categories muted in lab options, 12 s settle / 3 s warmup / 15 s measurement, deterministic camera, no capture. Run 1 benchmark `bench_316d39efbf584615`; live API run 2 benchmark `bench_5f95263612e6404b`.
- **Result run 1:** 2,394 frames, 159.46 avg FPS, 1% low 125.03, GPU avg 5.489 ms. `result.passes.available=true`, schema `arcgl.pass.summary.v1`, 17/17 hooks loaded, 16/17 passes observed (Iris-only `voxy.post_iris_depth` hooked but unobserved due shaders off), 6 explicit gaps; 599 sampled frames, 9,584 rows; 29,024 submitted = 29,024 completed markers, 14,512 resolved intervals, 0 dropped queries/invalid samples/frames, 0 in-flight/pending at finalize; whole-frame GPU 3,792 submitted / 3,791 completed / 0 dropped / 1,398 non-measure rejected / 1 pending. Raw export JSONL 4,356,883 B (9,584 rows) + CSV 1,505,879 B (599 counter rows).
- **Analyzer:** `tools/analyze_passes.py` exit 0; 9,584 rows, 599 frames, coverage 0.250, 0 filtered/dropped. Top exclusive GPU means (bootstrap 95% CI, share): `voxy.build_draw_calls` 2.585 ms [2.561, 2.617] (54.98%), `voxy.opaque_terrain` 1.077 [1.072, 1.084] (22.91%), `voxy.render_system` 0.362 [0.357, 0.367] (7.69%), `voxy.temporal` 0.271 [0.268, 0.274] (5.77%), `voxy.traversal_culling` 0.112, `voxy.hiz_build` 0.071, `voxy.post_ssao` 0.059, `voxy.translucent_terrain` 0.055 ms. Residual unattributed CPU mean 1.092 ms / GPU mean 0.845 ms; 0 negative residuals; 0 clamped components.
- **Anomaly/caveat:** `voxy.temporal` render-thread CPU wall mean 4.361 ms vs GPU mean 0.271 ms (inclusive wall may include sync/queue wait; candidate for a future P2 hypothesis, not proven); counters `active_sections` reported 0 while `geometry_section_count` constant 5,415 (reflect field semantics need review; do not use as visible-section count yet).
- **Live API run 2:** 2,286 frames, 152.30 avg FPS; `GET /passes` HTTP 200, schema `arcgl.pass.status.v1`, available=true, hooks_enabled=true, mode/sample_every/counters_enabled match config, 17 hooks, 6 gaps, live `recent_summary` populated; snapshot at capture: 43 sampled frames, 16 resolved samples, 32 markers, 0 dropped/invalid/pending.
- **Decision:** **KEEP pass telemetry as diagnostic feature** (default mode remains `frame-only`; no pass-derived optimization enabled). Hardware validation passed. Overhead characterization: see EXP-0008. Raw local: `reports/local/benchmarks/20261215-174345-pass_telemetry_b580/result.json`, `reports/local/pass_analysis_b580.json`, `reports/local/pass_api_live/passes_live.json`, lab raw under `ArcGL Lab/minecraft/arcgl-passes/`.

## EXP-0008 — Pass-profiling overhead diagnostic (short, 4 pairs)

- **Hypothesis/target:** `pass-timing+counters` (`sample_every=4`) should perturb mean frametime by <2% relative to `frame-only` (existing whole-frame GPU timing, no pass markers) on the B580.
- **Method:** local diagnostic (not protocol-valid 30–60 s windows): 8 separate hidden JVM launches in balanced ABBA+BAAB order = 4 matched pairs, 20 s measurement / 2 s warmup / 10 s settle, same `pr21-release` DLL + Auto clear workaround, mod jar from PR #24, 1280x720, 8 chunks, no Iris, audio muted. A = `frame-only`, B = `pass-timing+counters`, both with `sample_every=4` property present. All 8 launches valid; `passes.available=false` for A, `true` for B; lab mode toggled only in `instance.cfg`.
- **Records (avg FPS):** 1 A 152.79, 2 B 154.56, 3 B 156.19, 4 A 157.06, 5 B 147.38, 6 A 151.03, 7 A 162.42, 8 B 146.87. Raw under `reports/local/overhead_runs/` (`summary.json`, per-launch `result.json`).
- **Paired result (pass vs frame-only, log ratios, n=4, t95 df=3):** avg FPS geometric-mean ratio **0.97065 → −2.93%** (95% CI **−10.28%..+5.01%**); frame-time ratio **+3.02%** (95% CI **−4.77%..+11.46%**). Per-pair FPS changes: +1.15%, −0.55%, −2.42%, −9.57%.
- **Interpretation / decision:** point estimate shows a small possible penalty (~3% avg FPS) but the CI is too wide; **<2% overhead target is not demonstrated**. Keep pass profiling label diagnostic-only, default `frame-only`, and do not use pass timings for an optimization decision without a protocol-valid 30–60 s overhead run. No optimization flag or default mode changed.
- **Raw evidence (local):** `reports/local/overhead_runs/summary.json`, `reports/local/overhead_ab.log`.

## EXP-0016 — Visibility election at 720p

24 primary launches and 12 repeat launches. Auto to election gained 21.49% and 21.60%. Investigate rare stalls before promotion.

## EXP-0017 — Movement and shader pilots

Mixed flight results and cache imbalance prevent extrapolation. Keep exploratory results separate.

## EXP-0018 — Exact UHD visibility election

Two 12-launch series gained 191.52% and 179.04% against Auto. Visual and stability gates remain open. INVESTIGATE.

[Measurement details](reports/raster-validation-2026-12-16.md).
