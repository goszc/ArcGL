package dev.arcgl.diagnostics;

/**
 * Attribution tag captured for an originating frame at renderFrame begin/end.
 * Every pending GPU/pass query and every resolved sample keeps this tag so
 * completion order can never move a sample into another run, phase or warmup
 * window.
 */
final class FrameTag {
    static final FrameTag LIVE = new FrameTag(null, null, 0L, "live");

    final String benchmarkId;
    final String scenario;
    final long phaseId;
    final String phase;

    FrameTag(String benchmarkId, String scenario, long phaseId, String phase) {
        this.benchmarkId = benchmarkId;
        this.scenario = scenario;
        this.phaseId = phaseId;
        this.phase = phase;
    }

    boolean isAttributed() {
        return benchmarkId != null;
    }

    boolean isMeasure() {
        return "measure".equals(phase) && benchmarkId != null;
    }
}
