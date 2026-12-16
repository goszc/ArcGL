# Next Steps

_Updated 2026-12-15 after merging P0-A/P0-B/P1-A/P1-B and validating on Intel Arc B580 / driver 32.0.101.8991._

1. **Close the next-phase documentation/ledger PR**
   - Commit/update `reports/next-phase-report-2026-12-15.md`, `PROJECT_STATE.md`, `EXPERIMENTS.md`, `NEXT_STEPS.md` and sanitized benchmark summaries via a docs branch/PR to `develop`.
   - Keep raw logs/data local under `reports/local/`; do not push absolute local paths, tokens, saves, or proprietary binaries.

2. **P2 one-hypothesis experiments (only after gates + overhead characterization)**
   - Candidate A: `voxy.build_draw_calls` is the largest measured exclusive Voxy GPU pass (2.585 ms mean, ~55% of attributed pass GPU in the static_terrain diagnostic run). Inspect read-only Voxy 0.2.19-beta call sites/generation paths and profile compute/barrier/command layout before proposing any application-specific integration; do not substitute MDI unsafely or add synchronous count readbacks.
   - Candidate B: `voxy.temporal` showed 4.361 ms inclusive render-thread CPU wall vs 0.271 ms GPU in the same run. Verify whether this is real sync/queue wait inside `renderTemporal`, a `GL_TIMESTAMP`/CPU marker artifact, or interaction with instruments; design a minimal discriminating experiment before any change.
   - Each experiment: predeclared acceptance threshold, one variable per branch, correctness/visual PASS, balanced separate-launch paired primary + confirmation, record in `EXPERIMENTS.md`; default all experimental flags off.

3. **Pass telemetry follow-ups**
   - Overhead diagnostic EXP-0008 (4 pairs, 20 s windows) showed a −2.93% avg FPS point estimate (95% CI −10.28%..+5.01%) for `pass-timing+counters` vs `frame-only`; the <2% target is **not demonstrated**. Run a protocol-valid 30–60 s ≥5-pair overhead comparison before using pass timings for optimization decisions. Keep default `-Darcgl.passes.mode=frame-only` and label profiling runs diagnostic-only.
   - Review `voxy.active_sections` counter reflection semantics (reported 0 while `geometry_section_count` was 5,415) and document or fix without inventing values.
   - Exercise pass coverage in additional scenes: rotation_360, large LOD, high-speed flight, terrain streaming, mountains/water/transparency, and compatible Iris shader lanes (where Voxy `post_iris_depth` / deferred translucency paths exist).

4. **Benchmark breadth and external correlation**
   - Extend paired matrices beyond `static_terrain` 1280x720 no-Iris: scenarios A–L, multiple LOD distances, heavy terrain, streaming, rapid LOD changes, shaders where compatible, extended stability. Keep one active hidden client, audio muted in lab, separate JVM launches, balanced blocks, >=5 pairs, predeclared thresholds.
   - Optional PresentMon CSV / ETW correlation for presentation vs internal render timing; never treat frames as independent experiments; raw per-frame export requires a future mod schema extension (currently aggregate stats only).

5. **Correctness / validation breadth**
   - Keep the P0-B differential probe (`arcgl_probe_dsa_semantics`) and selftests in the hardware gate; re-run on newer Intel drivers when approved before changing verified profile flags.
   - Preserve driver-safety limits: no raw hidden back-buffer `glReadPixels`, no Voxy depth `glGetTexImage` (driver 8991 crash offset `igxe2hpgicd64.dll+0x60058`); visual checks use only safe main RenderTarget capture or native probe textures.
   - Remaining WGL blind spot: GLFW directly calling System32 WGL for create/switch; observed switches work, unobserved delete + identical `HGLRC` reuse cannot be distinguished by handle alone. Document/reassess if a safe observation hook becomes possible without changing app behavior.

6. **Public repository hygiene / security (owner approval where required)**
   - Current tree is sanitized; historical commits still contain old local tool paths/username plus generic install examples. Optional owner-approved history cleanup (filter-repo/BFG + GitHub Support cache purge) and enabling secret scanning/CodeQL/branch protection; do not rewrite shared history or change visibility/settings without approval.
   - Re-check tracked files before every push; keep raw evidence ignored.

7. **Packaging / dashboard / draft release (after evidence is frozen)**
   - Regenerate local dashboard/report summaries from real data; prepare draft v0.0.1 artifacts with DLL/mod checksums, dependency notices, rollback, known issues and driver matrix. Publishing releases, public upstream comments/issues or visibility changes remain approval-gated.

EXP-0009 | PR #25 reconciliation VERIFIED on the original 30 local runs. Run python tools/reconcile_phase.py to verify (0 current, 1 stale, 2 refused), add --write to regenerate after validation. Schedule seed 3965156792, paired bootstrap at 98.33% with 5000 draws. The published bounds already matched this level. No decision changed. Historical confirmation remains unmatched.
