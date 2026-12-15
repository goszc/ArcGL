# ArcGL Technical Report

_Report template and baseline skeleton. Last updated: 2026-12-15 (UTC)._
_Platform: Intel Arc B580 12 GB, Intel driver 32.0.101.8991, Windows 11 Pro build 26300._

> **Measurement status:** No reproducible baseline benchmark suite and no
> optimization A/B measurements exist yet. Every benchmark result, frametime
> metric, variance value and optimization decision below is explicitly marked
> **pending measurement**. Confirmed facts so far are limited to platform
> identification, the native defect reproduction EXP-0001, and the diagnostic
> proxy self-test. Nothing in this report is estimated or extrapolated.

---

## 1. Executive summary

| Area | Status | Evidence / notes |
|---|---|---|
| Repository and documentation bootstrap | VERIFIED | Public repository `goszc/ArcGL` (visibility verified public 2026-12-15; all committed content and history are treated as public); specification commit `e15bd8e`, bootstrap docs commit `6403e03` (migration checkpoint in `PROJECT_STATE.md`) |
| Platform and driver inventory | VERIFIED | Windows 11 Pro x64 build 26300; Ryzen 7 5700X; 16 GB DDR4-3200; Intel Arc B580 12 GB; driver 32.0.101.8991; native WGL probe reports GL 4.6.0 core, Minecraft logs show GL 3.3.0 core |
| Isolated test instance | VERIFIED | `ArcGL Lab` derived from `Everything Voxy` under the user-authorized normal Prism Launcher account; original instances untouched |
| DSA named depth-clear defect | **CONFIRMED** (EXP-0001) | Independent native WGL probe on B580 / 32.0.101.8991; see section 3 |
| ArcGL native proxy (`arcgl_gl.dll`) | VERIFIED (diagnostic GCC build) | Secure System32 loader, pass-through safe mode, proxy hardware self-test 20/20 PASS on B580; MSVC release build pending toolchain |
| Depth-clear workaround in-game | PARTIAL | Lab launch loaded `arcgl_gl.dll` and Voxy initialized; structured identical-camera A/B **pending measurement** |
| Reproducible baseline (5 clean runs, scenarios A-L) | **pending measurement** | No clean measured runs yet |
| Native timer-query microbenchmark matrix | **pending measurement** | Only the standalone `arcgl_probe_dsa_clear` diagnostic exists |
| Indirect-count slowdown on B580 | UNVERIFIED | Public reports only (Voxy #333, IGCIT #1350); no local measurement or root cause |
| CI, MSVC release packaging, draft release | Not yet available | MSVC Build Tools and Windows SDK absent locally; workflows/scripts pending |
| Dashboard and report generator | Implemented skeleton | `tools/generate_dashboard.py` renders only sanitized summaries/metadata; empty state verified; no benchmark data yet |

**Headline:** the only confirmed technical result is a reproducible Intel
OpenGL driver defect on the target machine: `glClearNamedFramebufferfv` silently
fails to clear DSA-created immutable depth framebuffers when the target is not
the current draw framebuffer. No FPS, frametime or performance improvement
claim is made until reproducible measurements are collected.

---

## 2. System, driver and software inventory

### 2.1 Hardware and operating system

| Component | Verified fact | Source / caveat |
|---|---|---|
| Operating system | Windows 11 Pro, build 26300 (`26300.250914-1900`), x64 | `reports/system_inventory.json`, `PROJECT_STATE.md` |
| CPU | AMD Ryzen 7 5700X, 8 cores / 16 threads, reported max clock 3401 MHz | `reports/system_inventory.json` |
| Memory | 16 GB DDR4-3200 (2 x 8 GB Kingston HX432C16FB/8; 15.93 GB visible) | `reports/system_inventory.json` |
| Motherboard | Gigabyte A320M-S2H | `reports/system_inventory.json` |
| GPU | Intel Arc B580 Graphics, 12 GB VRAM (12,884,901,888 bytes), PCI `8086:E20B`, subsystem `8069:6688` | `reports/system_inventory.json`, `docs/battlemage.md` |
| Graphics driver | Intel `32.0.101.8991`, WHQL date 2026-08-23, official OpenGL ICD `igxe2hpgicd64.dll` | `PROJECT_STATE.md`, `docs/battlemage.md` |
| OpenGL observed | Vendor `Intel`; renderer `Intel(R) Arc(TM) B580 Graphics`; `4.6.0 - Build 32.0.101.8991` with native 4.6 core probe; `3.3.0 - Build 32.0.101.8991` with 3.3 core probe / Minecraft | EXP-0001 probe JSON, `docs/battlemage.md` |
| ReBAR / PCIe link | Unknown (not reliably exposed by standard Win32/registry queries; recorded as null, never fabricated) | `docs/battlemage.md`, `reports/system_inventory.json` |

Inventory notes: the sanitized `reports/system_inventory.json` intentionally
omits local tool paths, usernames, machine names and device instance IDs; it
still has `gl: null` because no probe output was captured at collection time.
Raw inventory remains local and unpublished. GL strings listed above come from
the probe and state files, not from that `gl` field. See
`reports/public-exposure-audit.md`.

### 2.2 Application and toolchain

| Component | Version / detail |
|---|---|
| Launcher | Prism Launcher 12.0.0 |
| Original instance (untouched) | `Everything Voxy`: Minecraft 26.2, Fabric Loader 0.19.5, LWJGL 3.4.1, Voxy 0.2.19-beta, Sodium 0.9.1, Iris 1.11.2, BSL shader pack |
| Other original instance (untouched) | `Fabulously Optimized`: Minecraft 26.4, not targeted yet |
| Isolated lab instance | `ArcGL Lab` under the normal Prism data directory using existing account; `prism-data/` sandbox copy unusable offline because of the first-run/account gate |
| Java | Microsoft OpenJDK 25.0.5.1 (full JDK, Prism `java-runtime-epsilon`) |
| Build/test tools | CMake 4.4.4, Ninja 1.13.2, Git 2.56.1, Python 3.13.17, Gradle 9.8.2, Fabric Loom 1.19.7, Fabric API 0.161.0+26.2, GCC 16.2.0 (diagnostic only) |
| Native release toolchain | MSVC Build Tools and Windows SDK **absent locally**; admin approval needed. Local native binaries are diagnostic-only GCC builds. CI will use MSVC on Windows runners. |
| Telemetry tools available | PresentMon 2.3.1 CLI, WPR, GPU-Z, MSI Afterburner / RTSS; Intel Graphics Software / PresentMon service installed; not yet integrated into the runner |

Known test-environment pitfalls affecting measurements: Minecraft pauses and
opens the Game Menu when it loses focus and may minimize; the original
`Everything Voxy` instance includes a dynamic-FPS mod; Prism instances store
the game directory as `minecraft/`; PowerShell 5.1 (`powershell.exe`) is used
because `pwsh` is not installed. See `PROJECT_STATE.md`.

### 2.3 Test profile conditions (to be recorded per run)

| Condition | Required value / status |
|---|---|
| Renderer | Verified Intel Arc B580 hardware OpenGL on every run; reject GDI Generic, WARP, llvmpipe, SwiftShader |
| Resolution | Fixed across A/B runs: **pending measurement** |
| World / seed / camera path | Deterministic isolated single-player world: **pending measurement** |
| LOD / render distance | Fixed per comparison; multiple LOD distances: **pending measurement** |
| Java memory | Fixed per configuration (original instance uses 8192 MB; lab profile to be recorded): **pending measurement** |
| VSync / frame caps | Disabled only in the dedicated test profile; background FPS throttling controlled: **pending measurement** |
| Shader pack | Recorded per configuration; Iris/BSL compatibility runs: **pending measurement** |
| Cache state | Cold/warm shader and resource cache conditions recorded: **pending measurement** |
| Competing GPU/CPU load | None; no duplicate game processes or concurrent GPU benchmarks |
| Window visibility (headless-first policy) | Routine automated testing must use hidden/offscreen hardware-accelerated B580 rendering (no visible Minecraft windows, no simulated mouse/keyboard, no desktop screenshots, no foreground-focus dependency); visible-window fallback requires approval. Headless harness demonstration: **pending measurement** |

---

## 3. Confirmed defect and root cause (EXP-0001)

### 3.1 Summary

- **ID / references:** EXP-0001; upstream report Voxy #656 (OPEN).
- **Date:** 2026-12-15 (UTC).
- **Environment:** Intel Arc B580 12 GB, driver 32.0.101.8991, Windows 11 build
  26300, hidden native WGL window, no competing game process, GL 3.3 and 4.6
  core contexts.
- **Defect:** `glClearNamedFramebufferfv(fbo, GL_DEPTH, 0, {1.0})` returns
  `GL_NO_ERROR` and leaves a DSA-created immutable depth texture/FBO unchanged
  when `fbo` is not the current draw framebuffer.
- **Root cause (boundary of knowledge):**
  - *Observed / proximate cause:* on driver 32.0.101.8991, the named depth
    clear for DSA-created immutable framebuffers is silently dropped when the
    target is unbound, even though the framebuffer is complete. The call
    reports no error, so applications cannot detect the failure.
  - *Internal driver cause:* unknown. No Intel ICD source or disassembly
    analysis was performed; this report does not speculate about the internal
    implementation defect.
- **Trigger conditions confirmed:** DSA-created immutable depth texture/FBO
  (`glCreateTextures` + `glTextureStorage2D(GL_DEPTH_COMPONENT24)` +
  `glCreateFramebuffers` + `glNamedFramebufferTexture`), depth named clear
  while a different framebuffer is bound; reproduced in GL 3.3 core and 4.6
  core contexts.
- **Non-triggers confirmed:** bind target + `glClearBufferfv`; named clear
  while target FBO is bound; classic mutable objects (`glGenTextures` +
  `glTexImage2D` + `glGenFramebuffers` + `glFramebufferTexture2D`).

### 3.2 Experiment method (EXP-0001)

1. Create a `GL_DEPTH_COMPONENT24` target; pre-fill depth with
   `glClearBufferfv(0.25)`.
2. Compare three operations and read back with `glGetTextureImage` /
   `glGetTexImage`, classifying each sample as `0`, `1` or middle:
   - bind FBO + `glClearBufferfv(1.0)`;
   - `glClearNamedFramebufferfv(fbo, GL_DEPTH, 0, 1.0)` while a different FBO
     is bound (target unbound);
   - named clear while the target FBO is bound.
3. Matrix: GL 3.3 and 4.6 core x DSA-created immutable objects vs classic
   mutable objects. Sizes: 64x64 (4096 samples) and 1920x991 (1,902,720
   samples).

### 3.3 Observed results

All variants returned `GL_NO_ERROR` and reported framebuffer status `36053`
(`GL_FRAMEBUFFER_COMPLETE`).

| Operation | DSA immutable objects (GL 3.3 and 4.6 core) | Classic mutable objects |
|---|---|---|
| Pre-fill with `glClearBufferfv(0.25)` | All samples 0.25 | All samples 0.25 |
| Bind target + `glClearBufferfv(1.0)` | **PASS:** all 4096 / 1,902,720 samples become 1.0 | **PASS:** all samples become 1.0 |
| Named clear while target bound | **PASS:** all samples become 1.0 | **PASS:** all samples become 1.0 |
| `glClearNamedFramebufferfv` target unbound (another FBO bound) | **FAIL (silent no-op):** all 4096 and all 1,902,720 samples remain 0.25; `GL_NO_ERROR` | **PASS:** all samples become 1.0 |

Variance: deterministic across the tested matrix and repeated at both sizes
(64x64 and 1920x991). Raw local probe evidence (unpublished, git-ignored):
`reports/local/probe_dsa_3_3_1.json`, `reports/local/probe_dsa_3_3_0.json`,
`reports/local/probe_dsa_4_6_1.json`, `reports/local/probe_dsa_4_6_0.json`.
Probe source: `benchmarks/probe_dsa_clear.cpp`; diagnostic executable
`build/diag/arcgl_probe_dsa_clear.exe` (MSVC artifact path follows build
configuration).

### 3.4 Impact on Voxy

Voxy's reverse-Z depth framebuffer clears its chunk-bounds depth texture via
`nglClearNamedFramebufferfv` (observed in Voxy 0.2.19-beta and upstream dev).
When the clear is dropped, the depth bounds remain zero/unchanged; the terrain
shader's reverse-Z test (`gl_FragCoord.z > depthTex`) discards far fragments,
so distant terrain is invisible. Voxy issue #656 (OPEN) reports the same
mechanism with a controlled A/B: replacing only the named clear with saved
`GL_DRAW_FRAMEBUFFER_BINDING`, bind target, `glClearBufferfv`, restore binding
restored distant terrain without shader changes. Voxy is all-rights-reserved:
no Voxy source or JAR is copied, modified or redistributed by ArcGL.

In-game reproduction on `ArcGL Lab` is **PARTIAL**: a baseline screenshot was
captured locally, and the ArcGL-enabled lab launch log verified the B580
hardware renderer and Voxy initialization. A valid identical-camera baseline /
candidate comparison is **pending measurement** because an earlier candidate
screenshot showed the Game Menu and is explicitly excluded. A single
`GL_INVALID_OPERATION` debug message is visible in Voxy startup logs and has
not yet been attributed; it must not be consumed by the wrapper.

### 3.5 ArcGL workaround and safety invariants

Implemented as a narrowly scoped wrapper around `glClearNamedFramebufferfv`,
gated by the verified hardware/driver profile:

1. Pass through to the real driver if disabled, safe mode, unknown hardware,
   target is 0, target equals the current draw FBO, target is not a
   framebuffer, or buffer is not depth.
2. Save `GL_DRAW_FRAMEBUFFER_BINDING` with `glGetIntegerv`.
3. `glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target)`.
4. `glClearBufferfv(GL_DEPTH, 0, value)` (respecting scissor and masks).
5. Restore the saved draw binding unconditionally.

The read binding, draw buffers, viewport, scissor, masks, attachments,
current program and pre-existing GL errors are preserved. Verified at proxy
level: hardware self-test **20/20 PASS** on B580 including pass-through safe
mode (diagnostic GCC build; evidence `build/diag/arcgl.log`,
`reports/local/selftest_stats.json`). Overhead of the per-call
`glIsFramebuffer` / `glGetIntegerv` queries is **pending measurement**.
End-to-end in-game terrain A/B, LOD transitions, lighting, transparency, water,
shadows and extended stability are **pending measurement**.

Upstream contribution status: no public issue, comment, fork or PR has been
submitted; any upstream action requires owner approval.

---

## 4. Hypotheses and open investigations

| # | Hypothesis / question | Public or local basis | Local status | Planned test / acceptance |
|---|---|---|---|---|
| H1 | `glMultiDrawElementsIndirectCountARB` is slow on Arc B580 and may be a Voxy bottleneck | Voxy #333 (OPEN), IGCIT #1350 (CLOSED as Support Request without fix); up to ~30 ms reported on driver 32.0.101.8425; Spark may misattribute async GPU work | **UNVERIFIED / pending measurement** | Native x64 WGL delayed timer-query microbenchmark comparing count-ARB, MDI, single indirect draws, fixed-capacity zeroed inactive commands, double/triple buffering, rings, persistent mapping and fences on driver 8991; validate outputs; record CPU submission, GPU execution and sync separately |
| H2 | Named clear may also fail for DSA color/stencil clears or when another non-zero FBO is bound | EXP-0001 tested depth while target differs from draw FBO; research open question 1-2 | **PENDING MEASUREMENT** | Extend probe matrix (color/stencil, bound non-zero other FBO, more sizes) before broadening the workaround; keep depth-only until proven |
| H3 | Per-call `glIsFramebuffer` + `glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING)` overhead in the depth-clear wrapper is material | EXP-0001 open question | **PENDING MEASUREMENT** | CPU submission microbenchmark; consider context-local shadow state only if overhead is material and provably safe across all binding paths; fail open otherwise |
| H4 | Voxy 0.2.19-beta on Minecraft 26.2 / driver 8991 shows missing distant terrain without the workaround and restores it with it | Voxy #656; EXP-0001; in-game launch logs | **PARTIAL / pending measurement** | ArcGL Diagnostics identical seed/camera/settings screenshots baseline vs candidate; visual inspection of terrain, water, lighting, shadows, LOD transitions; GL errors and stability |
| H5 | A future Intel driver fixes the DSA named-clear defect | Driver 8991 is current; no update installed | **NOT TESTED** | Re-run `arcgl_probe_dsa_clear` and Voxy A/B on any approved future driver; retire obsolete workaround allowlist entries only after evidence; driver installation requires owner approval |
| H6 | State cache, persistent buffer mapping, shader program-binary cache or indirect-draw substitution can reduce overhead | Project scope / tracking issues | **PENDING MEASUREMENT** | One variable at a time after baseline; semantics equivalence, error/state preservation and visual validation first; unsafe generic substitution is not implemented |

The public indirect-draw symptom is explicitly treated as a hypothesis, not a
confirmed Intel defect: IGCIT #1350 was closed without a fix, and async GPU
work attribution from Spark profiles is not native evidence.

---

## 5. Architecture

ArcGL is an application-local native OpenGL compatibility and optimization
layer for Windows x64. It sits between the application's OpenGL function
lookup and the official Windows/Intel OpenGL runtime. There is no Vulkan,
Zink, DirectX translation, system DLL replacement, kernel component or
registry modification.

```mermaid
flowchart TD
    subgraph Game[JVM process: isolated Prism lab instance]
        MC[Minecraft 26.2 / Fabric] --> MOD[Voxy + Sodium + Iris]
        MOD --> LWJGL[LWJGL 3.4.1<br/>org.lwjgl.opengl.libname]
        LWJGL -->|wglGetProcAddress + GetProcAddress| PROXY[arcgl_gl.dll]
        PROXY --> CFG[arcgl.cfg + ARCGL_* env]
        PROXY --> HW[hardware profile<br/>Intel B580 / driver allowlist]
        PROXY --> COMPAT[compatibility modules]
        COMPAT --> FBC[Depth clear workaround]
        COMPAT --> IND[Indirect draw analysis/workaround]
        PROXY --> PROF[optional buffered profiler]
    end
    PROXY -->|LoadLibraryExW absolute trusted path| SYSOP[Genuine System32 opengl32.dll]
    SYSOP --> ICD[Official Intel OpenGL ICD]
    ICD --> B580[Intel Arc B580]
```

### 5.1 Interception path selection

Three options were evaluated (`docs/architecture.md`):

1. Application-local `opengl32.dll` beside the Java executable: rejected due
   to Java runtime directory changes and same-name loader complications.
2. **LWJGL interception via `-Dorg.lwjgl.opengl.libname=<absolute path>`:**
   selected. LWJGL 3.4.1 `GL.create()` honors this system property, calls the
   provider DLL's `wglGetProcAddress` first and falls back to `GetProcAddress`
   on the same library. No system or runtime files are touched.
3. Fabric compatibility mod / Mixin into Voxy: kept only as a potential
   application-specific integration where a generic wrapper cannot safely
   infer semantics (for example indirect command-buffer semantics); Voxy is
   all-rights-reserved and version-fragile.

### 5.2 Runtime data flow for a wrapped clear

1. LWJGL resolves `glClearNamedFramebufferfv` once during
   `GL.createCapabilities()`.
2. ArcGL's `wglGetProcAddress` returns the wrapper only when the workaround
   flag is permitted for the matching profile and the real driver exports the
   original function. Invalid sentinel pointers (`1, 2, 3, -1`) are normalized
   to null; unknown names return the genuine driver result unchanged.
3. The compatibility module queries draw binding and target state, then either
   passes through or performs bind + `glClearBufferfv` + restore.
4. The real function pointer always comes from the genuine System32
   `opengl32.dll`, loaded by trusted absolute path with System32 search flags
   and verified module path; recursion into ArcGL is impossible.

### 5.3 Module layout and feature flags

| Module | Responsibility |
|---|---|
| `src/core` | Config, logging, lifetime, ABI types |
| `src/loader` | Trusted absolute-path load of genuine System32 `opengl32.dll` |
| `src/interception` | Name-to-wrapper dispatch and real-pointer fallback |
| `src/wgl` | WGL core exports and `wglGetProcAddress` |
| `src/state` | Context tracking and conservative state observation |
| `src/draw` | Indirect draw analysis / optional indirect-count strategies |
| `src/shaders` | Shader/program binary cache research hooks (off by default) |
| `src/memory` | Buffer mapping/upload research hooks (no unsafe pooling) |
| `src/synchronization` | Fence/barrier instrumentation and validation helpers |
| `src/compatibility` | Verified workarounds such as the DSA depth-clear fallback |
| `src/profiling` | Opt-in buffered counters/snapshots; no per-call disk I/O |
| `src/hardware` | Intel Battlemage/driver detection and flag gating |

All features are independently gated and default off unless verified for the
matching profile. Safe mode returns genuine driver pointers for every function.
Context-specific state is keyed by `HGLRC` with thread-local current-context
tracking on `wglMakeCurrent`; operations depending on current bindings query
the real driver unless a conservative cache has been proven complete.
Evidence status of each component is tracked in `PROJECT_STATE.md`; full
design details are in `docs/architecture.md`, `docs/wgl-dispatch.md` and
`docs/opengl-interception.md`.

---

## 6. Methodology

### 6.1 Principles

- Only real measurements on the actual B580 with verified `GL_VENDOR` /
  `GL_RENDERER` are accepted. Software renderers (GDI Generic, WARP, llvmpipe,
  SwiftShader) are rejected.
- Separate diagnostic runs from clean measurements; warm up before measuring;
  perform at least five clean measured runs for important comparisons; report
  variance and raw data; keep raw files local and publish sanitized summaries
  tied to a commit SHA.
- Hold resolution, settings, world seed, camera path, Java memory, paths and
  cache conditions fixed for A/B comparisons. Disable caps and VSync only in
  the dedicated test profile.
- No competing GPU benchmarks or duplicate game processes.
- Correctness before performance: a missing-geometry or reduced-quality result
  is a failure, not a performance gain. Any regression is reverted/disabled.
- Cloud CI does not prove B580 compatibility; hardware validation is run
  locally on the target machine.

### 6.2 Configurations to measure

| Configuration | Purpose | Status |
|---|---|---|
| Vanilla (isolated copy) | Baseline | pending measurement |
| Sodium | Renderer baseline | pending measurement |
| Sodium + Voxy | Primary target | pending measurement |
| Multiple LOD distances | Scaling and streaming | pending measurement |
| Heavy terrain + deterministic camera path | Stress / stutter capture | pending measurement |
| Iris / shaders when compatible | Visual / performance compatibility | pending measurement |
| Extended soak | Stability / leaks | pending measurement |

### 6.3 Scenarios (A-L matrix from the playbook)

Static terrain; large LOD; 360-degree rotation; high-speed flight; new-terrain
streaming; dense forest; mountains / long visibility; water / transparency;
cold vs warm shader cache; extended stability; rapid LOD distance changes. The
letter-to-scenario mapping and any remaining scenario definition are to be
frozen in the runner configuration; **all scenarios are pending measurement**.
Pre-generated terrain must be separated from generation-heavy streaming tests.

### 6.4 Instrumentation and evidence pipeline

- **Headless-first policy (mandatory gate):** routine automated testing must
  not launch visible Minecraft windows, use simulated input, repeat desktop
  screenshots or depend on foreground focus. The headless harness must
  demonstrate, with structured evidence: no visible Minecraft window; active
  Intel Arc B580 OpenGL context; actual Voxy rendering; continuously advancing
  frames; valid non-black framebuffer output captured directly from OpenGL;
  valid GPU timer queries; automated world loading; automated benchmark
  completion; and structured telemetry output. Minecraft dedicated-server mode
  is not graphical headless client execution; software rendering is never
  accepted.
  Visible-window fallback requires documented blocker and owner approval.
  Status: **pending measurement** unless all conditions are verified locally.
- **In-game control (Stage C):** Fabric client mod `ArcGL Diagnostics` under
  `integrations/minecraft/arcgl-diagnostics`. Gradle bootstrap build succeeded
  for Minecraft 26.2 / Loom 1.19.7 / Java 25; the loopback-only authenticated
  HTTP control contract and telemetry slice are partially implemented
  (`/status`, `/hardware`, `/metrics`, `/rendering`, `/voxy`, `/errors`,
  `/camera/set`, `/screenshot`, `/game/quit`). Status **PARTIAL** until the
  authenticated minimal slice is verified on the real B580 with hidden-window
  rendering and graceful quit is proven.
- **Metrics to collect:** MC/mod versions, GL vendor/renderer/version/
  extensions, backend, world/camera, render/LOD distance, loaded chunks, frame
  times, render-thread activity, chunk rebuilds, heap/GC, GL debug messages;
  Voxy visible/culled sections, indirect command counts/capacity, generation
  and upload queues, allocations, depth attachments, compute/culling/sync
  timings where inspectable. Unavailable metrics are recorded as null with a
  reason, never as zero.
- **GPU timing:** delayed timer queries without nesting incompatible queries or
  blocking the render thread; no hot-path `glFinish`; expensive readbacks,
  depth captures and screenshots are separate diagnostic passes that preserve
  GL state and errors.
- **External correlation:** PresentMon 2.3.1 CLI / ETW / WPR for presentation
  metrics, kept distinct from in-process render timing; Intel GPA/GPUView/WPR
  as appropriate. Integration is **pending measurement**.
- **Native microbenchmarks:** standalone x64 WGL executables with hidden
  windows or hardware offscreen contexts; print vendor/renderer/version/build;
  validate outputs so silent no-ops are not counted as performance; measure
  CPU submission, GPU execution and synchronization separately; cold/warm
  cache states.
- **Artifacts:** raw local data under `reports/local/benchmarks/<timestamp>/`
  (git-ignored); sanitized summaries under `reports/benchmarks/` in schema
  `arcgl.benchmark.summary.v1` (fields: `run_id`, `commit_sha`, `branch`,
  `driver`, `gpu`, `benchmark_version`, `config`, `settings`,
  `fps{avg,median,low_1pct,low_0_1pct}`,
  `frametime_ms{p50,p95,p99,p999}`, `cpu_time_ms`, `gpu_time_ms`, `vram_mb`,
  `correctness`, `stability`, `variance`, `decision`, `source_path`).
  `reports/benchmarks/` currently contains only `.gitkeep`; no sanitized run
  summaries exist yet.

---

## 7. Metric definitions

### 7.1 Frame intervals, mean and median FPS

Let `t_1 ... t_N` be the measured frame intervals in milliseconds between
consecutive presented frames, excluding warm-up and any diagnostic passes.

- **Mean FPS** = `N / sum(t_i / 1000)` = `1000 * N / sum(t_i)`.
- **Median FPS** = `1000 / median(t_i)` (reciprocal of the median frame
  interval; the analysis script must state whether the even-`N` median
  averages the two middle intervals).

### 7.2 Definition of 1% and 0.1% lows

The initial definition in `docs/benchmarking.md` is the **mean of the worst
1% / 0.1% frames**, expressed as FPS:

1. Sort frame intervals ascending: `t_(1) <= t_(2) <= ... <= t_(N)`.
2. For a fraction `p` (`p = 0.01` for the 1% low, `p = 0.001` for the 0.1%
   low), let `k = max(1, ceil(p * N))`.
3. The worst `k` intervals are the largest intervals
   `t_(N-k+1) ... t_(N)` (the slowest frames).
4. Report the low as the reciprocal of the mean worst-frame interval:
   - `low_p_ms = (1/k) * sum(t_worst_k)`
   - `low_p_fps = 1000 / low_p_ms = 1000 * k / sum(t_worst_k)`
   - **1% low FPS** uses `p = 0.01` (`k = max(1, ceil(0.01 * N))`).
   - **0.1% low FPS** uses `p = 0.001` (`k = max(1, ceil(0.001 * N))`).

Equivalently, the low is computed from the mean of the worst frames rather
than from a single worst frame (unless `k` rounds to 1 at small `N`, which the
runner must record together with `N`). Display rounding (intended: one decimal
place for FPS, two for milliseconds) and the exact quantile method for
frametime percentiles must be frozen in the analysis script before baseline
collection; the analysis implementation and measured low values are **pending
measurement**.

### 7.3 Frametime percentiles and other metrics

- **Frametime percentiles:** p50, p95, p99 and p99.9 of the measured frame
  interval distribution in milliseconds; percentile interpolation method and
  rounding to be locked with the analysis script (**pending measurement**).
- **CPU / GPU frame time:** submission/execution timing from delayed timer
  queries for native microbenchmarks and PresentMon/instrumentation for game
  runs, reported separately from presentation FPS (**pending measurement**).
- **VRAM/RAM:** reported in MB/GB when reliably available; temperatures and
  clocks subject to telemetry availability (**pending measurement**).
- **Correctness / stability:** PASS/FAIL from visual, API-error and stability
  checks; a failure disqualifies performance gains.
- **Variance:** dispersion across the at-least-five clean runs (to be defined
  with the analysis script before comparison; **pending measurement**).
- **Decision:** `KEEP` (retain change), `REVERT` (revert/disable regression) or
  `INVESTIGATE` (inconclusive or unsafe); defect confirmations use `CONFIRMED`.
  No optimization has a `KEEP` decision yet.

---

## 8. Baseline results

> **All cells in this section are `pending measurement`.** No clean baseline
> run set exists yet; only a single manual launch, native probe EXP-0001 and
> the diagnostic proxy self-test have been executed.

### 8.1 Performance summary placeholder

| Config | Runs | Avg FPS | Median FPS | 1% low | 0.1% low | FT p50 ms | FT p95 ms | FT p99 ms | FT p99.9 ms | CPU ms | GPU ms | VRAM MB | Correctness | Stability | Variance | Decision |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Vanilla (isolated) | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement |
| Sodium | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement |
| Sodium + Voxy (baseline) | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement |
| Sodium + Voxy + ArcGL depth-clear fallback | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement | pending measurement |

### 8.2 Scenarios A-L placeholder

| Scenario group | Runs (>=5 clean) | Status |
|---|---|---|
| Static terrain / large LOD / rotation / flight | pending measurement | pending measurement |
| New-terrain streaming / dense forest / mountains | pending measurement | pending measurement |
| Water / transparency / shaders when compatible | pending measurement | pending measurement |
| Cold vs warm shader cache | pending measurement | pending measurement |
| Extended stability / rapid LOD distance changes | pending measurement | pending measurement |

### 8.3 Visual validation placeholder

| Check | Status | Notes |
|---|---|---|
| Valid identical-camera baseline visual capture | **pending measurement** | A historical manual baseline screenshot exists locally (`reports/local/screenshots/baseline_2026-12-15_14.15.07.png`); routine validation requires hidden-window direct OpenGL framebuffer capture, not desktop screenshots |
| Valid candidate visual capture with depth-clear workaround | **pending measurement** | Earlier candidate had Game Menu open and is excluded; capture must come from the headless harness on the real B580 |
| Distant terrain visible, LOD transitions, lighting, transparency, water, shadows | **pending measurement** | Requires headless ArcGL Harness/Diagnostics programmatic world loading, camera control and direct OpenGL framebuffer capture with identical settings |

Predeclared acceptance thresholds based on baseline noise: **pending
measurement** (must be fixed after baseline variance is known and before any
optimization comparison).

---

## 9. Native microbenchmark matrix

Standalone x64 C++ WGL tests are to compare operations with output validation,
delayed timer-query collection and separate CPU submission / GPU execution /
synchronization metrics across workload sizes and cold/warm caches:

| Group | Operations | Status |
|---|---|---|
| Indirect draws | `glMultiDrawElementsIndirectCountARB`, `glMultiDrawElementsIndirect`, `glDrawElementsIndirect`; fixed-capacity GPU-generated commands, zeroed inactive counts, double/triple buffering, rings, persistent mapping, fences | pending measurement |
| Framebuffer clears/binds | `glClearNamedFramebufferfv`, `glClearBufferfv`, `glBindFramebuffer` | Diagnostic probe only (EXP-0001); performance matrix pending measurement |
| Buffers / uploads / mapping | `glBufferStorage`, `glMapBufferRange`, `glNamedBufferSubData`, persistent mapping, texture allocation/upload | pending measurement |
| Synchronization | `glMemoryBarrier`, `glFenceSync`, `glClientWaitSync`, `glBindBufferRange` | pending measurement |
| State / bindings / dispatch | `glBindTextureUnit`, `glUseProgram`, `glDispatchCompute` | pending measurement |
| Shaders / textures | shader compile/link, texture allocation/upload | pending measurement |

No synchronous GPU readbacks are introduced merely to obtain counts; no
unsafe generic substitution is made unless command-buffer semantics, bounds,
stride, count limits and visual equivalence are proven.

---

## 10. Experiments, decisions and failed/unverified work

| ID / item | Description | Status / decision | Evidence / reason |
|---|---|---|---|
| EXP-0001 | Native WGL probe of DSA depth clear on B580 / 32.0.101.8991 | **CONFIRMED** (defect) | Deterministic no-op on DSA immutable objects when target unbound; proxy workaround passes diagnostic self-test 20/20 on B580; in-game A/B pending measurement |
| Candidate in-game screenshot | Candidate screenshot intended as workaround evidence | **INVALID / NOT COUNTED** | Showed Game Menu; not an identical-camera A/B comparison |
| Shader bypass in Voxy | Disable chunk-bound culling / skip depth test in shader | **REJECTED** | Maintainer rejected as incorrect; Voxy is all-rights-reserved and not modified; ArcGL implements the driver-side workaround instead |
| Generic MDI substitution | Replace `glMultiDrawElementsIndirectCountARB` with `glMultiDrawElementsIndirect(drawcount=maxDrawCount)` | **INVESTIGATE / UNSAFE GENERICALLY** | Not implemented: requires guaranteed-zero inactive entries and matching sync/visibility semantics; benchmark first |
| Indirect-count slowdown | Is it still present on driver 32.0.101.8991? | **UNVERIFIED / pending measurement** | Public reports on older driver 32.0.101.8425 only; IGCIT #1350 closed without fix |
| State cache / shader cache / buffer pooling | Speculative CPU overhead reductions | **PENDING MEASUREMENT** | Flags default off; need equivalence tests and measured gain |
| Driver update retest | Check whether newer Intel driver fixes the defect | **PENDING APPROVAL / NOT TESTED** | Driver updates are not installed without owner approval |
| Proxy self-test | Hardware validation of loader, wrapper semantics, safe mode | **PASS 20/20** on B580 (diagnostic GCC build) | `PROJECT_STATE.md`; local `build/diag/arcgl.log`; MSVC release build pending toolchain |

Decision badge meanings for future optimization experiments: **KEEP** = keep
the change (correct and measurably beneficial within predeclared thresholds);
**REVERT** = revert/disable (correctness failure or regression); **INVESTIGATE**
= inconclusive, unsafe or needs more evidence.

---

## 11. Limitations

- **No benchmark numbers yet:** baseline suite, scenarios A-L, native timer
  query matrix and telemetry integration are not completed; all performance
  sections are pending measurement.
- **Target specificity:** verified only on Intel Arc B580 12 GB, driver
  32.0.101.8991, Windows 11 build 26300. Other drivers/GPUs/Windows builds
  require re-validation; the workaround allowlist is driver-specific.
- **Incomplete in-game control / headless gate:** `ArcGL Diagnostics` is
  PARTIAL; the mandatory headless-first validation gate (hidden Minecraft +
  Voxy rendering on B580, continuously advancing frames, direct OpenGL
  framebuffer capture, GPU timer queries, programmatic world loading/camera,
  graceful quit) has not yet been demonstrated end-to-end. Visible-window
  launches, desktop screenshots, simulated input and focus-dependent runs are
  not acceptable routine evidence; any visible-window fallback needs approval.
- **Toolchain gap:** MSVC Build Tools and Windows SDK are absent locally, so
  local C++ builds are GCC diagnostic-only and not release-validated. GitHub
  Actions CI has not been created yet; cloud CI would not prove B580 behavior.
- **Inventory gaps:** sanitized inventory currently has `gl: null` and nested
  local tool paths pending sanitizer fixes; ReBAR and PCIe link state were not
  reliably detectable and remain unknown. Raw local files are not published.
- **Measurement noise sources:** Minecraft focus loss pauses/opens the Game
  Menu and may minimize; the original `Everything Voxy` instance includes a
  dynamic-FPS mod; shader compilation and chunk streaming cause run-to-run
  variance; first-run cache state differs from warm runs.
- **Attribution limits:** Spark-style CPU profiles can misattribute async GPU
  work; public Voxy #333 / IGCIT #1350 reports are symptoms, not confirmed root
  causes. Internal Intel ICD mechanism for EXP-0001 is unknown.
- **Third-party licensing:** Voxy is all-rights-reserved; ArcGL never copies,
  vendors, patches or redistributes Voxy code or JARs. Third-party workaround
  patches are not copied.
- **Unattributed GL message:** one Voxy startup `GL_INVALID_OPERATION` debug
  message is not yet attributed; the wrapper must not consume application GL
  errors.
- **Dashboard scope:** the local dashboard renders only sanitized summaries,
  metadata and optional `EXPERIMENTS.md`; synthetic fixture output is clearly
  marked and is never real hardware evidence.

_ArcGL is an independent compatibility and optimization project. It is not
affiliated with, endorsed by, or an official driver from Intel._

---

## 12. Recommended settings

Configuration reference (`arcgl.cfg` next to `arcgl_gl.dll`; environment
overrides use `ARCGL_<KEY>`, for example `ARCGL_SAFE_MODE=1`):

| Key | Default | Guidance |
|---|---|---|
| `safe_mode` | `0` | Set `1` for pass-through safe mode: every resolved pointer is the genuine driver pointer; use for rollback or A/B control |
| `profiling` | `0` | Enable only for diagnostics; buffered counters/snapshots, no per-call disk I/O; measure disabled overhead and keep off for clean benchmarks |
| `state_cache` | `0` | Experimental; only after equivalence tests prove skipped calls are safe; fail open when uncertain |
| `framebuffer_clear_workaround` | `auto` | Narrow DSA depth-clear fallback only when verified B580 / driver 32.0.101.8991 profile matches; off otherwise |
| `indirect_draw_workaround` | `0` | Disabled until native benchmarks and semantics-equivalence checks justify a change |
| `shader_cache` | `0` | Experimental program-binary cache research; preserve user caches and program semantics |
| `experimental` | `0` | Never enabled by default |
| `profile` | `auto` | Verified hardware/driver profile selection; unknown configurations fail open |

Restart the game after changing flags; rollback is restart-based. Disable
VSync and frame caps only in the dedicated benchmark profile, never in normal
play. Validate only in the isolated `ArcGL Lab` instance and leave original
instances untouched.

---

## 13. Rollback

1. **Instant disable:** set `safe_mode=1` in `arcgl.cfg` (or
   `ARCGL_SAFE_MODE=1` in the isolated instance environment) and restart. Every
   resolved function pointer is the genuine driver's pointer; no compatibility
   wrapper runs.
2. **Remove interception:** delete the
   `-Dorg.lwjgl.opengl.libname=...` JVM argument from the isolated `ArcGL Lab`
   `instance.cfg` and restart; LWJGL loads the default `opengl32` again.
3. **Scripted rollback (per `docs/rollback.md`):**
   `powershell -ExecutionPolicy Bypass -File scripts/uninstall-test.ps1`.
   The script is documented for the `prism-data/` sandbox layout: restores the
   backed-up isolated `ArcGL Lab` `instance.cfg` from timestamped backups under
   `reports/local/backups/` (or strips only the ArcGL JVM argument), removes
   ArcGL configuration/copies from the isolated lab directory, leaves the
   original Prism data directory and original instances untouched, and can
   optionally delete `prism-data/` with `-RemoveSandbox`. Because the active
   `ArcGL Lab` instance currently lives under the normal Prism data directory
   (not only in the sandbox copy), verify the script's target path before
   relying on it and apply the manual step 2 if needed.
4. **Full cleanup:** deleting `prism-data/`, `arcgl_gl.dll`, `arcgl.cfg`,
   `build/` and local `reports/local/` removes every artifact ArcGL creates.
   No system files, drivers, registry keys or user-wide installations exist to
   clean up.

---

## 14. Reproducibility and dashboard regeneration

The local static dashboard generator is `tools/generate_dashboard.py`
(standard-library Python 3.13 only; inline CSS/JS; no CDNs) and the report
checker is `tools/sanitize_report.py`.

```powershell
# Regenerate the local dashboard from sanitized summaries (empty state until data exists)
python tools/generate_dashboard.py --input reports/benchmarks --output reports/local/dashboard.html

# Optional explicit title, experiments file, metadata file or direct JSON inputs
python tools/generate_dashboard.py --input reports/benchmarks --output reports/local/dashboard.html --title "ArcGL Performance Dashboard"
python tools/generate_dashboard.py --input reports/local/benchmarks/2026-12-15T00-00-00 --output reports/local/dashboard.html

# Smoke-test fixture (synthetic values; git-ignored, never publish)
python tools/generate_dashboard.py --input reports/local/dashboard_fixture --output reports/local/dashboard_fixture/dashboard.html --title "ArcGL Synthetic Fixture Dashboard (NOT REAL DATA)"

# Verify generated output has no absolute paths or external URLs
python tools/sanitize_report.py reports/local/dashboard.html
```

Input handling:

- `--input` accepts directories or files. Directories are scanned recursively
  for `.json` files and `EXPERIMENTS.md`. Local raw result directories can be
  passed directly; recognized sanitized summary JSON files are rendered, while
  raw CSV/log files and unrecognized probe JSON files are not turned into
  benchmark values (unrecognized JSON produces a warning).
- Recognized summaries: schema `arcgl.benchmark.summary.v1` (object with
  `runs` list or single run), or a generic top-level JSON list of run objects.
- Optional metadata JSON with schema `arcgl.dashboard.meta.v1` (or keys
  `confirmed_defects` / `hypotheses`) overrides the clearly marked embedded
  defaults for the confirmed defect and hypotheses sections.
- Optional `EXPERIMENTS.md` (or `--experiments`) renders experiment cards and
  `KEEP` / `REVERT` / `INVESTIGATE` / `CONFIRMED` badges. If no experiments file
  is supplied, the repository-root `EXPERIMENTS.md` is used.
- With no runs, the dashboard shows **"No measured data yet"**, cards with dash
  values and no invented numbers.
- Displayed paths are sanitized (repo-relative paths or
  `<local>/<basename>`); all dynamic text is HTML-escaped and inline JSON is
  escaped for the `<script>` context.
- `reports/local/` is git-ignored; `reports/benchmarks/` holds only sanitized
  summaries (currently just `.gitkeep`). Publish only sanitized summaries after
  review; never commit raw logs, saves, screenshots, tokens or fixture output.

---

## 15. References

- Voxy repository and issue #656 (OPEN): https://github.com/MCRcortex/voxy ,
  https://github.com/MCRcortex/voxy/issues/656
- Voxy issue #333 (OPEN): https://github.com/MCRcortex/voxy/issues/333
- IGCIT issue #1350 (CLOSED / completed, support request):
  https://github.com/IGCIT/Intel-GPU-Community-Issue-Tracker-IGCIT/issues/1350
- Intel community report on `glClearNamedFramebufferfv`:
  https://community.intel.com/t5/Graphics/OpenGL-DSA-error-glClearNamedFramebufferfv-has-no-effect-in-4-5/td-p/1156802
- Magnum OpenGL workarounds (`intel-windows-broken-dsa-framebuffer-clear`):
  https://doc.magnum.graphics/magnum/opengl-workarounds.html
- LWJGL: https://github.com/LWJGL/lwjgl3
- Khronos OpenGL Registry: https://registry.khronos.org/OpenGL/
- Khronos OpenGL Wiki: https://wikis.khronos.org/opengl/

Project-internal references: `PROJECT_STATE.md`, `EXPERIMENTS.md`,
`reports/research.md`, `reports/latest-summary.md`, `docs/benchmarking.md`,
`docs/architecture.md`, `docs/battlemage.md`, `docs/driver-bugs.md`,
`docs/voxy.md`, `docs/installation.md`, `docs/rollback.md`,
`reports/system_inventory.json`.
