package dev.arcgl.diagnostics.mixin;

import dev.arcgl.diagnostics.ArcGlDiagnostics;
import net.minecraft.client.Minecraft;
import org.lwjgl.glfw.GLFW;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Redirect;

/**
 * Minecraft 26.2 creates the GLFW window hidden (GLFW_VISIBLE=FALSE in
 * Window.createGlfwWindow) and then calls GLFW.glfwShowWindow from its
 * constructor. In headless mode we suppress only that show call; all rendering,
 * Voxy and telemetry continue on a real hardware-accelerated context.
 */
@Mixin(Minecraft.class)
public abstract class MinecraftWindowMixin {
    @Redirect(method = "<init>", at = @At(value = "INVOKE", target = "Lorg/lwjgl/glfw/GLFW;glfwShowWindow(J)V"))
    private void arcgl$suppressShowWindow(long handle) {
        if (ArcGlDiagnostics.headlessRequested()) {
            ArcGlDiagnostics.LOGGER.info("ArcGL headless: suppressed GLFW show window (handle {})", handle);
        } else {
            GLFW.glfwShowWindow(handle);
        }
    }
}
