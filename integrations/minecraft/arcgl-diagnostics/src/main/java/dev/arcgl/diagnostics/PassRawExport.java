package dev.arcgl.diagnostics;

import com.google.gson.JsonArray;
import com.google.gson.JsonNull;
import com.google.gson.JsonObject;
import java.io.BufferedWriter;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.nio.file.StandardOpenOption;

/**
 * End-of-run raw pass export: one JSONL file (meta, pass samples, counter
 * snapshots) and one CSV file (pass samples) under {@code <gameDir>/arcgl-passes/}.
 * Writes happen once during asynchronous benchmark finalization, never per
 * frame. Returned metadata contains only relative artifact names and byte
 * counts (no absolute paths, no tokens).
 */
final class PassRawExport {
    static final String DIR_NAME = "arcgl-passes";

    private PassRawExport() {}

    static JsonObject write(Path gameDir, String benchmarkId, String scenario, PassBuffer rows,
                            PassCountersBuffer counters, long[] gpuByFrame, int frameSamples,
                            JsonObject queryStats, long rowsDropped, int counterRowsDropped) {
        JsonObject out = new JsonObject();
        final int rowCount = rows == null ? 0 : rows.size();
        final int counterCount = counters == null ? 0 : counters.size();
        if (rowCount == 0 && counterCount == 0) {
            out.addProperty("written", false);
            out.addProperty("reason", "no pass samples");
            out.addProperty("rows", 0);
            out.addProperty("counter_rows", 0);
            return out;
        }
        if (gameDir == null) {
            out.addProperty("written", false);
            out.addProperty("reason", "game directory unavailable");
            return out;
        }
        final String stem = safeStem(benchmarkId);
        final String jsonlName = stem + ".jsonl";
        final String csvName = stem + ".csv";
        final Path dir = gameDir.resolve(DIR_NAME);
        final Path jsonlTmp = dir.resolve(jsonlName + ".tmp");
        final Path csvTmp = dir.resolve(csvName + ".tmp");
        final Path jsonlPath = dir.resolve(jsonlName);
        final Path csvPath = dir.resolve(csvName);
        try {
            Files.createDirectories(dir);
            writeJsonl(jsonlTmp, benchmarkId, scenario, rows, counters, gpuByFrame, frameSamples,
                    queryStats, rowsDropped, counterRowsDropped);
            writeCsv(csvTmp, rows, gpuByFrame);
            moveReplace(jsonlTmp, jsonlPath);
            moveReplace(csvTmp, csvPath);
            out.addProperty("written", true);
            out.addProperty("jsonl", jsonlName);
            out.addProperty("csv", csvName);
            out.addProperty("rows", rowCount);
            out.addProperty("counter_rows", counterCount);
            out.addProperty("jsonl_bytes", Files.size(jsonlPath));
            out.addProperty("csv_bytes", Files.size(csvPath));
        } catch (Throwable t) {
            try { Files.deleteIfExists(jsonlTmp); } catch (Throwable ignored) {}
            try { Files.deleteIfExists(csvTmp); } catch (Throwable ignored) {}
            out.addProperty("written", false);
            out.addProperty("reason", t.getClass().getSimpleName());
        }
        return out;
    }

    private static String safeStem(String benchmarkId) {
        if (benchmarkId == null) return "passes";
        String s = benchmarkId.replaceAll("[^A-Za-z0-9_-]", "_");
        if (s.isEmpty()) s = "passes";
        if (s.length() > 80) s = s.substring(0, 80);
        return s;
    }

    private static void moveReplace(Path tmp, Path dst) throws IOException {
        try {
            Files.move(tmp, dst, StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE);
        } catch (IOException e) {
            Files.move(tmp, dst, StandardCopyOption.REPLACE_EXISTING);
        }
    }

    private static void writeJsonl(Path tmp, String benchmarkId, String scenario, PassBuffer rows,
                                   PassCountersBuffer counters, long[] gpuByFrame, int frameSamples,
                                   JsonObject queryStats, long rowsDropped, int counterRowsDropped) throws IOException {
        try (BufferedWriter w = Files.newBufferedWriter(tmp, StandardCharsets.UTF_8,
                StandardOpenOption.CREATE, StandardOpenOption.TRUNCATE_EXISTING, StandardOpenOption.WRITE)) {
            JsonObject meta = new JsonObject();
            meta.addProperty("schema", "arcgl.pass.meta.v1");
            meta.addProperty("benchmark_id", benchmarkId);
            if (scenario == null) meta.add("scenario_id", JsonNull.INSTANCE); else meta.addProperty("scenario_id", scenario);
            meta.addProperty("mode", PassTelemetry.MODE);
            meta.addProperty("sample_every", PassTelemetry.SAMPLE_EVERY);
            meta.addProperty("catalog_version", PassCatalog.CATALOG_VERSION);
            meta.addProperty("target_voxy_version", PassCatalog.TARGET_VOXY_VERSION);
            meta.addProperty("frames_recorded", frameSamples);
            meta.addProperty("frames_with_pass_rows", distinctFrames(rows));
            meta.addProperty("rows", rowCount(rows));
            meta.addProperty("counter_rows", counters == null ? 0 : counters.size());
            meta.addProperty("rows_dropped_buffer_full", rowsDropped);
            meta.addProperty("counter_rows_dropped_buffer_full", counterRowsDropped);
            meta.add("context_ids", contextIds(rows, counters));
            meta.add("query_stats", queryStats == null ? new JsonObject() : queryStats.deepCopy());
            meta.add("hooks", VoxyHookGate.hooksJson());
            meta.add("gaps", VoxyHookGate.gapsJson().getAsJsonArray("gaps"));
            meta.addProperty("method", PassTelemetry.METHOD);
            w.write(meta.toString());
            w.newLine();
            if (rows != null) {
                final int n = rows.size();
                for (int i = 0; i < n; i++) {
                    int p = rows.phys(i);
                    JsonObject o = new JsonObject();
                    o.addProperty("schema", "arcgl.pass.sample.v1");
                    o.addProperty("frame_id", rows.frameId[p]);
                    addNullableInt(o, "frame_sample_index", rows.frameSampleIndex[p]);
                    addNullableString(o, "benchmark_id", rows.benchmarkId[p]);
                    addNullableString(o, "scenario_id", rows.scenario[p]);
                    o.addProperty("phase_id", rows.phaseId[p]);
                    addNullableString(o, "phase", rows.phase[p]);
                    o.addProperty("context_id", rows.contextId[p]);
                    final int passId = rows.passId[p];
                    String passName = PassCatalog.name(passId);
                    o.addProperty("pass", passName != null ? passName : ("unknown_" + passId));
                    o.addProperty("pass_id", passId);
                    addNullableString(o, "parent_pass", rows.parentPassId[p] >= 0 ? PassCatalog.name(rows.parentPassId[p]) : null);
                    addNullableInt(o, "parent_instance", rows.parentInstance[p]);
                    o.addProperty("instance", rows.instance[p]);
                    o.addProperty("depth", rows.depth[p]);
                    o.addProperty("gpu_ns", rows.gpuNs[p]);
                    o.addProperty("cpu_wall_ns", rows.cpuWallNs[p]);
                    o.addProperty("frame_period_ns", rows.framePeriodNs[p]);
                    o.addProperty("frame_cpu_ns", rows.frameCpuNs[p]);
                    long fg = frameGpuNs(rows.frameSampleIndex[p], gpuByFrame);
                    if (fg > 0) o.addProperty("frame_gpu_ns", fg); else o.add("frame_gpu_ns", JsonNull.INSTANCE);
                    w.write(o.toString());
                    w.newLine();
                }
            }
            if (counters != null) {
                for (int i = 0; i < counters.size(); i++) {
                    PassCountersBuffer.Row r = counters.get(i);
                    JsonObject o = new JsonObject();
                    o.addProperty("schema", "arcgl.pass.counters.v1");
                    o.addProperty("frame_id", r.frameId);
                    addNullableInt(o, "frame_sample_index", r.frameSampleIndex);
                    addNullableString(o, "benchmark_id", r.benchmarkId);
                    addNullableString(o, "scenario_id", r.scenario);
                    o.addProperty("phase_id", r.phaseId);
                    addNullableString(o, "phase", r.phase);
                    o.addProperty("context_id", r.contextId);
                    o.addProperty("frame_period_ns", r.framePeriodNs);
                    o.addProperty("frame_cpu_ns", r.frameCpuNs);
                    o.addProperty("available", r.available);
                    if (r.unavailableReason != null) o.addProperty("unavailable_reason", r.unavailableReason);
                    else o.add("unavailable_reason", JsonNull.INSTANCE);
                    JsonObject c = new JsonObject();
                    addNullableBool(c, "voxy_present", r.voxyPresent);
                    addNullableLong(c, "active_sections", r.activeSections);
                    addNullableLong(c, "geometry_section_count", r.geometrySectionCount);
                    addNullableLong(c, "geometry_max_section_count", r.geometryMaxSectionCount);
                    addNullableLong(c, "geometry_used_bytes", r.geometryUsedBytes);
                    addNullableLong(c, "geometry_capacity_bytes", r.geometryCapacityBytes);
                    addNullableBool(c, "node_manager_has_work", r.nodeManagerHasWork);
                    addNullableLong(c, "render_gen_tasks", r.renderGenTasks);
                    addNullableLong(c, "model_processing", r.modelProcessing);
                    addNullableBool(c, "model_queues_empty", r.modelQueuesEmpty);
                    addNullableLong(c, "viewport_frame_id", r.viewportFrameId);
                    addNullableLong(c, "viewport_width", r.viewportWidth);
                    addNullableLong(c, "viewport_height", r.viewportHeight);
                    o.add("counters", c);
                    w.write(o.toString());
                    w.newLine();
                }
            }
        }
    }

    private static void writeCsv(Path tmp, PassBuffer rows, long[] gpuByFrame) throws IOException {
        try (BufferedWriter w = Files.newBufferedWriter(tmp, StandardCharsets.UTF_8,
                StandardOpenOption.CREATE, StandardOpenOption.TRUNCATE_EXISTING, StandardOpenOption.WRITE)) {
            w.write("schema,frame_id,frame_sample_index,benchmark_id,scenario_id,phase_id,phase,context_id,pass,pass_id,parent_pass,parent_instance,instance,depth,gpu_ns,cpu_wall_ns,frame_period_ns,frame_cpu_ns,frame_gpu_ns");
            w.newLine();
            if (rows == null) return;
            final int n = rows.size();
            for (int i = 0; i < n; i++) {
                int p = rows.phys(i);
                StringBuilder sb = new StringBuilder(160);
                sb.append("arcgl.pass.sample.v1,");
                sb.append(rows.frameId[p]).append(',');
                if (rows.frameSampleIndex[p] >= 0) sb.append(rows.frameSampleIndex[p]);
                sb.append(',');
                csv(sb, rows.benchmarkId[p]); sb.append(',');
                csv(sb, rows.scenario[p]); sb.append(',');
                sb.append(rows.phaseId[p]).append(',');
                csv(sb, rows.phase[p]); sb.append(',');
                sb.append(rows.contextId[p]).append(',');
                csv(sb, PassCatalog.name(rows.passId[p])); sb.append(',');
                sb.append(rows.passId[p]).append(',');
                csv(sb, rows.parentPassId[p] >= 0 ? PassCatalog.name(rows.parentPassId[p]) : null); sb.append(',');
                if (rows.parentInstance[p] >= 0) sb.append(rows.parentInstance[p]);
                sb.append(',').append(rows.instance[p]).append(',').append(rows.depth[p]).append(',');
                sb.append(rows.gpuNs[p]).append(',');
                sb.append(rows.cpuWallNs[p]).append(',');
                sb.append(rows.framePeriodNs[p]).append(',');
                sb.append(rows.frameCpuNs[p]).append(',');
                long fg = frameGpuNs(rows.frameSampleIndex[p], gpuByFrame);
                if (fg > 0) sb.append(fg);
                sb.append('\n');
                w.write(sb.toString());
            }
        }
    }

    private static long frameGpuNs(int sampleIndex, long[] gpuByFrame) {
        if (gpuByFrame == null || sampleIndex < 0 || sampleIndex >= gpuByFrame.length) return 0L;
        return gpuByFrame[sampleIndex];
    }

    private static void csv(StringBuilder sb, String s) {
        if (s == null) return;
        if (s.indexOf(',') < 0 && s.indexOf('"') < 0 && s.indexOf('\n') < 0 && s.indexOf('\r') < 0) {
            sb.append(s);
            return;
        }
        sb.append('"');
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c == '"') sb.append('"');
            sb.append(c);
        }
        sb.append('"');
    }

    private static void addNullableString(JsonObject o, String k, String v) {
        if (v == null) o.add(k, JsonNull.INSTANCE); else o.addProperty(k, v);
    }

    private static void addNullableInt(JsonObject o, String k, int v) {
        if (v < 0) o.add(k, JsonNull.INSTANCE); else o.addProperty(k, v);
    }

    private static void addNullableLong(JsonObject o, String k, long v) {
        if (v < 0) o.add(k, JsonNull.INSTANCE); else o.addProperty(k, v);
    }

    private static void addNullableBool(JsonObject o, String k, int v) {
        if (v < 0) o.add(k, JsonNull.INSTANCE); else o.addProperty(k, v != 0);
    }

    private static int rowCount(PassBuffer rows) {
        return rows == null ? 0 : rows.size();
    }

    static int distinctFrames(PassBuffer rows) {
        if (rows == null || rows.size() == 0) return 0;
        java.util.HashSet<Long> set = new java.util.HashSet<>();
        for (int i = 0; i < rows.size(); i++) set.add(rows.frameId[rows.phys(i)]);
        return set.size();
    }

    static JsonArray contextIds(PassBuffer rows, PassCountersBuffer counters) {
        java.util.TreeSet<Integer> ids = new java.util.TreeSet<>();
        if (rows != null) {
            for (int i = 0; i < rows.size(); i++) ids.add(rows.contextId[rows.phys(i)]);
        }
        if (counters != null) {
            for (int i = 0; i < counters.size(); i++) ids.add(counters.get(i).contextId);
        }
        JsonArray arr = new JsonArray();
        for (Integer id : ids) arr.add(id);
        return arr;
    }
}
