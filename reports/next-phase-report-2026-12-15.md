# ArcGL Next Engineering Phase Report — P0/P1 Gates and New Minecraft Performance

**Date:** 2026-12-15 (UTC)  
**Repository:** https://github.com/goszc/ArcGL (public)  
**Validated integration branch:** `develop` (see PR/commit table below)  
**Hardware:** Windows 11 Pro build 26300, AMD Ryzen 7 5700X, 16 GB DDR4-3200, Intel Arc B580 12 GB, Intel driver **32.0.101.8991** (`igxe2hpgicd64.dll`)  
**Minecraft lane:** Minecraft 26.2, Fabric Loader 0.19.5, Fabric API 0.161.0+26.2, LWJGL 3.4.1, Sodium 0.9.1, Iris 1.11.2 (shaders disabled), Voxy 0.2.19-beta, `ArcGL Diagnostics` 0.1.0, hidden GLFW window 1280x720 (`GLFW_VISIBLE=false`, unfocused, uniconified), no screenshots/capture during measured runs.

> All performance figures below are measured local data from separate hidden-window Minecraft JVM launches on the B580. Raw run data stays local under ignored `reports/local/`; this report and the machine-readable summary `reports/benchmarks/next_phase_summary_20261215.json` contain sanitized summaries only. No fabricated values, no visible-window fallback, no software rendering and no driver/TDR modifications were used.

---

## 1. Executive summary

| Gate / workstream | Result | Evidence |
|---|---|---|
| Public repository hygiene (#18/#19) | **PASS** | Inventory sanitized (0 local paths/username/machine IDs in current tree); recursive sanitizer fixed; audit in `reports/public-exposure-audit.md`; historical exposure documented for owner-approved follow-up |
| P0-A context-aware WGL dispatch/lifecycle (#4/#5/#20) | **PASS** | Immutable per-context `HGLRC + generation` dispatch table; lifecycle hooks; fake-resolver isolation/handle-reuse/concurrency/thread-safety tests; MSVC CI + B580 proxy self-test/safe-mode PASS |
| P0-B DSA clear semantics/safety (#2/#12/#21) | **PASS** | Auto narrowed to verified `glClearNamedFramebufferfv(GL_DEPTH)` only; detailed repair/pass-through counters; 121-case differential matrix on B580 (79 conformant, 42 divergent); selftests On/Auto/safe-mode PASS |
| P1-A frame-correlated pass telemetry (#7/#8/#24) | **IMPLEMENTED; hardware validation below** | Frame/run/scenario/phase/context IDs; non-blocking `GL_TIMESTAMP` pass markers; version-gated fail-closed Voxy 0.2.19-beta Mixins; `/passes` API; end-of-run raw JSONL/CSV; analyzer + synthetic tests |
| P1-B paired headless benchmark runner (#1/#8/#22, fix #23) | **PASS** | Balanced separate-launch A/B/C runner with backup/restore, readiness gates and paired log-ratio t intervals; 21 synthetic tests; B580 primary matrix 18/18 valid, 0 exclusions |
| New Minecraft performance | **No >3% causal performance claim** | Paired primary A:B +1.96% (CI −10.03%..+15.55%), A:C +2.93% (CI −5.21%..+11.77%), B:C +0.95% (CI −4.78%..+7.03%); all **INVESTIGATE**; independent A:C confirmation +9.22% point, adjusted CI −10.42%..+33.16%, drift warning + `git_commit` mismatch → `not_confirmed` (§4.3) |
| P2 optimization flag experiment | **NOT_STARTED (intentional gate)** | No performance flag D was enabled because P0/P1 gates must pass first and no validated candidate flag exists yet |

**Key correctness result:** the Intel 8991 named-clear defect is broader than the original minimal probe suggested. With the target truly unbound, `glClearNamedFramebufferfv(GL_DEPTH)` silently no-ops for **both DSA immutable and classic mutable targets**, for D24/D32F/D24S8, at 64x64/1024x1024/1920x1080, with default or another FBO bound, and for 4x multisample renderbuffers. `glClearNamedFramebufferiv(GL_STENCIL)`, `glClearNamedFramebufferfi(GL_DEPTH_STENCIL)` and color clears pass natively. Auto repair is therefore intentionally limited to `fv + GL_DEPTH`; `iv`/`fi` are passed through.

**Key performance result:** under balanced, randomized, separate-JVM hidden launches, the verified correctness workaround shows a small favorable point estimate versus native OpenGL (+2.93% avg FPS) with a wide 98.33%-level paired CI (−5.21%..+11.77%); it does not meet the predeclared >3% KEEP threshold and is not a confirmed speedup. The independent A:C confirmation had a +9.22% point estimate but an adjusted CI of −10.42%..+33.16%, a drift warning (+14.17% predicted over sequence) and a `git_commit` metadata mismatch, so it was `not_confirmed`. The earlier +7.9% non-alternated 5-run difference was protocol-confounded; the new controlled design does not reproduce a proven performance win. Correctness remains the justification for the workaround.

---

## 2. Delivered engineering changes

| PR | Branch | Merge commit | Scope |
|---|---|---|---|
| #19 | `docs/public-repo-hygiene` | `52711a8` | Sanitize `reports/system_inventory.json`, fix `scripts/discover_system.ps1` recursive sanitizer, correct stale “private” docs, add `reports/public-exposure-audit.md` |
| #20 | `fix/context-dispatch-lifecycle` | `12929ba` | P0-A per-context dispatch/lifecycle manager, policy module, wrapper adapters, atomic `logOnce`, docs, unit/proxy tests |
| #22 | `feat/paired-headless-benchmarks` | `51825bf` | P1-B `tools/run_ab_matrix.py`, `tools/paired_analysis.py`, 21 synthetic tests, `docs/paired-benchmarking.md` |
| #21 | `fix/dsa-clear-semantics` | `ac2cfa2` | P0-B operation-specific clear gate, detailed counters, `benchmarks/probe_dsa_semantics.cpp`, selftests, docs |
| #23 | `fix/ab-runner-libname` | `c749ac3` | Fix double `-Dorg.lwjgl.opengl.libname=` prefix found during dry-run; strengthen synthetic assertion |
| #24 | `feat/voxy-pass-telemetry` | `406f821` | P1-A frame-correlated pass profiler, 11 version-gated Mixins, `/passes` endpoints, bounded pools, raw JSONL/CSV export, analyzer/tests/docs |

CI verified on the PR heads: MSVC Debug (x64), MSVC Release (x64), Fabric diagnostics mod (Gradle 9.8.2 / JDK 25). CodeQL remained pending/slow on the public repository and is not claimed green.

### 2.1 P0-A — context-aware WGL dispatch and lifecycle (#4/#5/#20)

- New `src/interception/context_dispatch.{h,cpp}`: immutable `ContextDispatchTable` per `(HGLRC, generation)` published via `std::shared_ptr<const>`; thread-local snapshot validated by manager id, handle and atomic mutation epoch; mutex only on cache miss/lifecycle transition.
- Per-context genuine pointers for `glClearNamedFramebufferfv/iv/fi`, separate ARB/core `glMultiDrawElementsIndirectCount*`, fallback clear helpers (`glIsFramebuffer`, `glGetIntegerv`, `glBindFramebuffer`, `glClearBuffer*`, `glCheckNamedFramebufferStatus`) and WGL extension lifecycle entry points; hardware probe per context.
- Lifecycle transitions (`wglCreateContext`, `wglDeleteContext`, `wglMakeCurrent`, `wglCreateContextAttribsARB`, `wglMakeContextCurrentARB/EXT`) notify the manager only after success; failed calls do not invalidate state; no-current lookups never poison later valid contexts; observed delete invalidates table/generation/hardware profile.
- `wglGetDefaultProcAddress` is never wrapped; genuine System32 fallback preserved. `logOnce` is synchronized. Stable WGL 1.1 System32 exports are cached separately from context-dependent GL pointers. `safe_mode` returns genuine pointers only.
- Documented residual limitation: GLFW calls System32 WGL directly for create/switch, so ArcGL cannot observe those events; current switches are still detected via cached `wglGetCurrentContext`, but an unobserved delete followed by reuse of the identical `HGLRC` value cannot be distinguished by identity alone.
- Wrappers invoked without a compatible current context/entry point fail safely, count `context_dispatch_unresolved_calls`, and never call a stale/null pointer.

### 2.2 P0-B — DSA named-clear scope, counters and differential matrix (#2/#12/#21)

- `clear_policy.*`: Auto repairs only when the exact GPU/driver profile is verified **and** the operation flag is verified. On B580/8991 only `verified_clear_named_fv_depth=true`; `iv`/`fi` are false and pass through under Auto. Explicit `On` remains the documented experimental force override; `Off`/`safe_mode` always bypass.
- `HardwareInfo` operation flags are independent (`verified_clear_named_fv_depth=true`, `verified_clear_named_iv_stencil=false`, `verified_clear_named_fi_depth_stencil=false`).
- Core `kGlStencil` bug found by P0-B (`0x0B90` instead of `0x1802`) was corrected during integration; clear layer keeps explicit local clear constants and unit tests assert them.
- Fallback validates before changing state and never calls `glGetError`: non-zero FBO, `glIsFramebuffer`, already-bound pass-through, complete-FBO status check via `glCheckNamedFramebufferStatus`, draw-binding save/restore; never touches scissor/masks/read binding; preserves pending application GL errors.
- Counters now separate total calls, actual repairs (`framebuffer_clear_calls`, `framebuffer_clear_repaired`, legacy `framebuffer_clear_wrapped` = repairs), total pass-through and per-reason pass-through (`disabled`, `unsupported_buffer`, `invalid_argument`, `unverified_profile`, `unverified_operation`, `zero_target`, `invalid_target`, `already_bound`, `incomplete_framebuffer`, `fallback_unavailable`, `missing_real`), plus `context_dispatch_unresolved_calls`.
- `benchmarks/probe_dsa_semantics.cpp`: 121-case native differential probe on B580/8991 (GL 4.6 core), 0 skipped, 0 setup errors. Summary:
  - `depth_fv_matrix`: 18 PASS (all bound) / **36 DIVERGENT (all unbound; silent no-op, `GL_NO_ERROR`, bindings preserved, depth stays 0.25)** across D24/D32F/D24S8 x DSA immutable/classic mutable x 64x64/1024x1024/1920x1080 x default/other FBO bound.
  - `depth_iv_matrix`: 18/18 PASS; `depth_fi_matrix`: 18/18 PASS; `color_fv_matrix`: 4/4 PASS.
  - 4x multisample D24: 2/2 DIVERGENT (silent no-op unbound).
  - Scissor/clamp: DIVERGENT (same dropped clear); depth mask=false PASS observationally only.
  - Invalid/deleted/unbound-generated names: 1282; invalid drawbuffer 1281; invalid buffer enum 1280; incomplete/depthless/zero-FBO cases match bound references; pre-existing error 1280 preserved.
- Probe exits cleanly with 77 when hardware GL is unavailable (fixed after CI failure on a runner without GPU); CMake test marks it skipped accordingly.

### 2.3 P1-A — frame-correlated pass telemetry (#7/#8/#24)

- Attribution identity captured at frame start and attached to every pending whole-frame GPU slot and pass capture: `frame_id`, `benchmark_id`, `scenario_id`, unique `phase_id` (`warmup`/`measure`/`live`), `context_id` (sequential mapping of current GLFW context, raw handle never exposed). Late results from warmup, live, prior job, other scenario or finalized job are rejected by ID; whole-frame GPU duration stores by originating `sampleIndex`, pairing frame period/CPU/GPU for the same frame.
- Pass timing uses `GL_TIMESTAMP` via `glQueryCounter` on sampled frames (`-Darcgl.passes.sample_every=N`, default 4), never nests `GL_TIME_ELAPSED`, never reads/rebinds Voxy/Iris queries. Per-context pool of 512 queries, bounded FIFO 16 captures, max 48 markers/frame, bounded live/job/counter buffers; results only read after `GL_QUERY_RESULT_AVAILABLE`; no `glFinish`, blocking waits, `glGetError` or GPU readbacks. Context change/loss drops pending captures and abandons the old pool; shutdown deletes own queries only if the original context is still current.
- Modes (`-Darcgl.passes.mode=`): `off`, `frame-only` (default, prior behavior), `pass-timing`, `pass-timing+counters` (CPU-observable Voxy queue/geometry snapshots via cached reflection; Voxy's own `RenderStatistics`/`GPUTiming` never enabled).
- 17 catalogued passes via 11 Voxy 0.2.19-beta Mixins / 16 methods, version-gated by an ASM descriptor-verifying plugin (fail-closed: absent/other Voxy version or changed descriptors skip mixins and report `version_gated_out`/`unavailable`). Hooks cover viewport/bounds/depth, depth-stencil setup, pipeline, opaque terrain, Hi-Z build, node update/clean, hierarchical traversal/culling, draw-call generation, temporal, post/SSAO/Iris depth, translucent terrain and finish/blit.
- Explicit gaps reported, never fabricated zero: `voxy.gpu_statistics` (would require Voxy GPU stats/download), `voxy.indirect_draw_counts` (would require readback), worker-thread geometry ingest times (CPU counters only), conditional Iris deferred translucency / outside-frame / one-off compile paths; unobserved passes keep `observed=false` and stats `null`.
- API/export: `GET /passes` (`arcgl.pass.status.v1`), `GET /jobs/{id}/passes` and `result.passes` (`arcgl.pass.summary.v1`), raw `<gameDir>/arcgl-passes/<benchmark_id>.jsonl` and `.csv` written only at job finalize on the finalization worker; API exposes relative filenames only. `tools/analyze_passes.py` (stdlib, `arcgl.pass.analysis.v1`) computes min/median/p95/p99/mean, coverage, residuals, dropped/invalid/pending query counters and bootstrap CIs for exclusive pass cost.

### 2.4 P1-B — balanced paired headless benchmarking and statistics (#1/#8/#22, fix #23)

- `tools/run_ab_matrix.py`: reuses existing hidden readiness/launch workflow. Variants: **A** native OpenGL (no ArcGL libname), **B** ArcGL provider safe/pass-through (`safe_mode=1`, workaround off, all flags 0), **C** ArcGL verified correctness workaround (`framebuffer_clear_workaround=auto|on`, flags off), **D** C + exactly one experimental flag (not used in this phase).
- Lab-only reversible switching of `JvmArgs` + complete `arcgl.cfg` next to the selected DLL, byte-for-byte backup/restore in `finally`; only `ArcGL Lab` accepted; other instances refused. Mirrored randomized blocks persisted with seed before first lab edit/launch; one measured run per fresh JVM launch; one active game process; orphan/session cleanup; readiness gates (hidden window, B580 renderer, Voxy loaded/render system, world/camera/settings match, GPU timer available, natural end).
- Primary protocol: 3 blocks x mirrored pairs (6 pairs per comparison), 30 s measurement window, 3 s warmup, 15 s settle, separate JVM launches, aggregate frame/GPU telemetry retained per launch (`arcgl.benchmark.run.v1`); per-frame raw arrays are not present in `arcgl.benchmark.result.v1` and are explicitly recorded `raw_per_frame_available=false`.
- `tools/paired_analysis.py`: pairs within block/half; geometric mean ratio / log improvement per metric; two-sided paired Student-t CI on run-level log ratios with Bonferroni adjustment across hypotheses; deterministic paired bootstrap sensitivity interval (not used for decisions); raw-file hash checks; setup mismatch checks; drift/order diagnostics; predeclared decision policy (`+3%` KEEP requires correctness PASS, >=5 valid pairs, raw/setup/schedule checks, point AND adjusted CI lower > +3%, no secondary point regression > -3%, plus independent matching confirmation with CI lower > 0; REVERT on correctness FAIL or CI-confirmed regression < -3%; otherwise INVESTIGATE).
- Runner bug found during dry-run and fixed in #23: full `-Dorg.lwjgl.opengl.libname=...` token was passed where a raw path was expected, producing a double prefix for B/C/D. Normalized to exactly one prefix; exact-token regression assertion added; synthetic tests 21/21 PASS; dry-run/smoke verified.

---

## 3. Hardware and CI validation evidence

1. **MSVC CI Release artifact for PR #21** (`arcgl-windows-x64-Release`, SHA-256 `C6DF63F21B6069BB0AA2880F46EE07ACC65ECCE9C12A548CAB3E2274AB83C5D3` for `arcgl_gl.dll`) executed locally on B580/8991:
   - `arcgl_unit_tests.exe` PASS (exit 0)
   - `arcgl_proxy_selftest.exe` (On) PASS (exit 0)
   - `arcgl_proxy_selftest.exe --safe-mode` PASS (exit 0)
2. **GCC 16.2 diagnostic build (integration worktree for PR #21, all 7 CTest entries)** PASS: unit, proxy self-test, proxy self-test safe-mode, clear-semantics self-test On/Auto/safe-mode, semantics probe.
3. **Semantics probe B580/8991:** 121 cases, 79 PASS / 42 DIVERGENT / 0 skipped / 0 setup errors (details §2.2).
4. **Runner smoke on B580** before the formal matrix: 4/4 valid short launches alternating A/B, exit 0, lab restore OK.
5. **Formal primary matrix B580:** 18/18 launches valid, 0 exclusions, 0 not-run; lab restore OK; all runs verified hidden window, `Intel(R) Arc(TM) B580 Graphics`, Voxy active, GPU timer available, natural end.

---

## 4. New Minecraft performance — paired hidden-window results

Protocol: world `New World`, scenario `static_terrain`, deterministic camera `-2.4,110.0,244.9,180.0,15.0`, render/simulation distance 8, FPS cap 260, VSync off, fullscreen off, Iris shaders disabled, 30 s measurement per launch, 3 s warmup, 15 s settle, release MSVC DLL from PR #21, mod 0.1.0 before pass-telemetry deployment. Primary matrix `phase_p0_abc_primary` (schedule seed `3965156792`, order `BCAACBBACCABABCCBA`, 3 mirrored blocks, order balanced). Analysis uses 3 comparisons → Bonferroni α_eff = 0.01667, two-sided 98.33% paired-t CI on run-level log ratios (6 pairs each).

### 4.1 Group summary (primary matrix, 6 separate launches per variant)

| Variant | Avg FPS mean ± SD (range) | Median FPS mean | 1% low FPS mean | 0.1% low FPS mean | Frame avg ms | Frame p99 ms mean | GPU avg ms mean ± SD | GPU p95 ms mean | GPU p99 ms mean | Render CPU avg ms |
|---|---|---:|---:|---:|---:|---:|---|---:|---:|---:|
| A native OpenGL | 141.53 ± 9.90 (122.84–151.38) | 143.39 | 102.69 | 81.27 | 7.097 | 9.18 | 6.172 ± 0.395 | 7.33 | 8.04 | 6.96 |
| B ArcGL safe/pass-through | 144.21 ± 8.44 (130.95–157.38) | 147.43 | 100.63 | 83.57 | 6.954 | 9.57 | 6.058 ± 0.294 | 7.45 | 8.19 | 6.83 |
| C ArcGL workaround Auto | 145.44 ± 4.99 (139.24–151.10) | 147.77 | 104.57 | 90.81 | 6.883 | 9.03 | 6.006 ± 0.200 | 7.13 | 7.78 | 6.76 |

Frames per run: A 4,247 ± 297; B 4,328 ± 253; C 4,364 ± 150. Measured elapsed per run 33.00–33.01 s (includes warmup/finalization boundaries reported by the mod) with 30 s requested measurement window. All runs were valid and `ended_naturally=true`. (`Frame avg ms` is the mean of per-run `frame_time_avg_ms`; avg FPS is computed from the same period samples, so `1000/avg_fps` differs slightly from the arithmetic mean frame time.)

### 4.2 Paired comparisons (primary matrix)

| Comparison | Metric | n pairs | Improvement % | 98.33% CI low | 98.33% CI high | Bootstrap 98.33% low..high | Decision |
|---|---|---:|---:|---:|---:|---|---|
| A → B | avg_fps (primary) | 6 | +1.96 | −10.03 | +15.55 | −5.12..+10.40 | INVESTIGATE |
| A → B | 1% low FPS | 6 | −2.71 | −28.14 | +31.71 | −21.02..+13.00 | uncertain |
| A → B | 0.1% low FPS | 6 | +2.67 | −35.35 | +63.03 | −20.50..+36.96 | uncertain |
| A → B | frame p99 ms | 6 | −3.43 | −27.42 | +28.49 | −21.41..+11.11 | uncertain |
| A → B | GPU avg ms | 6 | +1.81 | −9.43 | +14.45 | −4.81..+10.03 | uncertain |
| A → C | avg_fps (primary) | 6 | +2.93 | −5.21 | +11.77 | −1.15..+8.65 | INVESTIGATE |
| A → C | 1% low FPS | 6 | +2.11 | −15.30 | +23.10 | −9.00..+14.76 | uncertain |
| A → C | 0.1% low FPS | 6 | +12.76 | −23.06 | +65.25 | −10.05..+42.25 | uncertain |
| A → C | frame p99 ms | 6 | +1.24 | −13.51 | +18.51 | −7.46..+12.09 | uncertain |
| A → C | GPU avg ms | 6 | +2.64 | −4.33 | +10.13 | −1.54..+7.39 | uncertain |
| A → C | render CPU avg ms | 6 | +2.90 | −4.93 | +11.38 | −1.11..+8.64 | uncertain |
| B → C | avg_fps (primary) | 6 | +0.95 | −4.78 | +7.03 | −2.61..+4.45 | INVESTIGATE |
| B → C | 1% low FPS | 6 | +4.96 | −10.43 | +22.99 | −3.10..+15.45 | uncertain |
| B → C | 0.1% low FPS | 6 | +9.83 | −3.86 | +25.48 | +0.62..+18.45 | uncertain |
| B → C | frame p99 ms | 6 | +4.84 | −11.87 | +24.71 | −3.39..+18.67 | uncertain |
| B → C | GPU avg ms | 6 | +0.82 | −4.68 | +6.64 | −2.92..+3.97 | uncertain |

- Schedule/order balanced in all comparisons; drift diagnostic −1.41% predicted over sequence (no warning); 18/18 raw result files verified; 0 exclusions; no setup mismatch affecting pairing (all launches from the same lab/world/camera/settings/DLL/mod set).
- **Decision: INVESTIGATE for A:B, A:C and B:C.** No comparison reaches the predeclared +3% point-and-CI-lower threshold; secondary-tail intervals are wide. The point estimates are directionally favorable to C (workaround) but not statistically established at the chosen threshold and sample size. Correctness PASS is required before any KEEP; with the observed CIs the decision would still be INVESTIGATE on performance grounds.

### 4.3 Confirmation matrix A:C (independent, separate launches)

Matrix `phase_p0_ac_confirm`: 12 separate hidden JVM launches, 3 mirrored blocks, 6 A/C pairs, 30 s measurement / 3 s warmup / 15 s settle; 12/12 valid, 0 exclusions, lab restore OK.

| Variant | Avg FPS mean ± SD (range) | Median FPS mean | 1% low FPS mean | 0.1% low FPS mean | Frame avg ms | Frame p99 ms mean | GPU avg ms mean ± SD | Render CPU avg ms |
|---|---|---:|---:|---:|---:|---:|---|---:|
| A native OpenGL | 139.90 ± 7.65 (132.16–152.21) | 142.23 | 99.51 | 87.22 | 7.165 | 9.57 | 6.254 ± 0.271 | 7.02 |
| C ArcGL workaround Auto | 153.46 ± 18.16 (139.12–184.78) | 156.82 | 103.11 | 85.14 | 6.587 | 9.10 | 5.698 ± 0.639 | 6.45 |

- Paired A→C confirmation result: **+9.22% avg FPS point estimate**, adjusted paired-t CI **−10.42%..+33.16%** (n=6). The interval crosses zero and is wide; it does **not** satisfy the positive-effect confirmation requirement (CI lower > 0).
- Confirmation diagnostics: schedule/order balanced (3 A-first / 3 C-first); drift warning (predicted +14.17% change across the sequence, one late C run at 184.78 FPS with GPU avg 4.62 ms pulls the second half up); raw files verified; 0 exclusions.
- **Setup attribute mismatch:** primary matrix recorded `git_commit` `c749ac3`, confirmation recorded `406f821` because PR #24 (Java mod/docs/analyzer) was merged into `develop` between the two matrices. The deployed DLL (`pr21-release` SHA-256 `C6DF63F2…83C5D3`) and the deployed lab mod jar (0.1.0, pre-pass build) were unchanged; the C++/Java render path was identical. The analysis policy nevertheless conservatively marks `git_commit` as mismatched and the confirmation `not_confirmed`.
- Confirmation correctness was not reported as PASS; combined with the primary point estimate below +3% and confirmation CI lower < 0, the overall decision remains **INVESTIGATE**. No KEEP/REVERT performance decision is claimed.

---

## 5. Comparison with the previous version (earlier report on `015cbfb`)

The previous report (`reports/performance-report-2026-12-15.md`, before PRs #19–#24) measured two **sequential, non-alternated, in-process 5-run groups** and an MSVC Release smoke run:

| Previous result (earlier report) | Avg FPS mean ± SD | 1% low mean | 0.1% low mean | Frame avg ms | Frame p99 ms | GPU avg ms ± SD |
|---|---:|---:|---:|---:|---:|---|
| Native (no ArcGL), 5 runs | 132.92 ± 3.74 | 92.99 | 86.49 | 7.529 | 10.305 | 6.537 ± 0.139 |
| ArcGL workaround Auto (pre-P0/P1 code), 5 runs | 143.37 ± 5.78 | 110.23 | 104.22 | 6.986 | 8.788 | 6.082 ± 0.202 |
| MSVC Release smoke (single run) | 138.92 | 103.29 | — | 7.198 | 9.297 | 6.270 |

Comparison with the new controlled paired data:

| Aspect | Previous (`015cbfb` report) | New (this phase) |
|---|---|---|
| Design | 2 groups x 5 sequential in-process runs, not alternated | 3 variants x 6 separate JVM launches in mirrored randomized blocks (primary) + independent confirmation matrix; one run per launch |
| Native vs ArcGL difference | +7.9% point avg FPS for later ArcGL group; explicitly labeled **INVESTIGATE** because groups were not alternated and drifted upward | A→C point estimate **+2.93%** with 98.33% CI **−5.21%..+11.77%**; A→B +1.96% CI −10.03%..+15.55%; B→C +0.95% CI −4.78%..+7.03% (primary) |
| Correctness scope | Named clear wrappers intercepted all `fv/iv/fi` under applicable config; process-global real pointers; earlier probe under-detected classic mutable unbound cases | Auto repairs only verified `fv + GL_DEPTH`; `iv/fi` pass natively; per-context dispatch tables; 121-case matrix documents 36 unbound fv failures (plus multisample/scissor/clamp) and native `iv/fi/color` pass |
| Absolute FPS | Native 132.92 ± 3.74; ArcGL 143.37 ± 5.78; smoke 138.92 | Primary: A 141.53 ± 9.90; B 144.21 ± 8.44; C 145.44 ± 4.99 (ranges/mins/maxes in §4.1) |
| Tail behavior | Native p99 10.305 ms / 1% low 92.99; ArcGL p99 8.788 ms / 1% low 110.23 | A p99 9.18 ms / 1% low 102.69; C p99 9.03 ms / 1% low 104.57; wide paired CIs mean no tail superiority claim |
| What can be concluded | Unresolved difference, not a win | No proven >3% win from the workaround; small favorable point estimate and overlapping intervals are consistent with near-neutral performance plus run-to-run variance. Absolute group values differ from the earlier report partly because of protocol/session drift, so cross-report absolute deltas are descriptive only, not causal. |

The old pre-P0 code is not run as a second DLL in this matrix; this section compares the new controlled measurements against the previous report's recorded numbers and documents the protocol upgrade that makes the old causal interpretation untenable. Correctness/API improvements (P0-A/P0-B) are validated independently of FPS.

---

## 6. Per-pass Voxy telemetry validation on B580

**Setup:** mod jar built by CI for PR #24 (`arcgl-diagnostics-0.1.0.jar`, SHA-256 `05608314…12DC0`), candidate DLL `pr21-release` (P0-A + P0-B), variant behavior `safe_mode=0` + `framebuffer_clear_workaround=auto` (verified `fv + GL_DEPTH` repair), hidden 1280x720, sound categories muted in the isolated lab `options.txt`, no capture. Launch 1: `-Darcgl.passes.mode=pass-timing+counters -Darcgl.passes.sample_every=4`, 12 s settle, 3 s warmup, 15 s measurement, deterministic camera, benchmark `bench_316d39efbf584615`.

**Launch 1 result:** 2,394 frames, avg **159.46 FPS**, 1% low 125.03 FPS, GPU avg **5.489 ms**; `result.passes.available=true`, schema `arcgl.pass.summary.v1`, mode `pass-timing+counters`. 17/17 Voxy pass Mixins/hooks compiled and loaded; **16/17 passes observed** on the no-Iris lane; `voxy.post_iris_depth` is hooked but unobserved because Iris shaders were disabled (reported `hook_status="hooked"`, not a fabricated zero). Six explicit gaps remain unavailable/null as documented (`voxy.gpu_statistics`, `voxy.indirect_draw_counts`, `voxy.worker_thread_geometry_ingest`, conditional `voxy.iris_deferred_translucency`, `voxy.outside_frame_hook`, `voxy.one_off_compile_alloc`).

**Attribution and query health (launch 1):**

- Pass job: 9,584 pass rows, 599 sampled frames (sample_every=4), 2,394 total frames in job, 598 frames with resolved whole-frame GPU, 948 sampled frames attempted, 41 empty frames, 907 frames submitted/resolved.
- `GL_TIMESTAMP` pass pool: 512 queries ready, 29,024 submitted markers = 29,024 completed markers = 14,512 resolved START/END intervals, **0 dropped queries, 0 invalid samples, 0 dropped frames, 0 dropped by marker cap/pool/in-flight limit, 0 context-change drops**, 0 in-flight/pending at finalization; `context_changes=1`.
- Whole-frame GPU pool: 3,792 submitted, 3,791 completed, 0 dropped busy slots, 0 dropped context changes, 0 invalid, 1,398 warmup/live samples rejected by originating ID (`ignored_not_measure`), 1 pending slot at end. No `glFinish`, blocking wait, `glGetError` or readback occurred.

**Raw export and analyzer:** finalization wrote `bench_316d39efbf584615.jsonl` (4,356,883 bytes, 9,584 rows) and `.csv` (1,505,879 bytes, 599 counter rows) under the isolated game directory `arcgl-passes/`. `python tools/analyze_passes.py <raw.jsonl> --format text --top 8 --bootstrap 200 --out ...` exited 0: 9,584 rows analyzed, 599 frames, coverage fraction 0.250 (= 1/sample_every), 0 rows filtered from other benchmark/phase, 0 drops/invalid/pending.

**Per-pass cost summary (ms per invocation; inclusive GPU mean/p95, estimated exclusive GPU mean, CPU wall mean):**

| Pass | Samples | GPU mean | GPU p95 | Exclusive GPU mean | Exclusive GPU median | CPU wall mean |
|---|---:|---:|---:|---:|---:|---:|
| `voxy.build_draw_calls` | 599 | 2.5854 | 3.2394 | **2.5854** | 2.5672 | 0.0716 |
| `voxy.opaque_terrain` | 599 | 1.0775 | 1.2156 | **1.0775** | 1.0513 | 0.2112 |
| `voxy.render_system` | 599 | 4.7015 | 5.4105 | 0.3617 | 0.3583 | 5.0790 |
| `voxy.pipeline` | 599 | 4.3057 | 4.9914 | 0.0265 | 0.0243 | 4.9370 |
| `voxy.temporal` | 599 | 0.2713 | 0.3405 | **0.2713** | 0.2653 | **4.3613** |
| `voxy.traversal_culling` | 599 | 0.1118 | 0.1183 | 0.1118 | 0.1101 | 0.0727 |
| `voxy.hiz_build` | 599 | 0.0715 | 0.0756 | 0.0715 | 0.0707 | 0.0067 |
| `voxy.post_ssao` | 599 | 0.0585 | 0.0627 | 0.0585 | 0.0581 | 0.0043 |
| `voxy.translucent_terrain` | 599 | 0.0551 | 0.0585 | 0.0551 | 0.0542 | 0.0880 |
| `voxy.bounds_render` | 599 | 0.0341 | 0.0358 | 0.0329 | 0.0319 | 0.0195 |
| `voxy.finish_blit` | 599 | 0.0230 | 0.0246 | 0.0230 | 0.0228 | 0.0051 |
| `voxy.depth_stencil_setup` | 599 | 0.0227 | 0.0242 | 0.0227 | 0.0225 | 0.0027 |
| `voxy.viewport_setup` | 599 | 0.0014 | 0.0015 | 0.0014 | 0.0014 | 0.0061 |
| `voxy.depth_clear` | 599 | 0.0012 | 0.0013 | 0.0012 | 0.0012 | 0.0057 |
| `voxy.node_update` | 599 | 0.0012 | 0.0013 | 0.0012 | 0.0012 | 0.0003 |
| `voxy.node_cleaner` | 599 | 0.0012 | 0.0013 | 0.0012 | 0.0012 | 0.0003 |
| `voxy.post_iris_depth` | 0 | — | — | — | — | — |

- Analyzer top-8 exclusive GPU ranking (95% bootstrap CI over sampled frames): `build_draw_calls` 2.585 ms [2.561, 2.617] (54.98% share of attributed exclusive pass GPU), `opaque_terrain` 1.077 [1.072, 1.084] (22.91%), `render_system` 0.362 [0.357, 0.367] (7.69%), `temporal` 0.271 [0.268, 0.274] (5.77%), `traversal_culling` 0.112 [0.110, 0.114] (2.38%), `hiz_build` 0.071 [0.071, 0.072] (1.52%), `post_ssao` 0.059 [0.058, 0.059] (1.24%), `translucent_terrain` 0.055 [0.055, 0.056] (1.17%).
- Residual frame accounting (sampled frames): frame CPU mean 6.177 ms (median 6.142, p99 7.582); unattributed CPU mean 1.092 ms (median 1.072, p99 1.490); frame GPU mean 5.547 ms (median 5.459, p99 7.078); unattributed GPU mean 0.845 ms (median 0.726, p99 1.849); 0 negative residual frames; 0 clamped exclusive components. Residual includes non-Voxy engine work, gaps and uninstrumented Voxy work and is not attributed to any pass.
- Counters (`pass-timing+counters`, 599/599 observations available): `geometry_section_count` constant 5,415; `voxy_present` true 599/599; `active_sections` reported 0 across samples despite geometry sections being present — the reflection field semantics for `active_sections` need review before using it as a visible/culled-section metric; treat it as a diagnostic gap, not as proof of zero active sections. CPU-side queue fields are collected without GPU readback; worker-thread timings remain unavailable.
- **Interpretation:** pass telemetry is functional on the real B580/Voxy 0.2.19-beta lane, with zero dropped/invalid query samples in this run. Dominant measured Voxy GPU costs are draw-call generation compute (`build_draw_calls`) and opaque terrain rendering; temporal pass GPU is small while its render-thread CPU wall time is unexpectedly high (4.36 ms mean vs 0.27 ms GPU). CPU wall time is inclusive render-thread wall time and may include synchronization/queue waiting; this is a diagnostic signal for a future P2 one-hypothesis experiment, not a confirmed bottleneck yet. Pass numbers are diagnostic-only until overhead is characterized and more scenarios are sampled.

**Live API check (launch 2):** a second hidden launch (`pass_api_live`, benchmark `bench_5f95263612e6404b`, 2,286 frames, avg 152.30 FPS) verified `GET /passes` returns HTTP 200 schema `arcgl.pass.status.v1`, `mode=pass-timing+counters`, `available=true`, `hooks_enabled=true`, `sample_every=4`, `counters_enabled=true`, 17 hooks, 6 gaps, and live `recent_summary` (`arcgl.pass.summary.v1`) with nonzero sampled rows; captured snapshot had 43 sampled frames, 16 resolved samples, 32 submitted markers, 0 dropped queries, 0 invalid samples, 0 pending frames. `GET /jobs/{id}/passes` and `result.passes` are the same summary object already verified in launch 1.

**Overhead characterization (short diagnostic, EXP-0008):** the mod summary reports `overhead.measured=false`; it is intentionally sampled/diagnostic until measured. A short local diagnostic compared `frame-only` (existing whole-frame GPU timing, pass capture disabled) against `pass-timing+counters` (`sample_every=4`) in 8 separate hidden launches in balanced ABBA+BAAB order (4 pairs, 20 s measurement / 2 s warmup / 10 s settle, same candidate DLL/config, 1280x720, audio muted). All 8 launches were valid; pass summary `available=false` for frame-only runs and `true` for pass-timing+counters runs. Geometric mean pass/frame-only avg FPS ratio = **0.97065 → −2.93%** (paired 95% CI **−10.28%..+5.01%**, n=4 pairs); frame-time ratio **+3.02%** (95% CI −4.77%..+11.46%). The point estimate suggests a possible ~3% average-FPS penalty in this lane, with a wide interval that includes both zero and larger overhead; **the <2% overhead target is NOT demonstrated**. Because this was a short 20 s diagnostic (not the protocol-valid 30–60 s window with ≥5 pairs), it is labeled diagnostic-only; keep default `-Darcgl.passes.mode=frame-only`, treat pass-timing runs as diagnostic, and run a protocol-valid overhead comparison before using pass numbers for optimization decisions.

---

## 7. Risks, limitations and unverified items

- **Public repository history:** current tree is sanitized, but historical commits still contain old local tool paths/username and generic installation examples from before PR #19. No credentials/secrets were found. Removing history requires owner approval (filter-repo/BFG + GitHub cache purge); not performed. Repository is public with branch protection/secret scanning currently disabled (repo settings not changed).
- **WGL lifecycle observation blind spot:** GLFW bypasses proxy exports for create/switch via System32; current context switches are detected by `wglGetCurrentContext`, but unobserved delete + identical `HGLRC` handle reuse can retain an old table until an observed lifecycle event. Documented in `docs/context-dispatch.md`.
- **Driver defect scope:** probe validates content only through safe texture readbacks on probe-created textures; default-framebuffer content and back-buffer `glReadPixels` remain prohibited on driver 8991 (`igxe2hpgicd64.dll+0x60058`). Depth-mask=false case is observationally limited. Multisample matrix covers 4x D24 renderbuffers only.
- **Statistical power:** 6 pairs per comparison; paired-t assumes approximate normality of log ratios and is sensitive to outliers/streaming spikes; bootstrap is sensitivity only, not decision. Results apply to the tested hidden 1280x720 static_terrain lane, not all scenes/resolutions/shader packs.
- **Raw per-frame arrays:** `arcgl.benchmark.result.v1` exposes aggregate frame/GPU statistics and sample counts; per-frame arrays are not retained by the current mod schema (`raw_per_frame_available=false`); raw per-launch `result.json` files are retained locally.
- **Pass telemetry:** Voxy GPU statistics/active indirect draw counts are not collected (would require readback/download); worker-thread ingest is CPU counters only; unobserved conditional passes remain null/unavailable. Overhead validation result is recorded in §6.
- **CI:** CodeQL check remains pending/slow on GitHub; MSVC Debug/Release and Fabric builds are green. Cloud CI cannot prove B580 behavior; all hardware claims come from local serial B580 runs.
- **Experimental performance flag D** was intentionally not enabled/tested in this phase; no performance optimization is promoted.

---

## 8. Rollback

- Set `safe_mode=1` in `arcgl.cfg` next to the DLL and restart → proxy returns genuine pointers only (no clear repair, no indirect wrappers).
- Or set `framebuffer_clear_workaround=off` for pass-through of named clears while keeping provider loaded.
- For pass telemetry: keep default `-Darcgl.passes.mode=frame-only` (or `off`); remove Voxy pass Mixins only by reverting mod jar/PR #24; raw files live under the isolated game directory `arcgl-passes/`.
- Restore `ArcGL Lab/instance.cfg` and `arcgl.cfg` from backups created by `run_ab_matrix.py`/`install-test.ps1`; original instances (`Everything Voxy`, etc.) were never modified.
- Revert individual merged PRs (`git revert <merge commit>`) if needed; no shared history rewrite.

---

## 9. Reproducibility commands (sanitized)

```powershell
# P0 correctness tests (built with MSVC CI artifact or GCC diagnostic build)
arcgl_unit_tests.exe
arcgl_proxy_selftest.exe
arcgl_proxy_selftest.exe --safe-mode   # with ARCGL_SAFE_MODE=1 / CTest environment
arcgl_clear_semantics_selftest.exe
arcgl_clear_semantics_selftest.exe --auto-scope
arcgl_clear_semantics_selftest.exe --safe-mode
arcgl_probe_dsa_semantics.exe --output reports/local/dsa_semantics_initial.json

# P1-B synthetic tests and dry-run
python -m unittest discover -s tests -p test_paired_benchmarking.py
python tools/run_ab_matrix.py --dry-run --tag dry --variants A,B,C --blocks 3 --dll <candidate>/arcgl_gl.dll

# P1-B formal primary and confirmation matrices (hidden lab only; separate JVM launches)
python tools/run_ab_matrix.py --tag phase_p0_abc_primary --variants A,B,C --blocks 3 --dll <candidate>/arcgl_gl.dll --settle-seconds 15 --warmup-ms 3000 --duration-ms 30000
python tools/run_ab_matrix.py --tag phase_p0_ac_confirm --variants A,C --blocks 3 --dll <candidate>/arcgl_gl.dll --settle-seconds 15 --warmup-ms 3000 --duration-ms 30000
python tools/paired_analysis.py <primary>/manifest.json --confirmation <confirm>/manifest.json --compare A:B --compare A:C --compare B:C --bootstrap-resamples 5000 --output-json analysis.json

# P1-A analyzer tests and raw analysis
python -m unittest discover -s tests -p test_analyze_passes.py
python tools/analyze_passes.py <gameDir>/arcgl-passes/<benchmark_id>.jsonl --format text --top 10
```

---

## 10. Next steps

1. Register and push the execution ledger/state updates (`PROJECT_STATE.md`, `EXPERIMENTS.md`, `NEXT_STEPS.md`) and this report on a docs branch/PR.
2. Run a P2 one-hypothesis experiment only after P0/P1 gate acceptance: choose a single flag (e.g., state cache or shader cache) with paired confirmation and correctness checks; no flag is enabled by default until evidenced.
3. Validate per-pass telemetry in additional scenarios (camera rotation, streaming, mountains, water/transparency, Iris shader lanes when compatible) and measure profiling overhead more precisely; keep default mode `frame-only`.
4. Optional, owner-approved: clean public git history for old local-path exposure and enable repository security/branch-protection settings; re-test newer Intel drivers with `arcgl_probe_dsa_semantics` before changing profile flags.
