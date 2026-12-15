package dev.arcgl.diagnostics.mixin;

import dev.arcgl.diagnostics.PassCatalog;
import dev.arcgl.diagnostics.PassTelemetry;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(targets = "me.cortex.voxy.client.core.rendering.util.DepthFramebuffer")
public abstract class DepthFramebufferPassMixin {

    @Inject(method = "clear(F)V", at = @At("HEAD"))
    private void arcgl$depthClearStart(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.enter(PassCatalog.PASS_DEPTH_CLEAR);
    }

    @Inject(method = "clear(F)V", at = @At("RETURN"))
    private void arcgl$depthClearEnd(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.exit(PassCatalog.PASS_DEPTH_CLEAR);
    }
}
