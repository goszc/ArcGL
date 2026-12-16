package dev.arcgl.diagnostics.mixin;

import dev.arcgl.diagnostics.PassCatalog;
import dev.arcgl.diagnostics.PassTelemetry;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(targets = "me.cortex.voxy.client.core.rendering.section.backend.mdic.MDICSectionRenderer")
public abstract class MDICStageMixin {
    @Inject(method = "buildDrawCalls(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;)V",
            at = @At(value = "INVOKE", target = "Lorg/lwjgl/opengl/GL43;glDispatchCompute(III)V",
                    ordinal = 0))
    private void arcgl$prepBegin(CallbackInfo ci) {
        PassTelemetry.enter(PassCatalog.PASS_PREP);
    }

    @Inject(method = "buildDrawCalls(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;)V",
            at = @At(value = "INVOKE", target = "Lorg/lwjgl/opengl/GL43;glDispatchCompute(III)V",
                    ordinal = 0, shift = At.Shift.AFTER))
    private void arcgl$prepEnd(CallbackInfo ci) {
        PassTelemetry.exit(PassCatalog.PASS_PREP);
    }

    @Inject(method = "buildDrawCalls(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;)V",
            at = @At(value = "INVOKE", target = "Lorg/lwjgl/opengl/GL43;glDrawElementsIndirect(IIJ)V",
                    ordinal = 0))
    private void arcgl$raster_cullBegin(CallbackInfo ci) {
        PassTelemetry.enter(PassCatalog.PASS_RASTER_CULL);
    }

    @Inject(method = "buildDrawCalls(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;)V",
            at = @At(value = "INVOKE", target = "Lorg/lwjgl/opengl/GL43;glDrawElementsIndirect(IIJ)V",
                    ordinal = 0, shift = At.Shift.AFTER))
    private void arcgl$raster_cullEnd(CallbackInfo ci) {
        PassTelemetry.exit(PassCatalog.PASS_RASTER_CULL);
    }

    @Inject(method = "buildDrawCalls(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;)V",
            at = @At(value = "INVOKE", target = "Lorg/lwjgl/opengl/GL43;glDispatchComputeIndirect(J)V",
                    ordinal = 0))
    private void arcgl$command_genBegin(CallbackInfo ci) {
        PassTelemetry.enter(PassCatalog.PASS_COMMAND_GEN);
    }

    @Inject(method = "buildDrawCalls(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;)V",
            at = @At(value = "INVOKE", target = "Lorg/lwjgl/opengl/GL43;glDispatchComputeIndirect(J)V",
                    ordinal = 0, shift = At.Shift.AFTER))
    private void arcgl$command_genEnd(CallbackInfo ci) {
        PassTelemetry.exit(PassCatalog.PASS_COMMAND_GEN);
    }

    @Inject(method = "buildDrawCalls(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;)V",
            at = @At(value = "INVOKE", target = "Lorg/lwjgl/opengl/GL43;glDispatchCompute(III)V",
                    ordinal = 1))
    private void arcgl$prefix_sumBegin(CallbackInfo ci) {
        PassTelemetry.enter(PassCatalog.PASS_PREFIX_SUM);
    }

    @Inject(method = "buildDrawCalls(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;)V",
            at = @At(value = "INVOKE", target = "Lorg/lwjgl/opengl/GL43;glDispatchCompute(III)V",
                    ordinal = 1, shift = At.Shift.AFTER))
    private void arcgl$prefix_sumEnd(CallbackInfo ci) {
        PassTelemetry.exit(PassCatalog.PASS_PREFIX_SUM);
    }

    @Inject(method = "buildDrawCalls(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;)V",
            at = @At(value = "INVOKE", target = "Lorg/lwjgl/opengl/GL43;glDispatchComputeIndirect(J)V",
                    ordinal = 1))
    private void arcgl$translucent_genBegin(CallbackInfo ci) {
        PassTelemetry.enter(PassCatalog.PASS_TRANSLUCENT_GEN);
    }

    @Inject(method = "buildDrawCalls(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;)V",
            at = @At(value = "INVOKE", target = "Lorg/lwjgl/opengl/GL43;glDispatchComputeIndirect(J)V",
                    ordinal = 1, shift = At.Shift.AFTER))
    private void arcgl$translucent_genEnd(CallbackInfo ci) {
        PassTelemetry.exit(PassCatalog.PASS_TRANSLUCENT_GEN);
    }

    @Inject(method = "renderTerrain(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;JJI)V",
            at = @At(value = "INVOKE", target = "Lorg/lwjgl/opengl/GL42;glMemoryBarrier(I)V",
                    ordinal = 0))
    private void arcgl$terrain_barrierBegin(CallbackInfo ci) {
        PassTelemetry.enter(PassCatalog.PASS_TERRAIN_BARRIER);
    }

    @Inject(method = "renderTerrain(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;JJI)V",
            at = @At(value = "INVOKE", target = "Lorg/lwjgl/opengl/GL42;glMemoryBarrier(I)V",
                    ordinal = 0, shift = At.Shift.AFTER))
    private void arcgl$terrain_barrierEnd(CallbackInfo ci) {
        PassTelemetry.exit(PassCatalog.PASS_TERRAIN_BARRIER);
    }

    @Inject(method = "renderTerrain(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;JJI)V",
            at = @At(value = "INVOKE", target = "Lorg/lwjgl/opengl/ARBIndirectParameters;glMultiDrawElementsIndirectCountARB(IIJJII)V",
                    ordinal = 0))
    private void arcgl$terrain_mdicBegin(CallbackInfo ci) {
        PassTelemetry.enter(PassCatalog.PASS_TERRAIN_MDIC);
    }

    @Inject(method = "renderTerrain(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;JJI)V",
            at = @At(value = "INVOKE", target = "Lorg/lwjgl/opengl/ARBIndirectParameters;glMultiDrawElementsIndirectCountARB(IIJJII)V",
                    ordinal = 0, shift = At.Shift.AFTER))
    private void arcgl$terrain_mdicEnd(CallbackInfo ci) {
        PassTelemetry.exit(PassCatalog.PASS_TERRAIN_MDIC);
    }
}
