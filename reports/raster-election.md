# EXP-0015 | Visibility writer election

Hypothesis from EXP-0010 and EXP-0013. When every live fragment in a subgroup targets the same section with the same encoded value, one non-helper store suffices. For mixed groups retain the original stores. No depth, command generation, buffer lifetime, barrier or draw call changes. The shader stays inside the local JVM. No third-party code is distributed.

Opt in only on a hidden test client via -Darcgl.experimental.rasterElection=true. Requires the exact parsed fragment shader digest, Voxy 0.2.19-beta, B580 driver 32.0.101.8991 and fragment subgroup vote/ballot/basic. Remove the property and restart to revert. Treat any compile error, missing terrain, changed occlusion, visual artifact or instability as a rejection.

## Exploratory diagnostics

Two mirrored pairs from an instrumented local branch (311d51f) using the same JAR on both sides. Static 1280x720, 15 s settle, 5 s warmup, 30 s measurement, every 16th frame. Original and candidate used the same shader fingerprint. Injection was enabled for candidate launches only. No dropped rows or invalid timestamps.

| Run | FPS | Raster GPU ms | Build GPU ms | Opaque GPU ms | Temporal wall ms | p99 frame ms | Geometry |
|---|---:|---:|---:|---:|---:|---:|---:|
| Original 1 | 187.26 | 1.941 | 2.006 | 1.083 | 3.805 | 6.820 | 5435 |
| Candidate 1 | 219.05 | 0.171 | 0.251 | 1.897 | 3.082 | 5.707 | 5423 |
| Candidate 2 | 228.09 | 0.167 | 0.241 | 1.806 | 2.948 | 5.204 | 5387 |
| Original 2 | 168.63 | 1.993 | 2.080 | 1.195 | 4.027 | 8.246 | 5387 |

The higher opaque GPU time offsets part of the raster reduction. Marker attribution may move across boundaries. The second reference had a 20.15 FPS 0.1% low. No performance approval based on this small diagnostic set.

Pre-window RenderTarget captures sampled on a 2-pixel grid differed by 2.27 and 1.65 intensity levels per channel. Outliers above 96 summed absolute RGB difference were 0.033% and 0.035% versus 0.010% between references. Dynamic scene differences and geometry counts require further review. Visual equivalence is unproven.

The separately built gated JAR from 98eeef2 (SHA-256 6d356b38c66b64d2a36d6b9e62a815a8bcc4c904d93b21872807a1d7b3a2ede1) logged successful activation on the B580 in frame-only mode and completed 6992 frames. This isolated smoke is excluded from effect estimation.
