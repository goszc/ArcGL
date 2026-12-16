# Voxy visibility election on Arc B580

**INVESTIGATE** · 2026-12-16 · #34, #35, #36. Leave the experiment disabled. FPS exceeded twice the control in both static UHD matrices. Movement, rare stalls and visual equivalence remain open.

## Reproduction

Windows 11, Ryzen 7 5700X, Intel Arc B580 32.0.101.8991, Minecraft 26.2, Voxy 0.2.19-beta, hidden accelerated OpenGL, shaders off. Run the frame-only static terrain case at (-2.4, 110, 244.9), yaw 180, pitch 15. Each launch starts a fresh JVM with 15 s settle, 5 s warmup and 30 s measurement. Runner 6629369246bf8b28553e37b3f46c6dbd52869aa3 uses the raster_election lane. A is native, B safe, C Auto and D Auto plus only the election flag. Use the same JAR within a matrix.

- 720p candidate 98eeef2d25876ac4a5de13ae5f460632662134a7, JAR SHA-256 6d356b38c66b64d2a36d6b9e62a815a8bcc4c904d93b21872807a1d7b3a2ede1.
- UHD local integration 806fbedfaf71bf06d32efa4f03eac1e811432045 includes the exact-size fix 40c62b8. JAR SHA-256 81d0f7cb0b0d17cf1726b2074642f35a9f8f45df901acca6ac0b5effb914d870. Both lanes used exact sizing. Window and Voxy viewport matched 3840 by 2160. Discarded earlier clamped resolution pilots and an incomplete runner transition trial.

[Aggregate data, seeds, order and bootstrap estimates](benchmarks/raster_election_20261216.json). Raw evidence remains local. Six mirrored pairs per contrast per matrix. Arithmetic FPS means and geometric paired changes answer different questions. Two-sided paired t intervals use log ratios, with Bonferroni adjustment for four primary 720p contrasts. The separate 720p confirmation below uses the same conservative level. Each UHD series has one contrast. No pooling.

| Static terrain | Launches | C FPS | D FPS | Paired gain | Interval |
|---|---:|---:|---:|---:|---|
| 720p primary | 24 | 189.83 | 230.47 | 21.49% | 98.75% [12.42, 31.29] |
| 720p repeat | 12 | 184.96 | 224.94 | 21.60% | 98.75% [16.07, 27.40] |
| UHD primary | 12 | 54.27 | 157.58 | 191.52% | 95% [163.95, 221.96] |
| UHD repeat | 12 | 58.59 | 162.94 | 179.04% | 95% [151.87, 209.15] |

720p primary A averaged 187.53 FPS and B 191.02. A to D gained 22.95% [14.40, 32.13]. C to D improved 1% low by 8.09%. The 0.1% low fell 25.40% [-65.61, 61.83] with a worst D frame of 91.44 ms. The repeat estimate fell 11.68%. Both estimates are imprecise. UHD has no native comparison.

| UHD mean | Primary C | Primary D | Repeat C | Repeat D |
|---|---:|---:|---:|---:|
| 1% low FPS | 38.61 | 113.00 | 42.10 | 121.14 |
| 0.1% low FPS | 35.93 | 86.74 | 39.27 | 97.35 |
| p99 ms | 24.94 | 8.16 | 23.07 | 7.99 |
| GPU ms | 17.82 | 6.12 | 16.69 | 5.92 |
| Geometry sections | 21794 | 21661.83 | 21776.83 | 21633.17 |

## Diagnostic observations

In the two instrumented pilot pairs the visibility raster stage within build_draw_calls fell from 1.941/1.993 to 0.171/0.167 GPU ms. The candidate reduces redundant writes when a subgroup agrees on destination and value. Opaque GPU cost rose. Temporal CPU wall fell from 3.805/4.027 to 3.082/2.948 ms. This association cannot identify a driver wait. No temporal workaround or barrier removal is justified.

Separate exploratory C to D FPS observations include rotation 185.0 to 216.8, BSL 57.5 to 66.3, 13 LOD changes 204.0 to 229.9 and verified 1080p 117.97 to 201.75. Flight varied from 180.5 to 163.1, 167.1 to 201.0 and 190.1 to 191.3. JVM pauses overlapped 19 of 36 slow candidate CPU frames on the first flight. Streaming at 207.3 to 243.8 had mismatched cache populations. These single trials cannot establish a gain.

Four separate UHD RenderTarget captures before measurement sampled every second pixel on both axes (2,073,600 samples per comparison). Cross-lane mean absolute channel errors were 2.776 and 5.538 out of 255. Repeat errors were 3.908 for C and 5.855 for D. Summed absolute RGB errors over 96 affected 0.423% and 0.305% across lanes versus 0.439% and 0.130% within lanes. Local differences remain. Animated surfaces and a roughly 0.6% lower geometry count in D prevent an equivalence claim. Section counts alone cannot establish missing terrain.

## Decision and rollback

Both UHD speed intervals clear +100% for this static camera. Correctness was unreported in the matrices. Require deterministic visibility comparison on identical resident geometry, water and transparency checks, matched flight and streaming caches, and extended tail and stability tests before promotion. Leave arcgl.experimental.rasterElection unset. Restore the lab JAR and JVM arguments after testing. No default change or release.
