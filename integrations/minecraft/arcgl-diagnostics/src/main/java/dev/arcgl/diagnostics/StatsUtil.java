package dev.arcgl.diagnostics;

import java.util.Arrays;

/** Shared frame-time statistics with explicit null semantics for insufficient samples. */
final class StatsUtil {
    private StatsUtil() {}

    static final class Summary {
        int samples;
        Double avgFps;
        Double medianFps;
        Double low1Fps;
        Double low01Fps;
        Double avgMs;
        Double medianMs;
        Double p95Ms;
        Double p99Ms;
        Double p999Ms;
        Double minMs;
        Double maxMs;
        Double gpuAvgMs;
        Double gpuP50Ms;
        Double gpuP95Ms;
        Double gpuP99Ms;
        int gpuSamples;
    }

    /** Population nearest-rank percentile on an ascending sorted array. */
    static double percentileSorted(long[] sorted, double q) {
        if (sorted.length == 0) return Double.NaN;
        if (sorted.length == 1) return sorted[0];
        double pos = q * (sorted.length - 1);
        int lo = (int) Math.floor(pos);
        int hi = (int) Math.ceil(pos);
        if (lo == hi) return sorted[lo];
        double frac = pos - lo;
        return sorted[lo] + (sorted[hi] - sorted[lo]) * frac;
    }

    static double mean(long[] values, int count) {
        if (count <= 0) return Double.NaN;
        double sum = 0;
        for (int i = 0; i < count; i++) sum += values[i];
        return sum / count;
    }

    static Summary summarize(long[] periodNs, int count) {
        Summary s = new Summary();
        if (count <= 0) return s;
        s.samples = count;
        long[] whole = Arrays.copyOf(periodNs, count);
        Arrays.sort(whole);
        double avgNs = mean(whole, count);
        double medNs = percentileSorted(whole, 0.50);
        s.avgMs = avgNs / 1e6;
        s.medianMs = medNs / 1e6;
        s.avgFps = avgNs > 0 ? 1e9 / avgNs : null;
        s.medianFps = medNs > 0 ? 1e9 / medNs : null;
        s.p95Ms = percentileSorted(whole, 0.95) / 1e6;
        s.p99Ms = percentileSorted(whole, 0.99) / 1e6;
        s.p999Ms = percentileSorted(whole, 0.999) / 1e6;
        s.minMs = whole[0] / 1e6;
        s.maxMs = whole[count - 1] / 1e6;
        s.low1Fps = lowFpsFromWorst(whole, 0.01);
        s.low01Fps = lowFpsFromWorst(whole, 0.001);
        return s;
    }

    /**
     * 1%/0.1% low FPS: average period of the slowest N% frames, converted to FPS.
     * Count is max(1, ceil(samples * fraction)) so small runs still produce one value.
     */
    static Double lowFpsFromWorst(long[] sortedAscending, double fraction) {
        int n = sortedAscending.length;
        if (n == 0) return null;
        int worst = Math.max(1, (int) Math.ceil(n * fraction));
        double sum = 0;
        for (int i = n - worst; i < n; i++) sum += sortedAscending[i];
        double avg = sum / worst;
        return avg > 0 ? 1e9 / avg : null;
    }

    static void fillGpu(Summary s, long[] gpuNs, int count) {
        if (count <= 0) return;
        long[] sorted = Arrays.copyOf(gpuNs, count);
        Arrays.sort(sorted);
        s.gpuSamples = count;
        s.gpuAvgMs = mean(sorted, count) / 1e6;
        s.gpuP50Ms = percentileSorted(sorted, 0.50) / 1e6;
        s.gpuP95Ms = percentileSorted(sorted, 0.95) / 1e6;
        s.gpuP99Ms = percentileSorted(sorted, 0.99) / 1e6;
    }
}
