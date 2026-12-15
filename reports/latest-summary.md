# ArcGL Latest Summary

_Commit basis: `develop` after bootstrap PR (see `PROJECT_STATE.md`). Date: 2026-12-15 UTC._

## Platform
- Windows 11 Pro build 26300, Ryzen 7 5700X, 16 GB RAM, Intel Arc B580 12 GB.
- Driver 32.0.101.8991, WHQL 2026-08-23; official ICD `igxe2hpgicd64.dll`.
- GL strings verified by native WGL probe: Intel / `Intel(R) Arc(TM) B580 Graphics`,
  4.6.0 core and 3.3.0 core, build `32.0.101.8991`.

## Research conclusions
- Voxy #656 (OPEN): distant terrain missing on B580 because Voxy's reverse-Z
  depth bounds stay zero; controlled A/B tied it to `glClearNamedFramebufferfv`
  silently failing. File license is all-rights-reserved: no Voxy code/JARs copied.
- Voxy #333 (OPEN) / IGCIT #1350 (CLOSED as support request): reported indirect
  count slowdown on Arc; no confirmed root cause or local measurement yet.
- LWJGL 3.4.1 `GL.create()` honors absolute `-Dorg.lwjgl.opengl.libname`, so
  ArcGL intercepts via a dedicated provider DLL without replacing system DLLs.

## Confirmed local reproduction (EXP-0001)
Standalone WGL probe on driver 32.0.101.8991:
- DSA immutable depth texture/FBO + `glClearNamedFramebufferfv(1.0)` while target
  unbound: **no GL error, but 100% of samples remain 0.25** (1,902,720 at 1920x991).
- Bind target + `glClearBufferfv(1.0)`: 100% become 1.0.
- Named clear while target bound: 100% become 1.0.
- Classic mutable objects: named clear works even unbound.
- Reproduced in GL 3.3 core and 4.6 core.

## Implementation status
- ArcGL C++20 proxy, tests, microbenchmarks, isolated Prism automation and in-game
  A/B are in progress on feature branches; see `PROJECT_STATE.md` and `NEXT_STEPS.md`.
- Release build toolchain: MSVC/Windows SDK absent on machine; admin approval
  needed to install. Current native diagnostics use MinGW GCC and are labeled
  diagnostic-only.

## Rollback
Set `safe_mode=1` or remove `-Dorg.lwjgl.opengl.libname` from the isolated lab
instance; run `scripts/uninstall-test.ps1`. Original Prism data untouched.
