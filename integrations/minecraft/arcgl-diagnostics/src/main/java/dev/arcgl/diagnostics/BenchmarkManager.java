package dev.arcgl.diagnostics;

import com.google.gson.JsonArray;
import com.google.gson.JsonNull;
import com.google.gson.JsonObject;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.UUID;
import java.util.concurrent.CompletableFuture;
import net.minecraft.client.Minecraft;
import net.minecraft.client.player.LocalPlayer;

/**
 * Deterministic single-player benchmark orchestration. Game mutations occur on
 * the client/render thread; statistics finalization runs off-thread.
 */
final class BenchmarkManager {
    private static final int MAX_FRAME_SAMPLES = 262144;
    private static final int MAX_GPU_SAMPLES = 32768;
    private static final int MAX_JOBS = 32;
    private static final Object LOCK = new Object();
    private static final Map<String, BenchmarkJob> jobs = new LinkedHashMap<>();
    private static BenchmarkJob active = null;

    private BenchmarkManager() {}

    static JsonObject start(Minecraft mc, JsonObject req) {
        if (mc.player == null || mc.level == null) {
            throw new IllegalStateException("no world loaded; load the isolated benchmark world before starting");
        }
        String scenario = req.has("scenario") ? req.get("scenario").getAsString() : "static_terrain";
        if (!scenario.matches("[a-z0-9_]{1,40}")) throw new IllegalArgumentException("invalid scenario");
        long warmupMs = clampLong(req, "warmup_ms", 2000, 0, 600_000);
        long durationMs = clampLong(req, "duration_ms", 10_000, 500, 3_600_000);
        JsonObject options = req.has("options") && req.get("options").isJsonObject()
                ? req.getAsJsonObject("options") : new JsonObject();

        if (options.has("camera") && options.get("camera").isJsonObject()) {
            GameControl.applyCamera(mc, options.getAsJsonObject("camera"));
        }
        if (options.has("lod_distance")) {
            VoxyInspector.setLodDistance(options.get("lod_distance").getAsInt());
        }
        if (options.has("time_of_day") || options.has("weather")) {
            JsonObject ws = new JsonObject();
            if (options.has("time_of_day")) ws.add("time_of_day", options.get("time_of_day"));
            if (options.has("weather")) ws.add("weather", options.get("weather"));
            try {
                GameControl.applyWorldState(mc, ws);
            } catch (Throwable t) {
                DiagnosticsRuntime.get().errors().add("benchmark/world-state", t.toString());
            }
        }

        synchronized (LOCK) {
            if (active != null) throw new IllegalStateException("benchmark already active: " + active.id);
            BenchmarkJob job = new BenchmarkJob();
            job.id = "bench_" + UUID.randomUUID().toString().replace("-", "").substring(0, 16);
            job.scenario = scenario;
            job.warmupMs = warmupMs;
            job.durationMs = durationMs;
            job.options = options.deepCopy();
            job.startNs = System.nanoTime();
            job.state = warmupMs > 0 ? "warming_up" : "measuring";
            job.cameraStart = GameControl.cameraSnapshot(mc);
            LocalPlayer player = mc.player;
            job.startX = player.getX();
            job.startY = player.getY();
            job.startZ = player.getZ();
            job.startYaw = player.getYRot();
            job.startPitch = player.getXRot();
            job.rotationSpeedDps = optDouble(options, "degrees_per_second", 90.0, 1.0, 1440.0);
            job.flightSpeed = optDouble(options, "speed_blocks_per_sec", 32.0, 0.1, 1000.0);
            job.lodLow = (int) optDouble(options, "lod_low", 8, 1, 128);
            job.lodHigh = (int) optDouble(options, "lod_high", 32, 1, 128);
            job.lodIntervalNs = (long) (optDouble(options, "interval_ms", 2000, 50, 60_000) * 1e6);
            job.nextLodToggleNs = job.startNs + job.lodIntervalNs;
            if (job.scenario.equals("large_lod") && !options.has("lod_distance")) {
                VoxyInspector.setLodDistance(Math.max(job.lodLow, Math.min(128, 64)));
            }
            active = job;
            jobs.put(job.id, job);
            while (jobs.size() > MAX_JOBS) {
                String oldest = jobs.keySet().iterator().next();
                if (jobs.get(oldest) == active) break;
                jobs.remove(oldest);
            }
            JsonObject out = new JsonObject();
            out.addProperty("accepted", true);
            out.addProperty("benchmark_id", job.id);
            out.addProperty("state", job.state);
            out.addProperty("scenario", scenario);
            out.addProperty("warmup_ms", warmupMs);
            out.addProperty("duration_ms", durationMs);
            return out;
        }
    }

    static void onFrameBegin(long now) {
        final BenchmarkJob job;
        synchronized (LOCK) {
            job = active;
        }
        if (job == null) return;
        final String state;
        synchronized (LOCK) {
            state = job.state;
        }
        if (!"warming_up".equals(state) && !"measuring".equals(state)) return;
        Minecraft mc = Minecraft.getInstance();
        LocalPlayer player = mc.player;
        if (player == null) return;
        long elapsedNs = Math.max(0, now - job.startNs);
        double t = elapsedNs / 1e9;

        switch (job.scenario) {
            case "rotation_360" -> {
                float yaw = wrapYaw((float) (job.startYaw + job.rotationSpeedDps * t));
                GameControl.snapPose(player, job.startX, job.startY, job.startZ, yaw, job.startPitch);
            }
            case "high_speed_flight", "terrain_streaming" -> {
                double yawRad = Math.toRadians(job.startYaw);
                double pitchRad = Math.toRadians(job.startPitch);
                double dx = -Math.sin(yawRad) * Math.cos(pitchRad) * job.flightSpeed;
                double dy = -Math.sin(pitchRad) * job.flightSpeed;
                double dz = Math.cos(yawRad) * Math.cos(pitchRad) * job.flightSpeed;
                if (job.options.has("velocity") && job.options.get("velocity").isJsonObject()) {
                    JsonObject v = job.options.getAsJsonObject("velocity");
                    dx = v.has("x") ? v.get("x").getAsDouble() : 0;
                    dy = v.has("y") ? v.get("y").getAsDouble() : 0;
                    dz = v.has("z") ? v.get("z").getAsDouble() : 0;
                }
                GameControl.snapPose(player, job.startX + dx * t, job.startY + dy * t, job.startZ + dz * t,
                        job.startYaw, job.startPitch);
            }
            case "rapid_lod_changes" -> {
                if (now >= job.nextLodToggleNs) {
                    int next = (job.lodToggleCount % 2 == 0) ? job.lodHigh : job.lodLow;
                    if (VoxyInspector.setLodDistance(next)) job.lodToggleCount++;
                    else if (job.lodToggleCount == 0) {
                        // record one failure only; keep benchmark moving
                        DiagnosticsRuntime.get().errors().add("benchmark/lod", "Voxy render distance setter unavailable");
                        job.lodToggleCount = -1_000_000;
                    }
                    job.nextLodToggleNs = now + job.lodIntervalNs;
                }
            }
            default -> {
                // static_terrain, large_lod, dense_forest, mountains, water, cold/warm cache, stability:
                // camera remains where it was set before measurement.
            }
        }
    }

    static void onFrameEnd(long periodNs, long renderNs, long now) {
        BenchmarkJob toFinish = null;
        boolean completedByTime = false;
        synchronized (LOCK) {
            BenchmarkJob job = active;
            if (job == null) return;
            long elapsedNs = Math.max(0, now - job.startNs);
            long warmupNs = job.warmupMs * 1_000_000L;
            long totalNs = warmupNs + job.durationMs * 1_000_000L;
            if ("warming_up".equals(job.state) && elapsedNs >= warmupNs) {
                job.state = "measuring";
            }
            if ("measuring".equals(job.state)) {
                if (job.samples < MAX_FRAME_SAMPLES) {
                    job.periods[job.samples] = periodNs;
                    job.renderNs[job.samples] = renderNs;
                    job.samples++;
                } else {
                    job.samplesDropped++;
                }
                if (elapsedNs >= totalNs) {
                    toFinish = job;
                    completedByTime = true;
                }
            }
        }
        if (toFinish != null) finishJob(toFinish, completedByTime);
    }

    static void onGpuSample(long gpuNs) {
        BenchmarkJob job;
        synchronized (LOCK) {
            job = active;
            if (job == null || !"measuring".equals(job.state)) return;
            if (job.gpuSamples < MAX_GPU_SAMPLES) {
                job.gpuSamplesList[job.gpuSamples++] = gpuNs;
            }
        }
    }

    static JsonObject stop() {
        BenchmarkJob job;
        synchronized (LOCK) {
            job = active;
        }
        if (job == null) throw new IllegalStateException("no active benchmark");
        finishJob(job, false);
        JsonObject out = new JsonObject();
        out.addProperty("accepted", true);
        out.addProperty("benchmark_id", job.id);
        out.addProperty("note", "stopping/finalizing; poll GET /jobs/" + job.id);
        return out;
    }

    private static void finishJob(BenchmarkJob job, boolean naturalEnd) {
        synchronized (LOCK) {
            if (job.state.equals("finalizing") || job.state.equals("completed") || job.state.equals("stopped")) {
                return;
            }
            job.state = "finalizing";
            job.measuredEndNs = System.nanoTime();
            job.cameraEnd = GameControl.cameraSnapshot(Minecraft.getInstance());
        }
        final int sampleCount = job.samples;
        final long[] periods = new long[sampleCount];
        final long[] render = new long[sampleCount];
        final long[] gpu = new long[job.gpuSamples];
        System.arraycopy(job.periods, 0, periods, 0, sampleCount);
        System.arraycopy(job.renderNs, 0, render, 0, sampleCount);
        System.arraycopy(job.gpuSamplesList, 0, gpu, 0, job.gpuSamples);
        final String id = job.id;
        final String scenario = job.scenario;
        final long warmupMs = job.warmupMs;
        final long durationMs = job.durationMs;
        final long measuredMs = Math.max(0, (job.measuredEndNs - job.startNs) / 1_000_000L);
        final int dropped = job.samplesDropped;
        final int lodChanges = Math.max(0, job.lodToggleCount);
        final JsonObject options = job.options.deepCopy();
        final JsonObject cameraStart = job.cameraStart;
        final JsonObject cameraEnd = job.cameraEnd;
        final boolean endedNaturally = naturalEnd;

        CompletableFuture.runAsync(() -> {
            try {
                StatsUtil.Summary s = StatsUtil.summarize(periods, sampleCount);
                StatsUtil.Summary r = StatsUtil.summarize(render, sampleCount);
                StatsUtil.fillGpu(s, gpu, gpu.length);
                JsonObject result = new JsonObject();
                result.addProperty("schema", "arcgl.benchmark.result.v1");
                result.addProperty("benchmark_id", id);
                result.addProperty("scenario", scenario);
                result.addProperty("warmup_ms", warmupMs);
                result.addProperty("requested_duration_ms", durationMs);
                result.addProperty("measured_elapsed_ms", measuredMs);
                result.addProperty("frames", sampleCount);
                result.addProperty("frames_dropped_buffer_full", dropped);
                result.addProperty("ended_naturally", endedNaturally);
                result.add("avg_fps", nullable(s.avgFps));
                result.add("median_fps", nullable(s.medianFps));
                result.add("low_1pct_fps", nullable(s.low1Fps));
                result.add("low_0_1pct_fps", nullable(s.low01Fps));
                result.add("frame_time_ms", frameJson(s.avgMs, s.medianMs, s.p95Ms, s.p99Ms, s.p999Ms, s.minMs, s.maxMs));
                result.add("render_cpu_ms", frameJson(r.avgMs, r.medianMs, r.p95Ms, r.p99Ms, r.p999Ms, r.minMs, r.maxMs));
                JsonObject gj = new JsonObject();
                boolean gpuOk = s.gpuSamples > 0;
                gj.addProperty("available", gpuOk);
                gj.addProperty("samples", s.gpuSamples);
                gj.add("avg_ms", nullable(s.gpuAvgMs));
                gj.add("p50_ms", nullable(s.gpuP50Ms));
                gj.add("p95_ms", nullable(s.gpuP95Ms));
                gj.add("p99_ms", nullable(s.gpuP99Ms));
                gj.addProperty("method", "asynchronous GL_TIME_ELAPSED query pool around Minecraft.renderFrame; no glFinish");
                if (!gpuOk) gj.addProperty("reason", FrameTelemetry.gpuReason());
                result.add("gpu_time_ms", gj);
                result.add("camera_start", cameraStart);
                result.add("camera_end", cameraEnd);
                result.add("options", options);
                result.addProperty("lod_toggles", lodChanges);
                result.add("voxy", VoxyInspector.collect());

                synchronized (LOCK) {
                    job.result = result;
                    job.state = endedNaturally ? "completed" : "stopped";
                    job.completedAtMs = System.currentTimeMillis();
                }
            } catch (Throwable t) {
                synchronized (LOCK) {
                    job.state = "failed";
                    job.error = t.getClass().getSimpleName() + ": " + t.getMessage();
                }
            } finally {
                synchronized (LOCK) {
                    if (active == job) active = null;
                }
            }
        });
    }

    static JsonObject getJob(String id) {
        BenchmarkJob job;
        synchronized (LOCK) {
            job = jobs.get(id);
            if (job == null) return null;
            return job.toJson();
        }
    }

    static JsonObject activeSummary() {
        synchronized (LOCK) {
            if (active == null) {
                JsonObject o = new JsonObject();
                o.addProperty("active", false);
                return o;
            }
            JsonObject o = new JsonObject();
            o.addProperty("active", true);
            o.addProperty("benchmark_id", active.id);
            o.addProperty("scenario", active.scenario);
            o.addProperty("state", active.state);
            o.addProperty("frames", active.samples);
            return o;
        }
    }

    private static JsonObject frameJson(Double avg, Double median, Double p95, Double p99, Double p999, Double min, Double max) {
        JsonObject o = new JsonObject();
        o.add("avg", nullable(avg));
        o.add("median", nullable(median));
        o.add("p95", nullable(p95));
        o.add("p99", nullable(p99));
        o.add("p999", nullable(p999));
        o.add("min", nullable(min));
        o.add("max", nullable(max));
        return o;
    }

    private static com.google.gson.JsonElement nullable(Double value) {
        return value == null || value.isNaN() || value.isInfinite() ? JsonNull.INSTANCE : new com.google.gson.JsonPrimitive(value);
    }

    private static float wrapYaw(float yaw) {
        return ((yaw + 180f) % 360f + 360f) % 360f - 180f;
    }

    private static long clampLong(JsonObject o, String key, long def, long min, long max) {
        if (!o.has(key)) return def;
        long v = o.get(key).getAsLong();
        if (v < min || v > max) throw new IllegalArgumentException(key + " outside [" + min + "," + max + "]");
        return v;
    }

    private static double optDouble(JsonObject o, String key, double def, double min, double max) {
        if (!o.has(key)) return def;
        double v = o.get(key).getAsDouble();
        if (!Double.isFinite(v) || v < min || v > max) return def;
        return v;
    }

    private static final class BenchmarkJob {
        String id;
        String scenario;
        long warmupMs;
        long durationMs;
        JsonObject options = new JsonObject();
        volatile String state = "warming_up";
        volatile String error = null;
        volatile JsonObject result = null;
        long startNs;
        long measuredEndNs;
        long completedAtMs;
        final long[] periods = new long[MAX_FRAME_SAMPLES];
        final long[] renderNs = new long[MAX_FRAME_SAMPLES];
        int samples = 0;
        int samplesDropped = 0;
        final long[] gpuSamplesList = new long[MAX_GPU_SAMPLES];
        int gpuSamples = 0;
        double startX, startY, startZ;
        float startYaw, startPitch;
        double rotationSpeedDps = 90.0;
        double flightSpeed = 32.0;
        int lodLow = 8, lodHigh = 32;
        long lodIntervalNs = 2_000_000_000L;
        long nextLodToggleNs;
        int lodToggleCount = 0;
        JsonObject cameraStart;
        JsonObject cameraEnd;

        JsonObject toJson() {
            JsonObject o = new JsonObject();
            String st = state;
            o.addProperty("schema", "arcgl.benchmark.job.v1");
            o.addProperty("benchmark_id", id);
            o.addProperty("scenario", scenario);
            o.addProperty("state", st);
            o.addProperty("warmup_ms", warmupMs);
            o.addProperty("duration_ms", durationMs);
            long end = st.equals("finalizing") || st.equals("completed") || st.equals("stopped")
                    ? measuredEndNs : System.nanoTime();
            o.addProperty("elapsed_ms", Math.max(0, (end - startNs) / 1_000_000L));
            o.addProperty("frames", samples);
            if (error != null) o.addProperty("error", error); else o.add("error", JsonNull.INSTANCE);
            if (result != null) o.add("result", result.deepCopy()); else o.add("result", JsonNull.INSTANCE);
            return o;
        }
    }
}
