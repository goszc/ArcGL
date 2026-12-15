package dev.arcgl.diagnostics.mixin;

import com.mojang.blaze3d.opengl.GlSurface;
import dev.arcgl.diagnostics.FramebufferCapture;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

/** Captures the OpenGL back buffer immediately before presentation for debug-only visual evidence. */
@Mixin(GlSurface.class)
public abstract class GlSurfaceCaptureMixin {
    @Inject(method = "present", at = @At("HEAD"))
    private void arcgl$captureBeforePresent(CallbackInfo ci) {
        FramebufferCapture.beforePresent();
    }
}
