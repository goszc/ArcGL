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
