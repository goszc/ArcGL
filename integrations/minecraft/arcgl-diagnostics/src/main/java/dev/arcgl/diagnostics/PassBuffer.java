package dev.arcgl.diagnostics;

/**
 * Compact bounded pass-sample storage. Primitive arrays are used to avoid
 * per-sample object churn on the render thread; strings stored are only safe
 * identifiers (benchmark id, scenario id, phase name), never tokens or paths.
 *
 * <p>Supports linear append (benchmark jobs) or overwrite-oldest (live ring).
 * Access is single-writer (render thread) plus snapshot copies under an
 * external lock for HTTP/finalization.</p>
 */
final class PassBuffer {
    final int capacity;
    final boolean ring;
    private long totalAdded = 0;

    final long[] frameId;
    final long[] phaseId;
    final long[] gpuNs;
    final long[] cpuWallNs;
    final long[] framePeriodNs;
    final long[] frameCpuNs;
    final int[] frameSampleIndex;
    final int[] passId;
    final int[] parentPassId;
    final int[] parentInstance;
    final int[] instance;
    final int[] depth;
    final int[] contextId;
    final String[] benchmarkId;
    final String[] scenario;
    final String[] phase;

    PassBuffer(int capacity, boolean ring) {
        this.capacity = Math.max(1, capacity);
        this.ring = ring;
        frameId = new long[this.capacity];
        phaseId = new long[this.capacity];
        gpuNs = new long[this.capacity];
        cpuWallNs = new long[this.capacity];
        framePeriodNs = new long[this.capacity];
        frameCpuNs = new long[this.capacity];
        frameSampleIndex = new int[this.capacity];
        passId = new int[this.capacity];
        parentPassId = new int[this.capacity];
        parentInstance = new int[this.capacity];
        instance = new int[this.capacity];
        depth = new int[this.capacity];
        contextId = new int[this.capacity];
        benchmarkId = new String[this.capacity];
        scenario = new String[this.capacity];
        phase = new String[this.capacity];
    }

    /** Returns false when a linear buffer is full (the caller counts the drop). */
    boolean add(long frameIdV, int frameSampleIndexV, String benchmarkIdV, String scenarioV,
                long phaseIdV, String phaseV, int contextIdV,
                int passIdV, int parentPassIdV, int parentInstanceV, int instanceV, int depthV,
                long gpuNsV, long cpuWallNsV, long framePeriodNsV, long frameCpuNsV) {
        final int idx;
        if (ring) {
            idx = (int) (totalAdded % capacity);
        } else {
            if (totalAdded >= capacity) return false;
            idx = (int) totalAdded;
        }
        frameId[idx] = frameIdV;
        frameSampleIndex[idx] = frameSampleIndexV;
        benchmarkId[idx] = benchmarkIdV;
        scenario[idx] = scenarioV;
        phaseId[idx] = phaseIdV;
        phase[idx] = phaseV;
        contextId[idx] = contextIdV;
        passId[idx] = passIdV;
        parentPassId[idx] = parentPassIdV;
        parentInstance[idx] = parentInstanceV;
        instance[idx] = instanceV;
        depth[idx] = depthV;
        gpuNs[idx] = gpuNsV;
        cpuWallNs[idx] = cpuWallNsV;
        framePeriodNs[idx] = framePeriodNsV;
        frameCpuNs[idx] = frameCpuNsV;
        totalAdded++;
        return true;
    }

    int size() {
        return (int) Math.min(totalAdded, capacity);
    }

    long totalAdded() {
        return totalAdded;
    }

    /** Physical array index of logical sample i (0 = oldest retained). */
    int phys(int logical) {
        int size = size();
        if (logical < 0 || logical >= size) throw new IndexOutOfBoundsException(logical);
        long start = totalAdded - size;
        return (int) ((start + logical) % capacity);
    }

    PassBuffer copyLinear() {
        int n = size();
        PassBuffer copy = new PassBuffer(Math.max(1, n), false);
        for (int i = 0; i < n; i++) {
            copy.addRaw(this, phys(i));
        }
        return copy;
    }

    /** Append one physical row from another buffer without re-packing logical order. */
    private void addRaw(PassBuffer src, int p) {
        int d = (int) totalAdded;
        frameId[d] = src.frameId[p];
        frameSampleIndex[d] = src.frameSampleIndex[p];
        benchmarkId[d] = src.benchmarkId[p];
        scenario[d] = src.scenario[p];
        phaseId[d] = src.phaseId[p];
        phase[d] = src.phase[p];
        contextId[d] = src.contextId[p];
        passId[d] = src.passId[p];
        parentPassId[d] = src.parentPassId[p];
        parentInstance[d] = src.parentInstance[p];
        instance[d] = src.instance[p];
        depth[d] = src.depth[p];
        gpuNs[d] = src.gpuNs[p];
        cpuWallNs[d] = src.cpuWallNs[p];
        framePeriodNs[d] = src.framePeriodNs[p];
        frameCpuNs[d] = src.frameCpuNs[p];
        totalAdded++;
    }
}
