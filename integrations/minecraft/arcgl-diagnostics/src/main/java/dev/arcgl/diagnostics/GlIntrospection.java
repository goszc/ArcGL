package dev.arcgl.diagnostics;

import com.google.gson.JsonArray;
import com.google.gson.JsonObject;
import com.mojang.blaze3d.systems.DeviceInfo;
import com.mojang.blaze3d.systems.GpuDevice;
import com.mojang.blaze3d.systems.RenderSystem;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import org.lwjgl.opengl.GL;
import org.lwjgl.opengl.GL11C;
import org.lwjgl.opengl.GL30C;

/** Direct OpenGL/Device queries from the active context; run on the client/render thread. */
final class GlIntrospection {
    private static final Set<String> seenDebugMessages = new HashSet<>();
    private static final List<String> lastDeviceDebug = new ArrayList<>();

    private GlIntrospection() {}

    static JsonObject hardware(MinecraftFacade unused) {
        return hardware();
    }

    static JsonObject hardware() {
        JsonObject o = new JsonObject();
        try {
            var caps = GL.getCapabilities();
            String vendor = safeString(GL11C.glGetString(GL11C.GL_VENDOR));
            String renderer = safeString(GL11C.glGetString(GL11C.GL_RENDERER));
            String version = safeString(GL11C.glGetString(GL11C.GL_VERSION));
            String slVersion = safeString(GL11C.glGetString(0x8B8C));
            o.addProperty("gl_vendor", vendor);
            o.addProperty("gl_renderer", renderer);
            o.addProperty("gl_version", version);
            o.addProperty("glsl_version", slVersion);

            List<String> extensions = new ArrayList<>();
            int count = 0;
            if (caps.OpenGL30) {
                try {
                    count = GL11C.glGetInteger(GL30C.GL_NUM_EXTENSIONS);
                    if (count > 0 && count < 10000) {
                        for (int i = 0; i < count; i++) extensions.add(safeString(GL30C.glGetStringi(GL30C.GL_EXTENSIONS, i)));
                    }
                } catch (Throwable t) {
                    o.addProperty("extensions_error", t.toString());
                }
            } else {
                String ext = safeString(GL11C.glGetString(GL11C.GL_EXTENSIONS));
                if (ext != null) {
                    for (String e : ext.split("\\s+")) if (!e.isBlank()) extensions.add(e);
                }
            }
            o.addProperty("extension_count", extensions.size());
            JsonArray extArr = new JsonArray();
            for (String e : extensions) extArr.add(e);
            o.add("extensions", extArr);
            boolean khrDebug = extensions.contains("GL_KHR_debug");
            o.addProperty("khr_debug_extension", khrDebug);
            o.addProperty("has_opengl_30_capabilities", caps.OpenGL30);
            o.addProperty("has_opengl_33_capabilities", caps.OpenGL33);
            o.addProperty("has_opengl_43_capabilities", caps.OpenGL43);
            o.addProperty("khr_debug_callback_policy", "existing application callback preserved; device debug messages are polled and captured without replacing it");
        } catch (Throwable t) {
            o.addProperty("gl_query_error", t.getClass().getSimpleName() + ": " + t.getMessage());
        }

        try {
            GpuDevice device = RenderSystem.tryGetDevice();
            if (device != null) {
                DeviceInfo info = device.getDeviceInfo();
                JsonObject dev = new JsonObject();
                dev.addProperty("name", info.name());
                dev.addProperty("vendor_name", info.vendorName());
                dev.addProperty("driver_info", info.driverInfo());
                dev.addProperty("backend_name", info.backendName());
                dev.addProperty("type", String.valueOf(info.type()));
                dev.addProperty("z_zero_to_one", info.isZZeroToOne());
                dev.addProperty("timestamp_period", info.timestampPeriod());
                JsonArray ext = new JsonArray();
                if (info.underlyingExtensions() != null) {
                    for (String s : info.underlyingExtensions()) ext.add(s);
                }
                dev.add("underlying_extensions", ext);
                o.add("device_info", dev);
                o.addProperty("backend_description", RenderSystem.getBackendDescription());
            }
        } catch (Throwable t) {
            o.addProperty("device_info_error", t.getClass().getSimpleName() + ": " + t.getMessage());
        }

        JsonObject javaEnv = new JsonObject();
        javaEnv.addProperty("java_version", System.getProperty("java.version"));
        javaEnv.addProperty("java_vendor", System.getProperty("java.vendor"));
        javaEnv.addProperty("os_name", System.getProperty("os.name"));
        javaEnv.addProperty("os_version", System.getProperty("os.version"));
        javaEnv.addProperty("os_arch", System.getProperty("os.arch"));
        javaEnv.addProperty("available_processors", Runtime.getRuntime().availableProcessors());
        o.add("runtime", javaEnv);
        return o;
    }

    static List<String> pollDeviceDebugMessages() {
        List<String> fresh = new ArrayList<>();
        try {
            GpuDevice device = RenderSystem.tryGetDevice();
            if (device == null) return fresh;
            List<String> messages = device.getLastDebugMessages();
            if (messages == null) return fresh;
            for (String m : messages) {
                if (m == null || m.isBlank()) continue;
                if (m.length() > 1000) m = m.substring(0, 1000);
                if (seenDebugMessages.add(m)) fresh.add(m);
            }
            while (seenDebugMessages.size() > 512) {
                String first = seenDebugMessages.iterator().next();
                seenDebugMessages.remove(first);
            }
            lastDeviceDebug.clear();
            lastDeviceDebug.addAll(fresh);
        } catch (Throwable ignored) {
            // Optional polling path; failures must not disturb the game.
        }
        return fresh;
    }

    private static String safeString(String value) {
        if (value == null) return null;
        int nul = value.indexOf('\0');
        return nul >= 0 ? value.substring(0, nul) : value;
    }

    /** Marker type so overloads stay readable; not instantiated. */
    static final class MinecraftFacade {
        private MinecraftFacade() {}
    }
}
