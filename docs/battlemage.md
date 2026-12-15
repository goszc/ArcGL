# Intel Arc Battlemage (B580) Notes

## Local test platform

- GPU: Intel Arc B580 Graphics, PCI `VEN_8086&DEV_E20B`, subsystem `8069:6688`,
  12 GB VRAM (`HardwareInformation.qwMemorySize = 12884901888`).
- Driver: `32.0.101.8991`, WHQL date 2026-08-23, provider Intel Corporation.
- OpenGL ICD discovered and loaded by the official runtime:
  `...\iigd_dch_d.inf_amd64_59943e79877d96f1\igxe2hpgicd64.dll`.
- Native probe GL versions: `4.6.0 - Build 32.0.101.8991` (4.6 core request) and
  `3.3.0 - Build 32.0.101.8991` (3.3 core request, matching Minecraft logs).
- ReBAR and PCIe link state were not reliably exposed by standard Win32 WMI or
  display-class registry properties on this system; they are recorded as
  unknown (no fabricated values). CPU virtualization firmware is enabled.
- Graphics software installed: Intel Graphics Software / PresentMon service.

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
  silent no-op (EXP-0001). Classic mutable objects work.
- Minecraft logs show a GL 3.3.0 context despite the 4.6-capable ICD; the defect
  reproduces in both 3.3 and 4.6 core contexts, so it is not a context-version
  limitation.
- Voxy startup logs show one `GL_INVALID_OPERATION` debug message at startup;
  not yet attributed. Investigate without consuming application errors.

## Driver update policy

Updating the Intel driver requires owner approval. ArcGL never installs or
modifies drivers. After any approved update, rerun the DSA probe and Voxy A/B,
then retire workaround allowlist entries for drivers where the defect is fixed.
