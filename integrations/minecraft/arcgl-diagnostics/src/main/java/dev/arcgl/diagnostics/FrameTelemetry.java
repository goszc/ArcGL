package dev.arcgl.diagnostics;

import java.util.Arrays;
import org.lwjgl.opengl.GL;
import org.lwjgl.opengl.GL15C;
import org.lwjgl.opengl.GL33C;

/**
 * Render-thread frame timing and asynchronous GPU timer queries. No blocking
 * glGetQueryObject result waits and no glFinish are used.
 */
public final class FrameTelemetry {
    private static final int FRAME_RING = 8192;
    private static final int GPU_RING = 4096;
    private static final int QUERY_POOL = 4;

    private static final Object FRAME_LOCK = new Object();
    private static final long[] framePeriodNs = new long[FRAME_RING];
    private static final long[] renderCpuNs = new long[FRAME_RING];
    private static int frameWrite = 0;
    private static long frameSamples = 0;

    private static final Object GPU_LOCK = new Object();
    private static final long[] gpuNsRing = new long[GPU_RING];
    private static int gpuWrite = 0;
    private static long gpuSamples = 0;
    private static long lastGpuNs = 0;

    private static int[] queries = null;
    private static final boolean[] queryPending = new boolean[QUERY_POOL];
    private static int querySlotCursor = 0;
    private static int activeQuerySlot = -1;
    private static boolean gpuInitTried = false;
    private static boolean gpuDisabled = false;
    private static String gpuReason = "not initialized";

    private static long lastFrameBeginNs = 0;
    private static long currentBeginNs = 0;
    private static long currentPeriodNs = 0;
    private static volatile long lastRenderActivityNs = 0;
    private static volatile long lastClientTickNs = 0;
    private static volatile String renderThreadName = null;

    private FrameTelemetry() {}

    public static void onFrameBegin() {
        final long now = System.nanoTime();
        currentBeginNs = now;
        lastRenderActivityNs = now;
        renderThreadName = Thread.currentThread().getName();
        currentPeriodNs = lastFrameBeginNs == 0 ? 0 : now - lastFrameBeginNs;
        collectGpuQueries();
        startGpuQuery();
        BenchmarkManager.onFrameBegin(now);
    }

    public static void onFrameEnd() {
        final long now = System.nanoTime();
        final long renderNs = Math.max(0, now - currentBeginNs);
        if (activeQuerySlot >= 0 && queries != null) {
            try {
                GL15C.glEndQuery(GL33C.GL_TIME_ELAPSED);
            } catch (Throwable t) {
                markGpuDisabled("glEndQuery failed: " + t.getClass().getSimpleName());
            }
            activeQuerySlot = -1;
        }
        lastFrameBeginNs = currentBeginNs;
        if (currentPeriodNs > 0) {
            synchronized (FRAME_LOCK) {
                framePeriodNs[frameWrite] = currentPeriodNs;
                renderCpuNs[frameWrite] = renderNs;
                frameWrite = (frameWrite + 1) % FRAME_RING;
                frameSamples++;
            }
            BenchmarkManager.onFrameEnd(currentPeriodNs, renderNs, now);
        }
    }

    public static void onClientTick() {
        lastClientTickNs = System.nanoTime();
    }

    private static void markGpuDisabled(String reason) {
        gpuDisabled = true;
        gpuReason = reason;
        activeQuerySlot = -1;
    }

    private static void initGpuQueries() {
        if (gpuInitTried) return;
        gpuInitTried = true;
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
                recordGpuSample(ns);
            }
        } catch (Throwable t) {
            markGpuDisabled("GPU timer query collection failed: " + t.getClass().getSimpleName());
        }
    }

    private static void recordGpuSample(long ns) {
        if (ns <= 0 || ns > 60_000_000_000L) return;
        lastGpuNs = ns;
        synchronized (GPU_LOCK) {
            gpuNsRing[gpuWrite] = ns;
            gpuWrite = (gpuWrite + 1) % GPU_RING;
            gpuSamples++;
        }
        BenchmarkManager.onGpuSample(ns);
    }

    private static void startGpuQuery() {
        if (gpuDisabled) return;
        if (!gpuInitTried) initGpuQueries();
        if (gpuDisabled || queries == null) return;
        final int slot = querySlotCursor % QUERY_POOL;
        querySlotCursor = (querySlotCursor + 1) % QUERY_POOL;
        if (queryPending[slot]) return; // previous result still in flight; skip instead of stalling
        try {
            GL15C.glBeginQuery(GL33C.GL_TIME_ELAPSED, queries[slot]);
            queryPending[slot] = true;
            activeQuerySlot = slot;
        } catch (Throwable t) {
            markGpuDisabled("glBeginQuery failed: " + t.getClass().getSimpleName());
        }
    }

    public static boolean isGpuAvailable() {
        return gpuInitTried && !gpuDisabled;
    }

    public static String gpuReason() {
        if (!gpuInitTried) return "GPU timer queries not initialized yet";
        if (gpuDisabled) return gpuReason;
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
