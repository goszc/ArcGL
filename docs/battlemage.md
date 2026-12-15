# Intel Arc Battlemage (B580) Notes

_Last verified: 2026-12-15 UTC._

## Local test platform

- GPU: Intel Arc B580 Graphics, PCI `VEN_8086&DEV_E20B`, subsystem `8069:6688`,
  12 GB VRAM (`HardwareInformation.qwMemorySize = 12884901888`), discrete.
- Driver: `32.0.101.8991`, WHQL date 2026-08-23, provider Intel Corporation
  (Intel download page lists this release on 8/25/2026, Download ID 927121).
- OS/CPU/RAM: Windows 11 Pro, build 26300 (`10.0.26300`, x64); AMD Ryzen 7
  5700X (8C/16T); 16 GB DDR4-3200.
- OpenGL ICD discovered and loaded by the official runtime:
  `...\iigd_dch_d.inf_amd64_59943e79877d96f1\igxe2hpgicd64.dll`.
- Native probe GL versions: `4.6.0 - Build 32.0.101.8991` (4.6 core request)
  and `3.3.0 - Build 32.0.101.8991` (3.3 core request, matching Minecraft
  logs). In-game Minecraft 26.2 runs GL `3.3.0 - Build 32.0.101.8991` with
  245 reported extensions, `GL_KHR_debug` present.
- Device-info extensions reported in-game (from the Minecraft/LWJGL device,
  partial list): `GL_ARB_multi_draw_indirect`, `GL_ARB_buffer_storage`,
  `GL_ARB_shader_draw_parameters`, `GL_ARB_base_instance`, `GL_KHR_debug`,
  `GL_ARB_draw_indirect`, `GL_ARB_clip_control`,
  `GL_ARB_vertex_attrib_binding`, `GL_ARB_direct_state_access`,
  `GL_EXT_texture_filter_anisotropic`. `GL_ARB_direct_state_access` is thus
  exposed even in the game's GL 3.3.0 context; Voxy uses it through LWJGL.
- ReBAR and PCIe link state were not reliably exposed by standard Win32 WMI or
  display-class registry properties on this system; they are recorded as
  unknown (no fabricated values). CPU virtualization firmware is enabled.
- Graphics software installed: Intel Graphics Software / PresentMon service.

## Current driver vs newer Intel releases

- Installed and locally tested: **32.0.101.8991**. All local B580 claims in
  this repo refer to this driver unless explicitly marked otherwise.
- Intel download page (checked 2026-12-15,
  https://www.intel.com/content/www/us/en/download/785597/intel-arc-graphics-windows.html)
  lists newer releases: 32.0.101.8992 (9/2/2026), 32.0.101.8993 (9/2/2026),
  32.0.101.9030 (9/18/2026), 32.0.101.9033 WHQL (9/29/2026), 32.0.101.9034
  (10/2/2026), 32.0.101.9175 WHQL (11/4/2026), and latest **32.0.101.9261
  WHQL Certified (December 11, 2026; release notes dated 2026-12-10;
  `gfx_win_101.9261.exe`, 859.5 MB)**.
- Release notes for 32.0.101.9175 and 32.0.101.9261 were scanned: neither
  mentions Voxy, Minecraft, DSA, `glClearNamedFramebuffer*`, or a general
  OpenGL named-clear fix. The only OpenGL item in 9261 is "Stalzone (OpenGL)
  may experience an application crash after the tutorial" moved to Fixed
  Issues; 9175 listed it as a known issue. 9261's other fixes/highlights are
  Game On (Path of Exile 2, Silver Palace on DX12), WoW DX12 shadows, and
  Intel Graphics Software items.
- Consequence: whether 32.0.101.9033 / 9175 / 9261 still contain the DSA
  depth-clear no-op is **unknown**; it has not been tested locally and is not
  documented in the reviewed notes. Do not claim a fix or a regression on
  those drivers without running the probe matrix on hardware.
- 32.0.101.9175 certification wording differs between Intel's own version table
  ("WHQL Certified") and some third-party mirrors/release-note filename
  ("Non-WHQL"); record the exact Intel download ID when a driver is ever
  installed. This is a bookkeeping nuance only, not a tested fact here.

## Hardware profile gating

`profiles/intel/battlemage/b580-32.0.101.8991.json` records verified facts and
per-feature gates. ArcGL's profile logic matches vendor, renderer, Windows and
driver build before enabling a verified workaround. Independent flags:

| Flag | Default | Meaning |
|---|---|---|
| `safe_mode` | off | If on, bypass every wrapper and return real pointers |
| `profiling` | off | Buffered counters/snapshot; no per-call I/O |
| `state_cache` | off | Conservative state features, only after tests |
| `framebuffer_clear_workaround` | auto (off unless verified profile matches) | DSA depth/stencil clear fallback |
| `indirect_draw_workaround` | off | Only if semantics-safe and measured beneficial |
| `shader_cache` | off | Program-binary cache research |
| `experimental` | off | Opt-in experiments; never on by default |

No performance optimization is enabled solely because the GPU is a B580. Each
flag requires its own hardware/correctness evidence and can be disabled
independently in `arcgl.cfg` or via `ARCGL_*` environment overrides.

## Observations specific to 32.0.101.8991

- DSA-created immutable depth target + `glClearNamedFramebufferfv` unbound =
  silent no-op (EXP-0001; details in `docs/driver-bugs.md`). Classic mutable
  objects work. Deterministic across GL 3.3/4.6 core and 64x64 / 1920x991
  targets.
- Minecraft logs show a GL 3.3.0 context despite the 4.6-capable ICD; the
  defect reproduces in both 3.3 and 4.6 core contexts, so it is not a
  context-version limitation.
- Voxy's `Capabilities` probe (`INT64_t` field) test-compiles a compute shader
  requiring `GL_ARB_gpu_shader_int64`. In local KHR_debug captures this produces
  one `SHADER_ID_COMPILE` device message (`'GL_ARB_gpu_shader_int64' is not
  supported ...`) and Voxy records `INT64_t=false`. This is Voxy's soft feature
  probe failing as designed (bytecode verified: compile failure sets the flag
  false), not the `DepthFramebuffer` defect. Earlier notes mentioning an
  unattributed `GL_INVALID_OPERATION` at startup are historical; the current
  KHR_debug capture attributes the visible compile message to this probe.
- Voxy capabilities observed in the game's GL 3.3.0 context (local diagnostics
  capture, pure diagnostics): `isIntel=true`, `indirectParameters=true`,
  `compute=true`, `subgroup=true`, `INT64_t=false`, `meshShaders=false`,
  `sparseBuffer=false`, `canQueryGpuMemory=false` (`totalDedicatedMemory=-1`,
  `totalDynamicMemory=-1`), `ssboMaxSize=1073741824` (1 GiB),
  `ssboBindingAlignment=4`. `RenderProperties` in No-Iris mode:
  `isZero2One=true`, `isReverseZ=true`, `useBlockAtlasUVs=false`.
- No local evidence yet of a general non-DSA clear failure or of the #333 /
  IGCIT #1350 indirect-count slowdown magnitude on 8991; native timer-query
  matrix and clean Minecraft baselines are still pending.

## Driver update policy

Updating the Intel driver requires owner approval. ArcGL never installs or
modifies drivers. After any approved update:

1. Re-run `arcgl_probe_dsa_clear.exe` for `4 6 1`, `4 6 0`, `3 3 1`, `3 3 0`
   and record vendor/renderer/version in the JSON.
2. Run controlled Voxy visual A/B (identical camera, depth-bounds readback
   before/after) and direct GL error/crash checks.
3. Re-run the native indirect-draw timer benchmark for #333.
4. Retire workaround allowlist entries only for driver builds where the defect
   is verified fixed; keep older drivers gated.

Upstream draft package: `reports/upstream-intel-issue-draft.md` (DRAFT; not
submitted; owner approval required before posting).
