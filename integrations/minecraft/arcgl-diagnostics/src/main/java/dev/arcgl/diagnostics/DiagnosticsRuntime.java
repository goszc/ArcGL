package dev.arcgl.diagnostics;

import com.google.gson.GsonBuilder;
import com.google.gson.JsonArray;
import com.google.gson.JsonElement;
import com.google.gson.JsonNull;
import com.google.gson.JsonObject;
import java.lang.management.GarbageCollectorMXBean;
import java.lang.management.ManagementFactory;
import java.lang.management.MemoryUsage;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardOpenOption;
import java.security.SecureRandom;
import java.time.Instant;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.HexFormat;
import java.util.List;
import java.util.concurrent.Callable;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.CompletionException;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;
import net.fabricmc.loader.api.FabricLoader;
import net.fabricmc.loader.api.ModContainer;
import net.minecraft.client.Minecraft;
import net.minecraft.client.Options;
import net.minecraft.client.multiplayer.ClientLevel;
import net.minecraft.client.player.LocalPlayer;
import com.mojang.blaze3d.systems.RenderSystem;

/** Owns the diagnostics session, threads, HTTP server and read-only telemetry assembly. */
final class DiagnosticsRuntime {
    private Path gameDir;
    private Path sessionFile;
    private String sessionId;
    private String token;
    private int requestedPort = 8765;
    private DiagnosticsHttpServer server;
    private final ErrorLog errorLog = new ErrorLog();
    private final String startedAtUtc = Instant.now().toString();
    private final long startMs = System.currentTimeMillis();
    private final long startNs = System.nanoTime();
    private volatile String modVersion = "0.1.0";
    private volatile JsonObject hardwareCache;
    private volatile boolean stopping = false;
    private int tickCounter = 0;

    static DiagnosticsRuntime get() {
        return ArcGlDiagnostics.get();
    }

    ErrorLog errors() {
        return errorLog;
    }

    Path gameDir() {
        return gameDir;
    }

    String sessionId() {
        return sessionId;
    }

    void start() {
        try {
            gameDir = FabricLoader.getInstance().getGameDir();
            sessionId = "ses_" + randomHex(12);
            for (ModContainer c : FabricLoader.getInstance().getAllMods()) {
                if (c.getMetadata().getId().equals(ArcGlDiagnostics.MOD_ID)) {
                    modVersion = c.getMetadata().getVersion().getFriendlyString();
                    break;
                }
            }
            if (!Boolean.parseBoolean(System.getProperty("arcgl.diag.enabled", "true"))) {
                ArcGlDiagnostics.LOGGER.info("ArcGL Diagnostics disabled by arcgl.diag.enabled=false");
                return;
            }
            try {
                requestedPort = Integer.parseInt(System.getProperty("arcgl.diag.port", "8765"));
            } catch (NumberFormatException e) {
                requestedPort = 8765;
            }
            if (requestedPort < 0 || requestedPort > 65535) requestedPort = 8765;
            token = System.getProperty("arcgl.diag.token", "");
            if (token == null || token.length() < 16) token = randomHex(32);

            sessionFile = gameDir.resolve("arcgl-diagnostics-session.json");
            server = new DiagnosticsHttpServer(this, requestedPort, token);
            server.start();
            writeSessionFile();
            ArcGlDiagnostics.LOGGER.info("ArcGL Diagnostics {} listening on 127.0.0.1:{} (session {})",
                    modVersion, server.port(), sessionId);
        } catch (Throwable t) {
            errorLog.add("runtime/start", t.getClass().getSimpleName() + ": " + t.getMessage());
            ArcGlDiagnostics.LOGGER.error("ArcGL Diagnostics failed to start HTTP control interface: {}", t.toString());
        }
    }

    void stop() {
        if (stopping) return;
        stopping = true;
        try {
            FrameTelemetry.onClientStopping();
        } catch (Throwable ignored) {}
        try {
            if (server != null) server.stop();
        } catch (Throwable ignored) {}
        try {
            if (sessionFile != null) Files.deleteIfExists(sessionFile);
        } catch (Throwable ignored) {}
        ArcGlDiagnostics.LOGGER.info("ArcGL Diagnostics stopped");
    }

    int port() {
        return server == null ? -1 : server.port();
    }

    private void writeSessionFile() throws Exception {
        JsonObject o = new JsonObject();
        o.addProperty("schema", "arcgl.diagnostics.session.v1");
        o.addProperty("port", server.port());
        o.addProperty("token", token);
        o.addProperty("pid", ProcessHandle.current().pid());
        o.addProperty("session_id", sessionId);
        o.addProperty("started_at_utc", startedAtUtc);
        o.addProperty("mod_id", ArcGlDiagnostics.MOD_ID);
        o.addProperty("mod_version", modVersion);
        o.addProperty("game_dir", gameDir.toAbsolutePath().toString());
        Files.createDirectories(gameDir);
        Files.writeString(sessionFile, new GsonBuilder().setPrettyPrinting().create().toJson(o),
                StandardCharsets.UTF_8, StandardOpenOption.CREATE, StandardOpenOption.TRUNCATE_EXISTING, StandardOpenOption.WRITE);
    }

    void decorate(JsonObject body, boolean ok) {
        if (!body.has("schema")) body.addProperty("schema", "arcgl.diagnostics.v1");
        if (!body.has("ok")) body.addProperty("ok", ok);
        if (!body.has("session_id") && sessionId != null) body.addProperty("session_id", sessionId);
        body.addProperty("timestamp_ms", System.currentTimeMillis());
        body.addProperty("monotonic_ms", System.nanoTime() / 1_000_000L);
    }

    void onClientTick(Minecraft mc) {
        FrameTelemetry.onClientTick();
        if (++tickCounter >= 20) {
            tickCounter = 0;
            try {
                for (String m : GlIntrospection.pollDeviceDebugMessages()) errorLog.add("opengl/device", m);
            } catch (Throwable ignored) {}
        }
    }

    JsonObject callOnClientThread(Callable<JsonObject> task, long timeoutMs) throws Exception {
        Minecraft mc = Minecraft.getInstance();
        if (mc == null) throw new IllegalStateException("Minecraft instance unavailable");
        if (mc.isSameThread()) return task.call();
        CompletableFuture<JsonObject> future = mc.submit(() -> {
            try {
                return task.call();
            } catch (Exception e) {
                throw new CompletionException(e);
            }
        });
        try {
            return future.get(timeoutMs, TimeUnit.MILLISECONDS);
        } catch (TimeoutException e) {
            throw new IllegalStateException("timed out waiting for Minecraft client thread");
        } catch (ExecutionException e) {
            Throwable cause = e.getCause();
            if (cause instanceof CompletionException && cause.getCause() != null) cause = cause.getCause();
            if (cause instanceof Exception ex) throw ex;
            throw new IllegalStateException(String.valueOf(cause));
        }
    }

    JsonObject statusJson() throws Exception {
        return callOnClientThread(this::buildStatus, 5000);
    }

    JsonObject hardwareJson() throws Exception {
        return callOnClientThread(this::buildHardware, 5000);
    }

    JsonObject metricsJson() throws Exception {
        return callOnClientThread(this::buildMetrics, 5000);
    }

    JsonObject renderingJson() throws Exception {
        return callOnClientThread(this::buildRendering, 5000);
    }

    JsonObject voxyJson() throws Exception {
        return callOnClientThread(VoxyInspector::collect, 5000);
    }

    JsonObject errorsJson() throws Exception {
        return callOnClientThread(() -> {
            for (String m : GlIntrospection.pollDeviceDebugMessages()) errorLog.add("opengl/device", m);
            JsonObject o = new JsonObject();
            o.addProperty("count", errorLog.size());
            o.add("entries", errorLog.toJsonArray(100));
            o.addProperty("note", "newest first; bounded in-memory ring of ArcGL Diagnostics errors and GL device messages; application GL error queue is never consumed");
            return o;
        }, 4000);
    }

    JsonObject jobJson(String id) {
        return BenchmarkManager.getJob(id);
    }

    JsonObject jobPassesJson(String id) {
        return BenchmarkManager.getJobPasses(id);
    }

    /** Live pass profiling status/recent summary; safe off the render thread (no GL calls). */
    JsonObject passesStatusJson() {
        return PassTelemetry.statusJson();
    }

    private JsonObject buildHardware() {
        JsonObject cached = hardwareCache;
        if (cached == null) {
            JsonObject hw = GlIntrospection.hardware();
            hw.add("mods", buildMods());
            hw.addProperty("arcgl_diagnostics_version", modVersion);
            hardwareCache = hw;
            cached = hw;
        }
        return cached.deepCopy();
    }

    private JsonArray buildMods() {
        List<ModContainer> mods = new ArrayList<>(FabricLoader.getInstance().getAllMods());
        mods.sort(Comparator.comparing(m -> m.getMetadata().getId()));
        JsonArray arr = new JsonArray();
        for (ModContainer m : mods) {
            JsonObject o = new JsonObject();
            o.addProperty("id", m.getMetadata().getId());
            o.addProperty("name", m.getMetadata().getName());
            o.addProperty("version", m.getMetadata().getVersion().getFriendlyString());
            arr.add(o);
        }
        return arr;
    }

    private JsonObject buildStatus() {
        Minecraft mc = Minecraft.getInstance();
        JsonObject hw = buildHardware();
        JsonObject frames = summaryJson(FrameTelemetry.snapshotSummary());
        JsonObject world = GameControl.worldSnapshot(mc);
        JsonObject camera = GameControl.cameraSnapshot(mc);
        JsonObject voxy = VoxyInspector.collect();
        boolean ready = mc.level != null && mc.player != null && !mc.isPaused() && FrameTelemetry.isRenderThreadActive();
        JsonObject o = new JsonObject();
        o.addProperty("ready", ready);
        o.addProperty("renderer", hw.has("gl_renderer") ? hw.get("gl_renderer").getAsString() : null);
        o.addProperty("gl_vendor", hw.has("gl_vendor") ? hw.get("gl_vendor").getAsString() : null);
        o.addProperty("gl_version", hw.has("gl_version") ? hw.get("gl_version").getAsString() : null);
        o.addProperty("world_loaded", mc.level != null && mc.player != null);
        o.addProperty("paused", mc.isPaused());
        o.addProperty("frame_time_ms", frames.has("avg_ms") && !frames.get("avg_ms").isJsonNull()
                ? frames.get("avg_ms").getAsDouble() : null);
        o.addProperty("frame_time_last_ms", mc.getFrameTimeNs() / 1e6);
        o.addProperty("gpu_time_ms", frames.has("gpu_time_ms") && frames.getAsJsonObject("gpu_time_ms").has("avg_ms")
                && !frames.getAsJsonObject("gpu_time_ms").get("avg_ms").isJsonNull()
                ? frames.getAsJsonObject("gpu_time_ms").get("avg_ms").getAsDouble() : null);
        o.addProperty("gpu_timer_available", FrameTelemetry.isGpuAvailable());
        o.addProperty("gpu_timer_reason", FrameTelemetry.gpuReason());
        o.addProperty("loaded_chunks", world.has("loaded_chunks") ? world.get("loaded_chunks").getAsInt() : null);
        o.addProperty("voxy_mod_loaded", voxy.has("mod_loaded") && voxy.get("mod_loaded").getAsBoolean());
        o.addProperty("voxy_enabled", voxy.has("render_system_present") && voxy.get("render_system_present").getAsBoolean());
        if (voxy.has("active_lod_distance_sections") && voxy.get("active_lod_distance_sections").isJsonPrimitive()) {
            o.addProperty("voxy_lod_distance_sections", voxy.get("active_lod_distance_sections").getAsInt());
        } else if (voxy.has("config") && voxy.getAsJsonObject("config").has("section_render_distance")) {
            o.addProperty("voxy_lod_distance_sections", voxy.getAsJsonObject("config").get("section_render_distance").getAsDouble());
        } else {
            o.add("voxy_lod_distance_sections", JsonNull.INSTANCE);
        }
        o.addProperty("render_distance_chunks", mc.options.getEffectiveRenderDistance());
        o.addProperty("frame_cap", mc.options.framerateLimit().get());
        o.addProperty("vsync", mc.options.enableVsync().get());
        o.addProperty("render_thread_active", FrameTelemetry.isRenderThreadActive());
        o.add("world", world);
        o.add("camera", camera);
        o.add("benchmark", BenchmarkManager.activeSummary());
        o.addProperty("error_count", errorLog.size());
        o.addProperty("mod_version", modVersion);
        o.addProperty("pid", ProcessHandle.current().pid());
        o.addProperty("session_id", sessionId);
        o.addProperty("port", port());
        o.addProperty("uptime_ms", (System.nanoTime() - startNs) / 1_000_000L);
        return o;
    }

    private JsonObject buildMetrics() {
        Minecraft mc = Minecraft.getInstance();
        StatsUtil.Summary s = FrameTelemetry.snapshotSummary();
        JsonObject o = new JsonObject();
        o.add("frame_stats", summaryJson(s));
        o.addProperty("frame_time_last_ms", mc.getFrameTimeNs() / 1e6);
        o.addProperty("minecraft_fps", mc.getFps());
        o.addProperty("render_cpu_p95_ms", FrameTelemetry.renderingTimeNsSnapshot() / 1e6);
        JsonObject rt = new JsonObject();
        rt.addProperty("name", FrameTelemetry.renderThreadName());
        rt.addProperty("active", FrameTelemetry.isRenderThreadActive());
        rt.addProperty("last_frame_age_ms", finiteOrNull(FrameTelemetry.lastFrameAgeMs()));
        rt.addProperty("last_client_tick_age_ms", finiteOrNull(FrameTelemetry.lastClientTickAgeMs()));
        rt.addProperty("current_thread_is_client_thread", mc.isSameThread());
        o.add("render_thread", rt);

        JsonObject gpu = new JsonObject();
        gpu.addProperty("available", FrameTelemetry.isGpuAvailable());
        gpu.addProperty("reason", FrameTelemetry.gpuReason());
        gpu.addProperty("samples", s.gpuSamples);
        gpu.add("avg_ms", nullable(s.gpuAvgMs));
        gpu.add("p50_ms", nullable(s.gpuP50Ms));
        gpu.add("p95_ms", nullable(s.gpuP95Ms));
        gpu.add("p99_ms", nullable(s.gpuP99Ms));
        gpu.addProperty("last_ms", FrameTelemetry.lastGpuNs() > 0 ? FrameTelemetry.lastGpuNs() / 1e6 : null);
        gpu.addProperty("method", "asynchronous GL_TIME_ELAPSED pool around renderFrame; results polled only when available; no glFinish");
        gpu.addProperty("attribution", "samples belong to the originating frame_id/benchmark_id/phase_id/context_id, not completion time");
        gpu.add("query_stats", FrameTelemetry.gpuQueryStatsJson());
        o.add("gpu_timer_queries", gpu);

        Runtime r = Runtime.getRuntime();
        MemoryUsage heap = ManagementFactory.getMemoryMXBean().getHeapMemoryUsage();
        JsonObject mem = new JsonObject();
        mem.addProperty("heap_used_mb", heap.getUsed() / 1048576.0);
        mem.addProperty("heap_committed_mb", heap.getCommitted() / 1048576.0);
        mem.addProperty("heap_max_mb", heap.getMax() / 1048576.0);
        mem.addProperty("runtime_total_mb", r.totalMemory() / 1048576.0);
        mem.addProperty("runtime_free_mb", r.freeMemory() / 1048576.0);
        mem.addProperty("runtime_max_mb", r.maxMemory() / 1048576.0);
        o.add("memory", mem);

        JsonArray gc = new JsonArray();
        for (GarbageCollectorMXBean bean : ManagementFactory.getGarbageCollectorMXBeans()) {
            JsonObject g = new JsonObject();
            g.addProperty("name", bean.getName());
            g.addProperty("collection_count", bean.getCollectionCount());
            g.addProperty("collection_time_ms", bean.getCollectionTime());
            gc.add(g);
        }
        o.add("garbage_collectors", gc);
        o.addProperty("thread_count", Thread.activeCount());
        JsonObject world = GameControl.worldSnapshot(mc);
        o.addProperty("loaded_chunks", world.has("loaded_chunks") ? world.get("loaded_chunks").getAsInt() : null);
        JsonObject chunkRebuilds = new JsonObject();
        chunkRebuilds.add("value", JsonNull.INSTANCE);
        chunkRebuilds.addProperty("reason", "not instrumented in the C1 slice; requires a narrow Sodium/vanilla chunk dispatch hook");
        o.add("chunk_rebuilds", chunkRebuilds);
        o.add("benchmark", BenchmarkManager.activeSummary());
        JsonObject definitions = new JsonObject();
        definitions.addProperty("avg_fps", "1e9 / mean frame period");
        definitions.addProperty("median_fps", "1e9 / p50 frame period");
        definitions.addProperty("low_1pct_fps", "1e9 / mean period of slowest max(1, ceil(0.01*N)) frames");
        definitions.addProperty("low_0_1pct_fps", "1e9 / mean period of slowest max(1, ceil(0.001*N)) frames");
        definitions.addProperty("frame_period", "monotonic time between consecutive Minecraft.renderFrame entries; includes presentation/loop wait");
        o.add("definitions", definitions);
        return o;
    }

    private JsonObject buildRendering() {
        Minecraft mc = Minecraft.getInstance();
        JsonObject o = new JsonObject();
        JsonObject hw = buildHardware();
        o.addProperty("backend", hw.has("backend_description") ? hw.get("backend_description").getAsString() : "unknown");
        if (hw.has("device_info")) o.add("device_info", hw.getAsJsonObject("device_info"));
        o.addProperty("render_thread_active", FrameTelemetry.isRenderThreadActive());
        o.addProperty("paused", mc.isPaused());
        o.addProperty("in_world", mc.level != null && mc.player != null);
        o.addProperty("headless_requested", ArcGlDiagnostics.headlessRequested());

        JsonObject win = new JsonObject();
        win.addProperty("width", mc.getWindow().getWidth());
        win.addProperty("height", mc.getWindow().getHeight());
        win.addProperty("screen_width", mc.getWindow().getScreenWidth());
        win.addProperty("screen_height", mc.getWindow().getScreenHeight());
        win.addProperty("fullscreen", mc.getWindow().isFullscreen());
        win.addProperty("refresh_rate_hz", mc.getWindow().getRefreshRate());
        try {
            long handle = mc.getWindow().handle();
            int visible = org.lwjgl.glfw.GLFW.glfwGetWindowAttrib(handle, org.lwjgl.glfw.GLFW.GLFW_VISIBLE);
            int focused = org.lwjgl.glfw.GLFW.glfwGetWindowAttrib(handle, org.lwjgl.glfw.GLFW.GLFW_FOCUSED);
            int iconified = org.lwjgl.glfw.GLFW.glfwGetWindowAttrib(handle, org.lwjgl.glfw.GLFW.GLFW_ICONIFIED);
            win.addProperty("glfw_visible", visible == org.lwjgl.glfw.GLFW.GLFW_TRUE);
            win.addProperty("glfw_focused", focused == org.lwjgl.glfw.GLFW.GLFW_TRUE);
            win.addProperty("glfw_iconified", iconified == org.lwjgl.glfw.GLFW.GLFW_TRUE);
            win.addProperty("glfw_visible_attrib", visible == org.lwjgl.glfw.GLFW.GLFW_FALSE ? "GLFW_FALSE" : "GLFW_TRUE");
            win.addProperty("glfw_focused_attrib", focused == org.lwjgl.glfw.GLFW.GLFW_FALSE ? "GLFW_FALSE" : "GLFW_TRUE");
            win.addProperty("glfw_iconified_attrib", iconified == org.lwjgl.glfw.GLFW.GLFW_FALSE ? "GLFW_FALSE" : "GLFW_TRUE");
            win.addProperty("glfw_monitor", org.lwjgl.glfw.GLFW.glfwGetWindowMonitor(handle));
        } catch (Throwable t) {
            win.addProperty("glfw_attribute_error", t.getClass().getSimpleName() + ": " + t.getMessage());
        }
        o.add("window", win);

        Options options = mc.options;
        JsonObject opt = new JsonObject();
        opt.addProperty("render_distance_chunks", options.renderDistance().get());
        opt.addProperty("effective_render_distance_chunks", options.getEffectiveRenderDistance());
        opt.addProperty("simulation_distance_chunks", options.simulationDistance().get());
        opt.addProperty("framerate_limit", options.framerateLimit().get());
        opt.addProperty("vsync", options.enableVsync().get());
        opt.addProperty("fullscreen_option", options.fullscreen().get());
        opt.addProperty("gui_scale", options.guiScale().get());
        opt.addProperty("fov", options.fov().get());
        o.add("options", opt);

        try {
            Object screen = ReflectUtil.field(mc, "screen");
            o.addProperty("current_screen", screen == null ? "none" : screen.getClass().getName());
        } catch (Throwable ignored) {
            o.add("current_screen", JsonNull.INSTANCE);
        }
        try {
            Object pack = ReflectUtil.callStatic("net.irisshaders.iris.Iris", "getCurrentPackName", new Class<?>[0]);
            o.addProperty("iris_shader_pack", pack == null ? null : String.valueOf(pack));
        } catch (Throwable t) {
            o.addProperty("iris_shader_pack", (String) null);
        }
        try {
            JsonObject voxy = VoxyInspector.collect();
            if (voxy.has("pipeline_class")) o.addProperty("voxy_pipeline", voxy.get("pipeline_class").getAsString());
            if (voxy.has("section_renderer_class")) o.addProperty("voxy_section_renderer", voxy.get("section_renderer_class").getAsString());
        } catch (Throwable ignored) {}
        o.add("world", GameControl.worldSnapshot(mc));
        o.add("camera", GameControl.cameraSnapshot(mc));
        o.add("benchmark", BenchmarkManager.activeSummary());
        o.add("mods", buildMods());
        return o;
    }

    private static JsonObject summaryJson(StatsUtil.Summary s) {
        JsonObject o = new JsonObject();
        o.addProperty("samples", s.samples);
        o.add("avg_fps", nullable(s.avgFps));
        o.add("median_fps", nullable(s.medianFps));
        o.add("low_1pct_fps", nullable(s.low1Fps));
        o.add("low_0_1pct_fps", nullable(s.low01Fps));
        o.add("avg_ms", nullable(s.avgMs));
        o.add("median_ms", nullable(s.medianMs));
        o.add("p95_ms", nullable(s.p95Ms));
        o.add("p99_ms", nullable(s.p99Ms));
        o.add("p999_ms", nullable(s.p999Ms));
        o.add("min_ms", nullable(s.minMs));
        o.add("max_ms", nullable(s.maxMs));
        JsonObject g = new JsonObject();
        boolean gpuOk = s.gpuSamples > 0;
        g.addProperty("available", gpuOk);
        g.addProperty("samples", s.gpuSamples);
        g.add("avg_ms", nullable(s.gpuAvgMs));
        g.add("p50_ms", nullable(s.gpuP50Ms));
        g.add("p95_ms", nullable(s.gpuP95Ms));
        g.add("p99_ms", nullable(s.gpuP99Ms));
        if (!gpuOk) g.addProperty("reason", FrameTelemetry.gpuReason());
        o.add("gpu_time_ms", g);
        return o;
    }

    private static JsonElement nullable(Double v) {
        return v == null || v.isNaN() || v.isInfinite() ? JsonNull.INSTANCE : new com.google.gson.JsonPrimitive(v);
    }

    private static Double finiteOrNull(double v) {
        return Double.isFinite(v) ? v : null;
    }

    private static String randomHex(int bytes) {
        byte[] b = new byte[bytes];
        new SecureRandom().nextBytes(b);
        return HexFormat.of().formatHex(b);
    }
}
