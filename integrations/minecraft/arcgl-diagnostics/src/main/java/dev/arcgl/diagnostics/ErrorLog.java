package dev.arcgl.diagnostics;

import com.google.gson.JsonArray;
import com.google.gson.JsonObject;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Deque;
import java.util.List;

/** Bounded in-memory error/GL-message ring; no disk writes and no secrets. */
final class ErrorLog {
    private static final int MAX_ENTRIES = 256;
    private final Deque<Entry> entries = new ArrayDeque<>();

    static final class Entry {
        long timeMs;
        String source;
        String message;
    }

    synchronized void add(String source, String message) {
        Entry e = new Entry();
        e.timeMs = System.currentTimeMillis();
        e.source = truncate(source, 64);
        e.message = truncate(message, 1000);
        entries.addLast(e);
        while (entries.size() > MAX_ENTRIES) entries.removeFirst();
    }

    synchronized int size() {
        return entries.size();
    }

    synchronized List<JsonObject> recent(int limit) {
        List<JsonObject> out = new ArrayList<>();
        List<Entry> snapshot = new ArrayList<>(entries);
        for (int i = snapshot.size() - 1; i >= 0 && out.size() < limit; i--) {
            Entry e = snapshot.get(i);
            JsonObject o = new JsonObject();
            o.addProperty("time_ms", e.timeMs);
            o.addProperty("source", e.source);
            o.addProperty("message", e.message);
            out.add(o);
        }
        return out;
    }

    synchronized JsonArray toJsonArray(int limit) {
        JsonArray a = new JsonArray();
        for (JsonObject o : recent(limit)) a.add(o);
        return a;
    }

    private static String truncate(String s, int max) {
        if (s == null) return "";
        return s.length() <= max ? s : s.substring(0, max);
    }
}
