# ArcGL Diagnostics — Minecraft Fabric mod

`ArcGL Diagnostics` (`arcgl-diagnostics`, mod version `0.1.0`) is an
independently authored, client-only Fabric mod for Minecraft 26.2. It turns the
running single-player client into an observable, programmatically controlled
target for ArcGL benchmarks and visual validation (Stage C of the ArcGL
playbook): a loopback HTTP server with per-session bearer authentication,
structured telemetry, direct game-API control (no simulated input, no
screenshots for FPS), deterministic benchmark scenarios, read-only Voxy
inspection, hidden-window ("headless") GLFW operation for routine automation,
main render-target capture through the Blaze3D/OpenGL backend for visual
evidence, a driver-safety-gated Voxy depth-bounds endpoint and vanilla
screenshots.

Routine automated testing follows the project's headless-first policy in
`AGENTS.md`: no visible Minecraft windows, no simulated mouse/keyboard, no
manual menu navigation and no dependency on foreground focus; all rendering
must stay on the actual Intel Arc B580 OpenGL context. The hidden-window mode
below exists for that purpose. Whether all mandatory headless validation gates
have passed on the local B580 is tracked in `PROJECT_STATE.md`; this document
describes how the mod is implemented and how to operate it.

The HTTP wire contract is documented in [http-api.md](http-api.md); the
command-line client is `tools/arcgl_diag.py`. Benchmarking policy (runs,
statistics, raw-data retention) is in [benchmarking.md](benchmarking.md).

## 1. Architecture

```mermaid
flowchart LR
    subgraph JVM["Minecraft 26.2 client JVM (ArcGL Lab)"]
        MC["Minecraft.renderFrame(Z)V"] -->|"@Inject HEAD/RETURN<br/>MinecraftFrameMixin"| FT[FrameTelemetry]
        FT --> BM[BenchmarkManager]
        FT --> RT[DiagnosticsRuntime]
        GC[GameControl] -->|"client thread:<br/>camera, world, screenshot, quit"| MC
        GI[GlIntrospection] --> RT
        VI[VoxyInspector] -->|"read-only reflection"| VX["Voxy 0.2.19-beta<br/>(all-rights-reserved)"]
        FC[FramebufferCapture] -->|"Screenshot.takeScreenshot(mainRenderTarget)<br/>Blaze3D/OpenGL texture copy"| MC
        WM["WindowHeadlessMixin<br/>MinecraftWindowMixin"] -->|"-Darcgl.headless=true:<br/>hidden GLFW window"| MC
        RT --> EL[ErrorLog]
        RT --> HS[DiagnosticsHttpServer<br/>127.0.0.1 + bearer token]
        HS --> GC
        HS --> BM
        HS --> VI
        HS --> GI
        HS --> FC
    end
    HS <-->|"HTTP/1.1 JSON on loopback"| CLI["tools/arcgl_diag.py<br/>orchestrator / runner"]
    CLI -->|"reads port + token"| SF["&lt;gameDir&gt;/arcgl-diagnostics-session.json"]
    HS -.->|"writes / deletes"| SF
    CLI -->|"copies screenshots/ and arcgl-captures/ files"| PNG["PNG screenshots, framebuffer and depth captures"]
```

### Threading model

- **Render thread / client thread:** `Minecraft.renderFrame(Z)V` is hooked at
  HEAD and RETURN by `mixin/MinecraftFrameMixin` (`defaultRequire: 1`, so an
  incompatible Minecraft version fails loudly at mixin apply time rather than
  silently disabling telemetry). `FrameTelemetry.onFrameBegin/onFrameEnd`
  record frame periods, render-thread duration, start/collect GPU timer queries
  with originating frame/benchmark/scenario/phase/context attribution and feed
  `BenchmarkManager`. Optional per-pass profiling (`-Darcgl.passes.mode=pass-timing`
  or `pass-timing+counters`) adds version-gated Voxy 0.2.19-beta Mixins in the
  separate client config `arcgl_voxy_passes.mixins.json` that issue asynchronous
  `GL_TIMESTAMP` markers (`PassTelemetry`) on sampled frames; see
  [pass-telemetry.md](pass-telemetry.md). `GET /passes` is served off the render
  thread, and `GET /jobs/{id}/passes` returns the per-job summary attached as
  `result.passes`; raw JSONL/CSV is written once by the finalization worker
  under `<gameDir>/arcgl-passes/` (never per frame).
- **HTTP workers:** one virtual thread per connection
  (`Executors.newVirtualThreadPerTaskExecutor`), 5 s socket timeout, one
  request per connection. Read-only endpoints (`/status`, `/hardware`,
  `/metrics`, `/rendering`, `/voxy`, `/errors`) and mutating endpoints submit a
  task to the Minecraft client thread through `mc.submit(...)` and wait at most
  4–5 s (`DiagnosticsRuntime.callOnClientThread`); `IllegalArgumentException`
  maps to 400, `IllegalStateException`/timeouts to 409.
- **`/screenshot`** submits `Screenshot.grab(mc, false)` via `mc.execute` and
  then polls the `screenshots/` directory off-thread for up to 5 s; it never
  blocks the render thread while waiting for the PNG.
- **`/framebuffer/capture`** (debug-only) submits a task to the client thread
  that takes `mc.gameRenderer.mainRenderTarget()` and calls the vanilla
  `Screenshot.takeScreenshot(target, 1, callback)`, which copies the render
  target color texture through the OpenGL backend/`CommandEncoder` into an
  image; the callback writes `<name>.png.tmp` then atomically moves it to
  `<gameDir>/arcgl-captures/<name>.png`. The HTTP worker waits up to 8 s for
  the file and then decodes the PNG off-thread for statistics and SHA-256. It
  captures the rendered main target without a visible window and **without
  reading the hidden window's default WGL back buffer with `glReadPixels`** —
  `FramebufferCapture.java` records that an earlier direct back-buffer
  readback experiment crashed `igxe2hpgicd64.dll+0x60058`. The copy and
  PNG work perturb timing, so this stays out of clean benchmarks.
- **`GET /voxy/depth`** (driver-safety stub) is routed on the client thread
  (8 s wait) and currently returns `{available: false, reason: "disabled for
  driver safety: glGetTexImage on Voxy depth target and back-buffer
  glReadPixels crashed igxe2hpgicd64.dll+0x60058 on driver 32.0.101.8991
  during headless validation"}` without touching Voxy or OpenGL. The earlier
  synchronous `glGetTexImage` implementation is retained only as an unused,
  disabled method (`depthReadbackUnsafeDisabled`).
- **Headless window mixins:** with `-Darcgl.headless=true`, `WindowHeadlessMixin`
  modifies the `createGlfwWindow` arguments via `@ModifyVariable` (width and
  height forced to `arcgl.headless.width`/`height`, default 1280 × 720, and
  monitor forced to 0) so it does not conflict with Sodium's existing
  `@Redirect` of `glfwCreateWindow`; before creation it sets
  `GLFW_VISIBLE=FALSE`, `GLFW_FOCUSED=FALSE` and `GLFW_FOCUS_ON_SHOW=FALSE`
  and logs `ArcGL headless: forcing hidden window WxH, monitor 0`. It also
  suppresses `glfwSetWindowMonitor` (fullscreen/monitor switches) in
  `Window.setMode`. `MinecraftWindowMixin` suppresses `GLFW.glfwShowWindow`
  during `Minecraft.<init>`. Rendering, Voxy, frame hooks and telemetry
  continue on the real hardware-accelerated context; no dedicated-server or
  software path is involved.
- **`/benchmark/stop` and natural end:** the state flip to `finalizing` and
  sample copy happen synchronously; statistics and the Voxy snapshot are
  computed on a `CompletableFuture` worker, then the job becomes `completed`
  or `stopped` (or `failed` on exception).
- **Benchmark motion** (`rotation_360`, `high_speed_flight`,
  `terrain_streaming`, `rapid_lod_changes`) is applied at frame begin through
  direct pose mutation (`GameControl.snapPose`), never via input events.
- **`/game/quit`** sends its response first, then a daemon thread waits 250 ms
  and calls `mc.stop()` on the client thread; `CLIENT_STOPPING` stops the HTTP
  server and deletes the session file.

## 2. File layout

`integrations/minecraft/arcgl-diagnostics/`:

| Path | Role |
|---|---|
| `build.gradle`, `settings.gradle`, `gradle.properties` | Fabric Loom 1.19 build for Minecraft 26.2, Fabric Loader 0.19.5, Fabric API 0.161.0+26.2, Java 25, `mod_version=0.1.0`, `archives_base_name=arcgl-diagnostics`. |
| `LICENSE` | MIT (mod code only; Voxy is not part of this project). |
| `src/main/resources/fabric.mod.json` | Client-only mod metadata: id `arcgl-diagnostics`, entrypoint `dev.arcgl.diagnostics.ArcGlDiagnostics`, client mixin config `arcgl_diagnostics.mixins.json`, depends `fabricloader >=0.19.5`, `minecraft ~26.2`, `java >=25`, `fabric-api *`. |
| `src/main/resources/arcgl_diagnostics.mixins.json` | Client mixin list: `MinecraftFrameMixin`, `MinecraftWindowMixin`, `WindowHeadlessMixin`; `compatibilityLevel: JAVA_25`, `defaultRequire: 1`. |
| `src/main/resources/arcgl_voxy_passes.mixins.json` | Separate optional client mixin config (`required: false`) for Voxy pass hooks with plugin `VoxyPassMixinPlugin`; strict version/descriptor gating, fail-closed skip when Voxy is absent/other/missing methods. |
| `.../PassCatalog.java` | Pure static catalog of 17 Voxy pass definitions, Mixin hook target descriptors, lanes/categories and explicit coverage gaps. |
| `.../PassTelemetry.java` | Render-thread `GL_TIMESTAMP` pass marker recording, bounded 512-query per-context pool, 16-capture FIFO, 48 markers/frame cap, context/shutdown cleanup, live ring and `/passes` status. |
| `.../FrameTag.java` | Originating frame attribution tag (benchmark/scenario/phase/phase id). |
| `.../PassBuffer.java`, `PassCountersBuffer.java`, `VoxyCounters.java` | Bounded pass row/counter buffers and CPU-side Voxy counter snapshots (counters mode, no GPU readback). |
| `.../VoxyHookGate.java`, `PassSummarizer.java`, `PassRawExport.java` | Runtime hook-applied verification, inclusive/exclusive/residual summary computation, end-of-run JSONL/CSV export (relative artifact names only). |
| `.../mixin/VoxyPassMixinPlugin.java`, `.../mixin/*PassMixin.java` | Version-gated Voxy 0.2.19-beta hook Mixins (11 classes, 16 methods) covering viewport/bounds/depth, pipeline, opaque/translucent/temporal terrain, Hi-Z, node update/cleaner, traversal, draw-call generation, post and finish blit. |
| `src/main/java/dev/arcgl/diagnostics/ArcGlDiagnostics.java` | `ClientModInitializer`: creates `DiagnosticsRuntime`, starts it, registers `END_CLIENT_TICK` (debug-message polling) and `CLIENT_STOPPING` (shutdown). |
| `.../DiagnosticsRuntime.java` | Session identity/token/port, session file write/delete, HTTP server ownership, telemetry assembly (`/status`, `/hardware`, `/metrics`, `/rendering`, `/errors`), response envelope decoration, client-thread dispatch. |
| `.../DiagnosticsHttpServer.java` | Loopback socket server, bounded request parser, bearer-token check, routing, status/error mapping, JSON serialization. |
| `.../BenchmarkManager.java` | Deterministic benchmark jobs/state machine, scenario motion, frame/GPU sample capture, asynchronous statistics finalization. |
| `.../FrameTelemetry.java` | Frame-period and render-CPU ring buffers, asynchronous `GL_TIME_ELAPSED` query pool, render/client-tick activity timestamps. |
| `.../StatsUtil.java` | Null-safe statistics: mean, linear-interpolated percentiles, 1%/0.1% low FPS, GPU summary. |
| `.../GameControl.java` | Direct game-API control: camera snapshot/apply + server teleport, world state via server commands, single-player world load, vanilla screenshot, graceful quit. |
| `.../GlIntrospection.java` | OpenGL strings/extensions/capability booleans, Mojang `GpuDevice`/`DeviceInfo` and JVM runtime info; polls device debug messages without replacing application callbacks. |
| `.../VoxyInspector.java` | Read-only reflection into installed Voxy 0.2.19-beta; optional LOD distance setter; explicit `unavailable` map. |
| `.../ReflectUtil.java` | Small reflection helper (class loading without initialization, declared field/method lookup up the hierarchy). |
| `.../ErrorLog.java` | Bounded in-memory ring (256 entries) of mod errors and GL debug messages; newest-first JSON. |
| `.../FramebufferCapture.java` | Debug-only capture of Minecraft's main Blaze3D `RenderTarget` via `Screenshot.takeScreenshot(target, 1, callback)` / OpenGL `CommandEncoder.copyTextureToBuffer` to `<gameDir>/arcgl-captures/<name>.png`; PNG decode stats, non-black check and SHA-256 of the PNG file bytes; `include_depth` currently returns `depth.captured=false` with a note (no default-depth PNG in this slice). |
| `.../mixin/MinecraftFrameMixin.java` | HEAD/RETURN injections into `Minecraft.renderFrame(Z)V`. |
| `.../mixin/WindowHeadlessMixin.java` | In headless mode modifies `Window.createGlfwWindow` width/height/monitor arguments (`@ModifyVariable`), sets hidden/unfocused GLFW hints, logs `ArcGL headless: forcing hidden window ...`, and suppresses `glfwSetWindowMonitor`. |
| `.../mixin/MinecraftWindowMixin.java` | In headless mode suppresses `GLFW.glfwShowWindow` in `Minecraft.<init>`. |

Tools and docs: `tools/arcgl_diag.py` (CLI), `tools/analyze_passes.py`
(stdlib raw pass analyzer, schema `arcgl.pass.analysis.v1`), `docs/http-api.md`
(contract), `docs/pass-telemetry.md` (pass modes/hooks/gaps/overhead plan),
this file. Local test helpers under git-ignored `reports/local/`:
`mock_diag_server.py` (loopback contract mock) and `test_arcgl_diag.py`
(end-to-end CLI tests; no processes left running). Synthetic pass tests:
`tests/test_analyze_passes.py`; pure-JVM pass self-test:
`tests/java/dev/arcgl/diagnostics/PassSelfTest.java` (compiled separately, not part of the mod JAR).

## 3. Build (Gradle 9.8.2 / Java 25)

Prerequisites: a JDK 25 (the lab instance uses Prism's bundled
`java-runtime-epsilon`, Microsoft OpenJDK 25), Gradle 9.8.2 distribution under
the git-ignored `.tools/gradle-9.8.2/`, and network/cache access for Fabric
Loom and the Minecraft 26.2 + Fabric artifacts on the first build. No Gradle
wrapper is required when the local distribution is present.

```powershell
# Run from the repository root. Do not hardcode personal paths in scripts.
$env:JAVA_HOME = "$env:APPDATA\PrismLauncher\java\java-runtime-epsilon"
.\.tools\gradle-9.8.2\bin\gradle.bat -p integrations/minecraft/arcgl-diagnostics build --no-daemon --console=plain
```

Outputs under `integrations/minecraft/arcgl-diagnostics/build/libs/`:
`arcgl-diagnostics-0.1.0.jar` (mod) and `arcgl-diagnostics-0.1.0-sources.jar`.
Build outputs and `.tools/` are git-ignored; never commit JARs.

Dependency notes: `gradle.properties` pins `minecraft_version=26.2`,
`loader_version=0.19.5`, `fabric_api_version=0.161.0+26.2`,
`loom_version=1.19-SNAPSHOT` (resolved to the locally cached Fabric Loom
1.19.7), `mod_version=0.1.0`. Java compile target is 25. Voxy is **not** a
compile or runtime dependency; it is inspected by reflection only when present
in the game instance.

## 4. Deploy to the isolated `ArcGL Lab` instance

Only the isolated `ArcGL Lab` instance may be modified. Original instances
(such as `Everything Voxy`) are never touched. The user-authorized lab
instance lives in the normal Prism data directory:

`%APPDATA%\PrismLauncher\instances\ArcGL Lab\minecraft\`

Copy the built JAR into its `mods/` directory (alongside the existing
Sodium/Voxy/Iris/Fabric API mods):

```powershell
$jar  = 'integrations\minecraft\arcgl-diagnostics\build\libs\arcgl-diagnostics-0.1.0.jar'
$mods = Join-Path $env:APPDATA 'PrismLauncher\instances\ArcGL Lab\minecraft\mods'
New-Item -ItemType Directory -Force -Path $mods | Out-Null
Copy-Item -LiteralPath $jar -Destination $mods -Force
```

- The workspace sandbox copy `prism-data/instances/ArcGL Lab/minecraft/` is
  for offline experiments; it has no account and stops at Prism's first-run
  wizard, so unattended lab launches use the normal Prism data directory with
  the user's existing account (as authorized in `PROJECT_STATE.md`).
- Rollback: delete `arcgl-diagnostics-0.1.0.jar` from that `mods/` directory.
  No other file is modified by deploying this mod. The mod itself writes only
  `<gameDir>/arcgl-diagnostics-session.json` and vanilla screenshots.
- Do not deploy Voxy or any other third-party JAR; ArcGL never redistributes
  them.

Optional JVM properties for the lab instance (Prism → Instance settings →
Java arguments, or the isolated `instance.cfg`):

| Property | Default | Effect |
|---|---|---|
| `-Darcgl.diag.enabled=false` | `true` | Disables the diagnostics runtime entirely (no listener, no session file). |
| `-Darcgl.diag.port=<n>` | `8765` | Requested loopback port. `0` selects an ephemeral port. Invalid or out-of-range values fall back to `8765`; if the port is busy the server binds an ephemeral port and logs a warning. The actual port is always written to the session file. |
| `-Darcgl.diag.token=<token>` | generated | Custom bearer token, used only if at least 16 characters; otherwise a random 64-hex-char token is generated. Prefer leaving it unset: command-line properties are visible in process listings and launcher logs. |
| `-Darcgl.diag.disableGpuQueries=true` | `false` | Disables `GL_TIME_ELAPSED` timer queries (and pass GPU timestamp queries); metrics report `gpu_time_ms.available=false` with reason `disabled by arcgl.diag.disableGpuQueries`; job `passes` summary reports `available=false` with the same reason. |
| `-Darcgl.passes.mode=off\|frame-only\|pass-timing\|pass-timing+counters` | `frame-only` | Profiling mode. `frame-only` is existing behavior; `pass-timing` enables Voxy pass `GL_TIMESTAMP` hooks sampled every Nth frame; `pass-timing+counters` adds CPU-side Voxy queue/geometry counter snapshots; `off` disables GPU timer queries and pass hooks. See [pass-telemetry.md](pass-telemetry.md). |
| `-Darcgl.passes.sample_every=<1..1000>` | `4` | Sample pass profiling on frames where `frame_id % N == 0` (whole-frame GPU timing still runs every frame it can). Invalid values fall back to 4 and are reported in `/passes`. |
| `-Darcgl.headless=true` | `false` | Hidden-window mode for routine automation: creates a fixed-size hidden, unfocused GLFW window (monitor 0), suppresses `glfwShowWindow` and `glfwSetWindowMonitor`. Rendering still uses the real hardware-accelerated context. Logged as `ArcGL headless: ...`. |
| `-Darcgl.headless.width=<n>`, `-Darcgl.headless.height=<n>` | `1280`, `720` | Hidden-window framebuffer size in headless mode, clamped to 320..7680 (invalid values become 1280). Use the same size across compared runs. |

## 5. Launch, session file and first contact

Routine automated testing is **headless-first**: launch the isolated client
with a hidden GLFW window so no visible Minecraft window appears on the desktop,
no foreground focus is needed and no desktop screenshots are taken. The hidden
window still owns a real hardware-accelerated OpenGL context on the B580; the
Minecraft + Sodium + Voxy render pipeline executes unchanged. Add the headless
properties to the `ArcGL Lab` JVM arguments (Prism → Instance settings → Java
arguments, or the isolated `instance.cfg`):

```
-Darcgl.headless=true -Darcgl.headless.width=1280 -Darcgl.headless.height=720
```

```powershell
$prism = Join-Path $env:APPDATA 'PrismLauncher\prismlauncher.exe'
# Single pre-quoted argument string (PowerShell 5.1 Start-Process joins arrays without quoting).
Start-Process -FilePath $prism -ArgumentList '--launch "ArcGL Lab" --world "New World"'
```

- Launching with `--world "New World"` enters the isolated single-player world
  directly and avoids the title screen and any manual menu navigation. (World
  names are instance-specific; the mod never hardcodes a world name —
  `/world/load` or `--world` takes the save directory name.)
- Headless verification signals: `latest.log` contains the `ArcGL headless:`
  lines (hidden window forced, show suppressed, monitor switches suppressed);
  `GET /rendering` reports `headless_requested: true` and
  `window.glfw_visible: false`, `window.glfw_focused: false`,
  `window.glfw_monitor: 0`; `GET /status` reports `render_thread_active: true`
  and continuously advancing `frame_time_ms`/`frame_time_last_ms`. If
  `paused` is `true` or `ready` is `false` with a hidden window, the instance's
  pause-on-focus-loss / background-throttling settings (for example
  `pauseOnLostFocus`, `dynamic-fps`) are pausing or throttling the client —
  fix that in the isolated lab profile; do not silently fall back to a visible
  window without approval.
- Wait for `GET /status` → `ready: true` and verify `gl_vendor` is `Intel` and
  `gl_renderer` is `Intel(R) Arc(TM) B580 Graphics` (or the expected hardware
  profile); reject software renderers (`GDI Generic`, `WARP`, `llvmpipe`,
  `SwiftShader`). Software rendering is never accepted for measurements.
- Visual evidence in headless mode comes from Minecraft's rendered output
  captured in-process through OpenGL: `POST /framebuffer/capture` (CLI
  `capture [--name NAME] [--out FILE]`) copies the main Blaze3D render target
  through the OpenGL backend and writes a PNG without any desktop capture, and
  `GET /voxy/depth` (CLI `voxy-depth`) reports the status of the Voxy
  depth-bounds readback, which is currently disabled for driver safety
  (`available: false` + reason; no texture is read). Both endpoints are
  debug-only/status-only and must not run during clean benchmark windows. Do not
  substitute direct `glReadPixels` of the hidden window back buffer: an earlier
  experiment doing that crashed inside the Intel ICD
  (`igxe2hpgicd64.dll+0x60058`, recorded in `FramebufferCapture.java`).
- A visible window is not required and must not be used as an automatic
  fallback: if hardware-accelerated hidden-window execution cannot be made to
  work, record the technical blocker and request approval before any
  visible-window experiment (policy in `AGENTS.md`). The vanilla
  `POST /screenshot` endpoint remains available for visible-window/manual
  diagnostics only.
- Session file: `<gameDir>/arcgl-diagnostics-session.json`, i.e.
  `%APPDATA%\PrismLauncher\instances\ArcGL Lab\minecraft\arcgl-diagnostics-session.json`
  (Prism uses `minecraft/`, not `.minecraft/`). Fields and lifecycle are in
  [http-api.md §1](http-api.md#1-discovery-session-file). Log lines to expect:

```
ArcGL Diagnostics initializing for Minecraft 26.2 (headless=true, hiddenWindowSize=1280x720)
ArcGL headless: forcing hidden window 1280x720, monitor 0
ArcGL headless: suppressed GLFW show window (handle ...)
ArcGL Diagnostics 0.1.0 listening on 127.0.0.1:8765 (session ses_...)
```

- CLI smoke contact (token stays inside the client):

```powershell
$session = Join-Path $env:APPDATA 'PrismLauncher\instances\ArcGL Lab\minecraft\arcgl-diagnostics-session.json'
python tools/arcgl_diag.py --session $session status
python tools/arcgl_diag.py --session $session hardware
python tools/arcgl_diag.py --session $session rendering   # headless_requested, window.glfw_* state
python tools/arcgl_diag.py --session $session metrics
python tools/arcgl_diag.py --session $session capture --name headless_check --out reports/local/captures/headless_check.png
python tools/arcgl_diag.py --session $session voxy-depth
python tools/arcgl_diag.py --session $session quit
```

A graceful quit removes the session file. After a crash a stale session file
remains; check for a running JVM (`/status` connection refused) before
deleting it.

## 6. Telemetry and metric definitions

- **Frame timing:** `FrameTelemetry` keeps a ring of 8192 frame periods
  (monotonic ns between consecutive `Minecraft.renderFrame` entries, so
  presentation/loop wait — VSync or frame cap — is included) and render-thread
  CPU durations (HEAD→RETURN of `renderFrame`). `/metrics.frame_stats` and
  `/status` summarize the ring; benchmark jobs summarize an isolated copy of
  measured frames. Every sampled frame carries an attribution tag (`frame_id`,
  `benchmark_id`, `scenario_id`, unique `phase_id` for warmup vs measure,
  `context_id` from GLFW's current context handle); resolved whole-frame GPU
  samples are accepted into a job only when their originating ids match that
  job's measuring phase, and are paired by originating frame sample index
  (`gpuByFrame`) with frame period/CPU data.
- **Per-pass profiling (optional):** see [pass-telemetry.md](pass-telemetry.md).
  When enabled, `PassTelemetry` brackets 17 Voxy 0.2.19-beta pass boundaries
  with asynchronous `GL_TIMESTAMP` query pairs (`glQueryCounter`), using a
  bounded per-context pool and FIFO, never nesting `GL_TIME_ELAPSED` queries
  and never touching Voxy/Iris query objects. Live status/recent summary is
  `GET /passes`; per-job summary is `result.passes` and `GET /jobs/{id}/passes`;
  raw `arcgl.pass.meta.v1` / `arcgl.pass.sample.v1` / `arcgl.pass.counters.v1`
  JSONL and CSV are written once at job finalization under
  `<gameDir>/arcgl-passes/`. Explicit gaps (Voxy GPU statistics/indirect
  counts, worker-thread geometry ingest, Iris deferred translucency, outside
  frame hook, one-off compile/alloc) are listed in `/passes.gaps`, the job
  summary `coverage`, and `docs/pass-telemetry.md`; unobserved passes have
  `null` stats, never fabricated zero.
- **FPS definitions** (`StatsUtil`, mirrored in `/metrics.definitions`):
  - `avg_fps = 1e9 / mean(period_ns)` = `N / sum(intervals)`.
  - `median_fps = 1e9 / p50(period_ns)`.
  - `low_1pct_fps = 1e9 / mean(slowest max(1, ceil(0.01 × N)) periods)`.
  - `low_0_1pct_fps = 1e9 / mean(slowest max(1, ceil(0.001 × N)) periods)`.
  - Percentiles (`p50`, `p95`, `p99`, `p999`) use linear interpolation on the
    ascending-sorted samples: `pos = q × (N − 1)`, interpolate between
    `floor(pos)` and `ceil(pos)`. `min`/`max` are the extremes.
  - `frame_time_ms` and `render_cpu_ms` carry `{avg, median, p95, p99, p999,
    min, max}`; with zero samples all values are `null`, never `0`.
- **Memory/GC:** heap and runtime memory from `MemoryMXBean`/`Runtime`, GC
  counts and times from `GarbageCollectorMXBean`.
- **World/render state:** loaded chunks (`ClientChunkCache`), world snapshot
  fields, window/option state, active screen, Iris shader pack (reflection,
  optional), active benchmark summary.
- **Chunk rebuilds:** not instrumented yet; `/metrics.chunk_rebuilds` is
  `{"value": null, "reason": "not instrumented in the C1 slice; requires a
  narrow Sodium/vanilla chunk dispatch hook"}`. It is never reported as zero.
- **GL debug messages:** `GlIntrospection.pollDeviceDebugMessages` reads
  `GpuDevice.getLastDebugMessages()` every 20 client ticks, truncates to 1000
  chars, deduplicates (512-entry set) and appends to `ErrorLog` with source
  `opengl/device`. The application's existing debug callback and GL error
  queue are not replaced or consumed.
- **Error ring:** `/errors` returns `count`, newest-first `entries` (max 100
  of 256) and a note. Sources include runtime startup, HTTP handler failures,
  camera server teleport failures, world state/load failures, Voxy LOD setter
  failures and OpenGL device messages.

## 7. GPU timer-query methodology

- Queries use core OpenGL 3.3 `GL_TIME_ELAPSED` (`GL15C.glBeginQuery` /
  `GL33C.glEndQuery`), started at `renderFrame` HEAD and ended at RETURN,
  bracketing the same frame region as the frame-period measurement.
- A pool of **4** query objects is rotated. At each frame begin, results for
  pending queries are **polled non-blockingly** with
  `glGetQueryObjecti(query, GL_QUERY_RESULT_AVAILABLE)` and only read with
  `glGetQueryObjectui64(query, GL_QUERY_RESULT)` once available. **No
  `glFinish`, no blocking `glGetQueryObject` wait** and no synchronous GPU
  readback is performed. If the next slot's previous query is still pending,
  that frame's query is skipped instead of stalling (`dropped_busy_slot`).
- Each query slot stores its originating `frame_id`, `benchmark_id`,
  `scenario_id`, `phase_id`/`phase` and `context_id`; a frame crossing the
  warmup boundary has its slot metadata refined to the measure phase before
  the query can resolve. Collected samples with `0 < ns ≤ 60 s` update the
  global ring (4096 for `/metrics`) and are routed to `BenchmarkManager` by
  originating ids only (cap 32,768 accepted samples per job) — warmup, live,
  previous-run, finalized-job and other-scenario results are rejected by id
  and never attributed to whichever run is measuring at completion time.
  Accepted samples are stored at their originating job `sampleIndex`
  (`gpuByFrame`) for frame-period/CPU/GPU pairing in raw pass export and
  residuals.
- Because collection happens at later frame begins, GPU samples lag the frame
  that produced them; in-flight queries at benchmark end are harvested
  non-blockingly and any still pending are counted in
  `gpu_time_ms.pending_at_end` (never waited for), so `gpu_time_ms.samples` may
  be smaller than `frames`. Under a deep GPU backlog, fewer samples are
  recorded. On GL context change/loss pending whole-frame queries are dropped
  (`dropped_context_change`) and a fresh pool is created for the new context;
  on client stopping, query objects are deleted only when the original context
  is still current. `/metrics.gpu_timer_queries.query_stats` and job
  `passes.query_stats.whole_frame_gpu` expose submitted/completed/dropped/
  invalid/ignored counters.
- Optional per-pass profiling uses separate `GL_TIMESTAMP` query objects
  (`glQueryCounter`), never nested `GL_TIME_ELAPSED` queries; see
  [pass-telemetry.md](pass-telemetry.md).
- Any setup/query failure (`glGenQueries`, `glBeginQuery`, `glEndQuery`,
  availability/result read) disables GPU timers for the session with a
  `reason` (`gpu_timer_available: false`, `gpu_time_ms.available: false`,
  numeric fields `null`). Reasons include OpenGL 3.3 / `GL_TIME_ELAPSED`
  unavailability, setup failure, collection failure, or
  `arcgl.diag.disableGpuQueries=true`.
- `gpu_time_ms.method` is reported as `"asynchronous GL_TIME_ELAPSED query
  pool around Minecraft.renderFrame; no glFinish"`. GPU timing is diagnostic
  per-frame time, not a substitute for external PresentMon/ETW presentation
  measurements.

## 8. Deterministic scenarios A–L

Scenarios are selected by `scenario` in `POST /benchmark/start` (or
`benchmark start/run --scenario ...`). The server accepts any
`[a-z0-9_]{1,40}` name; only the names below have motion or option behavior.
Any other name, including the static scenes, runs with the camera frozen where
it was configured (options/camera are applied at start). All scenarios record
`camera_start`, `camera_end`, `options`, `voxy` snapshot and result metrics.
Use `POST /camera/set`, `POST /world/state` and `POST /world/load` (or the CLI
equivalents) before starting a run to place the client in the intended
location/time/weather; the runner is responsible for fixed seed, resolution,
settings, Java memory and cache conditions.

| ID | `scenario` | Behavior in `BenchmarkManager` | Key options (defaults) | Purpose / notes |
|---|---|---|---|---|
| A | `static_terrain` | Static camera; the frame that crosses warmup is recorded and nothing moves during measurement. | none | Core static baseline on pre-generated terrain. Compare vanilla, Sodium, Sodium+Voxy and LOD distances. |
| B | `large_lod` | Static camera. If `options.lod_distance` is absent, sets Voxy LOD distance to `clamp(max(lod_low, 64), 128)` → 64 sections by default (requires Voxy setter; otherwise LOD is unchanged). | `lod_distance`, `lod_low` (8) | Large Voxy LOD stress on pre-generated terrain. Check `voxy.active_lod_distance_sections` before/after. |
| C | `rotation_360` | Yaw sweeps continuously from the start yaw: `yaw = wrap(startYaw + degrees_per_second × t)`; position, pitch and height fixed. At 90°/s a full turn takes 4 s — choose `duration_ms` ≥ 4000 for at least one complete rotation. | `degrees_per_second` (90, range 1..1440) | 360° view sweep; exercises culling and LOD pop-in across headings. Avoid `duration_ms` shorter than one full turn when claiming 360°. |
| D | `high_speed_flight` | Position moves at constant velocity along the start view direction at `speed_blocks_per_sec` (default 32 blocks/s; direction from start yaw/pitch), or uses explicit `options.velocity {x,y,z}` blocks/s. Yaw/pitch fixed. Pose is snapped every frame (zero velocity, no interpolation smear). | `speed_blocks_per_sec` (32, 0.1..1000), `velocity {x,y,z}` | High-speed traversal through terrain. Start high enough to avoid collisions if needed; the camera is teleported, no physics prediction is claimed. |
| E | `terrain_streaming` | Same motion code path as D, intended for new-terrain streaming: start at the edge of pre-generated terrain and fly forward (or use `velocity`) so chunks/Voxy sections are generated and uploaded during the run. | `speed_blocks_per_sec`, `velocity {x,y,z}` | Generation/upload-heavy run. Keep terrain pre-generation vs streaming runs separate in analysis; compare with D only when start conditions are documented. |
| F | `dense_forest` | Static camera. Place the camera in dense forest canopy/trunk terrain via camera options first. | camera, time/weather | Heavy geometry/overdraw/translucency-leaves workload (instance includes `cull-fewer-leaves`; keep mod set fixed). |
| G | `mountains` | Static camera at a high vantage point looking at long-range mountain terrain (configure pitch/yaw/position before start). | camera, `lod_distance` | Long visibility / large Voxy LOD range; pairs with B. |
| H | `water` | Static camera facing water/transparency (configure camera and `weather: "clear"`, `time_of_day` before start). | camera, time/weather | Transparency sorting, reflections/shaders where compatible. Documentation scenario id only; choose a water viewpoint in the world. |
| I | `cold_cache` | Static camera. The mod does **not** clear caches; "cold" is an operator-controlled condition: fresh shader/resource/Java caches for the tested configuration (for example first launch after clearing the isolated instance's shader cache or a fresh copy). | camera | Cold shader/resource compile baseline. Record the cache condition in the run manifest; never mix cold and warm runs in one aggregate. |
| J | `warm_cache` | Static camera. "Warm" is the operator-controlled repeat condition after the same workload/caches have been warmed (for example a second run after a warmup run in the same session or after caches were populated by the identical path). | camera | Warm-cache comparison against I. Same settings, camera, seed and mod set. |
| K | `stability` | Static camera, long duration (for example `duration_ms: 600000`, warmup 5000–10000) for soak/leak/stutter observation. | none | Extended stability run; watch memory/GC, `/errors`, GPU timer availability and frametime tails. |
| L | `rapid_lod_changes` | Every `interval_ms`, toggles Voxy LOD distance between `lod_high` and `lod_low` (alternating starting with `lod_high`) via the Voxy setter; counts successful changes in `result.lod_toggles`. If the setter is unavailable it records `benchmark/lod` in `/errors` once and stops toggling. | `lod_low` (8), `lod_high` (32), `interval_ms` (2000, range 50..60000) | Rapid LOD distance changes; check `lod_toggles` > 0 to confirm the Voxy path was exercised. |

Option semantics are documented in [http-api.md §4.11](http-api.md#411-post-benchmarkstart--202).
Scenario examples:

```powershell
python tools/arcgl_diag.py --session $session benchmark run --scenario static_terrain --duration-ms 15000 --warmup-ms 3000
python tools/arcgl_diag.py --session $session benchmark run --scenario rotation_360 --duration-ms 16000 --warmup-ms 4000 --options '{"degrees_per_second":90}'
python tools/arcgl_diag.py --session $session benchmark run --scenario rapid_lod_changes --duration-ms 20000 --warmup-ms 2000 --options '{"lod_low":8,"lod_high":32,"interval_ms":2000}'
```

## 9. Voxy metrics

**License and method.** Voxy (`voxy-0.2.19-beta.jar` in the lab instance) is
**all-rights-reserved**. ArcGL does not bundle, copy, decompile-redistribute or
relicense Voxy, and the diagnostics mod has no compile-time dependency on it.
`VoxyInspector` performs **read-only reflection** against classes/fields/methods
verified in the installed 0.2.19-beta JAR, guarded by try/catch per item.
Missing or renamed members are omitted (or reported through `config_error`,
`capabilities_error`, `holder_error`, `inspection_error`); metrics that Voxy
does not expose at all appear under `unavailable` as `{"value": null,
"reason": ...}`. Unavailable metrics are **never** fabricated as zero. Live
metrics never perform GPU readbacks. Debug text lines may contain third-party
strings; treat them as untrusted data.

| Metric (JSON path under `/voxy`) | Source (reflection target) | Meaning | Availability |
|---|---|---|---|
| `mod_loaded` | `FabricLoader.isModLoaded("voxy")` | Whether Voxy is installed. | Always. When `false`: `available:false`, `reason:"Voxy mod not loaded"`, only `unavailable` follows. |
| `mod_version` | Fabric mod metadata for id `voxy` | Installed Voxy version string. | When loaded (null if metadata missing). |
| `config.enabled`, `config.enable_rendering`, `config.ingest_enabled` | `VoxyConfig.CONFIG` fields `enabled`, `enableRendering`, `ingestEnabled` | Voxy enable/ingest switches. | Present only when resolved; `config` object omitted on failure (`config_error`). |
| `config.section_render_distance`, `config.service_threads`, `config.sub_division_size`, `config.fog_mode`, `config.ssao_mode` | `VoxyConfig.CONFIG` fields `sectionRenderDistance`, `serviceThreads`, `subDivisionSize`, `fogMode`, `ssaoMode` | Configured LOD distance (sections), worker threads, subdivision, fog/SSAO modes. | Same as above. |
| `capabilities.*` | `Capabilities.INSTANCE` fields `isIntel`, `isNvidia`, `isAmd`, `isMesa`, `canQueryGpuMemory`, `indirectParameters`, `compute`, `INT64_t`, `meshShaders`, `sparseBuffer`, `subgroup`, `totalDedicatedMemory`, `totalDynamicMemory`, `ssboMaxSize`, `ssboBindingAlignment` | Voxy's detected GPU/driver capability flags and memory/SSBO limits. | Present only when resolved (`capabilities_error` on failure). |
| `render_properties` | `RenderProperties.getRenderProperties()` | Voxy renderer property summary string. | Optional; omitted on failure. |
| `render_system_present` | `IVoxyRenderSystemHolder.getNullableHolder()` → `voxy$getRenderSystem()` | Whether a Voxy render system exists (world open and rendering enabled). | Bool; `holder_error` on reflection failure. When `false`: `available:true`, `reason:"Voxy render system not created (no world / rendering disabled)"`, only `unavailable` follows. |
| `engine.active_sections`, `engine.live` | `renderSystem.getEngine()` → `getActiveSectionCount()`, `isLive()` | Active Voxy terrain section count and engine liveness. | `engine` object present when engine non-null; individual fields only if methods resolve. |
| `active_lod_distance_sections` | `renderSystem.renderDistanceTracker.renderDistance` | Current active Voxy LOD render distance in sections (reflects setter changes). | Present only when resolved; `/status.voxy_lod_distance_sections` falls back to `config.section_render_distance`. |
| `max_node_count` | `renderSystem.nodeManager.maxNodeCount` | Capacity of the Voxy node manager. | Present only when resolved. |
| `geometry.section_count`, `geometry.max_section_count`, `geometry.geometry_capacity_bytes`, `geometry.max_capacity` | `renderSystem.geometryData` → `getSectionCount()`, `getMaxSectionCount()`, `getGeometryCapacityBytes()`, `getMaxCapacity()` | Geometry section storage usage and capacity. | `geometry` object only if `geometryData` resolves; each field only if method resolves. |
| `pipeline_class`, `section_renderer_class` | runtime classes of `renderSystem.pipeline` and `pipeline.sectionRenderer` | Concrete Voxy renderer implementation in use. | Present only when fields exist. |
| `statistics_buffer_bytes` | `sectionRenderer.statisticsBuffer.size()` | Size of the per-frame statistics buffer. | Optional; omitted on failure. |
| `pipeline_depth_fbo_id`, `pipeline_depth_texture.{id,width,height,format}` | `pipeline.fb.framebuffer.id`; `pipeline.fb.getDepthTex()` → `id`, `getWidth()`, `getHeight()`, `getFormat()` | Voxy pipeline framebuffer and its depth texture (reverse-Z depth target connected to the DSA depth-clear defect). | Present only when resolved. |
| `viewport.width`, `viewport.height`, `viewport.frame_id`, `viewport.camera_x`, `viewport.camera_y`, `viewport.camera_z` | `renderSystem.getViewport()` fields | Voxy viewport size, frame counter and camera position used for LOD rendering. | `viewport` object only when `getViewport()` resolves. |
| `viewport.depth_bounding_buffer.{fbo_id,texture_id,width,height,format}` | `viewport.depthBoundingBuffer` → `framebuffer.id`, `getDepthTex()` → `id`, `getWidth()`, `getHeight()`, `getFormat()` | Depth-bounding framebuffer/texture used to compute which distant sections pass the reverse-Z test (if its bounds stay zero, distant terrain disappears). | Optional sub-object; omitted on failure. |
| `viewport_<buffer>_bytes` for `drawCountCallBuffer`, `drawCallBuffer`, `positionScratchBuffer`, `indirectLookupBuffer`, `visibilityBuffer` | `viewport.<buffer>.size()` | Capacities (bytes) of Voxy per-viewport GPU buffers, including indirect draw/count buffers. | Optional fields; omitted when absent. |
| `mdic_capacity_constants.{OPAQUE_DRAW_COUNT,TRANSLUCENT_DRAW_COUNT,TEMPORAL_DRAW_COUNT}` | static fields of `me.cortex.voxy.client.core.rendering.section.backend.mdic.MDICSectionRenderer` | Compile-time indirect command capacities for opaque/translucent/temporal passes. | `mdic_capacity_constants` object present only if class/fields resolve. |
| `voxy_allocations.{gl_texture_count,gl_texture_estimated_bytes,gl_buffer_count,gl_buffer_total_bytes}` | static `GlTexture.getCount()`, `GlTexture.getEstimatedTotalSize()`, `GlBuffer.getCount()`, `GlBuffer.getTotalSize()` | Voxy-tracked GL texture/buffer counts and estimated byte totals. | Optional fields; omitted when counters are unavailable. |
| `debug_lines` | `renderSystem.addDebugInfo(List)`, `engine.addDebugData(List)`, optional `pipeline.addDebug(List)`, `sectionRenderer.addDebug(List)`, `nodeManager.addDebug(List)` | Opaque Voxy debug text lines (queue/statistics clues, no stable schema). | Array, possibly partial/empty; treat as untrusted text. |
| `unavailable.visible_sections` | none | Visible Voxy sections. | `{value:null, reason:"not exposed via stable Voxy 0.2.19 API; requires narrow Mixin instrumentation"}`. |
| `unavailable.culled_sections` | none | Culled Voxy sections. | `{value:null, reason:"not exposed via stable Voxy 0.2.19 API; requires narrow Mixin instrumentation"}`. |
| `unavailable.indirect_commands_active` | none | Active GPU-generated indirect command count. | `{value:null, reason:"GPU-generated command count readback is avoided in live metrics; GPU readback only in debug pass"}`. |
| `unavailable.terrain_generation_queues` | none | Voxy terrain generation queue depths. | `{value:null, reason:"not exposed via public Voxy API; debug lines may contain partial queue information"}`. |
| `unavailable.geometry_upload_queues` | none | Voxy geometry upload queue depths. | `{value:null, reason:"not exposed via public Voxy API; debug lines may contain partial queue information"}`. |
| `unavailable.lod_render_time_ms` | none (this endpoint) | Per-pass Voxy GPU timing. | `{value:null, reason:"Voxy does not expose a stable per-pass GPU timing API; use frame GPU timer queries, optional pass-telemetry mode (docs/pass-telemetry.md), or native microbenchmarks"}`. |
| `unavailable.gpu_synchronization_ms` | none | GPU synchronization wait inside Voxy. | `{value:null, reason:"not exposed via public Voxy API"}`. |

Writes to Voxy are limited to `VoxyInspector.setLodDistance(int)` (called by
`options.lod_distance`, `large_lod` and `rapid_lod_changes`), which invokes
`renderDistanceTracker.setRenderDistance(clamped 1..128)` and returns `false`
if the holder/render system/tracker/method is unavailable. Camera/world
control never calls Voxy internals; the Voxy depth-clear fix itself lives in
the native ArcGL proxy (`arcgl_gl.dll`), not in this mod.

**Voxy depth-bounds readback status (`GET /voxy/depth`, CLI `voxy-depth`).**
This endpoint was intended as a debug-only synchronous `glGetTexImage` of
Voxy's `depthBoundingBuffer` depth texture (the reverse-Z bounds mask). It is
**disabled for driver safety in the current build**: on driver
`32.0.101.8991`, reading hidden-window back buffers / depth textures with
`glReadPixels` / `glGetTexImage` repeatedly crashed `igxe2hpgicd64.dll+0x60058`
during headless validation (documented in `VoxyInspector.java` and
`FramebufferCapture.java`). `VoxyInspector.depthReadback()` therefore returns
only `{available: false, reason: "disabled for driver safety: ..."}` inside the
normal envelope; the old implementation remains in source as the unused
`depthReadbackUnsafeDisabled()` and is not reachable from the API or CLI.
Consumers must treat `available: false` as "no depth data" (never as zero or
cleared depth). Depth-related evidence currently comes from: the read-only
metadata in §9 (depth target IDs/formats, `unavailable` entries), the main
render-target capture in §10, vanilla screenshots, and native standalone probes
(`arcgl_probe_dsa_clear`, proxy self-test). Do not re-enable texture readbacks
on this driver without new evidence and a safe approach.

## 10. Framebuffer capture, screenshots and depth diagnostics

**Debug-only rule.** The diagnostic endpoints below are isolated passes for
visual correctness and driver-bug evidence. `/framebuffer/capture` copies
GPU data on the capture path and perturbs frame timing, so it is excluded from
clean benchmark runs, warmups intended to represent steady state, and repeated
performance samples. `/voxy/depth` performs no GPU work (disabled for driver
safety). Live telemetry (`/metrics`, benchmark results) never performs
readbacks.

- **Main render-target capture (preferred, works headless):**
  `POST /framebuffer/capture` (CLI `capture [--name NAME] [--depth] [--out
  FILE]`) captures Minecraft's main Blaze3D render target
  (`mc.gameRenderer.mainRenderTarget()`) via the vanilla
  `Screenshot.takeScreenshot(target, 1, callback)` facility, which copies the
  target color texture through the OpenGL backend/`CommandEncoder` into an
  image and writes it as PNG. The callback writes
  `<gameDir>/arcgl-captures/<sanitized-name>.png.tmp` then atomically moves it
  to `<gameDir>/arcgl-captures/<sanitized-name>.png`; the HTTP worker waits up
  to 8 s and then decodes the PNG off-thread for statistics. It does not read
  the hidden window's WGL back buffer: `FramebufferCapture.java` documents
  that an earlier direct `glReadPixels` experiment on the hidden window back
  buffer crashed inside the Intel ICD (`igxe2hpgicd64.dll+0x60058`). The
  response carries `name`, `file`, `bytes`, `width`, `height`, `sha256`
  (SHA-256 of the PNG file bytes), `source`, `framebuffer_stats`
  (`mean_red/green/blue`, `non_black_fraction`, `opaque_fraction`,
  `unique_sampled_colors`, `non_black_ok = non_black_fraction > 0.01`) and
  `depth`. `include_depth: true` (`--depth`) is accepted, but default-depth
  readback is **not enabled in this slice**: `depth` is always
  `{captured: false, note}` (`"not requested"` or a note pointing to
  `/voxy/depth`); no depth PNG is written. Only one capture may be pending;
  errors include 409 `a framebuffer capture is already pending`, 409 `main
  render target color texture unavailable`, 409 `captured PNG could not be
  decoded`, and 500 `TimeoutException` if no capture completes within 8 s.
  The main render-target image reflects what Minecraft rendered (HUD/debug
  overlays included if enabled), independent of window visibility.
- **Voxy depth-bounds readback status (`GET /voxy/depth`, CLI `voxy-depth`):**
  returns `{available: false, reason}` in the current build because GPU
  readbacks of the hidden-window back buffer and Voxy depth target crashed
  `igxe2hpgicd64.dll+0x60058` on driver `32.0.101.8991` during headless
  validation. No texture data is returned and no GL call is made by this
  endpoint. Treat it as a disabled diagnostic, not as depth evidence.
- **Vanilla screenshot (visible-window/manual diagnostics):**
  `POST /screenshot` (CLI `screenshot [--name NAME] [--out FILE]`) triggers
  `Screenshot.grab(mc, false)` on the client thread. The PNG is written by
  Minecraft to `<gameDir>/screenshots/screenshot-YYYY-MM-DD_HH.MM.SS.png`; the
  response returns `{file: "screenshots/<name>.png", bytes}` and
  `requested_name` when `name` was supplied. `name` is informational; it does
  not rename the file. The CLI copies the PNG to `--out` using
  `--game-dir`/`ARCGL_DIAG_GAME_DIR` or the session's `game_dir`, rejecting
  absolute paths, drive letters and `..` traversal in the server-provided
  relative path.
- **File copy safety:** the CLI validates every server-provided relative path
  (`screenshots/...`, `arcgl-captures/...`) before copying: absolute paths,
  drive letters, UNC prefixes and `..` components are rejected with exit code
  2, and a resolved path must stay inside the game directory. Missing files
  report `screenshot_not_found` / `capture_not_found`.
- **Visual comparison:** compare captures/screenshots from identical camera
  positions and fixed time/weather (animation, clouds, foliage and particles
  remain nondeterministic within a tick), and check that distant terrain is
  present rather than accepting missing geometry. Screenshots and captures are
  never used to extract FPS or frametimes.
- **Other depth evidence:** `/voxy` exposes the pipeline/viewport depth target
  IDs, formats and dimensions; the native standalone repro
  `arcgl_probe_dsa_clear` and proxy self-test cover the confirmed
  `glClearNamedFramebufferfv` defect outside Minecraft.

## 11. Limitations and honest caveats

- **Hidden-window ("headless") execution replaces visible windows for routine
  automation, with real-rendering caveats:** `-Darcgl.headless=true` creates a
  hidden, unfocused GLFW window with a fixed size and suppresses show/monitor
  switches; the client still needs an interactive desktop session with a
  working WDDM/OpenGL context on the B580 (a Windows service/session-0 or
  dedicated server is not a graphical test). Even hidden, Minecraft may
  evaluate focus-loss pause (`pauseOnLostFocus`) or background throttling
  (`dynamic-fps`, `maxFps`) and report `paused: true`/`ready: false` or a
  reduced frame rate. Those are visible in `/status` (`paused`, `ready`,
  `frame_cap`) and `/rendering` (`window.glfw_*`, `options`); the benchmark
  runner must verify readiness and that frame times are representative instead
  of assuming hidden equals active. Historical lab `options.txt` had
  `pauseOnLostFocus:true`, `enableVsync:false`, `maxFps:260`,
  `fullscreen:true`, `dynamic-fps` mod present — adjust only the isolated lab
  profile, record the exact settings, and validate hidden-window results
  against available reference data (do not launch routine visible-window
  tests). If headless hidden-window rendering cannot meet the mandatory
  validation gate, document the blocker and request approval before any
  visible-window fallback. A visible window, when used for manual diagnostics,
  must stay unminimized and unpaused; `ready` always requires
  `!mc.isPaused()` and an active render thread (frame within 500 ms).
- **Menu avoidance:** launch with `--world "<world>"` to enter the world
  directly; otherwise use `POST /world/load` from the title screen and poll
  `/status` until `ready: true`. `world/load` cannot switch between worlds
  once one is loaded (same world returns `already_loaded`, a different world
  returns 409); restart the process for a clean world switch.
- **Single-player scope:** `/world/state` (time/weather) and camera server
  teleports require an integrated single-player server. Camera changes on a
  remote server only affect the local player pose.
- **Frame timing includes the render loop:** periods are measured between
  `renderFrame` entries and therefore include VSync, the Minecraft frame cap
  and presentation/loop wait. For presentation-level attribution correlate
  with PresentMon/ETW outside the mod. Historical lab `options.txt` showed
  `enableVsync:false`, `maxFps:260`, `pauseOnLostFocus:true`,
  `fullscreen:true`; confirm `/rendering.options` at run time and record it.
- **GPU timer limits:** whole-frame pool of 4 queries with non-blocking
  collection and originating-id attribution; samples may lag/drop under
  backlog; timer availability depends on driver/GL 3.3 support
  (`available:false` plus `reason` otherwise). Optional pass profiling uses
  17 version-gated Voxy hooks, a 512-query per-context timestamp pool, up to
  16 in-flight sampled frames and 48 markers/frame; default mode `frame-only`
  leaves it off and disabled modes only run static boolean checks. Timer
  queries are never a reason to call `glFinish`. Per-pass coverage gaps and
  overhead labeling (not yet measured on B580 in this build) are detailed in
  [pass-telemetry.md](pass-telemetry.md).
- **Not exposed / not instrumented yet:** chunk rebuild counts
  (`/metrics.chunk_rebuilds` null+reason), Voxy visible/culled section counts
  and active indirect command counts (Voxy GPU statistics download path is
  never enabled), Voxy worker-thread geometry ingest/meshing CPU time,
  deferred Iris translucency (conditional pass coverage gap), dedicated VRAM
  usage (only Voxy capability totals if Voxy exposes them) and FPS-independent
  presentation data. In `pass-timing+counters` mode CPU-observable Voxy
  queue/geometry counters are snapshotted, but missing values remain `null`.
  Framebuffer access exists only through the debug-only main render-target
  `/framebuffer/capture`; direct back-buffer/depth-texture readbacks and
  `/voxy/depth` data are disabled for driver safety.
- **In-memory telemetry only:** rings and jobs are bounded and reset on
  restart (32 jobs; 262,144 frame samples / 32,768 GPU samples per job; the
  oldest non-active job is evicted). Pass profiling bounds live ring to 8192
  rows, job pass rows to 98304, counter snapshots to 4096 rows and query state
  to 512 objects / 16 captures; raw pass buffers are released after
  finalization and only the compact summary is retained per job. Raw JSONL/CSV
  is written once at finalization under `<gameDir>/arcgl-passes/` with
  relative artifact names only (no tokens, no absolute paths in API JSON).
  Long-running raw capture and 5-run aggregation are orchestration
  responsibilities (`tools/run_benchmark.py`).
- **Reflection fragility:** `snapPose` snaps previous-tick interpolation
  fields (`yRotO`, `xRotO`, `xo`, `yo`, `zo`) best-effort; if a future
  Minecraft version renames them, minecraft motion may interpolate/smear
  slightly without an error being raised. Voxy fields depend on 0.2.19-beta
  internals and silently omit when renamed.
- **Screenshot naming/timing:** vanilla screenshot file names come from
  Minecraft's clock and resolution (same-second captures can collide); the
  HTTP call returns once a new non-empty PNG is observed (5 s timeout → 409),
  while the client-thread handoff timeout is 3 s (500). Screenshots include
  HUD/debug overlays if enabled; disable debug overlays for clean visual
  comparison. `/framebuffer/capture` instead uses explicit sanitized names
  under `arcgl-captures/`, waits up to 8 s for the main render-target
  screenshot callback, and returns 409 if the main render target color texture
  is unavailable or another capture is already pending.
- **Renderer identity must be checked by callers:** the mod reports GL
  vendor/renderer/version and Mojang device info, but does not refuse to run
  on software renderers; the runner must reject GDI Generic/WARP/llvmpipe/
  SwiftShader and require the B580/expected driver for official results.
- **Debug captures perturb timing; unsafe readbacks are disabled:**
  `/framebuffer/capture` (main render-target texture copy via Blaze3D, PNG
  encode/decode and statistics) is debug-only and does not make timing
  measurements; exclude it from clean benchmark runs. Default-framebuffer depth
  capture is not enabled in this slice (`depth.captured: false` with a note).
  `GET /voxy/depth` returns `available: false` with a driver-safety reason and
  performs no readback. Direct reads of the hidden window's default WGL back
  buffer and `glGetTexImage` on the Voxy depth target previously crashed the
  Intel ICD (`igxe2hpgicd64.dll+0x60058`, driver `32.0.101.8991`) and must not
  be reintroduced without new evidence of a safe path.
- **No arbitrary input simulation:** the mod uses direct game APIs only; it
  never synthesizes mouse/keyboard events or opens menus, in line with the
  headless-first policy.

## 12. Troubleshooting and crash logs

Log locations for the isolated lab instance:

- `%APPDATA%\PrismLauncher\instances\ArcGL Lab\minecraft\logs\latest.log`
- `%APPDATA%\PrismLauncher\instances\ArcGL Lab\minecraft\logs\debug.log`
  (when debug logging is enabled)
- `%APPDATA%\PrismLauncher\instances\ArcGL Lab\minecraft\crash-reports\crash-*.txt`
- `%APPDATA%\PrismLauncher\instances\ArcGL Lab\minecraft\hs_err_pid*.log`
  (JVM fatal error) and the Prism Launcher console/log
- raw local evidence under `reports/local/` (git-ignored); sanitize before
  publishing anything

Useful commands:

```powershell
$mc = Join-Path $env:APPDATA 'PrismLauncher\instances\ArcGL Lab\minecraft'
Select-String -Path (Join-Path $mc 'logs\latest.log') -Pattern 'ArcGL Diagnostics|arcgl-diagnostics|Mixin|GL_VENDOR|GL_RENDERER|listening on'
Get-Content (Join-Path $mc 'logs\latest.log') -Tail 120
Get-ChildItem (Join-Path $mc 'crash-reports') -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | Select-Object -First 3
```

| Symptom | Likely cause | Action |
|---|---|---|
| CLI exit 3, `cannot reach ArcGL Diagnostics` | Game not running, mod not deployed, `arcgl.diag.enabled=false`, server failed to bind, or stale session file after a crash | Check `latest.log` for `ArcGL Diagnostics listening on 127.0.0.1:<port>`; confirm `arcgl-diagnostics-0.1.0.jar` is in the lab `mods/` folder; update/remove stale `arcgl-diagnostics-session.json` after confirming no JVM is running. |
| CLI exit 2 with `HTTP 401 Unauthorized: ... unauthorized` | Wrong token (stale session file after relaunch, wrong `--token-file`, stale `ARCGL_DIAG_TOKEN` env) or missing `Authorization` header | Re-read the session file from the current run; unset stale `ARCGL_DIAG_*` env variables; never hardcode tokens. |
| No `listening on` line, log has `failed to start HTTP control interface` | Port/server startup failure or unexpected exception | Check `/errors` is unreachable (server not started); read the logged exception and stack trace; try `-Darcgl.diag.port=0` for an ephemeral port. |
| `Mixin`/`InvalidInjectionException`/crash at startup mentioning `MinecraftFrameMixin`, `WindowHeadlessMixin`, `MinecraftWindowMixin` or a target method (`renderFrame`, `createGlfwWindow`, `setMode`) | Mod deployed to an incompatible Minecraft/Fabric version (mod targets MC 26.2 / Fabric Loader 0.19.5 / Java 25; `defaultRequire: 1`) | Verify instance version and Java; remove the mod JAR from `ArcGL Lab` `mods/` to roll back; rebuild against the matching Minecraft version. |
| Crash inside `igxe2hpgicd64.dll` right after a capture attempt (reported offset `+0x60058` in an earlier experiment) | Something read the hidden window's default WGL back buffer directly with `glReadPixels` instead of the Blaze3D main render target | Use only `POST /framebuffer/capture` (main `RenderTarget` via `Screenshot.takeScreenshot`); never add direct hidden-window back-buffer readbacks. Restart the client after a driver reset/crash. |
| `-Darcgl.headless=true` set but no `ArcGL headless:` log lines or `/rendering.headless_requested:false` | Property not in the lab instance JVM arguments (for example edited the wrong instance or Prism rewrote `instance.cfg`) | Add the `-Darcgl.headless*` properties to the isolated `ArcGL Lab` Java arguments, restart and re-check `/rendering.headless_requested` and `window.glfw_*`. |
| Hidden window opens but `/status.paused:true`, `ready:false` or low FPS | Focus-loss pause (`pauseOnLostFocus`) or background throttling (`dynamic-fps`) in the isolated lab profile, or title screen still open | Launch with `--world`, check `/rendering.window.glfw_*` and `/rendering.options`; adjust only the isolated lab profile and record settings; do not fall back to a visible window without approval. |
| `POST /framebuffer/capture` → 409 `a framebuffer capture is already pending` | A previous capture call is still inside its 8 s wait for the screenshot callback | Wait for the earlier request to finish (or time out after 8 s), verify `/status.render_thread_active`, then retry once. |
| `POST /framebuffer/capture` → 409 `main render target color texture unavailable` | Renderer not initialized yet or main render target missing (title screen transition/early startup) | Wait for `/status` `ready:true` and a non-zero frame time, then retry. |
| `POST /framebuffer/capture` → 409 `captured PNG could not be decoded` | Produced PNG is empty/corrupt (disk full, interrupted write) | Check disk space and `<gameDir>/arcgl-captures/`; retry once and inspect `/errors`/logs. |
| `POST /framebuffer/capture` → 500 `TimeoutException` after 8 s | Screenshot callback did not complete within 8 s (render loop paused/stalled) | Check `/status` (`paused`, `render_thread_active`) and logs/crash reports. |
| `GET /voxy/depth` → `available:false` with `disabled for driver safety` | Expected in the current build: GPU readbacks of the hidden back buffer / Voxy depth target crashed `igxe2hpgicd64.dll+0x60058` on driver `32.0.101.8991` | Do not re-enable the readback; treat depth data as unavailable (never zero/cleared) and use `/voxy` metadata, `/framebuffer/capture`, and native probes instead. |
| `HTTP 409 ... no world loaded` or `/status` `ready:false` | Still on title screen/loading, Game Menu open (paused), hidden-window focus-loss pause/background throttling, or client thread blocked | Launch with `--world`, poll `/status` until `ready:true`, check `world_loaded`/`paused`/`render_thread_active` and `/rendering.window.glfw_*`; fix pause/throttle settings only in the isolated lab profile. |
| `HTTP 409 ... benchmark already active` / `no active benchmark` | Another job is still `warming_up`/`measuring`/`finalizing`, or none is active | Poll `/jobs/{id}` until terminal (`completed`/`stopped`/`failed`) before starting; use `stop` only while a job is active. |
| `HTTP 404 ... unknown job id` | Job id typo, job evicted (only 32 kept), or game restarted (in-memory jobs) | Re-run the benchmark; read `benchmark_id` from the start response. |
| `gpu_time_ms.available:false` / `gpu_timer_available:false` | GL timer queries disabled (`-Darcgl.diag.disableGpuQueries`), GL 3.3/`GL_TIME_ELAPSED` unavailable, or query call failed | Read `reason` in `/metrics.gpu_timer_queries`, `/status.gpu_timer_reason` or the benchmark result; do not treat missing GPU timing as zero; verify hardware GL via `/hardware`. |
| `HTTP 409 ... screenshot file was not produced within timeout` | Client paused/stalled, screenshot folder not writable, or another process deleting files; hidden-window mode should use `/framebuffer/capture` instead | Check `/status` and `<gameDir>/screenshots`; use `capture --out ...` for hidden-window visual evidence; retry once and inspect `/errors`. |
| `409` referencing `timed out waiting for Minecraft client thread` | Client/render thread stalled (loading world, GC pause, driver reset) | Check logs/crash reports, wait for `/status` to recover; stop the run if the driver reset or the client froze. |
| `/world` state or camera changes seem ignored | World/state commands are asynchronous on the integrated server; camera teleport scheduled next server tick | Wait a few ticks and re-read `/status`/`/rendering` (`camera`, `world.rain_level`, `thunder_level`, `day_time`); ensure single-player. |
| Voxy fields missing or `available:false` | Voxy not installed/disabled, no world open, or Voxy internals differ from 0.2.19-beta | Read `reason`, `holder_error`, `inspection_error`, `config_error`; do not invent values; check `/hardware.mods` for the installed Voxy version. |

Local client tests without Minecraft (mock server in-process, no lingering
processes):

```powershell
python -m py_compile tools/arcgl_diag.py
python reports/local/test_arcgl_diag.py -v
```

See [http-api.md](http-api.md) for the complete endpoint/error contract and
`tools/arcgl_diag.py --help` for every command and option.
