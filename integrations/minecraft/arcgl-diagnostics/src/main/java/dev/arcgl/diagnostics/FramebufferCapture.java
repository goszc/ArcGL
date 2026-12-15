package dev.arcgl.diagnostics;

import com.google.gson.JsonObject;
import com.mojang.blaze3d.pipeline.RenderTarget;
import java.awt.image.BufferedImage;
import java.io.File;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.MessageDigest;
import java.util.HashSet;
import java.util.HexFormat;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;
import javax.imageio.ImageIO;
import net.minecraft.client.Minecraft;
import net.minecraft.client.Screenshot;

/**
 * Debug-only framebuffer capture from Minecraft's main Blaze3D render target
 * (OpenGL backend texture copy via CommandEncoder). This avoids direct reads of
 * the hidden window's WGL back buffer, which crashed igxe2hpgicd64.dll+0x60058
 * in an earlier experiment. No capture runs during clean benchmarks.
 */
public final class FramebufferCapture {
    private static final AtomicReference<CompletableFuture<Path>> PENDING = new AtomicReference<>();

    private FramebufferCapture() {}

    static final class Result {
        String name;
        String relativePath;
        String absolutePath;
        int width;
        int height;
        long bytes;
        double meanRed;
        double meanGreen;
        double meanBlue;
        double nonBlackFraction;
        double opaqueFraction;
        int uniqueSampledColors;
        String sha256;
        boolean depthCaptured;
        String depthNote;
        double depthMin;
        double depthMax;
        double depthMean;
        String source;
    }

    /** Request capture of the next completed main render-target frame, then analyze it off-thread. */
    static Result request(String requestedName, boolean includeDepth) throws Exception {
        String name = sanitizeName(requestedName);
        Path outputDir = DiagnosticsRuntime.get().gameDir().resolve("arcgl-captures");
        Files.createDirectories(outputDir);
        Path png = outputDir.resolve(name + ".png");
        CompletableFuture<Path> future = new CompletableFuture<>();
        if (!PENDING.compareAndSet(null, future)) throw new IllegalStateException("a framebuffer capture is already pending");
        try {
            Minecraft mc = Minecraft.getInstance();
            mc.execute(() -> {
                try {
                    RenderTarget target = mc.gameRenderer.mainRenderTarget();
                    if (target == null || target.getColorTexture() == null) {
                        future.completeExceptionally(new IllegalStateException("main render target color texture unavailable"));
                        return;
                    }
                    Screenshot.takeScreenshot(target, 1, image -> {
                        try {
                            Path tmp = outputDir.resolve(name + ".png.tmp");
                            image.writeToFile(tmp.toFile());
                            Files.move(tmp, png, java.nio.file.StandardCopyOption.REPLACE_EXISTING);
                            future.complete(png);
                        } catch (Throwable t) {
                            future.completeExceptionally(t);
                        } finally {
                            try { image.close(); } catch (Throwable ignored) {}
                        }
                    });
                } catch (Throwable t) {
                    future.completeExceptionally(t);
                }
            });
            Path produced = future.get(8, TimeUnit.SECONDS);
            Result r = analyze(name, produced, outputDir);
            r.depthCaptured = false;
            r.depthNote = includeDepth
                    ? "default depth readback not enabled in this slice; use GET /voxy/depth for Voxy depth-bounding contents"
                    : "not requested";
            r.source = "Minecraft main RenderTarget via Blaze3D Screenshot.takeScreenshot / OpenGL CommandEncoder.copyTextureToBuffer";
            return r;
        } finally {
            PENDING.set(null);
        }
    }

    private static Result analyze(String name, Path png, Path outputDir) throws Exception {
        Result r = new Result();
        r.name = name;
        r.absolutePath = png.toAbsolutePath().toString();
        r.relativePath = DiagnosticsRuntime.get().gameDir().relativize(png).toString().replace('\\', '/');
        byte[] fileBytes = Files.readAllBytes(png);
        r.bytes = fileBytes.length;
        r.sha256 = HexFormat.of().formatHex(MessageDigest.getInstance("SHA-256").digest(fileBytes));
        BufferedImage image = ImageIO.read(png.toFile());
        if (image == null) throw new IllegalStateException("captured PNG could not be decoded");
        r.width = image.getWidth();
        r.height = image.getHeight();
        long pixels = (long) r.width * r.height;
        long nonBlack = 0, opaque = 0;
        double sr = 0, sg = 0, sb = 0;
        HashSet<Integer> sampled = new HashSet<>();
        int sampleStep = Math.max(1, (int) (pixels / 4096));
        long idx = 0;
        for (int y = 0; y < r.height; y++) {
            for (int x = 0; x < r.width; x++) {
                int argb = image.getRGB(x, y);
                int a = (argb >>> 24) & 0xFF;
                int rr = (argb >>> 16) & 0xFF;
                int gg = (argb >>> 8) & 0xFF;
                int bb = argb & 0xFF;
                sr += rr; sg += gg; sb += bb;
                if (rr != 0 || gg != 0 || bb != 0) nonBlack++;
                if (a == 255) opaque++;
                if (idx % sampleStep == 0) sampled.add((rr << 16) | (gg << 8) | bb);
                idx++;
            }
        }
        r.meanRed = sr / pixels;
        r.meanGreen = sg / pixels;
        r.meanBlue = sb / pixels;
        r.nonBlackFraction = (double) nonBlack / pixels;
        r.opaqueFraction = (double) opaque / pixels;
        r.uniqueSampledColors = sampled.size();
        return r;
    }

    static JsonObject resultJson(Result r, JsonObject req) {
        JsonObject o = new JsonObject();
        o.addProperty("accepted", true);
        o.addProperty("name", r.name);
        o.addProperty("file", r.relativePath);
        o.addProperty("bytes", r.bytes);
        o.addProperty("width", r.width);
        o.addProperty("height", r.height);
        o.addProperty("sha256", r.sha256);
        o.addProperty("source", r.source);
        JsonObject stats = new JsonObject();
        stats.addProperty("mean_red", r.meanRed);
        stats.addProperty("mean_green", r.meanGreen);
        stats.addProperty("mean_blue", r.meanBlue);
        stats.addProperty("non_black_fraction", r.nonBlackFraction);
        stats.addProperty("opaque_fraction", r.opaqueFraction);
        stats.addProperty("unique_sampled_colors", r.uniqueSampledColors);
        stats.addProperty("non_black_ok", r.nonBlackFraction > 0.01);
        o.add("framebuffer_stats", stats);
        JsonObject d = new JsonObject();
        d.addProperty("captured", r.depthCaptured);
        if (r.depthNote != null) d.addProperty("note", r.depthNote);
        o.add("depth", d);
        return o;
    }

    private static String sanitizeName(String requested) {
        String s = requested == null || requested.isBlank() ? "capture_" + System.currentTimeMillis() : requested;
        s = s.replaceAll("[^A-Za-z0-9_.-]", "_");
        if (s.length() > 64) s = s.substring(0, 64);
        if (s.startsWith(".")) s = "capture" + s;
        return s;
    }
}
