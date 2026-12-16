# ArcGL Latest Summary

_Updated 2026-12-15 UTC — branch `feat/headless-diagnostics-harness`, PR #15._

## Platform
- Windows 11 Pro 26300, Ryzen 7 5700X, 16 GB RAM, Intel Arc B580 12 GB, driver 32.0.101.8991 (official ICD `igxe2hpgicd64.dll`).
- MC 26.2, Fabric Loader 0.19.5, Fabric API 0.161.0+26.2, LWJGL 3.4.1, Sodium 0.9.1, Iris 1.11.2, Voxy 0.2.19-beta, Java 25.0.5.1.
- Repository: https://github.com/goszc/ArcGL (public; visibility verified 2026-12-15; all committed content and history are treated as public).

## Confirmed native defect (EXP-0001/0004)
- GL 3.3/4.6 core, B580 / 32.0.101.8991: `glClearNamedFramebufferfv(fbo, GL_DEPTH, 0, 1.0)` returns `GL_NO_ERROR` but leaves unbound DSA-created immutable depth targets at prep value (0.25) across 24/24 variants in the native microbench matrix. Bind + `glClearBufferfv` writes 1.0. Classic/other target configuration divergence is documented.
- ArcGL `arcgl_gl.dll` wrapper (loaded through LWJGL `-Dorg.lwjgl.opengl.libname`) restores binding/clear/binding while preserving scissor, depth mask, read/draw bindings and pre-existing GL errors (self-test 20/20 PASS; safe mode returns genuine pointer). In headless Voxy run 15,325/15,325 clear calls were wrapped.
- Driver safety: direct hidden back-buffer `glReadPixels` and Voxy depth `glGetTexImage` crashed `igxe2hpgicd64.dll+0x60058`; both raw paths are disabled/removed; no TDR/security changes.

## Headless-first Minecraft harness (EXP-0002) — Gate C PASS
- Hidden 1280x720 GLFW window (`GLFW_VISIBLE=false`, focused=false, iconified=false, monitor=0, `MainWindowHandle=0`), no simulated input/desktop screenshots, `-Darcgl.headless=true`; anti-throttle options (`pauseOnLostFocus=false`, `inactivityFpsLimit=minimized`, vsync off, fullscreen off, Dynamic FPS disabled).
- `ArcGL Diagnostics 0.1.0` Fabric mod: authenticated loopback HTTP API, frame + delayed GPU timer queries, Voxy 0.2.19 read-only metrics/debug lines, deterministic camera/time/weather, benchmark jobs, direct main-RenderTarget capture, graceful quit.
- One-command runner `tools/run_benchmark.py --launch --quit ...` exit 0; automated world load via `POST /world/load`; B580/GL verified; capture 1.17 MB 1280x720 PNG (non-black 0.9544, 1631 sampled colors); 639 frames/5 s, 127.4 avg FPS, 82.3/77.9 1%/0.1% lows, 638 GPU query samples avg 6.74 ms; session file deleted after quit.

## Baselines and measurements
- Headless no-Iris 5-run groups (EXP-0005, non-alternated, raw local): native avg FPS 132.92 (sd 3.74) / GPU 6.537 ms / p99 10.31 ms; ArcGL workaround avg 143.37 (sd 5.78) / GPU 6.082 ms / p99 8.79 ms. Captures visually equivalent. Decision **INVESTIGATE** — later group confounded by warm-up drift; needs alternated launches.
- Native WGL microbench (EXP-0004): 117/142 entries ok, 25 validation_failed (24 named clear no-ops + mapped PARAMETER_BUFFER rejection). MDICount vs MDI GPU time identical on 8991; MDICount CPU submission 2.1–3.0 µs/call vs 33–67 ns MDI. No 30 ms-class GPU slowdown reproduced; no unsafe substitution added.
- Voxy 0.2.19 native/no-Iris rendered equivalent frames to ArcGL in the tested lane; issue #656 mechanism was not visually reproduced on 0.2.19-beta, while the standalone driver defect is confirmed.

## Tooling / CI
- Pinned-action CI/CodeQL workflows, PowerShell build/install/uninstall/benchmark/diagnose/compare scripts, comparator, dashboard/report generators, diagnostics CLI (`tools/arcgl_diag.py`), runner (`tools/run_benchmark.py`), profile JSON, HTTP/API/diagnostics docs, upstream drafts (not posted).
- GitHub Actions on PR #15: Fabric diagnostics mod job passes; MSVC jobs re-run after MSVC-safe `.def` export alias fix (`3907d3a`); verify final run status/artifacts.
- Limitations: no local MSVC (CI builds), no visible-window re-baseline under headless policy, no per-Voxy-pass GPU timing, depth visual readback disabled after driver crashes, ReBAR/PCIe not reliably detectable, no public release/upstream post yet (approval-gated).

## Rollback
`uninstall-test.ps1` restores `ArcGL Lab/instance.cfg` from backup and removes only ArcGL config/mod copies; or set `safe_mode=1`; original `Everything Voxy` untouched.

EXP-0009 | PR #25 reconciliation VERIFIED on the original 30 local runs. Run python tools/reconcile_phase.py to verify (0 current, 1 stale, 2 refused), add --write to regenerate after validation. Schedule seed 3965156792, paired bootstrap at 98.33% with 5000 draws. The published bounds already matched this level. No decision changed. Historical confirmation remains unmatched.
