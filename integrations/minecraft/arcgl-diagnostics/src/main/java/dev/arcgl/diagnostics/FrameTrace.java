package dev.arcgl.diagnostics;

import com.google.gson.JsonObject;
import java.lang.management.ManagementFactory;
import java.lang.management.ThreadMXBean;
import java.nio.file.Files;

/** Opt-in bounded storage. CPU time is scheduler accounting, not a GPU wait measurement. */
final class FrameTrace {
    static final boolean ENABLED = Boolean.getBoolean("arcgl.trace.frames");
    private static final ThreadMXBean CLOCK = ENABLED ? ManagementFactory.getThreadMXBean() : null;
    private final long[] ids, ends, cpu;

    FrameTrace(int capacity) {
        ids = new long[capacity];
        ends = new long[capacity];
        cpu = new long[capacity];
    }

    static long cpuTime() {
        if (CLOCK == null || !CLOCK.isCurrentThreadCpuTimeSupported() || !CLOCK.isThreadCpuTimeEnabled()) return -1;
        return CLOCK.getCurrentThreadCpuTime();
    }

    void record(int i, long frameId, long now, long start) {
        ids[i] = frameId;
        ends[i] = now;
        long end = cpuTime();
        cpu[i] = start < 0 || end < start ? -1 : end - start;
    }

    JsonObject write(String id, long[] periods, long[] render, long[] gpu) {
        JsonObject result = new JsonObject();
        try {
            var dir = DiagnosticsRuntime.get().gameDir().resolve("arcgl-passes");
            Files.createDirectories(dir);
            String file = id + ".frames.csv";
            try (var out = Files.newBufferedWriter(dir.resolve(file))) {
                out.write("index,frame_id,end_ns,period_ns,render_wall_ns,thread_cpu_ns,off_cpu_estimate_ns,gpu_ns\n");
                for (int i = 0; i < periods.length; i++) {
                    String running = cpu[i] < 0 ? "" : Long.toString(cpu[i]);
                    String other = cpu[i] < 0 || cpu[i] > render[i] ? "" : Long.toString(render[i] - cpu[i]);
                    String device = gpu == null || gpu[i] <= 0 ? "" : Long.toString(gpu[i]);
                    out.write(i + "," + ids[i] + "," + ends[i] + "," + periods[i] + "," + render[i]
                            + "," + running + "," + other + "," + device + "\n");
                }
            }
            result.addProperty("csv", file);
            result.addProperty("rows", periods.length);
            result.addProperty("limitations", "Blank for unavailable CPU, inconsistent clocks or unresolved GPU. "
                    + "CPU quantization and scheduling affect wall minus CPU. Not proof of driver waiting.");
        } catch (Exception ex) {
            result.addProperty("error", ex.getClass().getSimpleName());
        }
        return result;
    }
}
