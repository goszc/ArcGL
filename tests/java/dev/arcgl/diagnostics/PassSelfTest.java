package dev.arcgl.diagnostics;

import com.google.gson.JsonObject;
import com.google.gson.JsonParser;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;

/**
 * Pure-JVM self-check for pass buffers, summary math and end-of-run raw export.
 * Run without Minecraft or a GPU (see docs/pass-telemetry.md); not loaded by the mod.
 */
public final class PassSelfTest {
    private PassSelfTest() {}

    public static void main(String[] args) throws Exception {
        testBufferAndRing();
        testSummaryAndExclusions();
        testRawExport();
        System.out.println("PassSelfTest: PASS");
    }

    private static void assertTrue(boolean cond, String msg) {
        if (!cond) throw new AssertionError(msg);
    }

    private static void assertEquals(long expected, long actual, String msg) {
        if (expected != actual) throw new AssertionError(msg + " expected=" + expected + " actual=" + actual);
    }

    private static void assertEquals(String expected, String actual, String msg) {
        if (!java.util.Objects.equals(expected, actual)) {
            throw new AssertionError(msg + " expected=" + expected + " actual=" + actual);
        }
    }

    private static void assertNear(double expected, double actual, double eps, String msg) {
        if (Math.abs(expected - actual) > eps) {
            throw new AssertionError(msg + " expected=" + expected + " actual=" + actual);
        }
    }

    private static void testBufferAndRing() {
        PassBuffer linear = new PassBuffer(2, false);
        assertTrue(linear.add(1, 0, "b", "s", 2, "measure", 1, 1, -1, -1, 0, 0, 10, 20, 30, 40), "linear add 1");
        assertTrue(linear.add(2, 1, "b", "s", 2, "measure", 1, 2, -1, -1, 0, 0, 11, 21, 31, 41), "linear add 2");
        assertTrue(!linear.add(3, 2, "b", "s", 2, "measure", 1, 1, -1, -1, 0, 0, 12, 22, 32, 42), "linear full");
        assertEquals(2, linear.size(), "linear size");
        PassBuffer copy = linear.copyLinear();
        assertEquals(2, copy.size(), "copy size");
        assertEquals(2, copy.frameId[copy.phys(1)], "copy order");

        PassBuffer ring = new PassBuffer(2, true);
        assertTrue(ring.add(10, 0, "b", "s", 2, "measure", 1, 1, -1, -1, 0, 0, 1, 2, 3, 4), "ring add 1");
        assertTrue(ring.add(20, 1, "b", "s", 2, "measure", 1, 1, -1, -1, 0, 0, 1, 2, 3, 4), "ring add 2");
        assertTrue(ring.add(30, 2, "b", "s", 2, "measure", 1, 1, -1, -1, 0, 0, 1, 2, 3, 4), "ring add 3");
        assertEquals(2, ring.size(), "ring size");
        PassBuffer ringCopy = ring.copyLinear();
        assertEquals(20, ringCopy.frameId[ringCopy.phys(0)], "ring oldest");
        assertEquals(30, ringCopy.frameId[ringCopy.phys(1)], "ring newest");
    }

    private static PassSummarizer.Input baseInput(PassBuffer rows, int frames, long[] gpuByFrame) {
        PassSummarizer.Input in = new PassSummarizer.Input();
        in.benchmarkId = "bench_selftest";
        in.scenario = "static_terrain";
        in.mode = PassTelemetry.MODE_PASS_TIMING;
        in.sampleEvery = 4;
        in.available = true;
        in.frameSamples = frames;
        in.gpuByFrame = gpuByFrame;
        in.rows = rows;
        in.queryStats = new JsonObject();
        in.rawExport = new JsonObject();
        return in;
    }

    private static void testSummaryAndExclusions() {
        // Frame 300 / sample index 4: render_system 5ms GPU, 2ms CPU; pipeline child 4ms/1.8ms;
        // opaque + build children 1.0/0.5ms and 0.5/0.2ms. viewport_setup top-level 0.05/0.1ms.
        PassBuffer rows = new PassBuffer(16, false);
        rows.add(300, 4, "bench_selftest", "static_terrain", 20, "measure", 1, PassCatalog.PASS_VIEWPORT_SETUP, -1, -1, 0, 0, 50_000, 100_000, 8_000_000, 2_500_000);
        rows.add(300, 4, "bench_selftest", "static_terrain", 20, "measure", 1, PassCatalog.PASS_RENDER_SYSTEM, -1, -1, 0, 0, 5_000_000, 2_000_000, 8_000_000, 2_500_000);
        rows.add(300, 4, "bench_selftest", "static_terrain", 20, "measure", 1, PassCatalog.PASS_PIPELINE, PassCatalog.PASS_RENDER_SYSTEM, 0, 0, 1, 4_000_000, 1_800_000, 8_000_000, 2_500_000);
        rows.add(300, 4, "bench_selftest", "static_terrain", 20, "measure", 1, PassCatalog.PASS_OPAQUE_TERRAIN, PassCatalog.PASS_PIPELINE, 0, 0, 2, 1_000_000, 500_000, 8_000_000, 2_500_000);
        rows.add(300, 4, "bench_selftest", "static_terrain", 20, "measure", 1, PassCatalog.PASS_BUILD_DRAW_CALLS, PassCatalog.PASS_PIPELINE, 0, 1, 2, 500_000, 200_000, 8_000_000, 2_500_000);
        long[] gpuByFrame = new long[8];
        gpuByFrame[4] = 5_500_000;
        PassSummarizer.Input in = baseInput(rows, 8, gpuByFrame);
        JsonObject summary = PassSummarizer.summarize(in);
        assertEquals(5, summary.get("sample_count").getAsInt(), "summary sample_count (pass intervals)");
        assertEquals(1, summary.get("frames_observed").getAsInt(), "summary frames_observed");
        assertEquals(1, summary.get("frames_with_resolved_gpu").getAsInt(), "frames_with_resolved_gpu");
        assertTrue(summary.get("available").getAsBoolean(), "summary available");

        JsonObject passes = summary.getAsJsonArray("passes").get(0).getAsJsonObject();
        JsonObject pipeline = null;
        JsonObject renderSystem = null;
        JsonObject translucent = null;
        for (var el : summary.getAsJsonArray("passes")) {
            JsonObject p = el.getAsJsonObject();
            String name = p.get("pass").getAsString();
            if (name.equals("voxy.pipeline")) pipeline = p;
            if (name.equals("voxy.render_system")) renderSystem = p;
            if (name.equals("voxy.translucent_terrain")) translucent = p;
        }
        assertTrue(pipeline != null && renderSystem != null && translucent != null, "catalog entries present");
        assertNear(2.5, pipeline.getAsJsonObject("exclusive_gpu_ms").get("mean").getAsDouble(), 1e-9, "pipeline exclusive gpu");
        assertNear(4.0, pipeline.getAsJsonObject("gpu_ms").get("mean").getAsDouble(), 1e-9, "pipeline inclusive gpu");
        assertNear(1.0, renderSystem.getAsJsonObject("exclusive_gpu_ms").get("mean").getAsDouble(), 1e-9, "render_system exclusive gpu");
        assertTrue(!translucent.get("observed").getAsBoolean(), "translucent not observed");
        assertTrue(translucent.get("gpu_ms").isJsonNull(), "unobserved gpu stats null, not zero");
        assertTrue(translucent.get("hook_reason").isJsonNull() || translucent.get("hook_status").getAsString().equals("version_gated_out"), "unobserved hook reason");

        JsonObject residuals = summary.getAsJsonObject("residuals");
        JsonObject unattrCpu = residuals.getAsJsonObject("unattributed_frame_cpu_ms");
        JsonObject unattrGpu = residuals.getAsJsonObject("unattributed_frame_gpu_ms");
        assertNear(0.4, unattrCpu.get("mean").getAsDouble(), 1e-9, "residual cpu");
        assertNear(0.45, unattrGpu.get("mean").getAsDouble(), 1e-9, "residual gpu");
        assertEquals(0, residuals.get("negative_cpu_residual_frames").getAsInt(), "neg cpu residual");
        assertEquals(0, residuals.get("negative_gpu_residual_frames").getAsInt(), "neg gpu residual");

        JsonObject unavailable = PassSummarizer.unavailableSummary("bench_x", "static_terrain",
                PassTelemetry.MODE_FRAME_ONLY, 4, "arcgl.passes.mode=frame-only: pass instrumentation disabled",
                new JsonObject());
        assertTrue(!unavailable.get("available").getAsBoolean(), "disabled summary unavailable");
        assertTrue(unavailable.get("passes").getAsJsonArray().size() == PassCatalog.DEFS.length, "disabled summary keeps catalog");
    }

    private static void testRawExport() throws Exception {
        Path dir = Files.createTempDirectory("arcgl-pass-selftest-");
        try {
            PassBuffer rows = new PassBuffer(4, false);
            rows.add(400, 2, "bench_raw", "static_terrain", 21, "measure", 1, PassCatalog.PASS_RENDER_SYSTEM, -1, -1, 0, 0, 2_000_000, 1_000_000, 8_000_000, 2_000_000);
            rows.add(400, 2, "bench_raw", "static_terrain", 21, "measure", 1, PassCatalog.PASS_PIPELINE, PassCatalog.PASS_RENDER_SYSTEM, 0, 0, 1, 1_500_000, 800_000, 8_000_000, 2_000_000);
            long[] gpuByFrame = new long[4];
            gpuByFrame[2] = 6_000_000;
            PassCountersBuffer.Row cr = new PassCountersBuffer.Row();
            cr.frameId = 400;
            cr.frameSampleIndex = 2;
            cr.benchmarkId = "bench_raw";
            cr.scenario = "static_terrain";
            cr.phaseId = 21;
            cr.phase = "measure";
            cr.contextId = 1;
            cr.framePeriodNs = 8_000_000;
            cr.frameCpuNs = 2_000_000;
            cr.available = true;
            cr.voxyPresent = 1;
            cr.activeSections = 9000;
            cr.geometrySectionCount = 5400;
            cr.geometryMaxSectionCount = 10000;
            cr.geometryUsedBytes = 1000;
            cr.geometryCapacityBytes = 2000;
            cr.nodeManagerHasWork = 0;
            cr.renderGenTasks = 3;
            cr.modelProcessing = 0;
            cr.modelQueuesEmpty = 1;
            cr.viewportFrameId = 77;
            cr.viewportWidth = 1280;
            cr.viewportHeight = 720;
            PassCountersBuffer counters = new PassCountersBuffer(4);
            counters.add(cr);
            JsonObject raw = PassRawExport.write(dir, "bench_raw", "static_terrain", rows, counters, gpuByFrame, 4,
                    new JsonObject(), 0, 0);
            assertTrue(raw.get("written").getAsBoolean(), "raw written");
            String jsonlName = raw.get("jsonl").getAsString();
            String csvName = raw.get("csv").getAsString();
            assertEquals("bench_raw.jsonl", jsonlName, "jsonl name");
            assertEquals("bench_raw.csv", csvName, "csv name");
            assertTrue(!raw.toString().contains(dir.toString()), "no absolute path in raw_export");
            Path jsonl = dir.resolve("arcgl-passes").resolve(jsonlName);
            Path csv = dir.resolve("arcgl-passes").resolve(csvName);
            List<String> lines = Files.readAllLines(jsonl, StandardCharsets.UTF_8);
            assertEquals(4, lines.size(), "jsonl lines (meta+2 samples+1 counter)");
            JsonObject meta = JsonParser.parseString(lines.get(0)).getAsJsonObject();
            assertEquals("arcgl.pass.meta.v1", meta.get("schema").getAsString(), "meta schema");
            JsonObject s0 = JsonParser.parseString(lines.get(1)).getAsJsonObject();
            assertEquals("arcgl.pass.sample.v1", s0.get("schema").getAsString(), "sample schema");
            assertEquals(6_000_000, s0.get("frame_gpu_ns").getAsLong(), "frame_gpu_ns paired by sample index");
            assertEquals("voxy.render_system", s0.get("pass").getAsString(), "pass name");
            JsonObject c0 = JsonParser.parseString(lines.get(3)).getAsJsonObject();
            assertEquals("arcgl.pass.counters.v1", c0.get("schema").getAsString(), "counter schema");
            assertEquals(9000, c0.getAsJsonObject("counters").get("active_sections").getAsLong(), "counter value");
            List<String> csvLines = Files.readAllLines(csv, StandardCharsets.UTF_8);
            assertEquals(3, csvLines.size(), "csv header + 2 rows");
            assertTrue(csvLines.get(0).startsWith("schema,frame_id,frame_sample_index"), "csv header");
            assertTrue(csvLines.get(1).contains("bench_raw,static_terrain,21,measure,1,voxy.render_system,2"), "csv row");

            // Counter-only export is valid as well.
            PassRawExport.write(dir, "bench_raw2", "static_terrain", null, counters, null, 4,
                    new JsonObject(), 0, 0);
            Path jsonl2 = dir.resolve("arcgl-passes").resolve("bench_raw2.jsonl");
            assertTrue(Files.exists(jsonl2), "counter-only export written");
            assertEquals(2, Files.readAllLines(jsonl2, StandardCharsets.UTF_8).size(), "counter-only lines");
        } finally {
            try (var stream = Files.walk(dir)) {
                stream.sorted(java.util.Comparator.reverseOrder()).forEach(p -> {
                    try { Files.deleteIfExists(p); } catch (Exception ignored) {}
                });
            }
        }
    }
}
