# DRAFT — Upstream Intel Driver Issue Evidence Package

> **STATUS: DRAFT — NOT SUBMITTED.**
> Requires explicit owner approval before posting to Intel (IGCIT new issue or
> Intel Graphics support case) or anywhere else public. No upstream submission
> has been posted. Owner must choose the venue and confirm no personal data is
> included before posting. This draft is committed to the public ArcGL
> repository (visibility verified public 2026-12-15); treat its contents as
> public.

## Suggested title

OpenGL: `glClearNamedFramebufferfv` silently does nothing for depth on a
DSA-created framebuffer on Intel Arc B580 (Windows 11, driver 32.0.101.8991)

## Target venue (owner decision)

- Option A: Intel GPU Community Issue Tracker (IGCIT) new issue with the
  standard template (application/API/driver/Windows fields below). Note IGCIT
  #1350 is about Voxy performance (`nglMultiDrawElementsIndirectCountARB`),
  not this clear bug; do not hijack it.
- Option B: Intel Graphics support case for Arc B-Series (the route Intel
  requested in IGCIT #1350 for Voxy issues), referencing Voxy #656.
- Do **not** post to Voxy #656 as a "new" report without owner approval;
  #656 already has reporter-controlled A/B evidence from a B580 user. If
  posting there is approved later, frame it as independent confirmation +
  standalone C++ repro, not a duplicate bug report.

## Summary

On Windows 11 with an Intel Arc B580 and driver 32.0.101.8991, OpenGL
`glClearNamedFramebufferfv(fbo, GL_DEPTH, 0, &value)` returns `GL_NO_ERROR` and
leaves the depth attachment unchanged when:

1. the depth texture and framebuffer are created through direct state access
   (`glCreateTextures` + `glTextureStorage2D` + `glCreateFramebuffers` +
   `glNamedFramebufferTexture`), and
2. `fbo` is not the currently bound draw framebuffer.

Binding the same FBO to `GL_DRAW_FRAMEBUFFER` and calling
`glClearBufferfv(GL_DEPTH, 0, &value)` writes the value correctly; calling the
named clear while the FBO is already bound also works. Classic mutable objects
(`glGenTextures`/`glTexImage2D`/`glGenFramebuffers`/`glFramebufferTexture2D`)
work in all cases. The no-op reproduces in both OpenGL 3.3 and 4.6 core
contexts and at 64x64 and 1920x991 target sizes.

This is a standalone driver/API defect. It affects the Minecraft Voxy mod
(open upstream report MCRcortex/voxy#656) because Voxy clears its
reverse-Z LOD bounds depth target through
`ARBDirectStateAccess.nglClearNamedFramebufferfv`; when the clear is dropped,
the bounds depth texture stays all zero and distant LOD terrain does not
render. No Voxy code or JAR is included in this report.

## Environment (sanitized)

| Item | Value |
|---|---|
| GPU | Intel Arc B580 Graphics, 12 GB VRAM (PCI `8086:E20B`, subsystem `8069:6688`) |
| Graphics driver | `32.0.101.8991`, date 2026-08-23, WHQL |
| OpenGL ICD | `igxe2hpgicd64.dll` (official Intel driver ICD) |
| OS | Windows 11 Pro, 64-bit, build 26300 (`10.0.26300`) |
| CPU / RAM | AMD Ryzen 7 5700X (8C/16T) / 16 GB DDR4-3200 |
| Native probe GL versions | `4.6.0 - Build 32.0.101.8991` (4.6 core request) and `3.3.0 - Build 32.0.101.8991` (3.3 core request) |
| Game context (for impact evidence) | Minecraft 26.2, Fabric 0.19.5, LWJGL 3.4.1, GL `3.3.0 - Build 32.0.101.8991`; Voxy 0.2.19-beta; Sodium 0.9.1; Iris 1.11.2 |
| Reproducibility | 100% locally across the DSA matrix below |

Sanitized facts only: hostname, user name, local paths and account data are
omitted. ReBAR/PCIe link state were not reliably detectable and are not
claimed.

## Standalone reproduction

- Source: single-file C++20 Win32/WGL program `benchmarks/probe_dsa_clear.cpp`
  (independently authored, no third-party code; create hidden window and core
  WGL context, load OpenGL entry points via `wglGetProcAddress`).
- Local diagnostic build command:
  `cmake -S . -B build/diag -G Ninja -DCMAKE_BUILD_TYPE=Release -DARCGL_ALLOW_NON_MSVC_DIAGNOSTIC=ON && cmake --build build/diag`
  (produced `build\diag\arcgl_probe_dsa_clear.exe` with a GCC diagnostic
  toolchain; source also builds with MSVC C++20).
- Run: `arcgl_probe_dsa_clear.exe <major> <minor> <dsaImmutable 0|1>`; prints
  JSON to stdout. Examples: `arcgl_probe_dsa_clear.exe 4 6 1`,
  `arcgl_probe_dsa_clear.exe 4 6 0`, `arcgl_probe_dsa_clear.exe 3 3 1`,
  `arcgl_probe_dsa_clear.exe 3 3 0`.
- Test sequence per probe (repeated at 64x64 and 1920x991):
  1. Request core context 4.6 or 3.3; verify `GL_VENDOR`, `GL_RENDERER`,
     `GL_VERSION`; record initial draw/read FBO bindings (both 0).
  2. Create depth texture: DSA path = `glCreateTextures` +
     `glTextureStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH_COMPONENT24, w, h)`; classic
     path = `glGenTextures` + `glBindTexture` + `glTexImage2D` +
     `glTexParameteri`. Create FBO: DSA `glCreateFramebuffers` +
     `glNamedFramebufferTexture(fbo, GL_DEPTH_ATTACHMENT, tex, 0)`; classic
     `glGenFramebuffers` + `glBindFramebuffer` + `glFramebufferTexture2D`.
     Check `glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE`.
  3. Pre-fill depth to `0.25`: bind target to `GL_FRAMEBUFFER`,
     `glClearBufferfv(GL_DEPTH, 0, {0.25})`, read back to confirm all samples
     0.25, then restore draw binding to 0.
  4. Case A (control): bind target to `GL_DRAW_FRAMEBUFFER`,
     `glClearBufferfv(GL_DEPTH, 0, {1.0})`, read back, restore binding 0.
  5. Case B (bug): with draw FBO 0 bound, call
     `glClearNamedFramebufferfv(fbo, GL_DEPTH, 0, {1.0})`, check
     `glGetError()`, read back depth.
  6. Case C: bind target to `GL_DRAW_FRAMEBUFFER`, call
     `glClearNamedFramebufferfv(fbo, GL_DEPTH, 0, {1.0})`, check error, read
     back.
  7. Readback via `glGetTextureImage`/`glGetTexImage(GL_DEPTH_COMPONENT,
     GL_FLOAT)`, classifying samples as 0 / 1 / middle and reporting min/max.

## Results (driver 32.0.101.8991, B580)

All variants: `framebufferStatus = 36053` (`GL_FRAMEBUFFER_COMPLETE`), pre-fill
error 0, pre-fill all samples 0.25. Sample counts: 64x64 = 4096; 1920x991 =
1,902,720.

| Context | Objects | Case A: bind + `glClearBufferfv` | Case B: named clear, unbound (draw FBO 0) | Case C: named clear while target bound |
|---|---|---|---|---|
| GL 4.6 core | DSA immutable texture/FBO | error 0; 4096/4096 and 1,902,720/1,902,720 samples = 1.0 | **error 0; 0 samples changed; all 4096 / 1,902,720 remain 0.25** | error 0; all samples = 1.0 |
| GL 3.3 core | DSA immutable texture/FBO | error 0; all samples = 1.0 | **error 0; 0 samples changed; all remain 0.25** | error 0; all samples = 1.0 |
| GL 4.6 core | classic `glGenTextures`/`glTexImage2D`/`glGenFramebuffers` | error 0; all samples = 1.0 | error 0; all samples = 1.0 | error 0; all samples = 1.0 |
| GL 3.3 core | classic objects | error 0; all samples = 1.0 | error 0; all samples = 1.0 | error 0; all samples = 1.0 |

Observed defect rate: 100% (4 of 4 DSA context/size combinations fail; 4 of 4
classic combinations pass; named clear while bound passes in all).

## Expected behavior

Per the OpenGL 4.6 / `ARB_direct_state_access` specification:

- `glClearNamedFramebufferfv(framebuffer, buffer, drawbuffer, value)` clears
  the named framebuffer's buffer without binding it. For `buffer = GL_DEPTH`,
  `drawbuffer` must be 0 and `value` (clamped as in `glClearDepth`) is written
  to the depth attachment. The clear honors scissor, depth write mask, pixel
  ownership and dithering like `glClear`.
- With a complete FBO, a valid depth attachment and draw FBO 0 bound, the call
  must clear all non-scissored/unmasked depth samples to 1.0 and report
  `GL_NO_ERROR`. A silent no-op with `GL_NO_ERROR` is non-conforming.
- References:
  https://registry.khronos.org/OpenGL-Refpages/gl4/html/glClearBuffer.xhtml
  (glClearBuffer / glClearNamedFramebuffer), and
  https://registry.khronos.org/OpenGL/extensions/ARB/ARB_direct_state_access.txt
  (Section 17.4.3 modifications).

## Actual behavior

`glClearNamedFramebufferfv` returns with `GL_NO_ERROR` and the depth texture
is untouched (still 0.25 from the pre-fill, or 0.0 in a zero-initialized
workload) whenever the FBO was created via DSA (immutable storage) and is not
the current draw framebuffer. Neither the depth value nor any error reflects
the failed clear.

## Application impact (Voxy / Minecraft)

- Voxy 0.2.19-beta (installed, unmodified) creates its chunk-bounds depth
  framebuffer with immutable DSA textures/FBO and clears it each frame via
  `ARBDirectStateAccess.nglClearNamedFramebufferfv(fbo, GL_DEPTH, 0, 1.0)`
  (`me.cortex.voxy.client.core.rendering.util.DepthFramebuffer.clear(float)`,
  bytecode verified; upstream `dev` still does this as of 2026-12-15).
- In reverse-Z mode the bounds target must be cleared to 1.0 before the bounds
  pass writes nearer depth values. With the clear dropped, the target stays at
  0.0; the reverse-Z bounds pass cannot overwrite it with `GL_LESS`, so distant
  LOD terrain is culled/not rendered.
- Upstream public report:
  https://github.com/MCRcortex/voxy/issues/656 — "[Intel Arc B580] No LOD
  rendering: reverse-Z depthBoundingBuffer remains all zero" (open/reopened,
  reported on B580 with driver 32.0.101.8974, Minecraft 26.2, Voxy 0.2.18-beta;
  reporter's controlled A/B showed `glClearNamedFramebufferfv` no-op and
  bind + `glClearBufferfv` restored terrain; another user confirmed the
  workaround on 2026-11-22). The defect therefore also reproduced on the
  earlier driver 32.0.101.8974 and still reproduces on the newer 8991.
- Related user reports on B580 thick seams/missing LODs: Voxy #626 (mixed
  thread; one user reported resolution with the same non-DSA clear workaround;
  maintainers note distinct issues mixed in that thread).
- No Voxy source or JAR is redistributed here (Voxy is all-rights-reserved);
  the standalone C++ probe does not depend on Voxy or Minecraft.

## Workaround

- Application/Voxy workaround reported upstream and mirrored by Magnum
  (`intel-windows-broken-dsa-framebuffer-clear` in
  https://doc.magnum.graphics/magnum/opengl-workarounds.html): save
  `GL_DRAW_FRAMEBUFFER_BINDING`, `glBindFramebuffer(GL_DRAW_FRAMEBUFFER,
  fbo)`, `glClearBufferfv(GL_DEPTH, 0, &value)`, restore the saved draw
  binding. This is spec-equivalent for the clear and does not disturb read
  binding, viewport, scissor, masks or attachments.
- A shader change that disables Voxy's chunk-bound culling was proposed and
  rejected by the Voxy maintainer as incorrect; the clear fallback is the
  appropriate workaround.
- ArcGL (independent app-local OpenGL interception layer, not a driver
  replacement) implements this fallback only for the verified Intel
  Windows/driver profile and only when the named depth clear targets a valid
  nonzero FBO distinct from the current draw FBO.

## Frequency and scope

- **Frequency:** deterministic; 100% of the DSA depth cases in the matrix
  above. Returns `GL_NO_ERROR`; framebuffer is complete.
- **Verified scope:** Intel Arc B580, Windows 11 build 26300, driver
  32.0.101.8991, official ICD, depth attachment `GL_DEPTH_COMPONENT24` on a
  DSA-created immutable texture + FBO, GL 3.3 and 4.6 core contexts, draw FBO
  0 bound, 64x64 and 1920x991 targets, default scissor/masks.
- **Not yet tested locally (scope unknown):** `glClearNamedFramebufferfi` on
  `GL_DEPTH24_STENCIL8`, color (`GL_COLOR`) and stencil named clears on DSA
  targets, renderbuffer attachments, a different nonzero draw FBO bound,
  non-default scissor/depth mask, other Arc Battlemage/Alchemist/Core Ultra
  products, and other driver versions.
- **Historical context:** a 2017 Intel community report on HD 530 (driver
  22.20.16.4729, Windows 10, GL 4.5 core) described
  `glClearNamedFramebufferfv(..., GL_COLOR, ...)` having no effect while
  bind + `glClearBufferfv` worked; Magnum carries a general
  `intel-windows-broken-dsa-framebuffer-clear` workaround. These are
  historical/corroborating and not proof our exact depth case has the same
  internal cause.
- **Newer drivers:** Intel's latest public driver is 32.0.101.9261 WHQL
  (December 11, 2026; previous 9175 from November 4, 2026). Their release
  notes do not mention this defect, DSA clears, Voxy or Minecraft (the only
  OpenGL item is a fixed Stalzone crash). Fix status on drivers later than
  8991 is unknown and has not been tested by the reporter.

## Requested action

1. Confirm/reproduce with the standalone probe on Arc B580 (and other
   supported Intel Windows driver stacks) on the latest driver.
2. Fix `glClearNamedFramebufferfv` / `glClearNamedFramebuffer*` so that a
   DSA-created (immutable texture) depth attachment clears correctly when the
   framebuffer is not the current draw framebuffer, honoring scissor/masks and
   existing error behavior.
3. Note the fix in release notes / provide the first fixed driver version so
   application-side workarounds can be retired.

## Attachments (after owner approval, sanitized only)

- Standalone source `probe_dsa_clear.cpp` (if the venue supports attachments)
  and the four sanitized probe JSON outputs (`probe_dsa_3_3_0.json`,
  `probe_dsa_3_3_1.json`, `probe_dsa_4_6_0.json`, `probe_dsa_4_6_1.json`). The
  JSON files contain only tool name, GL strings, requested context flags and
  numeric case results; they were checked for paths/PII and contain none.
- Do not attach raw Prism/Minecraft logs, MSInfo32/WMI exports with user or
  machine names, or Voxy JARs/source. If Intel requests system details, create
  a fresh sanitized summary and obtain owner approval first.

## Pre-posting checklist (owner)

- [ ] Owner reviewed and approved public posting and chose venue/account.
- [ ] Attachments re-checked for PII, local paths and license restrictions.
- [ ] Update `reports/research.md` / issue links after posting (if approved).
