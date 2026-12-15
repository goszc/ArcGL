# Compatibility Matrix

Only configurations actually executed are marked PASS/FAIL. Empty cells are not
validated yet; do not infer support from metadata.

| Component | Version | Environment | Status | Evidence |
|---|---|---|---|---|
| Intel Arc B580 / driver 32.0.101.8991 | IRQL user-mode WGL | Windows 11 build 26300 | Native GL available | `reports/system_inventory.json`, `arcgl_probe` |
| GL 3.3 core + DSA immutable FBO depth clear, unbound | driver 32.0.101.8991 | hidden WGL window | **FAIL (confirmed no-op)** | EXP-0001 |
| GL 3.3/4.6 core classic FBO depth clear | driver 32.0.101.8991 | hidden WGL window | PASS | EXP-0001 |
| GL 3.3/4.6 core DSA clear when FBO bound | driver 32.0.101.8991 | hidden WGL window | PASS | EXP-0001 |
| ArcGL depth-clear fallback | driver 32.0.101.8991 | native proxy self-test | pending | `tests/` |
| Minecraft 26.2 + Fabric 0.19.5 + Sodium 0.9.1 + Voxy 0.2.19-beta | driver 32.0.101.8991 | isolated Prism lab | pending | in-game A/B |
| Minecraft 26.2 + Iris 1.11.2 shader pack | driver 32.0.101.8991 | isolated Prism lab | pending | in-game A/B |
| Fabulously Optimized 16.0.0-alpha.2 (MC 26.4) | driver 32.0.101.8991 | isolated copy only | not targeted yet | metadata only |

## Known incompatibilities / constraints

- Software renderers (GDI Generic, WARP, llvmpipe, SwiftShader) are unsupported
  and rejected by test scripts.
- Voxy 0.2.19-beta is not redistributed and remains user-supplied.
- MSVC and Windows SDK are required for release artifacts; CI builds are
  pending toolchain availability. Local diagnostics with MinGW are clearly
  labeled and not release-validated.
