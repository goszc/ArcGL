package dev.arcgl.diagnostics;

import net.fabricmc.api.ClientModInitializer;
import net.fabricmc.fabric.api.client.event.lifecycle.v1.ClientLifecycleEvents;
import net.fabricmc.fabric.api.client.event.lifecycle.v1.ClientTickEvents;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

/** Client entry point for ArcGL Diagnostics (Minecraft 26.2 / Fabric). */
public final class ArcGlDiagnostics implements ClientModInitializer {
    public static final String MOD_ID = "arcgl-diagnostics";
    public static final Logger LOGGER = LoggerFactory.getLogger(MOD_ID);
    private static volatile DiagnosticsRuntime runtime;

    public static DiagnosticsRuntime get() {
        DiagnosticsRuntime r = runtime;
        if (r == null) throw new IllegalStateException("ArcGL Diagnostics runtime not initialized");
        return r;
    }

    public static boolean headlessRequested() {
        return Boolean.parseBoolean(System.getProperty("arcgl.headless", "false"));
    }

    public static int headlessWidth() {
        return clampDimension(System.getProperty("arcgl.headless.width", "1280"));
    }

    public static int headlessHeight() {
        return clampDimension(System.getProperty("arcgl.headless.height", "720"));
    }

    private static int clampDimension(String raw) {
        try {
            int v = Integer.parseInt(raw);
            return Math.max(320, Math.min(7680, v));
        } catch (Throwable t) {
            return 1280;
        }
    }

    @Override
    public void onInitializeClient() {
        LOGGER.info("ArcGL Diagnostics initializing for Minecraft 26.2 (headless={}, hiddenWindowSize={}x{})",
                headlessRequested(), headlessWidth(), headlessHeight());
        DiagnosticsRuntime r = new DiagnosticsRuntime();
        runtime = r;
        r.start();
        ClientTickEvents.END_CLIENT_TICK.register(client -> {
            try {
                r.onClientTick(client);
            } catch (Throwable t) {
                LOGGER.debug("diagnostics tick handler: {}", t.toString());
            }
        });
        ClientLifecycleEvents.CLIENT_STOPPING.register(client -> r.stop());
    }
}
