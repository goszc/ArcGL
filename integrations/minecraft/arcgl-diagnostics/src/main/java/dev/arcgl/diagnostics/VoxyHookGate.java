package dev.arcgl.diagnostics;

import com.google.gson.JsonArray;
import com.google.gson.JsonNull;
import com.google.gson.JsonObject;
import java.lang.reflect.Method;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.Map;
import net.fabricmc.loader.api.FabricLoader;
import net.fabricmc.loader.api.ModContainer;

/**
 * Runtime mirror of the Voxy Mixin config plugin gate: strict version check
 * (0.2.19-beta) and exact target method/descriptor verification. If Voxy is
 * absent, another version, or a target method is missing, hooks are reported
 * unavailable/version-gated-out instead of claiming coverage. The plugin uses
 * the same PassCatalog descriptors against class-file bytes before applying a
 * mixin, so a missing method fails closed (mixin not applied) rather than
 * crashing the client.
 */
final class VoxyHookGate {
    private static boolean versionComputed = false;
    private static String versionReason = null;

    private static final Map<String, GroupResult> groupCache = new LinkedHashMap<>();

    private VoxyHookGate() {}

    static final class GroupResult {
        final boolean ok;
        final String reason;

        GroupResult(boolean ok, String reason) {
            this.ok = ok;
            this.reason = reason;
        }
    }

    static final class HookInfo {
        final String status; // hooked | unavailable | version_gated_out
        final String reason;

        HookInfo(String status, String reason) {
            this.status = status;
            this.reason = reason;
        }
    }

    /** Returns null when installed Voxy is exactly 0.2.19-beta, else a safe reason. */
    static synchronized String supportedVersionReason() {
        if (versionComputed) return versionReason;
        versionComputed = true;
        try {
            FabricLoader loader = FabricLoader.getInstance();
            if (!loader.isModLoaded("voxy")) {
                versionReason = "Voxy mod not loaded";
                return versionReason;
            }
            var opt = loader.getModContainer("voxy");
            if (opt.isEmpty()) {
                versionReason = "Voxy mod metadata unavailable";
                return versionReason;
            }
            ModContainer mc = opt.get();
            String version = mc.getMetadata().getVersion().getFriendlyString();
            if (!PassCatalog.TARGET_VOXY_VERSION.equals(version)) {
                versionReason = "installed Voxy version " + version + " is not " + PassCatalog.TARGET_VOXY_VERSION
                        + "; pass hooks are version-gated off";
                return versionReason;
            }
            versionReason = null;
            return null;
        } catch (Throwable t) {
            versionReason = "Voxy version gate unavailable: " + t.getClass().getSimpleName();
            return versionReason;
        }
    }

    static synchronized HookInfo status(int passId) {
        String gate = supportedVersionReason();
        if (gate != null) return new HookInfo("version_gated_out", gate);
        var groups = PassCatalog.groupsForPass(passId);
        if (groups.isEmpty()) return new HookInfo("unavailable", "no hook registered");
        for (PassCatalog.HookGroup g : groups) {
            GroupResult r = verifyGroup(g);
            if (!r.ok) return new HookInfo("unavailable", r.reason);
        }
        return new HookInfo("hooked", null);
    }

    static synchronized GroupResult verifyGroup(PassCatalog.HookGroup g) {
        GroupResult cached = groupCache.get(g.mixinSimpleName);
        if (cached != null) return cached;
        GroupResult result;
        try {
            Class<?> target = Class.forName(g.targetClass, false, PassCatalog.class.getClassLoader());
            Map<String, Boolean> declared = new HashMap<>();
            for (Method m : target.getDeclaredMethods()) {
                declared.put(m.getName() + descriptor(m), Boolean.TRUE);
            }
            StringBuilder missing = new StringBuilder();
            for (PassCatalog.MethodReq req : g.methods) {
                if (!declared.containsKey(req.name + req.descriptor)) {
                    if (missing.length() > 0) missing.append(", ");
                    missing.append(req.name).append(req.descriptor);
                }
            }
            if (missing.length() > 0) {
                result = new GroupResult(false, "Voxy " + PassCatalog.TARGET_VOXY_VERSION + " missing target method(s) in "
                        + simpleName(g.targetClass) + ": " + missing);
            } else {
                String applied = System.getProperty(PassCatalog.gatePropertyFor(g.mixinSimpleName));
                if ("applied".equals(applied)) {
                    result = new GroupResult(true, null);
                } else {
                    String gate = System.getProperty(PassCatalog.GATE_PROPERTY);
                    result = new GroupResult(false, "Mixin hook " + g.mixinSimpleName + " not applied (gate="
                            + (gate == null ? "unset" : gate) + ", group=" + (applied == null ? "unset" : applied) + ")");
                }
            }
        } catch (Throwable t) {
            result = new GroupResult(false, "Voxy target " + simpleName(g.targetClass) + " unavailable: "
                    + t.getClass().getSimpleName());
        }
        // A "not applied" result can simply mean the Voxy target class has not been
        // loaded/transformed yet (world not opened). Do not cache it permanently;
        // recompute so hooks become visible once Voxy classes are transformed.
        if (result.ok || result.reason == null || !result.reason.startsWith("Mixin hook ")) {
            groupCache.put(g.mixinSimpleName, result);
        }
        return result;
    }

    private static String simpleName(String className) {
        int p = className.lastIndexOf('.');
        return p >= 0 ? className.substring(p + 1) : className;
    }

    /** JVM method descriptor from reflection types (matches class-file descriptors). */
    static String descriptor(Method m) {
        StringBuilder sb = new StringBuilder("(");
        for (Class<?> p : m.getParameterTypes()) appendType(sb, p);
        sb.append(')');
        appendType(sb, m.getReturnType());
        return sb.toString();
    }

    private static void appendType(StringBuilder sb, Class<?> c) {
        if (c == void.class) { sb.append('V'); return; }
        if (c == boolean.class) { sb.append('Z'); return; }
        if (c == byte.class) { sb.append('B'); return; }
        if (c == char.class) { sb.append('C'); return; }
        if (c == short.class) { sb.append('S'); return; }
        if (c == int.class) { sb.append('I'); return; }
        if (c == long.class) { sb.append('J'); return; }
        if (c == float.class) { sb.append('F'); return; }
        if (c == double.class) { sb.append('D'); return; }
        if (c.isArray()) { sb.append('['); appendType(sb, c.getComponentType()); return; }
        sb.append('L').append(c.getName().replace('.', '/')).append(';');
    }

    static JsonObject hooksJson() {
        JsonObject o = new JsonObject();
        for (PassCatalog.PassDef d : PassCatalog.DEFS) {
            JsonObject h = new JsonObject();
            HookInfo info = status(d.id);
            h.addProperty("status", info.status);
            if (info.reason != null) h.addProperty("reason", info.reason); else h.add("reason", JsonNull.INSTANCE);
            h.addProperty("hook", d.hook);
            h.addProperty("lane", d.lane);
            o.add(d.name, h);
        }
        return o;
    }

    static JsonObject gapsJson() {
        JsonObject o = new JsonObject();
        o.addProperty("catalog_version", PassCatalog.CATALOG_VERSION);
        o.addProperty("target_voxy_version", PassCatalog.TARGET_VOXY_VERSION);
        JsonArray gaps = new JsonArray();
        for (PassCatalog.Gap g : PassCatalog.GAPS) {
            JsonObject gj = new JsonObject();
            gj.addProperty("surface", g.surface);
            gj.addProperty("status", g.status);
            gj.addProperty("reason", g.reason);
            gaps.add(gj);
        }
        o.add("gaps", gaps);
        return o;
    }
}
