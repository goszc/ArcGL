package dev.arcgl.diagnostics.mixin;

import dev.arcgl.diagnostics.PassCatalog;
import java.io.IOException;
import java.io.InputStream;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ConcurrentHashMap;
import net.fabricmc.loader.api.FabricLoader;
import org.objectweb.asm.ClassReader;
import org.objectweb.asm.ClassVisitor;
import org.objectweb.asm.MethodVisitor;
import org.objectweb.asm.Opcodes;
import org.spongepowered.asm.mixin.extensibility.IMixinConfigPlugin;
import org.spongepowered.asm.mixin.extensibility.IMixinInfo;

/**
 * Version-gated, fail-closed Mixin config plugin for Voxy pass hooks.
 *
 * <p>Hooks are applied only when the installed Voxy mod is exactly
 * {@code 0.2.19-beta} AND every required target method descriptor is found in
 * the target class file bytes. If Voxy is absent, another version, or any
 * target method is renamed/changed, the affected mixin is not applied (no
 * crash) and runtime reporting (VoxyHookGate) marks the corresponding passes
 * unavailable/version-gated-out.</p>
 */
public final class VoxyPassMixinPlugin implements IMixinConfigPlugin {
    private boolean active = false;
    private String gateReason = "not initialized";
    private final Map<String, Boolean> verifiedGroups = new ConcurrentHashMap<>();

    @Override
    public void onLoad(String mixinPackage) {
        try {
            FabricLoader loader = FabricLoader.getInstance();
            if (!loader.isModLoaded("voxy")) {
                active = false;
                gateReason = "Voxy mod not loaded";
                System.setProperty(PassCatalog.GATE_PROPERTY, "off");
                return;
            }
            var container = loader.getModContainer("voxy").orElse(null);
            if (container == null) {
                active = false;
                gateReason = "Voxy mod metadata unavailable";
                System.setProperty(PassCatalog.GATE_PROPERTY, "off");
                return;
            }
            String version = container.getMetadata().getVersion().getFriendlyString();
            active = PassCatalog.TARGET_VOXY_VERSION.equals(version);
            gateReason = active ? "ok" : ("installed Voxy version " + version + " is not " + PassCatalog.TARGET_VOXY_VERSION);
            System.setProperty(PassCatalog.GATE_PROPERTY, active ? "active" : "off");
        } catch (Throwable t) {
            active = false;
            gateReason = "Voxy gate evaluation failed: " + t.getClass().getSimpleName();
            try { System.setProperty(PassCatalog.GATE_PROPERTY, "off"); } catch (Throwable ignored) {}
        }
    }

    @Override
    public boolean shouldApplyMixin(String targetClassName, String mixinClassName) {
        String simple = mixinClassName.substring(mixinClassName.lastIndexOf('.') + 1);
        if ("RasterTrialMixin".equals(simple)) {
            return active && Boolean.getBoolean("arcgl.headless")
                    && Boolean.getBoolean("arcgl.experimental.rasterElection")
                    && "me.cortex.voxy.client.core.gl.shader.ShaderLoader".equals(targetClassName);
        }
        boolean apply = false;
        if (active) {
            PassCatalog.HookGroup group = PassCatalog.MIXIN_TARGETS.get(simple);
            String normalizedTarget = targetClassName == null ? null : targetClassName.replace('/', '.');
            if (group != null && group.targetClass.equals(normalizedTarget)) {
                apply = verifiedGroups.computeIfAbsent(group.mixinSimpleName, k -> verifyTarget(group));
            }
        }
        try {
            String key = PassCatalog.gatePropertyFor(simple);
            if (!"applied".equals(System.getProperty(key))) {
                System.setProperty(key, apply ? "selected" : "skipped");
            }
        } catch (Throwable ignored) {
        }
        return apply;
    }

    private boolean verifyTarget(PassCatalog.HookGroup group) {
        try {
            String internal = group.targetClass.replace('.', '/') + ".class";
            byte[] bytes = readResource(internal);
            if (bytes == null) return false;
            Set<String> methods = new HashSet<>();
            new ClassReader(bytes).accept(new ClassVisitor(Opcodes.ASM9) {
                @Override
                public MethodVisitor visitMethod(int access, String name, String descriptor, String signature,
                                                 String[] exceptions) {
                    methods.add(name + descriptor);
                    return null;
                }
            }, ClassReader.SKIP_CODE | ClassReader.SKIP_DEBUG | ClassReader.SKIP_FRAMES);
            for (PassCatalog.MethodReq req : group.methods) {
                if (!methods.contains(req.name + req.descriptor)) return false;
            }
            return true;
        } catch (Throwable t) {
            return false;
        }
    }

    private static byte[] readResource(String internalName) {
        ClassLoader pluginCl = VoxyPassMixinPlugin.class.getClassLoader();
        ClassLoader ctx = Thread.currentThread().getContextClassLoader();
        ClassLoader[] loaders = {pluginCl, ctx, ClassLoader.getSystemClassLoader(), PassCatalog.class.getClassLoader()};
        for (ClassLoader cl : loaders) {
            if (cl == null) continue;
            try (InputStream in = open(cl, internalName)) {
                if (in != null) return in.readAllBytes();
            } catch (IOException ignored) {
            }
        }
        return null;
    }

    private static InputStream open(ClassLoader cl, String name) {
        return cl == null ? null : cl.getResourceAsStream(name);
    }

    @Override
    public java.util.List<String> getMixins() {
        return null;
    }

    @Override
    public void preApply(String targetClassName, org.objectweb.asm.tree.ClassNode targetClass,
                         String mixinClassName, IMixinInfo mixinInfo) {
    }

    @Override
    public void postApply(String targetClassName, org.objectweb.asm.tree.ClassNode targetClass,
                          String mixinClassName, IMixinInfo mixinInfo) {
        try {
            String simple = mixinClassName.substring(mixinClassName.lastIndexOf('.') + 1);
            System.setProperty(PassCatalog.gatePropertyFor(simple), "applied");
        } catch (Throwable ignored) {
        }
    }

    @Override
    public String getRefMapperConfig() {
        return null;
    }

    @Override
    public void acceptTargets(Set<String> myTargets, Set<String> otherTargets) {
    }

    /** For diagnostics only; not exposed via the HTTP API. */
    String gateReason() {
        return gateReason;
    }
}
