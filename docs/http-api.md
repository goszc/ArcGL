# ArcGL Diagnostics HTTP API (local control contract)

The client-only Fabric mod `ArcGL Diagnostics` (`arcgl-diagnostics`) exposes a
loopback-only HTTP/1.1 control and telemetry interface to local tools such as
`tools/arcgl_diag.py` and the benchmark runner. This document is the wire
contract implemented by `DiagnosticsHttpServer.java` and its collaborators in
`integrations/minecraft/arcgl-diagnostics` (mod version `0.1.0`, envelope
schema `arcgl.diagnostics.v1`).

See [minecraft-diagnostics.md](minecraft-diagnostics.md) for the mod
architecture (including the hidden-window/headless mode), build/deploy steps,
scenario definitions, debug capture behavior and Voxy metric sources. The CLI
is tested against a local mock of this contract
(`reports/local/test_arcgl_diag.py`, git-ignored); live hardware validation is
tracked in `PROJECT_STATE.md`.

## 1. Discovery: session file

On client start the mod binds the HTTP server and writes
`<gameDir>/arcgl-diagnostics-session.json` (Prism game dir is `minecraft/`, not
`.minecraft/`):

```json
{
  "schema": "arcgl.diagnostics.session.v1",
  "port": 8765,
  "token": "<per-session bearer token>",
  "pid": 12345,
  "session_id": "ses_0123456789abcdef01234567",
  "started_at_utc": "2026-12-15T17:48:27.123Z",
  "mod_id": "arcgl-diagnostics",
  "mod_version": "0.1.0",
  "game_dir": "<absolute game directory>"
}
```

| Field | Type | Meaning |
|---|---|---|
| `schema` | string | Always `arcgl.diagnostics.session.v1`. |
| `port` | int | Actual bound TCP port. May differ from `arcgl.diag.port` when that port was busy (ephemeral fallback) or was `0`. |
| `token` | string | Per-session bearer token. Generated as 32 random bytes (64 lowercase hex chars) unless `-Darcgl.diag.token` supplied a value of at least 16 characters. |
| `pid` | int | JVM process id. |
| `session_id` | string | `ses_` + 24 hex chars; echoed in every response. |
| `started_at_utc` | string | ISO-8601 instant when the runtime was constructed. |
| `mod_id`, `mod_version` | string | `arcgl-diagnostics`, `0.1.0`. |
| `game_dir` | string | Absolute Fabric game directory (used by clients to locate screenshots). |

Lifecycle: written right after the listener binds; deleted on graceful stop
(`CLIENT_STOPPING`). A crash leaves a stale file behind — clients must handle
a refused connection and stale tokens. The file contains a secret: never commit
it or paste it into issues.

## 2. Transport, limits and authentication

- **Bind address:** `127.0.0.1` (IPv4 loopback) only, backlog 16. Non-loopback
  clients cannot connect. If the requested port cannot be bound, the server
  falls back to an ephemeral port and logs a warning.
- **Protocol:** HTTP/1.1, one request per connection, `Connection: close`,
  raw sockets with virtual-thread workers, socket read timeout 5000 ms.
- **Methods:** `GET` and `POST` only. Anything else returns `405`
  `method_not_allowed` before authentication.
- **Request target:** path must start with `/` and be at most 256 characters.
  The query string is stripped and ignored.
- **Headers:** at most 16 KiB (16,384 bytes) total; exceeding it returns `431`
  `headers_too_large`. Header names are matched case-insensitively. Lines
  without `:` are ignored.
- **Request bodies:** `Content-Length` must be a non-negative integer and at
  most 65,536 bytes (64 KiB); larger returns `413` `body_too_large`. Missing
  `Content-Length` means an empty body. `Transfer-Encoding` (chunked) is
  rejected with `400` `unsupported_transfer_encoding`. Truncated headers or
  bodies return `400` (`incomplete_request`, `incomplete_body`).
- **JSON body rules (`POST`):** empty body is treated as `{}`. Non-empty body
  must parse as a JSON object, otherwise `400` `bad_request` (`invalid JSON
  body` / `request body must be a JSON object`). `Content-Type` is not
  enforced. Unknown keys are ignored.
- **Authentication:** every routed request requires
  `Authorization: Bearer <token>`. The prefix `Bearer ` is case-sensitive and
  the token is compared in constant time against the session token. Missing,
  malformed or wrong credentials return `401` `unauthorized` with message
  `missing or invalid bearer token`. Request framing and size limits are
  checked before authentication; authentication is checked before routing and
  before JSON parsing, so an unauthenticated request learns nothing about
  endpoint existence or payload validity. After `POST /game/quit` the server
  stops and the session file is deleted, so send it last.
- **Response format:** always JSON (UTF-8):
  `Content-Type: application/json; charset=utf-8`, `Content-Length`,
  `Cache-Control: no-store`, `Connection: close`,
  `X-Content-Type-Options: nosniff`.
- **Concurrency:** one active benchmark job at a time; HTTP workers never block
  the render thread on GPU work during normal telemetry. Requests that need
  game state are scheduled on the Minecraft client thread with a 4–8 s wait and
  return `409` `conflict` (`timed out waiting for Minecraft client thread`) if
  the client thread does not respond. `/screenshot` calls `Screenshot.grab` on
  the client thread and waits off-thread (up to ~5 s) for the file to appear.
  `/framebuffer/capture` is debug-only and copies the main render-target color
  texture through the OpenGL backend when called; it is intended for isolated
  visual validation, never for clean benchmark runs. `GET /voxy/depth` is
  currently a driver-safety stub that performs no GPU readback and returns
  `available: false` plus a reason (see §4.14, §4.15 and §8).

## 3. Response envelope and errors

Every response body is a JSON object with these envelope fields (added or
overwritten just before sending):

| Field | Type | Meaning |
|---|---|---|
| `schema` | string | `arcgl.diagnostics.v1`, unless the endpoint sets its own (`GET /jobs/{id}` → `arcgl.benchmark.job.v1`; `result` inside it → `arcgl.benchmark.result.v1`; `GET /passes` → `arcgl.pass.status.v1`; `GET /jobs/{id}/passes` and `result.passes` → `arcgl.pass.summary.v1`; raw export lines → `arcgl.pass.meta.v1`, `arcgl.pass.sample.v1`, `arcgl.pass.counters.v1`). |
| `ok` | bool | `true` for HTTP status < 400, `false` for errors. |
| `session_id` | string | Current session, when available. |
| `timestamp_ms` | int | Server wall-clock time in epoch milliseconds when the response is serialized. |
| `monotonic_ms` | int | `System.nanoTime() / 1_000_000`. |

Error bodies use this shape (HTTP status is always non-2xx):

```json
{
  "ok": false,
  "schema": "arcgl.diagnostics.v1",
  "session_id": "ses_0123456789abcdef01234567",
  "timestamp_ms": 1797356907123,
  "monotonic_ms": 12345678,
  "error": {
    "code": "conflict",
    "message": "a world is already loaded; use a fresh process launch with --world for isolated switching"
  }
}
```

| HTTP | `error.code` | When |
|---|---|---|
| 400 | `bad_request` | Invalid JSON body, missing/invalid/out-of-range parameters, invalid job id. |
| 400 | `unsupported_transfer_encoding`, `bad_content_length`, `incomplete_request`, `incomplete_body`, `bad_request` | Malformed HTTP framing. |
| 401 | `unauthorized` | Missing or invalid bearer token (`missing or invalid bearer token`). |
| 404 | `not_found` | Unknown endpoint (`unknown endpoint`) or unknown job (`unknown job id`). |
| 405 | `method_not_allowed` | Method other than GET/POST. |
| 409 | `conflict` | Precondition not met: no player/world, world already loaded, benchmark already active / none active, single-player only feature, client-thread timeout, screenshot not produced in time. |
| 413 | `body_too_large` | Request body > 64 KiB. |
| 431 | `headers_too_large` | Request headers > 16 KiB. |
| 500 | `internal_error` | Unexpected exception; message is `ClassName: message` (truncated to 500 chars). |

Exception mapping: `IllegalArgumentException` → 400 `bad_request`;
`IllegalStateException` (including unwrapped causes from client-thread work) →
409 `conflict`; anything else → 500 `internal_error` and recorded in the
in-process error log (retrievable via `GET /errors`).

## 4. Endpoints

### 4.1 `GET /status` → 200

Readiness and summary. `ready` is `true` only when a client level and player
exist, Minecraft is not paused (`!mc.isPaused()`) and the render thread
produced a frame within the last 500 ms. Always verify the renderer fields
and reject software rendering (GDI Generic, WARP, llvmpipe, SwiftShader) in
callers.

| Field | Type | Meaning |
|---|---|---|
| `ready` | bool | World loaded, not paused, render loop active. |
| `renderer`, `gl_vendor`, `gl_version` | string/null | From `/hardware` GL strings. |
| `world_loaded` | bool | Client level and player present. |
| `paused` | bool | `Minecraft.isPaused()`. |
| `frame_time_ms` | number/null | Mean frame period (ms) over the recent frame ring. |
| `frame_time_last_ms` | number | `Minecraft.getFrameTimeNs() / 1e6`. |
| `gpu_time_ms` | number/null | Mean GPU timer-query time (ms) or null. |
| `gpu_timer_available` | bool | GPU timer-query pool active. |
| `gpu_timer_reason` | string | Method description or disable/failure reason. |
| `loaded_chunks` | int/null | Client chunk count, or null. |
| `voxy_mod_loaded` | bool | Voxy mod present. |
| `voxy_enabled` | bool | Voxy render system present. |
| `voxy_lod_distance_sections` | number/null | Active Voxy render-distance tracker value, else configured `section_render_distance`, else null. |
| `render_distance_chunks` | int | Effective vanilla render distance. |
| `frame_cap` | int | Minecraft framerate limit option. |
| `vsync` | bool | Minecraft VSync option. |
| `render_thread_active` | bool | Frame within the last 500 ms. |
| `world` | object | World snapshot (see below). |
| `camera` | object | Camera snapshot (see below). |
| `benchmark` | object | `{"active": false}` or `{"active": true, "benchmark_id", "scenario", "state", "frames"}`. |
| `error_count` | int | Entries in the in-memory error ring. |
| `mod_version` | string | Diagnostics mod version. |
| `pid` | int | JVM process id. |
| `session_id`, `port` | string/int | Session identity and bound port. |
| `uptime_ms` | int | Milliseconds since runtime construction. |

`world` (`GameControl.worldSnapshot`): `available` (bool); when no level:
`reason`; when loaded: `dimension`, `game_time`, `day_time`
(`game_time % 24000`), `rain_level`, `thunder_level`, `difficulty`,
`is_hardcore`, `loaded_chunks` (when chunk source is `ClientChunkCache`),
`singleplayer` (bool), `level_name` (single-player, optional), `loaded: true`.

`camera` (`GameControl.cameraSnapshot`): `available`; when no player:
`reason`; when available: `x`, `y`, `z`, `eye_y`, `yaw`, `pitch`, `eye_x`,
`eye_y_exact`, `eye_z`.

### 4.2 `GET /hardware` → 200

Cached per session after the first call. Fields:

- GL: `gl_vendor`, `gl_renderer`, `gl_version`, `glsl_version`
  (`GL_SHADING_LANGUAGE_VERSION`, 0x8B8C), `extension_count`, `extensions`
  (array), `khr_debug_extension` (bool), `has_opengl_30_capabilities`,
  `has_opengl_33_capabilities`, `has_opengl_43_capabilities`,
  `khr_debug_callback_policy` (string). On failure: `extensions_error`,
  `gl_query_error` (strings).
- `device_info` (Mojang `GpuDevice.getDeviceInfo()`): `name`, `vendor_name`,
  `driver_info`, `backend_name`, `type`, `z_zero_to_one`, `timestamp_period`,
  `underlying_extensions` (array). On failure: `device_info_error`.
- `backend_description` (string, when the device is available).
- `runtime`: `java_version`, `java_vendor`, `os_name`, `os_version`,
  `os_arch`, `available_processors`.
- `mods`: array of `{id, name, version}` sorted by id (all loaded Fabric mods).
- `arcgl_diagnostics_version`.

### 4.3 `GET /metrics` → 200

| Field | Type | Meaning |
|---|---|---|
| `frame_stats` | object | Frame ring summary: `samples`, `avg_fps`, `median_fps`, `low_1pct_fps`, `low_0_1pct_fps`, `avg_ms`, `median_ms`, `p95_ms`, `p99_ms`, `p999_ms`, `min_ms`, `max_ms`, `gpu_time_ms` (`available`, `samples`, `avg_ms`, `p50_ms`, `p95_ms`, `p99_ms`, and `reason` when unavailable). Numbers are `null` when there are no samples. |
| `frame_time_last_ms` | number | Last `Minecraft.getFrameTimeNs()/1e6`. |
| `minecraft_fps` | int | Minecraft's own FPS counter. |
| `render_cpu_p95_ms` | number | p95 of render-thread `renderFrame` duration over the frame ring. |
| `render_thread` | object | `name`, `active`, `last_frame_age_ms`, `last_client_tick_age_ms`, `current_thread_is_client_thread`. |
| `gpu_timer_queries` | object | `available`, `reason`, `samples`, `avg_ms`, `p50_ms`, `p95_ms`, `p99_ms`, `last_ms`, `method`, `attribution`, `query_stats` (`submitted`, `completed`, `dropped_busy_slot`, `dropped_context_change`, `invalid`, `ignored_not_measure`, `pending_slots`, `pool_size`, `available`, `reason`). |
| `memory` | object | `heap_used_mb`, `heap_committed_mb`, `heap_max_mb`, `runtime_total_mb`, `runtime_free_mb`, `runtime_max_mb`. |
| `garbage_collectors` | array | `{name, collection_count, collection_time_ms}` per MXBean. |
| `thread_count` | int | `Thread.activeCount()`. |
| `loaded_chunks` | int/null | Client chunk count. |
| `chunk_rebuilds` | object | Always `{"value": null, "reason": "not instrumented in the C1 slice; requires a narrow Sodium/vanilla chunk dispatch hook"}`. |
| `benchmark` | object | Active benchmark summary (see `/status`). |
| `definitions` | object | Human-readable metric formulas (`avg_fps`, `median_fps`, `low_1pct_fps`, `low_0_1pct_fps`, `frame_period`). |

Frame ring capacity is 8192 frames; GPU ring capacity is 4096 samples.
Metrics never fabricate zero for missing data: they return `null` plus a
`reason` where the schema allows it.

### 4.4 `GET /rendering` → 200

`backend` (string), `device_info` (when available), `render_thread_active`,
`paused`, `in_world`, `headless_requested` (value of `-Darcgl.headless`),
`window` (`width`, `height`, `screen_width`, `screen_height`, `fullscreen`,
`refresh_rate_hz`, plus GLFW state when the handle is queryable:
`glfw_visible`, `glfw_focused`, `glfw_iconified` booleans,
`glfw_visible_attrib`/`glfw_focused_attrib`/`glfw_iconified_attrib`
(`"GLFW_TRUE"`/`"GLFW_FALSE"`), `glfw_monitor`; on failure
`glfw_attribute_error`), `options` (`render_distance_chunks`,
`effective_render_distance_chunks`, `simulation_distance_chunks`,
`framerate_limit`, `vsync`, `fullscreen_option`, `gui_scale`, `fov`),
`current_screen` (screen class name, `"none"`, or null), `iris_shader_pack`
(Iris current pack name or null), optional `voxy_pipeline`,
`voxy_section_renderer`, `world`, `camera`, `benchmark`, `mods`.

### 4.5 `GET /voxy` → 200

Read-only reflection against the installed Voxy mod (never a compile
dependency; Voxy is all-rights-reserved and is not redistributed). Top-level
fields: `mod_loaded` (bool); when not loaded: `available: false`,
`reason: "Voxy mod not loaded"`, `unavailable`, and return. Otherwise
`mod_version` (string/null), `config`, `capabilities`, `render_properties`,
`render_system_present`, `unavailable`, and when a render system exists also
`pipeline_class`, `section_renderer_class`, `engine`, `viewport`,
`geometry`, `mdic_capacity_constants`, `voxy_allocations`, buffer byte sizes,
`active_lod_distance_sections`, `max_node_count`, depth-target info and
`debug_lines`. Optional reflection failures are omitted or surfaced as
`config_error`, `capabilities_error`, `holder_error`, `inspection_error`.

`available` is `true` when the mod is loaded (even if no world is open);
when the render system is null: `reason` is `"Voxy render system not created
(no world / rendering disabled)"` and only the stable/unavailable sections are
present. The `unavailable` object always exists and maps metric names to
`{"value": null, "reason": "<why>"}`. Full metric table with sources lives in
[minecraft-diagnostics.md §9](minecraft-diagnostics.md#9-voxy-metrics).
`GET /voxy/depth` (§4.15) is a separate status endpoint for Voxy depth-bounds readback; in this build
it is disabled for driver safety and returns `available: false` with a reason.

### 4.6 `GET /errors` → 200

Polls Mojang device debug messages (non-destructive), then returns `count`
(total in ring, max 256), `entries` (newest first, max 100, each
`{time_ms, source, message}`), and `note` explaining that the application GL
error queue is never consumed. `source` examples: `runtime/start`,
`http/handler`, `http/accept`, `http/<path>`, `camera/server-teleport`,
`world/state`, `world/load`, `benchmark/lod`, `benchmark/world-state`,
`voxy/setLodDistance`, `opengl/device`, `http/<path>` (unexpected handler
exceptions, e.g. `http//framebuffer/capture` for a capture timeout).

### 4.7 `GET /jobs/{id}` → 200

`id` must match `[A-Za-z0-9_-]{1,80}` (else 400 `bad_request` `invalid job
id`); unknown ids return 404 `not_found` `unknown job id`.

The response body is the job object itself (flat, not wrapped):

| Field | Type | Meaning |
|---|---|---|
| `schema` | string | `arcgl.benchmark.job.v1`. |
| `benchmark_id` | string | `bench_` + 16 hex chars. |
| `scenario` | string | Scenario name from the start request. |
| `state` | string | `warming_up`, `measuring`, `finalizing`, `completed`, `stopped`, `failed`. |
| `warmup_ms`, `duration_ms` | int | Requested timings. |
| `elapsed_ms` | int | Start → now, or start → measurement end once finalizing/completed/stopped. |
| `frames` | int | Frames captured so far (in measurement state). |
| `error` | string/null | Finalization error for `failed`, else null. |
| `result` | object/null | Result object (`arcgl.benchmark.result.v1`) once `completed` or `stopped`; null otherwise. |

See §5 for the job state machine and result fields. Per-run pass profiling is
also available separately via `GET /jobs/{id}/passes` (§4.18) and live status via
`GET /passes` (§4.17); full pass mode/hook/gap/schema documentation is in
[pass-telemetry.md](pass-telemetry.md).

### 4.8 `POST /camera/set` → 200

Body: optional numeric `x`, `y`, `z` (blocks), `yaw`, `pitch` (degrees). Only
supplied fields change. All values must be finite; `|x|, |z| ≤ 30,000,000`,
`-2048 ≤ y ≤ 4096` (else 400 `bad_request`). `pitch` is clamped to
`[-90, 90]`; `yaw` is normalized to `[-180, 180)`. Requires a player in the
world (else 409 `conflict` `no player in world`). Applied directly on the
client thread: position, rotation, zero velocity and best-effort snap of
previous-tick interpolation fields; when an integrated server exists, an
authoritative server teleport to the same pose is scheduled
(`server_teleport_scheduled: true`).

Response: camera snapshot (`available: true`, `x`, `y`, `z`, `eye_y`, `yaw`,
`pitch`, `eye_x`, `eye_y_exact`, `eye_z`) plus `applied: true` and
`server_teleport_scheduled` (bool), plus the envelope.

### 4.9 `POST /world/state` → 200

Body: optional `time_of_day` (string matching `[A-Za-z0-9_ -]{1,32}`, e.g.
`day`, `noon`, `18000`) and/or `weather` (`clear`, `rain`, `thunder`,
case-insensitive, stored lowercase). Invalid values → 400 `bad_request`.
Requires an integrated single-player server (else 409 `conflict` `time/weather
control requires an integrated single-player server`). Schedules
`/time set <value>` and `/weather <value>` on the server thread; acceptance is
asynchronous (`accepted: true`). Response echoes `time_of_day` and `weather`
(null when omitted) plus `accepted: true`.

### 4.10 `POST /world/load` → 202 or 200

Body: `world_id` (required; pattern `[A-Za-z0-9 _().-]{1,64}`, matching a
directory under `saves/`). Invalid → 400 `bad_request`.

- Title/no-level state: calls `mc.createWorldOpenFlows().openWorld(worldId,
  onFailure)` and returns `202` with `{accepted: true, world_id, note:
  "world load is asynchronous; poll GET /status until ready=true"}`. A load
  failure is appended to `/errors` with source `world/load`.
- A world is already loaded with the same `level_name`: returns `200` with
  the world snapshot plus `already_loaded: true`, `accepted: true`.
- A different world is already loaded: `409` `conflict` (`a world is already
  loaded; use a fresh process launch with --world for isolated switching`).
  The mod never switches worlds inside a loaded session.

### 4.11 `POST /benchmark/start` → 202

Body:

| Field | Required | Default | Constraints |
|---|---|---|---|
| `scenario` | no | `static_terrain` | `[a-z0-9_]{1,40}`. |
| `warmup_ms` | no | `2000` | int `0..600000` (outside range → 400). |
| `duration_ms` | no | `10000` | int `500..3600000` (outside range → 400). |
| `options` | no | `{}` | JSON object; non-object values are treated as `{}`. |

Preconditions: player and level loaded (else 409 `conflict` `no world loaded;
load the isolated benchmark world before starting`); no other active job
(else 409 `conflict` `benchmark already active: <id>`).

Options applied at start (on the client thread, before the job is created):

- `options.camera` (object) → same fields/rules as `/camera/set`.
- `options.lod_distance` (int) → Voxy LOD distance, clamped to `1..128`
  (silently ignored if the Voxy setter is unavailable).
- `options.time_of_day`, `options.weather` → `/world/state` semantics; failures
  are recorded in `/errors` (`benchmark/world-state`) and do not abort the job.

Options used by scenarios (out-of-range values fall back to the default):

| Option | Default | Range | Used by |
|---|---|---|---|
| `degrees_per_second` | 90 | 1..1440 | `rotation_360` |
| `speed_blocks_per_sec` | 32 | 0.1..1000 | `high_speed_flight`, `terrain_streaming` |
| `velocity` (`{x,y,z}` blocks/s) | — | finite numbers | `high_speed_flight`, `terrain_streaming` (overrides speed/direction) |
| `lod_low` | 8 | 1..128 | `rapid_lod_changes`, `large_lod` |
| `lod_high` | 32 | 1..128 | `rapid_lod_changes` |
| `interval_ms` | 2000 | 50..60000 | `rapid_lod_changes` |

If `scenario == "large_lod"` and `options.lod_distance` is absent, the mod sets
Voxy LOD distance to `clamp(max(lod_low, 64), 128)` (64 sections by default).
At most 32 jobs are retained in memory; the oldest non-active job is evicted.

Response `202`: `{accepted: true, benchmark_id, state, scenario, warmup_ms,
duration_ms}` where `state` is `warming_up` if `warmup_ms > 0`, else
`measuring`.

### 4.12 `POST /benchmark/stop` → 202

No body fields. Stops the active job (measurement ends, job enters
`finalizing`, statistics are finalized asynchronously with
`ended_naturally: false`, then state becomes `stopped`). If no job is active:
409 `conflict` `no active benchmark`. Response `202`: `{accepted: true,
benchmark_id, note: "stopping/finalizing; poll GET /jobs/<id>"}`.

### 4.13 `POST /screenshot` → 200

Body: optional `name` (string, ≤ 64 chars; echoed as `requested_name`,
truncated to 64). `name` is informational only: the file is produced by the
vanilla screenshot facility (`Screenshot.grab(mc, false)` on the client
thread), which names files `screenshot-YYYY-MM-DD_HH.MM.SS.png` under
`<gameDir>/screenshots/`. The server records existing PNG names, triggers the
grab and polls the directory for up to 5 s (40 ms interval) for a new non-empty
PNG. It never accepts a path from the client.

Response `200`: `{accepted: true, file: "screenshots/<name>.png", bytes:
<size>}` plus `requested_name` when `name` was supplied. `file` is always
relative to `<gameDir>`. There is no HTTP file-download endpoint; local tools
copy the file from disk using the session's `game_dir`. If no new PNG appears
within 5 s → 409 `conflict` `screenshot file was not produced within
timeout`; if the client-thread task does not complete within 3 s → 500
`internal_error` (`TimeoutException`).

### 4.14 `POST /framebuffer/capture` → 200 (debug-only)

Capture of Minecraft's main Blaze3D render target (`mc.gameRenderer.mainRenderTarget()`)
using the vanilla `Screenshot.takeScreenshot(target, 1, callback)` facility,
which copies the target color texture through the OpenGL backend/`CommandEncoder`
into an image and writes it as PNG. This is the preferred visual-evidence path
in hidden-window/headless mode: it captures the rendered frame without a
visible window, without OS/desktop screenshots, and **without reading the
hidden window's default WGL back buffer with `glReadPixels`** — `FramebufferCapture.java`
records that an earlier direct back-buffer readback experiment crashed
`igxe2hpgicd64.dll+0x60058`. **Debug-only:** the GPU copy plus PNG decode/statistics
run on the capture path and perturb frame timing, so this must not be called
during clean benchmark runs.

Body:

| Field | Required | Default | Meaning |
|---|---|---|---|
| `name` | no | `capture_<epoch_ms>` | Base file name. Server-sanitized: characters outside `[A-Za-z0-9_.-]` become `_`, truncated to 64, and a leading `.` is prefixed with `capture`. It never escapes `<gameDir>/arcgl-captures/`. |
| `include_depth` | no | `false` | Accepted for forward compatibility. Default-depth readback is **not enabled in this slice**: the response reports `depth.captured: false` with a note pointing to `GET /voxy/depth` (currently disabled for driver safety); see §4.15) for Voxy depth-bounding contents. No depth PNG is produced. |

Behavior: the request submits a task to the Minecraft client thread, which
takes `mc.gameRenderer.mainRenderTarget()`, calls `Screenshot.takeScreenshot(target, 1, callback)`
and waits up to 8 s for the callback. The callback writes `<name>.png.tmp` and
moves it to `<gameDir>/arcgl-captures/<name>.png` (atomic replace), then the
HTTP worker decodes the PNG off-thread and computes statistics. Only one
capture may be pending at a time.

Response `200`:

| Field | Meaning |
|---|---|
| `accepted` | `true`. |
| `name` | Sanitized capture name. |
| `file` | Game-dir-relative PNG path, `arcgl-captures/<name>.png`. |
| `bytes` | Size of the PNG file in bytes. |
| `width`, `height` | Dimensions of the decoded PNG (main render target size, not necessarily the window size). |
| `sha256` | SHA-256 of the **PNG file bytes** (as produced by the Blaze3D screenshot encoder, so byte-exact comparisons depend on encoder determinism; compare pixels visually for rendering equivalence). |
| `source` | `"Minecraft main RenderTarget via Blaze3D Screenshot.takeScreenshot / OpenGL CommandEncoder.copyTextureToBuffer"`. |
| `framebuffer_stats` | Computed by decoding the PNG: `mean_red`, `mean_green`, `mean_blue` (0–255 scale), `non_black_fraction`, `opaque_fraction`, `unique_sampled_colors` (up to ~4096 sampled pixels), `non_black_ok` (`non_black_fraction > 0.01`). |
| `depth` | Always present: `{captured: false, note}`. `note` is `"not requested"` without `include_depth`, or `"default depth readback not enabled in this slice; use GET /voxy/depth for Voxy depth-bounding contents"` with `include_depth: true`. |

Errors: a capture already pending → 409 `conflict` (`a framebuffer capture is
already pending`); main render target or its color texture unavailable → 409
`conflict` (`main render target color texture unavailable`); captured PNG not
decodable → 409 `conflict` (`captured PNG could not be decoded`); no capture
completed within 8 s → 500 `internal_error` (`TimeoutException`); other
failures such as PNG I/O errors → 500 `internal_error` and recorded in
`/errors`. There is no HTTP file-download endpoint: local tools copy the PNG
from `<gameDir>` using `--game-dir` or the session's `game_dir`.

### 4.15 `GET /voxy/depth` → 200 (disabled for driver safety)

Status endpoint for the Voxy `depthBoundingBuffer` depth-texture readback.
It is a **GET** (no request body) routed on the client thread with an 8 s wait.
In the current build the readback is **disabled for driver safety**: it does
not touch Voxy internals or OpenGL textures and always returns (abridged; the
normal envelope fields `schema`, `session_id`, `timestamp_ms`, `monotonic_ms`
and `ok: true` are also present):

```json
{
  "ok": true,
  "available": false,
  "reason": "disabled for driver safety: glGetTexImage on Voxy depth target and back-buffer glReadPixels crashed igxe2hpgicd64.dll+0x60058 on driver 32.0.101.8991 during headless validation"
}
```

Reason: during headless validation on Intel driver `32.0.101.8991`, repeated
native crashes (`EXCEPTION_ACCESS_VIOLATION` in `igxe2hpgicd64.dll+0x60058`)
occurred when reading hidden-window back buffers / depth textures with
`glReadPixels` / `glGetTexImage`. The previous synchronous readback
implementation is kept in the source as an unused, disabled method
(`depthReadbackUnsafeDisabled`) and is not reachable through the HTTP API.
Consumers must treat `available: false` as "no depth data" (never as all-zero
or cleared depth) and rely on the main render-target capture (§4.14), Voxy
metadata/debug lines (§4.5) and native probes for depth-related evidence.

### 4.16 `POST /game/quit` → 202

Response `202`: `{accepted: true, note: "graceful Minecraft stop scheduled;
connection may close"}`. After the response is flushed, the server schedules
`Minecraft.stop()` on the client thread after 250 ms on a daemon thread
(`ArcGL-Diag-Quit`). On `CLIENT_STOPPING` the mod stops the HTTP server and
deletes the session file. End the session with this call before stopping
mock processes / cleaning up. `CLIENT_STOPPING` also drops pending pass/GPU
query state and deletes the mod's own query objects only when the original GL
context is still current (no GPU wait).

### 4.17 `GET /passes` → 200 (`arcgl.pass.status.v1`)

Live pass-profiling status and recent live-ring summary. Unlike most GET
endpoints this runs directly on the HTTP worker from volatile/copied state and
does **not** submit a task to the Minecraft client/render thread and performs no
GL calls. Fields: `mode` (`off|frame-only|pass-timing|pass-timing+counters`),
optional `mode_config_error`, `hooks_enabled`, `sample_every`, optional
`sample_every_config_error`, `method`, `available`, `reason`, `context_id`,
`query_stats` (`pass_timestamp_queries` with pool/in-flight/pending/submitted/
completed/dropped/invalid/resolved counters and `whole_frame_gpu`),
`hooks` (per pass: `status` `hooked|unavailable|version_gated_out`, `reason`,
`hook`, `lane`), `gaps` (explicit coverage gaps array), `counters_enabled`,
`counters_availability`, `last_counters` (latest CPU-side counter snapshot or
null), and `recent_summary` (an `arcgl.pass.summary.v1` over the bounded
8192-row live ring; no job, raw export not written for live data). In default
`frame-only` mode `available` is `false` with reason
`arcgl.passes.mode=frame-only: pass instrumentation disabled` while hook/gap
catalog coverage is still reported. See [pass-telemetry.md](pass-telemetry.md).

### 4.18 `GET /jobs/{id}/passes` → 200 (`arcgl.pass.summary.v1`)

`id` follows the same `[A-Za-z0-9_-]{1,80}` validation as `GET /jobs/{id}`
(invalid → 400 `bad_request`; unknown id → 404 `not_found` `unknown job id`).
If the job exists but has not been finalized yet → 409 `conflict`
(`job is not finalized yet`). Returns the exact pass summary object attached at
`result.passes` of `GET /jobs/{id}`:

- Top-level: `benchmark_id`, `scenario_id`, `mode`, `sample_every`, `available`,
  `reason`, `method`, `sample_count` (pass interval rows), `frames_observed`,
  `frame_samples_in_job`, `frames_with_resolved_gpu`,
  `rows_dropped_buffer_full`, `context_ids`, `query_stats`, optional `counters`
  (counters mode), `passes`, `coverage`, `residuals`, `overhead`, `raw_export`.
- `passes[]`: all 17 catalog passes with `pass`, `pass_id`, `category`, `lane`,
  `hook`, `description`, `inclusive: true`, `hook_status`, `hook_reason`,
  `observed`, `samples`, `frames_observed`, `invocations_per_frame_mean`,
  `gpu_ms`, `cpu_wall_ms`, `exclusive_gpu_ms`, `exclusive_cpu_wall_ms` (stats
  `{min, median, p95, p99, max, mean, samples}` in ms, or `null` when no
  samples — never fabricated zero), `parents_observed`, `coverage_reason`,
  `exclusive_semantics`.
- `coverage`: `passes_instrumented`, `passes_observed`,
  `passes_not_observed` (`{pass, hook_status, reason}`), `passes_unavailable`,
  and `gaps` (explicit uninstrumented surfaces: Voxy GPU statistics/indirect
  counts, worker-thread geometry ingest, Iris deferred translucency, outside
  frame hook, one-off compile/alloc).
- `residuals`: formulas, `frames_analyzed`, `frames_with_resolved_frame_gpu`,
  `frame_cpu_ms`, `unattributed_frame_cpu_ms`, `frame_gpu_ms`,
  `unattributed_frame_gpu_ms`, negative residual counts and
  `clamped_exclusive_components`. Exclusive values subtract direct children's
  inclusive intervals per frame/parent instance and clamp at zero; nested
  durations are never added as exclusive. The frame residual includes non-Voxy
  engine work and uninstrumented Voxy work.
- `raw_export`: `{written, jsonl, csv, rows, counter_rows, jsonl_bytes,
  csv_bytes}` with relative filenames only, or `{written: false, reason}`. Raw
  files (when pass mode is active and rows/counter rows exist) are written once
  on the finalization worker to `<gameDir>/arcgl-passes/<benchmark_id>.jsonl`
  and `.csv`; never per frame and never with absolute paths in the response.
- `overhead`: `{measured: false, label: "...validate on B580..."}` in this
  build; pass mode overhead has not yet been measured on B580 hardware.

When profiling is disabled (`off`, `frame-only`, or
`arcgl.diag.disableGpuQueries=true`), a summary is still attached with
`available: false`, a `reason`, `passes` entries with `observed: false`, null
stats and hook/gap coverage. Raw formats:
`arcgl.pass.meta.v1` (first JSONL line with benchmark/mode/query stats/hooks/
gaps), `arcgl.pass.sample.v1` per pass interval row (`frame_id`,
`frame_sample_index`, `benchmark_id`, `scenario_id`, `phase_id`, `phase`,
`context_id`, `pass`, `pass_id`, `parent_pass`, `parent_instance`, `instance`,
`depth`, `gpu_ns`, `cpu_wall_ns`, `frame_period_ns`, `frame_cpu_ns`,
`frame_gpu_ns`), and optional `arcgl.pass.counters.v1` per sampled frame.
CSV columns are listed in [pass-telemetry.md](pass-telemetry.md#74-raw-export-end-of-run-only).
The analyzer `tools/analyze_passes.py` reads these raw files and writes schema
`arcgl.pass.analysis.v1` (coverage, dropped/invalid counters, ranked exclusive
costs with deterministic bootstrap 95% CI and unexplained residuals).

## 5. Benchmark job state machine and result schema

```mermaid
stateDiagram-v2
    [*] --> warming_up: POST /benchmark/start (warmup_ms > 0)
    [*] --> measuring: POST /benchmark/start (warmup_ms == 0)
    warming_up --> measuring: elapsed >= warmup_ms
    measuring --> finalizing: elapsed >= warmup_ms + duration_ms (natural end)
    warming_up --> finalizing: POST /benchmark/stop
    measuring --> finalizing: POST /benchmark/stop
    finalizing --> completed: stats finalized (natural end)
    finalizing --> stopped: stats finalized (stop requested)
    finalizing --> failed: finalization exception
    completed --> [*]
    stopped --> [*]
    failed --> [*]
```

- Only one job may be `warming_up`/`measuring`/`finalizing` at a time.
- Both warmup and measurement count from job start (`elapsed >= warmup_ms`
  switches to `measuring`; `elapsed >= warmup_ms + duration_ms` ends it).
  Frames are recorded only while `state == "measuring"`; the frame that
  crosses the warmup boundary is recorded.
- On natural end or stop, `finalizing` is entered synchronously (a second
  stop/natural-end call is a no-op), the measured end timestamp and camera
  snapshot are taken, samples are copied, `active` is cleared and statistics
  plus a `GET /voxy` snapshot are computed on a `CompletableFuture` worker.
  Polling `GET /jobs/{id}` while `finalizing` returns `result: null` with
  `elapsed_ms` frozen; once finished, `state` becomes `completed` or
  `stopped` and `result` is attached. Any exception results in `failed` with
  `error` set.
- `POST /benchmark/stop` returns as soon as the job is `finalizing`; clients
  must poll until a terminal state (`completed`, `stopped`, `failed`).
- Sample caps: 262,144 frame samples (excess counted in
  `frames_dropped_buffer_full`, newer frames still end the job on time) and
  32,768 accepted GPU samples. Pass profiling caps live ring at 8192 rows, job
  pass rows at 16384 (`rows_dropped_buffer_full`), counter snapshots at 4096
  rows and query state at 512 objects / 16 captures / 48 markers per sampled
  frame. Raw pass buffers are released after finalization; only summaries stay
  in memory for retained jobs.
- Finalization collects already-available GPU/pass query results
  non-blockingly before snapshotting; queries still in flight are counted
  pending and are never waited for. In-flight warmup/previous-run results that
  resolve later are rejected by originating ids and cannot enter a new job.

### 5.1 Result object (`arcgl.benchmark.result.v1`)

| Field | Meaning |
|---|---|
| `schema` | `arcgl.benchmark.result.v1`. |
| `benchmark_id`, `scenario`, `warmup_ms`, `requested_duration_ms` | Job identity/timings. |
| `measured_elapsed_ms` | `(measuredEndNs - startNs) / 1e6`: warmup + measurement wall time. |
| `frames` | Number of frame periods captured during measurement. |
| `frames_dropped_buffer_full` | Frames not stored because the 262,144 cap was hit. |
| `ended_naturally` | `false` when stopped via `/benchmark/stop`. |
| `avg_fps` | `1e9 / mean(frame periods in ns)`, or null with no samples. |
| `median_fps` | `1e9 / p50(frame period)`. |
| `low_1pct_fps` | `1e9 / mean(slowest max(1, ceil(0.01 × N)) frame periods)`. |
| `low_0_1pct_fps` | `1e9 / mean(slowest max(1, ceil(0.001 × N)) frame periods)`. |
| `frame_time_ms` | `{avg, median, p95, p99, p999, min, max}` in ms (null with no samples). |
| `render_cpu_ms` | Same statistics for render-thread `renderFrame` duration (HEAD→RETURN) of measured frames. |
| `gpu_time_ms` | `{available, samples, avg_ms, p50_ms, p95_ms, p99_ms, method, attribution, pending_at_end, invalid, frame_queries_issued, dropped_buffer_full?}`; when no accepted GPU samples: `available: false`, numeric fields null, `reason` = current GPU timer reason; `method` = `"asynchronous GL_TIME_ELAPSED query pool around Minecraft.renderFrame; no glFinish"`. `attribution` states samples are matched by originating `frame_id/benchmark_id/phase_id/context_id`; warmup/live/previous-run samples are excluded by originating ids, not completion time. `pending_at_end` counts issued frame queries still unresolved at snapshot (never waited for); `invalid` counts invalid duration results. |
| `passes` | Per-run pass profiling summary (`arcgl.pass.summary.v1`, same object as `GET /jobs/{id}/passes`; see §4.18 and [pass-telemetry.md](pass-telemetry.md)). Always present; `available:false` + reason when profiling mode is `off`/`frame-only` or GPU queries are disabled. |
| `camera_start`, `camera_end` | Camera snapshots at start and at measurement end. |
| `options` | Copy of the request options object. |
| `lod_toggles` | Successful LOD distance changes (`rapid_lod_changes`). |
| `voxy` | Voxy inspection snapshot collected during finalization. |

Statistics definitions (`StatsUtil`): percentiles use linear interpolation on
the ascending-sorted samples (`pos = q × (N − 1)`, interpolate floor/ceil).
`avg_fps` equals `N / sum(intervals)` (mean FPS over the measured frames) and
is the same definition used in [benchmarking.md](benchmarking.md). Frame
periods are monotonic times between consecutive `Minecraft.renderFrame`
entries, so they include presentation/loop wait (VSync or frame cap), not
pure GPU execution. `gpu_time_ms` is measured by asynchronous
`GL_TIME_ELAPSED` queries and may contain fewer samples than `frames` because
results lag until the next frame begin and in-flight queries are not waited
for at finalization.

## 6. Local CLI (`tools/arcgl_diag.py`)

Standard-library Python 3.13 client. Global options must precede the command.

```
python tools/arcgl_diag.py [--host 127.0.0.1] [--port PORT] [--session PATH]
    [--token-file PATH] [--game-dir DIR] [--timeout SECONDS] [--json-out PATH] <command> ...
```

- `--host`: `127.0.0.1`, `::1` or `localhost` only; anything else is rejected
  with exit code 4 before any network request.
- Port precedence: `--port` → `ARCGL_DIAG_PORT` → session `port` → `8765`.
- Session path: `--session` (must exist) → `ARCGL_DIAG_SESSION` →
  `--game-dir/<session file>` / `ARCGL_DIAG_GAME_DIR/<session file>` →
  `./arcgl-diagnostics-session.json`. Unknown session schema is rejected (4).
- Token precedence: `--token-file` → `ARCGL_DIAG_TOKEN` → session `token`.
  The token is never printed, logged, or written to `--json-out`.
- `--timeout`: per-request HTTP timeout (default 10 s). `benchmark wait` and
  `benchmark run` accept a separate `--timeout` after the subcommand for the
  total wait budget (`wait` default 300 s; `run` default warmup + duration +
  60 s). `--poll-interval` defaults to 0.25 s.
- `benchmark run` prints the final job object (`state` plus `result`).

| Command | Request |
|---|---|
| `status`, `hardware`, `metrics`, `rendering`, `voxy`, `errors` | `GET /<command>` |
| `job ID` | `GET /jobs/ID` |
| `camera [--x X] [--y Y] [--z Z] [--yaw DEG] [--pitch DEG]` | `POST /camera/set` (at least one field required) |
| `world-state [--time VALUE] [--weather {clear,rain,thunder}]` | `POST /world/state` (at least one required) |
| `world-load WORLD_ID` | `POST /world/load` |
| `screenshot [--name NAME] [--out FILE]` | `POST /screenshot`; with `--out`, copies `<game-dir>/<file>` to `FILE` after validating that the relative path cannot escape the game directory |
| `capture [--name NAME] [--depth] [--out FILE]` | `POST /framebuffer/capture` (`include_depth` with `--depth`, which currently returns `depth.captured: false` plus a note); with `--out`, copies the PNG from `<game-dir>/arcgl-captures/` with the same path-escape checks |
| `voxy-depth` | `GET /voxy/depth` (currently returns `available: false` with a driver-safety reason; no readback is performed) |
| `benchmark start --scenario NAME --duration-ms MS --warmup-ms MS [--options JSON]` | `POST /benchmark/start` |
| `benchmark wait ID [--timeout SECONDS] [--poll-interval SECONDS]` | polls `GET /jobs/ID` until `completed`/`stopped`/`failed` or timeout |
| `benchmark run --scenario NAME --duration-ms MS --warmup-ms MS [--options JSON] [--timeout SECONDS]` | start + wait; prints final job |
| `stop` | `POST /benchmark/stop` |
| `quit` | `POST /game/quit` |

Exit codes: `0` success; `2` HTTP/API error (non-2xx, `ok:false`, invalid JSON
response, failed/stopped job, wait timeout, screenshot copy failure); `3`
connection failure (refused, reset, timeout); `4` invalid arguments or local
configuration (non-loopback host, bad port/timeout, missing/invalid
session/token, bad JSON `--options`). On API errors the error body (when JSON)
is written to `--json-out` if requested. `benchmark wait`/`run` print the last
job even when exiting 2 for `stopped`/`failed`/timeout.

Pass profiling endpoints (`GET /passes`, `GET /jobs/{id}/passes`) are not
wrapped as CLI subcommands in this version; use the authenticated local HTTP
contract (§4.17, §4.18) or analyze the raw JSONL/CSV files written under
`<gameDir>/arcgl-passes/` with `tools/analyze_passes.py` (schema
`arcgl.pass.analysis.v1`, see [pass-telemetry.md](pass-telemetry.md)). The
existing CLI commands and `result` fields remain backwards compatible.

## 7. curl and PowerShell examples

All examples read the bearer token from the session file or an environment
variable; never paste a literal token into scripts, logs, issues or shell
history files.

PowerShell 7 / Windows PowerShell 5.1:

```powershell
$sessionPath = Join-Path $env:APPDATA 'PrismLauncher\instances\ArcGL Lab\minecraft\arcgl-diagnostics-session.json'
$session = Get-Content -Raw -LiteralPath $sessionPath | ConvertFrom-Json
$env:ARCGL_DIAG_TOKEN = $session.token          # process-scoped; do not print it
$base = "http://127.0.0.1:$($session.port)"
$headers = @{ Authorization = "Bearer $env:ARCGL_DIAG_TOKEN" }

Invoke-RestMethod -Uri "$base/status" -Headers $headers | ConvertTo-Json -Depth 6
Invoke-RestMethod -Uri "$base/hardware" -Headers $headers | ConvertTo-Json -Depth 6

$camera = @{ x = 8.5; y = 70.0; z = 8.5; yaw = 90.0; pitch = -10.0 } | ConvertTo-Json
Invoke-RestMethod -Method Post -Uri "$base/camera/set" -Headers $headers -ContentType 'application/json' -Body $camera

# Debug-only OpenGL evidence (PNG lands under <gameDir>/arcgl-captures/); never during clean benchmark runs.
$cap = @{ name = 'headless_check' } | ConvertTo-Json
Invoke-RestMethod -Method Post -Uri "$base/framebuffer/capture" -Headers $headers -ContentType 'application/json' -Body $cap | ConvertTo-Json -Depth 6
Invoke-RestMethod -Uri "$base/voxy/depth" -Headers $headers | ConvertTo-Json -Depth 6   # available:false + driver-safety reason in this build

$bench = @{ scenario = 'rotation_360'; warmup_ms = 2000; duration_ms = 10000; options = @{ degrees_per_second = 90 } } | ConvertTo-Json -Depth 4
$started = Invoke-RestMethod -Method Post -Uri "$base/benchmark/start" -Headers $headers -ContentType 'application/json' -Body $bench
do {
    Start-Sleep -Milliseconds 250
    $job = Invoke-RestMethod -Uri "$base/jobs/$($started.benchmark_id)" -Headers $headers
} while ($job.state -notin @('completed', 'stopped', 'failed'))
$job | ConvertTo-Json -Depth 8

Invoke-RestMethod -Method Post -Uri "$base/game/quit" -Headers $headers -ContentType 'application/json' -Body '{}'
Remove-Item Env:\ARCGL_DIAG_TOKEN
```

curl (Git Bash, WSL or Windows `curl.exe`; `$ARCGL_DIAG_SESSION` points to the
session file, `jq` optional):

```bash
# Derive token and port from the session file without echoing the token.
ARCGL_DIAG_TOKEN="$(python -c 'import json,sys; print(json.load(open(sys.argv[1]))["token"])' "$ARCGL_DIAG_SESSION")"
ARCGL_DIAG_PORT="$(python -c 'import json,sys; print(json.load(open(sys.argv[1]))["port"])' "$ARCGL_DIAG_SESSION")"
BASE="http://127.0.0.1:${ARCGL_DIAG_PORT}"

curl -sS -H "Authorization: Bearer $ARCGL_DIAG_TOKEN" "$BASE/status"
curl -sS -H "Authorization: Bearer $ARCGL_DIAG_TOKEN" -H "Content-Type: application/json" \
  -d '{"scenario":"static_terrain","warmup_ms":2000,"duration_ms":10000}' "$BASE/benchmark/start"
curl -sS -H "Authorization: Bearer $ARCGL_DIAG_TOKEN" "$BASE/jobs/<benchmark_id>"
curl -sS -H "Authorization: Bearer $ARCGL_DIAG_TOKEN" -H "Content-Type: application/json" -d '{"name":"headless_check"}' "$BASE/framebuffer/capture"
curl -sS -H "Authorization: Bearer $ARCGL_DIAG_TOKEN" "$BASE/voxy/depth"
curl -sS -H "Authorization: Bearer $ARCGL_DIAG_TOKEN" -H "Content-Type: application/json" -d '{}' "$BASE/benchmark/stop"
curl -sS -H "Authorization: Bearer $ARCGL_DIAG_TOKEN" -H "Content-Type: application/json" -d '{}' "$BASE/game/quit"
unset ARCGL_DIAG_TOKEN
```

With the helper CLI instead (reads the session file, token never shown):

```powershell
python tools/arcgl_diag.py --session "$sessionPath" status
python tools/arcgl_diag.py --session "$sessionPath" --json-out reports/local/run.json `
  benchmark run --scenario static_terrain --duration-ms 10000 --warmup-ms 2000
python tools/arcgl_diag.py --session "$sessionPath" screenshot --out reports/local/screenshots/shot.png
python tools/arcgl_diag.py --session "$sessionPath" quit
```

## 8. Security boundaries

- **Loopback only:** the listener binds `127.0.0.1`; non-loopback hosts are
  rejected by the CLI before connecting. Do not port-forward, reverse-proxy
  or expose the port beyond the local machine.
- **Per-session authentication:** every routed request requires the session
  bearer token; comparison is constant-time; tokens are generated from
  `SecureRandom` unless explicitly overridden. The session file is a local
  secret (mode is the user's default file permissions); it is deleted on
  graceful shutdown and must be removed/ignored after a crash.
- **No CORS / no browser UI:** responses carry no CORS headers; there is no
  HTML or static file serving endpoint. A web page cannot read responses
  cross-origin without the token.
- **Narrow mutation surface:** the API cannot execute shell commands, read or
  write arbitrary files, send arbitrary raw OpenGL calls, or download files.
  World load accepts only a validated save name; world state accepts only a
  validated time string and `clear|rain|thunder`; camera values are finite and
  bounded; screenshots are written only by vanilla `Screenshot.grab` to
  `<gameDir>/screenshots/` and the response path is generated by the server
  (`name` is informational only). Debug captures write only to
  `<gameDir>/arcgl-captures/` with server-sanitized names (no path separators or
  `..` survive sanitization) and return game-dir-relative paths; local clients
  must reject absolute paths and traversal (the CLI does). `GET /voxy/depth`
  currently returns only `available: false` and a driver-safety reason; it
  exposes no texture data or paths. No remote URLs or credentials are accepted.
- **Debug-only GL capture is not free; unsafe readbacks are disabled:**
  `/framebuffer/capture` copies the main render-target color texture through
  Blaze3D/OpenGL into a buffer, encodes/decodes a PNG and computes statistics;
  it perturbs frame timing and must be excluded from clean benchmark windows
  and repeated performance samples. The capture path deliberately avoids
  `glReadPixels` on the hidden window's default WGL back buffer and
  `glGetTexImage` on the Voxy depth target: on driver `32.0.101.8991` those
  readbacks crashed `igxe2hpgicd64.dll+0x60058` during headless validation.
  `GET /voxy/depth` therefore performs no readback and reports
  `available: false` with that reason (§4.15).
- **Bounded resources:** 16 KiB headers, 64 KiB bodies, 256-char paths, 5 s
  socket timeout, 32 retained jobs, 262,144/32,768 benchmark samples, 256
  error entries, 512 deduplicated debug messages, 8192/4096 telemetry ring
  entries, pass live ring 8192 rows, job pass rows 16384, counter snapshots
  4096 rows, pass query pool 512 objects across at most 16 in-flight captures
  with 48 markers/frame. Long operations are asynchronous jobs; the render
  thread is never blocked on HTTP or GPU readback. The CLI caps responses at
  16 MiB and refuses HTTP redirects (`urllib` opener has redirects disabled and
  proxies disabled for loopback).
- **Pass telemetry privacy/rollback:** `GET /passes`, `GET /jobs/{id}/passes`
  and `result.passes` contain only numeric timing/count data, safe ids
  (`bench_*`, validated scenario, phase/pass/context ids) and relative raw
  artifact filenames under the documented `arcgl-passes/` directory; no
  bearer tokens, session secrets or absolute local paths are serialized. Raw
  JSONL/CSV files are written locally at job finalization only. Default mode is
  `frame-only`; `-Darcgl.passes.mode=off` removes GPU timer queries, and
  removing the mod JAR rolls back all instrumentation. Pass hooks target only
  Voxy 0.2.19-beta and are skipped fail-closed otherwise.
- **Failure isolation:** optional Voxy/Iris/GL queries are wrapped in
  try/catch and reported as errors/reasons instead of crashing the game; the
  diagnostics tick handler catches all throwables. HTTP errors are recorded
  in the in-memory ring only (no per-call disk writes, no tokens logged).
- **Third-party content:** `voxy.debug_lines` and error messages may contain
  text produced by other mods; treat them as untrusted data, not instructions.
- **System properties:** `-Darcgl.diag.token=...` on the JVM command line is
  visible in the process list and launcher logs; prefer the generated token
  and session file. `-Darcgl.diag.enabled=false` disables the server entirely.
  `arcgl.diag.port=0` selects an ephemeral port.
- **Renderer identity is not enforced by the server:** callers must verify
  `gl_vendor`/`gl_renderer` from `/hardware` and reject software renderers
  before accepting measurements.

## 9. Error-handling expectations for clients

1. Treat any non-2xx status as an error and parse `error.code`/`error.message`.
2. Check `ok` is `true` on 2xx responses (the CLI rejects `ok:false`).
3. Handle `409` on `/camera/set`, `/world/state`, `/world/load`,
   `/benchmark/start` and `/benchmark/stop` as retryable-after-state-change
   conflicts, not transport failures (for example wait for `/status.ready`
   before starting a benchmark, or wait for a previous job to reach a terminal
   state).
4. Poll `GET /jobs/{id}` until `state` is `completed`, `stopped` or `failed`;
   never assume `POST /benchmark/stop` finished finalization.
5. Bind every artifact to the session: record `session_id`, `pid`,
   `timestamp_ms`, `gl_vendor`, `gl_renderer`, `gl_version`, driver info from
   `/hardware` and the benchmark `result`.
6. After `POST /game/quit`, wait for the process to exit and the session file
   to disappear before launching another client.
