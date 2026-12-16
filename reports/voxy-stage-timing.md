# Voxy 0.2.19-beta stage timing

Read-only inspection of the deployed JAR with javap -p -c and shader resource inspection identified five producer submissions. The existing 2.5854 ms parent includes rasterization, state changes and synchronization. It cannot be attributed to command compute alone.

| Child | Submission | Observation |
|---|---|---|
| prep | direct compute | one local invocation |
| raster_cull | indirect elements | depth-tested visibility, color and depth writes masked |
| command_gen | indirect compute | 128 lanes, atomic reservations for opaque and temporal ranges, translucent distance bins |
| prefix_sum | direct compute | shared scan, shader selection depends on capabilities |
| translucent_gen | indirect compute | 128 lanes, atomic bin cursor |

The opaque and temporal paths share renderTerrain. Group terrain_barrier and terrain_mdic by parent. The barrier mask is 8256. No replacement, reordering, readback or barrier removal. The command offsets and indirect dispatch dimensions depend on producer code. A workgroup-size change alone could silently skip sections.

Build with Gradle and JDK 25. In ArcGL Lab only, add -Darcgl.passes.mode=pass-timing -Darcgl.passes.sample_every=16 -Darcgl.passes.stages=true -Darcgl.trace.frames=true to the hidden configuration. Use tools/run_benchmark.py --launch --quit --no-capture --duration-ms 30000 --warmup-ms 5000 --settle-seconds 15. Verify the renderer, child counts, drops and parent links in the local JSONL. Child GPU spans include command stream effects. CPU wall includes timestamp submission and is not an isolated API duration. Compare with stages off before interpreting stalls.

The optional frames CSV in arcgl-passes joins on frame_id and zero-based sample index. Period is start-to-start ending at this frame start. Render wall and thread CPU refer to the current render invocation, with small differences in marker placement. end_ns uses System.nanoTime. ThreadMXBean resolution may be coarse on Windows. Off CPU includes preemption, blank cells indicate missing or inconsistent samples. No inference of driver wait from subtraction alone.

active_sections calls WorldEngine.getActiveSectionCount which delegates to ActiveSectionTracker.getLoadedCacheCount. This is CPU cache occupancy. Resident renderer geometry can persist with zero loaded cache entries. Use the separate geometry count to assess resident sections.

Rollback by removing both diagnostic properties and restoring the prior lab JAR after shutdown. No optimization enabled.

## EXP-0010 | Hidden B580 validation

JDK 25 build 38f9be9, diagnostic JAR SHA-256 a233fca1e87e12a81a53d0fb30f84a78c97c2c767d33bf8e6db801ed13ed4343. PR #21 Release DLL, driver 32.0.101.8991, Voxy 0.2.19-beta, static 1280x720, 15 s settle, 5 s warmup, 30 s measurement, every 16th frame. First run with stages and frame trace only. Second with additional call instrumentation and sensor sampling. Both hidden on Intel Arc B580, no dropped pass rows or invalid samples. The second call trace failed its completeness check and is excluded from call-level analysis. These are diagnostics with different instrumentation, not an A/B benchmark.

| Metric (mean ms) | First | Second |
|---|---:|---:|
| Frames / sampled | 4699 / 293 | 4450 / 278 |
| GPU build | 2.42986 | 2.56301 |
| GPU prep | 0.00393 | 0.00408 |
| GPU raster cull | 2.28696 | 2.38183 |
| GPU raster cull p95 | 3.05453 | 3.26742 |
| GPU command generation | 0.01093 | 0.01125 |
| GPU prefix | 0.00519 | 0.00423 |
| GPU translucent generation | 0.01082 | 0.01362 |
| Temporal GPU | 0.33709 | 0.36267 |
| Temporal CPU wall | 4.51938 | 4.67888 |
| Temporal MDIC marker CPU wall | 4.51586 | 4.67321 |
| Temporal barrier CPU wall | 0.00013 | 0.00022 |

The raster draw accounts for 94.1% and 92.9% of inclusive build GPU. Child timings do not sum to the parent because setup, barriers and gaps are outside them. Investigate visibility raster coverage and overdraw first. No evidence supports changing compute workgroup size or atomic aggregation here. CPU time is highly quantized in this Windows JVM. Use aggregate CPU and scheduler evidence before attributing off-CPU time. No performance change or visual equivalence claim.
