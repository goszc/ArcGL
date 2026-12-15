# ArcGL Project State

_Last updated: 2026-12-15 (UTC)_

## Active branch and commits
- Integration branch: `develop`
- Bootstrap branch: `docs/project-bootstrap`
- Latest validated `main` SHA: `e15bd8e` (`docs: add ArcGL project specification`)
- Repository: https://github.com/goszc/ArcGL (private, personal account `goszc`)
- Remote `origin`: `https://github.com/goszc/ArcGL.git`

## Hardware and software
- Windows 11 Pro, build 26300.250914-1900, x64
- AMD Ryzen 7 5700X (8C/16T), 16 GB DDR4-3200
- Intel Arc B580 12 GB (PCI `8086:E20B`), driver `32.0.101.8991` (2026-08-23)
- GL observed: Intel / `Intel(R) Arc(TM) B580 Graphics`, GL 3.3.0 core in Minecraft and 4.6.0 core in native probe, build `32.0.101.8991`
- Intel ICD: `C:\WINDOWS\System32\DriverStore\FileRepository\iigd_dch_d.inf_amd64_59943e79877d96f1\igxe2hpgicd64.dll`
- Prism Launcher 12.0.0; instances `Everything Voxy` (MC 26.2, Fabric 0.19.5, LWJGL 3.4.1, Voxy 0.2.19-beta, Sodium 0.9.1, Iris 1.11.2) and `Fabulously Optimized` (MC 26.4)
- Java runtime: Microsoft OpenJDK 25.0.5.1 bundled in Prism (`java-runtime-epsilon`)
- CMake 4.4.4, Ninja 1.13.2, Git 2.56.1, Python 3.13.17, PresentMon 2.3.1 CLI, WPR
- **Blocker:** MSVC Build Tools and Windows SDK are not installed. Current shell is
  non-admin. Local diagnostics currently use WinLibs MinGW-w64 GCC 16.2.0; final
  artifacts must be rebuilt with MSVC after approval/elevation.

## Completed work
1. Read and committed `AGENTS.md` as root commit; created private repository and `main`/`develop` branches.
2. Inventoried local system and Prism instances; sanitized inventory saved at `reports/system_inventory.json` (local raw data git-ignored).
3. Verified GitHub identity `goszc` is a personal `User` account; repository is private and owned by `goszc`.
4. Completed initial research of Voxy #656, Voxy #333, IGCIT #1350, Voxy license, LWJGL loader internals.
5. Selected LWJGL's documented `org.lwjgl.opengl.libname` override as the primary interception path: LWJGL 3.4.1 `GL.create()` calls `Library.loadNative(..., Configuration.OPENGL_LIBRARY_NAME, ...)` and supports absolute paths; `wglGetProcAddress` wrapper can fall back to `GetProcAddress` for GL 1.1/WGL 1.1 names.
6. Reproduced DSA depth-clear defect on current driver natively: see `EXPERIMENTS.md` EXP-0001.
7. Initialized repository docs, license, notices, security, contributing, roadmap, state and experiment logs.

## Confirmed defect (B580, 32.0.101.8991)
`glClearNamedFramebufferfv(fbo, GL_DEPTH, 0, {1.0})` returns `GL_NO_ERROR` and
leaves a DSA-created immutable depth texture unchanged when `fbo` is not the
current draw framebuffer. Binding `fbo` to `GL_DRAW_FRAMEBUFFER` and calling
`glClearBufferfv(GL_DEPTH, 0, ...)` clears all texels to `1.0`; calling the named
clear while `fbo` is already bound also works. Classic mutable objects do not
reproduce it. Sizes 64x64 and 1920x991, GL 3.3 core and 4.6 core both reproduce
when DSA-created immutable objects are used.

## Known pitfalls
- PowerShell 5.1 is `powershell.exe`; `pwsh` is not installed.
- Voxy license is "All rights reserved / Do not redistribute"; never store Voxy source or JARs in the repository or artifacts.
- Prism instances use `minecraft/` rather than `.minecraft/`.
- LWJGL native `lwjgl_opengl.dll` imports only `KERNEL32`; function lookup goes through `wglGetProcAddress` in the provider library.
- Voxy 0.2.19-beta's `DepthFramebuffer` class calls `nglClearNamedFramebufferfv`; installed JAR does not contain the non-DSA fallback.

## Next task
Implement the C++20 ArcGL proxy (`arcgl_gl.dll`), unit tests, the clear workaround, and the native microbenchmark suite; clone Prism data into an isolated sandbox and validate offline launch; then run Voxy in-game before/after.
