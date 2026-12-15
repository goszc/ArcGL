package dev.arcgl.diagnostics;

import java.util.Arrays;

/**
 * Bounded per-sampled-frame snapshot buffer for pass-timing+counters mode.
 * Only CPU-observable Voxy queue/geometry counters are stored (no GPU
 * readback, no Voxy RenderStatistics/GPUTiming activation).
 */
final class PassCountersBuffer {
    static final int UNKNOWN = -1;

    static final class Row {
        long frameId;
        int frameSampleIndex;
        String benchmarkId;
        String scenario;
        long phaseId;
        String phase;
        int contextId;
        long framePeriodNs;
        long frameCpuNs;
        boolean available;
        String unavailableReason;
        int voxyPresent; // 0/1/-1 unknown
        long activeSections;
        long geometrySectionCount;
        long geometryMaxSectionCount;
        long geometryUsedBytes;
        long geometryCapacityBytes;
        int nodeManagerHasWork; // 0/1/-1 unknown
        long renderGenTasks;
        long modelProcessing;
        int modelQueuesEmpty; // 0/1/-1 unknown
        long viewportFrameId;
        long viewportWidth;
        long viewportHeight;
    }

    private final Row[] rows;
    private int size = 0;
    private int dropped = 0;

    PassCountersBuffer(int capacity) {
        rows = new Row[Math.max(1, capacity)];
    }

    boolean add(Row row) {
        if (size >= rows.length) {
            dropped++;
            return false;
        }
        rows[size++] = row;
        return true;
    }

    int size() {
        return size;
    }

    int dropped() {
        return dropped;
    }

    Row get(int i) {
        return rows[i];
    }

    PassCountersBuffer copyLinear() {
        PassCountersBuffer copy = new PassCountersBuffer(Math.max(1, size));
        for (int i = 0; i < size; i++) copy.rows[copy.size++] = rows[i];
        return copy;
    }

    /** Clears stored rows (used after finalization snapshot to release memory). */
    void clear() {
        Arrays.fill(rows, 0, size, null);
        size = 0;
    }
}
