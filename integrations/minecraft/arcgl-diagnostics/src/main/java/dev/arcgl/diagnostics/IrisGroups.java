package dev.arcgl.diagnostics;

import java.util.ArrayDeque;
import org.lwjgl.opengl.GL15C;
import org.lwjgl.opengl.GL33C;

/** Exclusive intervals between Iris debug markers. Render thread only. */
public final class IrisGroups {
    public static final boolean ENABLED = Boolean.getBoolean("arcgl.trace.iris");
    private static final int LIMIT = 2048;
    private static final ArrayDeque<Integer> free = new ArrayDeque<>();
    private static final ArrayDeque<Sample> pending = new ArrayDeque<>();
    private static final ArrayDeque<String> path = new ArrayDeque<>();
    private static Thread owner;
    private static int context;
    private static long frame;
    private static int created;
    private record Sample(int query, long frame, String name) {}

    static void begin(long id, FrameTag tag, int ctx) {
        if (ctx == 0 || !org.lwjgl.opengl.GL.getCapabilities().OpenGL33) return;
        if (ctx != context) {
            free.clear();
            pending.clear();
            created = 0;
            context = ctx;
        }
        StringBuilder rows = new StringBuilder();
        while (!pending.isEmpty()) {
            Sample s = pending.peek();
            if (GL15C.glGetQueryObjecti(s.query, GL15C.GL_QUERY_RESULT_AVAILABLE) == 0) break;
            long t = GL33C.glGetQueryObjectui64(s.query, GL15C.GL_QUERY_RESULT);
            rows.append(s.frame).append(',').append(t).append(',').append(s.name).append('|');
            free.add(pending.remove().query);
        }
        if (!rows.isEmpty()) org.slf4j.LoggerFactory.getLogger("ArcGL").info("IrisTicks {}", rows);
        if (tag.isMeasure() && id % 8 == 0) {
            frame = id;
            owner = Thread.currentThread();
            path.clear();
            mark();
        }
    }

    private static void mark() {
        if (free.isEmpty() && created < LIMIT) {
            free.add(GL15C.glGenQueries());
            created++;
        }
        if (free.isEmpty()) {
            owner = null;
            org.slf4j.LoggerFactory.getLogger("ArcGL").warn("Iris query overflow");
            return;
        }
        int q = free.remove();
        GL33C.glQueryCounter(q, GL33C.GL_TIMESTAMP);
        Sample active = new Sample(q, frame, path.isEmpty() ? "outside" : String.join("/", path));
        pending.add(active);
    }

    public static void push(String name) {
        if (owner != Thread.currentThread()) return;
        path.addLast(String.valueOf(name).replace('|', '_'));
        mark();
    }

    public static void pop() {
        if (owner != Thread.currentThread() || path.isEmpty()) return;
        path.removeLast();
        mark();
    }

    static void end() {
        if (owner != Thread.currentThread()) return;
        path.clear();
        path.add("END");
        mark();
        owner = null;
    }
}
