package dev.arcgl.diagnostics.mixin;

import dev.arcgl.diagnostics.ArcGlDiagnostics;
import com.mojang.blaze3d.platform.Window;
import org.lwjgl.glfw.GLFW;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Redirect;

/** Forces a fixed-size, unfocused, hidden GLFW window and prevents monitor/fullscreen switches in headless mode. */
@Mixin(Window.class)
public abstract class WindowHeadlessMixin {
    @Redirect(method = "createGlfwWindow", at = @At(value = "INVOKE",
            target = "Lorg/lwjgl/glfw/GLFW;glfwCreateWindow(IILjava/lang/CharSequence;JJ)J"))
    private static long arcgl$createWindow(int width, int height, CharSequence title, long monitor, long share) {
        if (!ArcGlDiagnostics.headlessRequested()) {
            return GLFW.glfwCreateWindow(width, height, title, monitor, share);
        }
        GLFW.glfwWindowHint(GLFW.GLFW_VISIBLE, GLFW.GLFW_FALSE);
        GLFW.glfwWindowHint(GLFW.GLFW_FOCUSED, GLFW.GLFW_FALSE);
        GLFW.glfwWindowHint(GLFW.GLFW_FOCUS_ON_SHOW, GLFW.GLFW_FALSE);
        final int w = ArcGlDiagnostics.headlessWidth();
        final int h = ArcGlDiagnostics.headlessHeight();
        final long handle = GLFW.glfwCreateWindow(w, h, title, 0L, share);
        ArcGlDiagnostics.LOGGER.info("ArcGL headless: created hidden window {}x{} (monitor forced 0)", w, h);
        return handle;
    }

    @Redirect(method = "setMode", at = @At(value = "INVOKE",
            target = "Lorg/lwjgl/glfw/GLFW;glfwSetWindowMonitor(JJIIIII)V"))
    private void arcgl$suppressWindowMonitor(long window, long monitor, int xpos, int ypos, int width, int height, int refreshRate) {
        if (ArcGlDiagnostics.headlessRequested()) {
            ArcGlDiagnostics.LOGGER.info("ArcGL headless: suppressed glfwSetWindowMonitor");
            return;
        }
        GLFW.glfwSetWindowMonitor(window, monitor, xpos, ypos, width, height, refreshRate);
    }
}
