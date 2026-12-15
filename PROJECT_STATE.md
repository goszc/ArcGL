# ArcGL Project State

_Last updated: 2026-12-15 (UTC) — migration checkpoint under Operational Engineering Playbook v2_

## Active branch and commits
- Integration branch: `develop`
- Latest `develop` SHA: `015cbfb` — merge of PR #16 (`docs: performance, buffer-transfer and indirect-draw report`), includes PR #15 and commits through `d88d46b`.
- Hardware-validated code SHA (MSVC Release artifact): `6b32d94d5e71f95eef5c8c0f9a2fdcd96c2025cf` (CI run 49614802745: MSVC Debug, MSVC Release, Fabric mod all SUCCESS; CodeQL C/C++ remained pending/slow on private repo at handoff — not a required release gate).
- `main` SHA: `e15bd8e` (`docs: add ArcGL project specification`); promote `develop` to `main` via PR when v0.0.1 documentation/release checklist is complete.
- PR: https://github.com/goszc/ArcGL/pull/15 (MERGED 2026-12-15T18:33:33Z; self-review validation comment `#issuecomment-7745571724`).
- Issues: #1–#14 (tracking); no closures yet pending final acceptance criteria.
- Repository: https://github.com/goszc/ArcGL (**PUBLIC** at 2026-12-15 review; do not treat content as private; do not change visibility without owner approval)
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
| Private repo + spec + docs bootstrap | VERIFIED | `goszc/ArcGL`; commits `e15bd8e`, `6403e03`; research in `reports/research.md` | Merge bootstrap PR after issue links; keep state updated |
| System inventory + sanitized publishing | PARTIAL | `reports/system_inventory.json`; local raw `reports/local/system_inventory_full.json`; sanitizer still leaks tool/local paths in nested objects and GL section null | Fix sanitizer, add GL info from probe, rerun |
| GitHub labels + tracking issues | VERIFIED | 18 labels; issues #1–#14 created by `tools/github_bootstrap.py` | Link PRs; close issues only with evidence |
| DSA clear root-cause repro | VERIFIED | EXP-0001; local `reports/local/probe_dsa_{3_3,4_6}_{1,0}.json`; B580/8991 | Document broader variants (nonzero other FBO, color/stencil) |
| ArcGL native proxy (`arcgl_gl.dll`) | VERIFIED (diagnostic GCC build) | `build/diag/arcgl_gl.dll`; loader trusted System32; self-test 20/20 PASS on B580 incl. safe mode; stats/log local | Rebuild via MSVC CI artifact; PR + merge; add context tracking tests |
| Depth-clear workaround in-game loading | PARTIAL | Normal Prism lab launch with `-Dorg.lwjgl.opengl.libname`; `build/diag/arcgl.log` shows hardware B580 verified; Voxy created | Complete programmatic A/B terrain validation (needs Stage C mod) |
| Voxy in-game terrain A/B | PARTIAL | Baseline screenshot `reports/local/screenshots/baseline_2026-12-15_14.15.07.png`; candidate screenshot `arcgl_workaround.png` had Game Menu and is NOT valid comparison | Use ArcGL Diagnostics camera/screenshot endpoints for identical-position comparison |
| Fabric `ArcGL Diagnostics` mod | PARTIAL | `integrations/minecraft/arcgl-diagnostics`; Gradle bootstrap build SUCCESSFUL (MC 26.2, Loom 1.19.7, Java 25) | Implement C1/C2/C3 control + telemetry slice; deploy to ArcGL Lab; verify endpoints |
| Isolated lab instance with existing Prism account | VERIFIED (user-authorized normal Prism) | `ArcGL Lab` added under normal `%APPDATA%\PrismLauncher\instances\ArcGL Lab` using existing account; original `Everything Voxy` untouched; sandbox copy in `prism-data/` (offline wizard unusable) | Keep original instances untouched; ensure scripts only touch `ArcGL Lab` |
| Native microbenchmark matrix | VERIFIED (GCC diagnostic, single run) | `benchmarks/microbench_gl.cpp`; `reports/local/microbench/microbench_initial.json`; 142 entries, 117 ok, 25 validation_failed; EXP-0004 | Rebuild/run MSVC CI artifact; no MDICount 30ms GPU slowdown on 8991; record mapped PARAMETER_BUFFER rejection |
| Prism/launcher automation + runner | VERIFIED (headless) | `tools/run_benchmark.py` + `tools/arcgl_diag.py`; runner smoke exit 0; `20261215-151406-runner_smoke_headless/result.json`; EXP-0002 | Add alternated runs/scenarios/PresentMon; harden crash recovery |
| External telemetry (PresentMon/ETW) | PARTIAL | PresentMon 2.3.1 CLI option in runner; WPR located; not yet collected/presented | Run PresentMon on hidden-window runs; separate presentation vs internal timing |
| Baseline 5 clean runs / scenarios A–L | PARTIAL | Headless no-Iris 5-run groups native 132.92±3.74 FPS / workaround 143.37±5.78 FPS; sanitized `reports/benchmarks/headless_noiris_5runs_20261215.json`; EXP-0005 non-alternated/investigate | Alternated separate-launch groups; vanilla/Sodium/LOD/shaders/streaming/stability scenarios |
| CI / MSVC builds / packaging / draft release | PARTIAL | `.github/workflows/ci.yml` + `codeql.yml`; PR #15; Fabric mod job passed; MSVC `.def`/wglGetCurrentDC fixes pushed `25e021c` | Verify green MSVC run, download artifact, test on B580; draft v0.0.1 release |
| Dashboard + technical report | VERIFIED (tooling, empty/real summary generated) | `tools/generate_dashboard.py`, `tools/sanitize_report.py`, `docs/report.md`; local dashboard generated from summary | Regenerate/publish dashboard after final measurements |

## Confirmed defect (B580, 32.0.101.8991)
`glClearNamedFramebufferfv(fbo, GL_DEPTH, 0, {1.0})` returns `GL_NO_ERROR` and
leaves a DSA-created immutable depth texture unchanged when `fbo` is not the
current draw framebuffer. Bind + `glClearBufferfv` or named clear while bound
writes `1.0`. Classic objects do not reproduce. ArcGL proxy self-test validates
wrapper semantics (draw/read binding restoration, scissor, depth mask, error
preservation, safe mode).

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
Merge PR #15 after final CI check review; run alternated separate-launch headless A/B groups (native vs ArcGL workaround, Iris off/on) and remaining scenarios A–L/PresentMon; expand safe diagnostics (no raw depth/back-buffer readbacks that crash driver 8991); prepare draft v0.0.1 release and dashboard with real data.
---

## Next Engineering Phase — Execution Ledger (2026-12-15, reviewed tree `015cbfb`)

| Stage | Status | Branch / evidence | Next action |
|---|---|---|---|
| Gate 0 — state recovery | PASS | `develop` at `015cbfb`; PRs #15/#16 merged; MSVC Debug/Release + Fabric CI green; MSVC artifact SHA-256 `4B8F64A7…379F6F`; `ArcGL Lab` hidden config with MSVC DLL + CI mod jar | Keep original instances untouched; record public-repo hygiene finding |
| Repo visibility / sanitization | IN_PROGRESS | Verified `goszc/ArcGL` is **PUBLIC**; `reports/system_inventory.json` leaks old local tool paths; docs say "private" in several files. Do not rewrite history without approval. | Sanitize inventory + fix stale docs via `docs/public-repo-hygiene`; review historical exposure with owner |
| P0-A — WGL context dispatch & lifecycle | IN_PROGRESS | Worktree `.worktrees/context-dispatch-lifecycle`, branch `fix/context-dispatch-lifecycle` | Context-aware dispatch manager, lifecycle hooks, fake-resolver isolation tests, overwrite `logOnce` race, safe_mode coverage |
| P0-B — DSA clear semantics & safety | IN_PROGRESS | Worktree `.worktrees/dsa-clear-semantics`, branch `fix/dsa-clear-semantics` | Narrow AUTO scope (depth fv only unless verified), differential error/state matrix, expanded probe/self-tests, counter separation |
| P1-A — frame-correlated per-pass profiling | IN_PROGRESS | Worktree `.worktrees/voxy-pass-telemetry`, branch `feat/voxy-pass-telemetry` | Frame/run/scenario/phase/context IDs, timestamp pairs or non-overlapping pass queries, Voxy version-gated Mixins, async summaries, overhead modes |
| P1-B — paired headless benchmark runner | IN_PROGRESS | Worktree `.worktrees/paired-headless-benchmarks`, branch `feat/paired-headless-benchmarks` | Balanced separate-launch A/B runner, raw per-frame retention, paired statistics/CI, setup matching, pilot/confirmation protocol |
| P2 — bottleneck experiments | NOT_STARTED | Depends on P0/P1 gates | Only after pass profiling + paired data; one hypothesis per branch |
| Hardware validation | NOT_STARTED | Main agent serial validation on B580 (agents do not launch Minecraft concurrently) | After merging P0/P1 candidates: MSVC artifact, hidden Voxy smoke, per-pass and paired runs |
