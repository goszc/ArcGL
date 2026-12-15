package dev.arcgl.diagnostics;

import com.google.gson.JsonArray;
import com.google.gson.JsonNull;
import com.google.gson.JsonObject;
import java.util.ArrayList;
import java.util.List;
import net.fabricmc.loader.api.FabricLoader;
import net.fabricmc.loader.api.ModContainer;

/**
 * Read-only inspection of installed Voxy 0.2.19-beta. Only methods/fields
 * verified in the installed JAR are accessed, via reflection to avoid a compile
 * dependency on all-rights-reserved Voxy. Unavailable values are null + reason.
 */
final class VoxyInspector {
    private static final String HOLDER = "me.cortex.voxy.client.core.IVoxyRenderSystemHolder";
    private static final String CONFIG = "me.cortex.voxy.client.config.VoxyConfig";
    private static final String CAPS = "me.cortex.voxy.client.core.gl.Capabilities";
    private static final String RENDER_PROPS = "me.cortex.voxy.client.core.RenderProperties";

    private VoxyInspector() {}

    static JsonObject collect() {
        JsonObject o = new JsonObject();
        boolean loaded = FabricLoader.getInstance().isModLoaded("voxy");
        o.addProperty("mod_loaded", loaded);
        if (!loaded) {
            o.addProperty("available", false);
            o.addProperty("reason", "Voxy mod not loaded");
            addUnavailable(o);
            return o;
        }
        String version = null;
        for (ModContainer c : FabricLoader.getInstance().getAllMods()) {
            if (c.getMetadata().getId().equals("voxy")) {
                version = c.getMetadata().getVersion().getFriendlyString();
                break;
            }
        }
        o.addProperty("mod_version", version);

        try {
            Object cfg = ReflectUtil.staticField(CONFIG, "CONFIG");
            if (cfg != null) {
                JsonObject cj = new JsonObject();
                putBool(cj, "enabled", cfg, "enabled");
                putBool(cj, "enable_rendering", cfg, "enableRendering");
                putBool(cj, "ingest_enabled", cfg, "ingestEnabled");
                putNumber(cj, "section_render_distance", cfg, "sectionRenderDistance");
                putInt(cj, "service_threads", cfg, "serviceThreads");
                putNumber(cj, "sub_division_size", cfg, "subDivisionSize");
                putString(cj, "fog_mode", cfg, "fogMode");
                putString(cj, "ssao_mode", cfg, "ssaoMode");
                o.add("config", cj);
            }
        } catch (Throwable t) {
            o.addProperty("config_error", t.toString());
        }

        try {
            Object caps = ReflectUtil.staticField(CAPS, "INSTANCE");
            if (caps != null) {
                JsonObject cj = new JsonObject();
                for (String b : List.of("isIntel", "isNvidia", "isAmd", "isMesa", "canQueryGpuMemory",
                        "indirectParameters", "compute", "INT64_t", "meshShaders", "sparseBuffer", "subgroup")) {
                    putBool(cj, b, caps, b);
                }
                for (String n : List.of("totalDedicatedMemory", "totalDynamicMemory", "ssboMaxSize", "ssboBindingAlignment")) {
                    putLong(cj, n, caps, n);
                }
                o.add("capabilities", cj);
            }
        } catch (Throwable t) {
            o.addProperty("capabilities_error", t.toString());
        }

        try {
            Object props = ReflectUtil.callStatic(RENDER_PROPS, "getRenderProperties", new Class<?>[0]);
            if (props != null) {
                o.addProperty("render_properties", props.toString());
            }
        } catch (Throwable ignored) {
            // optional
        }

        Object renderSystem = null;
        try {
            Class<?> holderClass = ReflectUtil.cls(HOLDER);
            Object holder = holderClass.getMethod("getNullableHolder").invoke(null);
            if (holder != null) {
                renderSystem = ReflectUtil.call(holder, "voxy$getRenderSystem", new Class<?>[0]);
            }
        } catch (Throwable t) {
            o.addProperty("holder_error", t.toString());
        }

        o.addProperty("render_system_present", renderSystem != null);
        if (renderSystem == null) {
            o.addProperty("available", true);
            o.addProperty("reason", "Voxy render system not created (no world / rendering disabled)");
            addUnavailable(o);
            return o;
        }
        o.addProperty("available", true);

        try {
            List<String> debug = new ArrayList<>();
            ReflectUtil.call(renderSystem, "addDebugInfo", new Class<?>[]{List.class}, debug);
            Object engine = ReflectUtil.call(renderSystem, "getEngine", new Class<?>[0]);
            if (engine != null) {
                JsonObject ej = new JsonObject();
                putInt(ej, "active_sections", engine, "getActiveSectionCount", new Class<?>[0]);
                putBool(ej, "live", engine, "isLive", new Class<?>[0]);
                List<String> engineDebug = new ArrayList<>();
                ReflectUtil.call(engine, "addDebugData", new Class<?>[]{List.class}, engineDebug);
                debug.addAll(engineDebug);
                o.add("engine", ej);
            }
            Object pipeline = ReflectUtil.field(renderSystem, "pipeline");
            if (pipeline != null) {
                o.addProperty("pipeline_class", pipeline.getClass().getName());
                List<String> pipeDebug = new ArrayList<>();
                try {
                    ReflectUtil.call(pipeline, "addDebug", new Class<?>[]{List.class}, pipeDebug);
                    debug.addAll(pipeDebug);
                } catch (Throwable ignored) {
                    // debug method optional
                }
                Object sectionRenderer = ReflectUtil.field(pipeline, "sectionRenderer");
                if (sectionRenderer != null) {
                    o.addProperty("section_renderer_class", sectionRenderer.getClass().getName());
                    try {
                        List<String> srDebug = new ArrayList<>();
                        ReflectUtil.call(sectionRenderer, "addDebug", new Class<?>[]{List.class}, srDebug);
                        debug.addAll(srDebug);
                    } catch (Throwable ignored) {
                        // debug method optional
                    }
                    try {
                        Object stats = ReflectUtil.field(sectionRenderer, "statisticsBuffer");
                        if (stats != null) {
                            Object size = ReflectUtil.call(stats, "size", new Class<?>[0]);
                            if (size instanceof Number n) o.addProperty("statistics_buffer_bytes", n.longValue());
                        }
                    } catch (Throwable ignored) {
                        // buffer details optional
                    }
                }
                Object fb = ReflectUtil.field(pipeline, "fb");
                if (fb != null) {
                    Object framebuffer = ReflectUtil.field(fb, "framebuffer");
                    if (framebuffer != null) {
                        Object id = ReflectUtil.field(framebuffer, "id");
                        if (id instanceof Number n) o.addProperty("pipeline_depth_fbo_id", n.intValue());
                    }
                    Object tex = ReflectUtil.call(fb, "getDepthTex", new Class<?>[0]);
                    if (tex != null) {
                        JsonObject tj = new JsonObject();
                        Object id = ReflectUtil.field(tex, "id");
                        if (id instanceof Number n) tj.addProperty("id", n.intValue());
                        putInt(tj, "width", tex, "getWidth", new Class<?>[0]);
                        putInt(tj, "height", tex, "getHeight", new Class<?>[0]);
                        putInt(tj, "format", tex, "getFormat", new Class<?>[0]);
                        o.add("pipeline_depth_texture", tj);
                    }
                }
            }
            Object viewport = ReflectUtil.call(renderSystem, "getViewport", new Class<?>[0]);
            if (viewport != null) {
                JsonObject vj = new JsonObject();
                putInt(vj, "width", viewport, "width");
                putInt(vj, "height", viewport, "height");
                putInt(vj, "frame_id", viewport, "frameId");
                putNumber(vj, "camera_x", viewport, "cameraX");
                putNumber(vj, "camera_y", viewport, "cameraY");
                putNumber(vj, "camera_z", viewport, "cameraZ");
                try {
                    Object db = ReflectUtil.field(viewport, "depthBoundingBuffer");
                    if (db != null) {
                        JsonObject dj = new JsonObject();
                        Object framebuffer = ReflectUtil.field(db, "framebuffer");
                        if (framebuffer != null) {
                            Object id = ReflectUtil.field(framebuffer, "id");
                            if (id instanceof Number n) dj.addProperty("fbo_id", n.intValue());
                        }
                        Object tex = ReflectUtil.call(db, "getDepthTex", new Class<?>[0]);
                        if (tex != null) {
                            Object id = ReflectUtil.field(tex, "id");
                            if (id instanceof Number n) dj.addProperty("texture_id", n.intValue());
                            putInt(dj, "width", tex, "getWidth", new Class<?>[0]);
                            putInt(dj, "height", tex, "getHeight", new Class<?>[0]);
                            putInt(dj, "format", tex, "getFormat", new Class<?>[0]);
                        }
                        vj.add("depth_bounding_buffer", dj);
                    }
                } catch (Throwable ignored) {
                    // optional
                }
                o.add("viewport", vj);
                for (String buf : List.of("drawCountCallBuffer", "drawCallBuffer", "positionScratchBuffer",
                        "indirectLookupBuffer", "visibilityBuffer")) {
                    try {
                        Object b = ReflectUtil.field(viewport, buf);
                        if (b != null) {
                            Object size = ReflectUtil.call(b, "size", new Class<?>[0]);
                            if (size instanceof Number n) o.addProperty("viewport_" + buf + "_bytes", n.longValue());
                        }
                    } catch (Throwable ignored) {
                        // optional viewport-specific buffer
                    }
                }
            }
            try {
                Object tracker = ReflectUtil.field(renderSystem, "renderDistanceTracker");
                if (tracker != null) {
                    Object rd = ReflectUtil.field(tracker, "renderDistance");
                    if (rd instanceof Number n) o.addProperty("active_lod_distance_sections", n.intValue());
                }
            } catch (Throwable ignored) {
                // optional
            }
            try {
                Object nodeManager = ReflectUtil.field(renderSystem, "nodeManager");
                if (nodeManager != null) {
                    putInt(o, "max_node_count", nodeManager, "maxNodeCount");
                    List<String> nmDebug = new ArrayList<>();
                    try {
                        ReflectUtil.call(nodeManager, "addDebug", new Class<?>[]{List.class}, nmDebug);
                        debug.addAll(nmDebug);
                    } catch (Throwable ignored) {}
                }
            } catch (Throwable ignored) {}
            try {
                Object geo = ReflectUtil.field(renderSystem, "geometryData");
                if (geo != null) {
                    JsonObject gj = new JsonObject();
                    putInt(gj, "section_count", geo, "getSectionCount", new Class<?>[0]);
                    putInt(gj, "max_section_count", geo, "getMaxSectionCount", new Class<?>[0]);
                    putLong(gj, "geometry_capacity_bytes", geo, "getGeometryCapacityBytes", new Class<?>[0]);
                    putLong(gj, "max_capacity", geo, "getMaxCapacity", new Class<?>[0]);
                    o.add("geometry", gj);
                }
            } catch (Throwable ignored) {}
            try {
                Class<?> mdic = ReflectUtil.cls("me.cortex.voxy.client.core.rendering.section.backend.mdic.MDICSectionRenderer");
                JsonObject constants = new JsonObject();
                for (String c : List.of("OPAQUE_DRAW_COUNT", "TRANSLUCENT_DRAW_COUNT", "TEMPORAL_DRAW_COUNT")) {
                    try {
                        Object v = ReflectUtil.findField(mdic, c).get(null);
                        if (v instanceof Number n) constants.addProperty(c, n.intValue());
                    } catch (Throwable ignored) {}
                }
                o.add("mdic_capacity_constants", constants);
            } catch (Throwable ignored) {}
            try {
                JsonObject alloc = new JsonObject();
                putLong(alloc, "gl_texture_count", null, "me.cortex.voxy.client.core.gl.GlTexture", "getCount");
                putLong(alloc, "gl_texture_estimated_bytes", null, "me.cortex.voxy.client.core.gl.GlTexture", "getEstimatedTotalSize");
                putLong(alloc, "gl_buffer_count", null, "me.cortex.voxy.client.core.gl.GlBuffer", "getCount");
                putLong(alloc, "gl_buffer_total_bytes", null, "me.cortex.voxy.client.core.gl.GlBuffer", "getTotalSize");
                o.add("voxy_allocations", alloc);
            } catch (Throwable ignored) {}
            JsonArray dbg = new JsonArray();
            for (String line : debug) dbg.add(line);
            o.add("debug_lines", dbg);
        } catch (Throwable t) {
            o.addProperty("inspection_error", t.getClass().getSimpleName() + ": " + t.getMessage());
        }
        addUnavailable(o);
        return o;
    }

    /**
     * Debug-only expensive readback of Voxy's viewport depth-bounding texture
     * (reverse-Z / bounds mask). Never called during clean benchmark windows.
     */
    static JsonObject depthReadback() {
        JsonObject out = new JsonObject();
        // SAFETY: repeated native driver crashes (EXCEPTION_ACCESS_VIOLATION in
        // igxe2hpgicd64.dll+0x60058) occurred on driver 32.0.101.8991 when reading
        // hidden-window back buffers / depth textures with glReadPixels / glGetTexImage.
        // This diagnostic path is disabled; visual validation uses the main render
        // target color capture (Blaze3D CommandEncoder) and Voxy metadata/debug lines.
        out.addProperty("available", false);
        out.addProperty("reason", "disabled for driver safety: glGetTexImage on Voxy depth target and back-buffer glReadPixels crashed igxe2hpgicd64.dll+0x60058 on driver 32.0.101.8991 during headless validation");
        return out;
    }

    @SuppressWarnings("unused")
    private static JsonObject depthReadbackUnsafeDisabled() {
        JsonObject out = new JsonObject();
        try {
            Class<?> holderClass = ReflectUtil.cls(HOLDER);
            Object holder = holderClass.getMethod("getNullableHolder").invoke(null);
            Object rs = holder == null ? null : ReflectUtil.call(holder, "voxy$getRenderSystem", new Class<?>[0]);
            if (rs == null) {
                out.addProperty("available", false);
                out.addProperty("reason", "Voxy render system not present");
                return out;
            }
            Object viewport = ReflectUtil.call(rs, "getViewport", new Class<?>[0]);
            if (viewport == null) {
                out.addProperty("available", false);
                out.addProperty("reason", "Voxy viewport not present");
                return out;
            }
            Object db = ReflectUtil.field(viewport, "depthBoundingBuffer");
            if (db == null) {
                out.addProperty("available", false);
                out.addProperty("reason", "Voxy depthBoundingBuffer not present");
                return out;
            }
            Object tex = ReflectUtil.call(db, "getDepthTex", new Class<?>[0]);
            if (tex == null) {
                out.addProperty("available", false);
                out.addProperty("reason", "Voxy depth texture not present");
                return out;
            }
            Object idObj = ReflectUtil.field(tex, "id");
            int width = ((Number) ReflectUtil.call(tex, "getWidth", new Class<?>[0])).intValue();
            int height = ((Number) ReflectUtil.call(tex, "getHeight", new Class<?>[0])).intValue();
            int format = ((Number) ReflectUtil.call(tex, "getFormat", new Class<?>[0])).intValue();
            int texId = idObj instanceof Number n ? n.intValue() : 0;
            if (texId <= 0 || width <= 0 || height <= 0 || (long) width * height > 64L * 1024 * 1024) {
                out.addProperty("available", false);
                out.addProperty("reason", "depth texture metadata invalid for readback");
                return out;
            }
            final int prevActiveTexture = org.lwjgl.opengl.GL13C.glGetInteger(org.lwjgl.opengl.GL13C.GL_ACTIVE_TEXTURE);
            final int prevTexture = org.lwjgl.opengl.GL11C.glGetInteger(org.lwjgl.opengl.GL11C.GL_TEXTURE_BINDING_2D);
            final int prevPackAlignment = org.lwjgl.opengl.GL11C.glGetInteger(0x0D05);
            java.nio.FloatBuffer buf = org.lwjgl.BufferUtils.createFloatBuffer(width * height);
            try {
                org.lwjgl.opengl.GL13C.glActiveTexture(org.lwjgl.opengl.GL13C.GL_TEXTURE0);
                org.lwjgl.opengl.GL11C.glBindTexture(org.lwjgl.opengl.GL11C.GL_TEXTURE_2D, texId);
                org.lwjgl.opengl.GL11C.glPixelStorei(0x0D05, 4);
                org.lwjgl.opengl.GL11C.glGetTexImage(org.lwjgl.opengl.GL11C.GL_TEXTURE_2D, 0, org.lwjgl.opengl.GL11C.GL_DEPTH_COMPONENT, org.lwjgl.opengl.GL11C.GL_FLOAT, buf);
            } finally {
                org.lwjgl.opengl.GL11C.glPixelStorei(0x0D05, prevPackAlignment);
                org.lwjgl.opengl.GL11C.glBindTexture(org.lwjgl.opengl.GL11C.GL_TEXTURE_2D, prevTexture);
                org.lwjgl.opengl.GL13C.glActiveTexture(prevActiveTexture);
            }
            long zeros = 0, ones = 0, middle = 0, other = 0;
            double sum = 0;
            float min = Float.POSITIVE_INFINITY, max = Float.NEGATIVE_INFINITY;
            final int gridW = 8, gridH = 8;
            long[] gridNonZero = new long[gridW * gridH];
            long[] gridTotal = new long[gridW * gridH];
            for (int y = 0; y < height; y++) {
                int gy = Math.min(gridH - 1, (int) ((long) y * gridH / height));
                for (int x = 0; x < width; x++) {
                    float v = buf.get(y * width + x);
                    if (!Float.isFinite(v)) { other++; continue; }
                    min = Math.min(min, v);
                    max = Math.max(max, v);
                    sum += v;
                    if (v == 0.0f) zeros++;
                    else if (v == 1.0f) ones++;
                    else if (v > 0.0f && v < 1.0f) middle++;
                    else other++;
                    int gx = Math.min(gridW - 1, (int) ((long) x * gridW / width));
                    gridTotal[gy * gridW + gx]++;
                    if (v != 0.0f) gridNonZero[gy * gridW + gx]++;
                }
            }
            long total = (long) width * height;
            out.addProperty("available", true);
            out.addProperty("texture_id", texId);
            out.addProperty("width", width);
            out.addProperty("height", height);
            out.addProperty("format", format);
            out.addProperty("samples", total);
            out.addProperty("zeros", zeros);
            out.addProperty("ones", ones);
            out.addProperty("middle", middle);
            out.addProperty("other", other);
            out.addProperty("all_zero", zeros == total);
            out.addProperty("all_one", ones == total);
            out.addProperty("zero_fraction", (double) zeros / total);
            out.addProperty("one_fraction", (double) ones / total);
            out.addProperty("middle_fraction", (double) middle / total);
            out.addProperty("min", min);
            out.addProperty("max", max);
            out.addProperty("mean", sum / total);
            JsonArray grid = new JsonArray();
            for (int gy = 0; gy < gridH; gy++) {
                JsonArray row = new JsonArray();
                for (int gx = 0; gx < gridW; gx++) {
                    long t = gridTotal[gy * gridW + gx];
                    row.add(t > 0 ? (double) gridNonZero[gy * gridW + gx] / t : 0.0);
                }
                grid.add(row);
            }
            out.add("nonzero_fraction_grid_8x8_row0_top", grid);
            out.addProperty("method", "debug-only synchronous glGetTexImage readback of Voxy depthBoundingBuffer; not included in clean benchmark runs");
            Object props = ReflectUtil.callStatic(RENDER_PROPS, "getRenderProperties", new Class<?>[0]);
            if (props != null) out.addProperty("render_properties", props.toString());
            return out;
        } catch (Throwable t) {
            out.addProperty("available", false);
            out.addProperty("reason", t.getClass().getSimpleName() + ": " + t.getMessage());
            return out;
        }
    }

    static boolean setLodDistance(int sections) {
        try {
            Class<?> holderClass = ReflectUtil.cls(HOLDER);
            Object holder = holderClass.getMethod("getNullableHolder").invoke(null);
            if (holder == null) return false;
            Object rs = ReflectUtil.call(holder, "voxy$getRenderSystem", new Class<?>[0]);
            if (rs == null) return false;
            Object tracker = ReflectUtil.field(rs, "renderDistanceTracker");
            if (tracker == null) return false;
            ReflectUtil.call(tracker, "setRenderDistance", new Class<?>[]{int.class}, Math.max(1, Math.min(128, sections)));
            return true;
        } catch (Throwable t) {
            DiagnosticsRuntime.get().errors().add("voxy/setLodDistance", t.toString());
            return false;
        }
    }

    private static void addUnavailable(JsonObject o) {
        JsonObject u = new JsonObject();
        u.add("visible_sections", unavailable("not exposed via stable Voxy 0.2.19 API; requires narrow Mixin instrumentation"));
        u.add("culled_sections", unavailable("not exposed via stable Voxy 0.2.19 API; requires narrow Mixin instrumentation"));
        u.add("indirect_commands_active", unavailable("GPU-generated command count readback is avoided in live metrics; GPU readback only in debug pass"));
        u.add("terrain_generation_queues", unavailable("not exposed via public Voxy API; debug lines may contain partial queue information"));
        u.add("geometry_upload_queues", unavailable("not exposed via public Voxy API; debug lines may contain partial queue information"));
        u.add("lod_render_time_ms", unavailable("Voxy does not expose a stable per-pass GPU timing API; use frame GPU timer queries or native microbenchmarks"));
        u.add("gpu_synchronization_ms", unavailable("not exposed via public Voxy API"));
        o.add("unavailable", u);
    }

    private static JsonObject unavailable(String reason) {
        JsonObject x = new JsonObject();
        x.add("value", JsonNull.INSTANCE);
        x.addProperty("reason", reason);
        return x;
    }

    private static void putBool(JsonObject o, String name, Object target, String field) {
        try {
            Object v = ReflectUtil.field(target, field);
            if (v instanceof Boolean b) o.addProperty(name, b);
        } catch (Throwable ignored) {}
    }

    private static void putNumber(JsonObject o, String name, Object target, String field) {
        try {
            Object v = ReflectUtil.field(target, field);
            if (v instanceof Number n) o.addProperty(name, n);
        } catch (Throwable ignored) {}
    }

    private static void putLong(JsonObject o, String name, Object target, String field) {
        try {
            Object v = ReflectUtil.field(target, field);
            if (v instanceof Number n) o.addProperty(name, n.longValue());
        } catch (Throwable ignored) {}
    }

    private static void putString(JsonObject o, String name, Object target, String field) {
        try {
            Object v = ReflectUtil.field(target, field);
            if (v != null) o.addProperty(name, String.valueOf(v));
        } catch (Throwable ignored) {}
    }

    private static void putInt(JsonObject o, String name, Object target, String field) {
        try {
            Object v = ReflectUtil.field(target, field);
            if (v instanceof Number n) o.addProperty(name, n.intValue());
        } catch (Throwable ignored) {}
    }

    private static void putInt(JsonObject o, String name, Object target, String method, Class<?>[] types, Object... args) {
        try {
            Object v = ReflectUtil.call(target, method, types, args);
            if (v instanceof Number n) o.addProperty(name, n.intValue());
        } catch (Throwable ignored) {}
    }

    private static void putLong(JsonObject o, String name, Object target, String method, Class<?>[] types, Object... args) {
        try {
            Object v = ReflectUtil.call(target, method, types, args);
            if (v instanceof Number n) o.addProperty(name, n.longValue());
        } catch (Throwable ignored) {}
    }

    private static void putBool(JsonObject o, String name, Object target, String method, Class<?>[] types, Object... args) {
        try {
            Object v = ReflectUtil.call(target, method, types, args);
            if (v instanceof Boolean b) o.addProperty(name, b);
        } catch (Throwable ignored) {}
    }

    private static void putLong(JsonObject o, String name, Object unused, String className, String staticMethod) {
        try {
            Object v = ReflectUtil.callStatic(className, staticMethod, new Class<?>[0]);
            if (v instanceof Number n) o.addProperty(name, n.longValue());
        } catch (Throwable ignored) {}
    }
}
