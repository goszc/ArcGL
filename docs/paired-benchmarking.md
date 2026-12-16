# Paired Headless Benchmarking and Statistics

This document specifies the controlled paired headless A/B matrix runner
(`tools/run_ab_matrix.py`) and the paired run-level statistical analysis tool
(`tools/paired_analysis.py`). Both are standard-library Python 3.13 tools that
reuse the existing `tools/run_benchmark.py` / `tools/arcgl_diag.py` headless
workflow and the ArcGL Diagnostics HTTP API.

The tools automate and analyze experiments; they do not replace hardware
validation. **Hardware validation on the B580 is pending** — the checks in this
change are synthetic fixtures, CLI smoke tests and `--dry-run` only.

Related tracking issues: #1 (deterministic baseline), #8 (isolated Prism/headless
automation), #12 (validation/visual regression evidence).

## 1. Why paired, separate launches

Earlier headless groups (`EXPERIMENTS.md` EXP-0005) ran all runs of one variant
sequentially in one JVM process; runs trended upward with warm-up/clock/streaming
and the groups were not alternated. A paired design addresses that:

- **One measured condition per JVM launch** (`run_benchmark.py --runs 1`): every
  run is a fresh hidden-window Minecraft client, so JVM/GL/Voxy state cannot
  carry over between runs of different variants.
- **Balanced randomized blocks** neutralize linear drift and order effects:
  each block runs a shuffled permutation of the selected variants followed by
  its reverse. For two variants `A,C` a block is `ACCA` or `CAAC` (ABBA/BAAB);
  for three variants a block is e.g. `ACBBCA`.
- **Runs, not frames, are the experimental unit.** A 40 s run contains several
  thousand frames, but the independent replicate is the launch. Statistical
  confidence intervals are computed over matched run pairs, never over frames.
- **The seed and complete planned schedule are persisted before any lab edit or
  launch** (`schedule.json`), so an interrupted matrix is reproducible and
  auditable.

## 2. Variants

`--variants` accepts a comma-separated subset of `A,B,C,D` (at least two
distinct variants). Default: `A,C`. The selected DLL is passed through
`-Dorg.lwjgl.opengl.libname=<absolute path with forward slashes>` in the
isolated `ArcGL Lab` `instance.cfg` `JvmArgs` for provider variants; variant A
has that argument removed. All other JVM arguments (including
`-Darcgl.headless=true`, width/height and anti-throttle options) are preserved.

| Variant | Provider | `instance.cfg` libname | `arcgl.cfg` (`<dir of --dll>/arcgl.cfg`) |
|---|---|---|---|
| `A` | Native OpenGL, no ArcGL | absent | not written/not used (restored at end) |
| `B` | ArcGL safe/pass-through | present | `safe_mode=1`, `framebuffer_clear_workaround=off`, all experimental flags `0` |
| `C` | ArcGL verified correctness workaround, experimental flags off | present | `safe_mode=0`, `framebuffer_clear_workaround=auto` (default) or `on` via `--c-workaround on`, all experimental flags `0` |
| `D` | `C` + exactly one experimental performance flag | present | same as `C` plus one configured flag set to `1` |

Every `arcgl.cfg` written for `B/C/D` is **complete** (all keys explicit):

```ini
safe_mode=0
profiling=0
state_cache=0
framebuffer_clear_workaround=auto
indirect_draw_workaround=0
shader_cache=0
experimental=0
profile=auto
log_file=arcgl.log
stats_file=arcgl_stats.json
```

Variant D mapping is configurable:

- Built-in aliases: `indirect_draw_workaround`, `state_cache`, `shader_cache`,
  `experimental` (each enables that key with `1`).
- `--d-flag KEY=VALUE` selects one allowed key with a truthy value (`1`,
  `true`, `on`, `yes`).
- `--d-flag-map mapping.json` maps custom alias names to
  `{"key": "state_cache", "value": "1"}` (or `"key=value"` strings). Only keys
  in `indirect_draw_workaround, state_cache, shader_cache, experimental` are
  accepted, and `build_arcgl_cfg` verifies that exactly one flag is enabled.
- `--d-flag` is required whenever `D` is in `--variants`; it is rejected when
  `D` is not selected.

`C` defaults to `framebuffer_clear_workaround=auto`, which enables the wrapper
only on the verified Battlemage profile; `--c-workaround on` forces the
workaround path. The applied configuration and libname state are recorded in
the manifest and re-checked by `paired_analysis.py`.

## 3. Lab-only switching, backup and rollback

Variant switching is application-local and reversible:

1. Only an isolated instance path whose leaf is `ArcGL Lab` under an
   `instances` directory is accepted (`--instance-dir`, default
   `%APPDATA%\PrismLauncher\instances\ArcGL Lab`). Other instances such as
   `Everything Voxy` or `Fabulously Optimized` are rejected with exit code 4;
   the runner never edits them.
2. `instance.cfg` `JvmArgs` is parsed/written using the same QSettings
   quoting/escaping rules as `scripts/prism_lab_common.ps1` and
   `install-test.ps1`. Only tokens starting with
   `-Dorg.lwjgl.opengl.libname=` are replaced/removed; all other JVM arguments
   and other `instance.cfg` lines are preserved. `OverrideJavaArgs=true` is
   ensured for provider variants (`B/C/D`); variant `A` leaves it as-is.
3. `arcgl.cfg` lives next to the selected DLL because the proxy loads
   `<moduleDir>\arcgl.cfg`; `--arcgl-cfg` is accepted only if it resolves to
   `<dir of --dll>/arcgl.cfg`.
4. Before any edit, exact original bytes of `instance.cfg` and (if present)
   `arcgl.cfg` are copied to `<matrix dir>/backups/instance.cfg.orig` and
   `<matrix dir>/backups/arcgl.cfg.orig`, with SHA-256 values recorded in
   `manifest.json` (`lab.backup`).
5. In `finally` (normal completion, failed launch, fatal error, interrupt) the
   original bytes are written back and verified by hash. If `arcgl.cfg` did not
   exist before the matrix, the generated file is removed. `manifest.json`
   `lab.restore` records `ok` and match flags.
6. Session files are local secrets: the tools read only the session `pid` for
   cleanup and never copy the bearer token into the manifest, logs or console.
   The diagnostic mod/session file contract is unchanged.

Optional path arguments and validation:

| Option | Contract |
|---|---|
| `--dll PATH` | Required path to `arcgl_gl.dll`; its hash is recorded. `arcgl.cfg` is managed in the same directory. |
| `--arcgl-cfg PATH` | Optional; must resolve to `<dir of --dll>/arcgl.cfg`. |
| `--prism-exe PATH` | Optional Prism Launcher executable (default: discovered local install). |
| `--instance-dir DIR` | Optional isolated lab instance directory (must be `.../instances/ArcGL Lab`). |
| `--session PATH` | Optional; must resolve to `<instance>/minecraft/arcgl-diagnostics-session.json` (the path used by the runner and mod). |
| `--mod-jar PATH` | Optional diagnostics mod jar; its SHA-256 must match an already deployed `arcgl-diagnostics-*.jar` in the lab `minecraft/mods` directory. The runner validates/records it; it does not deploy jars (use `install-test.ps1`). |

Existing headless/anti-throttle options in the lab are preserved, and the
observed Iris state is recorded for every run as one of:

- `absent` — Iris mod not present;
- `loaded_shaders_disabled` — Iris present, shader pack `"(off)"`/none;
- `named_shader_pack` — Iris present with a named shader pack (pack name
  recorded).

## 4. Protocol, timing, readiness and exclusions

### Schedule

`--blocks N` (default 3) produces `2 * N` launches per variant per block
pairing: each block has `K` variants in randomized order followed by the
reversed order, so total launches = `2 * N * K`. For `A,C` with default
`--blocks 3`: 12 launches (6 runs per variant) and 6 matched pairs per variant
comparison. `--seed` is optional; if omitted a 32-bit seed is generated and
persisted. `--blocks 1` (2 pairs) is useful for smoke tests and always results
in `INVESTIGATE` because it is below `--min-pairs 5`.

### Timing

- Defaults: `--warmup-ms 5000`, `--duration-ms 40000` (inside the required
  30–60 s measurement window), `--settle-seconds 20`.
- `--duration-ms` must be at least 30000 ms unless `--allow-short-duration` is
  passed for non-protocol smoke tests; longer windows are allowed for tail
  analysis (API max 3600000 ms). The manifest records
  `config.protocol.measurement_window_protocol_ok`.
- Actual frame counts, measured elapsed time, GPU samples and frame-time
  distributions are recorded per attempt from the raw benchmark result. The
  runner uses `--runs 1 --launch --quit --no-capture`; captures are excluded
  from clean measurement runs.
- `--launch-timeout` is the world-readiness timeout passed to
  `run_benchmark.py`; `--run-timeout` bounds the runner subprocess wall time
  (default computed from launch/readiness/settle/measurement/finalize overhead);
  `--cleanup-timeout` bounds post-run session/orphan cleanup.

### Readiness checks (performed on every launch)

A launch is `valid` only if all of the following hold (otherwise it is recorded
as `excluded` or `failed` with explicit reasons and kept in the manifest):

- hidden GLFW window: `glfw_visible=false`, `glfw_monitor` is `0`/null,
  `glfw_iconified` is not true, `window.width/height` match
  `--expect-resolution` (default `1280x720`);
- hardware renderer: no software marker (`GDI Generic`, `WARP`, `llvmpipe`,
  `SwiftShader`, `Microsoft Basic Render`), expected renderer substring
  (default `Intel(R) Arc(TM) B580 Graphics`), expected vendor (`Intel`), and
  optional `--expect-driver` substring;
- Voxy present: `voxy` mod in `/hardware` mods, `voxy.mod_loaded=true` and
  `voxy.render_system_present=true`;
- world loaded: camera snapshot available, `loaded_chunks > 0` in
  `metrics_after`, runner readiness succeeded;
- camera match: start snapshot matches the requested deterministic camera
  (`x,y,z,yaw,pitch`, tolerance 0.02 blocks / 0.05 degrees; yaw normalized);
  for static scenarios (`static_terrain`, `large_lod`, `dense_forest`,
  `mountains`, `water`, `cold_cache`, `warm_cache`, `stability`) the end
  snapshot must also match;
- settings match: `--expected-settings` merged over defaults
  (`render_distance_chunks=8`, `effective_render_distance_chunks=8`,
  `simulation_distance_chunks=8`, `framerate_limit=260`, `vsync=false`,
  `fullscreen_option=false`); override with JSON if the controlled profile
  changes;
- GPU timer queries: `gpu_time_ms.available=true`, `samples > 0`, `avg_ms > 0`;
- run integrity: scenario/warmup/duration match the request, job state
  `completed`, `ended_naturally=true`, `frames > 0`, `avg_fps` finite and > 0,
  `frames_dropped_buffer_full=0`, single run (`runs` length 1) with index 1.

Default deterministic scene: world `New World`, scenario `static_terrain`,
camera `x=-2.4, y=110.0, z=244.9, yaw=180.0, pitch=15.0`, options `{}`,
optional `--world-state`. Scene identity and settings are recorded in the
manifest and compared across runs by the analysis tool.

### Raw data retention

Each launch's complete runner `result.json` (`arcgl.benchmark.run.v1`, including
job state, result `arcgl.benchmark.result.v1`, `metrics_after`, error snapshot,
settings, window, hardware/mods, Voxy snapshot and captures list) is retained
under `<matrix>/raw/<runner-tag>/result.json`; the manifest records its
relative path, byte size and SHA-256. The existing runner schema is unchanged.

`arcgl.benchmark.result.v1` (ArcGL Diagnostics mod 0.1.0) exposes aggregate
frame/GPU statistics and sample counts, not a per-frame timestamp array. The
manifest therefore records `raw_per_frame_available: false` with the reason
that the mod API does not expose per-frame series; retaining per-frame arrays
would require a mod API extension (Java mod was intentionally not modified in
this change). All available frame-time/GPU distribution statistics and counts
are preserved from the raw result.

### Attempts, exclusions, cleanup and one active process

- Before the matrix, an existing session file is checked: if its PID is alive
  the runner refuses to start (exit 4); a stale file with a dead PID is removed
  and recorded.
- Each launch runs sequentially. After the runner exits (or times out), the
  runner's owned process tree is killed on timeout; the owned game PID/session
  file is waited on, killed if orphaned, and a stale session file is removed.
  If cleanup cannot confirm the session is gone and the owned PID is dead, the
  matrix stops fatally rather than launching a duplicate game process.
- Attempts that time out, exit nonzero, miss a result manifest, fail readiness,
  fail config verification or require orphan cleanup are marked
  `valid=false` with reasons; they remain in `manifest.json` and in
  `exclusions`. `--max-consecutive-failures` (default 2) stops the matrix after
  repeated failures and marks remaining scheduled launches as not run.

### Exit codes (`run_ab_matrix.py`)

| Code | Meaning |
|---:|---|
| 0 | All scheduled launches valid; lab config restored and verified |
| 2 | Matrix completed with one or more excluded/failed/not-run launches (partial data) |
| 3 | Fatal runner/cleanup error, zero valid launches, or lab restore failure |
| 4 | Invalid arguments, unsafe/non-lab path, active game session, bad/mismatched paths or config |
| 130 | Interrupted (`KeyboardInterrupt`; `finally` restores lab files when possible) |

## 5. Commands

```powershell
# Dry-run: validates paths/args, persists schedule + manifest, prints planned
# schedule/JvmArgs/arcgl.cfg, does not write lab files or launch Minecraft.
python tools/run_ab_matrix.py --dry-run --tag dry_ac --variants A,C --blocks 3 `
  --dll build\Release\arcgl_gl.dll

# Controlled paired A vs C matrix (12 launches = 6 runs per variant, 6 pairs).
python tools/run_ab_matrix.py --tag ac_pairs --variants A,C --blocks 3 `
  --dll build\Release\arcgl_gl.dll

# Variant D: C + exactly one experimental flag; pass the CI mod jar to verify
# the deployed lab jar hash (does not deploy it).
python tools/run_ab_matrix.py --tag acd_state --variants A,C,D --blocks 3 `
  --d-flag state_cache --dll build\Release\arcgl_gl.dll `
  --mod-jar integrations\minecraft\arcgl-diagnostics\build\libs\arcgl-diagnostics-0.1.0.jar

# Custom D mapping file: {"fast_cache": {"key": "shader_cache", "value": "1"}}
python tools/run_ab_matrix.py --tag acd_custom --variants A,C,D --blocks 3 `
  --d-flag fast_cache --d-flag-map my_flags.json --dll build\Release\arcgl_gl.dll

# Analysis: KEEP requires correctness PASS and an independent confirmation
# matrix. Correctness evidence comes from separate validation (visual/proxy
# tests), never from FPS.
python tools/paired_analysis.py reports\local\ab_matrices\<primary>\manifest.json `
  --compare A:C --confirmation reports\local\ab_matrices\<confirm>\manifest.json `
  --correctness-json correctness.json --output-json reports\local\ab_matrices\analysis.json

# correctness.json example: {"A": "PASS", "C": "PASS"}
# Or: --baseline-correctness PASS --candidate-correctness PASS
```

### Exit codes (`paired_analysis.py`)

| Code | Decision |
|---:|---|
| 0 | `KEEP` |
| 1 | `REVERT` |
| 2 | `INVESTIGATE` |
| 3 | Usage/data/parse error |

## 6. Schemas

### `arcgl.ab.schedule.v1` (`schedule.json`)

```json
{
  "schema": "arcgl.ab.schedule.v1",
  "tool": {"name": "run_ab_matrix.py", "version": "1.0.0"},
  "created_at_utc": "2026-12-15T20:00:00Z",
  "seed": 123456789,
  "rng": "Python random.Random(seed); one shuffle per block; block = permutation + reversed permutation",
  "variants": ["A", "C"],
  "blocks": 3,
  "launches": [
    {"launch_index": 1, "block": 1, "half": "first", "position_in_half": 0, "variant": "A", "status": "pending"},
    {"launch_index": 2, "block": 1, "half": "first", "position_in_half": 1, "variant": "C", "status": "pending"},
    {"launch_index": 3, "block": 1, "half": "second", "position_in_half": 0, "variant": "C", "status": "pending"},
    {"launch_index": 4, "block": 1, "half": "second", "position_in_half": 1, "variant": "A", "status": "pending"}
  ]
}
```

Written before the first lab edit/launch and not mutated afterwards; the
manifest tracks what actually happened.

### `arcgl.ab.matrix.v1` (`manifest.json`)

Selected top-level fields:

- `schema`, `matrix_id`, `tool`, `created_at_utc`, `updated_at_utc`, `status`
  (`prepared`, `running`, `completed`, `incomplete`, `aborted`, `interrupted`,
  `failed`, `dry_run`), `dry_run`, `git` (`commit`, `branch`, `dirty`),
  `warnings`, `fatal_error`.
- `config`: `tag`, `seed`, `blocks`, `variants`, `c_workaround`, `d_flag`,
  `scenario`, `options`, `world`, `world_state`, `camera`, `warmup_ms`,
  `duration_ms`, `allow_short_duration`, `settle_seconds`, timeouts,
  `max_consecutive_failures`, `expected` (renderer/vendor/driver/resolution/
  settings/iris state), `protocol` (runs per launch, measurement window,
  hidden requirement, raw per-frame availability flag/reason).
- `inputs`: DLL path/SHA-256, arcgl.cfg path, instance.cfg/instance dir, Prism
  exe, session path, mod jar hash check, output/schedule/manifest/backup/raw
  paths.
- `variants`: for each selected variant: description, provider, libname
  presence/argument, complete `arcgl_cfg` mapping, D experimental flag mapping,
  and `planned` diff (planned JvmArgs/arcgl.cfg text from original).
- `schedule`: mirrored copy of the schedule document + path.
- `lab`: instance name/paths, original instance.cfg SHA-256/JvmArgs, whether
  arcgl.cfg existed, `backup` info (paths, hashes, bytes), `restore` result
  (`ok`, match flags, errors).
- `attempts`: one object per attempted launch: `launch_index`, `block`, `half`,
  `position_in_half`, `variant`, `valid`, `status` (`valid`/`excluded`/
  `failed`), `exclusion_reasons`, `warnings`, `runner` (exit code, timeout,
  wall seconds, saved/failure paths, stdout/stderr tails), `variant_applied`
  (libname presence, tokens, complete arcgl.cfg, file hashes),
  `variant_config_ok`, `readiness` (renderer/window/voxy/camera/settings/
  gpu_timer/world/iris details), `result_summary` (metrics, frame/GPU stats,
  frames, elapsed, settings/window/iris/hardware digest + mod versions, Voxy
  summary), `raw_result` (`path`, `sha256`, `bytes`, `schema`), `cleanup`.
- `not_run_launches`, `exclusions` (`count`, `by_reason`,
  `excluded_launches`, `not_run_launches`), `cleanup` (per-run cleanup details,
  `final_session_absent`, `orphan_kills`), `runtime` (first valid raw
  hardware/window/settings/iris snapshot, including full mod list),
  `preflight`, `summary` (scheduled/attempted/valid/excluded/not-run counts,
  exit code).

### `arcgl.ab.analysis.v1` (`paired_analysis.py` output / `--output-json`)

Top-level: `schema`, `generated_at_utc`, `tool`, `inputs` (primary,
confirmation, comparisons), `thresholds` (`alpha`, `alpha_adjusted`,
`hypotheses`, `ci_level`, `keep_threshold_pct`, `regression_threshold_pct`,
`min_pairs`, `bootstrap_resamples`, `bootstrap_seed`, `drift_warn_pct`,
`require_confirmation`, `ci_method`, `multiple_comparison_correction`),
`multiple_scenarios` (`primary_datasets`, `comparisons_per_dataset`,
`hypotheses`, `correction: bonferroni`, `alpha_adjusted`, `pooled: false`),
`decisions` (`overall`, `reasons`, per-hypothesis `hypotheses`), `analyses`
(one per primary manifest × comparison), `warnings`.

Each analysis contains: manifest/matrix/scenario identity, baseline/candidate
variants, `decision`, `reasons`, `warnings`, `correctness` (baseline/candidate/
status), `n_pairs`, `n_pairs_requested`, `pairs` (per matched pair: block,
half, order, launch indices, both metric sets), `incomplete_pairs`,
`metrics` (per metric: `n_pairs`, `sufficient_pairs`, `ci_level`,
`improvement_pct`, `improvement_pct_ci_low/high` (Bonferroni-adjusted
two-sided paired-t on log scale), unadjusted CI fields,
`geometric_ratio_candidate_over_baseline`, baseline/candidate geometric means,
`mean/sd/se_improvement_log`, `df`, `t_critical`, `bootstrap` sensitivity
interval, `order_counts`, `order_effect_pct`, `claims`
(`keep_threshold_supported`, `regression_threshold_supported`), `status`,
per-pair rows), `drift` (linear sequence slope, predicted change over sequence,
R², first-vs-second-half change, order counts/balance/effect, warning),
`setup_mismatches`, `raw_data_checks` (`checked_attempts`,
`raw_files_verified`, `failures`, `issues`), `exclusions` (scheduled,
attempted, valid, excluded attempts/not-attempted/raw failures/by_reason),
`schedule_balance`, `confirmations` (per confirmation matrix: outcome
`confirmed`/`not_confirmed`/`revert`, reasons, metrics summary, cross-setup
mismatches, own raw/exclusion/drift summary).

Raw input schema remains `arcgl.benchmark.run.v1` produced by
`tools/run_benchmark.py`.

## 7. Statistical method and decision policy

### Metric extraction

Primary: `avg_fps`. Secondary: `low_1pct_fps`, `low_0_1pct_fps`,
`frame_time_p99_ms`, `frame_time_avg_ms`, `gpu_avg_ms` (only when
`gpu_time_ms.available=true`), `render_cpu_avg_ms`. Higher is better for FPS
metrics; lower is better for time metrics. Missing metrics are `null` with a
reason and never fabricated as zero.

### Pairing and log ratios

Within each block and half, the baseline and candidate launches form one
matched pair (the mirrored block reverses order in the second half, balancing
first-order drift). For each pair `i` and metric:

```
ratio_i = candidate_i / baseline_i
log_ratio_i = ln(ratio_i)
improvement_log_i = +log_ratio_i  (higher-is-better)  or  -log_ratio_i (lower-is-better)
```

The reported point effect is the geometric mean ratio
`exp(mean(log_ratio_i))` and improvement percent
`(exp(mean(improvement_log_i)) - 1) * 100` (positive = candidate better).
Raw per-pair deltas (`candidate - baseline`) and ratios are included.

### Confidence intervals

- **Primary interval:** two-sided paired Student-t interval on the run-level
  log improvement, `mean ± t_(1-alpha_eff/2, n-1) * sd/sqrt(n)`, transformed
  back with `exp(...) - 1` to percent. Implemented with a stdlib incomplete-beta
  t quantile (no SciPy).
- **Multiple comparisons:** each primary manifest is one scenario dataset and is
  never pooled with another; hypotheses = primary manifests × comparisons;
  `alpha_eff = alpha / hypotheses` (Bonferroni, default `alpha=0.05`). Between-
  group CIs (`ci_level`) use `alpha_eff`; unadjusted CIs are also reported for
  transparency. The decision uses the adjusted interval.
- **Bootstrap sensitivity:** deterministic paired percentile bootstrap over
  pairs (`--bootstrap-resamples`, `--bootstrap-seed`) is reported alongside the
  t interval. It is **not** used for decisions: with n≈5–6 pairs the percentile
  bootstrap is optimistic and does not fix non-normality or outliers.
- **Small-sample limits:** paired-t assumes approximately normal paired log
  ratios; with 5–6 pairs it is sensitive to single-run outliers/streaming spikes
  and serial correlation between nearby launches; the paired t interval is
  still preferable to comparing independent group SDs. With n<2 the CI is
  undefined; KEEP requires n>=`--min-pairs` (default 5; default schedule with
  3 blocks yields 6 pairs). A CI lower bound above +3% is a statistical claim
  about the run-level effect, not a guarantee for every frame or user setup.
- **No misuse of noise:** non-overlapping group SDs are not a significance test,
  and a fixed 3% point difference is not treated as significant. KEEP requires
  the run-level paired CI lower bound to clear the threshold.

### Raw-data and setup checks

Each `valid` manifest attempt is re-verified from its raw `result.json`:
relative path safety, SHA-256, runner/result schema, single run index 1,
metric equality with the manifest summary, frame/ended/drop fields, GPU timer
availability and samples, Voxy present, camera available, loaded chunks,
hidden window, non-software renderer, hardware/settings/window/iris metadata
consistency, and that the applied variant config matches the manifest variant
definition. Any mismatch marks the attempt as a raw-check failure and excludes
it from pairs while keeping it in the exclusion report; KEEP is blocked.

Setup/metadata attributes compared across all usable runs (and cross-checked
against every confirmation manifest): renderer, vendor, driver/GL version,
full mod list digest, selected mod versions, settings, window (hidden,
resolution, fullscreen, monitor), Iris state/pack, Voxy render properties/
pipeline/mod version, scenario, options, camera start (yaw normalized), warmup/
duration, world, world state, git commit. Any mismatch is a setup mismatch ->
no KEEP; mismatches are explicit in output.

Drift diagnostics describe run-order effects: linear regression of log primary
metric on launch index (slope, predicted % change over sequence, R²),
first-vs-second-half change, and pair order counts/order effect. A drift
warning (`|predicted change| >= --drift-warn-pct`, default 3%) is recorded.
Because blocks are mirrored, linear drift cancels in the paired estimator when
order is balanced; an unbalanced pair order (|baseline-first − candidate-first|
> 1) combined with drift, or any schedule imbalance/order imbalance, blocks
KEEP.

### Predeclared decision policy

Defaults: `keep_threshold_pct=3.0`, `regression_threshold_pct=3.0`,
`alpha=0.05`, `min_pairs=5`. `--keep-threshold`, `--regression-threshold`,
`--alpha`, `--min-pairs` are configurable but must be fixed before inspecting
results.

| Decision | Criteria |
|---|---|
| **REVERT** | Correctness `FAIL` on baseline or candidate, or any confirmation matrix reports correctness FAIL; or any metric (primary/secondary) has a **supported regression**: paired CI upper bound < `-regression_threshold_pct` with `n >= min_pairs`; or a confirmation matrix reports a supported regression. |
| **KEEP** | Correctness `PASS` on both sides; at least `min_pairs` valid matched pairs; raw-data checks pass; no setup/attribute mismatches (including against confirmation); schedule balanced; pair order balanced (`|order difference| <= 1`); primary `avg_fps` point estimate **and** adjusted paired CI lower bound both > `+keep_threshold_pct`; no metric point estimate regresses beyond `-regression_threshold_pct`; and at least one independent confirmation matrix with matching scenario/setup is `confirmed` (same correctness PASS, `n >= min_pairs`, primary point > 0 and paired CI lower > 0, no supported regression, raw/setup/schedule checks pass). |
| **INVESTIGATE** | Everything else: insufficient pairs, CI not excluding a ≤ threshold effect, point gain above 3% with wide CI, unconfirmed point regression (CI wide), correctness not reported/PARTIAL, missing or failed confirmation, setup/raw mismatch, drift/order/schedule imbalance, or mixed secondary signals. |

Correctness evidence must come from separate functional/visual validation
(screenshot equivalence, proxy self-test, API checks; see issue #12) — never
inferred from FPS. The analysis tool accepts correctness via
`--correctness-json`, `manifest.correctness`, or `--baseline-correctness` /
`--candidate-correctness`; absence is `NOT_REPORTED` and blocks KEEP.

Confirmation matrix: run the same variant comparison again in a separate matrix
(different schedule seed and time window) and pass it with `--confirmation`.
KEEP without confirmation is always downgraded to INVESTIGATE.

Multiple primary manifests are analyzed separately and never pooled; overall
decision is `REVERT` if any hypothesis is REVERT, `KEEP` only if every
hypothesis is KEEP, otherwise `INVESTIGATE`.

## 8. Interpretation limits

- **Hidden-window representativeness:** all runs use the hidden 1280x720 GLFW
  window with anti-throttle profile. Historical visible-window data suggested
  similar order of magnitude, but this is not a controlled same-resolution
  visible comparison; policy forbids routine visible launches. Hidden-window
  results characterize the hidden headless lane, not all desktop/window modes.
- **Internal timings:** frame periods include render-loop wait; GPU time comes
  from a non-blocking 4-query `GL_TIME_ELAPSED` pool and may lag/drop samples;
  no `glFinish`/readback is inserted. Presentation latency (PresentMon/ETW) is
  outside the mod and not part of this matrix's clean runs.
- **Per-frame raw series:** mod result schema v1 does not expose per-frame
  arrays; only aggregate distributions/counts and raw JSON are retained
  (`raw_per_frame_available=false` documented in manifest). Do not claim
  per-frame time-series analysis from this output.
- **Small samples:** 6 pairs per matrix is minimal; confirmation is required
  for KEEP, and results are tied to the exact commit/DLL/mod versions/driver
  recorded in the manifest. Driver or mod updates require a new matrix.
- **Voxy is all-rights-reserved:** only installed metadata is observed via the
  read-only `/voxy` endpoint; no Voxy source/JAR is copied or redistributed.
- **No hardware claim from synthetic tests:** fixtures validate scheduling,
  CI math, exclusion/drift/mismatch/confirmation policy and config
  switching/restore only. Real B580 validation of the matrix tool is pending
  and must be executed serially by the main agent without competing GPU work.
- **Wrong or missing scenes:** camera/settings mismatch excludes runs; world
  seed is fixed by the isolated save `New World`, not by this tool.

## 9. Rollback

Automatic rollback happens in `finally`; manual recovery if the process is
forcibly killed:

1. Read `<matrix>/manifest.json` → `lab.backup` for backup paths/SHA-256 and
   `lab.original_instance_cfg_sha256` / `arcgl_cfg_existed_before`.
2. Confirm no game process from the matrix remains (session PID in
   `<instance>/minecraft/arcgl-diagnostics-session.json`); stop only that owned
   process if needed.
3. Copy `<matrix>/backups/instance.cfg.orig` back to
   `%APPDATA%\PrismLauncher\instances\ArcGL Lab\instance.cfg`.
4. If `arcgl.cfg.orig` exists in backups, copy it back to
   `<dir of --dll>/arcgl.cfg`; otherwise delete the generated
   `<dir of --dll>/arcgl.cfg`.
5. Verify hashes match `manifest.json`; delete stale
   `arcgl-diagnostics-session.json` only after confirming the PID is dead.

No global installation, registry change, driver change, original instance edit
or persistent service is performed by these tools. Raw matrix output under
`reports/local/ab_matrices/` is git-ignored; sanitize before publishing.

## 10. Verification commands

```powershell
python -m py_compile tools/run_ab_matrix.py tools/paired_analysis.py
python tools/run_ab_matrix.py --help
python tools/paired_analysis.py --help
python -m unittest discover -s tests -p "test_paired_benchmarking.py" -v
```

Synthetic fixtures (21 tests) cover balanced schedule generation/malformed
schedule detection, complete variant `arcgl.cfg`/single D flag/`d-flag-map`,
lab path safety, `instance.cfg` QSettings round-trip (including quoted paths
with spaces), backup/apply/restore byte-exactness, dry-run manifest/lab
untouched, mock-runner real loop variant switching/exclusions/restore, Iris
classification, active/stale session preflight, paired CI against manual
calculation, run-not-frame unit, wide CI -> INVESTIGATE, supported regression
-> REVERT, exclusions/insufficient pairs -> INVESTIGATE, balanced drift
cancellation and unbalanced schedule blocking, attribute mismatch, raw-data
tampering/missing files/variant mismatch, multiple-scenario Bonferroni
non-pooling, confirmation requirement/correctness gating and CLI errors.

## Runtime evidence on Windows

Run the existing matrix from a clean checkout. New launches request --runtime-identity automatically. Before measurement the runner enumerates modules of the authenticated JVM PID and hashes java(w), jvm.dll, the loaded Intel ICD and ArcGL provider when present. The lab must use arcgl_gl.dll. It hashes the deployed mod JARs (requires unique diagnostics, Voxy, Iris and Sodium files), checks reported mod versions through existing gates, and includes graphics settings, JVM options, scenario and the tracked tree excluding documentation and benchmark summaries. Java properties comments are excluded because Iris rewrites a date comment. Installed JARs are deployment evidence, not proof of each loaded class. World contents are not hashed.

Raw identity is checked against the attempt, planned DLL, applied config and optional diagnostic JAR pin. Missing components, changed source during a matrix or dirty Git status block acceptance. Compare the common identity across all runs, and provider/config within each lane across launches and confirmations. Git commit stays in each manifest. A documentation-only commit can now match. Historical evidence retains strict commit comparison and cannot be upgraded by hashing current files. Revert the runner and analyzer together for rollback.
