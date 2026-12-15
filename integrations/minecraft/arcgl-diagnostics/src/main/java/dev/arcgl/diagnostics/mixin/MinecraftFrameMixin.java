package dev.arcgl.diagnostics.mixin;

import dev.arcgl.diagnostics.FrameTelemetry;
import net.minecraft.client.Minecraft;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/** Narrow per-frame hook used for frame timing and asynchronous GPU timer queries. */
@Mixin(Minecraft.class)
public abstract class MinecraftFrameMixin {
    @Inject(method = "renderFrame(Z)V", at = @At("HEAD"))
    private void arcgl$onFrameBegin(boolean renderLevel, CallbackInfo ci) {
        FrameTelemetry.onFrameBegin();
    }

    @Inject(method = "renderFrame(Z)V", at = @At("RETURN"))
    private void arcgl$onFrameEnd(boolean renderLevel, CallbackInfo ci) {
        FrameTelemetry.onFrameEnd();
    }
}
