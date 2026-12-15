package dev.arcgl.diagnostics.mixin;

import dev.arcgl.diagnostics.PassCatalog;
import dev.arcgl.diagnostics.PassTelemetry;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(targets = "me.cortex.voxy.client.core.rendering.section.backend.mdic.MDICSectionRenderer")
public abstract class MDICSectionRendererPassMixin {
    @Inject(method = "renderOpaque(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;)V", at = @At("HEAD"))
    private void arcgl$opaqueStart(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.enter(PassCatalog.PASS_OPAQUE_TERRAIN);
    }

    @Inject(method = "renderOpaque(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;)V", at = @At("RETURN"))
    private void arcgl$opaqueEnd(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.exit(PassCatalog.PASS_OPAQUE_TERRAIN);
    }

    @Inject(method = "buildDrawCalls(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;)V", at = @At("HEAD"))
    private void arcgl$buildStart(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.enter(PassCatalog.PASS_BUILD_DRAW_CALLS);
    }

    @Inject(method = "buildDrawCalls(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;)V", at = @At("RETURN"))
    private void arcgl$buildEnd(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.exit(PassCatalog.PASS_BUILD_DRAW_CALLS);
    }

    @Inject(method = "renderTemporal(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;)V", at = @At("HEAD"))
    private void arcgl$temporalStart(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.enter(PassCatalog.PASS_TEMPORAL);
    }

    @Inject(method = "renderTemporal(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;)V", at = @At("RETURN"))
    private void arcgl$temporalEnd(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.exit(PassCatalog.PASS_TEMPORAL);
    }

    @Inject(method = "renderTranslucent(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;)V", at = @At("HEAD"))
    private void arcgl$translucentStart(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.enter(PassCatalog.PASS_TRANSLUCENT_TERRAIN);
    }

    @Inject(method = "renderTranslucent(Lme/cortex/voxy/client/core/rendering/section/backend/mdic/MDICViewport;)V", at = @At("RETURN"))
    private void arcgl$translucentEnd(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.exit(PassCatalog.PASS_TRANSLUCENT_TERRAIN);
    }
}
