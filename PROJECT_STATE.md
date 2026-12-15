# ArcGL Project State

_Last updated: 2026-12-15 (UTC) — migration checkpoint under Operational Engineering Playbook v2_

## Active branch and commits
- Integration branch: `develop`
- Working branch: `docs/project-bootstrap` (contains bootstrap docs + uncommitted C++/mod work being split into PRs)
- Latest validated `main` SHA: `e15bd8e` (`docs: add ArcGL project specification`)
- Bootstrap docs commit: `6403e03` (`docs: bootstrap project documentation, inventory and research`)
- Repository: https://github.com/goszc/ArcGL (private, personal account `goszc`, verified `User`)
- Remote `origin`: `https://github.com/goszc/ArcGL.git`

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
| Native microbenchmark matrix | MISSING | Only `arcgl_probe_dsa_clear` exists | Build delayed GL timer-query matrix after Stage C minimal slice |
| Prism/launcher automation + runner | PARTIAL | `scripts/prepare_prism_sandbox.ps1`; manual launch worked; offline sandbox hit first-run/account gate; user directed using normal Prism account | `tools/run_benchmark.py` + `tools/arcgl_diag.py` using ArcGL Lab |
| External telemetry (PresentMon/ETW) | MISSING | PresentMon 2.3.1 CLI and `wpr.exe` located | Runner integration; separate presentation vs render timing |
| Baseline 5 clean runs / scenarios A–L | MISSING | Only single manual launch | After Gate C: run reproducible baseline suite |
| CI / MSVC builds / packaging / draft release | MISSING | No workflows/scripts yet | Add pinned GitHub Actions CI + build/install/benchmark scripts; draft release |
| Dashboard + technical report | MISSING | `reports/latest-summary.md` exists | Generate HTML dashboard/report from real data after baselines |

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

## Next task (Gate C headless validation)
Validate hidden-window harness conditions on B580: `glfw_visible=false`, `glfw_iconified=false`, GL renderer Intel B580, Voxy render system present, frames continuously advancing, non-black direct OpenGL framebuffer capture, GPU timer queries valid, automated world load + benchmark completion + structured telemetry, then proceed to runner/baselines and native microbenchmarks.