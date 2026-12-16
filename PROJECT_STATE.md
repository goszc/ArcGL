# ArcGL Project State

_Last updated: 2026-12-15 (UTC) — migration checkpoint under Operational Engineering Playbook v2_

## Active branch and commits
- Integration branch: `develop`
- Latest `develop` SHA at this update: `406f8212ec9e2255e5e0ed4adc5791dbc9b9a10e` — merge of PR #24 (`feat/voxy-pass-telemetry`), after PRs #19/#20/#21/#22/#23 (see Next Engineering Phase ledger below).
- Hardware-validated code (C++ P0-A + P0-B): PR #21 MSVC Release artifact `arcgl-windows-x64-Release` `arcgl_gl.dll` SHA-256 `C6DF63F21B6069BB0AA2880F46EE07ACC65ECCE9C12A548CAB3E2274AB83C5D3` (unit tests, proxy selftest On + safe-mode PASS on B580/8991; paired A/B/C matrices run with this DLL). No C++ source changed after PR #21; PR #22/#24 are Python/Java/docs only.
- Hardware-validated mod artifact: PR #24 CI jar `arcgl-diagnostics-0.1.0.jar` SHA-256 `056083140D3A6BEE75A369C84953FEEF73F0F74CA131E691C517C004EF812DC0` (pass telemetry B580 run and live `/passes` API validated; see report §6).
- `main` SHA: `e15bd8e` (`docs: add ArcGL project specification`); promote `develop` to `main` via PR when release checklist is complete.
- Merged PRs this phase: #17 (ledger `15b8788`), #19 (`52711a8`), #20 (`12929ba`), #22 (`51825bf`), #21 (`ac2cfa2`), #23 (`c749ac3`), #24 (`406f821`).
- Issues: #1–#14, #18 tracking; no closures yet pending final acceptance criteria.
- Repository: https://github.com/goszc/ArcGL (**PUBLIC**; content/history treated as public; do not change visibility or rewrite history without owner approval)
- Remote `origin`: https://github.com/goszc/ArcGL.git

## Hardware and software (current)
- Windows 11 Pro, build 26300.250914-1900, x64; Ryzen 7 5700X (8C/16T), 16 GB DDR4-3200.
- Intel Arc B580 12 GB (PCI `8086:E20B`), driver `32.0.101.8991` (2026-08-23); official ICD `igxe2hpgicd64.dll`.
- GL observed: Intel / `Intel(R) Arc(TM) B580 Graphics`, GL 3.3.0 core in Minecraft, 4.6.0 core in native probe, build `32.0.101.8991`.
- Prism Launcher 12.0.0; original instances `Everything Voxy` (MC 26.2, Fabric 0.19.5, LWJGL 3.4.1, Voxy 0.2.19-beta, Sodium 0.9.1, Iris 1.11.2, BSL shader) and `Fabulously Optimized` (MC 26.4).
- Java: Microsoft OpenJDK 25.0.5.1 (full JDK incl. javac/javap) at Prism `java-runtime-epsilon`.
- Tooling: CMake 4.4.4, Ninja 1.13.2, Git 2.56.1, Python 3.13.17, PresentMon 2.3.1 CLI, WPR, GPU-Z, MSI Afterburner/RTSS; Gradle 9.8.2 + Fabric Loom 1.19.7 + Fabric API 0.161.0+26.2 downloaded locally under git-ignored `.tools/`.
- MSVC Build Tools/Windows SDK absent locally; local C++ builds are GCC 16.2.0 diagnostic-only. CI will build with MSVC on Windows runners.

## Migration checkpoint table (capability → status → evidence → next action)

| Capability | Status | Evidence (current/historical) | Next action |
|---|---|---|---|
| Repo + spec + docs bootstrap | VERIFIED | `goszc/ArcGL` is **PUBLIC** (verified); commits `e15bd8e`, `6403e03`; research in `reports/research.md`; stale private wording corrected in PR #19 | Treat committed content as public; owner approval for history/settings changes |
| System inventory + sanitized publishing | VERIFIED (current tree) | PR #19 `52711a8`: `reports/system_inventory.json` sanitized (0 local path/username/machine hits), recursive sanitizer in `scripts/discover_system.ps1`, audit `reports/public-exposure-audit.md`; old commits still contain historical paths | Optional owner-approved history cleanup; keep raw local |
| GitHub labels + tracking issues | VERIFIED | 18 labels; issues #1–#14 + #18 created | Link PRs; close issues only with evidence |
| DSA clear root-cause repro | VERIFIED (broader matrix) | EXP-0001/0004 + P0-B PR #21 121-case probe: 79 PASS / 42 DIVERGENT; unbound fv depth fails for DSA immutable and classic mutable D24/D32F/D24S8 at 64/1024/1920 sizes + 4x multisample; iv/fi/color pass | Re-run on newer approved drivers; retire profile flags when fixed |
| ArcGL native proxy (`arcgl_gl.dll`) | VERIFIED (MSVC Release artifact, B580) | PR #21 artifact SHA-256 `C6DF63F2…83C5D3`; unit + proxy selftest On/safe-mode PASS on B580/8991; isolated MSVC diagnostic; context-aware dispatch PR #20 merged; GCC diagnostic CTest 7/7 PASS | Re-run selftests after any C++ change |
| Depth-clear workaround in-game loading | PARTIAL | Normal Prism lab launch with `-Dorg.lwjgl.opengl.libname`; `build/diag/arcgl.log` shows hardware B580 verified; Voxy created | Complete programmatic A/B terrain validation (needs Stage C mod) |
| Voxy in-game terrain A/B | PARTIAL | Baseline screenshot `reports/local/screenshots/baseline_2026-12-15_14.15.07.png`; candidate screenshot `arcgl_workaround.png` had Game Menu and is NOT valid comparison | Use ArcGL Diagnostics camera/screenshot endpoints for identical-position comparison |
| Fabric `ArcGL Diagnostics` mod | VERIFIED (headless control + pass telemetry) | PR #24 merged `406f821`; CI jar SHA-256 `05608314…12DC0`; hidden control/API + frame/GPU telemetry + version-gated Voxy pass profiling; `/passes` live API, raw JSONL/CSV export, `analyze_passes.py` all validated on B580 | Default `frame-only`; protocol-valid overhead check; expand scenarios |
| Isolated lab instance with existing Prism account | VERIFIED (user-authorized normal Prism) | `ArcGL Lab` added under normal `%APPDATA%\PrismLauncher\instances\ArcGL Lab` using existing account; original `Everything Voxy` untouched; sandbox copy in `prism-data/` (offline wizard unusable) | Keep original instances untouched; ensure scripts only touch `ArcGL Lab` |
| Native microbenchmark matrix | VERIFIED (GCC diagnostic, single run) | `benchmarks/microbench_gl.cpp`; `reports/local/microbench/microbench_initial.json`; 142 entries, 117 ok, 25 validation_failed; EXP-0004 | Rebuild/run MSVC CI artifact; no MDICount 30ms GPU slowdown on 8991; record mapped PARAMETER_BUFFER rejection |
| Prism/launcher automation + runner | VERIFIED (headless) | `tools/run_benchmark.py` + `tools/arcgl_diag.py`; runner smoke exit 0; `20261215-151406-runner_smoke_headless/result.json`; EXP-0002 | Add alternated runs/scenarios/PresentMon; harden crash recovery |
| External telemetry (PresentMon/ETW) | PARTIAL | PresentMon 2.3.1 CLI option in runner; WPR located; not yet collected/presented | Run PresentMon on hidden-window runs; separate presentation vs internal timing |
| Paired baselines / scenarios A–L | PARTIAL | Headless paired static_terrain: primary A/B/C 18/18 valid, A→C +2.93% (CI −5.21..+11.77) INVESTIGATE; confirmation A/C 12/12 valid, +9.22% (CI −10.42..+33.16) not_confirmed; EXP-0006/0007/0008; old non-alternated EXP-0005 retained as historical | Run overhead validation and additional scenarios (rotation/flight/streaming/LOD/water/shaders/stability) with paired protocol |
| CI / MSVC builds / packaging / draft release | PARTIAL | PR #19–#24 CI: MSVC Debug/Release + Fabric green; CodeQL pending/slow; MSVC PR #21 artifact downloaded/validated on B580; draft release not prepared | Regenerate dashboard/release draft after docs/ledger PR; public release requires approval |
| Dashboard + technical report | VERIFIED (tooling, empty/real summary generated) | `tools/generate_dashboard.py`, `tools/sanitize_report.py`, `docs/report.md`; local dashboard generated from summary | Regenerate/publish dashboard after final measurements |

## Confirmed defect (B580, 32.0.101.8991)
`glClearNamedFramebufferfv(fbo, GL_DEPTH, 0, {value})` returns `GL_NO_ERROR` and
silently leaves the depth attachment unchanged when `fbo` is not the current
draw framebuffer. Verified by the 121-case P0-B probe (79 PASS / 42 DIVERGENT):
DSA immutable and classic mutable targets, D24/D32F/D24S8, 64x64/1024x1024/1920x1080,
default or other FBO bound, 4x multisample D24 renderbuffers, scissor and clamp
cases. Bound named clears and bind + `glClearBufferfv` write correctly.
`glClearNamedFramebufferiv(GL_STENCIL)`, `glClearNamedFramebufferfi(GL_DEPTH_STENCIL)`
and color clears pass natively. Auto repair is limited to verified `fv + GL_DEPTH`;
ArcGL proxy/semantics selftests validate fallback state restoration, errors,
pass-through counters and safe mode.

## Known pitfalls
- PowerShell 5.1 is `powershell.exe`; `pwsh` is not installed. Passing an argument array with spaces to `Start-Process` joins without quoting; pass a single pre-quoted argument string.
- Voxy is all-rights-reserved: never store/repackage Voxy source or JARs. Reading/inspecting installed JAR for interfaces is allowed; no invented method names.
- Prism instances use `minecraft/` (not `.minecraft/`).
- Sandbox Prism copy lacks account and opens first-run wizard; normal Prism has the user's account. Launch lab instance from normal Prism data dir, never original `Everything Voxy`.
- Minecraft pauses/opens Game Menu on focus loss and may minimize; programmatic control must use direct APIs, not simulated keys. Screenshot via `Screenshot.grab` API in mod.
- `ArcGL Lab` `instance.cfg` currently has quoted JvmArgs containing `-Dorg.lwjgl.opengl.libname=...`; Prism rewrote it after launch. Update via script carefully.
- Fabric API 0.161.0+26.2 has no `HudRenderCallback`; use narrow `Minecraft.renderFrame(Z)V` Mixin (verified method exists via `javap`).
- `IVoxyRenderSystemHolder.getNullable()` static and `VoxyRenderSystem.addDebugInfo(List)` / `getViewport()` / `getEngine()` inspected from installed JAR; VoxyConfig public fields (`enabled`, `enableRendering`, `sectionRenderDistance`); use reflection to avoid compile dependency.

## Build / test commands
- C++ diagnostic: `cmake -S . -B build/diag -G Ninja -DCMAKE_BUILD_TYPE=Release -DARCGL_ALLOW_NON_MSVC_DIAGNOSTIC=ON && cmake --build build/diag`
- Unit: `build/diag/arcgl_unit_tests.exe`; proxy hardware self-test: `build/diag/arcgl_proxy_selftest.exe` (skip code 77 without hardware GL 3.3).
- Mod build: `$env:JAVA_HOME="$env:APPDATA\PrismLauncher\java\java-runtime-epsilon"; .tools/gradle-9.8.2/bin/gradle.bat -p integrations/minecraft/arcgl-diagnostics build --no-daemon --console=plain`
- Lab launch: `prismlauncher.exe --launch "ArcGL Lab" --world "New World"` (normal Prism data dir).

## Gate C — first programmatic control evidence (2026-12-15)
- `ArcGL Diagnostics 0.1.0` built with Gradle 9.8.2/Loom 1.19.7 for MC 26.2 and loaded into isolated `ArcGL Lab` (normal Prism account, user-authorized). Session `ses_a12554b17eebc545126071c8` on 127.0.0.1:8765; unauthorized request returned 401.
- Authenticated `/status` on real B580: `ready=true`, `renderer=Intel(R) Arc(TM) B580 Graphics`, `gl_version=3.3.0 - Build 32.0.101.8991`, 245 extensions, KHR_debug=true, 329 loaded chunks, Voxy 0.2.19-beta enabled, GPU timer queries available.
- `/voxy`: IrisVoxyRenderPipeline / MDICSectionRenderer, active LOD distance 9 sections, depth bounding target 1920x1080, geometry 9322 sections, Voxy allocations 28 buffers/2251 MB + 5 textures/565 MB, debug runtime lines.
- `/camera/set`, `/world/state` (time/weather via integrated server commands), `/screenshot` (3,467,241 byte PNG), `/benchmark/start` + `/jobs/{id}` (115 frames, avg 37.7 fps during first C1 test with Iris/BSL), `/game/quit` graceful stop verified; ArcGL stats: 3091/3091 `glClearNamedFramebufferfv` calls wrapped, 0 pass-through.
- A/B experiments (visible window, historical; now superseded by headless policy):
  - Iris shaders disabled (`enableShaders=false`): Voxy switches to `NormalRenderPipeline` + `RenderProperties[isZero2One=true, isReverseZ=true]`; workaround run (`workaround_noiris`, ArcGL wrapper active) 316.3 avg FPS / GPU 2.52 ms vs native (`native_noiris`, no ArcGL) 126.2 avg FPS / GPU 6.98 ms at identical camera/time; geometry ~9.2k sections. Both screenshots show far terrain and `Voxy depthBoundingBuffer` contents still need readback proof; FPS difference must be re-tested headlessly with alternated runs (do not treat single runs as conclusive).
- **Policy change:** headless-first mandatory. Visible-window launches via Prism/normal account stop for routine tests; no simulated keys/screenshots. Implement hidden GLFW window Mixin (`GLFW_VISIBLE=FALSE`, suppress `glfwShowWindow`, no monitor switch), `pauseOnLostFocus=false`, `inactivityFpsLimit=minimized`, remove Dynamic FPS from benchmark lab, direct OpenGL framebuffer/depth capture, and window visibility telemetry.

## Gate C headless validation (2026-12-15) — PASSED
Evidence (raw local): `reports/local/steps/headless_c1_gate.json`, `reports/local/steps/headless_native_noiris.json`, `reports/local/benchmarks/20261215-151406-runner_smoke_headless/result.json`, captures `reports/local/screenshots/headless_c1_gate.png` / `headless_native_noiris.png`. PoC runner: `python tools/run_benchmark.py --tag runner_smoke_headless --launch --quit --settle-seconds 22 --warmup-ms 3000 --duration-ms 4000 --camera=-2.4,110.0,244.9,180.0,15.0 --no-capture` exit 0.
- **Hidden window:** Java/GLFW window created `1280x720`, `GLFW_VISIBLE=false`, `GLFW_FOCUSED=false`, `GLFW_ICONIFIED=false`, `glfw_monitor=0`, `MainWindowHandle=0`. `MinecraftWindowMixin` suppresses `glfwShowWindow`; `WindowHeadlessMixin` modifies create args via `@ModifyVariable` (no Sodium redirect conflict) and suppresses `glfwSetWindowMonitor`. No simulated input, no desktop screenshots.
- **Anti-throttle profile (isolated `ArcGL Lab` only):** options written UTF-8 no-BOM: `fullscreen:false`, `exclusiveFullscreen:false`, `pauseOnLostFocus:false`, `inactivityFpsLimit:"minimized"`, `maxFps:260`, `enableVsync:false`, `renderDistance:8`, `simulationDistance:8`. Dynamic FPS jar moved to `ArcGL Lab/minecraft/mods-disabled/`; Iris `enableShaders=false` for reverse-Z Voxy test lane.
- **Active B580 OpenGL:** `GL_VENDOR=Intel`, `GL_RENDERER=Intel(R) Arc(TM) B580 Graphics`, `GL_VERSION=3.3.0 - Build 32.0.101.8991`, 245 extensions, KHR_debug=true. Software renderers rejected by runner.
- **Actual Voxy rendering:** Voxy 0.2.19-beta render system present, NormalRenderPipeline + MDICSectionRenderer, `RenderProperties[isZero2One=true, isReverseZ=true]`, ~5419–5423 geometry sections, Voxy debug lines (Buf/Tex, UC/GC, Voxy frame runtime). ArcGL wrapper log/stats: 6195/6195 named depth clear calls wrapped in workaround run.
- **Frames advancing + GPU queries:** headless workaround run 127.38 avg FPS / median 130.79 / 1% low 82.27 / 0.1% low 77.85; frametime avg 7.85ms, p99 11.61ms; GPU timer queries available, 638 samples avg 6.74ms (p95 8.42ms). Headless native run 131.93 avg FPS / GPU 6.48ms. Frames continuously advancing, paused=false, render_thread_active=true.
- **Automated world loading:** mod `POST /world/load {"world_id":"New World"}` loads single-player world asynchronously from title screen; runner polls until ready + Voxy present. Prism `--world` was not passed into this headless path (hidden title screen waited); API loading now handles it.
- **Framebuffer output:** main render target captured through Blaze3D `Screenshot.takeScreenshot(RenderTarget, 1, callback)` / `CommandEncoder.copyTextureToBuffer`; PNG 1280x720, 1,171,016 bytes, SHA-256 recorded, non-black fraction 0.9544, opaque 1.0, 1631 sampled colors; visually inspected via image read.
- **Benchmark + telemetry + graceful quit:** runner start->poll job->collect metrics/errors->POST /game/quit; session file removed; no javaw/prismlauncher processes left; raw JSON tied to git SHA (dirty at time of run).
- **Driver safety finding (stop condition honored):** direct `glReadPixels` on hidden WGL back buffer and `glGetTexImage` on Voxy depth texture both crashed `igxe2hpgicd64.dll+0x60058` (EXCEPTION_ACCESS_VIOLATION; hs_err_pid14480.log, hs_err_pid21212.log). Both raw paths removed; `GET /voxy/depth` now returns `available:false` with reason and no GL call; visual evidence uses main render-target capture only. No TDR/security change.
- **Voxy A/B observation (headless, no Iris, reverse-Z=true):** native and ArcGL captures are visually equivalent (cloud animation accounts for small differences); Voxy 0.2.19 geometry/debug lines present in both. Workaround had ~3.4% lower avg FPS (127.38 vs 131.93) in a single non-alternated run; this is within/near run noise and needs 5+ alternated runs. Voxy #656 bug was not visually reproduced on installed 0.2.19-beta in this lane; standalone native probe still confirms driver DSA bug on 8991.
- **Representativeness:** historical visible-window native_noiris run (1920x1080 fullscreen, old profile) 126.2 fps / GPU 6.98ms vs hidden 1280x720 native headless 131.9 fps / GPU 6.48ms; same order and GPU/frame-time balance; not a same-resolution controlled visible comparison (policy forbids routine visible runs).
- **Agent deliverables merged locally:** CI workflows, PowerShell scripts, compare/dashboard/diagnostics Python tools, docs HTTP/API/diagnostics, upstream drafts, profile JSON (microbench target pending agent completion).

## MSVC Release artifact local validation (2026-12-15) — PASSED
- GitHub Actions run `49614802745` on commit `6b32d94`: **MSVC Debug (x64) success, MSVC Release (x64) success, Fabric diagnostics mod success**. CodeQL was still in progress / private-repo availability to be confirmed from the check list.
- Downloaded `arcgl-windows-x64-Release` artifact: `arcgl_gl.dll` 119,808 bytes, SHA-256 `4B8F64A763020F69962AB211900FB2DC698B4EDEA5A0F6E156565B3756379F6F`; MSVC-built `arcgl-diagnostics-0.1.0.jar` 84,963 bytes.
- On B580 / driver 32.0.101.8991: MSVC `arcgl_unit_tests.exe` exit 0 (`arcgl_unit_tests: PASS`); MSVC `arcgl_probe_dsa_clear.exe 3 3 1` reproduces silent no-op (named unbound 1,902,720 middle @0.25, 0 ones, error 0; control 1,902,720 ones); MSVC proxy self-test PASS exit 0 (normal + safe mode).
- Headless runner with MSVC Release DLL + CI mod jar: exit 0, 557 frames, 138.92 avg FPS, 103.29 1% low, GPU 6.27 ms; `arcgl.log` confirms trusted System32 loader, wrapper, B580/8991 verified profile; `arcgl_stats.json` 4,645/4,645 clear calls wrapped, 0 passthrough. Sanitized summary: `reports/benchmarks/msvc_release_validation_20261215.json`; raw local under `reports/local/`.
- Local MSVC Build Tools installation is therefore no longer a blocker for validated artifacts; optional admin install remains approval-gated.

## Next task
Finalize the next-phase docs/ledger PR and report; complete protocol-valid pass-profiling overhead characterization; then choose one P2 hypothesis (e.g. `voxy.build_draw_calls` GPU cost or `voxy.temporal` CPU wall anomaly) with predeclared threshold, correctness and paired confirmation. Expand scenarios A–L/PresentMon only after that; keep driver-safety limits and no experimental flag enabled by default.
---

## Next Engineering Phase — Execution Ledger (2026-12-15, base `015cbfb`, integrated on `develop` through `406f821`)

| Stage | Status | Branch / evidence | Next action |
|---|---|---|---|
| Gate 0 — state recovery | PASS | PR #17 ledger merged `15b8788`; base `015cbfb`; repo verified PUBLIC; MSVC CI artifact validated on B580 | Keep ledger updated each milestone |
| Repo visibility / sanitization (#18) | PASS | PR #19 merged `52711a8`; current `reports/system_inventory.json` parse OK with 0 local path/username/machine hits; recursive PS 5.1 sanitizer; audit `reports/public-exposure-audit.md` | Optional owner-approved history cleanup/security settings; no history rewrite performed |
| P0-A — WGL context dispatch & lifecycle (#4/#5) | PASS | PR #20 merged `12929ba`; `src/interception/context_dispatch.*` + `dispatch_policy.*`; per-context `HGLRC+generation` immutable tables; lifecycle success-only notifications; atomic `logOnce`; fake-resolver/aliases/safe-mode/concurrency tests; MSVC B580 unit + proxy selftest On/safe-mode PASS | Accepted; document GLFW System32 lifecycle blind spot already in `docs/context-dispatch.md` |
| P0-B — DSA clear semantics & safety (#2/#12) | PASS | PR #21 merged `ac2cfa2` (plus probe skip fix from PR #21 `bb103b9`); Auto repairs only verified `fv+GL_DEPTH`; detailed counters; 121-case B580 probe = 79 PASS / 42 DIVERGENT / 0 setup errors; clear selftests On/Auto/safe-mode PASS; `kGlStencil` corrected to `0x1802` | Re-run probe on newer approved drivers; consider state-cache optimization only if measured and safe |
| P1-A — frame-correlated per-pass profiling (#7/#8) | PASS (hardware validated; overhead target NOT yet demonstrated) | PR #24 merged `406f821`; frame/benchmark/scenario/phase/context IDs; non-blocking `GL_TIMESTAMP` pool; 17 Voxy hooks/11 version-gated Mixins; 16/17 passes observed on B580 run `bench_316d39efbf584615` (Iris-only pass unobserved); 0 dropped/invalid queries; raw JSONL/CSV export + `/passes` live API verified; `analyze_passes.py` tests PASS; EXP-0008 short overhead diagnostic: `pass-timing+counters` vs `frame-only` −2.93% avg FPS (95% CI −10.28..+5.01, 4 pairs, 20 s windows) → diagnostic-only, <2% target not demonstrated | Keep default `frame-only`; protocol-valid 30–60 s ≥5-pair overhead check; review `active_sections` counter semantics; use pass data to choose P2 hypothesis |
| P1-B — paired headless benchmark runner (#1/#8) | PASS | PR #22 merged `51825bf`; libname-prefix bug fixed PR #23 `c749ac3`; 21 synthetic tests PASS; B580 primary A/B/C 18/18 valid (0 exclusions) + confirmation A/C 12/12 valid (0 exclusions), lab restored byte-for-byte | Keep raw per-frame schema gap documented; extend scenarios beyond static_terrain |
| New Minecraft performance evidence | **INVESTIGATE** (no KEEP/REVERT claim) | Primary: A→B +1.96% (98.33% CI −10.03..+15.55), A→C +2.93% (−5.21..+11.77), B→C +0.95% (−4.78..+7.03), all 6 pairs, drift −1.41% no warning, raw verified. Confirmation A/C: +9.22% point, 98.33% CI −10.42..+33.16, drift warning +14.17%, `git_commit` setup mismatch (`c749ac3` vs `406f821`), not confirmed. See `reports/next-phase-report-2026-12-15.md` §4–5 | No experimental performance flag promoted; proceed to P2 only after overhead/confirmation clarity |
| P2 — bottleneck experiments | NOT_STARTED | Depends on P0/P1 gates; pass data shows `voxy.build_draw_calls` 2.585 ms exclusive GPU mean (55%) and `voxy.temporal` 4.361 ms CPU wall vs 0.271 ms GPU as diagnostic leads | Choose one hypothesis/branch after protocol-valid overhead check; one variable per experiment; correctness + paired confirmation |
| Hardware validation | PASS (serial on B580/8991) | MSVC artifact PR #21: unit, proxy On, proxy safe-mode PASS; GCC CTest 7/7 PASS; B580 probe 121 cases; hidden runner smoke 4/4; primary 18/18; confirmation 12/12; pass telemetry run + live `/passes`; all hidden 1280x720, B580 renderer verified, lab restored, audio categories muted in lab options for runs after owner request | Preserve `Everything Voxy`; keep raw evidence local |
| Public/upstream/release actions | GATED | No release published, repo visibility unchanged, no upstream public posts, no history rewrite, no driver/admin install | Request owner approval before any of these |

EXP-0009 | PR #25 reconciliation VERIFIED on the original 30 local runs. Run python tools/reconcile_phase.py to verify (0 current, 1 stale, 2 refused), add --write to regenerate after validation. Schedule seed 3965156792, paired bootstrap at 98.33% with 5000 draws. The published bounds already matched this level. No decision changed. Historical confirmation remains unmatched.
