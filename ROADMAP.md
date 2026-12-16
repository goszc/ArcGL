# ArcGL Roadmap

- [ ] **v0.0.1 — Discovery, research, baseline and reproductions**
  - [x] System inventory and private repository bootstrap
  - [x] Research public Voxy/IGCIT/LWJGL/Khronos sources
  - [x] Native WGL reproduction of the DSA named depth-clear bug on B580 / 32.0.101.8991
  - [ ] Isolated Prism lab instance and unattended launch
  - [ ] Baseline FPS/frametime evidence for vanilla, Sodium, Sodium+Voxy (multiple LOD distances, shaders compatible)
  - [ ] Native microbenchmark matrix (clears, indirect draws, state, buffers, fences, compute, uploads)
  - [ ] Draft v0.0.1 release with sanitized report and binaries
- [ ] **v0.1.0 — Forwarding and context tracking**
  - [x] LWJGL `org.lwjgl.opengl.libname` loading path selected by evidence
  - [x] Genuine system `opengl32.dll` loader by trusted absolute path
  - [ ] Context create/make-current/delete tracking and tests
  - [x] `wglGetProcAddress` wrapper with sentinel-pointer handling and fallback
  - [ ] API forwarding/error differential tests
- [ ] **v0.2.0 — Verified Battlemage compatibility**
  - [x] Framebuffer depth-clear workaround implemented with binding restoration
  - [ ] Workaround semantics tests: masks, scissor, read/draw bindings, errors, scissor/attachments
  - [ ] In-game Voxy terrain validation and visual comparison
- [ ] **v0.3.0 — Validated performance**
  - [ ] Indirect draw workaround decision based on B580 measurements
  - [ ] Optional buffered profiler; disabled overhead measured
  - [ ] State/buffer/shader/synchronization experiments, only proven wins kept
- [ ] **v0.4.0 — Automation and dashboard**
  - [ ] Unattended Prism launch, deterministic camera path, screenshots, crash recovery
  - [ ] PresentMon/hardware telemetry runner and local HTML dashboard
- [ ] **v1.0.0 — Stable**
  - [ ] Five+ clean runs per comparison, predeclared acceptance thresholds, stability soak
  - [ ] Verified compatibility matrix and rollback rehearsal
  - [ ] Draft release approved for publication

## Visibility validation

Gate subgroup election on deterministic terrain and transparency checks, frame tails and movement stability.

[Measurement details](reports/raster-validation-2026-12-16.md).
