# ArcGL Performance, Buffer-Transfer and Indirect-Draw Report

**Date:** 2026-12-15 (UTC)  
**Platform:** Windows 11 Pro build 26300, AMD Ryzen 7 5700X (8C/16T, no integrated GPU), 16 GB DDR4-3200, Intel Arc B580 12 GB, Intel driver **32.0.101.8991** (official ICD `igxe2hpgicd64.dll`), Microsoft OpenJDK 25.0.5.1.  
**Target:** Minecraft 26.2, Fabric Loader 0.19.5, Fabric API 0.161.0+26.2, LWJGL 3.4.1, Sodium 0.9.1, Iris 1.11.2 (shaders off in the measured lanes), Voxy 0.2.19-beta.  
**Repository:** https://github.com/goszc/ArcGL (public; visibility verified 2026-12-15; committed content and history are treated as public). Raw evidence stays local under `reports/local/`; this report and the companion JSON contain sanitized summaries only.

> This report compares **measured local data** with the **public iGPU/B580 report** (IGCIT #1350 / Voxy #333). It does not claim a universal performance result, does not claim a Voxy #656 visual fix on 0.2.19-beta, and does not treat the other report as a controlled measurement on this machine.

---

## 1. Executive summary

1. **No 30 ms-class Voxy/indirect-draw cost was reproduced on this machine with driver 32.0.101.8991, Minecraft 26.2 and Voxy 0.2.19-beta.** In the hidden-window, no-Iris lane at 1280x720, the complete measured frame averaged **6.99–7.53 ms** (avg FPS **132.9–143.4** across two 5-run groups), with GPU timer time averaging **6.08–6.54 ms** and frame p99 **8.79–10.31 ms**.
2. **`glMultiDrawElementsIndirectCountARB` is not slower on the GPU than `glMultiDrawElementsIndirect` in the synthetic matrix.** GPU elapsed medians are identical within noise at 1,024 / 16,384 / 65,536 commands (70.03 vs 69.99 µs; 79.16 vs 79.14 µs; 315.85 vs 315.81 µs). The measurable difference is **CPU submission**: MDICount median **2.1–3.0 µs/call** (p95 **50–90 µs**) versus MDI **33–67 ns/call** (p95 **0.33–0.36 µs**).
3. **Buffer passing/upload measured at ~5.3–6.9 GB/s CPU-side throughput** for 64 KB–16 MB updates: persistent mapped coherent write + barrier, `glMapBufferRange(INVALIDATE)`, and `glNamedBufferSubData` are in the same band. For Voxy-like sizes, a full CPU rewrite of the 12 MB `drawCallBuffer` would extrapolate to **~2.11–2.26 ms**, and the 3.2 MB scratch / 4 MB visibility / 0.8 MB lookup buffers together to **~1.44–1.54 ms**; this is a **capacity/extrapolation warning, not an observation that Voxy uploads these buffers from the CPU each frame**. Voxy generates indirect commands on the GPU via compute shaders and keeps persistent mapped command buffers.
4. **The measured frame is GPU-bound, not CPU-upload-bound** in this lane: GPU timer average is **86–87%** of total frame period (native 6.54 / 7.53 ms; ArcGL 6.08 / 6.99 ms). The 1% lows (93–110 FPS) and p99 frame times (8.8–10.3 ms) are more consistent with GPU work/streaming spikes than with per-call MDICount overhead.
5. **The iGPU report (IGCIT #1350 / Voxy #333) is a different configuration** (driver 32.0.101.8425, MC 1.21.11, Voxy 0.2.10-alpha, Sodium 0.8.4, visible 2560x1440-class desktop, Spark sampling) and its own reporter warned that Spark can misattribute asynchronous GPU work. The Ryzen 7 5700X in this machine has **no iGPU**, so the iGPU number (<0.2 ms) cannot be re-measured locally and is shown only as the external reference.
6. **ArcGL correctness wrapper is validated; performance effect is unresolved.** The MSVC Release artifact wraps 4,645/4,645 clear calls in a headless smoke run and passes all proxy semantic tests. The native-vs-ArcGL 5-run groups differ by +7.9% avg FPS in favor of the later-run ArcGL group, but the groups were **not alternated** and both trend upward with warm-up, so the difference is **INVESTIGATE**, not a performance win.
7. **Recommended priorities:** keep the correctness workaround and driver-safety limits; do **not** globally replace MDICount with MDI; add a Voxy-specific integration/upstream change for indirect count handling if a 30 ms-class stall is still observed on the exact old driver/Voxy configuration; reduce per-frame buffer traffic and fence churn; and run alternated, separate-launch headless A/B groups with PresentMon/ETW correlation before enabling any performance flag.

---

## 2. Source comparison: what the iGPU/B580 report claimed vs what we measured

| Item | IGCIT #1350 / Voxy #333 (external report) | This report (ArcGL, local B580) |
|---|---|---|
| GPU / driver | Arc B580 / **32.0.101.8425**; comparison: Ryzen iGPU | Arc B580 / **32.0.101.8991**; no local iGPU (Ryzen 7 5700X) |
| Windows / game / mods | Windows 11 25H2; MC 1.21.11; Voxy 0.2.10-alpha; Sodium 0.8.4 | Windows 11 build 26300; MC 26.2; Voxy 0.2.19-beta; Sodium 0.9.1; Iris 1.11.2 (off) |
| Measurement source | Spark profiler, screenshots; reporter explicitly warns Spark has issues attributing async GPU work | Internal frame periods around `Minecraft.renderFrame`, non-blocking GPU `GL_TIME_ELAPSED` query pool, native WGL microbenchmarks |
| Display | Visible client (screenshots 2560x1440-class) | **Hidden GLFW window 1280x720** (`GLFW_VISIBLE=false`, unfocused, uniconified), headless API control |
| Reported cost | Voxy up to ~30 ms frametime on B580; <0.2 ms on Ryzen iGPU; MDIC/`nglMultiDrawElementsIndirectCountARB` up to ~90% of Spark frametime | Full frame 6.99–7.53 ms avg; GPU 6.08–6.54 ms avg; p99 8.79–10.31 ms; MDICount synthetic CPU 2.1–3.0 µs/call median (p95 50–90 µs); MDICount GPU equals MDI |
| Issue status | IGCIT #1350 closed/completed (2026-02-05, Support Request, Intel asked mod author to contact B-Series support); Voxy #333 open, last update 2026-08-12 | No public posting; ArcGL tracks locally in issues #2/#3; upstream draft pending owner approval |

**Interpretation:** the external report is evidence that a severe, visible Spark-attributed slowdown existed in that older configuration. It is **not** a direct measurement of the same workload, driver, Voxy version or settings as this machine. Our data shows that on driver 8991 / Voxy 0.2.19-beta the **same API name** does not show a 30 ms GPU cost in a controlled synthetic workload, while its **CPU submission and tail** are measurably higher than MDI. Whether driver 8425 + Voxy 0.2.10 reproduces the 30 ms stall remains unverified locally; that would require an approved separate test environment and older user-supplied mod/game files (not installed here).

Sources:
- https://github.com/IGCIT/Intel-GPU-Community-Issue-Tracker-IGCIT/issues/1350
- https://github.com/MCRcortex/voxy/issues/333
- https://github.com/MCRcortex/voxy/issues/656

---

## 3. Methodology and validation gate

- **Headless-first policy:** no visible Minecraft window, no simulated keyboard/mouse, no desktop screenshots. `AGENTS.md` mandatory headless policy and `EXPERIMENTS.md` EXP-0002/0003/0004/0005 document the gate.
- **Hidden client:** `ArcGL Diagnostics` suppresses `glfwShowWindow` and forces a windowed unfocused window (`GLFW_VISIBLE=false`, `FOCUSED=false`, `ICONIFIED=false`, monitor 0, 1280x720). The anti-throttle profile sets `fullscreen:false`, `exclusiveFullscreen:false`, `pauseOnLostFocus:false`, `inactivityFpsLimit:"minimized"`, `maxFps:260`, `enableVsync:false`, `renderDistance:8`, `simulationDistance:8`, and moves Dynamic FPS out of the lab instance.
- **Renderer verification:** every run rejects software OpenGL and requires `Intel(R) Arc(TM) B580 Graphics` / `GL_VERSION 3.3.0 - Build 32.0.101.8991`.
- **Voxy inspection:** read-only reflection against installed Voxy 0.2.19-beta; unavailable values are `null` with a reason, never zero. Voxy is all-rights-reserved and is not copied or redistributed.
- **Frame timing:** `frame_period` is the monotonic time between consecutive `Minecraft.renderFrame` entries (includes presentation/loop wait). `avg_fps = 1e9 / mean(period_ns)`. `low_1pct_fps` / `low_0_1pct_fps = 1e9 / mean(worst max(1, ceil(N*f))% periods)`. Percentiles are nearest-rank interpolation on the sorted sample.
- **GPU timing:** asynchronous `GL_TIME_ELAPSED` query pool of 4 objects around `renderFrame`; results are polled only when `GL_QUERY_RESULT_AVAILABLE` is non-zero; no `glFinish`, no blocking query waits. This measures GPU work submitted inside the frame hook, not the complete swapchain-to-photon latency and not a per-Voxy-pass breakdown.
- **Microbenchmarks:** standalone hidden-window WGL C++20 (`benchmarks/microbench_gl.cpp`), GL 4.6 core plus a 3.3 core context for clears, explicit System32 loader, software renderer rejection, output validation before timing, delayed timer queries, CPU submission separated from GPU elapsed, 300 ms GPU warm-up, 15 samples per case (shader 7–9, explicit sync 11). Raw: `reports/local/microbench/microbench_initial.json`; companion sanitized JSON: `reports/benchmarks/buffer_and_mdic_summary_20261215.json`.
- **Known measurement limits:** raw hidden back-buffer `glReadPixels` and Voxy depth-target `glGetTexImage` crashed `igxe2hpgicd64.dll+0x60058` on driver 8991; both paths are disabled. Visual evidence uses the main render-target capture via Blaze3D `CommandEncoder.copyTextureToBuffer`. ReBAR/PCIe link state is not reliably exposed by standard Win32 APIs on this system and is recorded as unknown. The frame GPU measurement does not isolate Voxy passes from vanilla/Iris/Sodium.

---

## 4. Buffer passing / upload timing ("tempo de passar os buffers")

Native WGL measurements on the B580. CPU submission includes the CPU-side memcpy/memset and GL call; GPU elapsed for pure CPU-mapped writes is mostly ~0 because the write is deferred/migrated at draw/commit time, not a synchronous PCIe completion. All cases validated by GPU readback / compute / state queries; 3 warm-ups, 15 samples.

### 4.1 Measured buffer update paths

| Size | Persistent mapped coherent write + barrier (median) | `glMapBufferRange(WRITE|INVALIDATE)` + memcpy + unmap | `glNamedBufferSubData` (DSA) | Alloc + persistent map + unmap + delete |
|---:|---:|---:|---:|---:|
| 64 KB | 11.51 µs (5.70 GB/s) | 11.80 µs (5.55 GB/s) | 9.46 µs (6.93 GB/s) | 9.17 µs |
| 1 MB | 184.2 µs (5.69 GB/s) | 186.0 µs (5.64 GB/s) | 151.6 µs (6.92 GB/s) | 6.20 µs |
| 16 MB | 2,972.1 µs (5.65 GB/s) | 2,994.2 µs (5.60 GB/s) | 3,157.0 µs (5.31 GB/s) | 11.55 µs |
| 16 MB GPU elapsed | 26 ns (deferred) | 26 ns (deferred) | 26 ns (deferred) | 26 ns |

Observations:
- For **small updates (64 KB)**, persistent mapping and `glMapBufferRange` are within ~4% of each other; `glNamedBufferSubData` is ~20% faster on CPU in this single-shot test.
- For **1 MB**, `glNamedBufferSubData` is ~18–22% faster than map/unmap; persistent coherent mapped writes remain competitive.
- For **16 MB**, the three paths converge to ~3.0–3.16 ms CPU (persistent ~6% faster than `glNamedBufferSubData`); throughput drops from ~6.9 GB/s to ~5.3–5.7 GB/s.
- **Allocation churn:** repeated `glBufferStorage` + persistent map/unmap/delete is 6–12 µs per iteration in isolation, but should not be done per draw/upload; it is included only to show that storage creation is not the large cost for these sizes.

### 4.2 Voxy buffer capacities and linear extrapolation

Voxy 0.2.19-beta viewport/voxy buffer sizes observed via `/voxy`:

| Voxy buffer | Capacity | Extrapolated CPU cost if fully rewritten from CPU each frame (persistent @ 5.69 GB/s) | Linear extrapolation `glNamedBufferSubData` @ 5.31 GB/s |
|---|---:|---:|---:|
| `drawCallBuffer` | 12,000,000 B (12 MB) | ~2.11 ms | ~2.26 ms |
| `visibilityBuffer` | 4,194,304 B (4 MB) | ~0.74 ms | ~0.79 ms |
| `positionScratchBuffer` | 3,200,000 B (3.2 MB) | ~0.56 ms | ~0.60 ms |
| `indirectLookupBuffer` | 800,004 B (0.8 MB) | ~0.14 ms | ~0.15 ms |
| `drawCountCallBuffer` | 1,024 B (1 KB) | <0.001 ms | <0.001 ms |
| **Sum of listed buffers** | **~20.2 MB** | **~3.55 ms** | **~3.80 ms** |

**Critical caveat:** the extrapolation is a bandwidth/capacity sanity check, **not** a measurement of Voxy's CPU upload traffic. Voxy 0.2.19 enumerates `drawCallBuffer`/draw commands via compute shaders and persistent mapped GPU buffers, and `.index` / Voxy allocations include large static geometry buffers (~2.25 GB across 27 buffers, 6 textures ~552 MB in the measured run). Writing the complete 12 MB command buffer from the CPU every frame would consume ~2.1–2.3 ms by itself, which would be visible; the steady-state measured frame is ~7 ms with ~6.1–6.5 ms GPU time, so **CPU copying of the full command buffer is not the dominant steady-state cost in our run**. Whether Voxy uploads smaller dynamic ranges per frame is not exposed by the public API and is marked unavailable rather than guessed.

### 4.3 Voxy-like buffer operation recommendations

- Keep GPU-generated command buffers on the GPU (compute → SSBO → MDICount) instead of round-tripping through CPU; never use synchronous readback to obtain counts.
- Use **persistent mapped coherent command buffers** with a ring of frames-in-flight; for small/medium one-shot updates (`glNamedBufferSubData` measured faster at 64 KB–1 MB), choose by measured range size rather than a blanket pool.
- **Do not pass a persistently mapped buffer as `GL_PARAMETER_BUFFER`**: our entry-point probe produced `GL_INVALID_OPERATION` (1282) and zero rendered pixels for both ARB and core MDICount; unmapping the count buffer before the draw (or using `glBufferSubData`/plain storage) rendered 64/64 expected pixels.
- Avoid per-frame `glBufferStorage` allocation; reuse ring buffers. At 16 MB the allocation itself is ~11.6 µs, but driver memory management/defragmentation effects are not captured by that microbenchmark.
- Texture uploads show the same pattern at larger sizes: 4 MB DSA alloc+upload = **1.998 ms CPU / 69.9 µs GPU** vs classic **0.830 ms CPU / 69.6 µs GPU**; 16 MB DSA alloc+upload = **6.492 ms / 262 µs** vs classic **3.562 ms / 263 µs**. Reuse textures and prefer sub-uploads (4 MB sub-upload 0.773–0.779 ms; 16 MB sub-upload ~3.00–3.11 ms) rather than repeated DSA alloc+upload.

---

## 5. Indirect draw comparison: MDICount ARB vs MDI vs single indirect

Synthetic indexed-quad mesh, 1024x1024 RGBA8 FBO, persistent coherent indexed command buffer, count buffer unmapped at draw time (pre-uploaded or GPU compute generated before timing), 3 iterations/sample, 15 samples, GPU timer queries delayed with fence drain outside timing. All `ok` entries validated red-pixel output.

| Workload | API | CPU median | CPU p95 | GPU median | GPU p95 |
|---|---|---:|---:|---:|---:|
| 1,024 cmds × 256 quads, all active | `glMultiDrawElementsIndirect` | 33.3 ns | 360 ns | 69.99 µs | 70.67 µs |
| 1,024 cmds × 256 quads, all active | MDICount ARB (preloaded count) | 2.67 µs | 57.50 µs | 70.03 µs | 70.67 µs |
| 1,024 cmds × 256 quads, all active | MDICount ARB (GPU count) | 2.37 µs | 64.36 µs | 70.17 µs | 96.47 µs |
| 16,384 cmds × 16 quads, all active | `glMultiDrawElementsIndirect` | 66.7 ns | 333 ns | 79.14 µs | 79.33 µs |
| 16,384 cmds × 16 quads, all active | MDICount ARB (preloaded count) | 2.10 µs | 50.64 µs | 79.16 µs | 89.30 µs |
| 16,384 cmds × 16 quads, all active | MDICount ARB (GPU count) | 2.10 µs | 50.73 µs | 79.16 µs | 98.17 µs |
| 65,536 cmds × 4 quads, all active | `glMultiDrawElementsIndirect` | 33.3 ns | 340 ns | 315.81 µs | 361.21 µs |
| 65,536 cmds × 4 quads, all active | MDICount ARB (preloaded count) | 2.97 µs | 89.74 µs | 315.85 µs | 343.62 µs |
| 65,536 cmds × 4 quads, all active | MDICount ARB (GPU count) | 2.00 µs | 60.96 µs | 315.85 µs | 338.16 µs |
| 65,536 cmds × 4 quads, 32,768 active | MDICount ARB (GPU count) | 2.90 µs | 13.95 µs | 157.92 µs | 168.64 µs |
| 16,384 cmds × 16 quads, 64 active | MDICount ARB (preloaded count) | 0.66 µs | 15.09 µs | 327.6 ns | 400.4 ns |
| Compute count + barrier + MDICount (16,384) | MDICount ARB | 5.93 µs | 78.49 µs | 81.52 µs | 81.71 µs |
| Single indirect, 4,096 quads | `glDrawElementsIndirect` | 20 ns | 485 ns | 1.28 µs | 1.35 µs |
| Single indirect, fullscreen 262,144 quads | `glDrawElementsIndirect` | 33 ns | 253 ns | 71.55 µs | 72.06 µs |

Findings:
- **GPU work is equivalent** between MDI and MDICount ARB at every tested capacity and active-command count (within sub-1% noise). The 30 ms-class Spark claim is not explained by GPU execution of this API on driver 8991 / synthetic workload.
- **CPU submission of MDICount is 30–90× higher in the median** (2–3 µs vs 30–70 ns) and its **p95 tail is 50–90 µs** at large capacities (vs 0.3–0.4 µs for MDI). Voxy issues 3 MDICount calls per frame (opaque/translucent/temporal), so a typical median total is only ~6–9 µs/frame, while an unlucky tail could add ~0.15–0.27 ms if every call hits p95. That is still ~100× smaller than the reported 30 ms, and larger than our total frame's p99 spread only when tail events accumulate.
- A safe generic substitution `MDICount(count pointer, maxDrawCount) → MDI(drawcount=maxDrawCount)` is **not valid**: `drawcount` is a byte offset into `GL_PARAMETER_BUFFER` for a single `sizei` count, the driver clamps to `maxDrawCount`, and inactive trailing command entries are not guaranteed zeroed; semantics and buffer validation differ. No such substitution is enabled in ArcGL.
- The compute+barrier+MDICount variant adds ~3–4 µs CPU and ~0.7–3.4% GPU over pure MDICount in this synthetic test; avoid redundant count generation/re-barrier per frame if counts are unchanged.

---

## 6. Headless Minecraft + Voxy measurements

### 6.1 Frame and GPU summary (1280x720 hidden, MC 26.2, no Iris, `NormalRenderPipeline`, reverse-Z=true)

| Group | Runs | Avg FPS mean ± sd (range) | 1% low mean | 0.1% low mean | Frame avg ms | Frame p99 ms | GPU avg ms ± sd | GPU p95 ms |
|---|---:|---|---:|---:|---:|---:|---|---:|
| Native (no ArcGL) | 5 sequential in-process | **132.92 ± 3.74** (130.18–140.32) | 92.99 | 86.49 | 7.529 | 10.305 | **6.537 ± 0.139** | 7.913 |
| ArcGL workaround (auto) | 5 sequential in-process | **143.37 ± 5.78** (135.91–150.95) | 110.23 | 104.22 | 6.986 | 8.788 | **6.082 ± 0.202** | 7.082 |
| MSVC Release smoke (ArcGL) | 1 | 138.92 | 103.29 | — | 7.198 | 9.297 | 6.270 | — |

- Raw local data: `reports/local/benchmarks/20261215-151730-baseline_native_headless/result.json`, `.../20261215-151915-workaround_headless_noiris/result.json`, `.../20261215-152843-msvc_release_headless_smoke/result.json`; sanitized: `reports/benchmarks/headless_noiris_5runs_20261215.json` and `msvc_release_validation_20261215.json`.
- The two 5-run groups were launched sequentially (native first, ArcGL second), not alternated. Both show upward drift with run order (native run 5 = 140.32 vs 130–132 earlier; ArcGL runs 137.61 → 150.95). The +7.9% mean FPS difference is therefore **confounded by run order/warm-up**; decision **INVESTIGATE**, not KEEP.
- **GPU share of frame:** native 6.54 / 7.53 ms = 86.8%; ArcGL 6.08 / 6.99 ms = 87.0%. The frame is dominated by GPU work, not CPU submission overhead in this lane.
- **1% lows:** 93–110 FPS (~9–11 ms worst-frame clusters) against p99 8.8–10.3 ms; the spread is consistent with streaming/Voxy SeedGen/elevated early samples. Longer settle after SeedGen and pre-generated static terrain are required before attributing low-FPS drops to MDICount or buffer uploads.
- **Voxy allocations:** 27 GL buffers / ~2,251 MB, 6 GL textures / ~552 MB, ~5,419–5,423 geometry sections, `drawCallBuffer` 12 MB, `visibilityBuffer` 4 MB, `positionScratchBuffer` 3.2 MB, `indirectLookupBuffer` 0.8 MB, `drawCountCallBuffer` 1 KB; MDIC capacity constants 400,000 opaque / 100,000 translucent / 100,000 temporal commands. Voxy debug lines report frame runtime values around 0.7–2.4 / 6.4–29.8 / 1.7–3.2 / 10.7–31.5 ms (four fields); their exact window/meaning is not documented by Voxy, so they are **not** used as independent timing proof.
- **Voxy correctness / visual:** no-Iris headless captures with native and ArcGL are visually equivalent (mean RGB ~101/121/170, non-black 0.9544, opaque 1.0; cloud/time animation explains pixel differences). Voxy 0.2.19-beta rendered natively without an obvious invisible-terrain failure in this lane; ArcGL stats show 15,325/15,325 named depth clear calls wrapped in the workaround group and 4,645/4,645 in the MSVC smoke run. The standalone driver defect (EXP-0001/0004) remains confirmed.

### 6.2 Other microbenchmark signals relevant to Voxy

| Operation | Measurement (median unless noted) | Relevance / caution |
|---|---|---|
| `glFenceSync` + `glDeleteSync` | 67.7 µs (p95 101.7 µs) | Avoid creating/deleting fences per frame or per draw; reuse fence objects/ring checks. |
| Non-blocking fence poll (timeout 0) | ~0.67–1.1 µs CPU per poll; idle 665 signaled / 85 expired; heavy compute 15/15 expired | Cheap when used as a ring gate; never busy-wait on render thread. |
| Explicit blocking fence wait | 490.1 µs mean (p95 772.5 µs) after heavy compute | Synchronous waits are expensive; avoid for GPU-generated counts/commands. |
| `glMemoryBarrier(GL_BUFFER_UPDATE)` etc. | 9–12 ns CPU submission; GPU serialization deferred | CPU call is cheap; cost appears as GPU ordering/backpressure, not the call itself. |
| Compute dispatch | 1.73 µs (tiny) → 36.8 µs (4 MB) → 1.55 ms (64 MB, 8 rounds) GPU | Voxy's command generation compute is small at 1–4 MB; 64 MB-class passes are GPU-bandwidth bound. |
| Shader compile/link CPU | 0.295–4.221 ms warm; 0.397–3.477 ms cold (no consistent cold penalty in single run) | Cold/warm cache scenarios need separate launches; single run noise is significant. |
| Texture alloc+upload 4 MB / 16 MB | DSA 1.998 / 6.492 ms CPU (69.9 / 262 µs GPU) vs classic 0.830 / 3.562 ms CPU | DSA alloc+upload is slower than classic alloc+upload in this test; reuse/sub-upload instead. |
| State calls | 6.7–36 ns CPU | Caching tiny GL state calls has negligible upside relative to GPU frame cost; prioritize GPU work. |

---

## 7. Root-cause assessment (observed vs hypothesis)

**Observed and reproduced locally:**
- Intel B580 / driver 32.0.101.8991: unbound named DSA depth clear is a silent no-op for DSA-created immutable depth targets (24/24 variants in microbench; 1,902,720 samples remain 0.25). ArcGL wrapper restores semantics and passes 20/20 self-tests; MSVC Release artifact validated on B580.
- Native hidden-window Minecraft + Voxy 0.2.19-beta renders on B580 at ~133–143 avg FPS in the no-Iris 1280x720 lane; full frame is GPU-dominated (GPU timer ≈ 87% of frame period).
- MDICount ARB has equal GPU execution time to MDI in the synthetic matrix and a **2–3 µs median CPU submission cost** with **50–90 µs p95 tails**; compute+barrier adds ~3–4 µs CPU and ~0.7–3.4% GPU.
- Hidden back-buffer `glReadPixels` and Voxy depth `glGetTexImage` trigger a native crash in `igxe2hpgicd64.dll+0x60058` on this driver; raw paths removed. A persistently mapped count buffer passed as `GL_PARAMETER_BUFFER` produces `GL_INVALID_OPERATION` (1282) and no output on both ARB and core entry points.

**Not reproduced / unresolved:**
- The reported **30 ms-class Voxy frametime** on older driver 32.0.101.8425 / Voxy 0.2.10-alpha / MC 1.21.11 was **not reproduced** in our newer configuration; we cannot say whether it was a driver version regression, Voxy version difference, visible-fullscreen/RTSS/background interaction, Spark async attribution, or another workload difference. Testing older Voxy/driver would require approved older user-supplied files and a driver matrix run.
- A **Voxy #656 invisible-terrain failure** was not visually observed with the installed Voxy 0.2.19-beta in our lane; only the underlying native driver API defect is confirmed. The 0.2.19-beta JAR still contains the named-clear call path, so other states/older versions may still fail.
- Per-frame CPU upload volume of Voxy dynamic buffers and per-Voxy-pass GPU timing are **unavailable** through public Voxy APIs; the 12 MB full-rewrite extrapolation is an upper-bound scenario, not a steady-state measurement.
- Visible vs hidden representativeness: historical visible native run (1920x1080 fullscreen, old profile) was 126.2 avg FPS / GPU 6.98 ms; hidden native 1280x720 is 132.9 / 6.54 ms. Same order of magnitude and GPU/frame balance, but not a controlled same-resolution comparison (headless-first policy forbids routine visible runs).

---

## 8. Suggested improvements (prioritized)

### P0 — correctness and safety before performance flags
1. **Keep ArcGL depth-clear workaround gated by verified GPU+driver profile**, independent flag, and pass-through safe mode. Do not enable experimental performance flags by default.
2. **Never reintroduce raw hidden back-buffer `glReadPixels` or depth-target `glGetTexImage` on driver 8991** without an approved driver fix; keep `GET /voxy/depth` disabled and use main RenderTarget captures / metadata only.
3. **Keep the `GL_PARAMETER_BUFFER` count buffer unmapped at draw time** in any Voxy integration/upstream guidance; add a regression test in ArcGL/upstream that fails if a mapped count buffer yields GL_INVALID_OPERATION or zero output.
4. **Do not globally substitute MDICount with MDI.** Count semantics, maxDrawCount clamping, and command-buffer active ranges cannot be inferred safely by a generic wrapper.

### P1 — target the real measured cost (GPU frame, not buffer upload)
5. **Measure Voxy per-pass GPU time** with narrowly scoped, reversible Mixin instrumentation around opaque/translucent/temporal/culling/compute passes rather than guessing from CPU spark/API names. The current GPU timer only brackets the whole `renderFrame`.
6. **Reduce MDICount CPU tail exposure in a Voxy-specific integration (or propose upstream):**
   - Generate counts once per frame and reuse across passes where valid; avoid redundant `useProgram`/`dispatchCompute`/`memoryBarrier`/MDICount sequences when counts do not change (compute+barrier measured ~5.9–8.0 µs CPU vs ~2–3 µs pure MDICount, plus ~0.7–3.4% GPU).
   - Keep command buffer persistent mapped and ring-buffered (2–3 frames in flight) with non-blocking fence checks at ring wrap; **do not** call `glFenceSync`+`glDeleteSync` per frame (67.7 µs/call).
   - If a stall is localized to `glMultiDrawElementsIndirectCountARB` on a specific driver, test a Voxy-side fixed-capacity MDI path only when the application can guarantee inactive command entries are zeroed and count/clamp semantics match; gate by driver profile and verify pixels. Do not do this in a generic proxy.
7. **Avoid full-buffer CPU uploads:** keep GPU command generation, upload only changed ranges, and prefer persistent mapped coherent rings for frequent small/medium updates. For one-shot 64 KB–1 MB updates `glNamedBufferSubData` measured ~18–22% faster than map/unmap; for 16 MB persistent mapping was ~6% faster than `glNamedBufferSubData`; pick by range size and benchmark.
8. **Reduce allocation / texture churn:** do not recreate DSA textures/buffers per frame; DSA alloc+upload measured 2.4× slower on CPU than classic alloc+upload at 4 MB, while sub-upload avoids allocation (~0.77 ms at 4 MB). Reuse render targets and textures.

### P2 — measurement quality and scenario breadth
9. **Alternated separate-launch A/B runs** (native vs ArcGL workaround; Iris off/on; 5+ runs each; predeclared thresholds) using `tools/run_benchmark.py` and `tools/compare_results.py`. Current non-alternated EXP-0005 is only an INVESTIGATE baseline.
10. **Add PresentMon/ETW correlation** on hidden-window runs where possible, clearly separating display presentation timing from internal render-frame and GPU timer metrics. Record window visibility, clocks/thermals if available, and use WPR/xperf when PresentMon cannot see hidden presents.
11. **Scenario coverage A–L:** static terrain, large LOD, 360° rotation, high-speed flight, streaming, dense forest, mountains, water/transparency, cold/warm shader cache, extended stability, rapid LOD changes; separate pre-generated terrain from generation-heavy tests; wait for SeedGen/Voxy queues to stabilize before static windows.
12. **Driver matrix:** request approval before testing driver 32.0.101.8425 (or newer 32.0.101.9261) and re-run native probe + Voxy headless A/B; retire workaround allowlist entries when Intel fixes DSA clears. Do not install drivers without approval.
13. **Safe depth visualization:** if needed, prototype depth copy through Blaze3D/render-graph APIs in a separate debug pass under crash guard; do not put raw depth readback in routine runs or benchmarks.
14. **Optional state cache / shader cache:** state calls are 6.7–36 ns and unlikely to move a ~7 ms GPU-bound frame; deprioritize generic state skipping. Shader compile single-run cost is 0.3–4.2 ms; only pursue program-binary caching after cold/warm multi-run evidence and compatibility tests.

---

## 9. Acceptance thresholds for next experiments

Predeclared before alternated A/B:
- **Correctness gate (mandatory):** hidden window verified, B580 renderer, Voxy present, non-black capture, GPU query samples >0, no crash/GL new errors, visually equivalent or better terrain/LOD/water/transparency/shadows.
- **Performance noise threshold:** 3% on avg FPS and 1% lows; KEEP only if correctness passes and improvement exceeds noise with non-overlapping variance or verified alternated effect; **REVERT** on regression >3% in avg FPS/1% low/p99 or any correctness failure; otherwise **INVESTIGATE**.
- At least **5 clean measured runs** for important comparisons; separate diagnostic capture passes from clean measurement windows.

---

## 10. Reproduce locally

```powershell
# Build diagnostic native target (MSVC preferred; GCC diagnostic allowed locally)
cmake -S . -B build/diag -G Ninja -DCMAKE_BUILD_TYPE=Release -DARCGL_ALLOW_NON_MSVC_DIAGNOSTIC=ON
cmake --build build/diag

# Native microbench matrix (JSON output; raw local)
build/diag/arcgl_microbench.exe --json reports/local/microbench/microbench_initial.json

# Headless Minecraft + Voxy benchmark via hidden GLFW window (no visible window, no simulated input)
python tools/run_benchmark.py --tag my_run --launch --quit --runs 5 --settle-seconds 18 `
  --warmup-ms 3000 --duration-ms 5000 --camera=-2.4,110.0,244.9,180.0,15.0

# Dashboard from sanitized summaries
python tools/generate_dashboard.py --input reports/benchmarks --output reports/local/dashboard.html --title "ArcGL Performance Dashboard"
```

Raw artifacts (local, git-ignored): `reports/local/microbench/microbench_initial.json`, `reports/local/benchmarks/*/result.json`, `reports/local/steps/*.json`, `reports/local/screenshots/headless_*.png`, `reports/local/ci-artifacts/`. Sanitized summaries committed under `reports/benchmarks/` and `reports/*.md`.

## 11. Rollback

Set `safe_mode=1` in `arcgl.cfg` and restart, or remove `-Dorg.lwjgl.opengl.libname` from the isolated `ArcGL Lab` instance; full scripted rollback: `uninstall-test.ps1` (restores `instance.cfg` from `reports/local/backups/`, removes only lab config/mod copies). Original `Everything Voxy` instance remains untouched.
