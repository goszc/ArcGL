# EXP-0012 | Pass profiler overhead

Use python tools/run_overhead.py only on the preconfigured ArcGL Lab with the validated hidden 1280x720 configuration, a matching diagnostics JAR and no other Java or Prism processes. One invocation launches 50 independent JVMs and can take more than an hour. Each launch has a 360 s timeout. Stop on the first invalid result. Backup and raw results stay in reports/local. The runner restores instance.cfg on normal exit and exceptions. After forced process termination verify the lab is idle and compare backup.cfg before any recovery. No other instances are edited.

Use python tools/analyze_overhead.py <local-study-directory> for analysis. Exit zero means analysis completed. Incomplete, altered or mismatched data produce nonzero exit. Never combine partial studies. The historical run used an equivalent local harness, with an interruption during launch seven before measurement. The lab was restored and stage diagnostics were collected separately before resuming at the same position. The first six measured results were retained. The sensitivity analysis omits round two, which straddles this interruption.

Five modes per round in ten rounds. Each treatment appears in each position twice. Every pair is ordered five times each way. Same static scene, 15 s settling, 5 s warmup, 30 s measurement. For each of eight contrasts compute paired log ratios, two-sided t intervals with Bonferroni across contrasts (99.375% each), then transform back to percent. FPS is primary. Require the lower FPS bound to exceed -2% versus frame-only. Frame p99 ratios are descriptive, positive means slower. Report dropped pass rows separately. The FPS effect measures the instrumented implementation including any saturation, not necessarily the cost of a lossless trace. No optimization decision from these data.

## Measured results

All 50 measured launches passed hidden renderer, camera, settings, mod-version and raw hash checks. The configuration backup matched the restored file byte for byte. The lab used the original PR #24 diagnostic JAR and PR #21 Release DLL, driver 32.0.101.8991. Git branches changed during the study and the historical runner lacked per-launch binary identity. Treat this as diagnostic evidence only.

| Relative to frame-only | Mean FPS change | Adjusted interval | Pass rows lost |
|---|---:|---:|---:|
| Timing every 4 | +5.37% | -6.49 to +18.74% | 40960 |
| Timing and counters every 4 | +6.49% | -6.63 to +21.45% | 43088 |
| Timing every 16 | +5.65% | -7.18 to +20.26% | 0 |
| Timing and counters every 16 | +5.18% | -7.19 to +19.20% | 0 |

No lower bound clears -2%. Omitting the interrupted round reduces point estimates to +2.63 through +3.75% and still fails the overhead gate. No evidence for an FPS improvement. Keep frame-only by default and prefer 16 for diagnostic sampling until capacity is revalidated. See reports/benchmarks/profiler_overhead_20261215.json for all contrasts, sensitivity and p99.
