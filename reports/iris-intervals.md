# Iris GPU groups, 2026-12-16

EXP-0020, PR #39, diagnostic code e16428e, native MSVC c639e2d. Windows 11, Ryzen 5700X, B580 driver 32.0.101.8991, Minecraft 26.2, Iris 1.11.2, BSL 10.1.8 Ultra with zero extra options, hidden 1920x1080, fixed noon camera. Separate 30 s runs after 5 s warmup. Opt in with -Darcgl.trace.iris=true and analyze the local log with tools/iris_intervals.py. Every eighth measured frame sampled. Hardware timing includes marker overhead. No statistical acceptance from single runs.

Voxy 0.2.19-beta on with native visibility election averaged 43.48 FPS (22.924 GPU ms). With Voxy disabled in config and election off the same camera averaged 167.50 FPS (5.936 GPU ms). Geometry differs. The off run completed before a reporting script expected a missing pipeline name. Verified disabled renderer, preset, hidden size and natural completion separately.

## Exclusive Iris intervals in ms per sampled frame

Group boundaries can contain external renderer work. Unmarked work is outside. Missing labels have no reported interval.

| Group | On (163 frames) | Off (628 frames) |
|---|---:|---:|
| Terrain solid | 18.06027 | 0.83372 |
| Shadow Terrain solid | 2.13391 | 2.17553 |
| Terrain translucent | 1.08653 | 0.88404 |
| deferred/deferred1 | 0.34367 | 0.23725 |
| Shadow Terrain translucent | 0.28485 | 0.28915 |
| outside | 0.25325 | 0.29359 |
| composite/composite | 0.1993 | 0.20059 |
| composite/composite7 | 0.15307 | 0.15016 |
| composite/composite4 | 0.1499 | 0.14481 |
| Shadow Entities | 0.14755 | 0.14922 |
| deferred/deferred | 0.12006 | 0.07341 |
| Sky | 0.10626 | 0.10664 |
| composite/composite5 | 0.0995 | 0.09856 |
| composite/composite6 | 0.0905 | 0.0811 |
| Hand solid | 0.04836 | 0.06299 |
| composite/composite1 | 0.04183 | 0.04038 |
| final | 0.03903 | 0.04786 |
| composite | 0.02422 | 0.02115 |
| Clouds | 0.01906 | 0.01901 |
| deferred | 0.01446 | 0.02108 |
| Particles | 0.01048 | 0.03649 |
| Moon | 0.00584 | 0.00646 |
| Sun | 0.00514 | 0.00544 |
| Hand translucent | 0.00426 | 0.00425 |
| GUI | 0.00102 | 0.00142 |
| Clear textures | 0.00102 | 0.00381 |
| Sunset | 0.00098 | 0.00112 |
| prepare | 0.00097 | 0.00115 |
| shadowcomp | 0.00094 | 0.00105 |
| Custom sky | 0.00093 | 0.00114 |
| Rain snow | 0.00093 | 0.00125 |
| World border | 0.00093 | 0.00104 |
| begin | 0.00092 | 0.00135 |

## Separate inclusive renderer markers

Additional pass-timing run with sample_every=8, 159 measured samples per single-invocation stage, 42.28 FPS, 23.57 GPU ms. Nested times overlap with the table above and one another. No dropped marker queries.

| Stage | Mean ms per call | Calls per sampled frame |
|---|---:|---:|
| voxy.viewport_setup | 0.0013 | 2.0 |
| voxy.render_system | 8.5977 | 2.0 |
| voxy.bounds_render | 0.0393 | 1.0 |
| voxy.depth_clear | 0.0010 | 1.0 |
| voxy.pipeline | 17.1081 | 1.0 |
| voxy.depth_stencil_setup | 0.0394 | 1.0 |
| voxy.opaque_terrain | 5.8290 | 1.0 |
| voxy.hiz_build | 0.0749 | 1.0 |
| voxy.node_update | 0.0047 | 1.0 |
| voxy.node_cleaner | 0.0019 | 1.0 |
| voxy.traversal_culling | 0.0995 | 1.0 |
| voxy.build_draw_calls | 0.1899 | 1.0 |
| voxy.temporal | 6.4562 | 1.0 |
| voxy.post_iris_depth | 0.0934 | 1.0 |
| voxy.translucent_terrain | 4.1472 | 1.0 |
| voxy.finish_blit | 0.0035 | 1.0 |

## EXP-0021 | Early indirect submission

Local MinGW diagnostic bfb1cc5 with native visibility enabled on both sides, frame-only, one pair, same preset and camera. Explicit glFlush before indirect count draws changed 42.64 to 41.78 FPS and 23.37 to 23.87 GPU ms. Activation verified. REJECT for lack of benefit. No shipping change. Next isolate geometry and fragment costs using pipeline statistics. Do not remove barriers, change draw counts or lower quality. No evidence for a universal optimization or 60 FPS with Voxy.
