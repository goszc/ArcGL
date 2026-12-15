package dev.arcgl.diagnostics.mixin;

import dev.arcgl.diagnostics.PassCatalog;
import dev.arcgl.diagnostics.PassTelemetry;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfoReturnable;

/** Voxy 0.2.19-beta version-gated hooks (see VoxyPassMixinPlugin). */
@Mixin(targets = "me.cortex.voxy.client.core.VoxyRenderSystem")
public abstract class VoxyRenderSystemPassMixin {

    @Inject(method = "setupViewport(Lorg/joml/Matrix4fc;Lorg/joml/Matrix4fc;Lnet/caffeinemc/mods/sodium/client/util/FogParameters;IIDDD)Lme/cortex/voxy/client/core/rendering/Viewport;", at = @At("HEAD"))
    private void arcgl$viewportSetupStart(CallbackInfoReturnable cir) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.enter(PassCatalog.PASS_VIEWPORT_SETUP);
    }

    @Inject(method = "setupViewport(Lorg/joml/Matrix4fc;Lorg/joml/Matrix4fc;Lnet/caffeinemc/mods/sodium/client/util/FogParameters;IIDDD)Lme/cortex/voxy/client/core/rendering/Viewport;", at = @At("RETURN"))
    private void arcgl$viewportSetupEnd(CallbackInfoReturnable cir) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.exit(PassCatalog.PASS_VIEWPORT_SETUP);
    }

    @Inject(method = "renderOpaque(Lme/cortex/voxy/client/core/rendering/Viewport;II)V", at = @At("HEAD"))
    private void arcgl$renderSystemStart(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.enter(PassCatalog.PASS_RENDER_SYSTEM);
    }

    @Inject(method = "renderOpaque(Lme/cortex/voxy/client/core/rendering/Viewport;II)V", at = @At("RETURN"))
    private void arcgl$renderSystemEnd(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.exit(PassCatalog.PASS_RENDER_SYSTEM);
    }
}
