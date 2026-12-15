package dev.arcgl.diagnostics.mixin;

import dev.arcgl.diagnostics.PassCatalog;
import dev.arcgl.diagnostics.PassTelemetry;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Mixin(targets = "me.cortex.voxy.client.core.rendering.hierachical.NodeCleaner")
public abstract class NodeCleanerPassMixin {

    @Inject(method = "tick(Lme/cortex/voxy/client/core/gl/GlBuffer;)V", at = @At("HEAD"))
    private void arcgl$nodeCleanerStart(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.enter(PassCatalog.PASS_NODE_CLEANER);
    }

    @Inject(method = "tick(Lme/cortex/voxy/client/core/gl/GlBuffer;)V", at = @At("RETURN"))
    private void arcgl$nodeCleanerEnd(CallbackInfo ci) {
        if (PassTelemetry.HOOKS_ENABLED) PassTelemetry.exit(PassCatalog.PASS_NODE_CLEANER);
    }
}
