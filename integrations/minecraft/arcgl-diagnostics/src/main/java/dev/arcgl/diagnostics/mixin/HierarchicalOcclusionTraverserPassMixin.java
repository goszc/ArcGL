package dev.arcgl.diagnostics.mixin;

import dev.arcgl.diagnostics.PassCatalog;
import dev.arcgl.diagnostics.PassTelemetry;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(targets = "me.cortex.voxy.client.core.rendering.hierachical.HierarchicalOcclusionTraverser")
public abstract class HierarchicalOcclusionTraverserPassMixin {

    @Inject(method = "doTraversal(Lme/cortex/voxy/client/core/rendering/Viewport;)V", at = @At("HEAD"))
    private void arcgl$traversalStart(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.enter(PassCatalog.PASS_TRAVERSAL_CULLING);
    }

    @Inject(method = "doTraversal(Lme/cortex/voxy/client/core/rendering/Viewport;)V", at = @At("RETURN"))
    private void arcgl$traversalEnd(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.exit(PassCatalog.PASS_TRAVERSAL_CULLING);
    }
}
