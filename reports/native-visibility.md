# Native visibility election | BSL Ultra

EXP-0019, 2026-12-16, PR #38. INVESTIGATE. Keep off by default.

The native provider intercepts glShaderSource through WGL. Only the exact Intel Windows Voxy 0.2.19-beta visibility fragment sources (with or without the TAA define) match. The wrapper checks the driver and fragment subgroup capabilities. It suppresses duplicate stores when the entire subgroup agrees on section and value. Mixed subgroups retain their original stores. Other sources pass through. BSL itself is unchanged.

Use a separate lab provider with experimental=1 and raster_election=1 in arcgl.cfg. Check the native visibility applied log entry and verify successful pipeline creation. Use raster_election=0 and restart to roll back. Safe mode also bypasses interception. There is no automatic retry on GLSL compile failure. Never combine this experiment with the Java trial from #34.

## Hardware and protocol

Windows 11, Ryzen 7 5700X, B580 driver 32.0.101.8991, Minecraft 26.2, IrisVoxyRenderPipeline, BSL 10.1.8. Iris reported ULTRA with zero extra options. Shadow resolution 3072, distance 512. Hidden accelerated client with exact window, capture and viewport dimensions. Static noon, clear weather, camera (-2.4,110,244.9), yaw 180, pitch 15. Fresh JVM, settle setting 20 s, 5 s warmup, 30 s measurement. Frame-only. Same DLL in each pair. Reversed order in B. Results are exploratory with one pair per resolution per build. Do not pool binaries or compare to earlier no-shader runs.

- A MSVC Release 21c7117 SHA-256 bbbc042cd2737c01ce9a4d29b11df5f3ccbd93b3f7716786c31745a3982e7034.
- B MSVC Release c639e2d SHA-256 dc54b0fb6420e4684d88cfbdd8e7e743acbab73f73735199a8be0c667948b56b adds non-TAA recognition.
- Diagnostics JAR 40c62b8 SHA-256 e10df0946b8b78af134a45f337bb4d10bac05c14aee4703cbb314d63b9b91f71 contains no RasterTrialMixin.
- Excluded a source fingerprint probe with two extra options and a blocked trial where the client reported GL 3.3. The tested ICD accepts the original GLSL 460 shader and exposes the required subgroup operations.

## Independent GPU check

A local hidden WGL program submitted the two exact local fragment sources via the system and B provider paths. Each rendered 51 grids from 1 to 96 cells per axis at viewport sizes 64, 73, 95 and 96 where cells cover at least one pixel. Each cell wrote its own expected value. All 9216 buffer entries including untouched slots matched per draw. A one-byte source change bypassed rewriting. This covers synthetic writes only. It does not validate occlusion, motion or animated transparency in the game.

[Per-run metrics](benchmarks/native_bsl_ultra.json) include average FPS, 1% and 0.1% lows, average GPU ms and p99 frame ms. Control is ArcGL Auto with election off. Elected uses the same settings with election on.

| Build | Resolution | Control FPS | Election FPS | Control GPU ms | Election GPU ms |
|---|---|---:|---:|---:|---:|
| A | 1080p | 36.07 | 40.53 | 27.63 | 24.61 |
| B | 1080p | 36.52 | 41.85 | 27.30 | 23.82 |
| A | UHD | 15.25 | 19.18 | 65.41 | 52.03 |
| B | UHD | 15.84 | 18.83 | 63.00 | 52.99 |

Pre-window 1080p main target samples at two-pixel strides gave mean absolute RGB channel differences of 0.53/255 across B lanes versus 0.95 between A and B controls. These are static checks. No quality settings were lowered. A startup GL_INVALID_OPERATION appeared on both lanes. None appeared after weather setup in all eight logs. The startup issue remains unresolved. No matched RTX 3050 data was available. Profile shadow, terrain and composite passes separately before attributing residual time to a vendor or pass. Require movement, longer runs and paired confidence intervals before promotion.
