# ArcGL Experiments

Each experiment records hypothesis, changed files, driver, settings, baseline and
candidate data, variance, correctness, stability and decision. Raw data lives in
`reports/local/experiments/` (not published).

## EXP-0001 — Reproduce DSA depth clear no-op on Intel Arc B580 / 32.0.101.8991

- **Date:** 2026-12-15 UTC
- **Hypothesis:** `glClearNamedFramebufferfv` silently fails on an Intel Windows
  driver for Voxy's reverse-Z depth framebuffer, leaving depth all zero; binding
  the FBO and using `glClearBufferfv` restores the clear.
- **Changed files:** `benchmarks/probe_dsa_clear.cpp` (new independent diagnostic).
- **Environment:** B580 12 GB, driver 32.0.101.8991, Windows 11 build 26300,
  native WGL hidden window, no game process competing.
- **Method:** Create `GL_DEPTH_COMPONENT24` target, pre-fill depth with
  `glClearBufferfv(0.25)`, then compare:
  1. bind FBO + `glClearBufferfv(1.0)`;
  2. named `glClearNamedFramebufferfv(fbo, GL_DEPTH, 0, 1.0)` with a different FBO bound;
  3. named clear while target FBO is bound.
  Read back with `glGetTextureImage` / `glGetTexImage` and classify 0 / 1 / middle.
  Matrix: GL 3.3 and 4.6 core × DSA-created immutable texture/FBO vs classic mutable objects.
- **Baseline / result:** all variants return `GL_NO_ERROR` and report
  `GL_FRAMEBUFFER_COMPLETE`. DSA-created immutable objects + named clear while
  unbound leave **all** samples at `0.25` (4096/4096 and 1,902,720/1,902,720).
  Binding + `glClearBufferfv`, named clear while bound, and classic objects all
  produce `1.0` in every sample.
- **Variance:** deterministic across the matrix; repeated across 64x64 and 1920x991.
- **Correctness:** existing reporter evidence (Voxy #656) matches; local probe
  confirms current driver 8991 still affected for DSA-created objects. The
  probe does not consume GL errors and checks `framebufferStatus=36053`.
- **Decision:** **CONFIRMED**. Implement a narrowly scoped named depth-clear
  workaround in ArcGL: only when enabled for matching hardware/profile, target is
  a non-zero valid framebuffer distinct from current draw FBO, clear through
  `glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target)` + `glClearBufferfv`, then
  restore the previous draw binding. Keep color/named paths untouched until tested.
  Open question: whether `glIsFramebuffer`/`glGetIntegerv` overhead matters;
  measure before/after and consider shadow state if justified.
- **Raw evidence (local only):** `reports/local/probe_dsa_3_3_1.json`,
  `reports/local/probe_dsa_3_3_0.json`, `reports/local/probe_dsa_4_6_1.json`,
  `reports/local/probe_dsa_4_6_0.json`.
