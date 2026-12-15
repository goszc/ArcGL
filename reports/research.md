# ArcGL Research Notes

_Last verified: 2026-12-15 UTC against live GitHub APIs, Khronos specs, Intel
download pages/release notes, LWJGL 3.4.3/master sources and the locally
installed `voxy-0.2.19-beta.jar` (read-only `javap` inspection)._

Status vocabulary: **confirmed** = reproduced locally on the installed B580 /
32.0.101.8991 or directly verified in source/bytecode/spec; **reported** =
third-party claim without local reproduction; **historical** = older evidence
that may not reflect current drivers/versions; **unknown** = not yet verified.

## 1. Voxy

### Repository and upstream state

- Repository: https://github.com/MCRcortex/voxy (default branch `dev`; latest
  commit `1db539c05e`, 2026-12-09T03:30:35Z "fix build again"; repo `pushed_at`
  2026-12-09T04:58:28Z; GitHub commit search found **no commits after
  2026-12-09**). Latest commit on any branch is the same `dev` head (other
  branches are older: `263` 2026-10-19, `2622` 2026-07-04, `offthread-load`
  2026-10-04, `12111` 2026-05-25, etc.).
- Only newer upstream activity observed is open PR **#799** "Port to Minecraft
  26.4 and Iris 1.12" (opened 2026-12-10T13:51:35Z, updated 2026-12-10, open,
  not merged; 29 files; does not touch `DepthFramebuffer`):
  https://github.com/MCRcortex/voxy/pull/799
- **License:** `LICENSE.md` says `Copyright 2025 MCRcortex / All rights reserved.
  / Do not redistribute.` Installed `fabric.mod.json` reports
  `"license": "All-Rights-Reserved"`. ArcGL must not copy, vendor, patch,
  repackage or redistribute Voxy code or JARs. All ArcGL work uses independent
  implementations and observable/intercepted behavior.
- Installed candidate JAR (not in this repo): `voxy-0.2.19-beta.jar`, 12,662,161
  bytes, SHA-256 `A06E4D93DB88DC22D6CDE6DFE1E58D8428AE271D1F432BBB430735336F4B5C12`;
  `fabric.mod.json` id `voxy`, version `0.2.19-beta`, depends Minecraft
  `>=26.2- <=26.2`, Sodium `=0.9.1` or `>=0.9.2- <=0.9.2`.
- Bytecode verified in the installed JAR (details in `docs/voxy.md`):
  - `DepthFramebuffer.clear(float)` calls only
    `ARBDirectStateAccess.nglClearNamedFramebufferfv(framebuffer.id, GL_DEPTH
    (6145), 0, value)`; `clearStencil(int)` calls `nglClearNamedFramebufferiv`.
    `DepthFramebuffer` does not reference `glClearBufferfv`.
  - `VoxyRenderSystem.setupViewport(...)` and `BoundRenderer.render(...)` pass
    `RenderProperties.inverseClearDepth()` to `viewport.depthBoundingBuffer.clear`
    (1.0 when reverse-Z is active, 0.0 otherwise).
  - `MDICSectionRenderer.renderTerrain/renderTranslucent` call
    `ARBIndirectParameters.glMultiDrawElementsIndirectCountARB` (LWJGL wrapper
    for the native `nglMultiDrawElementsIndirectCountARB`) with
    `(GL_TRIANGLES=4, GL_UNSIGNED_SHORT=5123, indirectOffset, drawCountOffset,
    maxDrawCount, 0)`; `buildDrawCalls` also uses `glDrawElementsIndirect` and
    `glDispatchComputeIndirect`.
  - `Capabilities.isIntel` is derived from `GL_RENDERER.toLowerCase().contains("intel")`.
- Upstream `dev` `DepthFramebuffer.java` fetched raw on 2026-12-15 still calls
  only `nglClearNamedFramebufferfv` in `clear(float)` (no non-DSA fallback).
- Commit `141a7a42e2e37bb053cd30470db252d48f4cd4c9` ("Fix Windows Intel depth
  framebuffer clears on Minecraft 26.3", 2026-11-25, author
  `pinetreee619-rgb`, https://github.com/MCRcortex/voxy/commit/141a7a42e2e37bb053cd30470db252d48f4cd4c9)
  exists in the repository but is **not merged into `dev`** as observed.
  ArcGL cannot redistribute that patch; our independent implementation lives in
  the native interception layer and covers the installed JAR unchanged.

### Issue #656 — invisible distant terrain / depth bounds all zero

- URL: https://github.com/MCRcortex/voxy/issues/656
- State: **OPEN** (`state_reason: reopened`), created 2026-08-24T12:29:04Z,
  updated 2026-11-22T03:44:45Z, 10 comments, no labels.
- Reporter/controlled-test author: `FFDVDGD`; maintainer: `MCRcortex`.
- Original environment (reported): Windows 11 build 26200, B580, Intel driver
  `32.0.101.8974`, Minecraft 26.2, Fabric 0.19.3, Voxy 0.2.18-beta, Sodium
  0.9.1, Iris absent, render distance 2 chunks.
- Reported observation: LOD data exists, MDIC commands are non-zero
  (`opaqueDrawCount: 41439`), but no distant terrain renders. Readback of
  1920x991 depth targets shows all zeroes. Reverse-Z `quads.frag` compares
  `gl_FragCoord.z > depthTex` and discards all LOD fragments.
- Maintainer rejected the shader-bypass workaround (disabling chunk-bound
  culling) as incorrect and suspected a driver bug.
- Controlled A/B follow-up (reporter, 2026-08-26): `DepthFramebuffer.clear(1.0f)`
  using `glClearNamedFramebufferfv` returns with no GL error while depth stays
  zero. Replacing only that call with saved `GL_DRAW_FRAMEBUFFER_BINDING`,
  `glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo)`, `glClearBufferfv(GL_DEPTH, 0,
  &depth)`, then restoring the binding restored distant terrain without
  touching shaders. Reporter cites:
  - Intel community report (2017, HD 530, driver 22.20.16.4729, color clear):
    `glClearNamedFramebufferfv` has no effect, bind + `glClearBufferfv` works —
    https://community.intel.com/t5/Graphics/OpenGL-DSA-error-glClearNamedFramebufferfv-has-no-effect-in-4-5/td-p/1156802
  - Magnum workaround `intel-windows-broken-dsa-framebuffer-clear`:
    https://doc.magnum.graphics/magnum/opengl-workarounds.html
- Later comments: maintainer/collaborator objected to redistributing Voxy JARs
  against the license; user `HEX919` (2026-11-22) confirmed the non-DSA clear
  workaround fixed rendering after driver updates did not. Maintainer comment
  (KarmaMarazu, 2026-08-28) says "the solution is a driver update (or using an
  older version)".
- **Local reproduction (driver 32.0.101.8991):** independent WGL probe confirms
  the bug on the currently installed driver. It is triggered with **DSA-created
  immutable texture/FBO objects** (`glCreateTextures` + `glTextureStorage2D` +
  `glCreateFramebuffers` + `glNamedFramebufferTexture`) and
  `glClearNamedFramebufferfv` when the target FBO is not the current draw FBO.
  Classic mutable objects (`glGenTextures` + `glTexImage2D` +
  `glGenFramebuffers` + `glFramebufferTexture2D`) do not fail; named clear while
  the target is bound also succeeds. Both GL 3.3 and 4.6 core contexts are
  affected. Details: `EXPERIMENTS.md` EXP-0001, raw local JSON in
  `reports/local/probe_dsa_{3_3,4_6}_{0,1}.json`.
- Confidence: **confirmed** for the native DSA depth-clear no-op on driver 8991
  and independent reporter evidence for Voxy #656; exact internal ICD mechanism
  **unknown**. The bug's presence on drivers newer than 8991 is **unknown**
  (not installed/tested; see Section 3).

### Issue #333 — poor performance on Arc dGPUs

- URL: https://github.com/MCRcortex/voxy/issues/333
- State: **OPEN**, created 2026-02-04T14:57:41Z, updated 2026-08-12T08:50:55Z,
  2 comments, no labels.
- Reporter `djmrFunnyMan` reports 30 ms-class Voxy cost on B580 vs <0.2 ms on
  Ryzen iGPU (per IGCIT #1350), links spark profiles and crash/log attachments.
  Comment 2026-02-06: Intel asked the mod developer to contact them directly
  (links IGCIT #1350). Comment 2026-08-12 (`ElliottDyson`): asks for updates.
- Confidence: performance symptom **reported**, root cause **unverified**; Spark
  attribution to `nglMultiDrawElementsIndirectCountARB` may be misleading
  because of async GPU work (reporter acknowledges this). No fix status.
- Experiment: native delayed timer-query microbenchmark comparing count-ARB,
  MDI, single indirect draws, persistent-mapped GPU-generated command buffers,
  and rings on local driver 8991. Do not infer safety of a generic MDI
  substitution. `MDICSectionRenderer` call parameters from the installed JAR are
  documented in `docs/voxy.md`.

### Issue #626 — visual crack between LOD and near-field rendering

- URL: https://github.com/MCRcortex/voxy/issues/626
- State: **OPEN**, created 2026-08-01T00:38:25Z, updated 2026-09-11T09:23:55Z,
  23 comments, no labels. Title: `[Intel] Visual crack between LOD and
  near-field rendering (since v0.2.14)`.
- Reporter `cxgvincent1` (Intel Arc B390 mentioned later) reports a wide
  seam/gap between near-field and LOD terrain and sometimes missing LODs on
  Intel. Multiple B580 users (`carlmolsson`, `pinetreee619-rgb`) report the same
  thick seam starting after a driver update.
- `carlmolsson` (2026-08-29) tried the #656 non-DSA clear workaround on Voxy
  0.2.19 and reported the huge void/seam disappeared over 30 minutes of testing.
  `FFDVDGD` noted seams and complete non-rendering occurred/resolved together
  on the same setup, while `KarmaMarazu`/maintainers cautioned that thread
  mixes two distinct issues (a known regular thin seam with subdivision settings
  affecting NVIDIA users, and an Intel-specific driver symptom).
- Confidence: NVIDIA thin seam **reported/historical known issue**; thick
  B580 seam/LOD gap plausibly shares the #656 DSA depth-clear mechanism
  (**reported**, one user A/B), but no local B580 reproduction of this visual
  seam has been validated yet. Do not treat #626 as proof of a second defect.

### Issue #301 — voxy 1.21.8 not rendering chunks on Intel Iris Plus iGPU

- URL: https://github.com/MCRcortex/voxy/issues/301
- State: **OPEN**, created 2026-01-21T17:26:07Z, updated 2026-02-01T11:08:47Z,
  1 comment, no labels.
- Reporter `ampm-peta`: Voxy on MC 1.21.8 does not render chunks on Intel Iris
  Plus integrated graphics. Only comment (`faillord972`, 2026-02-01) reports
  `/voxy import world ...` importing no chunks / LODs loaded but invisible, and
  says full world loading imports "properly" but still not visible.
- Confidence: old, low-information report on older MC/Voxy/iGPU; relation to the
  DSA depth-clear defect is **unverified** (could be import/version/iGPU
  specific). Not used as evidence for ArcGL workarounds.

## 2. Intel GPU Community Issue Tracker #1350

- URL: https://github.com/IGCIT/Intel-GPU-Community-Issue-Tracker-IGCIT/issues/1350
- Title: `Voxy mod for Minecraft has poor performance due to a slow function call`
- State: **CLOSED / COMPLETED** on 2026-02-05T14:54:53Z (label `Support Request`;
  created 2026-02-05T08:46:01Z; updated 2026-03-29T00:36:29Z; 1 comment).
  Searching IGCIT for `voxy` returns only this issue (total 1).
- Reported: B580, driver `32.0.101.8425`, Windows 11 25H2, Ryzen 7600X,
  OpenGL 4.6, Voxy 0.2.10-alpha on MC 1.21.11. `nglMultiDrawElementsIndirectCountARB`
  up to ~90% of Spark frametime / up to 30 ms; Ryzen iGPU <0.2 ms. Repro steps
  include `/chunky start` and `/voxy import current`. The report explicitly
  cautions Spark may misattribute GPU async work.
- Intel response (Felipe-Intel, 2026-02-05): asked reporter to have the mod
  developer submit a case via Intel Graphics support for B-Series cards; closed
  as completed. No fix commit, driver version or technical diagnosis is linked.
- Confidence: performance complaint **reported**; root cause and whether count
  ARB itself is slow **unverified**; closure is not evidence of a confirmed or
  fixed defect.
- Local follow-up: measure on 32.0.101.8991 with independent native benchmark;
  use delayed GPU timer queries and PresentMon, not CPU-only Spark attribution.

## 3. Intel driver release status (installed vs newer)

- Installed locally: **32.0.101.8991** (local driver date 2026-08-23; Intel
  download page lists 32.0.101.8991 WHQL Certified, 8/25/2026, Download ID
  927121). No driver installation is performed or authorized without owner
  approval.
- Intel download page checked 2026-12-15:
  https://www.intel.com/content/www/us/en/download/785597/intel-arc-graphics-windows.html
  - Latest: **32.0.101.9261 WHQL Certified, December 11, 2026** (ID #785597;
    859.5 MB; installer `gfx_win_101.9261.exe`; release notes
    https://downloadmirror.intel.com/934965/ReleaseNotes_101.9261_WHQL.pdf).
  - Previous versions listed: 32.0.101.8992 (9/2/2026), 32.0.101.8993
    (9/2/2026), 32.0.101.9030 (9/18/2026), 32.0.101.9033 WHQL (9/29/2026),
    32.0.101.9034 (10/2/2026), 32.0.101.9175 WHQL (11/4/2026; notes
    https://downloadmirror.intel.com/932449/ReleaseNotes__101.9175_WHQL.pdf;
    some third-party mirrors label 9175 non-WHQL, Intel's own page table labels
    it WHQL Certified).
- Release-note scan (32.0.101.9261 and 32.0.101.9175 summaries): neither lists
  Voxy, Minecraft, DSA, `glClearNamedFramebuffer*`, or a general OpenGL
  named-clear fix. The only OpenGL item in 9261 is a fixed crash in Stalzone
  (OpenGL) after the tutorial; 9175 lists Stalzone OpenGL crash as a known
  issue. 9261 fixed items are otherwise DX12/Game On/graphics-software items.
- Our defect is absent from these notes, so the fix status on 9033/9175/9261 is
  **unknown** (absence from release notes is not proof it remains, nor proof it
  was fixed silently). After any approved update, rerun `arcgl_probe_dsa_clear`
  matrix and Voxy visual A/B before enabling/disabling profile entries.

## 4. LWJGL 3.4.x OpenGL loading and releases

- Repository: https://github.com/LWJGL/lwjgl3 (BSD-3-Clause per GitHub API).
- Releases (checked 2026-12-15): **3.4.3** published 2026-08-23T21:31:07Z
  (latest), 3.4.2 published 2026-07-13T19:19:43Z, 3.4.1 published
  2026-02-03T23:53:23Z, 3.4.0 2026-01-18. `master` bumped to 3.5.0 on
  2026-09-01; latest commits observed 2026-09-02 (core library-path/dlopen
  fixes, Vulkan/bgfx/harfbuzz/mimalloc updates); no 3.5.0 release yet.
- Observed local Minecraft 26.2 reports backend `LWJGL version 3.4.1-snapshot`
  and the instance uses LWJGL 3.4.1; ArcGL targets the installed 3.4.1 loading
  path.
- Source verified at tag `3.4.3` and `master`:
  - `org.lwjgl.opengl.GL.loadNative()` calls
    `Library.loadNative(GL.class, "org.lwjgl.opengl",
    Configuration.OPENGL_LIBRARY_NAME, Configuration.OPENGL_LIBRARY_NAME_DEFAULTS())`.
  - `Configuration.OPENGL_LIBRARY_NAME` is system property
    `org.lwjgl.opengl.libname`; `Configuration.OPENGL_EXPLICIT_INIT` is
    `org.lwjgl.opengl.explicitInit`.
  - `Library.loadNative` METHOD 1 accepts an **absolute path** and calls
    `apiCreateLibrary(path)` (`LoadLibrary` on Windows) directly.
  - In `GL.create(SharedLibrary)` the Windows `SharedLibrary.Delegate` resolves
    every function through the loaded library's exported `wglGetProcAddress`
    first; if that returns NULL, it falls back to `GetProcAddress` on the same
    library handle (`library.getFunctionAddress(functionName)`).
  - If `loadNative()` throws, `GL.create()` catches `Throwable` and tries
    EGL/OSMesa fallbacks; a bad `libname` path can therefore surface as the
    generic `There is no OpenGL context management API available.` message
    rather than the original loader error. Diagnostics note only.
- Local native library inspection: `lwjgl_opengl.dll` (359,936 bytes from
  `lwjgl-opengl-natives-windows-3.4.1.jar`) imports only `KERNEL32.dll`
  (`GetProcAddress`, `LoadLibraryExW`) and exports JNI stubs including
  `WGL_nwglGetProcAddress`, `GL45C_nglClearNamedFramebufferfv__IIIJ`, and
  `GL45C_glClearNamedFramebufferfi`.
- **Decision (evidence-based):** implement ArcGL as an application-local
  provider DLL passed via `-Dorg.lwjgl.opengl.libname=C:\...\arcgl_gl.dll` on
  the isolated lab instance (`ArcGL Lab`). Export `wglGetProcAddress` plus WGL
  core functions; our `wglGetProcAddress` resolves real System32 pointers,
  sanitizes invalid sentinel returns (`1, 2, 3, -1`), falls back to
  `GetProcAddress(realOpengl32, name)` for GL/WGL 1.1 names, and returns ArcGL
  wrappers for targeted functions. This avoids placing/replacing
  `opengl32.dll`, avoids modifying the Java runtime, and avoids GLFW
  assumptions.
- Verified in lab launch logs (`build/diag/arcgl.log`): provider loaded, GLFW
  context creation via system WGL interoperates with LWJGL calls routed
  through our provider; logs show Intel vendor / `Intel(R) Arc(TM) B580
  Graphics` / `3.3.0 - Build 32.0.101.8991` and
  `verifiedFramebufferProfile=true`; no GDI/software fallback observed.
- Upstream need: **none required** (notes only in
  `reports/upstream-lwjgl-notes.md`). LWJGL correctly forwards the driver bug;
  no LWJGL defect is known.

## 5. Khronos spec semantics (verified against registry pages)

Sources fetched 2026-12-15:
- `glClearBuffer` / `glClearNamedFramebuffer*` reference page:
  https://registry.khronos.org/OpenGL-Refpages/gl4/html/glClearBuffer.xhtml
- `glClear` reference page:
  https://registry.khronos.org/OpenGL-Refpages/gl4/html/glClear.xhtml
- `ARB_direct_state_access` spec (Revision 52, modified 2025-05-08):
  https://registry.khronos.org/OpenGL/extensions/ARB/ARB_direct_state_access.txt
- `ARB_indirect_parameters` spec (Revision 5, modified 2020-11-11):
  https://registry.khronos.org/OpenGL/extensions/ARB/ARB_indirect_parameters.txt
- `glMultiDrawElementsIndirect` reference page:
  https://registry.khronos.org/OpenGL-Refpages/gl4/html/glMultiDrawElementsIndirect.xhtml
- `glMultiDrawElementsIndirectCount` reference page:
  https://registry.khronos.org/OpenGL-Refpages/gl4/html/glMultiDrawElementsIndirectCount.xhtml

### 5.1 glClearNamedFramebufferfv vs glClearBufferfv

- Both are core since OpenGL 4.5 / `ARB_direct_state_access` (refpage version
  table). `glClearBufferfv(buffer, drawbuffer, value)` clears a buffer of the
  framebuffer currently bound to `GL_DRAW_FRAMEBUFFER`.
  `glClearNamedFramebufferfv(framebuffer, buffer, drawbuffer, value)` clears the
  named framebuffer `framebuffer`; `framebuffer = 0` selects the default
  framebuffer (refpage; DSA spec: "For ClearNamedFramebuffer*, `<framebuffer>`
  is zero or the name of a framebuffer object. If `<framebuffer>` is zero, then
  the default framebuffer is affected").
- For `buffer = GL_DEPTH`, `drawbuffer` **must be zero**; `value` points to one
  float, clamped/converted like `glClearDepth`. Only `*fv` forms accept
  `GL_DEPTH`. `GL_DEPTH_STENCIL` uses `glClearNamedFramebufferfi`, equivalent
  to separate clears and "The same per-fragment and masking operations defined
  for glClear are applied" (refpage).
- Per `glClear`: the pixel ownership test, scissor test, dithering and buffer
  write masks affect the clear; the scissor box bounds the cleared region;
  alpha/blend/logical/stencil/texture/depth-test are ignored. For depth that
  means scissor and `GL_DEPTH_WRITEMASK` (plus pixel ownership) govern which
  samples are written.
- Errors (refpage): `GL_INVALID_OPERATION` if `framebuffer` is neither 0 nor an
  existing framebuffer object; `GL_INVALID_ENUM` if `buffer` is not
  `GL_COLOR`/`GL_DEPTH` for `fv`; `GL_INVALID_VALUE` if `GL_DEPTH`/`GL_STENCIL`/
  `GL_DEPTH_STENCIL` and `drawbuffer != 0`; `GL_INVALID_VALUE` if `GL_COLOR` and
  `drawbuffer` is negative or `>= GL_MAX_DRAW_BUFFERS`. For `GL_COLOR`,
  `drawbuffer` indexes the FBO's draw-buffer state (`GL_DRAW_BUFFERi`), not a
  fixed attachment number; if that draw buffer is `GL_NONE` the command has no
  effect.
- No error is generated for a framebuffer object clear that the driver fails to
  perform (our local repro returns `GL_NO_ERROR` while depth stays unchanged).
- Named clears are defined by DSA to not disturb current draw/read bindings;
  this is why the spec-equivalent workaround is save `GL_DRAW_FRAMEBUFFER_BINDING`,
  bind target as `GL_DRAW_FRAMEBUFFER`, `glClearBufferfv(GL_DEPTH, 0, value)`,
  restore the saved draw binding. Read binding, viewport, scissor, masks,
  draw buffers and attachments are left untouched; scissor/mask effects of
  `glClearBufferfv` match the named command.

### 5.2 glMultiDrawElementsIndirectCountARB vs glMultiDrawElementsIndirect

- Packed command (`DrawElementsIndirectCommand`, 20 bytes): `uint count;
  uint instanceCount; uint firstIndex; int baseVertex; uint baseInstance;`.
  `glMultiDrawElementsIndirect(mode, type, indirect, drawcount, stride)` reads
  `drawcount` commands from the buffer bound to `GL_DRAW_INDIRECT_BUFFER`
  starting at byte offset `indirect`, separated by `stride` (0 = tightly
  packed), and is equivalent to a loop of
  `glDrawElementsInstancedBaseVertexBaseInstance` calls for `n =
  0..drawcount-1`. `drawcount` is supplied by the CPU/API call.
  Errors: `GL_INVALID_VALUE` if `stride` is not a multiple of four or
  `drawcount` is negative; `GL_INVALID_ENUM` for bad `mode`;
  `GL_INVALID_OPERATION` if no element array buffer is bound / mapped, or if
  mapped buffers are bound to enabled attribute arrays or the indirect buffer.
- `glMultiDrawElementsIndirectCountARB(mode, type, indirect, drawcount,
  maxdrawcount, stride)` (promoted to core 4.6 as
  `glMultiDrawElementsIndirectCount`) behaves similarly, except `drawcount` is
  a **byte offset** into the buffer bound to `GL_PARAMETER_BUFFER_ARB`
  (core token `GL_PARAMETER_BUFFER`, 0x80EE) at which a single `sizei` value
  holding the actual draw count is stored. `drawcount` must be a multiple of
  four. If the stored count is greater than `maxdrawcount`, the implementation
  stops processing after `maxdrawcount` parameter sets. `indirect` still comes
  from `GL_DRAW_INDIRECT_BUFFER`; `stride` is in basic machine units.
  Errors: `GL_INVALID_OPERATION` if no buffer is bound to the parameter buffer
  binding; `GL_INVALID_OPERATION` (core 4.6 refpage) / `GL_INVALID_VALUE`
  (ARB extension text, Rev. 5) if `drawcount` is not a multiple of four;
  `GL_INVALID_OPERATION` if reading the `sizei` at `drawcount` from the
  parameter buffer would be out of bounds. The extension's
  `COMMAND_BARRIER_BIT` language covers both the indirect and parameter buffers.
- Generic substitution safety: replacing count-ARB with
  `glMultiDrawElementsIndirect(indirect, maxdrawcount, stride)` is **not
  equivalent** unless (a) the true GPU-produced count is known without a
  synchronous readback, or (b) every command entry in `[count,
  maxdrawcount)` is guaranteed inert (e.g. zero `count`/`instanceCount`) and
  the actual count can be expressed without CPU/GPU sync, and (c) all buffer
  binding/barrier/out-of-bounds semantics match. Count-ARB exists specifically
  to avoid mapping/reading the counter. Voxy's opaque `maxdrawcount` is
  `min(400000, (int)(sectionCount*4.4 + 128))`, translucent and temporal are
  `min(100000, sectionCount)`, so a fixed CPU drawcount is not available
  generically. Any experiment must verify command bounds, stride, count limits
  and visual equivalence; prefer application-specific integration over a
  generic wrapper if semantics cannot be inferred.

## 6. Related reports / venue notes

- Magnum OpenGL workarounds document (fetched 2026-12-15):
  `intel-windows-broken-dsa-framebuffer-clear`: "DSA
  glClearNamedFramebuffer*() on Intel Windows drivers doesn't do anything.
  Using the non-DSA code path as a workaournd." Also documents related Intel
  Windows DSA defects (cubemaps, buffer/VAO DSA, layered cube map array FBO
  attachment, `glBindTextureUnit` unbind, indexed queries, integer vertex
  attributes) and `mesa-broken-dsa-framebuffer-clear` (Mesa 24). Its scope is
  wider than our depth repro, supporting plausibility of a long-standing
  Intel Windows DSA clear defect, but our scope is verified only by our probe.
- Intel community thread (historical): 2017-07-29, Lenovo T460p HD 530, driver
  22.20.16.4729, Windows 10, GL 4.5 core: `glClearNamedFramebufferfv(...,
  GL_COLOR, index, ...)` had no effect, bind + `glClearBufferfv` worked; second
  user on driver 26.20.100.6890 with one color attachment; reporter suspected
  multi-attachment FBO. This is color-clear/historical, not a depth repro on
  B580, but same API family.
- ArcGL upstream Intel draft: `reports/upstream-intel-issue-draft.md` (DRAFT,
  not submitted; requires owner approval before any public post).
- ArcGL upstream LWJGL notes: `reports/upstream-lwjgl-notes.md` (no upstream
  action needed).
- Khronos OpenGL Registry: https://registry.khronos.org/OpenGL/ and OpenGL Wiki:
  https://wikis.khronos.org/opengl/ (wiki returned HTTP 403 for direct fetch
  2026-12-15; spec semantics above taken from the Khronos refpages and ARB
  extension specs listed in Section 5).

## 7. Open questions

1. Does `glClearNamedFramebufferfv` fail for DSA color/stencil clears too, or
   only depth on DSA-created immutable targets? Does `glClearNamedFramebufferfi`
   on `GL_DEPTH24_STENCIL8` fail? Are renderbuffer attachments affected? Test
   before broadening the workaround.
2. Does the named depth clear fail only when draw FBO is 0, or also when any
   different nonzero FBO is bound, and does anything change with scissor/depth
   mask enabled? (Probe currently leaves defaults; wrapper self-test validates
   scissor/mask preservation logically but not the driver defect with scissor.)
3. What is the overhead of `glIsFramebuffer` + `glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING)`
   per wrapped clear? Measure; if material, use context-local shadow binding
   state with safe fallback.
4. Does driver 8991 still show the indirect-count slowdown reported in #333 /
   IGCIT #1350? Benchmarks pending; newer drivers 9033/9175/9261 also untested.
5. Does Voxy 0.2.19-beta on Minecraft 26.2 exhibit missing distant terrain with
   driver 8991 before the workaround? Local in-game A/B with identical camera
   positions and depth-readback evidence is still pending full Stage C/G
   validation; existing single captures are not clean evidence.
6. Which newer Intel driver (if any) fixes the DSA depth-clear no-op? Requires
   owner approval to install and retest.
7. For diagnostics: confirm `RenderStatistics`/`GPUTiming` gpu_debug overhead
   and whether enabling them only in diagnostic passes (never clean runs)
   preserves measurement validity; verify `StreamedBoundStore.getCount()`
   semantics before using it as a visible-section count.
