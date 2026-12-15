# Intel Battlemage Driver Bugs and Workarounds

## DSA named depth clear no-op (confirmed locally on 32.0.101.8991)

### Reproduction

A minimal standalone WGL program (`benchmarks/probe_dsa_clear.cpp`) requests a
core context, creates an immutable depth texture with
`glCreateTextures` + `glTextureStorage2D(GL_DEPTH_COMPONENT24)`, creates a
framebuffer with `glCreateFramebuffers` and attaches depth via
`glNamedFramebufferTexture`. It pre-fills depth to `0.25` using bind +
`glClearBufferfv`, then clears to `1.0` via `glClearNamedFramebufferfv` while a
different FBO is bound.

Expected: all depth samples become `1.0`. Actual on B580 / 32.0.101.8991:
`GL_NO_ERROR`, framebuffer complete, all 1,902,720 samples remain `0.25`.
Binding the target to `GL_DRAW_FRAMEBUFFER` and calling `glClearBufferfv`
writes `1.0` to every sample; named clear while already bound also works.
Classic mutable objects are not affected in our probe.

### Impact on Voxy

Voxy's reverse-Z renderer clears its chunk-bounds depth texture via
`glClearNamedFramebufferfv`. When that clear is dropped, the bounds texture is
zero and the terrain shader discards every far fragment. Public report:
https://github.com/MCRcortex/voxy/issues/656.

### ArcGL workaround

When enabled for a matching hardware/driver profile, intercept depth clears:

1. If disabled, safe-mode, unknown hardware, target is 0, target equals current
   draw FBO, or `glIsFramebuffer(target)` is false, call the real named clear.
2. Otherwise save `GL_DRAW_FRAMEBUFFER_BINDING` with `glGetIntegerv`.
3. `glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target)`.
4. `glClearBufferfv(GL_DEPTH, 0, value)` (respecting scissor and masks).
5. Restore the saved draw binding unconditionally.

Read and draw bindings are tracked separately; the read binding, draw buffers,
viewport, scissor, masks, attachments and current program are untouched. The
workaround is only bound on verified Intel Windows profiles, and safe mode
always bypasses it.

### Open items

- Broaden/limit to exact buffer targets and unsupported contexts after further
  probes (e.g. color/stencil clear failures, non-zero other FBO bound).
- Measure the per-call query overhead; consider shadowing draw binding only if
  measured material and safe across all binding call paths.
- Re-test future Intel drivers and remove obsolete entries from the profile.
