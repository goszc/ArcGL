package dev.arcgl.diagnostics.mixin;

import dev.arcgl.diagnostics.PassCatalog;
import dev.arcgl.diagnostics.PassTelemetry;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(targets = "me.cortex.voxy.client.core.AbstractRenderPipeline")
public abstract class AbstractRenderPipelinePassMixin {

    @Inject(method = "runPipeline(Lme/cortex/voxy/client/core/rendering/Viewport;IIII)V", at = @At("HEAD"))
    private void arcgl$pipelineStart(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.enter(PassCatalog.PASS_PIPELINE);
    }

    @Inject(method = "runPipeline(Lme/cortex/voxy/client/core/rendering/Viewport;IIII)V", at = @At("RETURN"))
    private void arcgl$pipelineEnd(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.exit(PassCatalog.PASS_PIPELINE);
    }

    @Inject(method = "initDepthStencil(IIIIII)V", at = @At("HEAD"))
    private void arcgl$depthStencilStart(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.enter(PassCatalog.PASS_DEPTH_STENCIL_SETUP);
    }

    @Inject(method = "initDepthStencil(IIIIII)V", at = @At("RETURN"))
    private void arcgl$depthStencilEnd(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.exit(PassCatalog.PASS_DEPTH_STENCIL_SETUP);
    }
}
