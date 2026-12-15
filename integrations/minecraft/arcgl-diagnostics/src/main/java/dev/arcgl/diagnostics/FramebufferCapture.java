package dev.arcgl.diagnostics;

import com.google.gson.JsonObject;
import java.awt.image.BufferedImage;
import java.io.File;
import java.nio.ByteBuffer;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.security.MessageDigest;
import java.util.HexFormat;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;
import javax.imageio.ImageIO;
import net.minecraft.client.Minecraft;
import org.lwjgl.glfw.GLFW;
import org.lwjgl.opengl.GL11C;
import org.lwjgl.opengl.GL30C;
import org.lwjgl.system.MemoryUtil;

/**
 * Debug-only direct OpenGL framebuffer capture. No capture runs during clean
 * benchmarks; a request is serviced at the next swap on the render thread and
 * the back-buffer PNG is written off the render path's hot loop.
 */
public final class FramebufferCapture {
    private static final AtomicReference<Pending> PENDING = new AtomicReference<>();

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
        String depthPath;
        double depthMin;
        double depthMax;
        double depthMean;
    }

    private static final class Pending {
        final String name;
        final Path outputDir;
        final boolean includeDepth;
        final long requestedAtMs = System.currentTimeMillis();
        final CompletableFuture<Result> future = new CompletableFuture<>();

        Pending(String name, Path outputDir, boolean includeDepth) {
            this.name = name;
            this.outputDir = outputDir;
            this.includeDepth = includeDepth;
        }
    }

    /** Request capture; the next presented frame is read from the OpenGL back buffer. */
    static Result request(String requestedName, boolean includeDepth) throws Exception {
        String name = sanitizeName(requestedName);
        Pending pending = new Pending(name, DiagnosticsRuntime.get().gameDir().resolve("arcgl-captures"), includeDepth);
        if (!PENDING.compareAndSet(null, pending)) throw new IllegalStateException("a framebuffer capture is already pending");
        try {
            Result result = pending.future.get(6, TimeUnit.SECONDS);
            if (result == null) throw new IllegalStateException("framebuffer capture returned no data");
            return result;
        } finally {
            PENDING.compareAndSet(pending, null);
        }
    }

    static boolean healthCheck() {
        return PENDING.get() != null;
    }

    /** Called on the render thread at HEAD of GlSurface.present(), before glfwSwapBuffers. */
    public static void beforePresent() {
        Pending pending = PENDING.getAndSet(null);
        if (pending == null) return;
        try {
            Result result = captureNow(pending);
            pending.future.complete(result);
        } catch (Throwable t) {
            DiagnosticsRuntime.get().errors().add("framebuffer/capture", t.getClass().getSimpleName() + ": " + t.getMessage());
            pending.future.completeExceptionally(t);
        }
    }

    private static Result captureNow(Pending pending) throws Exception {
        Minecraft mc = Minecraft.getInstance();
        long handle = mc.getWindow().handle();
        int[] w = new int[1];
        int[] h = new int[1];
        GLFW.glfwGetFramebufferSize(handle, w, h);
        int width = w[0];
        int height = h[0];
        if (width <= 0 || height <= 0) throw new IllegalStateException("hidden window framebuffer has invalid size " + width + "x" + height);

        final int readFboBefore = GL11C.glGetInteger(0x8CAA); // GL_READ_FRAMEBUFFER_BINDING
        final int readBufferBefore = GL11C.glGetInteger(0x0C02); // GL_READ_BUFFER
        final int packAlignmentBefore = GL11C.glGetInteger(0x0D05); // GL_PACK_ALIGNMENT
        ByteBuffer rgba = MemoryUtil.memAlloc(width * height * 4);
        ByteBuffer depth = null;
        try {
            GL30C.glBindFramebuffer(0x8CA8, 0); // GL_READ_FRAMEBUFFER -> default
            GL11C.glReadBuffer(0x0405); // GL_BACK
            GL11C.glPixelStorei(0x0D05, 1);
            GL11C.glReadPixels(0, 0, width, height, 0x1908, 0x1401, rgba); // GL_RGBA, GL_UNSIGNED_BYTE
            if (pending.includeDepth) {
                depth = MemoryUtil.memAlloc(width * height * 4);
                GL11C.glReadPixels(0, 0, width, height, 0x1902, 0x1406, depth); // GL_DEPTH_COMPONENT, GL_FLOAT
            }
        } finally {
            GL11C.glPixelStorei(0x0D05, packAlignmentBefore);
            GL11C.glReadBuffer(readBufferBefore);
            GL30C.glBindFramebuffer(0x8CA8, readFboBefore);
        }
        try {
            Result r = new Result();
            r.name = pending.name;
            r.width = width;
            r.height = height;
            Files.createDirectories(pending.outputDir);
            BufferedImage image = new BufferedImage(width, height, BufferedImage.TYPE_INT_ARGB);
            byte[] raw = new byte[width * height * 4];
            rgba.position(0);
            rgba.get(raw);
            long nonBlack = 0;
            long opaque = 0;
            double sr = 0, sg = 0, sb = 0;
            java.util.HashSet<Integer> sampled = new java.util.HashSet<>();
            int sampleStep = Math.max(1, (width * height) / 4096);
            int[] row = new int[width];
            for (int y = 0; y < height; y++) {
                int srcRow = height - 1 - y; // flip bottom-up OpenGL to top-down PNG
                int base = srcRow * width * 4;
                for (int x = 0; x < width; x++) {
                    int o = base + x * 4;
                    int rr = raw[o] & 0xFF;
                    int gg = raw[o + 1] & 0xFF;
                    int bb = raw[o + 2] & 0xFF;
                    int aa = raw[o + 3] & 0xFF;
                    row[x] = (aa << 24) | (rr << 16) | (gg << 8) | bb;
                    sr += rr;
                    sg += gg;
                    sb += bb;
                    if (rr != 0 || gg != 0 || bb != 0) nonBlack++;
                    if (aa == 255) opaque++;
                    int idx = y * width + x;
                    if (idx % sampleStep == 0) sampled.add((rr << 16) | (gg << 8) | bb);
                }
                image.setRGB(0, y, width, 1, row, 0, width);
            }
            long pixels = (long) width * height;
            r.meanRed = sr / pixels;
            r.meanGreen = sg / pixels;
            r.meanBlue = sb / pixels;
            r.nonBlackFraction = (double) nonBlack / pixels;
            r.opaqueFraction = (double) opaque / pixels;
            r.uniqueSampledColors = sampled.size();
            MessageDigest digest = MessageDigest.getInstance("SHA-256");
            r.sha256 = HexFormat.of().formatHex(digest.digest(raw));

            Path png = pending.outputDir.resolve(pending.name + ".png");
            Path tmp = pending.outputDir.resolve(pending.name + ".png.tmp");
            ImageIO.write(image, "png", tmp.toFile());
            Files.move(tmp, png, StandardCopyOption.REPLACE_EXISTING);
            r.bytes = Files.size(png);
            r.absolutePath = png.toAbsolutePath().toString();
            r.relativePath = DiagnosticsRuntime.get().gameDir().relativize(png).toString().replace('\\', '/');

            if (depth != null) {
                float[] d = new float[width * height];
                depth.position(0);
                depth.asFloatBuffer().get(d);
                float dmin = Float.POSITIVE_INFINITY, dmax = Float.NEGATIVE_INFINITY;
                double dsum = 0;
                long valid = 0;
                for (int y = 0; y < height; y++) {
                    int srcRow = height - 1 - y;
                    for (int x = 0; x < width; x++) {
                        float v = d[srcRow * width + x];
                        if (Float.isFinite(v)) {
                            dmin = Math.min(dmin, v);
                            dmax = Math.max(dmax, v);
                            dsum += v;
                            valid++;
                        }
                    }
                }
                BufferedImage depthImg = new BufferedImage(width, height, BufferedImage.TYPE_INT_RGB);
                for (int y = 0; y < height; y++) {
                    int srcRow = height - 1 - y;
                    for (int x = 0; x < width; x++) {
                        float v = d[srcRow * width + x];
                        int g = Float.isFinite(v) ? Math.max(0, Math.min(255, (int) (v * 255.0f))) : 0;
                        row[x] = (g << 16) | (g << 8) | g;
                    }
                    depthImg.setRGB(0, y, width, 1, row, 0, width);
                }
                Path dpng = pending.outputDir.resolve(pending.name + "_depth.png");
                ImageIO.write(depthImg, "png", dpng.toFile());
                r.depthCaptured = true;
                r.depthPath = DiagnosticsRuntime.get().gameDir().relativize(dpng).toString().replace('\\', '/');
                r.depthMin = valid > 0 ? dmin : Double.NaN;
                r.depthMax = valid > 0 ? dmax : Double.NaN;
                r.depthMean = valid > 0 ? dsum / valid : Double.NaN;
            }
            return r;
        } finally {
            MemoryUtil.memFree(rgba);
            if (depth != null) MemoryUtil.memFree(depth);
        }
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
        JsonObject stats = new JsonObject();
        stats.addProperty("mean_red", r.meanRed);
        stats.addProperty("mean_green", r.meanGreen);
        stats.addProperty("mean_blue", r.meanBlue);
        stats.addProperty("non_black_fraction", r.nonBlackFraction);
        stats.addProperty("opaque_fraction", r.opaqueFraction);
        stats.addProperty("unique_sampled_colors", r.uniqueSampledColors);
        stats.addProperty("non_black_ok", r.nonBlackFraction > 0.01);
        o.add("framebuffer_stats", stats);
        if (r.depthCaptured) {
            JsonObject d = new JsonObject();
            d.addProperty("file", r.depthPath);
            d.addProperty("min", Double.isFinite(r.depthMin) ? r.depthMin : null);
            d.addProperty("max", Double.isFinite(r.depthMax) ? r.depthMax : null);
            d.addProperty("mean", Double.isFinite(r.depthMean) ? r.depthMean : null);
            o.add("depth", d);
        }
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
