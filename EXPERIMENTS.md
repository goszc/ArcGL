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
