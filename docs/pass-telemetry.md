# Frame-Correlated Per-Pass Profiling (Voxy)

ArcGL Diagnostics extends the existing frame telemetry and benchmark job model
with **frame-correlated, per-pass profiling of Voxy 0.2.19-beta** on the
render thread. It keeps the headless harness and existing endpoints intact:
frame periods, render-thread CPU duration and the asynchronous whole-frame
`GL_TIME_ELAPSED` query pool continue to work as before, and benchmark jobs now
carry a `passes` summary plus bounded raw JSONL/CSV written once at
finalization.

> **Status / validation boundary:** the mod and synthetic tests build and pass
> on this branch, but this agent did **not** launch Minecraft, Prism, PresentMon
> or GPU hardware tests. Hook descriptors and Mixin targets were verified
> read-only against the installed `voxy-0.2.19-beta.jar` bytecode, and the
> Mixin gate/plugin builds into the mod JAR. Actual in-game hook application
> and overhead characterization must be validated serially on the B580 by the
> hardware-validation owner before pass numbers are used for performance
> decisions.

---

## 1. Profiling modes and configuration

System properties are read when `PassTelemetry` is initialized (client start);
change them per launch in the isolated instance and restart. The default keeps
the previous behavior (`frame-only`).

| Property | Values | Default | Effect |
|---|---|---|---|
| `-Darcgl.passes.mode=` | `off`, `frame-only`, `pass-timing`, `pass-timing+counters` | `frame-only` | `off`: no GPU timer queries and no pass markers (frame period / render CPU still recorded; `gpu_time_ms.available=false`, reason `disabled by arcgl.passes.mode=off`). `frame-only`: existing whole-frame asynchronous `GL_TIME_ELAPSED` query pool only. `pass-timing`: adds per-pass `GL_TIMESTAMP` markers on sampled frames. `pass-timing+counters`: same plus CPU-side Voxy queue/geometry counter snapshots at sampled frame end (no GPU readback). Invalid values fall back to `frame-only` and are reported as `mode_config_error`. |
| `-Darcgl.passes.sample_every=N` | integer `1..1000` | `4` | Capture only frames where `frame_id % N == 0` (whole-frame GPU timing is unchanged and still runs every frame it can). Invalid values fall back to `4` and are reported as `sample_every_config_error`. |
| `-Darcgl.diag.disableGpuQueries=true` | boolean | `false` | Existing override; disables whole-frame and pass GPU queries (`passes.available=false`, reason `disabled by arcgl.diag.disableGpuQueries`). |

In `off` and `frame-only` the injected hook methods only execute a static final
boolean check (`PassTelemetry.HOOKS_ENABLED == false`) and return; no GL calls,
no allocations and no query pool are created. In pass modes the Mixin hooks are
already applied but `PassTelemetry.enter/exit` return immediately on frames that
are not sampled (`activeSlot < 0`).

`pass-timing+counters` counters are CPU-observable snapshots obtained via cached
reflection at sampled frame end: `voxy_present`, `active_sections`,
`geometry_section_count`, `geometry_max_section_count`, `geometry_used_bytes`,
`geometry_capacity_bytes`, `node_manager_has_work`, `render_gen_tasks`,
`model_processing`, `model_queues_empty`, `viewport_frame_id`, `viewport_width`,
`viewport_height`. Unavailable stays `null`, never `0`. Voxy's own
`RenderStatistics` / `GPUTiming` paths are **never enabled** (they add GPU
download/statistics work and would perturb timing).

---

## 2. Frame-correlated attribution (fixing delayed sample misattribution)

The earlier implementation forwarded a resolved GPU duration to whichever
benchmark job was `measuring` at *completion* time. With asynchronous queries a
sample from warmup or from a previous run could resolve during the next run's
measurement window and be attributed to the wrong run.

Now every frame captures an attribution identity at `Minecraft.renderFrame`
begin and refines it at frame end:

- `frame_id`: monotonic render-thread frame counter (`long`, starts at 1).
- `benchmark_id`: job id (`bench_...`) or `null` when live.
- `scenario_id`: job scenario (e.g. `static_terrain`) or `null`.
- `phase_id` + `phase`: globally unique phase ids assigned per job
  (`warmup` and `measure`); live frames use `phase_id=0`, `phase="live"`.
  The frame that crosses the warmup boundary is recorded as the first
  measuring frame, and its pending whole-frame GPU slot and pass capture are
  updated to the measuring phase id before they can resolve.
- `context_id`: OpenGL context identity derived from GLFW's current context
  handle mapped to a sequential integer (`ctx 1, 2, ...`; `0` when no context).
  Raw native handles are not exposed.

Every pending whole-frame `GL_TIME_ELAPSED` slot and every pending pass capture
copies those ids. When a result later becomes available:

- Whole-frame GPU: `BenchmarkManager.onGpuSample` accepts a sample only if its
  originating `benchmark_id` maps to that same job, `phase == "measure"`,
  `phase_id == job.measurePhaseId`, scenario matches, the originating frame was
  actually recorded (`sampleIndex >= 0`) and the job is still measuring. The
  sample is stored by the originating `sampleIndex` (`gpuByFrame[sampleIndex]`)
  so frame period, frame CPU duration and whole-frame GPU time are paired for
  the same frame. Warmup, live, previous-run, finalized-job and other-scenario
  samples are rejected by id (counted in `whole_frame_gpu.ignored_not_measure`).
- Pass rows: routed with the originating `benchmark_id`, `scenario_id`,
  `phase_id`, `context_id`, `frame_id`, `sample_index`, frame period/CPU and
  pass hierarchy. Only rows matching the active measuring job phase are stored
  in the job's bounded pass buffer; live samples go only to the `/passes`
  ring.
- In-flight results are harvested non-blockingly before job finalization;
  queries still pending when the job snapshots are counted
  (`gpu_time_ms.pending_at_end`, `pass_timestamp_queries.pending_frames`) and
  never waited for. Late results after finalization are ignored.

`result.gpu_time_ms` keeps its existing fields and adds:

- `attribution`: `"matched by originating frame_id/benchmark_id/phase_id/context_id; ..."`
- `pending_at_end`, `invalid`, `frame_queries_issued`, optional `dropped_buffer_full`.

---

## 3. Query and threading design

**Pass markers use `GL_TIMESTAMP` timestamp queries (`glQueryCounter`), not
nested `GL_TIME_ELAPSED` queries.** The existing whole-frame `GL_TIME_ELAPSED`
query stays active across `renderFrame`; timestamp queries are a separate query
target and are only issued at pass hook boundaries on the render thread. No
`glBeginQuery(GL_TIME_ELAPSED)` is ever nested, and Voxy's `GPUTiming` / Iris /
any other application query objects are never read, bound or modified.

Per GL context (reset on context identity change):

- **Pool:** 512 `GL_TIMESTAMP` query objects created lazily with `glGenQueries`
  on first marker of a sampled frame; free-list allocation; ids recycled only
  after their result was read (or abandoned with the context on context loss).
- **Bounded in-flight FIFO:** up to 16 sampled frames (captures) pending at
  once, up to **48 markers per frame**. Captures are resolved oldest-first;
  markers of a frame are only resolved when every query of that frame reports
  `GL_QUERY_RESULT_AVAILABLE != 0`.
- **Cap behavior:** if the marker cap, query pool or pending-frame cap is
  reached, sampling of that frame is dropped and counted (`dropped_marker_cap`,
  `dropped_pool_exhausted`, `dropped_frames_inflight_limit`); the render thread
  never stalls. If a capture is dropped/overflowed after queries were issued,
  its queries are still drained when available and recycled, and counted in
  `dropped_queries` / `dropped_frames`.
- **No blocking operations:** results are read only after
  `GL_QUERY_RESULT_AVAILABLE`; there is no blocking wait, no `glFinish`, no
  `glGetError` (never consumes application error state), no GPU buffer/texture
  readback and no per-frame disk I/O. Collection happens at `renderFrame` begin
  (and once, non-blocking, when a job finalizes).
- **Sampling:** `SAMPLE_EVERY` (default 4) spreads marker work over frames;
  raw data is never flushed per frame. Memory is bounded: live ring 8192 rows,
  job buffer 98304 rows, counter snapshots 4096 rows, plus the fixed 16-capture
  queue; raw buffers are copied to the finalization worker and released.
- **Intervals:** every pass interval is assembled from a START marker (`HEAD`
  of the hooked method) and an END marker (`RETURN` of the same invocation).
  Markers are paired by pass id with a per-frame open-interval stack; the
  parent pass and parent instance are recorded from the innermost active pass
  at START. Unmatched starts/ends (for example an exception inside a pass),
  negative intervals or intervals over 60 s are counted as `invalid_samples`
  and skipped; valid sibling intervals still resolve.
- **CPU time:** each marker also records `System.nanoTime()` at the hook
  boundary, giving `cpu_wall_ns` = inclusive render-thread wall duration between
  HEAD and RETURN (includes nested child CPU time). It is reported separately
  from GPU elapsed time (`gpu_ns`).
- **Context / world / shutdown lifetime:** on a GL context identity change or
  context loss (`glfwGetCurrentContext()` changes), active and pending captures
  of the old context are dropped without GL calls (`dropped_context_change`),
  the old pool is abandoned (never queried from another context) and a fresh
  pool is created lazily for the new context. Voxy world shutdown removes the
  pass calls (hooks simply stop firing); pending captures still resolve at
  subsequent frames or are counted pending at finalization. On
  `CLIENT_STOPPING`, pending captures are dropped and our own query objects are
  deleted only if the original GL context is still current; no GPU wait occurs.
- **Tracking counters:** `submitted_markers`, `completed_markers`,
  `dropped_queries`, `invalid_samples`, `resolved_samples`, `sampled_frames`,
  `empty_frames`, `submitted_frames`, `resolved_frames`, `dropped_frames`,
  `dropped_frames_inflight_limit`, `dropped_marker_cap`,
  `dropped_pool_exhausted`, `dropped_context_change`, `dropped_disabled`,
  `context_changes`, `in_flight_queries`, `pending_frames`; whole-frame pool
  counters `submitted`, `completed`, `dropped_busy_slot`,
  `dropped_context_change`, `invalid`, `ignored_not_measure`, `pending_slots`.
  All are exposed under `query_stats` in `/passes`, job `passes` summaries and
  raw JSONL meta (session-scoped snapshot at finalization).

---

## 4. Pass hooks and coverage (Voxy 0.2.19-beta)

All Voxy hooks live in a **separate client Mixin config**
(`arcgl_voxy_passes.mixins.json`, `required: false`) with plugin
`VoxyPassMixinPlugin`. The plugin checks `FabricLoader` for Voxy id `voxy`
version exactly **`0.2.19-beta`** and verifies every required target method
descriptor in the target class-file bytes with ASM **before** applying a mixin.
If Voxy is absent, another version, or any method is missing/renamed, the
affected mixin is skipped (fail-closed, no crash) and runtime reporting marks
the passes `version_gated_out`/`unavailable` with a reason. `postApply` records
`arcgl.passes.gate.<Mixin>` in JVM properties so `VoxyHookGate` only reports
`hooked` for groups actually applied, and also re-verifies version/methods by
reflection. Target classes/methods were read-only inspected from the installed
JAR with `javap`; no Voxy code is copied or embedded.

| ID | Pass | Hook boundary (actual Voxy call site) | Observed parent / notes |
|---:|---|---|---|
| 1 | `voxy.viewport_setup` | `VoxyRenderSystem.setupViewport(...)` HEAD/RETURN | Top-level sibling; projection/model-view/camera/frustum update + depth-bounds resize/clear-on-resize. Called before `renderOpaque` from Sodium CUTOUT hook (or applied from Iris captured viewport parameters). |
| 2 | `voxy.render_system` | `VoxyRenderSystem.renderOpaque(Viewport,int,int)` HEAD/RETURN | Top-level inclusive Voxy work: pre-setup, bounds/depth setup, pipeline, post-work/state restore. |
| 3 | `voxy.bounds_render` | `BoundRenderer.render(Viewport, IBoundStore)` HEAD/RETURN | Child of `render_system` when the streamed bound-store path executes. |
| 4 | `voxy.depth_clear` | `DepthFramebuffer.clear(float)` HEAD/RETURN | Actual named depth clear (the #656 DSA path); observed parent is `bounds_render`, `render_system` or `viewport_setup` (resize-on-update clear) depending on branch. |
| 5 | `voxy.pipeline` | `AbstractRenderPipeline.runPipeline(Viewport,int,int,int,int)` HEAD/RETURN | Child of `render_system`; inclusive of all pipeline sub-passes below. |
| 6 | `voxy.depth_stencil_setup` | `AbstractRenderPipeline.initDepthStencil(int×6)` HEAD/RETURN | Child of `pipeline`; depth/stencil target clear + setup blit. |
| 7 | `voxy.opaque_terrain` | `MDICSectionRenderer.renderOpaque(MDICViewport)` HEAD/RETURN | Child of `pipeline`; uniform upload + opaque indirect terrain draw. |
| 8 | `voxy.hiz_build` | `HiZBuffer.buildMipChain(int,int,int)` HEAD/RETURN | Child of `pipeline`; hierarchical depth pyramid build. |
| 9 | `voxy.node_update` | `AsyncNodeManager.tick(GlBuffer, NodeCleaner)` HEAD/RETURN | Child of `pipeline`; render-thread node/geometry update uploads/copies. |
| 10 | `voxy.node_cleaner` | `NodeCleaner.tick(GlBuffer)` HEAD/RETURN | Child of `pipeline`; cleanup dispatch. |
| 11 | `voxy.traversal_culling` | `HierarchicalOcclusionTraverser.doTraversal(Viewport)` HEAD/RETURN | Child of `pipeline`; hierarchical traversal/culling submission. May run multiple times per frame (each instance recorded separately). |
| 12 | `voxy.build_draw_calls` | `MDICSectionRenderer.buildDrawCalls(MDICViewport)` HEAD/RETURN | Child of `pipeline`; prep compute + barriers, cull indirect draw, command generation/prefix sums. |
| 13 | `voxy.temporal` | `MDICSectionRenderer.renderTemporal(MDICViewport)` HEAD/RETURN | Child of `pipeline`; temporal terrain indirect draw. |
| 14 | `voxy.post_ssao` | `NormalRenderPipeline.postOpaquePreTranslucent(Viewport,int)` HEAD/RETURN | Child of `pipeline`; Normal/no-Iris lane SSAO compute + FBO binding. |
| 15 | `voxy.post_iris_depth` | `IrisVoxyRenderPipeline.postOpaquePreTranslucent(Viewport,int)` HEAD/RETURN | Child of `pipeline`; Iris shaders lane depth resolve/binding. |
| 16 | `voxy.translucent_terrain` | `MDICSectionRenderer.renderTranslucent(MDICViewport)` HEAD/RETURN | Child of `pipeline`; translucent indirect draw. |
| 17 | `voxy.finish_blit` | `NormalRenderPipeline.finish(...)` / `IrisVoxyRenderPipeline.finish(...)` HEAD/RETURN | Child of `pipeline`; final composite/blit to Minecraft's target. |

**Explicit gaps (never invented as zero):**

- `voxy.gpu_statistics` (unavailable): Voxy `RenderStatistics`/`GPUTiming`
  (visible/culled/quad counts, Voxy's own GPU markers) require enabling Voxy's
  statistics zeroing and `DownloadStream` GPU download path, which adds work
  and perturbs measured passes; pass telemetry never enables them.
- `voxy.indirect_draw_counts` (unavailable): active GPU-generated indirect
  draw/command counts live on the GPU; reading them needs a GPU readback and
  is avoided in live telemetry. Use pass timings + CPU-side counters instead.
- `voxy.worker_thread_geometry_ingest` (unavailable as GL pass): terrain
  ingest, model baking and geometry meshing/upload generation run on Voxy
  service/worker threads without the render-thread GL context and cannot be
  bracketed by `GL_TIMESTAMP` markers. `pass-timing+counters` samples CPU-side
  queue/task/geometry counters but does not time worker threads.
- `voxy.iris_deferred_translucency` (conditional gap): when
  `IrisVoxyRenderPipeline` defers translucency (`deferTranslucency=true`),
  `AbstractRenderPipeline.runPipeline` skips
  `MDICSectionRenderer.renderTranslucent`; the hook only brackets
  `renderTranslucent`, so an Iris deferred lane can show zero
  `voxy.translucent_terrain` samples. The summary marks the pass
  `observed=false` with a coverage reason; this is a gap, not zero cost.
- `voxy.outside_frame_hook` (conditional gap): markers raised while no sampled
  `Minecraft.renderFrame` capture is active (rendering outside the frame hook or
  on another thread) are ignored.
- `voxy.one_off_compile_alloc` (conditional gap): one-off shader compilation,
  target resize and upload-stream allocation stalls are not separate passes;
  they appear inside the enclosing inclusive pass interval or residual gaps.

The per-run summary lists all 17 catalog passes; passes with zero samples keep
`gpu_ms`/`cpu_wall_ms`/exclusive stats `null` with `observed=false` and a
`coverage_reason`, plus the static gaps above.

---

## 5. Inclusive vs exclusive semantics and residuals

- **Inclusive interval:** each pass sample is the interval from its START
  marker to its END marker. A parent pass (for example `voxy.pipeline` or
  `voxy.render_system`) includes time spent in all children and in uninstrumented
  work between them. GPU values are `GL_TIMESTAMP` deltas; CPU values are
  render-thread monotonic wall deltas between the same hook boundaries.
- **Exclusive (estimated):** computed per parent interval instance, identified
  by `(frame_id, pass, instance)`. Direct children are rows whose
  `(parent_pass, parent_instance)` refers to that parent instance.
  `exclusive = inclusive - sum(direct children inclusive)`, clamped at
  `0`; clamped components are counted. **Nested GPU durations are never added
  as if exclusive.** A leaf pass has `exclusive == inclusive`.
- **Multiple instances:** a pass invoked more than once in a frame gets
  sequential `instance` values (`0, 1, ...`); each is a separate sample and
  each parent's child sum only subtracts children attached to that parent
  instance.
- **Frame residual:** only Voxy passes are instrumented. For each sampled frame
  (`frame_id`), `unattributed_frame_cpu_ms = frame_cpu_ms - sum(top-level pass
  cpu_wall_ms)` and `unattributed_frame_gpu_ms = frame_gpu_ms - sum(top-level
  pass gpu_ms)` where `frame_gpu_ms` comes from the whole-frame
  `GL_TIME_ELAPSED` result paired by `frame_sample_index` (only when already
  resolved). The residual contains non-Voxy engine work, gaps between Voxy
  passes and uninstrumented Voxy work; it is not assigned to any pass.
  Negative residuals are kept and counted (timestamp/elapsed measurement
  noise/overlap).
- **Inspected but not trusted as independent proof:** Voxy's debug timing
  lines are not used as pass timings; our pass samples are derived solely from
  our own timestamp markers and attribution metadata.

---

## 6. Overhead plan and labeling

- Default mode `frame-only` is unchanged (no pass hooks active, only static
  checks). `off` removes GPU timer queries.
- Pass modes sample every `SAMPLE_EVERY` frame (default **4**) and cap markers
  at 48/frame with a 512-query pool; all per-frame work is a few `glQueryCounter`
  calls plus a bounded availability check at frame begin. No readback, no
  blocking, no per-frame I/O. Raw export and summary run on the job finalization
  worker after measurement ends.
- **Overhead has not been measured on the B580 in this build** because this
  change was implemented without launching Minecraft/Prism/hardware tests.
  Every pass summary carries
  `overhead: {measured: false, label: "...validate on B580..."}` and must be
  treated as diagnostic until characterized. Target: `< 2%` mean frametime
  perturbation for `pass-timing` at default `sample_every=4`.
- **Hardware validation protocol (owner, serial):** compare
  `-Darcgl.passes.mode=frame-only` vs `pass-timing` vs `pass-timing+counters`
  with identical hidden-window settings, at least 5 clean runs each (alternated
  order), verify B580 renderer strings, report mean frametime/FPS/lows and
  pass-query counters. If mean frametime perturbation exceeds 2%, either
  increase `sample_every` (e.g. 8/16), keep pass runs explicitly labeled
  diagnostic-only, or do not use pass runs for KEEP/REVERT performance
  comparisons. Validate that `/passes.query_stats.pass_timestamp_queries`
  reports `dropped_frames=0`, `invalid_samples=0`, `pool_ready=true`, and
  expected hook groups `applied` with Voxy 0.2.19-beta.

---

## 7. HTTP API, schemas, raw export and analyzer

Existing per-session bearer authentication applies to all endpoints.

### 7.1 `GET /passes` → 200 (`arcgl.pass.status.v1`)

Runs off the render thread (no client-thread task, no GL calls). Fields:
`mode`, `hooks_enabled`, `sample_every`, `method`, `available`, `reason`,
`context_id`, `query_stats` (pass + whole-frame query counters), `hooks`
(per-pass `status`: `hooked|unavailable|version_gated_out`, `reason`, `hook`,
`lane`), `gaps` array, `counters_enabled`, `counters_availability`,
`last_counters` (or null), and `recent_summary` (`arcgl.pass.summary.v1` over
the bounded 8192-row live ring; no job/raw export).

### 7.2 `GET /jobs/{id}/passes` → 200 (`arcgl.pass.summary.v1`)

`id` validates like `GET /jobs/{id}`; unknown id → 404 `unknown job id`;
job exists but not finalized/summary not ready → 409 `conflict`. Returns the
same summary object attached at `result.passes` of `GET /jobs/{id}`.

### 7.3 Pass summary (`arcgl.pass.summary.v1`)

Top-level fields: `benchmark_id`, `scenario_id`, `mode`, `sample_every`,
`available`, `reason`, `method`, `sample_count` (pass interval rows),
`frames_observed`, `frame_samples_in_job`, `frames_with_resolved_gpu`,
`rows_dropped_buffer_full`, `context_ids`, `query_stats`, optional `counters`
(counters mode), `passes` array (all catalog passes), `coverage` (`passes_instrumented`,
`passes_observed`, `passes_not_observed`, `passes_unavailable`, `gaps`),
`residuals` (formulas, `frame_cpu_ms`, `unattributed_frame_cpu_ms`,
`frame_gpu_ms`, `unattributed_frame_gpu_ms`, negative counts,
`clamped_exclusive_components`, `frames_analyzed`,
`frames_with_resolved_frame_gpu`), `overhead`, `raw_export`.

Each `passes[]` entry: `pass`, `pass_id`, `category`, `lane`, `hook`,
`description`, `inclusive: true`, `hook_status`, `hook_reason`, `observed`,
`samples`, `frames_observed`, `invocations_per_frame_mean`, `gpu_ms`,
`cpu_wall_ms`, `exclusive_gpu_ms`, `exclusive_cpu_wall_ms` (stats
`{min, median, p95, p99, max, mean, samples}` in ms, or `null` when no
samples), `parents_observed`, `coverage_reason`, `exclusive_semantics`.

When mode is `off`/`frame-only` or GPU queries are disabled, the summary is
still attached with `available=false`, `reason` explaining the disabled mode,
all pass stats `null` (`observed=false`) and catalog hook/gap coverage.

### 7.4 Raw export (end of run only)

Written once on the finalization worker when pass mode is active and there are
pass rows or counter rows, to:

- `<gameDir>/arcgl-passes/<benchmark_id>.jsonl`
- `<gameDir>/arcgl-passes/<benchmark_id>.csv`

`result.passes.raw_export` contains only `written`, relative artifact file
names (`jsonl`, `csv`), `rows`, `counter_rows`, `jsonl_bytes`, `csv_bytes` or
`{written: false, reason}`; it never contains absolute paths, tokens or
session secrets. No raw files are written for live (non-benchmark) samples or
per frame.

JSONL line schemas (all `arcgl.pass.*`):

- `arcgl.pass.meta.v1` (first line): `benchmark_id`, `scenario_id`, `mode`,
  `sample_every`, `catalog_version`, `target_voxy_version`, `frames_recorded`,
  `frames_with_pass_rows`, `rows`, `counter_rows`,
  `rows_dropped_buffer_full`, `counter_rows_dropped_buffer_full`,
  `context_ids`, `query_stats`, `hooks`, `gaps`, `method`.
- `arcgl.pass.sample.v1` (one pass interval row): `frame_id`,
  `frame_sample_index` (null for live), `benchmark_id`, `scenario_id`,
  `phase_id`, `phase`, `context_id`, `pass`, `pass_id`, `parent_pass`,
  `parent_instance`, `instance`, `depth`, `gpu_ns`, `cpu_wall_ns`,
  `frame_period_ns`, `frame_cpu_ns`, `frame_gpu_ns` (paired whole-frame
  `GL_TIME_ELAPSED` for the same originating frame/sample index, or null).
- `arcgl.pass.counters.v1` (one sampled-frame snapshot, counters mode only):
  same identity/frame fields plus `available`, `unavailable_reason`, and
  `counters` object with the 13 CPU-observable metrics (null when unavailable).

CSV columns (header):
`schema,frame_id,frame_sample_index,benchmark_id,scenario_id,phase_id,phase,context_id,pass,pass_id,parent_pass,parent_instance,instance,depth,gpu_ns,cpu_wall_ns,frame_period_ns,frame_cpu_ns,frame_gpu_ns`
(empty cells for null; no counter rows/meta in CSV).

### 7.5 Analyzer tool (`tools/analyze_passes.py`)

Standard-library Python 3.13 CLI, independent re-analysis of raw JSONL/CSV
(including synthetic fixtures):

```
python tools/analyze_passes.py INPUT [--format json|text] [--out FILE]
    [--bootstrap N] [--seed N] [--top N] [--benchmark-id ID]
```

- Input: raw JSONL (`arcgl.pass.meta.v1` + `arcgl.pass.sample.v1` + optional
  `arcgl.pass.counters.v1`) or sample CSV; auto-detected.
- Output schema **`arcgl.pass.analysis.v1`** (JSON default): `passes` (counts,
  min/median/p95/p99/max/mean for `gpu_ms`, `cpu_wall_ms`, exclusive GPU/CPU),
  `coverage` (frames observed vs `frames_recorded`, rows filtered out by
  originating benchmark/phase id, hooks/gaps, pass not-observed list, query
  stats and convenience `dropped_queries` / `dropped_frames` /
  `invalid_samples` / `pending_frames_at_finalize` / `whole_frame_gpu`),
  `residuals` (unexplained frame CPU/GPU residual stats and negative counts),
  `counters`, and `ranked_costs` (`gpu` and `cpu_wall` lists ranked by exclusive
  mean ms per invocation with deterministic bootstrap 95% CI, median, samples,
  frames observed, share of top-level total). It filters out rows whose
  originating `benchmark_id` differs from the meta (or `--benchmark-id`) and
  rows whose `phase != "measure"`, reporting them in `rows_filtered_out`.
- Exit codes: `0` success (also valid input with zero samples), `2`
  input/IO/schema error, `4` CLI usage error. `--help` documents inputs,
  schemas and exit codes.
- The analyzer JSON does not include input paths or file contents.

---

## 8. Tests and local verification commands

```powershell
# Mod build (Gradle 9.8.2 / Java 25, Fabric Loom 1.19.7)
$env:JAVA_HOME = "$env:APPDATA\PrismLauncher\java\java-runtime-epsilon"
C:\Projetos\ArcGL\.tools\gradle-9.8.2\bin\gradle.bat -p integrations/minecraft/arcgl-diagnostics build --no-daemon --console=plain

# Pure-JVM self-test: pass buffer/ring, summary math, exclusions, raw export
# (test source lives outside the mod sourceSet so `gradle build` needs no test framework)
$gson = "<gson-2.14.0.jar from Gradle cache>"
$cp = "integrations/minecraft/arcgl-diagnostics/build/classes/java/main;$gson"
javac -cp $cp -d build/pass-selftest tests/java/dev/arcgl/diagnostics/PassSelfTest.java
java -cp "build/pass-selftest;$cp" dev.arcgl.diagnostics.PassSelfTest

# Synthetic analyzer tests (stdlib unittest, no Minecraft)
python -m unittest discover -s tests -p "test_analyze_passes.py" -v
python tools/analyze_passes.py --help
```

Hardware validation is intentionally not performed by this branch's agent:
no Minecraft/Prism/PresentMon/GPU launch. See `PROJECT_STATE.md` for the
serial hardware-validation gate.

---

## 9. Risks, limitations and rollback

- **Runtime Mixin risk:** the new client mixin config targets Voxy internal
  classes. Strict version pinning + ASM descriptor verification + plugin-level
  skip (fail-closed) avoids crashes on absent/other Voxy versions; runtime
  `hooks` status reports what actually applied. If Voxy changes within
  0.2.19-beta (impossible without different JAR hash) hooks would be skipped
  and reported unavailable. Hardware smoke test is still required to confirm
  in-game Mixin application and timing behavior.
- **Overhead risk:** `glQueryCounter` and availability polling add small CPU
  work on sampled frames; not yet measured on B580. Default sampling every 4th
  frame and bounded capacities target `<2%` mean frametime, but runs must be
  validated/labeled as described in §6.
- **Attribution risk:** context identity uses GLFW's current context handle;
  a context destroyed and recreated at the same native address without an
  intervening null handle would be rare; handling relies on GLFW lifecycle
  callbacks/frames. Pending capture FIFO can drop new sampled frames under deep
  GPU backlog (counted as `dropped_frames_inflight_limit`), never misattribute
  or block.
- **Coverage gaps:** deferred Iris translucency, Voxy GPU statistics/indirect
  active counts and worker-thread ingest/geometry CPU time are not measured as
  passes; see §4. Summaries explicitly mark these unavailable/conditional.
- **Raw data locality:** raw pass files may contain timing and Voxy queue
  values; keep them under `reports/local/` or the local game directory and
  sanitize before publishing. The mod JSON/API never exposes tokens or
  absolute paths; raw JSONL/CSV contain only benchmark/scenario/pass ids and
  numeric timings/counters.
- **Rollback:** remove `arcgl-diagnostics-*.jar` from the isolated instance's
  `mods/` directory (or run with `-Darcgl.passes.mode=frame-only` / `off` to
  disable the feature without removing the mod). Existing frame-only behavior
  is the default; no native C++/ArcGL proxy files are changed by this feature.
