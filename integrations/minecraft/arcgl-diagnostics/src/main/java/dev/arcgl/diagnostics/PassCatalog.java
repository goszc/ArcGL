package dev.arcgl.diagnostics;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * Static catalog of frame-correlated pass profiling: Voxy 0.2.19-beta pass
 * boundaries verified against the installed JAR bytecode, the narrow Mixin
 * hooks used to bracket them, and explicit surfaces that are NOT instrumented.
 *
 * <p>This class is deliberately free of Minecraft, LWJGL, Gson and Fabric
 * imports because it is also read by the Mixin config plugin during early
 * class loading.</p>
 */
public final class PassCatalog {
    public static final String TARGET_VOXY_VERSION = "0.2.19-beta";
    public static final String CATALOG_VERSION = "arcgl.pass.catalog.v2";
    /** Internal JVM property used to communicate Mixin gate/application state to runtime diagnostics. */
    public static final String GATE_PROPERTY = "arcgl.passes.mixin_gate";
    public static final String GATE_APPLIED_PREFIX = "arcgl.passes.gate.";

    public static final int PASS_VIEWPORT_SETUP = 1;
    public static final int PASS_RENDER_SYSTEM = 2;
    public static final int PASS_BOUNDS_RENDER = 3;
    public static final int PASS_DEPTH_CLEAR = 4;
    public static final int PASS_PIPELINE = 5;
    public static final int PASS_DEPTH_STENCIL_SETUP = 6;
    public static final int PASS_OPAQUE_TERRAIN = 7;
    public static final int PASS_HIZ_BUILD = 8;
    public static final int PASS_NODE_UPDATE = 9;
    public static final int PASS_NODE_CLEANER = 10;
    public static final int PASS_TRAVERSAL_CULLING = 11;
    public static final int PASS_BUILD_DRAW_CALLS = 12;
    public static final int PASS_TEMPORAL = 13;
    public static final int PASS_POST_SSAO = 14;
    public static final int PASS_POST_IRIS_DEPTH = 15;
    public static final int PASS_TRANSLUCENT_TERRAIN = 16;
    public static final int PASS_FINISH_BLIT = 17;
    public static final int PASS_PREP = 18;
    public static final int PASS_RASTER_CULL = 19;
    public static final int PASS_COMMAND_GEN = 20;
    public static final int PASS_PREFIX_SUM = 21;
    public static final int PASS_TRANSLUCENT_GEN = 22;
    public static final int PASS_TERRAIN_BARRIER = 23;
    public static final int PASS_TERRAIN_MDIC = 24;
    public static final int MAX_PASS_ID = 24;

    public static final class PassDef {
        public final int id;
        public final String name;
        public final String parentHint;
        public final String category;
        public final String lane;
        public final String description;
        public final String hook;

        PassDef(int id, String name, String parentHint, String category, String lane, String description, String hook) {
            this.id = id;
            this.name = name;
            this.parentHint = parentHint;
            this.category = category;
            this.lane = lane;
            this.description = description;
            this.hook = hook;
        }
    }

    public static final class MethodReq {
        public final String name;
        public final String descriptor;

        MethodReq(String name, String descriptor) {
            this.name = name;
            this.descriptor = descriptor;
        }
    }

    public static final class HookGroup {
        public final String mixinSimpleName;
        public final String targetClass;
        public final MethodReq[] methods;
        public final int[] passIds;

        HookGroup(String mixinSimpleName, String targetClass, MethodReq[] methods, int[] passIds) {
            this.mixinSimpleName = mixinSimpleName;
            this.targetClass = targetClass;
            this.methods = methods;
            this.passIds = passIds;
        }
    }

    public static final class Gap {
        public final String surface;
        public final String status;
        public final String reason;

        Gap(String surface, String status, String reason) {
            this.surface = surface;
            this.status = status;
            this.reason = reason;
        }
    }

    private static final String VOXY_RENDER_SYSTEM = "me.cortex.voxy.client.core.VoxyRenderSystem";
    private static final String BOUND_RENDERER = "me.cortex.voxy.client.core.rendering.bounding.BoundRenderer";
    private static final String DEPTH_FRAMEBUFFER = "me.cortex.voxy.client.core.rendering.util.DepthFramebuffer";
    private static final String ABSTRACT_PIPELINE = "me.cortex.voxy.client.core.AbstractRenderPipeline";
    private static final String MDIC_SECTION_RENDERER = "me.cortex.voxy.client.core.rendering.section.backend.mdic.MDICSectionRenderer";
    private static final String HIZ_BUFFER = "me.cortex.voxy.client.core.rendering.util.HiZBuffer";
    private static final String ASYNC_NODE_MANAGER = "me.cortex.voxy.client.core.rendering.hierachical.AsyncNodeManager";
    private static final String NODE_CLEANER = "me.cortex.voxy.client.core.rendering.hierachical.NodeCleaner";
    private static final String TRAVERSER = "me.cortex.voxy.client.core.rendering.hierachical.HierarchicalOcclusionTraverser";
    private static final String NORMAL_PIPELINE = "me.cortex.voxy.client.core.NormalRenderPipeline";
    private static final String IRIS_PIPELINE = "me.cortex.voxy.client.core.IrisVoxyRenderPipeline";

    private static final String DESC_SETUP_VIEWPORT =
            "(Lorg/joml/Matrix4fc;Lorg/joml/Matrix4fc;Lnet/caffeinemc/mods/sodium/client/util/FogParameters;IIDDD)Lme/cortex/voxy/client/core/rendering/Viewport;";
    private static final String DESC_RENDER_OPAQUE_SYSTEM = "(Lme/cortex/voxy/client/core/rendering/Viewport;II)V";
    private static final String DESC_BOUND_RENDER =
            "(Lme/cortex/voxy/client/core/rendering/Viewport;Lme/cortex/voxy/client/core/rendering/bounding/IBoundStore;)V";
    private static final String DESC_CLEAR = "(F)V";
    private static final String DESC_RUN_PIPELINE = "(Lme/cortex/voxy/client/core/rendering/Viewport;IIII)V";
    private static final String DESC_INIT_DEPTH_STENCIL = "(IIIIII)V";
    private static final String DESC_MDIC_VIEWPORT_METHOD =
            "(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;)V";
    private static final String DESC_BUILD_MIP_CHAIN = "(III)V";
    private static final String DESC_NODE_TICK =
            "(Lme/cortex/voxy/client/core/gl/GlBuffer;Lme/cortex/voxy/client/core/rendering/hierachical/NodeCleaner;)V";
    private static final String DESC_NODE_CLEANER_TICK = "(Lme/cortex/voxy/client/core/gl/GlBuffer;)V";
    private static final String DESC_DO_TRAVERSAL = "(Lme/cortex/voxy/client/core/rendering/Viewport;)V";
    private static final String DESC_POST_OPAQUE = "(Lme/cortex/voxy/client/core/rendering/Viewport;I)V";
    private static final String DESC_FINISH = "(Lme/cortex/voxy/client/core/rendering/Viewport;IIII)V";

    public static final PassDef[] DEFS = {
            new PassDef(PASS_VIEWPORT_SETUP, "voxy.viewport_setup", null, "setup", "both",
                    "VoxyRenderSystem.setupViewport: projection/model-view/camera/frustum update and depth-bounds resize/clear-on-resize; sibling immediately before render_system in the Sodium CUTOUT hook (or applied earlier from Iris captured viewport parameters).",
                    "VoxyRenderSystem.setupViewport"),
            new PassDef(PASS_RENDER_SYSTEM, "voxy.render_system", null, "voxy", "both",
                    "VoxyRenderSystem.renderOpaque inclusive: pre-setup, bounds/depth setup, AbstractRenderPipeline.runPipeline and post-work/state restore inside Minecraft chunk CUTOUT rendering.",
                    "VoxyRenderSystem.renderOpaque"),
            new PassDef(PASS_BOUNDS_RENDER, "voxy.bounds_render", "voxy.render_system", "setup", "both",
                    "BoundRenderer.render: streamed bounds rasterization into the depth-bounding target (used when the Voxy streamed bound store path is active).",
                    "BoundRenderer.render"),
            new PassDef(PASS_DEPTH_CLEAR, "voxy.depth_clear", "voxy.bounds_render|voxy.render_system|voxy.viewport_setup", "setup", "both",
                    "DepthFramebuffer.clear(float): named depth clear of the bounds or pipeline depth target (the #656 DSA clear path); parent is observed dynamically (bounds_render, render_system, or viewport_setup on resize).",
                    "DepthFramebuffer.clear"),
            new PassDef(PASS_PIPELINE, "voxy.pipeline", "voxy.render_system", "pipeline", "both",
                    "AbstractRenderPipeline.runPipeline inclusive: render-target setup, opaque terrain, inner primary work, draw-call build, temporal, post process, translucent terrain and finish/composite.",
                    "AbstractRenderPipeline.runPipeline"),
            new PassDef(PASS_DEPTH_STENCIL_SETUP, "voxy.depth_stencil_setup", "voxy.pipeline", "pipeline", "both",
                    "AbstractRenderPipeline.initDepthStencil: depth/stencil target clear and setup blit for the active pipeline (Normal or Iris).",
                    "AbstractRenderPipeline.initDepthStencil"),
            new PassDef(PASS_OPAQUE_TERRAIN, "voxy.opaque_terrain", "voxy.pipeline", "terrain", "both",
                    "MDICSectionRenderer.renderOpaque(MDICViewport): uniform upload, buffer binding and opaque indirect terrain draw.",
                    "MDICSectionRenderer.renderOpaque"),
            new PassDef(PASS_HIZ_BUILD, "voxy.hiz_build", "voxy.pipeline", "culling", "both",
                    "HiZBuffer.buildMipChain: hierarchical depth pyramid build used by occlusion traversal.",
                    "HiZBuffer.buildMipChain"),
            new PassDef(PASS_NODE_UPDATE, "voxy.node_update", "voxy.pipeline", "streaming", "both",
                    "AsyncNodeManager.tick: applies node/geometry update results and uploads/copies on the render thread (does not include Voxy worker-thread meshing).",
                    "AsyncNodeManager.tick"),
            new PassDef(PASS_NODE_CLEANER, "voxy.node_cleaner", "voxy.pipeline", "streaming", "both",
                    "NodeCleaner.tick: geometry/node cleanup dispatch on the render thread.",
                    "NodeCleaner.tick"),
            new PassDef(PASS_TRAVERSAL_CULLING, "voxy.traversal_culling", "voxy.pipeline", "culling", "both",
                    "HierarchicalOcclusionTraverser.doTraversal: command submission for hierarchical occlusion traversal/culling (may execute more than once per frame when Voxy reports remaining work).",
                    "HierarchicalOcclusionTraverser.doTraversal"),
            new PassDef(PASS_BUILD_DRAW_CALLS, "voxy.build_draw_calls", "voxy.pipeline", "compute", "both",
                    "MDICSectionRenderer.buildDrawCalls: prep compute + barriers, cull indirect draw, command generation and prefix sums producing indirect draw commands.",
                    "MDICSectionRenderer.buildDrawCalls"),
            new PassDef(PASS_TEMPORAL, "voxy.temporal", "voxy.pipeline", "post", "both",
                    "MDICSectionRenderer.renderTemporal: temporal terrain indirect draw.",
                    "MDICSectionRenderer.renderTemporal"),
            new PassDef(PASS_POST_SSAO, "voxy.post_ssao", "voxy.pipeline", "post", "normal",
                    "NormalRenderPipeline.postOpaquePreTranslucent: SSAO computation and SSAO framebuffer binding (Normal/no-Iris pipeline).",
                    "NormalRenderPipeline.postOpaquePreTranslucent"),
            new PassDef(PASS_POST_IRIS_DEPTH, "voxy.post_iris_depth", "voxy.pipeline", "post", "iris",
                    "IrisVoxyRenderPipeline.postOpaquePreTranslucent: depth resolve/binding between opaque and translucent work (Iris shaders pipeline).",
                    "IrisVoxyRenderPipeline.postOpaquePreTranslucent"),
            new PassDef(PASS_TRANSLUCENT_TERRAIN, "voxy.translucent_terrain", "voxy.pipeline", "terrain", "both",
                    "MDICSectionRenderer.renderTranslucent(MDICViewport): translucent terrain indirect draw (not called by runPipeline when the Iris pipeline defers translucency; see gaps).",
                    "MDICSectionRenderer.renderTranslucent"),
            new PassDef(PASS_FINISH_BLIT, "voxy.finish_blit", "voxy.pipeline", "post", "both",
                    "NormalRenderPipeline.finish or IrisVoxyRenderPipeline.finish: final composite/blit into Minecraft's target.",
                    "NormalRenderPipeline.finish / IrisVoxyRenderPipeline.finish"),
            new PassDef(PASS_PREP, "voxy.prep", "voxy.build_draw_calls", "submission", "both",
                    "Sampled invocation including marker overhead", "glDispatchCompute(III)V"),
            new PassDef(PASS_RASTER_CULL, "voxy.raster_cull", "voxy.build_draw_calls", "submission", "both",
                    "Sampled invocation including marker overhead", "glDrawElementsIndirect(IIJ)V"),
            new PassDef(PASS_COMMAND_GEN, "voxy.command_gen", "voxy.build_draw_calls", "submission", "both",
                    "Sampled invocation including marker overhead", "glDispatchComputeIndirect(J)V"),
            new PassDef(PASS_PREFIX_SUM, "voxy.prefix_sum", "voxy.build_draw_calls", "submission", "both",
                    "Sampled invocation including marker overhead", "glDispatchCompute(III)V"),
            new PassDef(PASS_TRANSLUCENT_GEN, "voxy.translucent_gen", "voxy.build_draw_calls", "submission", "both",
                    "Sampled invocation including marker overhead", "glDispatchComputeIndirect(J)V"),
            new PassDef(PASS_TERRAIN_BARRIER, "voxy.terrain_barrier", "voxy.opaque_terrain|voxy.temporal", "submission", "both",
                    "Sampled invocation including marker overhead", "glMemoryBarrier(I)V"),
            new PassDef(PASS_TERRAIN_MDIC, "voxy.terrain_mdic", "voxy.opaque_terrain|voxy.temporal", "submission", "both",
                    "Sampled invocation including marker overhead", "glMultiDrawElementsIndirectCountARB(IIJJII)V"),
    };

    private static final Map<Integer, PassDef> BY_ID = new LinkedHashMap<>();
    private static final Map<String, Integer> ID_BY_NAME = new LinkedHashMap<>();

    static {
        for (PassDef d : DEFS) {
            BY_ID.put(d.id, d);
            ID_BY_NAME.put(d.name, d.id);
        }
    }

    public static final Map<String, HookGroup> MIXIN_TARGETS;

    static {
        Map<String, HookGroup> m = new LinkedHashMap<>();
        m.put("VoxyRenderSystemPassMixin", new HookGroup(
                "VoxyRenderSystemPassMixin", VOXY_RENDER_SYSTEM,
                new MethodReq[]{
                        new MethodReq("setupViewport", DESC_SETUP_VIEWPORT),
                        new MethodReq("renderOpaque", DESC_RENDER_OPAQUE_SYSTEM),
                },
                new int[]{PASS_VIEWPORT_SETUP, PASS_RENDER_SYSTEM}));
        m.put("BoundRendererPassMixin", new HookGroup(
                "BoundRendererPassMixin", BOUND_RENDERER,
                new MethodReq[]{new MethodReq("render", DESC_BOUND_RENDER)},
                new int[]{PASS_BOUNDS_RENDER}));
        m.put("DepthFramebufferPassMixin", new HookGroup(
                "DepthFramebufferPassMixin", DEPTH_FRAMEBUFFER,
                new MethodReq[]{new MethodReq("clear", DESC_CLEAR)},
                new int[]{PASS_DEPTH_CLEAR}));
        m.put("AbstractRenderPipelinePassMixin", new HookGroup(
                "AbstractRenderPipelinePassMixin", ABSTRACT_PIPELINE,
                new MethodReq[]{
                        new MethodReq("runPipeline", DESC_RUN_PIPELINE),
                        new MethodReq("initDepthStencil", DESC_INIT_DEPTH_STENCIL),
                },
                new int[]{PASS_PIPELINE, PASS_DEPTH_STENCIL_SETUP}));
        m.put("MDICSectionRendererPassMixin", new HookGroup(
                "MDICSectionRendererPassMixin", MDIC_SECTION_RENDERER,
                new MethodReq[]{
                        new MethodReq("renderOpaque", DESC_MDIC_VIEWPORT_METHOD),
                        new MethodReq("buildDrawCalls", DESC_MDIC_VIEWPORT_METHOD),
                        new MethodReq("renderTemporal", DESC_MDIC_VIEWPORT_METHOD),
                        new MethodReq("renderTranslucent", DESC_MDIC_VIEWPORT_METHOD),
                },
                new int[]{PASS_OPAQUE_TERRAIN, PASS_BUILD_DRAW_CALLS, PASS_TEMPORAL, PASS_TRANSLUCENT_TERRAIN}));
        m.put("MDICStageMixin", new HookGroup(
                "MDICStageMixin", MDIC_SECTION_RENDERER,
                new MethodReq[]{
                        new MethodReq("buildDrawCalls", DESC_MDIC_VIEWPORT_METHOD),
                        new MethodReq("renderTerrain", DESC_MDIC_VIEWPORT_METHOD.replace(")V", "JJI)V")),
                },
                new int[]{PASS_PREP, PASS_RASTER_CULL, PASS_COMMAND_GEN, PASS_PREFIX_SUM,
                          PASS_TRANSLUCENT_GEN, PASS_TERRAIN_BARRIER, PASS_TERRAIN_MDIC}));
        m.put("HiZBufferPassMixin", new HookGroup(
                "HiZBufferPassMixin", HIZ_BUFFER,
                new MethodReq[]{new MethodReq("buildMipChain", DESC_BUILD_MIP_CHAIN)},
                new int[]{PASS_HIZ_BUILD}));
        m.put("AsyncNodeManagerPassMixin", new HookGroup(
                "AsyncNodeManagerPassMixin", ASYNC_NODE_MANAGER,
                new MethodReq[]{new MethodReq("tick", DESC_NODE_TICK)},
                new int[]{PASS_NODE_UPDATE}));
        m.put("NodeCleanerPassMixin", new HookGroup(
                "NodeCleanerPassMixin", NODE_CLEANER,
                new MethodReq[]{new MethodReq("tick", DESC_NODE_CLEANER_TICK)},
                new int[]{PASS_NODE_CLEANER}));
        m.put("HierarchicalOcclusionTraverserPassMixin", new HookGroup(
                "HierarchicalOcclusionTraverserPassMixin", TRAVERSER,
                new MethodReq[]{new MethodReq("doTraversal", DESC_DO_TRAVERSAL)},
                new int[]{PASS_TRAVERSAL_CULLING}));
        m.put("NormalRenderPipelinePassMixin", new HookGroup(
                "NormalRenderPipelinePassMixin", NORMAL_PIPELINE,
                new MethodReq[]{
                        new MethodReq("postOpaquePreTranslucent", DESC_POST_OPAQUE),
                        new MethodReq("finish", DESC_FINISH),
                },
                new int[]{PASS_POST_SSAO, PASS_FINISH_BLIT}));
        m.put("IrisRenderPipelinePassMixin", new HookGroup(
                "IrisRenderPipelinePassMixin", IRIS_PIPELINE,
                new MethodReq[]{
                        new MethodReq("postOpaquePreTranslucent", DESC_POST_OPAQUE),
                        new MethodReq("finish", DESC_FINISH),
                },
                new int[]{PASS_POST_IRIS_DEPTH, PASS_FINISH_BLIT}));
        MIXIN_TARGETS = java.util.Collections.unmodifiableMap(m);
    }

    public static final Gap[] GAPS = {
            new Gap("voxy.gpu_statistics", "unavailable",
                    "Voxy RenderStatistics/GPUTiming (visible/culled/quad counters and Voxy's own GPU markers) require enabling Voxy's statistics zeroing and GPU download path (DownloadStream), which adds work and perturbs the measured passes; pass telemetry never enables them."),
            new Gap("voxy.indirect_draw_counts", "unavailable",
                    "Active GPU-generated indirect draw-count values (opaque/translucent/temporal) exist on the GPU; reading command/count buffers would require a GPU readback and is not done in live telemetry."),
            new Gap("voxy.worker_thread_geometry_ingest", "unavailable",
                    "Voxy terrain ingest, model baking and geometry meshing/upload generation run on Voxy service/worker threads without the render-thread GL context, so they cannot be bracketed by GL_TIMESTAMP markers on the render thread. pass-timing+counters reports CPU-side queue/task snapshots (render_gen_tasks, model_processing, node_manager_has_work, geometry usage) but not worker-thread CPU time."),
            new Gap("voxy.iris_deferred_translucency", "conditional_gap",
                    "When IrisVoxyRenderPipeline defers translucency (deferTranslucency=true), AbstractRenderPipeline.runPipeline skips MDICSectionRenderer.renderTranslucent; the translucent hook only brackets renderTranslucent, so an Iris deferred lane can show zero translucent samples. That is a coverage gap, not zero-cost translucency."),
            new Gap("voxy.outside_frame_hook", "conditional_gap",
                    "Markers raised while no sampled Minecraft.renderFrame capture is active (for example rendering triggered outside the frame hook or on a non-render thread) are ignored; such work is not represented by pass samples."),
            new Gap("voxy.one_off_compile_alloc", "conditional_gap",
                    "One-off shader compilation, framebuffer/texture resize and upload-stream allocation stalls are not separate pass definitions; they appear inside the enclosing inclusive pass interval (for example viewport_setup/depth_stencil_setup/opaque_terrain) or in the residual gaps."),
    };

    private PassCatalog() {}

    public static PassDef def(int passId) {
        return BY_ID.get(passId);
    }

    public static String name(int passId) {
        PassDef d = BY_ID.get(passId);
        return d == null ? null : d.name;
    }

    public static Integer idOf(String name) {
        return ID_BY_NAME.get(name);
    }

    public static List<HookGroup> groupsForPass(int passId) {
        List<HookGroup> out = new ArrayList<>();
        for (HookGroup g : MIXIN_TARGETS.values()) {
            for (int id : g.passIds) {
                if (id == passId) {
                    out.add(g);
                    break;
                }
            }
        }
        return out;
    }

    public static List<HookGroup> groupsForPassTarget(int passId, String targetClass) {
        List<HookGroup> out = new ArrayList<>();
        for (HookGroup g : groupsForPass(passId)) {
            if (g.targetClass.equals(targetClass)) out.add(g);
        }
        return out;
    }

    public static String gatePropertyFor(String mixinSimpleName) {
        return GATE_APPLIED_PREFIX + mixinSimpleName;
    }
}
