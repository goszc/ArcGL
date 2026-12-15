# DSA Named Clear Workaround — Operation-Specific Scope, Counters and Probe Matrix

_Last updated: 2026-12-15 UTC. Hardware: Intel Arc B580 12 GB, driver
32.0.101.8991, Windows 11 Pro build 26300, native WGL GL 4.6.0 core
(`4.6.0 - Build 32.0.101.8991`) for the semantics probe; proxy self-tests run
in a GL 3.3.0 core context (`3.3.0 - Build 32.0.101.8991`), matching Minecraft._

This document covers P0-B: narrowing the automatic workaround to the
independently verified operation, preserving edge-case semantics and making the
clear counters auditable. It complements `docs/driver-bugs.md` (defect
reproduction and specification background).

## 1. Operation-specific gating (Auto is narrow)

The pure gate lives in `src/compatibility/clear_policy.*`; verified flags live
in `src/hardware/profile.*`.

| Operation / buffer | Auto on verified B580 / 8991 | Auto on unverified GPU/driver | Explicit On | Off / safe_mode |
|---|---|---|---|---|
| `glClearNamedFramebufferfv` + `GL_DEPTH` | **Repair** (verified by EXP-0001 and the 2026-12-15 probe matrix) | Pass-through (`unverified_profile`) | Repair (force/experimental) | Pass-through / dispatch returns genuine pointer |
| `glClearNamedFramebufferiv` + `GL_STENCIL` | **Pass-through** (`unverified_operation`; not auto-enabled because fv fails) | Pass-through (`unverified_profile`) | Repair (force/experimental) | Pass-through / genuine pointer |
| `glClearNamedFramebufferfi` + `GL_DEPTH_STENCIL` | **Pass-through** (`unverified_operation`; not auto-enabled because fv fails) | Pass-through (`unverified_profile`) | Repair (force/experimental) | Pass-through / genuine pointer |
| `GL_COLOR` for fv/iv, or any invalid buffer enum | Pass-through (`unsupported_buffer`), never repaired | Pass-through | Pass-through, never repaired | Pass-through |
| `drawbuffer != 0` for depth/stencil, or null value pointer for fv/iv | Pass-through (`invalid_argument`) | Pass-through | Pass-through | Pass-through |

`HardwareInfo` still carries the legacy `verified_framebuffer_profile` flag for
the verified GPU+driver pair, plus independent operation flags:

- `verified_clear_named_fv_depth = true` on B580 + 32.0.101.8991
- `verified_clear_named_iv_stencil = false`
- `verified_clear_named_fi_depth_stencil = false`

Auto only repairs when the profile is verified **and** the operation flag is
set. Explicit On remains a documented force/experimental override for
unverified configurations and for iv/fi, never a silent default.

### Constant bug fixed during P0-B integration

P0-B found that `src/core/gl_types.h` defined `kGlStencil = 0x0B90`
(`GL_STENCIL_TEST`) instead of `GL_STENCIL` (`0x1802`). Integration corrected
`kGlStencil` to `0x1802`. The compatibility layer keeps explicit local clear
constants in `clear_policy.h` (`kClearBufferDepth = 0x1801`,
`kClearBufferStencil = 0x1802`, `kClearBufferDepthStencil = 0x84F9`) and uses
them for gating and `glClearBufferiv`; unit tests assert those constants
directly.

## 2. Runtime wrapper safety and semantics

`src/compatibility/framebuffer_clear.cpp` validates in this order and never
calls `glGetError` (pending application errors are never consumed):

1. Resolve the genuine entry point and fallback helpers through the current
   context's immutable `ContextDispatchTable` (P0-A). If no compatible context
   table exists, count `context_dispatch_unresolved_calls` and return without
   calling a stale or null pointer; if the per-context driver entry is missing,
   count `missing_real` and do nothing (fail closed).
2. Pure gate: disabled/safe/Off → pass-through; unsupported buffer → pass-through;
   invalid argument → pass-through; Auto profile/operation check; explicit On.
3. For a repair-eligible call, run the fallback only if all of these hold:
   - required fallback driver entry points resolved (`glIsFramebuffer`,
     `glGetIntegerv`, `glBindFramebuffer`, `glClearBufferfv`, and for iv/fi
     `glClearBufferiv`/`glClearBufferfi`, plus `glCheckNamedFramebufferStatus`);
     otherwise pass-through (`fallback_unavailable`) — fail-open to genuine
     driver;
   - `framebuffer != 0` (zero FBO selects the default framebuffer and passes
     through; no draw/read state is touched);
   - `glIsFramebuffer(framebuffer)` is true (invalid, generated-unbound and
     deleted names pass through and keep the driver's `GL_INVALID_OPERATION`);
   - target is not already the current `GL_DRAW_FRAMEBUFFER_BINDING` (already
     bound passes through; genuine path works and preserves exact semantics);
   - `glCheckNamedFramebufferStatus(target, GL_FRAMEBUFFER) ==
     GL_FRAMEBUFFER_COMPLETE` (incomplete FBOs pass through so the driver emits
     its own error; the status query is only issued after `glIsFramebuffer`
     confirmed a live object, so it adds no GL error).
4. Repair executes `glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target)` +
   `glClearBuffer*` (depth drawbuffer 0, depth/stencil/stencil enums from the
   local clear constants) + unconditional restore of the saved previous draw
   binding. The read binding, viewport, scissor, masks, draw buffers,
   attachments and current program are untouched.

No broad draw-binding state cache is introduced; `glGetIntegerv`/`glIsFramebuffer`/
`glCheckNamedFramebufferStatus` remain direct driver queries.

## 3. Clear counters

Counters are emitted in the existing `arcgl.stats.v1` snapshot (profiler
changes are additive).

| Counter | Meaning |
|---|---|
| `framebuffer_clear_calls` | Total calls entering any wrapped entry point (fv + iv + fi), including pass-through and missing-real cases. |
| `framebuffer_clear_wrapped` | Legacy key, retained with its previous meaning: actual fallback executions (bind + clear + restore). |
| `framebuffer_clear_repaired` | Explicit key for the same actual fallback executions as `framebuffer_clear_wrapped`. |
| `framebuffer_clear_passthrough` | Total calls not repaired = bypassed/passed to the genuine driver. |
| `framebuffer_clear_passthrough_disabled` | Wrapper entered while Off or safe_mode (normally dispatch returns genuine pointers, so this stays 0 in real runs). |
| `framebuffer_clear_passthrough_unsupported_buffer` | Color or invalid/unmatched buffer enum (never repaired). |
| `framebuffer_clear_passthrough_invalid_argument` | Non-zero drawbuffer for depth/stencil or null value for fv/iv. |
| `framebuffer_clear_passthrough_unverified_profile` | Auto on an unverified GPU/driver (or unknown hardware). |
| `framebuffer_clear_passthrough_unverified_operation` | Auto on verified profile but operation not verified (iv/fi today). |
| `framebuffer_clear_passthrough_zero_target` | Target framebuffer 0 (default framebuffer). |
| `framebuffer_clear_passthrough_invalid_target` | `glIsFramebuffer(target)` false (invalid, generated-unbound or deleted name). |
| `framebuffer_clear_passthrough_already_bound` | Target equals current draw framebuffer binding. |
| `framebuffer_clear_passthrough_incomplete_framebuffer` | Target is a live FBO whose named status is not complete. |
| `framebuffer_clear_passthrough_fallback_unavailable` | Fallback driver entry points unavailable. |
| `framebuffer_clear_passthrough_missing_real` | Genuine named-clear pointer was not registered. |

Invariants (asserted by the extended proxy self-test in both explicit-On and
Auto modes):

- `framebuffer_clear_calls == framebuffer_clear_repaired + framebuffer_clear_passthrough`
- `framebuffer_clear_wrapped == framebuffer_clear_repaired`
- `framebuffer_clear_passthrough == sum(all framebuffer_clear_passthrough_* categories)`

Off/safe mode bypasses at dispatch resolution (genuine pointers are returned),
so no wrapper call occurs and clear counters stay at zero; the `disabled`
reason exists for direct wrapper-entry completeness and policy tests.

## 4. Differential probe matrix (`benchmarks/probe_dsa_semantics.cpp`)

Command (GCC diagnostic build, hidden native WGL window, no back-buffer
`glReadPixels`, readback only via `glGetTextureImage`/`glGetTexImage` on
probe-created textures):

```powershell
.\build\diag\arcgl_probe_dsa_semantics.exe --output reports/local/dsa_semantics_initial.json
```

Raw JSON is local (`reports/local/dsa_semantics_initial.json`, git-ignored).
The probe supports `--major/--minor` and `--output`; it exits 0 for a completed
diagnostic run (divergent cases are evidence, not probe failure), 77 on software
GL, 4 if setup errors occurred. The single B580 run executed:

- **Renderer:** `Intel(R) Arc(TM) B580 Graphics`, `4.6.0 - Build 32.0.101.8991`, GL 4.6 core.
- **Summary:** 121 cases: **79 conformant PASS, 42 DIVERGENT (driver non-conformance), 0 skipped, 0 setup errors**, complete=true.
- Limits: `GL_MAX_SAMPLES=16`, `GL_MAX_DRAW_BUFFERS=8`, `GL_MAX_COLOR_ATTACHMENTS=8`.
- Unsupported-case handling exists and was not needed on this driver (all D24/D32F/D24S8/RGBA8 and 4x multisample targets were supported); skipped reasons are emitted if target creation/multisample resolve is unavailable.

### 4.1 Results by category

| Category | PASS | DIVERGENT | Notes |
|---|---:|---:|---|
| `depth_fv_matrix` (fv `GL_DEPTH`) | 18 | 36 | D24, D32F, D24S8 × DSA immutable, classic mutable × 64×64, 1024×1024, 1920×1080 × {unbound default FBO, unbound other FBO, already bound}. **All 36 unbound cases silently no-op** (`GL_NO_ERROR`, bindings preserved, all samples stay 0.25); all 18 bound cases write 1.0 and match reference. |
| `depth_iv_matrix` (iv `GL_STENCIL`) | 18 | 0 | Same 3 formats/sizes/styles × 3 bindings on D24S8; writes 5 to all stencil samples, matches bound reference; not affected on this driver. |
| `depth_fi_matrix` (fi `GL_DEPTH_STENCIL`) | 18 | 0 | Same matrix on D24S8; writes depth 1.0 and stencil 7, matches bound reference; not affected on this driver. |
| `color_fv_matrix` (fv `GL_COLOR`, RGBA8) | 4 | 0 | DSA unbound default/other/bound + classic unbound other; matches bound reference pixel-for-pixel (1.0, 0.5, 0.0, 1.0). |
| `multisample` (4x D24 renderbuffer) | 0 | 2 | DSA-renderbuffer and classic-renderbuffer multisample FBOs resolved via FBO blit to a D24 texture: unbound named fv depth is a silent no-op (full samples 0.25); bound reference writes 1.0. |
| `behavior_scissor` | 0 | 1 | Named unbound fv depth with scissor 16,12,40×30 cleared 0 inside / left all 4096 at 0.25; reference cleared exactly 1200 inside, 2896 outside. Scissor state/box preserved. Divergence is the same silent no-op (cannot observe scissor honoring on a dropped clear). |
| `behavior_depth_mask` | 1 | 0 | `GL_DEPTH_WRITEMASK=false`: all samples remain 0.25, no error, mask state unchanged. **Observational limit:** a dropped no-op is indistinguishable from a correctly masked clear; compare unmasked matrix cases. |
| `behavior_value_clamp` | 0 | 2 | Clear values 2.0 and -1.0 on unbound DSA D24: named call left all samples at prefill (silent no-op); bound reference clamped to 1.0 / 0.0. |
| `behavior_error_preservation` | 1 | 1 | (a) Valid unbound clear preceded by a pending `GL_INVALID_ENUM`: driver returned only the pre-existing `1280` (single GL error flag; pending error preserved) but still silently dropped the depth clear → DIVERGENT because content unchanged. (b) Invalid drawbuffer=1 preceded by `GL_INVALID_ENUM`: returned `[1280]` (new `GL_INVALID_VALUE` not recorded while flag set, per single-error-flag semantics), content and bindings unchanged → PASS. |
| `invalid_arguments` | 9 | 0 | fv depth drawbuffer=1 → 1281; fv `GL_STENCIL`/bogus → 1280; iv stencil drawbuffer=1 → 1281; iv `GL_DEPTH`/bogus → 1280; fi drawbuffer=1 → 1281; fi `GL_COLOR`/`GL_DEPTH` → 1280. Named matches bound reference and leaves content/bindings unchanged. |
| `invalid_target` | 3 | 0 | Arbitrary nonexistent name, generated-but-never-bound name, deleted FBO name all → `GL_INVALID_OPERATION` (1282), bindings unchanged; deleted FBO's texture stays at 0.25. |
| `incomplete_fbo` | 2 | 0 | Missing attachment (status 36055): both named and bound reference returned no error (differential match; driver-internal inconsistency with storage-less attachment is recorded honestly). Storage-less depth attachment (status 36054): both returned 1286. Bindings preserved. |
| `depthless_fbo` | 1 | 0 | Complete RGBA8 FBO clearing `GL_DEPTH`: both named and bound reference return no error (no-op). |
| `zero_fbo` | 4 | 0 | Valid named fv depth on FBO 0: no error, bindings preserved, **content not read back by design** (default-framebuffer `glReadPixels` prohibited on driver 8991). drawbuffer=1 → 1281; fv `GL_STENCIL` → 1280; fi `GL_COLOR` → 1280; all match bound reference. |

### 4.2 Reconciling the old minimal probe vs the broader matrix

- `benchmarks/probe_dsa_clear.cpp` (EXP-0001) reported classic mutable objects
  as unaffected. Its classic branch leaves the newly created FBO bound to
  `GL_DRAW_FRAMEBUFFER` and then captures `prevDraw` as that same FBO, so its
  "named clear while unbound" case actually runs **while the target is bound**.
  That is why classic appeared to pass in the minimal probe.
- EXP-0004's microbenchmark correctly unbound classic targets and saw all 24
  `named_unbound_*` variants fail. The new matrix independently confirms:
  **classic mutable unbound depth clears fail exactly like DSA immutable ones**
  across D24/D32F/D24S8, all three sizes, and both default/other draw FBOs;
  bound clears pass for both. The workaround is therefore not limited to
  DSA-created objects.
- The defect is also not limited to single-sample DSA textures: multisample
  depth renderbuffers (DSA and classic) show the same unbound silent no-op.
- iv stencil, fi depth-stencil and fv color named clears are **not affected**
  on B580/8991 in this matrix. Auto therefore leaves iv/fi/color untouched;
  enabling their repair would add state changes and overhead without a proven
  defect.

## 5. Wrapper verification (GCC diagnostic build, B580 / 8991)

- `arcgl_unit_tests`: PASS (including Auto verified/unverified, iv/fi Auto
  pass-through, explicit-On override, safe-mode override, invalid arguments and
  clear buffer constants).
- `arcgl_proxy_selftest` (explicit On):
  `ARCGL_FRAMEBUFFER_CLEAR_WORKAROUND=on`: PASS — existing 20 checks plus
  zero FBO, invalid name, deleted FBO, incomplete FBO differential pass-through,
  invalid buffer/drawbuffer pass-through, explicit-On iv/fi repair, and counter
  invariant/category checks.
- `arcgl_proxy_selftest --auto-scope` (Auto on verified profile): PASS —
  fv depth repaired, iv/fi pass through with `unverified_operation`, zero/
  invalid/incomplete/argument/color categories counted, invariants enforced.
- `arcgl_proxy_selftest --safe-mode`: PASS — genuine pointer returned for fv,
  iv and fi.
- `arcgl_probe_dsa_semantics` (native driver, no proxy): exit 0, raw JSON saved
  locally as described above.

## 6. Risks, limitations and rollback

- **Risks:** the wrapper still calls driver queries on repair-eligible depth
  calls (`glIsFramebuffer`, `glGetIntegerv`, `glCheckNamedFramebufferStatus`),
  adding modest CPU cost; explicit On on unverified configurations forces
  repair for fv/iv/fi and can change behavior on drivers with different
  semantics (documented experimental override). Incomplete-FBO handling relies
  on `glCheckNamedFramebufferStatus`; if that entry point is missing, the
  fallback fails open to the genuine driver and counts
  `fallback_unavailable`.
- **Limitations:** probe run covers a single GL 4.6 core context on B580/8991
  (EXP-0001 already established the same fv depth defect in GL 3.3 core);
  default-framebuffer content is not verifiable without unsafe
  `glReadPixels`; depth-mask behavior is observationally weak while the driver
  drops the clear; no other Intel driver or GPU model was tested; no Minecraft
  launch or performance claim is part of P0-B.
- **Rollback:** set `safe_mode=1` (dispatch returns genuine pointers, no
  wrapper runs) or `framebuffer_clear_workaround=off` in `arcgl.cfg`, then
  restart. Auto stays off on any profile except the verified B580 +
  32.0.101.8991 fv-depth flag.
