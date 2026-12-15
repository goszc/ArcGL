package dev.arcgl.diagnostics;

import com.google.gson.JsonArray;
import com.google.gson.JsonElement;
import com.google.gson.JsonNull;
import com.google.gson.JsonObject;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.TreeSet;

/**
 * Pure computation of per-run/live pass summaries (arcgl.pass.summary.v1) from
 * bounded pass rows and CPU counter snapshots. Runs off the render thread
 * (job finalization worker or HTTP worker operating on a snapshot copy).
 *
 * <p>Semantics: every pass interval is inclusive (from hook HEAD timestamp to
 * hook RETURN timestamp); a parent interval contains its children. Exclusive
 * GPU/CPU values are estimated per parent instance as inclusive minus the sum
 * of direct children's inclusive values for the same frame/parent instance,
 * clamped at zero (never added on top of children). Missing metrics are null
 * with an explicit reason, never fabricated zeros.</p>
 */
final class PassSummarizer {
    static final String SUMMARY_SCHEMA = "arcgl.pass.summary.v1";
    static final String OVERHEAD_LABEL = "not measured on hardware in this build; pass modes are sampled every "
            + "sample_every frames with a bounded pool/cap. Treat pass profiling as diagnostic until B580 validation "
            + "shows mean frametime perturbation below the 2% target; otherwise increase sample_every or label runs diagnostic-only.";

    private PassSummarizer() {}

    static final class Input {
        String benchmarkId;
        String scenario;
        String mode = PassTelemetry.MODE;
        int sampleEvery = PassTelemetry.SAMPLE_EVERY;
        boolean available = true;
        String reason;
        int frameSamples = -1;
        long[] gpuByFrame;
        long rowsDropped;
        PassBuffer rows;
        PassCountersBuffer counters;
        JsonObject queryStats;
        JsonElement rawExport;
    }

    static final class ParentKey {
        final long frameId;
        final int passId;
        final int instance;

        ParentKey(long frameId, int passId, int instance) {
            this.frameId = frameId;
            this.passId = passId;
            this.instance = instance;
        }

        @Override
        public boolean equals(Object o) {
            if (!(o instanceof ParentKey k)) return false;
            return frameId == k.frameId && passId == k.passId && instance == k.instance;
        }

        @Override
        public int hashCode() {
            int h = Long.hashCode(frameId);
            h = 31 * h + passId;
            h = 31 * h + instance;
            return h;
        }
    }

    static JsonObject unavailableSummary(String benchmarkId, String scenario, String mode, int sampleEvery,
                                         String reason, JsonObject queryStats) {
        Input in = new Input();
        in.benchmarkId = benchmarkId;
        in.scenario = scenario;
        in.mode = mode;
        in.sampleEvery = sampleEvery;
        in.available = false;
        in.reason = reason;
        in.queryStats = queryStats;
        in.rawExport = null;
        return summarize(in);
    }

    static JsonObject summarizeLive(PassBuffer snapshot, PassCountersBuffer.Row lastCounters, JsonObject queryStats) {
        Input in = new Input();
        in.benchmarkId = null;
        in.scenario = null;
        in.mode = PassTelemetry.MODE;
        in.sampleEvery = PassTelemetry.SAMPLE_EVERY;
        String gate = VoxyHookGate.supportedVersionReason();
        in.available = PassTelemetry.HOOKS_ENABLED && gate == null;
        in.reason = PassTelemetry.disabledReasonText() != null ? PassTelemetry.disabledReasonText() : gate;
        in.rows = snapshot;
        in.queryStats = queryStats;
        if (lastCounters != null) {
            PassCountersBuffer cb = new PassCountersBuffer(1);
            cb.add(lastCounters);
            in.counters = cb;
        }
        JsonObject re = new JsonObject();
        re.addProperty("written", false);
        re.addProperty("reason", "live ring summary; raw export is written only at benchmark job finalization");
        in.rawExport = re;
        return summarize(in);
    }

    static JsonObject summarize(Input in) {
        final PassBuffer rows = in.rows == null ? new PassBuffer(1, false) : in.rows;
        final int n = rows.size();
        final long[] gpuByFrame = in.gpuByFrame;

        // Direct children inclusive sums keyed by parent interval instance.
        HashMap<ParentKey, long[]> childSums = new HashMap<>();
        int[] counts = new int[PassCatalog.MAX_PASS_ID + 1];
        LinkedHashMap<Long, FrameAgg> frameAgg = new LinkedHashMap<>();
        for (int i = 0; i < n; i++) {
            int p = rows.phys(i);
            int passId = rows.passId[p];
            if (passId > 0 && passId <= PassCatalog.MAX_PASS_ID) counts[passId]++;
            if (rows.parentPassId[p] >= 0) {
                ParentKey key = new ParentKey(rows.frameId[p], rows.parentPassId[p], rows.parentInstance[p]);
                long[] sum = childSums.get(key);
                if (sum == null) {
                    sum = new long[2];
                    childSums.put(key, sum);
                }
                sum[0] += rows.gpuNs[p];
                sum[1] += rows.cpuWallNs[p];
            }
            FrameAgg fa = frameAgg.get(rows.frameId[p]);
            if (fa == null) {
                fa = new FrameAgg();
                fa.framePeriodNs = rows.framePeriodNs[p];
                fa.frameCpuNs = rows.frameCpuNs[p];
                fa.sampleIndex = rows.frameSampleIndex[p];
                fa.contextId = rows.contextId[p];
                long fg = frameGpuNs(rows.frameSampleIndex[p], gpuByFrame);
                fa.frameGpuNs = fg;
                frameAgg.put(rows.frameId[p], fa);
            }
            if (rows.parentPassId[p] < 0) {
                fa.topCpuNs += rows.cpuWallNs[p];
                fa.topGpuNs += rows.gpuNs[p];
            }
        }

        double[][] incGpu = new double[PassCatalog.MAX_PASS_ID + 1][];
        double[][] incCpu = new double[PassCatalog.MAX_PASS_ID + 1][];
        double[][] excGpu = new double[PassCatalog.MAX_PASS_ID + 1][];
        double[][] excCpu = new double[PassCatalog.MAX_PASS_ID + 1][];
        int[] fill = new int[PassCatalog.MAX_PASS_ID + 1];
        @SuppressWarnings("unchecked")
        Set<Long>[] passFrames = new HashSet[PassCatalog.MAX_PASS_ID + 1];
        @SuppressWarnings("unchecked")
        LinkedHashSet<String>[] passParents = new LinkedHashSet[PassCatalog.MAX_PASS_ID + 1];
        for (int id = 1; id <= PassCatalog.MAX_PASS_ID; id++) {
            if (counts[id] > 0) {
                incGpu[id] = new double[counts[id]];
                incCpu[id] = new double[counts[id]];
                excGpu[id] = new double[counts[id]];
                excCpu[id] = new double[counts[id]];
                passFrames[id] = new HashSet<>();
                passParents[id] = new LinkedHashSet<>();
            }
        }
        long clampedExclusive = 0;
        for (int i = 0; i < n; i++) {
            int p = rows.phys(i);
            int passId = rows.passId[p];
            if (passId <= 0 || passId > PassCatalog.MAX_PASS_ID) continue;
            int k = fill[passId]++;
            long g = rows.gpuNs[p];
            long c = rows.cpuWallNs[p];
            long[] child = childSums.get(new ParentKey(rows.frameId[p], passId, rows.instance[p]));
            long eg = g - (child == null ? 0 : child[0]);
            long ec = c - (child == null ? 0 : child[1]);
            if (eg < 0) { eg = 0; clampedExclusive++; }
            if (ec < 0) { ec = 0; clampedExclusive++; }
            incGpu[passId][k] = g / 1e6;
            incCpu[passId][k] = c / 1e6;
            excGpu[passId][k] = eg / 1e6;
            excCpu[passId][k] = ec / 1e6;
            passFrames[passId].add(rows.frameId[p]);
            int parentId = rows.parentPassId[p];
            if (parentId >= 0) {
                String pn = PassCatalog.name(parentId);
                passParents[passId].add(pn != null ? pn : ("unknown_" + parentId));
            }
        }

        JsonArray passes = new JsonArray();
        JsonArray instrumented = new JsonArray();
        JsonArray observed = new JsonArray();
        JsonArray notObserved = new JsonArray();
        JsonArray unavailable = new JsonArray();
        for (PassCatalog.PassDef d : PassCatalog.DEFS) {
            VoxyHookGate.HookInfo hook = VoxyHookGate.status(d.id);
            JsonObject pj = new JsonObject();
            pj.addProperty("pass", d.name);
            pj.addProperty("pass_id", d.id);
            pj.addProperty("category", d.category);
            pj.addProperty("lane", d.lane);
            pj.addProperty("hook", d.hook);
            pj.addProperty("description", d.description);
            pj.addProperty("inclusive", true);
            pj.addProperty("hook_status", hook.status);
            if (hook.reason == null) pj.add("hook_reason", JsonNull.INSTANCE);
            else pj.addProperty("hook_reason", hook.reason);
            int samples = counts[d.id];
            boolean isObserved = samples > 0;
            pj.addProperty("observed", isObserved);
            pj.addProperty("samples", samples);
            pj.addProperty("frames_observed", isObserved ? passFrames[d.id].size() : 0);
            pj.add("invocations_per_frame_mean", nullable(isObserved ? (double) samples / passFrames[d.id].size() : null));
            pj.add("gpu_ms", isObserved ? statsMs(incGpu[d.id]) : JsonNull.INSTANCE);
            pj.add("cpu_wall_ms", isObserved ? statsMs(incCpu[d.id]) : JsonNull.INSTANCE);
            pj.add("exclusive_gpu_ms", isObserved ? statsMs(excGpu[d.id]) : JsonNull.INSTANCE);
            pj.add("exclusive_cpu_wall_ms", isObserved ? statsMs(excCpu[d.id]) : JsonNull.INSTANCE);
            JsonArray parents = new JsonArray();
            if (isObserved) {
                for (String pn : passParents[d.id]) parents.add(pn);
            }
            pj.add("parents_observed", parents);
            String coverageReason = null;
            if (!in.available) coverageReason = in.reason != null ? in.reason : "pass profiling unavailable";
            else if (!isObserved) {
                if ("unavailable".equals(hook.status)) coverageReason = hook.reason;
                else if ("version_gated_out".equals(hook.status)) coverageReason = hook.reason;
                else if ("normal".equals(d.lane)) coverageReason = "hook registered but not invoked in sampled frames (Normal/no-Iris lane pass)";
                else if ("iris".equals(d.lane)) coverageReason = "hook registered but not invoked in sampled frames (Iris shaders lane pass)";
                else coverageReason = "hook registered but not invoked in sampled frames (pipeline/lane may differ; see gaps)";
            }
            if (coverageReason == null) pj.add("coverage_reason", JsonNull.INSTANCE);
            else pj.addProperty("coverage_reason", coverageReason);
            pj.addProperty("exclusive_semantics",
                    "inclusive interval minus sum of direct children inclusive intervals for the same frame/parent instance; clamped at 0");
            passes.add(pj);

            if ("hooked".equals(hook.status)) instrumented.add(d.name);
            if (isObserved) observed.add(d.name);
            else {
                JsonObject no = new JsonObject();
                no.addProperty("pass", d.name);
                no.addProperty("hook_status", hook.status);
                no.addProperty("reason", coverageReason);
                notObserved.add(no);
            }
            if ("unavailable".equals(hook.status) || "version_gated_out".equals(hook.status)) {
                JsonObject un = new JsonObject();
                un.addProperty("pass", d.name);
                un.addProperty("hook_status", hook.status);
                un.addProperty("reason", hook.reason);
                unavailable.add(un);
            }
        }

        JsonObject coverage = new JsonObject();
        coverage.addProperty("catalog_version", PassCatalog.CATALOG_VERSION);
        coverage.addProperty("target_voxy_version", PassCatalog.TARGET_VOXY_VERSION);
        coverage.addProperty("mode", in.mode);
        coverage.addProperty("sample_every", in.sampleEvery);
        coverage.add("passes_instrumented", instrumented);
        coverage.add("passes_observed", observed);
        coverage.add("passes_not_observed", notObserved);
        coverage.add("passes_unavailable", unavailable);
        coverage.add("gaps", VoxyHookGate.gapsJson().getAsJsonArray("gaps"));

        // Frame residuals: only Voxy pass intervals are subtracted from the whole frame.
        List<Double> frameCpu = new ArrayList<>();
        List<Double> unattrCpu = new ArrayList<>();
        List<Double> frameGpu = new ArrayList<>();
        List<Double> unattrGpu = new ArrayList<>();
        int negCpu = 0;
        int negGpu = 0;
        int framesWithGpu = 0;
        for (Map.Entry<Long, FrameAgg> e : frameAgg.entrySet()) {
            FrameAgg fa = e.getValue();
            double fc = fa.frameCpuNs / 1e6;
            double uc = (fa.frameCpuNs - fa.topCpuNs) / 1e6;
            frameCpu.add(fc);
            unattrCpu.add(uc);
            if (uc < 0) negCpu++;
            if (fa.frameGpuNs > 0) {
                framesWithGpu++;
                double fg = fa.frameGpuNs / 1e6;
                double ug = (fa.frameGpuNs - fa.topGpuNs) / 1e6;
                frameGpu.add(fg);
                unattrGpu.add(ug);
                if (ug < 0) negGpu++;
            }
        }
        JsonObject residuals = new JsonObject();
        residuals.addProperty("formula",
                "unattributed_frame_cpu_ms = frame_cpu_ms - sum(top-level Voxy pass cpu_wall_ms for that frame); "
                        + "unattributed_frame_gpu_ms = frame_gpu_ms - sum(top-level Voxy pass gpu_ms for that frame). "
                        + "Only Voxy passes are instrumented: the residual contains non-Voxy engine work, gaps between "
                        + "Voxy passes and uninstrumented Voxy work; it is not attributed to any pass.");
        residuals.addProperty("frames_analyzed", frameAgg.size());
        residuals.addProperty("frames_with_resolved_frame_gpu", framesWithGpu);
        residuals.add("frame_cpu_ms", statsMs(toArray(frameCpu)));
        residuals.add("unattributed_frame_cpu_ms", statsMs(toArray(unattrCpu)));
        residuals.addProperty("negative_cpu_residual_frames", negCpu);
        residuals.add("frame_gpu_ms", statsMs(toArray(frameGpu)));
        residuals.add("unattributed_frame_gpu_ms", statsMs(toArray(unattrGpu)));
        residuals.addProperty("negative_gpu_residual_frames", negGpu);
        residuals.addProperty("clamped_exclusive_components", clampedExclusive);

        JsonObject o = new JsonObject();
        o.addProperty("schema", SUMMARY_SCHEMA);
        addNullableString(o, "benchmark_id", in.benchmarkId);
        addNullableString(o, "scenario_id", in.scenario);
        o.addProperty("mode", in.mode);
        o.addProperty("sample_every", in.sampleEvery);
        o.addProperty("available", in.available);
        addNullableString(o, "reason", in.reason);
        o.addProperty("method", PassTelemetry.METHOD);
        o.addProperty("sample_count", n);
        o.addProperty("frames_observed", frameAgg.size());
        if (in.frameSamples >= 0) o.addProperty("frame_samples_in_job", in.frameSamples);
        else o.add("frame_samples_in_job", JsonNull.INSTANCE);
        o.addProperty("frames_with_resolved_gpu", framesWithGpu);
        o.addProperty("rows_dropped_buffer_full", in.rowsDropped);
        o.add("context_ids", PassRawExport.contextIds(rows, in.counters));
        o.add("query_stats", in.queryStats == null ? new JsonObject() : in.queryStats.deepCopy());
        if (in.counters != null && in.counters.size() > 0) {
            o.add("counters", summarizeCounters(in.counters));
        } else if (PassTelemetry.MODE.equals(PassTelemetry.MODE_PASS_COUNTERS)) {
            JsonObject empty = new JsonObject();
            empty.addProperty("observations", 0);
            empty.addProperty("available_observations", 0);
            empty.addProperty("reason", "no CPU counter snapshots for this run");
            o.add("counters", empty);
        }
        o.add("passes", passes);
        o.add("coverage", coverage);
        o.add("residuals", residuals);
        JsonObject overhead = new JsonObject();
        overhead.addProperty("measured", false);
        overhead.addProperty("label", OVERHEAD_LABEL);
        o.add("overhead", overhead);
        if (in.rawExport != null) o.add("raw_export", in.rawExport);
        else {
            JsonObject re = new JsonObject();
            re.addProperty("written", false);
            re.addProperty("reason", in.available ? "raw export not requested" : "pass profiling unavailable");
            o.add("raw_export", re);
        }
        return o;
    }

    private static final class FrameAgg {
        long framePeriodNs;
        long frameCpuNs;
        long frameGpuNs;
        long topCpuNs;
        long topGpuNs;
        int sampleIndex;
        int contextId;
    }

    private static long frameGpuNs(int sampleIndex, long[] gpuByFrame) {
        if (gpuByFrame == null || sampleIndex < 0 || sampleIndex >= gpuByFrame.length) return 0L;
        return gpuByFrame[sampleIndex];
    }

    private static double[] toArray(List<Double> list) {
        double[] a = new double[list.size()];
        for (int i = 0; i < a.length; i++) a[i] = list.get(i);
        return a;
    }

    static JsonElement counterRowJson(PassCountersBuffer.Row r) {
        if (r == null) return JsonNull.INSTANCE;
        JsonObject o = new JsonObject();
        o.addProperty("frame_id", r.frameId);
        if (r.frameSampleIndex >= 0) o.addProperty("frame_sample_index", r.frameSampleIndex);
        else o.add("frame_sample_index", JsonNull.INSTANCE);
        addNullableString(o, "benchmark_id", r.benchmarkId);
        addNullableString(o, "scenario_id", r.scenario);
        o.addProperty("phase_id", r.phaseId);
        addNullableString(o, "phase", r.phase);
        o.addProperty("context_id", r.contextId);
        o.addProperty("available", r.available);
        addNullableString(o, "unavailable_reason", r.unavailableReason);
        o.add("counters", counterValuesJson(r));
        return o;
    }

    private static JsonObject counterValuesJson(PassCountersBuffer.Row r) {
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
        return c;
    }

    private static JsonObject summarizeCounters(PassCountersBuffer counters) {
        JsonObject out = new JsonObject();
        out.addProperty("source", "CPU-side reflection snapshots of Voxy 0.2.19-beta queue/geometry state at sampled frame end; "
                + "no GPU readback; Voxy RenderStatistics/GPUTiming stay disabled");
        out.addProperty("observations", counters.size());
        int avail = 0;
        LinkedHashMap<String, Integer> reasons = new LinkedHashMap<>();
        for (int i = 0; i < counters.size(); i++) {
            PassCountersBuffer.Row r = counters.get(i);
            if (r.available) avail++;
            if (r.unavailableReason != null && reasons.size() < 8) {
                reasons.merge(r.unavailableReason, 1, Integer::sum);
            }
        }
        out.addProperty("available_observations", avail);
        JsonObject rc = new JsonObject();
        for (Map.Entry<String, Integer> e : reasons.entrySet()) rc.addProperty(e.getKey(), e.getValue());
        out.add("unavailable_reason_counts", rc);
        JsonObject metrics = new JsonObject();
        metrics.add("voxy_present", boolCounter(counters, 0));
        metrics.add("active_sections", numericCounter(counters, 1));
        metrics.add("geometry_section_count", numericCounter(counters, 2));
        metrics.add("geometry_max_section_count", numericCounter(counters, 3));
        metrics.add("geometry_used_bytes", numericCounter(counters, 4));
        metrics.add("geometry_capacity_bytes", numericCounter(counters, 5));
        metrics.add("node_manager_has_work", boolCounter(counters, 6));
        metrics.add("render_gen_tasks", numericCounter(counters, 7));
        metrics.add("model_processing", numericCounter(counters, 8));
        metrics.add("model_queues_empty", boolCounter(counters, 9));
        metrics.add("viewport_frame_id", numericCounter(counters, 10));
        metrics.add("viewport_width", numericCounter(counters, 11));
        metrics.add("viewport_height", numericCounter(counters, 12));
        out.add("metrics", metrics);
        return out;
    }

    private static long counterValue(PassCountersBuffer.Row r, int metric) {
        return switch (metric) {
            case 0 -> r.voxyPresent;
            case 1 -> r.activeSections;
            case 2 -> r.geometrySectionCount;
            case 3 -> r.geometryMaxSectionCount;
            case 4 -> r.geometryUsedBytes;
            case 5 -> r.geometryCapacityBytes;
            case 6 -> r.nodeManagerHasWork;
            case 7 -> r.renderGenTasks;
            case 8 -> r.modelProcessing;
            case 9 -> r.modelQueuesEmpty;
            case 10 -> r.viewportFrameId;
            case 11 -> r.viewportWidth;
            case 12 -> r.viewportHeight;
            default -> PassCountersBuffer.UNKNOWN;
        };
    }

    private static JsonObject numericCounter(PassCountersBuffer counters, int metric) {
        int n = counters.size();
        long[] vals = new long[n];
        int c = 0;
        for (int i = 0; i < n; i++) {
            long v = counterValue(counters.get(i), metric);
            if (v >= 0) vals[c++] = v;
        }
        if (c == 0) {
            return statsJson(new double[0], 0);
        }
        double[] d = new double[c];
        for (int i = 0; i < c; i++) d[i] = vals[i];
        return statsJson(d, c);
    }

    private static JsonObject boolCounter(PassCountersBuffer counters, int metric) {
        int n = counters.size();
        int yes = 0, no = 0;
        for (int i = 0; i < n; i++) {
            long v = counterValue(counters.get(i), metric);
            if (v == 1) yes++;
            else if (v == 0) no++;
        }
        JsonObject o = new JsonObject();
        int m = yes + no;
        o.addProperty("samples", m);
        o.addProperty("true_count", yes);
        o.addProperty("false_count", no);
        o.add("true_fraction", nullable(m > 0 ? (double) yes / m : null));
        if (m == 0) o.addProperty("reason", "no available observations");
        return o;
    }

    // ------------------------------------------------------------------
    // Statistics helpers (ms from ns; linear-interpolated percentiles)
    // ------------------------------------------------------------------
    static JsonObject statsMs(double[] valuesMs) {
        return statsJson(valuesMs, valuesMs.length);
    }

    static JsonObject statsJson(double[] values, int count) {
        if (count <= 0) {
            JsonObject o = new JsonObject();
            o.add("min", JsonNull.INSTANCE);
            o.add("median", JsonNull.INSTANCE);
            o.add("p95", JsonNull.INSTANCE);
            o.add("p99", JsonNull.INSTANCE);
            o.add("max", JsonNull.INSTANCE);
            o.add("mean", JsonNull.INSTANCE);
            o.addProperty("samples", 0);
            return o;
        }
        double[] sorted = Arrays.copyOf(values, count);
        Arrays.sort(sorted);
        double sum = 0;
        for (double v : sorted) sum += v;
        JsonObject o = new JsonObject();
        o.add("min", nullable(sorted[0]));
        o.add("median", nullable(percentile(sorted, 0.50)));
        o.add("p95", nullable(percentile(sorted, 0.95)));
        o.add("p99", nullable(percentile(sorted, 0.99)));
        o.add("max", nullable(sorted[count - 1]));
        o.add("mean", nullable(sum / count));
        o.addProperty("samples", count);
        return o;
    }

    static double percentile(double[] sorted, double q) {
        if (sorted.length == 0) return Double.NaN;
        if (sorted.length == 1) return sorted[0];
        double pos = q * (sorted.length - 1);
        int lo = (int) Math.floor(pos);
        int hi = (int) Math.ceil(pos);
        if (lo == hi) return sorted[lo];
        double frac = pos - lo;
        return sorted[lo] + (sorted[hi] - sorted[lo]) * frac;
    }

    private static JsonElement nullable(Double v) {
        return v == null || v.isNaN() || v.isInfinite() ? JsonNull.INSTANCE : new com.google.gson.JsonPrimitive(v);
    }

    private static void addNullableString(JsonObject o, String k, String v) {
        if (v == null) o.add(k, JsonNull.INSTANCE); else o.addProperty(k, v);
    }

    private static void addNullableLong(JsonObject o, String k, long v) {
        if (v < 0) o.add(k, JsonNull.INSTANCE); else o.addProperty(k, v);
    }

    private static void addNullableBool(JsonObject o, String k, int v) {
        if (v < 0) o.add(k, JsonNull.INSTANCE); else o.addProperty(k, v != 0);
    }
}
