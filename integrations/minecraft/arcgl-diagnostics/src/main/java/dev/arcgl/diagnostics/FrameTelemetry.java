package dev.arcgl.diagnostics;

import com.google.gson.JsonObject;
import java.util.Arrays;
import org.lwjgl.glfw.GLFW;
import org.lwjgl.opengl.GL;
import org.lwjgl.opengl.GL15C;
import org.lwjgl.opengl.GL33C;

/**
 * Render-thread frame timing, asynchronous whole-frame GPU timer queries and
 * frame-correlated attribution. No blocking glGetQueryObject result waits and
 * no glFinish are used.
 *
 * <p>Attribution: each whole-frame {@code GL_TIME_ELAPSED} query slot and each
 * pass capture stores the originating frame id, benchmark/job id, scenario id,
 * phase id and GL context id at frame begin (refined at frame end when a frame
 * crosses the warmup boundary). Results resolved later are routed by those ids
 * to the originating job/phase only; warmup, live, previous-run and stale
 * results never leak into the current measurement window.</p>
 */
public final class FrameTelemetry {
    private static final int FRAME_RING = 8192;
    private static final int GPU_RING = 4096;
    private static final int QUERY_POOL = 4;
    private static final long MAX_GPU_NS = 60_000_000_000L;

    private static final Object FRAME_LOCK = new Object();
    private static final long[] framePeriodNs = new long[FRAME_RING];
    private static final long[] renderCpuNs = new long[FRAME_RING];
    private static int frameWrite = 0;
    private static long frameSamples = 0;

    private static final Object GPU_LOCK = new Object();
    private static final long[] gpuNsRing = new long[GPU_RING];
    private static int gpuWrite = 0;
    private static long gpuSamples = 0;
    private static volatile long lastGpuNs = 0;

    private static final class GpuSlot {
        boolean pending;
        boolean started;
        long frameId;
        String benchmarkId;
        String scenario;
        String phase = "live";
        long phaseId;
        int contextId;
        boolean recorded;
        int sampleIndex = -1;

        void resetMeta() {
            frameId = 0;
            benchmarkId = null;
            scenario = null;
            phase = "live";
            phaseId = 0;
            contextId = 0;
            recorded = false;
            sampleIndex = -1;
        }
    }

    private static final GpuSlot[] gpuSlots = new GpuSlot[QUERY_POOL];
    static {
        for (int i = 0; i < QUERY_POOL; i++) gpuSlots[i] = new GpuSlot();
    }

    private static int[] queries = null;
    private static final boolean[] queryPending = new boolean[QUERY_POOL];
    private static int querySlotCursor = 0;
    private static int activeQuerySlot = -1;      // open GL_TIME_ELAPSED query (between begin/end)
    private static int currentFrameQuerySlot = -1; // slot started for the current frame (metadata update at end)
    private static volatile boolean gpuInitTried = false;
    private static volatile boolean gpuDisabled = false;
    private static volatile String gpuReason = "not initialized";

    // whole-frame GPU query counters (session-scoped; render thread writes, HTTP reads)
    private static volatile long gpuSubmitted;
    private static volatile long gpuCompleted;
    private static volatile long gpuDroppedBusy;
    private static volatile long gpuDroppedContext;
    private static volatile long gpuInvalid;
    private static volatile long gpuIgnored;

    // GL context identity (GLFW current context handle mapped to sequential id)
    private static long lastContextHandle = 0L;
    private static int currentContextId = 0;
    private static int nextContextId = 0;

    private static long frameCounter = 0;
    private static long currentFrameId = 0;
    private static long lastFrameBeginNs = 0;
    private static long currentBeginNs = 0;
    private static long currentPeriodNs = 0;
    private static volatile long lastRenderActivityNs = 0;
    private static volatile long lastClientTickNs = 0;
    private static volatile String renderThreadName = null;

    private FrameTelemetry() {}

    private static long threadStart;

    public static void onFrameBegin() {
        if (FrameTrace.ENABLED) threadStart = FrameTrace.cpuTime();
        final long now = System.nanoTime();
        final long frameId = ++frameCounter;
        currentFrameId = frameId;
        currentBeginNs = now;
        lastRenderActivityNs = now;
        renderThreadName = Thread.currentThread().getName();
        currentPeriodNs = lastFrameBeginNs == 0 ? 0 : now - lastFrameBeginNs;
        updateContextIdentity();
        final int ctx = currentContextId;
        if (ctx != 0) {
            collectGpuQueries();
            if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.collectAvailable();
        }
        FrameTag beginTag = BenchmarkManager.onFrameBegin(now, frameId);
        currentFrameQuerySlot = -1;
        if (ctx != 0) startGpuQuery(frameId, beginTag, ctx);
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.beginFrame(frameId, ctx);
    }

    public static void onFrameEnd() {
        final long now = System.nanoTime();
        final long renderNs = Math.max(0, now - currentBeginNs);
        final long frameId = currentFrameId;
        final int ctx = currentContextId;
        if (activeQuerySlot >= 0 && queries != null) {
            try {
                GL15C.glEndQuery(GL33C.GL_TIME_ELAPSED);
            } catch (Throwable t) {
                markGpuDisabled("glEndQuery failed: " + t.getClass().getSimpleName());
            }
            activeQuerySlot = -1;
        }
        lastFrameBeginNs = currentBeginNs;
        final boolean periodValid = currentPeriodNs > 0;
        if (periodValid) {
            synchronized (FRAME_LOCK) {
                framePeriodNs[frameWrite] = currentPeriodNs;
                renderCpuNs[frameWrite] = renderNs;
                frameWrite = (frameWrite + 1) % FRAME_RING;
                frameSamples++;
            }
        }
        BenchmarkManager.FrameEnd info = null;
        if (periodValid) {
            info = BenchmarkManager.attributeFrameEnd(currentPeriodNs, renderNs, now, frameId, threadStart);
        }
        // Refine the whole-frame query slot attribution with the final frame-end
        // phase (a frame crossing the warmup boundary becomes a measuring frame).
        if (currentFrameQuerySlot >= 0 && queries != null) {
            final int slot = currentFrameQuerySlot;
            final GpuSlot s = gpuSlots[slot];
            if (info != null) {
                s.benchmarkId = info.benchmarkId;
                s.scenario = info.scenario;
                s.phaseId = info.phaseId;
                s.phase = info.phase;
                s.contextId = ctx;
                s.recorded = info.recorded;
                s.sampleIndex = info.recorded ? info.sampleIndex : -1;
                if (info.recorded && s.started) {
                    BenchmarkManager.onGpuQueryTracked(info);
                }
            } else {
                s.benchmarkId = null;
                s.scenario = null;
                s.phaseId = 0;
                s.phase = "live";
                s.contextId = ctx;
                s.recorded = false;
                s.sampleIndex = -1;
            }
            currentFrameQuerySlot = -1;
        }
        if (PassTelemetry.HOOKS_ENABLED) {
            FrameTag finalTag = FrameTag.LIVE;
            boolean recorded = false;
            int sampleIndex = -1;
            if (info != null && info.benchmarkId != null) {
                finalTag = new FrameTag(info.benchmarkId, info.scenario, info.phaseId, info.phase);
                recorded = info.recorded;
                sampleIndex = info.recorded ? info.sampleIndex : -1;
            }
            PassTelemetry.endFrame(frameId, finalTag, ctx, recorded, sampleIndex, currentPeriodNs, renderNs);
        }
        if (info != null) BenchmarkManager.completeFrameEnd(info, now);
    }

    public static void onClientTick() {
        lastClientTickNs = System.nanoTime();
    }

    /**
     * Called on CLIENT_STOPPING: drops pending state and deletes our own query
     * objects only when the original GL context is still current and safe.
     * Never waits for GPU results.
     */
    static void onClientStopping() {
        boolean ctxCurrent = false;
        try {
            ctxCurrent = currentContextId != 0 && GLFW.glfwGetCurrentContext() == lastContextHandle;
        } catch (Throwable ignored) {
        }
        if (ctxCurrent && queries != null && !gpuDisabled) {
            try {
                GL15C.glDeleteQueries(queries);
            } catch (Throwable ignored) {
                // best-effort cleanup only
            }
        }
        for (int i = 0; i < QUERY_POOL; i++) {
            if (queryPending[i]) gpuDroppedBusy++;
            queryPending[i] = false;
            gpuSlots[i].resetMeta();
        }
        queries = null;
        gpuInitTried = false;
        activeQuerySlot = -1;
        currentFrameQuerySlot = -1;
        PassTelemetry.shutdown(ctxCurrent);
    }

    private static long currentGlfwContext() {
        try {
            return GLFW.glfwGetCurrentContext();
        } catch (Throwable t) {
            return 0L;
        }
    }

    private static void updateContextIdentity() {
        final long handle = currentGlfwContext();
        if (handle != lastContextHandle) {
            final int oldId = currentContextId;
            lastContextHandle = handle;
            final int newId = handle == 0L ? 0 : ++nextContextId;
            currentContextId = newId;
            if (oldId != newId) {
                dropWholeFrameGpuForContext(oldId, newId);
                PassTelemetry.onContextChanged(newId, oldId);
            }
        }
    }

    private static void dropWholeFrameGpuForContext(int oldId, int newId) {
        for (int i = 0; i < QUERY_POOL; i++) {
            if (queryPending[i]) {
                gpuDroppedContext++;
                queryPending[i] = false;
                gpuSlots[i].resetMeta();
            }
        }
        // Query object names belonged to the old context and are never queried
        // from another context; a new context gets a fresh pool on demand.
        queries = null;
        gpuInitTried = false;
        gpuDisabled = false;
        gpuReason = "not initialized";
        activeQuerySlot = -1;
        currentFrameQuerySlot = -1;
        querySlotCursor = 0;
    }

    static int currentContextId() {
        return currentContextId;
    }

    static void collectAvailableNow() {
        if (currentContextId == 0) return;
        collectGpuQueries();
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.collectAvailable();
    }

    private static void markGpuDisabled(String reason) {
        gpuDisabled = true;
        gpuReason = reason;
        activeQuerySlot = -1;
        currentFrameQuerySlot = -1;
        for (int i = 0; i < QUERY_POOL; i++) {
            queryPending[i] = false;
            gpuSlots[i].resetMeta();
        }
    }

    private static void initGpuQueries() {
        if (gpuInitTried) return;
        gpuInitTried = true;
        if (PassTelemetry.wholeFrameGpuDisabledByMode()) {
            gpuDisabled = true;
            gpuReason = "disabled by arcgl.passes.mode=off";
            return;
        }
        if (Boolean.getBoolean("arcgl.diag.disableGpuQueries")) {
            gpuDisabled = true;
            gpuReason = "disabled by arcgl.diag.disableGpuQueries";
            return;
        }
        try {
            var caps = GL.getCapabilities();
            if (!caps.OpenGL15 || !caps.OpenGL33) {
                gpuDisabled = true;
                gpuReason = "OpenGL 3.3 / GL_TIME_ELAPSED query support unavailable";
                return;
            }
            int[] ids = new int[QUERY_POOL];
            GL15C.glGenQueries(ids);
            if (ids.length == 0 || ids[0] == 0) {
                gpuDisabled = true;
                gpuReason = "GPU timer query generation returned invalid ids";
                return;
            }
            queries = ids;
            gpuDisabled = false;
            gpuReason = "asynchronous GL_TIME_ELAPSED query pool (delayed collection, no glFinish)";
        } catch (Throwable t) {
            gpuDisabled = true;
            gpuReason = "GPU timer query setup failed: " + t.getClass().getSimpleName() + ": " + t.getMessage();
        }
    }

    private static void collectGpuQueries() {
        if (gpuDisabled || queries == null) return;
        try {
            for (int slot = 0; slot < QUERY_POOL; slot++) {
                if (!queryPending[slot]) continue;
                final int query = queries[slot];
                final int available = GL15C.glGetQueryObjecti(query, GL15C.GL_QUERY_RESULT_AVAILABLE);
                if (available == 0) continue;
                final long ns = GL33C.glGetQueryObjectui64(query, GL15C.GL_QUERY_RESULT);
                queryPending[slot] = false;
                final GpuSlot s = gpuSlots[slot];
                if (ns <= 0 || ns > MAX_GPU_NS) {
                    gpuInvalid++;
                    BenchmarkManager.onGpuInvalidSample(s.frameId, s.benchmarkId, s.scenario, s.phaseId,
                            s.phase, s.contextId, s.recorded, s.sampleIndex);
                    s.resetMeta();
                    continue;
                }
                gpuCompleted++;
                recordGpuSample(ns);
                boolean accepted = BenchmarkManager.onGpuSample(s.frameId, s.benchmarkId, s.scenario, s.phaseId,
                        s.phase, s.contextId, s.recorded, s.sampleIndex, ns);
                if (!accepted) gpuIgnored++;
                s.resetMeta();
            }
        } catch (Throwable t) {
            markGpuDisabled("GPU timer query collection failed: " + t.getClass().getSimpleName());
        }
    }

    private static void recordGpuSample(long ns) {
        lastGpuNs = ns;
        synchronized (GPU_LOCK) {
            gpuNsRing[gpuWrite] = ns;
            gpuWrite = (gpuWrite + 1) % GPU_RING;
            gpuSamples++;
        }
    }

    private static void startGpuQuery(long frameId, FrameTag tag, int ctx) {
        if (gpuDisabled) return;
        if (!gpuInitTried) initGpuQueries();
        if (gpuDisabled || queries == null) return;
        final int slot = querySlotCursor % QUERY_POOL;
        querySlotCursor = (querySlotCursor + 1) % QUERY_POOL;
        if (queryPending[slot]) {
            gpuDroppedBusy++;
            return; // previous result still in flight; skip instead of stalling
        }
        try {
            GL15C.glBeginQuery(GL33C.GL_TIME_ELAPSED, queries[slot]);
        } catch (Throwable t) {
            markGpuDisabled("glBeginQuery failed: " + t.getClass().getSimpleName());
            return;
        }
        final GpuSlot s = gpuSlots[slot];
        s.resetMeta();
        s.pending = true;
        s.started = true;
        s.frameId = frameId;
        s.benchmarkId = tag == null ? null : tag.benchmarkId;
        s.scenario = tag == null ? null : tag.scenario;
        s.phaseId = tag == null ? 0 : tag.phaseId;
        s.phase = tag == null ? "live" : tag.phase;
        s.contextId = ctx;
        queryPending[slot] = true;
        activeQuerySlot = slot;
        currentFrameQuerySlot = slot;
        gpuSubmitted++;
    }

    static JsonObject gpuQueryStatsJson() {
        JsonObject o = new JsonObject();
        o.addProperty("submitted", gpuSubmitted);
        o.addProperty("completed", gpuCompleted);
        o.addProperty("dropped_busy_slot", gpuDroppedBusy);
        o.addProperty("dropped_context_change", gpuDroppedContext);
        o.addProperty("invalid", gpuInvalid);
        o.addProperty("ignored_not_measure", gpuIgnored);
        int pending = 0;
        for (boolean b : queryPending) if (b) pending++;
        o.addProperty("pending_slots", pending);
        o.addProperty("pool_size", QUERY_POOL);
        o.addProperty("available", gpuInitTried && !gpuDisabled);
        o.addProperty("reason", gpuReason());
        return o;
    }

    public static boolean isGpuAvailable() {
        return gpuInitTried && !gpuDisabled;
    }

    public static String gpuReason() {
        if (!gpuInitTried) return "GPU timer queries not initialized yet";
        return gpuReason;
    }

    public static boolean isRenderThreadActive() {
        long last = lastRenderActivityNs;
        return last != 0 && (System.nanoTime() - last) < 500_000_000L;
    }

    public static double lastFrameAgeMs() {
        long last = lastRenderActivityNs;
        return last == 0 ? Double.NaN : (System.nanoTime() - last) / 1e6;
    }

    public static double lastClientTickAgeMs() {
        long last = lastClientTickNs;
        return last == 0 ? Double.NaN : (System.nanoTime() - last) / 1e6;
    }

    public static String renderThreadName() {
        String n = renderThreadName;
        return n == null ? "Render thread" : n;
    }

    public static long lastGpuNs() {
        return lastGpuNs;
    }

    public static StatsUtil.Summary snapshotSummary() {
        final long[] periods;
        final int count;
        synchronized (FRAME_LOCK) {
            count = (int) Math.min(frameSamples, FRAME_RING);
            periods = new long[count];
            int start = (frameWrite - count + FRAME_RING) % FRAME_RING;
            for (int i = 0; i < count; i++) {
                periods[i] = framePeriodNs[(start + i) % FRAME_RING];
            }
        }
        StatsUtil.Summary summary = StatsUtil.summarize(periods, count);
        final long[] gpu;
        final int gpuCount;
        synchronized (GPU_LOCK) {
            gpuCount = (int) Math.min(gpuSamples, GPU_RING);
            gpu = new long[gpuCount];
            int start = (gpuWrite - gpuCount + GPU_RING) % GPU_RING;
            for (int i = 0; i < gpuCount; i++) gpu[i] = gpuNsRing[(start + i) % GPU_RING];
        }
        StatsUtil.fillGpu(summary, gpu, gpuCount);
        return summary;
    }

    public static long renderingTimeNsSnapshot() {
        final int count;
        final long[] durations;
        synchronized (FRAME_LOCK) {
            count = (int) Math.min(frameSamples, FRAME_RING);
            durations = new long[count];
            int start = (frameWrite - count + FRAME_RING) % FRAME_RING;
            for (int i = 0; i < count; i++) durations[i] = renderCpuNs[(start + i) % FRAME_RING];
        }
        Arrays.sort(durations);
        return count == 0 ? 0 : (long) StatsUtil.percentileSorted(durations, 0.95);
    }
}
