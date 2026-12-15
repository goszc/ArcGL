package dev.arcgl.diagnostics;

import java.lang.reflect.Field;
import java.lang.reflect.Method;

/**
 * CPU-side Voxy counter snapshots for pass-timing+counters mode. Uses cached
 * reflection against strict version-gated Voxy 0.2.19-beta members only.
 * Never performs GPU readbacks and never enables Voxy RenderStatistics or
 * GPUTiming. Missing/unavailable values stay UNKNOWN (-1 / null), never 0.
 */
final class VoxyCounters {
    private static final String HOLDER = "me.cortex.voxy.client.core.IVoxyRenderSystemHolder";
    private static final String VIEWPORT = "me.cortex.voxy.client.core.rendering.Viewport";

    private static boolean initTried = false;
    private static boolean initOk = false;
    private static String initReason = "not initialized";

    private static Method getNullable;
    private static Method getEngine;
    private static Method getViewport;
    private static Method getActiveSectionCount;
    private static Method getSectionCount;
    private static Method getMaxSectionCount;
    private static Method getTaskCount;
    private static Method hasWork;
    private static Method getUsedGeometryCapacity;
    private static Method getGeometryCapacity;
    private static Method getProcessingCount;
    private static Method areQueuesEmpty;
    private static Field renderGenField;
    private static Field nodeManagerField;
    private static Field modelServiceField;
    private static Field geometryDataField;
    private static Field viewportFrameIdField;
    private static Field viewportWidthField;
    private static Field viewportHeightField;

    private VoxyCounters() {}

    static synchronized String availabilityReason() {
        ensureInit();
        return initOk ? "ok" : initReason;
    }

    private static void ensureInit() {
        if (initTried) return;
        initTried = true;
        String gate = VoxyHookGate.supportedVersionReason();
        if (gate != null) {
            initOk = false;
            initReason = gate;
            return;
        }
        try {
            ClassLoader cl = VoxyCounters.class.getClassLoader();
            Class<?> holder = Class.forName(HOLDER, false, cl);
            Class<?> rs = Class.forName("me.cortex.voxy.client.core.VoxyRenderSystem", false, cl);
            Class<?> engine = Class.forName("me.cortex.voxy.common.world.WorldEngine", false, cl);
            Class<?> viewport = Class.forName(VIEWPORT, false, cl);
            Class<?> sectionRenderer = Class.forName(
                    "me.cortex.voxy.client.core.rendering.section.backend.mdic.MDICSectionRenderer", false, cl);
            Class<?> generation = Class.forName(
                    "me.cortex.voxy.client.core.rendering.building.RenderGenerationService", false, cl);
            Class<?> nodeManager = Class.forName(
                    "me.cortex.voxy.client.core.rendering.hierachical.AsyncNodeManager", false, cl);
            Class<?> modelService = Class.forName("me.cortex.voxy.client.core.model.ModelBakerySubsystem", false, cl);
            Class<?> geometry = Class.forName(
                    "me.cortex.voxy.client.core.rendering.section.geometry.BasicSectionGeometryData", false, cl);

            getNullable = method(holder, "getNullable");
            getEngine = method(rs, "getEngine");
            getViewport = method(rs, "getViewport");
            getActiveSectionCount = method(engine, "getActiveSectionCount");
            getSectionCount = method(geometry, "getSectionCount");
            getMaxSectionCount = method(geometry, "getMaxSectionCount");
            getTaskCount = method(generation, "getTaskCount");
            hasWork = method(nodeManager, "hasWork");
            getUsedGeometryCapacity = method(nodeManager, "getUsedGeometryCapacity");
            getGeometryCapacity = method(nodeManager, "getGeometryCapacity");
            getProcessingCount = method(modelService, "getProcessingCount");
            areQueuesEmpty = method(modelService, "areQueuesEmpty");

            renderGenField = field(rs, "renderGen");
            nodeManagerField = field(rs, "nodeManager");
            modelServiceField = field(rs, "modelService");
            geometryDataField = field(rs, "geometryData");
            viewportFrameIdField = field(viewport, "frameId");
            viewportWidthField = field(viewport, "width");
            viewportHeightField = field(viewport, "height");
            initOk = true;
            initReason = "ok";
        } catch (Throwable t) {
            initOk = false;
            initReason = "Voxy 0.2.19-beta counter members unavailable: " + t.getClass().getSimpleName();
        }
    }

    private static Method method(Class<?> c, String name) throws NoSuchMethodException {
        Method m = c.getDeclaredMethod(name);
        m.setAccessible(true);
        return m;
    }

    private static Field field(Class<?> c, String name) throws NoSuchFieldException {
        Class<?> cur = c;
        while (cur != null) {
            try {
                Field f = cur.getDeclaredField(name);
                f.setAccessible(true);
                return f;
            } catch (NoSuchFieldException ignored) {
                cur = cur.getSuperclass();
            }
        }
        throw new NoSuchFieldException(c.getName() + "." + name);
    }

    private static final Object MISSING = new Object();

    private static Object call(Method m, Object target) {
        if (m == null || target == null) return MISSING;
        try {
            return m.invoke(target);
        } catch (Throwable t) {
            return MISSING;
        }
    }

    private static Object fieldGet(Field f, Object target) {
        if (f == null || target == null) return MISSING;
        try {
            return f.get(target);
        } catch (Throwable t) {
            return MISSING;
        }
    }

    private static long asLong(Object v) {
        return v instanceof Number n ? n.longValue() : PassCountersBuffer.UNKNOWN;
    }

    private static int asBit(Object v) {
        return v instanceof Boolean b ? (b ? 1 : 0) : (int) PassCountersBuffer.UNKNOWN;
    }

    /** Fills a new row's counter fields for the current render-thread state. */
    static void fill(PassCountersBuffer.Row row) {
        ensureInit();
        row.available = false;
        row.unavailableReason = initOk ? null : initReason;
        row.voxyPresent = (int) PassCountersBuffer.UNKNOWN;
        row.activeSections = PassCountersBuffer.UNKNOWN;
        row.geometrySectionCount = PassCountersBuffer.UNKNOWN;
        row.geometryMaxSectionCount = PassCountersBuffer.UNKNOWN;
        row.geometryUsedBytes = PassCountersBuffer.UNKNOWN;
        row.geometryCapacityBytes = PassCountersBuffer.UNKNOWN;
        row.nodeManagerHasWork = (int) PassCountersBuffer.UNKNOWN;
        row.renderGenTasks = PassCountersBuffer.UNKNOWN;
        row.modelProcessing = PassCountersBuffer.UNKNOWN;
        row.modelQueuesEmpty = (int) PassCountersBuffer.UNKNOWN;
        row.viewportFrameId = PassCountersBuffer.UNKNOWN;
        row.viewportWidth = PassCountersBuffer.UNKNOWN;
        row.viewportHeight = PassCountersBuffer.UNKNOWN;
        if (!initOk) return;
        try {
            Object rs = getNullable.invoke(null);
            if (rs == null) {
                row.voxyPresent = 0;
                row.unavailableReason = "Voxy render system not present (no world / rendering disabled)";
                return;
            }
            row.available = true;
            row.voxyPresent = 1;
            Object engine = call(getEngine, rs);
            if (engine != MISSING) row.activeSections = asLong(call(getActiveSectionCount, engine));

            Object geometryData = fieldGet(geometryDataField, rs);
            if (geometryData != MISSING) {
                row.geometrySectionCount = asLong(call(getSectionCount, geometryData));
                row.geometryMaxSectionCount = asLong(call(getMaxSectionCount, geometryData));
            }
            Object nodeManager = fieldGet(nodeManagerField, rs);
            if (nodeManager != MISSING) {
                row.nodeManagerHasWork = asBit(call(hasWork, nodeManager));
                row.geometryUsedBytes = asLong(call(getUsedGeometryCapacity, nodeManager));
                row.geometryCapacityBytes = asLong(call(getGeometryCapacity, nodeManager));
            }
            Object generation = fieldGet(renderGenField, rs);
            if (generation != MISSING) row.renderGenTasks = asLong(call(getTaskCount, generation));
            Object modelService = fieldGet(modelServiceField, rs);
            if (modelService != MISSING) {
                row.modelProcessing = asLong(call(getProcessingCount, modelService));
                row.modelQueuesEmpty = asBit(call(areQueuesEmpty, modelService));
            }
            Object viewport = call(getViewport, rs);
            if (viewport != MISSING && viewport != null) {
                row.viewportFrameId = asLong(fieldGet(viewportFrameIdField, viewport));
                row.viewportWidth = asLong(fieldGet(viewportWidthField, viewport));
                row.viewportHeight = asLong(fieldGet(viewportHeightField, viewport));
            }
        } catch (Throwable t) {
            row.available = false;
            row.unavailableReason = "Voxy counter snapshot failed: " + t.getClass().getSimpleName();
        }
    }
}
