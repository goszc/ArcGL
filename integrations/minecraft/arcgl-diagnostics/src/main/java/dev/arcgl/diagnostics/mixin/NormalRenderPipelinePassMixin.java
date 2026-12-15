package dev.arcgl.diagnostics.mixin;

import dev.arcgl.diagnostics.PassCatalog;
import dev.arcgl.diagnostics.PassTelemetry;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(targets = "me.cortex.voxy.client.core.NormalRenderPipeline")
public abstract class NormalRenderPipelinePassMixin {

    @Inject(method = "postOpaquePreTranslucent(Lme/cortex/voxy/client/core/rendering/Viewport;I)V", at = @At("HEAD"))
    private void arcgl$postSsaoStart(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.enter(PassCatalog.PASS_POST_SSAO);
    }

    @Inject(method = "postOpaquePreTranslucent(Lme/cortex/voxy/client/core/rendering/Viewport;I)V", at = @At("RETURN"))
    private void arcgl$postSsaoEnd(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.exit(PassCatalog.PASS_POST_SSAO);
    }

    @Inject(method = "finish(Lme/cortex/voxy/client/core/rendering/Viewport;IIII)V", at = @At("HEAD"))
    private void arcgl$finishStart(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.enter(PassCatalog.PASS_FINISH_BLIT);
    }

    @Inject(method = "finish(Lme/cortex/voxy/client/core/rendering/Viewport;IIII)V", at = @At("RETURN"))
    private void arcgl$finishEnd(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.exit(PassCatalog.PASS_FINISH_BLIT);
    }
}
