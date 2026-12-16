package dev.arcgl.diagnostics.mixin;

import dev.arcgl.diagnostics.ArcGlDiagnostics;
import com.mojang.blaze3d.platform.Window;
import org.lwjgl.glfw.GLFW;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.ModifyVariable;
import org.spongepowered.asm.mixin.injection.Redirect;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfoReturnable;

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

    // The backend resets hints during createGlfwWindow. Apply these after its
    // setup and before Sodium's redirected create call, only in the hidden lab.
    @Inject(method = "createGlfwWindow", at = @At(value = "INVOKE",
            target = "Lorg/lwjgl/glfw/GLFW;glfwWindowHint(II)V", shift = At.Shift.AFTER))
    private static void arcgl$fixedClientArea(CallbackInfoReturnable<Long> result) {
        if (!ArcGlDiagnostics.headlessRequested() || !Boolean.getBoolean("arcgl.headless.exactSize")) return;
        GLFW.glfwWindowHint(GLFW.GLFW_VISIBLE, GLFW.GLFW_FALSE);
        GLFW.glfwWindowHint(GLFW.GLFW_FOCUSED, GLFW.GLFW_FALSE);
        GLFW.glfwWindowHint(GLFW.GLFW_DECORATED, GLFW.GLFW_FALSE);
        GLFW.glfwWindowHint(GLFW.GLFW_RESIZABLE, GLFW.GLFW_FALSE);
    }

    @Inject(method = "createGlfwWindow", at = @At("RETURN"))
    private static void arcgl$verifyClientArea(CallbackInfoReturnable<Long> result) {
        if (!ArcGlDiagnostics.headlessRequested() || !Boolean.getBoolean("arcgl.headless.exactSize")) return;
        long handle = result.getReturnValue();
        if (handle == 0L) return;
        int width = ArcGlDiagnostics.headlessWidth();
        int height = ArcGlDiagnostics.headlessHeight();
        int[] w = new int[1];
        int[] h = new int[1];
        GLFW.glfwGetFramebufferSize(handle, w, h);
        if (w[0] != width || h[0] != height) {
            GLFW.glfwSetWindowSize(handle, width, height);
            GLFW.glfwGetFramebufferSize(handle, w, h);
        }
        if (w[0] != width || h[0] != height || GLFW.glfwGetWindowAttrib(handle, GLFW.GLFW_VISIBLE) != GLFW.GLFW_FALSE) {
            throw new IllegalStateException("ArcGL hidden framebuffer does not match requested dimensions");
        }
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
