package dev.arcgl.diagnostics.mixin;

import dev.arcgl.diagnostics.PassCatalog;
import dev.arcgl.diagnostics.PassTelemetry;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(targets = "me.cortex.voxy.client.core.rendering.util.HiZBuffer")
public abstract class HiZBufferPassMixin {

    @Inject(method = "buildMipChain(III)V", at = @At("HEAD"))
    private void arcgl$hizStart(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.enter(PassCatalog.PASS_HIZ_BUILD);
    }

    @Inject(method = "buildMipChain(III)V", at = @At("RETURN"))
    private void arcgl$hizEnd(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.exit(PassCatalog.PASS_HIZ_BUILD);
    }
}
