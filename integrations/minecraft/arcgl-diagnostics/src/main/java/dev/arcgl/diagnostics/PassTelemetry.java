package dev.arcgl.diagnostics;

import com.google.gson.JsonNull;
import com.google.gson.JsonObject;
import com.google.gson.JsonPrimitive;
import java.util.Arrays;
import org.lwjgl.opengl.GL;
import org.lwjgl.opengl.GL15C;
import org.lwjgl.opengl.GL33C;

/**
 * Frame-correlated per-pass profiling on the render thread.
 *
 * <p>Design summary:
 * <ul>
 *   <li>Pass markers are asynchronous {@code GL_TIMESTAMP} query objects
 *       ({@code glQueryCounter(query, GL_TIMESTAMP)}), never nested
 *       {@code GL_TIME_ELAPSED} queries, so the existing whole-frame
 *       {@code GL_TIME_ELAPSED} query stays untouched and Voxy/Iris query
 *       objects are never read or changed.</li>
 *   <li>Queries come from a bounded per-context pool (512 objects) and a
 *       bounded FIFO of sampled frames (16 frames, 48 markers/frame, 64 with stages).
 *       Results are only read when {@code GL_QUERY_RESULT_AVAILABLE} is
 *       non-zero; no blocking query wait, no glFinish, no glGetError, no GPU
 *       readback.</li>
 *   <li>Each capture copies the originating frame id / benchmark id / scenario
 *       id / phase id / context id; resolved samples are routed to the job
 *       matching those ids (warmup and previous-run integrations are excluded
 *       by identity, not by completion time).</li>
 *   <li>On context loss/change, shutdown or a GL query failure, pending
 *       captures are dropped and counted; query objects from an abandoned
 *       context are never reused or queried from another context.</li>
 *   <li>Sampling every Nth frame (default 4) with a marker cap bounds the
 *       work added per frame; disabled modes only execute a static boolean
 *       check in each hook.</li>
 * </ul>
 */
public final class PassTelemetry {
    public static final String MODE_OFF = "off";
    public static final String MODE_FRAME_ONLY = "frame-only";
    public static final String MODE_PASS_TIMING = "pass-timing";
    public static final String MODE_PASS_COUNTERS = "pass-timing+counters";

    public static final String METHOD = "asynchronous GL_TIMESTAMP glQueryCounter marker pairs on the render thread; "
            + "inclusive intervals; bounded per-context query pool; availability-only resolution; no glFinish, "
            + "no blocking waits, no glGetError, no GPU readback";

    static final int QUERY_POOL = 512;
    static final int MAX_INFLIGHT_FRAMES = 16;
    static final int MAX_MARKERS_PER_FRAME = Boolean.getBoolean("arcgl.passes.stages") ? 64 : 48;
    static final int MAX_LIVE_ROWS = 8192;
    static final long MAX_INTERVAL_NS = 60_000_000_000L;
    private static final int DEFAULT_SAMPLE_EVERY = 4;

    private static final String rawMode = normalizeMode(System.getProperty("arcgl.passes.mode", MODE_FRAME_ONLY));
    public static final String MODE;
    public static final String MODE_CONFIG_ERROR;
    public static final int SAMPLE_EVERY;
    public static final String SAMPLE_CONFIG_ERROR;
    public static final boolean COUNTERS_ENABLED;
    public static final boolean DISABLE_GPU_QUERIES_PROPERTY;
    /** Static final fast path used by injected hooks; false in off/frame-only modes. */
    public static final boolean HOOKS_ENABLED;

    static {
        String err = null;
        String m = rawMode;
        if (m == null) {
            err = "invalid arcgl.passes.mode value; defaulted to " + MODE_FRAME_ONLY;
            m = MODE_FRAME_ONLY;
        }
        MODE = m;
        MODE_CONFIG_ERROR = err;
        int every = DEFAULT_SAMPLE_EVERY;
        String serr = null;
        String rawEvery = System.getProperty("arcgl.passes.sample_every", Integer.toString(DEFAULT_SAMPLE_EVERY));
        try {
            every = Integer.parseInt(rawEvery.trim());
            if (every < 1 || every > 1000) {
                serr = "arcgl.passes.sample_every outside [1,1000]; defaulted to " + DEFAULT_SAMPLE_EVERY;
                every = DEFAULT_SAMPLE_EVERY;
            }
        } catch (Throwable t) {
            serr = "invalid arcgl.passes.sample_every; defaulted to " + DEFAULT_SAMPLE_EVERY;
            every = DEFAULT_SAMPLE_EVERY;
        }
        SAMPLE_EVERY = every;
        SAMPLE_CONFIG_ERROR = serr;
        COUNTERS_ENABLED = MODE.equals(MODE_PASS_COUNTERS);
        boolean disableProp = Boolean.getBoolean("arcgl.diag.disableGpuQueries");
        DISABLE_GPU_QUERIES_PROPERTY = disableProp;
        HOOKS_ENABLED = (MODE.equals(MODE_PASS_TIMING) || MODE.equals(MODE_PASS_COUNTERS)) && !disableProp;
    }

    private static String normalizeMode(String raw) {
        if (raw == null) return null;
        String v = raw.trim().toLowerCase(java.util.Locale.ROOT);
        return switch (v) {
            case MODE_OFF, MODE_FRAME_ONLY, MODE_PASS_TIMING, MODE_PASS_COUNTERS -> v;
            default -> null;
        };
    }

    static boolean wholeFrameGpuDisabledByMode() {
        return MODE.equals(MODE_OFF);
    }

    // ------------------------------------------------------------------
    // Per-capture state (render thread only; bounded)
    // ------------------------------------------------------------------
    private static final class Capture {
        int state; // 0 free, 1 active, 2 pending
        int contextId;
        long frameId;
        String benchmarkId;
        String scenario;
        String phase = "live";
        long phaseId;
        int sampleIndex = -1;
        boolean recorded;
        long framePeriodNs;
        long frameCpuNs;
        int markerCount;
        boolean overflow;
        String overflowReason;
        final int[] qids = new int[MAX_MARKERS_PER_FRAME];
        final byte[] passIds = new byte[MAX_MARKERS_PER_FRAME];
        final byte[] kinds = new byte[MAX_MARKERS_PER_FRAME];
        final long[] cpuNs = new long[MAX_MARKERS_PER_FRAME];
        final long[] timestamps = new long[MAX_MARKERS_PER_FRAME];
    }

    private static final Capture[] CAPTURES = new Capture[MAX_INFLIGHT_FRAMES];
    private static final int[] FREE_SLOTS = new int[MAX_INFLIGHT_FRAMES];
    private static int freeSlotTop = MAX_INFLIGHT_FRAMES;
    private static final int[] PENDING = new int[MAX_INFLIGHT_FRAMES];
    private static volatile int pendingHead = 0;
    private static volatile int pendingCount = 0;
    private static volatile int activeSlot = -1;

    static {
        for (int i = 0; i < MAX_INFLIGHT_FRAMES; i++) {
            CAPTURES[i] = new Capture();
            FREE_SLOTS[i] = i;
        }
    }

    // per-context query pool
    private static volatile int activeContextId = 0;
    private static volatile boolean poolReady = false;
    private static volatile boolean disabled = false;
    private static volatile String disabledReason = null;
    private static int[] poolIds = null;
    private static final int[] freeIds = new int[QUERY_POOL];
    private static volatile int freeTop = 0;
    private static volatile int poolSize = 0;

    // bounded live ring + last counters
    private static final Object RING_LOCK = new Object();
    private static final PassBuffer LIVE = new PassBuffer(MAX_LIVE_ROWS, true);
    private static volatile PassCountersBuffer.Row lastCounters = null;

    // counters (volatile: HTTP thread reads snapshots without touching render thread)
    private static volatile long sampledFrames;
    private static volatile long emptyFrames;
    private static volatile long submittedFrames;
    private static volatile long resolvedFrames;
    private static volatile long droppedFrames;
    private static volatile long droppedFramesInflightLimit;
    private static volatile long droppedMarkerCap;
    private static volatile long droppedPoolExhausted;
    private static volatile long droppedContextChange;
    private static volatile long droppedDisabled;
    private static volatile long submittedMarkers;
    private static volatile long completedMarkers;
    private static volatile long droppedQueries;
    private static volatile long inFlightQueries;
    private static volatile long invalidSamples;
    private static volatile long resolvedSamples;
    private static volatile long contextChanges;
    private static volatile long countersSampledFrames;

    // render-thread scratch for interval pairing
    private static final int[] ST_PASS = new int[MAX_MARKERS_PER_FRAME];
    private static final int[] ST_EVENT = new int[MAX_MARKERS_PER_FRAME];
    private static final int[] ST_INSTANCE = new int[MAX_MARKERS_PER_FRAME];
    private static final int[] ST_PARENT = new int[MAX_MARKERS_PER_FRAME];
    private static final int[] ST_PARENT_INST = new int[MAX_MARKERS_PER_FRAME];
    private static final int[] ST_DEPTH = new int[MAX_MARKERS_PER_FRAME];
    private static final int[] PASS_NEXT_INSTANCE = new int[PassCatalog.MAX_PASS_ID + 1];

    private PassTelemetry() {}

    /** Called by FrameTelemetry when the current GLFW context handle/identity changed. */
    static void onContextChanged(int newContextId, int oldContextId) {
        if (oldContextId != newContextId) {
            contextChanges++;
            dropAllPendingNoGl("context_change");
            if (activeSlot >= 0) {
                int slot = activeSlot;
                activeSlot = -1;
                dropCaptureWithoutGl(slot, "context_change");
            }
            // Abandon query object names from the old context; they are never queried
            // from a different context and are cleaned up by the driver on context loss.
            poolReady = false;
            poolIds = null;
            freeTop = 0;
            poolSize = 0;
            disabled = false;
            disabledReason = null;
            inFlightQueries = 0;
        }
        activeContextId = newContextId;
    }

    static void beginFrame(long frameId, int contextId) {
        if (!HOOKS_ENABLED) return;
        if (contextId == 0 || contextId != activeContextId) return;
        if (!sampledFrame(frameId)) return;
        if (activeSlot >= 0) {
            // Defensive: previous frame end was missed; drop without waiting.
            dropCaptureWithoutGl(activeSlot, "frame_not_closed");
            activeSlot = -1;
        }
        if (disabled) return;
        if (pendingCount >= MAX_INFLIGHT_FRAMES || freeSlotTop <= 0) {
            droppedFramesInflightLimit++;
            return;
        }
        int slot = FREE_SLOTS[--freeSlotTop];
        Capture c = CAPTURES[slot];
        resetCapture(c);
        c.state = 1;
        c.frameId = frameId;
        c.contextId = contextId;
        activeSlot = slot;
        sampledFrames++;
    }

    private static boolean sampledFrame(long frameId) {
        return SAMPLE_EVERY <= 1 || Math.floorMod(frameId, SAMPLE_EVERY) == 0;
    }

    private static void resetCapture(Capture c) {
        c.state = 0;
        c.contextId = 0;
        c.frameId = 0;
        c.benchmarkId = null;
        c.scenario = null;
        c.phase = "live";
        c.phaseId = 0;
        c.sampleIndex = -1;
        c.recorded = false;
        c.framePeriodNs = 0;
        c.frameCpuNs = 0;
        c.markerCount = 0;
        c.overflow = false;
        c.overflowReason = null;
    }

    /** Injected at pass entry; must be a cheap no-op when hooks are disabled. */
    public static void enter(int passId) {
        mark(passId, false);
    }

    /** Injected at pass normal return; must be a cheap no-op when hooks are disabled. */
    public static void exit(int passId) {
        mark(passId, true);
    }

    private static void mark(int passId, boolean end) {
        if (!HOOKS_ENABLED) return;
        final int slot = activeSlot;
        if (slot < 0) return;
        final Capture c = CAPTURES[slot];
        if (c.state != 1) return;
        if (c.overflow) return;
        if (passId <= 0 || passId > PassCatalog.MAX_PASS_ID) return;
        if (c.markerCount >= MAX_MARKERS_PER_FRAME) {
            c.overflow = true;
            c.overflowReason = "marker_cap";
            droppedMarkerCap++;
            return;
        }
        if (disabled) return;
        if (!ensurePool()) {
            c.overflow = true;
            c.overflowReason = disabledReason == null ? "pool_unavailable" : "pool_unavailable";
            return;
        }
        if (freeTop <= 0) {
            c.overflow = true;
            c.overflowReason = "query_pool_exhausted";
            droppedPoolExhausted++;
            return;
        }
        final int qid = freeIds[--freeTop];
        try {
            GL33C.glQueryCounter(qid, GL33C.GL_TIMESTAMP);
        } catch (Throwable t) {
            freeIds[freeTop++] = qid;
            fail("glQueryCounter failed: " + t.getClass().getSimpleName());
            c.overflow = true;
            c.overflowReason = "glQueryCounter_failed";
            return;
        }
        final int i = c.markerCount++;
        c.qids[i] = qid;
        c.passIds[i] = (byte) passId;
        c.kinds[i] = (byte) (end ? 1 : 0);
        c.cpuNs[i] = System.nanoTime();
        submittedMarkers++;
        inFlightQueries++;
    }

    private static boolean ensurePool() {
        if (poolReady && poolIds != null) return true;
        if (disabled || activeContextId == 0) return false;
        try {
            var caps = GL.getCapabilities();
            if (!caps.OpenGL33) {
                fail("OpenGL 3.3 / GL_TIMESTAMP query support unavailable");
                return false;
            }
            int[] ids = new int[QUERY_POOL];
            GL15C.glGenQueries(ids);
            if (ids.length == 0 || ids[0] == 0) {
                fail("GL_TIMESTAMP query pool generation returned invalid ids");
                return false;
            }
            poolIds = ids;
            System.arraycopy(ids, 0, freeIds, 0, QUERY_POOL);
            freeTop = QUERY_POOL;
            poolSize = QUERY_POOL;
            poolReady = true;
            return true;
        } catch (Throwable t) {
            fail("GL_TIMESTAMP query pool setup failed: " + t.getClass().getSimpleName());
            return false;
        }
    }

    private static void fail(String reason) {
        disabled = true;
        disabledReason = reason;
        poolReady = false;
        freeTop = 0;
        // Drop pending captures without any GL calls; query ids stay abandoned.
        dropAllPendingNoGl("disabled");
    }

    /**
     * Finalizes the active capture and stores the originating frame attribution.
     * Counters (when enabled) are sampled here on the render thread without GPU
     * readback and routed with the same originating metadata.
     */
    static void endFrame(long frameId, FrameTag tag, int contextId, boolean recorded, int sampleIndex,
                         long periodNs, long renderNs) {
        if (!HOOKS_ENABLED) return;
        final FrameTag t = tag == null ? FrameTag.LIVE : tag;
        if (COUNTERS_ENABLED && contextId != 0 && contextId == activeContextId && sampledFrame(frameId)) {
            try {
                PassCountersBuffer.Row row = new PassCountersBuffer.Row();
                row.frameId = frameId;
                row.frameSampleIndex = recorded ? sampleIndex : -1;
                row.benchmarkId = t.benchmarkId;
                row.scenario = t.scenario;
                row.phaseId = t.phaseId;
                row.phase = t.phase;
                row.contextId = contextId;
                row.framePeriodNs = periodNs;
                row.frameCpuNs = renderNs;
                VoxyCounters.fill(row);
                lastCounters = row;
                countersSampledFrames++;
                BenchmarkManager.onPassCounters(row);
            } catch (Throwable ignored) {
                // counters must never disturb rendering or query attribution
            }
        }
        if (activeSlot < 0) return;
        final int slot = activeSlot;
        activeSlot = -1;
        final Capture c = CAPTURES[slot];
        if (c.frameId != frameId) {
            dropCaptureWithoutGl(slot, "frame_mismatch");
            return;
        }
        if (c.markerCount == 0) {
            c.state = 0;
            FREE_SLOTS[freeSlotTop++] = slot;
            emptyFrames++;
            return;
        }
        c.benchmarkId = t.benchmarkId;
        c.scenario = t.scenario;
        c.phaseId = t.phaseId;
        c.phase = t.phase;
        c.recorded = recorded;
        c.sampleIndex = recorded ? sampleIndex : -1;
        c.framePeriodNs = periodNs;
        c.frameCpuNs = renderNs;
        c.contextId = contextId;
        if (disabled) {
            droppedFrames++;
            droppedDisabled++;
            droppedQueries += c.markerCount;
            releaseCapture(slot);
            return;
        }
        c.state = 2;
        int tail = (pendingHead + pendingCount) % MAX_INFLIGHT_FRAMES;
        PENDING[tail] = slot;
        pendingCount++;
        submittedFrames++;
    }

    /**
     * Non-blocking harvest of pending captures whose timestamp queries are all
     * available. Called at frame begin and during finalization snapshots.
     */
    static void collectAvailable() {
        if (!HOOKS_ENABLED) return;
        if (activeContextId == 0) return;
        if (disabled || !poolReady || poolIds == null) {
            if (pendingCount > 0) dropAllPendingNoGl("disabled");
            return;
        }
        try {
            while (pendingCount > 0) {
                final int slot = PENDING[pendingHead];
                final Capture c = CAPTURES[slot];
                boolean all = true;
                for (int i = 0; i < c.markerCount; i++) {
                    int avail = GL15C.glGetQueryObjecti(c.qids[i], GL15C.GL_QUERY_RESULT_AVAILABLE);
                    if (avail == 0) {
                        all = false;
                        break;
                    }
                }
                if (!all) break; // FIFO: never reorder frames
                for (int i = 0; i < c.markerCount; i++) {
                    c.timestamps[i] = GL33C.glGetQueryObjectui64(c.qids[i], GL15C.GL_QUERY_RESULT);
                }
                completedMarkers += c.markerCount;
                for (int i = 0; i < c.markerCount; i++) {
                    freeIds[freeTop++] = c.qids[i];
                    inFlightQueries--;
                }
                pendingHead = (pendingHead + 1) % MAX_INFLIGHT_FRAMES;
                pendingCount--;
                if (c.overflow) {
                    droppedFrames++;
                    droppedQueries += c.markerCount;
                    releaseCapture(slot);
                    continue;
                }
                resolvedFrames++;
                try {
                    resolveCapture(c);
                } finally {
                    releaseCapture(slot);
                }
            }
        } catch (Throwable t) {
            fail("GPU timestamp query collection failed: " + t.getClass().getSimpleName());
        }
    }

    private static void releaseCapture(int slot) {
        Capture c = CAPTURES[slot];
        c.state = 0;
        c.markerCount = 0;
        if (slot >= 0 && slot < MAX_INFLIGHT_FRAMES) {
            FREE_SLOTS[freeSlotTop++] = slot;
        }
    }

    private static void dropCaptureWithoutGl(int slot, String reason) {
        Capture c = CAPTURES[slot];
        if (c.markerCount > 0) {
            droppedFrames++;
            droppedQueries += c.markerCount;
        }
        if ("context_change".equals(reason)) droppedContextChange++;
        else if ("disabled".equals(reason)) droppedDisabled++;
        c.state = 0;
        c.markerCount = 0;
        if (slot >= 0 && slot < MAX_INFLIGHT_FRAMES && freeSlotTop < MAX_INFLIGHT_FRAMES) {
            FREE_SLOTS[freeSlotTop++] = slot;
        }
    }

    private static void dropAllPendingNoGl(String reason) {
        while (pendingCount > 0) {
            final int slot = PENDING[pendingHead];
            pendingHead = (pendingHead + 1) % MAX_INFLIGHT_FRAMES;
            pendingCount--;
            final Capture c = CAPTURES[slot];
            if (c.markerCount > 0) {
                droppedFrames++;
                droppedQueries += c.markerCount;
            }
            if ("context_change".equals(reason)) droppedContextChange++;
            else if ("disabled".equals(reason)) droppedDisabled++;
            c.state = 0;
            c.markerCount = 0;
            FREE_SLOTS[freeSlotTop++] = slot;
        }
        pendingHead = 0;
        inFlightQueries = 0;
    }

    private static void resolveCapture(Capture c) {
        Arrays.fill(PASS_NEXT_INSTANCE, 0, PassCatalog.MAX_PASS_ID + 1, 0);
        int sp = 0;
        for (int i = 0; i < c.markerCount; i++) {
            final int pid = c.passIds[i] & 0xff;
            if (pid <= 0 || pid > PassCatalog.MAX_PASS_ID) {
                invalidSamples++;
                continue;
            }
            if (c.kinds[i] == 0) {
                if (sp >= MAX_MARKERS_PER_FRAME) {
                    invalidSamples++;
                    continue;
                }
                ST_PASS[sp] = pid;
                ST_EVENT[sp] = i;
                ST_INSTANCE[sp] = PASS_NEXT_INSTANCE[pid]++;
                ST_PARENT[sp] = sp > 0 ? ST_PASS[sp - 1] : -1;
                ST_PARENT_INST[sp] = sp > 0 ? ST_INSTANCE[sp - 1] : -1;
                ST_DEPTH[sp] = sp;
                sp++;
            } else {
                int found = -1;
                for (int k = sp - 1; k >= 0; k--) {
                    if (ST_PASS[k] == pid) {
                        found = k;
                        break;
                    }
                }
                if (found < 0) {
                    invalidSamples++;
                    continue;
                }
                if (found < sp - 1) {
                    // Any intervals opened above an unclosed inner pass are incomplete.
                    invalidSamples += (sp - 1 - found);
                    sp = found + 1;
                }
                sp--; // pop the matching interval (now at top)
                final int startIdx = ST_EVENT[sp];
                final int parent = ST_PARENT[sp];
                final int parentInst = ST_PARENT_INST[sp];
                final int inst = ST_INSTANCE[sp];
                final int depth = ST_DEPTH[sp];
                final long gpuStart = c.timestamps[startIdx];
                final long gpuEnd = c.timestamps[i];
                final long cpuStart = c.cpuNs[startIdx];
                final long cpuEnd = c.cpuNs[i];
                final long gpuNs = gpuEnd - gpuStart;
                final long cpuNs = cpuEnd - cpuStart;
                if (gpuNs < 0 || gpuNs > MAX_INTERVAL_NS || cpuNs < 0 || cpuNs > MAX_INTERVAL_NS) {
                    invalidSamples++;
                    continue;
                }
                emitSample(c, pid, parent, parentInst, inst, depth, gpuNs, cpuNs);
            }
        }
        if (sp > 0) invalidSamples += sp;
    }

    private static void emitSample(Capture c, int passId, int parentPassId, int parentInstance, int instance,
                                   int depth, long gpuNs, long cpuNs) {
        synchronized (RING_LOCK) {
            LIVE.add(c.frameId, c.recorded ? c.sampleIndex : -1, c.benchmarkId, c.scenario,
                    c.phaseId, c.phase, c.contextId, passId, parentPassId, parentInstance, instance, depth,
                    gpuNs, cpuNs, c.framePeriodNs, c.frameCpuNs);
        }
        resolvedSamples++;
        BenchmarkManager.onPassSample(c.frameId, c.recorded ? c.sampleIndex : -1, c.benchmarkId, c.scenario,
                c.phaseId, c.phase, c.contextId, passId, parentPassId, parentInstance, instance, depth,
                gpuNs, cpuNs, c.framePeriodNs, c.frameCpuNs);
    }

    /** Called from FrameTelemetry.onClientStopping while the current context may still be current. */
    static void shutdown(boolean contextCurrent) {
        activeSlot = -1;
        dropAllPendingNoGl("disabled");
        for (Capture c : CAPTURES) {
            c.state = 0;
            c.markerCount = 0;
        }
        freeSlotTop = MAX_INFLIGHT_FRAMES;
        for (int i = 0; i < MAX_INFLIGHT_FRAMES; i++) FREE_SLOTS[i] = i;
        pendingHead = 0;
        pendingCount = 0;
        if (contextCurrent && poolReady && poolIds != null) {
            try {
                GL15C.glDeleteQueries(poolIds);
            } catch (Throwable ignored) {
                // best-effort cleanup only; never block or fail shutdown
            }
        }
        poolReady = false;
        poolIds = null;
        freeTop = 0;
        poolSize = 0;
        disabled = false;
        disabledReason = null;
        activeContextId = 0;
        inFlightQueries = 0;
    }

    // ------------------------------------------------------------------
    // Status / summaries (safe from HTTP threads; no render-thread blocking)
    // ------------------------------------------------------------------

    static String disabledReasonText() {
        if (!MODE.equals(MODE_PASS_TIMING) && !MODE.equals(MODE_PASS_COUNTERS)) {
            return "arcgl.passes.mode=" + MODE + ": pass instrumentation disabled";
        }
        if (DISABLE_GPU_QUERIES_PROPERTY) return "disabled by arcgl.diag.disableGpuQueries";
        if (disabledReason != null) return disabledReason;
        return null;
    }

    static JsonObject queryStatsJson() {
        JsonObject o = new JsonObject();
        JsonObject p = new JsonObject();
        p.addProperty("pool_size", QUERY_POOL);
        p.addProperty("pool_ready", poolReady);
        p.addProperty("free_queries", freeTop);
        p.addProperty("in_flight_queries", inFlightQueries);
        p.addProperty("pending_frames", pendingCount);
        p.addProperty("pending_queue_capacity", MAX_INFLIGHT_FRAMES);
        p.addProperty("max_markers_per_frame", MAX_MARKERS_PER_FRAME);
        p.addProperty("sampled_frames", sampledFrames);
        p.addProperty("empty_frames", emptyFrames);
        p.addProperty("submitted_frames", submittedFrames);
        p.addProperty("resolved_frames", resolvedFrames);
        p.addProperty("dropped_frames", droppedFrames);
        p.addProperty("dropped_frames_inflight_limit", droppedFramesInflightLimit);
        p.addProperty("submitted_markers", submittedMarkers);
        p.addProperty("completed_markers", completedMarkers);
        p.addProperty("dropped_queries", droppedQueries);
        p.addProperty("invalid_samples", invalidSamples);
        p.addProperty("resolved_samples", resolvedSamples);
        p.addProperty("dropped_marker_cap", droppedMarkerCap);
        p.addProperty("dropped_pool_exhausted", droppedPoolExhausted);
        p.addProperty("dropped_context_change", droppedContextChange);
        p.addProperty("dropped_disabled", droppedDisabled);
        p.addProperty("context_changes", contextChanges);
        p.addProperty("counters_mode", COUNTERS_ENABLED);
        p.addProperty("counters_sampled_frames", countersSampledFrames);
        String reason = disabledReasonText();
        if (reason == null) p.add("disabled_reason", JsonNull.INSTANCE);
        else p.addProperty("disabled_reason", reason);
        o.add("pass_timestamp_queries", p);
        o.add("whole_frame_gpu", FrameTelemetry.gpuQueryStatsJson());
        return o;
    }

    /** GET /passes response (arcgl.pass.status.v1). Runs off the render thread. */
    static JsonObject statusJson() {
        JsonObject o = new JsonObject();
        o.addProperty("schema", "arcgl.pass.status.v1");
        o.addProperty("mode", MODE);
        if (MODE_CONFIG_ERROR != null) o.addProperty("mode_config_error", MODE_CONFIG_ERROR);
        o.addProperty("hooks_enabled", HOOKS_ENABLED);
        o.addProperty("sample_every", SAMPLE_EVERY);
        if (SAMPLE_CONFIG_ERROR != null) o.addProperty("sample_every_config_error", SAMPLE_CONFIG_ERROR);
        o.addProperty("method", METHOD);
        String reason = disabledReasonText();
        if (HOOKS_ENABLED && reason == null) {
            String gate = VoxyHookGate.supportedVersionReason();
            if (gate != null) reason = gate;
        }
        boolean available = HOOKS_ENABLED && activeContextId != 0 && !disabled
                && VoxyHookGate.supportedVersionReason() == null;
        if (HOOKS_ENABLED && reason == null && activeContextId == 0) {
            reason = "no current OpenGL context observed yet";
        }
        o.addProperty("available", available);
        if (reason == null) o.add("reason", JsonNull.INSTANCE);
        else o.addProperty("reason", reason);
        o.addProperty("context_id", activeContextId);
        o.add("query_stats", queryStatsJson());
        o.add("hooks", VoxyHookGate.hooksJson());
        o.add("gaps", VoxyHookGate.gapsJson().getAsJsonArray("gaps"));
        o.addProperty("counters_enabled", COUNTERS_ENABLED);
        o.addProperty("counters_availability", VoxyCounters.availabilityReason());
        o.add("last_counters", PassSummarizer.counterRowJson(lastCounters));
        PassBuffer snapshot;
        PassCountersBuffer.Row countersSnapshot = lastCounters;
        synchronized (RING_LOCK) {
            snapshot = LIVE.copyLinear();
        }
        o.add("recent_summary", PassSummarizer.summarizeLive(snapshot, countersSnapshot, queryStatsJson()));
        return o;
    }

    /** Snapshot for finalization (render thread); safe to call any thread. */
    static JsonObject snapshotQueryStats() {
        return queryStatsJson();
    }
}
