# Intel Battlemage Driver Bugs and Workarounds

## DSA named depth clear no-op (confirmed locally on 32.0.101.8991)

### Current status

- **Driver tested:** Intel Arc B580 12 GB, Windows 11 Pro build 26300, driver
  `32.0.101.8991` (2026-08-23), official ICD `igxe2hpgicd64.dll`, native WGL
  contexts GL `4.6.0 - Build 32.0.101.8991` and GL `3.3.0 - Build
  32.0.101.8991`.
- **Confirmed:** `glClearNamedFramebufferfv(fbo, GL_DEPTH, 0, &value)` returns
  `GL_NO_ERROR` and leaves a DSA-created immutable depth texture unchanged
  when `fbo` is not the current draw framebuffer (EXP-0001,
  `reports/local/probe_dsa_{3_3,4_6}_{0,1}.json`).
- **Confirmed working:** binding the target to `GL_DRAW_FRAMEBUFFER` and
  calling `glClearBufferfv(GL_DEPTH, 0, &value)`, or issuing
  `glClearNamedFramebufferfv` while the target is already the current draw
  framebuffer.
- **Classic mutable objects:** the 2026-12-15 semantics matrix
  (`docs/dsa-clear-workaround.md`, `benchmarks/probe_dsa_semantics.cpp`)
  confirms classic mutable targets **also fail when genuinely unbound** (all
  D24/D32F/D24S8 formats, 64²/1024²/1920×1080, default or other draw FBO
  bound); bound clears pass. EXP-0001's minimal probe reported classic as
  unaffected only because its classic branch left the target FBO bound
  (`prevDraw` captured after creating/binding it); EXP-0004's properly unbound
  classic variants failed, consistent with the new matrix.
- **Multisample:** 4x D24 multisample renderbuffer FBOs (DSA-created and
  classic) also silently drop unbound named fv depth clears.
- **Not affected locally:** `glClearNamedFramebufferiv(GL_STENCIL)` and
  `glClearNamedFramebufferfi(GL_DEPTH_STENCIL)` on D24S8, and
  `glClearNamedFramebufferfv(GL_COLOR)` on RGBA8, all match bound reference
  clears across styles/sizes/bindings; Auto therefore leaves them pass-through.
- **Current-vs-historical distinction:** the 2017 Intel community report (HD
  530, driver 22.20.16.4729, color clears on a multi-attachment FBO) and
  Magnum's `intel-windows-broken-dsa-framebuffer-clear` workaround document
  older/general Intel Windows DSA clear failures. Our DepthFramebuffer depth
  no-op on B580/32.0.101.8991 is independently confirmed by EXP-0001 and
  matches the Voxy #656 reporter's controlled A/B on driver 32.0.101.8974.
- **Newer drivers:** see "Driver release status" below. Fix status on drivers
  newer than 8991 is **unknown** (not installed/tested).

### Reproduction

A minimal standalone Win32/WGL program (`benchmarks/probe_dsa_clear.cpp`,
built locally as diagnostic `build\diag\arcgl_probe_dsa_clear.exe`) requests a
core context, creates an immutable depth texture with
`glCreateTextures` + `glTextureStorage2D(GL_DEPTH_COMPONENT24, 1, w, h)`,
creates a framebuffer with `glCreateFramebuffers` and attaches depth via
`glNamedFramebufferTexture`. It pre-fills depth to `0.25` using bind +
`glClearBufferfv`, then clears to `1.0` via `glClearNamedFramebufferfv` while a
different FBO (initially draw FBO 0) is bound. Readback uses
`glGetTextureImage`/`glGetTexImage`; no driver errors are consumed before the
tested operations.

Probe command: `build\diag\arcgl_probe_dsa_clear.exe <major> <minor> <dsaImmutable 0|1>`
(e.g. `4 6 1`, `4 6 0`, `3 3 1`, `3 3 0`); JSON goes to stdout.

Expected per spec: clear value is clamped/converted like `glClearDepth` and all
1920x991 depth samples become `1.0`; `GL_NO_ERROR`; framebuffer status
`GL_FRAMEBUFFER_COMPLETE` (36053).

Actual on B580 / 32.0.101.8991 (DSA immutable target, GL 3.3 or 4.6, sizes
64x64 and 1920x991):

| Case | Result |
|---|---|
| Pre-fill bind + `glClearBufferfv(0.25)` | 4096/4096 or 1,902,720/1,902,720 samples at 0.25 |
| Control: bind target + `glClearBufferfv(1.0)` | all samples 1.0, error 0 |
| **Named clear while unbound (different draw FBO)** | **`GL_NO_ERROR`, all samples remain 0.25 (64x64: 4096/4096; 1920x991: 1,902,720/1,902,720), min 0.25, max 0.25** |
| Named clear while target is bound | all samples 1.0, error 0 |
| Classic mutable objects, named clear unbound | all samples 1.0, error 0 (both 3.3 and 4.6) |

All tested variants reported `framebufferStatus=36053` and
`prepError=0`/`namedPrepZero=0`. Initial draw/read FBO bindings were 0.

### Specification semantics (why this is a driver defect)

Sources verified 2026-12-15:

- Khronos refpage `glClearBuffer` / `glClearNamedFramebuffer*`:
  https://registry.khronos.org/OpenGL-Refpages/gl4/html/glClearBuffer.xhtml
- Khronos refpage `glClear`:
  https://registry.khronos.org/OpenGL-Refpages/gl4/html/glClear.xhtml
- `ARB_direct_state_access` spec (Rev. 52, 2025-05-08):
  https://registry.khronos.org/OpenGL/extensions/ARB/ARB_direct_state_access.txt

Key requirements:

- `glClearBufferfv(buffer, drawbuffer, value)` clears a buffer of the
  framebuffer currently bound to `GL_DRAW_FRAMEBUFFER`;
  `glClearNamedFramebufferfv(framebuffer, buffer, drawbuffer, value)` clears
  the named framebuffer without disturbing draw/read bindings (DSA purpose).
  `framebuffer = 0` selects the default framebuffer; any other value must be
  an existing framebuffer object or `GL_INVALID_OPERATION` is generated.
- With `buffer = GL_DEPTH`, `drawbuffer` must be zero; `value` is one clamped
  depth value. `glClearNamedFramebufferfv` is the DSA equivalent of
  `glClearBufferfv(GL_DEPTH, 0, value)` on the named FBO.
- Clear operations obey the pixel ownership test, scissor test, dithering and
  buffer write masks (for depth: scissor and `GL_DEPTH_WRITEMASK`); the scissor
  box bounds the cleared region; alpha/blend/logical/stencil/texture/depth
  tests are ignored (refpage `glClear`; `glClearNamedFramebufferfi` text says
  "The same per-fragment and masking operations defined for glClear are
  applied").
- Error cases (refpage): `GL_INVALID_OPERATION` for a nonexistent
  `framebuffer` name (not 0); `GL_INVALID_ENUM` if `buffer` is not `GL_COLOR`
  or `GL_DEPTH` for `*fv`; `GL_INVALID_VALUE` if `GL_DEPTH`/`GL_STENCIL`/
  `GL_DEPTH_STENCIL` and `drawbuffer != 0` (or for `GL_COLOR` with a
  `drawbuffer` outside `[0, GL_MAX_DRAW_BUFFERS-1]`). For color, `drawbuffer`
  is an index into the FBO's draw-buffer state (`GL_DRAW_BUFFERi`), not a
  fixed attachment index. No conversion case is undefined behavior, not an
  error.
- A conforming driver cannot return `GL_NO_ERROR` while silently not writing
  any depth sample. The workaround
  (`glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target)` +
  `glClearBufferfv(GL_DEPTH, 0, value)` +
  restore `GL_DRAW_FRAMEBUFFER_BINDING`) has the same spec-visible clear
  semantics (including scissor/mask) and restores the draw binding; it does
  not touch the read binding, viewport, scissor, masks, draw buffers,
  attachments or current program.

### Impact on Voxy

Voxy 0.2.19-beta's `DepthFramebuffer.clear(float)` always calls
`nglClearNamedFramebufferfv(this.framebuffer.id, GL_DEPTH, 0, value)`
(confirmed in installed JAR bytecode; upstream `dev` as of 2026-12-15 is
unchanged). `VoxyRenderSystem.setupViewport` and `BoundRenderer.render` clear
the bounds depth target with `RenderProperties.inverseClearDepth()` (`1.0` in
reverse-Z). When that clear is dropped, the bounds texture stays zero and the
far-depth bounds/LOD fragments do not produce visible distant terrain. Public
report: https://github.com/MCRcortex/voxy/issues/656 (open/reopened, 10
comments, last activity 2026-11-22; controlled reporter A/B on driver
32.0.101.8974 and a later user confirming the non-DSA workaround in
2026-11-22). Voxy #626 contains related thick-seam B580 reports that one user
resolved with the same workaround, but maintainers caution that thread mixes
distinct issues; treat #626 as reported/corroborating context, not a second
confirmed defect.

### ArcGL workaround

Auto is narrowed to the independently verified operation: **only
`glClearNamedFramebufferfv(GL_DEPTH)` on the verified Intel B580 +
driver 32.0.101.8991 profile**. `glClearNamedFramebufferiv` and
`glClearNamedFramebufferfi` are not auto-enabled merely because fv fails; they
remain pass-through under Auto on all profiles and can only be forced with
explicit `framebuffer_clear_workaround=on` (documented experimental override).
Color and invalid buffer kinds are never repaired. Full policy table, counter
schema and the 121-case differential probe matrix are in
`docs/dsa-clear-workaround.md`.

When the gate allows repair for a named clear:

1. Pass through if disabled/safe-mode, unverified profile/operation, unsupported
   buffer (color/non-depth), invalid argument (drawbuffer != 0 for
   depth/stencil or null value), fallback entry points are missing, target is 0,
   target is not a live framebuffer (`glIsFramebuffer` false — covers invalid
   and deleted names), target already equals the current draw FBO, or
   `glCheckNamedFramebufferStatus(target, GL_FRAMEBUFFER)` is not complete.
   Never calls `glGetError`, so pending application errors are preserved.
2. Otherwise save `GL_DRAW_FRAMEBUFFER_BINDING` with `glGetIntegerv`.
3. `glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target)`.
4. `glClearBufferfv(GL_DEPTH, 0, value)` (respecting scissor and masks).
5. Restore the saved draw binding unconditionally.

Read and draw bindings are handled separately; the read binding, draw buffers,
viewport, scissor, masks, attachments and current program are untouched. The
workaround is only bound on verified Intel Windows profiles, and safe mode
always bypasses it. Proxy self-test validates wrapper semantics (draw/read
binding restoration, scissor, depth mask, error preservation, zero/invalid/
deleted/incomplete FBO pass-through, invalid arguments, counter invariants,
explicit-On iv/fi override, Auto scope and safe mode) on the local B580.
Clear counters separate intercepted calls, actual repairs and 11 pass-through
reasons; off/safe bypass occurs at dispatch resolution and leaves counters 0.

### Indirect draw semantics (for the #333 experiment; no workaround enabled)

No indirect-draw workaround is implemented or enabled. Verified spec rules for
any experiment:

- **`glMultiDrawElementsIndirect(mode, type, indirect, drawcount, stride)`**
  reads `drawcount` packed 20-byte `DrawElementsIndirectCommand` structures
  (`count, instanceCount, firstIndex, baseVertex, baseInstance`) from
  `GL_DRAW_INDIRECT_BUFFER` starting at byte offset `indirect`, with `stride`
  in bytes (0 = tightly packed). It is equivalent to looping
  `glDrawElementsInstancedBaseVertexBaseInstance` for `n = 0..drawcount-1`.
  `drawcount` is a CPU/API parameter. Errors: `GL_INVALID_VALUE` if `stride`
  is not a multiple of four or `drawcount < 0`; `GL_INVALID_ENUM` for bad
  `mode`; `GL_INVALID_OPERATION` if the element array buffer is unbound or
  mapped, or mapped buffers are bound to enabled attributes or the indirect
  buffer. Source:
  https://registry.khronos.org/OpenGL-Refpages/gl4/html/glMultiDrawElementsIndirect.xhtml
- **`glMultiDrawElementsIndirectCountARB(mode, type, indirect, drawcount,
  maxdrawcount, stride)`** (core 4.6 `glMultiDrawElementsIndirectCount`) is
  similar, except `drawcount` is a **byte offset** into the buffer bound to
  `GL_PARAMETER_BUFFER_ARB` (0x80EE; core `GL_PARAMETER_BUFFER`) holding one
  `sizei` draw count, and must be a multiple of four. If the stored count is
  greater than `maxdrawcount`, the implementation stops after `maxdrawcount`
  parameter sets. The indirect commands still come from
  `GL_DRAW_INDIRECT_BUFFER`; `stride` is in basic machine units. Errors
  (core refpage): `GL_INVALID_OPERATION` if no parameter buffer is bound, if
  `drawcount` is not a multiple of four, or if reading the `sizei` at
  `drawcount` would be out of bounds. (The ARB extension text Rev. 5 instead
  lists `GL_INVALID_VALUE` for a non-multiple-of-four `drawcount`; record this
  discrepancy when testing error behavior.) Sources:
  https://registry.khronos.org/OpenGL/extensions/ARB/ARB_indirect_parameters.txt
  and
  https://registry.khronos.org/OpenGL-Refpages/gl4/html/glMultiDrawElementsIndirectCount.xhtml
- Both indirect and parameter buffers participate in
  `COMMAND_BARRIER_BIT` synchronization (ARB spec text).
- **Why generic substitution is unsafe:**
  `glMultiDrawElementsIndirect(indirect, maxdrawcount, stride)` ignores the
  GPU-written count and processes `maxdrawcount` commands. It is only
  equivalent if the true count is known without a synchronous readback (Voxy's
  model explicitly avoids that) and every command beyond the count is
  guaranteed inert. Voxy's opaque `maxdrawcount` is
  `min(400000, (int)(sectionCount*4.4 + 128))`; translucent/temporal are
  `min(100000, sectionCount)`; inactive entries are zeroed only when the
  command-generation shader writes them, which a generic wrapper cannot infer.
  Do not introduce synchronous GPU readbacks, and do not replace count-ARB
  globally; measure with native delayed timer queries first.

### Driver release status

Checked 2026-12-15 against Intel's download page
(https://www.intel.com/content/www/us/en/download/785597/intel-arc-graphics-windows.html):

- Installed: `32.0.101.8991` WHQL (local driver date 2026-08-23; Intel page
  lists release 8/25/2026).
- Newer releases available (not installed; no local evidence either way):
  32.0.101.8992 (9/2/2026), 32.0.101.8993 (9/2/2026), 32.0.101.9030
  (9/18/2026), 32.0.101.9033 WHQL (9/29/2026), 32.0.101.9034 (10/2/2026),
  32.0.101.9175 (11/4/2026), and latest **32.0.101.9261 WHQL Certified
  (December 11, 2026)**. Release notes for 9175 and 9261
  (`downloadmirror.intel.com/932449/ReleaseNotes__101.9175_WHQL.pdf`,
  `downloadmirror.intel.com/934965/ReleaseNotes_101.9261_WHQL.pdf`) do not
  mention Voxy, Minecraft, DSA or `glClearNamedFramebuffer*`; the only OpenGL
  item in 9261 is a fixed Stalzone (OpenGL) crash.
- Therefore the first driver with a possible fix is **unknown**. Updating the
  driver requires owner approval; ArcGL never installs or modifies drivers.
  After any approved update, rerun the full probe matrix
  (`arcgl_probe_dsa_clear.exe 4 6 1`, `4 6 0`, `3 3 1`, `3 3 0`) and Voxy
  visual A/B before retiring or extending profile entries.
- Draft evidence package for Intel: `reports/upstream-intel-issue-draft.md`
  (DRAFT; requires owner approval before posting anywhere).

### Probe results and open items

The 2026-12-15 differential semantics probe (`benchmarks/probe_dsa_semantics.cpp`)
covered 121 cases on B580/8991 (79 conformant, 42 divergent, 0 skipped, 0 setup
errors): fv depth unbound fails for D24/D32F/D24S8, DSA immutable and classic
mutable, 64²/1024²/1920×1080, default and nonzero other FBO bound, and 4x
multisample renderbuffers; bound calls pass. iv stencil, fi depth-stencil and
fv color pass natively. Scissor/clamp calls are dropped by the same no-op (the
mask-false case passes only observationally); pre-existing GL errors are
preserved; invalid names/deleted FBOs return 1282; invalid drawbuffer/buffer
enums match bound reference (1281/1280); zero-FBO invalid arguments match and
valid zero-FBO content is intentionally not read back. Details:
`docs/dsa-clear-workaround.md`.

- **Constant bug fixed during integration:** `src/core/gl_types.h` used to
  define `kGlStencil = 0x0B90` (`GL_STENCIL_TEST`) instead of `GL_STENCIL`
  (0x1802); P0-B integration corrected it. The compatibility layer still uses
  explicit local clear constants (`kClearBufferStencil = 0x1802`) and unit
  tests assert them.
- Measure the per-call `glIsFramebuffer` + `glGetIntegerv` +
  `glCheckNamedFramebufferStatus` overhead; consider shadowing draw binding
  only if measured material and safe across all binding call paths.
- Default-framebuffer content is not validated by the probe (unsafe
  `glReadPixels` on driver 8991); depth-mask naming gap remains observationally
  limited while the driver drops the clear.
- Re-test newer Intel drivers when approved with
  `arcgl_probe_dsa_semantics.exe` and remove obsolete profile entries once
  verified fixed.
