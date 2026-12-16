package dev.arcgl.diagnostics.mixin;

import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.HexFormat;
import org.lwjgl.opengl.GL;
import org.lwjgl.opengl.GL11C;
import org.lwjgl.opengl.GL41C;
import static org.lwjgl.opengl.KHRShaderSubgroup.*;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfoReturnable;

@Mixin(targets = "me.cortex.voxy.client.core.gl.shader.ShaderLoader")
public abstract class RasterTrialMixin {
    @Inject(method = "parse(Ljava/lang/String;)Ljava/lang/String;", at = @At("RETURN"), cancellable = true)
    private static void arcgl$trial(String path, CallbackInfoReturnable<String> result) throws Exception {
        if (!"voxy:lod/gl46/cull/raster.frag".equals(path)) return;
        String src = result.getReturnValue();
        String sha = HexFormat.of().formatHex(MessageDigest.getInstance("SHA-256")
                .digest(src.getBytes(StandardCharsets.UTF_8)));
        String signature = "void main()";
        int at = src.indexOf(signature);
        boolean enabled = sha.equals("665d97570682bc922011c2252d17d41995706178e546a692a3614b9686cf1873")
                && at > 0 && src.lastIndexOf(signature) == at && src.startsWith("#version 460 core");
        if (enabled) {
            try {
                String renderer = GL11C.glGetString(GL11C.GL_RENDERER);
                String version = GL11C.glGetString(GL11C.GL_VERSION);
                if (!"Intel(R) Arc(TM) B580 Graphics".equals(renderer) || version == null
                        || !version.endsWith("32.0.101.8991") || !GL.getCapabilities().GL_KHR_shader_subgroup) {
                    enabled = false;
                } else {
                    int stages = GL11C.glGetInteger(GL_SUBGROUP_SUPPORTED_STAGES_KHR);
                    int features = GL11C.glGetInteger(GL_SUBGROUP_SUPPORTED_FEATURES_KHR);
                    int required = GL_SUBGROUP_FEATURE_BASIC_BIT_KHR | GL_SUBGROUP_FEATURE_VOTE_BIT_KHR
                            | GL_SUBGROUP_FEATURE_BALLOT_BIT_KHR;
                    enabled = (stages & GL41C.GL_FRAGMENT_SHADER_BIT) != 0 && (features & required) == required;
                }
            } catch (IllegalStateException unavailable) {
                enabled = false;
            }
        }
        org.slf4j.LoggerFactory.getLogger("ArcGL").info("RasterTrial sha={} enabled={} main={}", sha, enabled, at);
        if (!enabled) return;
        String renamed = src.replace(signature, "void arcglOriginal()");
        int line = renamed.indexOf('\n') + 1;
        result.setReturnValue(renamed.substring(0, line) + """
                #extension GL_KHR_shader_subgroup_basic : require
                #extension GL_KHR_shader_subgroup_ballot : require
                #extension GL_KHR_shader_subgroup_vote : require
                """ + renamed.substring(line) + """

                void main() {
                    bool live = !gl_HelperInvocation;
                    bool sameId = subgroupAllEqual(id);
                    bool sameValue = subgroupAllEqual(value);
                    uvec4 writers = subgroupBallot(live);
                    if (!live) return;
                    if (sameId && sameValue && gl_SubgroupInvocationID != subgroupBallotFindLSB(writers)) return;
                    arcglOriginal();
                }
                """);
    }
}
