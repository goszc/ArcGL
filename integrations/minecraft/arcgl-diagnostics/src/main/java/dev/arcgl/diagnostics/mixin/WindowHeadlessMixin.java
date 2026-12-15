package dev.arcgl.diagnostics.mixin;

import dev.arcgl.diagnostics.ArcGlDiagnostics;
import com.mojang.blaze3d.platform.Window;
import org.lwjgl.glfw.GLFW;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.ModifyVariable;
import org.spongepowered.asm.mixin.injection.Redirect;

/**
 * Forces fixed framebuffer dimensions and a windowed (monitor=0) hidden context
 * without conflicting with Sodium's existing redirect of glfwCreateWindow.
 */
@Mixin(Window.class)
public abstract class WindowHeadlessMixin {
    @ModifyVariable(method = "createGlfwWindow", at = @At("HEAD"), argsOnly = true, ordinal = 0)
    private static int arcgl$hiddenWidth(int width) {
        return ArcGlDiagnostics.headlessRequested() ? ArcGlDiagnostics.headlessWidth() : width;
    }

    @ModifyVariable(method = "createGlfwWindow", at = @At("HEAD"), argsOnly = true, ordinal = 1)
    private static int arcgl$hiddenHeight(int height) {
        return ArcGlDiagnostics.headlessRequested() ? ArcGlDiagnostics.headlessHeight() : height;
    }

    @ModifyVariable(method = "createGlfwWindow", at = @At("HEAD"), argsOnly = true, ordinal = 0)
    private static long arcgl$hiddenMonitor(long monitor) {
        if (ArcGlDiagnostics.headlessRequested()) {
            GLFW.glfwWindowHint(GLFW.GLFW_VISIBLE, GLFW.GLFW_FALSE);
            GLFW.glfwWindowHint(GLFW.GLFW_FOCUSED, GLFW.GLFW_FALSE);
            GLFW.glfwWindowHint(GLFW.GLFW_FOCUS_ON_SHOW, GLFW.GLFW_FALSE);
            ArcGlDiagnostics.LOGGER.info("ArcGL headless: forcing hidden window {}x{}, monitor 0",
                    ArcGlDiagnostics.headlessWidth(), ArcGlDiagnostics.headlessHeight());
            return 0L;
        }
        return monitor;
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
