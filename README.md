# ArcGL

**ArcGL is an independent compatibility and optimization project. It is not affiliated with, endorsed by, or an official driver from Intel.**

ArcGL is an application-local native OpenGL compatibility and optimization layer
for Windows x64. Its first target is Minecraft (Fabric) with Sodium and Voxy on
Intel Arc Battlemage (B580, Xe2). It preserves the genuine Intel OpenGL ICD and
visual output: no Vulkan/Zink/DirectX translation, no system DLL replacement, no
kernel driver changes, no security disabling and no registry hacks.

## Why ArcGL exists

Two public reports describe opposite symptoms on the same hardware class:

1. **Silent DSA depth-clear failure** — `glClearNamedFramebufferfv` can return
   success while leaving a DSA-created depth target unchanged, so Voxy's
   reverse-Z terrain bounds discard every distant fragment ([Voxy #656](https://github.com/MCRcortex/voxy/issues/656)).
2. **Indirect multi-draw cost on Arc** — `glMultiDrawElementsIndirectCountARB`
   was reported to dominate frametime on B580 ([IGCIT #1350](https://github.com/IGCIT/Intel-GPU-Community-Issue-Tracker-IGCIT/issues/1350),
   [Voxy #333](https://github.com/MCRcortex/voxy/issues/333)).

ArcGL reproduces these conditions with native WGL workloads, fixes what can be
fixed safely in user space through an application-local interception layer, and
measures everything on the actual GPU before enabling a flag.

## Architecture

```mermaid
flowchart LR
    MC[Minecraft 26.2 + Fabric + Sodium] --> V[Voxy 0.2.19-beta]
    V --> LWJGL[LWJGL 3.4.1 GL provider]
    LWJGL -->|org.lwjgl.opengl.libname| ArcGL[arcgl_gl.dll<br/>interception + compatibility]
    ArcGL -->|genuine absolute path| WinGL[Windows System32 opengl32.dll]
    WinGL --> ICD[Official Intel OpenGL ICD]
    ICD --> GPU[Intel Arc B580 / driver 32.0.101.8991]
```

ArcGL is loaded through LWJGL's documented OpenGL library override
(`-Dorg.lwjgl.opengl.libname=<absolute path to arcgl_gl.dll>`). It loads the
genuine `C:\Windows\System32\opengl32.dll` by trusted absolute path and returns
wrapped entry points from `wglGetProcAddress`. This avoids replacing any system
DLL or modifying the Java runtime. The loader, interception and hardware-profile
design are documented in [docs/architecture.md](docs/architecture.md) and
[docs/opengl-interception.md](docs/opengl-interception.md).

## Current status

| Milestone | State |
|---|---|
| v0.0.1 — discovery, research, native reproductions | In progress |
| v0.1.0 — loader / context tracking | In progress |
| v0.2.0 — verified Battlemage compatibility | Planned |
| v0.3.0 — validated performance | Planned |
| v0.4.0 — automation / dashboard | Planned |
| v1.0.0 — stable | Not ready |

### Verified on this machine (2026-12-15)

- **Hardware:** Intel Arc B580 (PCI `8086:E20B`, 12 GB), Ryzen 7 5700X, 16 GB RAM,
  Windows 11 Pro build 26300.250914-1900.
- **Driver:** Intel `32.0.101.8991` (WHQL, 2026-08-23), genuine ICD
  `igxe2hpgicd64.dll`.
- **Native reproduction:** a standalone C++ WGL probe creates a GL 3.3 core
  context, a DSA-created immutable `GL_DEPTH_COMPONENT24` texture and
  `glCreateFramebuffers` target. Pre-filling depth to `0.25` and calling
  `glClearNamedFramebufferfv(fbo, GL_DEPTH, 0, 1.0)` while `fbo` is not the
  current draw framebuffer returns `GL_NO_ERROR` and leaves all 1,902,720
  samples at `0.25`. Binding `fbo` and using `glClearBufferfv`, or calling the
  named clear while `fbo` is already bound, writes `1.0` to every sample.
  Classic mutable texture/FBO objects did not reproduce the failure.
- **Voxy context:** isolated instance metadata and logs show Minecraft 26.2,
  Fabric Loader 0.19.5, LWJGL 3.4.1, Sodium 0.9.1+mc26.2, Iris 1.11.2+mc26.2,
  Voxy 0.2.19-beta and shader packs. End-to-end game validation is tracked
  separately in `PROJECT_STATE.md`.

## Headless-first automated testing

Routine automated validation runs Minecraft 26.2 in an isolated `ArcGL Lab` instance with a hidden GLFW window (`GLFW_VISIBLE=false`, suppressed `glfwShowWindow`, no monitor switching), no simulated input, no foreground focus requirement and no software rendering. The independently authored client Fabric mod `ArcGL Diagnostics` (`integrations/minecraft/arcgl-diagnostics`) exposes a loopback-only authenticated HTTP API for readiness, hardware/GL identity, frame/GPU timer telemetry, Voxy inspection, direct main-render-target framebuffer capture, deterministic camera/world control, benchmark scenarios and graceful quit. `tools/run_benchmark.py` orchestrates Prism launch, world loading, readiness, benchmark execution, evidence saving and cleanup; `tools/arcgl_diag.py` provides the CLI client.

Headless validation evidence is recorded in `PROJECT_STATE.md` (Gate C) and `EXPERIMENTS.md` EXP-0002/0003. The hidden-window lab uses the user's normal Prism account (authorized) and only adds/modifies the isolated `ArcGL Lab` instance; original instances remain untouched. Direct back-buffer `glReadPixels` and Voxy depth-texture `glGetTexImage` caused native driver crashes on 32.0.101.8991 and are disabled.

## Installation in an isolated test instance (planned workflow)

ArcGL is deliberately not installed globally. `scripts/install-test.ps1` operates
only on the isolated Prism data directory under `prism-data/` and backs up every
file it changes. The raw original Prism directory is never modified.

```powershell
# 1. Build
./build.ps1 -Configuration Release

# 2. Clone the user's Prism data into prism-data/ and create the isolated lab instance
powershell -ExecutionPolicy Bypass -File scripts/prepare_prism_sandbox.ps1

# 3. Install ArcGL into the isolated lab instance only
powershell -ExecutionPolicy Bypass -File scripts/install-test.ps1

# 4. Roll back the isolated instance
powershell -ExecutionPolicy Bypass -File scripts/uninstall-test.ps1
```

Exact requirements and the rollback procedure are in
[docs/installation.md](docs/installation.md) and [docs/rollback.md](docs/rollback.md).

## Configuration

Runtime flags live in `arcgl.cfg` next to `arcgl_gl.dll` (or the path in
`ARCGL_CONFIG`) and can be overridden with `ARCGL_*` environment variables.
Independent flags: `safe_mode`, `profiling`, `state_cache`, `framebuffer_clear_workaround`,
`indirect_draw_workaround`, `shader_cache`, `experimental`. Unverified flags
default to off. `safe_mode=on` returns every real function unchanged.

## Repository layout

```
src/{core,loader,interception,wgl,state,draw,shaders,memory,synchronization,compatibility,profiling,hardware}
benchmarks/          native WGL probes and microbenchmarks
tests/               CTest unit/integration tests
integrations/        Minecraft/Fabric integration notes and sources
tools/               analysis and dashboard generators
scripts/             discovery, sandbox, build, install, benchmark scripts
profiles/intel/      hardware/driver profiles
reports/             sanitized inventory, research, benchmark summaries
docs/                technical documentation
```

## Measured evidence

Raw data is kept locally under `reports/local/` (git-ignored). Sanitized,
commit-tagged summaries are published in `reports/`. No universal performance
claims are made; results apply only to the recorded GPU, driver, game and mod
versions. See [docs/benchmarking.md](docs/benchmarking.md) and
[reports/latest-summary.md](reports/latest-summary.md).

## Limitations

- Correctness and performance results are specific to the tested B580, driver
  `32.0.101.8991`, Windows build 26300 and mod versions.
- Cloud CI can compile and run unit tests but cannot validate Intel hardware.
- If a defect originates inside the ICD and cannot be corrected safely in user
  space, ArcGL documents a minimal reproduction instead of shipping an unsafe
  substitution.
- Voxy is all-rights-reserved and is never redistributed by ArcGL.

## Contributing and security

The repository is public (visibility verified public on 2026-12-15); treat all
committed content, history and discussions as public. See
[CONTRIBUTING.md](CONTRIBUTING.md) and [SECURITY.md](SECURITY.md). Do not attach
account files, raw logs, saves or proprietary binaries to issues or PRs, and
never commit tokens, personal paths, usernames or machine names. The sanitized
content audit is in [reports/public-exposure-audit.md](reports/public-exposure-audit.md).
