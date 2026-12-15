# Next Steps

1. **P0 — Native ArcGL layer**
   - Build `arcgl_gl.dll` (LWJGL provider) with secure system32 loader, `wglGetProcAddress`
     wrapper, WGL core exports, config and hardware profile.
   - Implement depth-clear workaround with restoration and no error consumption.
   - Unit tests + hardware proxy self-test (bindings, read/draw preservation, scissor,
     depth mask, GL errors, pass-through safe mode).
2. **P0 — Isolated Prism lab and in-game validation**
   - Clone Prism data into `prism-data/` (never modify original instances).
   - Create deterministic lab profile for Everything Voxy (MC 26.2); launch offline.
   - Capture before/after screenshots at identical camera positions with Voxy distant terrain.
3. **P1 — Native microbenchmarks**
   - Complete delayed timer-query microbenchmarks for indirect draws, clears, state,
     buffers, fences, compute, shader compile/link and texture upload.
   - Determine whether `glMultiDrawElementsIndirectCountARB` bottleneck persists on 8991;
     only keep a workaround if semantics-equivalent and measurable.
4. **P1 — Baselines**
   - PresentMon capture for vanilla/Sodium/Sodium+Voxy, LOD distances, heavy terrain,
     camera movement, shaders where compatible; 5 clean runs; raw JSON/CSV local.
5. **P2 — Automation, CI, dashboard, release**
   - GitHub Actions Windows x64 build/test after MSVC toolchain is available.
   - Local HTML dashboard and sanitized technical report.
   - Draft v0.0.1 release with binaries, SHA-256, notices, rollback.
6. **Approval needed**
   - Install Visual Studio 2022 Build Tools (C++ workload) + Windows 11 SDK
     (requires administrator elevation). Until then, builds are GCC diagnostic only.
