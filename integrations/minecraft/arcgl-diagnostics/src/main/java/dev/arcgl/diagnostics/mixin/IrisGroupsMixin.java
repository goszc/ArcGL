package dev.arcgl.diagnostics.mixin;

import dev.arcgl.diagnostics.IrisGroups;
import org.spongepowered.asm.mixin.*;
import org.spongepowered.asm.mixin.injection.*;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;

@Pseudo
@Mixin(targets = "net.irisshaders.iris.gl.GLDebug", remap = false)
public abstract class IrisGroupsMixin {
    @Inject(method = "pushGroup(ILjava/lang/String;)V", at = @At("HEAD"), require = 0)
    private static void arcgl$push(int id, String name, CallbackInfo ci) {
        if (IrisGroups.ENABLED) IrisGroups.push(name);
    }

    @Inject(method = "popGroup()V", at = @At("HEAD"), require = 0)
    private static void arcgl$pop(CallbackInfo ci) {
        if (IrisGroups.ENABLED) IrisGroups.pop();
    }
}
