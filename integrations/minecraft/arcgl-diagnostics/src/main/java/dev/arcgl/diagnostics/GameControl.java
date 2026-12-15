package dev.arcgl.diagnostics;

import com.google.gson.JsonObject;
import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.HashSet;
import java.util.Set;
import java.util.UUID;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.TimeUnit;
import java.util.regex.Pattern;
import net.minecraft.client.Minecraft;
import net.minecraft.client.Screenshot;
import net.minecraft.client.multiplayer.ClientLevel;
import net.minecraft.client.multiplayer.ClientChunkCache;
import net.minecraft.client.player.LocalPlayer;
import net.minecraft.client.server.IntegratedServer;
import net.minecraft.server.MinecraftServer;
import net.minecraft.server.level.ServerLevel;
import net.minecraft.server.level.ServerPlayer;
import net.minecraft.world.entity.Relative;
import net.minecraft.world.level.storage.LevelData;

/** Direct game APIs for deterministic control; all mutations run on game threads. */
final class GameControl {
    private static final Pattern SAFE_WORLD_ID = Pattern.compile("[A-Za-z0-9 _().-]{1,64}");

    private GameControl() {}

    static JsonObject cameraSnapshot(Minecraft mc) {
        JsonObject o = new JsonObject();
        LocalPlayer player = mc.player;
        if (player == null) {
            o.addProperty("available", false);
            o.addProperty("reason", "no player in world");
            return o;
        }
        o.addProperty("available", true);
        o.addProperty("x", player.getX());
        o.addProperty("y", player.getY());
        o.addProperty("z", player.getZ());
        o.addProperty("eye_y", player.getEyeY());
        o.addProperty("yaw", player.getYRot());
        o.addProperty("pitch", player.getXRot());
        var eye = player.getEyePosition();
        o.addProperty("eye_x", eye.x);
        o.addProperty("eye_y_exact", eye.y);
        o.addProperty("eye_z", eye.z);
        return o;
    }

    static JsonObject worldSnapshot(Minecraft mc) {
        JsonObject o = new JsonObject();
        o.addProperty("available", mc.level != null && mc.player != null);
        if (mc.level == null) {
            o.addProperty("reason", "no client level loaded");
            return o;
        }
        ClientLevel level = mc.level;
        o.addProperty("dimension", level.dimension().identifier().toString());
        LevelData data = level.getLevelData();
        o.addProperty("game_time", data.getGameTime());
        o.addProperty("day_time", data.getGameTime() % 24000L);
        o.addProperty("rain_level", level.getRainLevel(1.0f));
        o.addProperty("thunder_level", level.getThunderLevel(1.0f));
        o.addProperty("difficulty", data.getDifficulty().toString());
        o.addProperty("is_hardcore", data.isHardcore());
        if (level.getChunkSource() instanceof ClientChunkCache cache) {
            o.addProperty("loaded_chunks", cache.getLoadedChunksCount());
        }
        IntegratedServer server = mc.getSingleplayerServer();
        if (server != null) {
            o.addProperty("singleplayer", true);
            try {
                o.addProperty("level_name", server.getWorldData().getLevelName());
            } catch (Throwable ignored) {
                // world name is optional telemetry
            }
        } else {
            o.addProperty("singleplayer", false);
        }
        o.addProperty("loaded", true);
        return o;
    }

    /** Must run on the client/render thread. Applies local camera state and schedules authoritative server teleport. */
    static JsonObject applyCamera(Minecraft mc, JsonObject req) {
        LocalPlayer player = mc.player;
        if (player == null) throw new IllegalStateException("no player in world");
        double x = req.has("x") ? requireFinite(req.get("x").getAsDouble(), "x") : player.getX();
        double y = req.has("y") ? requireFinite(req.get("y").getAsDouble(), "y") : player.getY();
        double z = req.has("z") ? requireFinite(req.get("z").getAsDouble(), "z") : player.getZ();
        double yaw = req.has("yaw") ? requireFinite(req.get("yaw").getAsDouble(), "yaw") : player.getYRot();
        double pitch = req.has("pitch") ? requireFinite(req.get("pitch").getAsDouble(), "pitch") : player.getXRot();
        if (Math.abs(x) > 30_000_000 || Math.abs(z) > 30_000_000 || y < -2048 || y > 4096) {
            throw new IllegalArgumentException("camera coordinates outside safe bounds");
        }
        pitch = Math.max(-90.0, Math.min(90.0, pitch));
        yaw = ((yaw + 180.0) % 360.0 + 360.0) % 360.0 - 180.0;

        final double fx = x, fy = y, fz = z;
        final float fyaw = (float) yaw, fpitch = (float) pitch;
        snapPose(player, fx, fy, fz, fyaw, fpitch);

        MinecraftServer server = mc.getSingleplayerServer();
        if (server != null) {
            final UUID uuid = player.getUUID();
            server.execute(() -> {
                try {
                    ServerPlayer sp = server.getPlayerList().getPlayer(uuid);
                    if (sp != null) {
                        ServerLevel sl = sp.level();
                        sp.teleportTo(sl, fx, fy, fz, Set.<Relative>of(), fyaw, fpitch, true);
                    }
                } catch (Throwable t) {
                    DiagnosticsRuntime.get().errors().add("camera/server-teleport", t.toString());
                }
            });
        }
        JsonObject out = cameraSnapshot(mc);
        out.addProperty("applied", true);
        out.addProperty("server_teleport_scheduled", server != null);
        return out;
    }

    /** Snaps current and previous pose fields so render interpolation does not smear deterministic camera moves. */
    static void snapPose(LocalPlayer player, double x, double y, double z, float yaw, float pitch) {
        player.setPos(x, y, z);
        player.setYRot(yaw);
        player.setXRot(pitch);
        player.setDeltaMovement(0.0, 0.0, 0.0);
        try {
            ReflectUtil.findField(player.getClass(), "yRotO").setFloat(player, yaw);
            ReflectUtil.findField(player.getClass(), "xRotO").setFloat(player, pitch);
        } catch (Throwable ignored) {}
        try {
            ReflectUtil.findField(player.getClass(), "xo").setDouble(player, x);
            ReflectUtil.findField(player.getClass(), "yo").setDouble(player, y);
            ReflectUtil.findField(player.getClass(), "zo").setDouble(player, z);
        } catch (Throwable ignored) {}
    }

    /** Must run on the client/render thread. Changes world time and weather via server console commands. */
    static JsonObject applyWorldState(Minecraft mc, JsonObject req) {
        IntegratedServer server = mc.getSingleplayerServer();
        if (server == null) throw new IllegalStateException("time/weather control requires an integrated single-player server");
        String time = req.has("time_of_day") ? req.get("time_of_day").getAsString() : null;
        String weather = req.has("weather") ? req.get("weather").getAsString().toLowerCase() : null;
        if (time != null && !time.matches("[A-Za-z0-9_ -]{1,32}")) {
            throw new IllegalArgumentException("invalid time_of_day");
        }
        if (weather != null && !weather.matches("clear|rain|thunder")) {
            throw new IllegalArgumentException("weather must be clear, rain or thunder");
        }
        final String timeCmd = time == null ? null : "time set " + time;
        final String weatherCmd = weather == null ? null : "weather " + weather;
        server.execute(() -> {
            try {
                if (timeCmd != null) {
                    server.getCommands().performPrefixedCommand(server.createCommandSourceStack(), timeCmd);
                }
                if (weatherCmd != null) {
                    server.getCommands().performPrefixedCommand(server.createCommandSourceStack(), weatherCmd);
                }
            } catch (Throwable t) {
                DiagnosticsRuntime.get().errors().add("world/state", t.toString());
            }
        });
        JsonObject out = new JsonObject();
        out.addProperty("accepted", true);
        out.addProperty("time_of_day", time);
        out.addProperty("weather", weather);
        return out;
    }

    /** Must run on the client/render thread. Opens a world only from the title/no-level state. */
    static JsonObject loadWorld(Minecraft mc, JsonObject req) {
        String worldId = req.has("world_id") ? req.get("world_id").getAsString() : null;
        if (worldId == null || worldId.isBlank()) throw new IllegalArgumentException("world_id is required");
        if (!SAFE_WORLD_ID.matcher(worldId).matches()) throw new IllegalArgumentException("invalid world_id");
        if (mc.level != null) {
            JsonObject current = worldSnapshot(mc);
            String levelName = current.has("level_name") ? current.get("level_name").getAsString() : null;
            if (worldId.equals(levelName)) {
                current.addProperty("already_loaded", true);
                current.addProperty("accepted", true);
                return current;
            }
            throw new IllegalStateException("a world is already loaded; use a fresh process launch with --world for isolated switching");
        }
        mc.createWorldOpenFlows().openWorld(worldId, () ->
            DiagnosticsRuntime.get().errors().add("world/load", "Minecraft reported failure opening world " + worldId));
        JsonObject out = new JsonObject();
        out.addProperty("accepted", true);
        out.addProperty("world_id", worldId);
        out.addProperty("note", "world load is asynchronous; poll GET /status until ready=true");
        return out;
    }

    /** Calls the vanilla screenshot facility on the client thread, then waits off-thread for the PNG. */
    static JsonObject takeScreenshot(Minecraft mc, JsonObject req) throws Exception {
        Path dir = DiagnosticsRuntime.get().gameDir().resolve("screenshots");
        Files.createDirectories(dir);
        Set<String> before = new HashSet<>();
        try (var stream = Files.list(dir)) {
            stream.filter(p -> p.getFileName().toString().endsWith(".png"))
                    .forEach(p -> before.add(p.getFileName().toString()));
        }
        CompletableFuture<Void> grabbed = new CompletableFuture<>();
        mc.execute(() -> {
            try {
                Screenshot.grab(mc, false);
                grabbed.complete(null);
            } catch (Throwable t) {
                grabbed.completeExceptionally(t);
            }
        });
        grabbed.get(3, TimeUnit.SECONDS);
        long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(5);
        Path found = null;
        while (System.nanoTime() < deadline) {
            try (var stream = Files.list(dir)) {
                found = stream.filter(p -> p.getFileName().toString().endsWith(".png"))
                        .filter(p -> !before.contains(p.getFileName().toString()))
                        .max((a, b) -> {
                            try {
                                return Files.getLastModifiedTime(a).compareTo(Files.getLastModifiedTime(b));
                            } catch (IOException e) {
                                return 0;
                            }
                        }).orElse(null);
            }
            if (found != null) {
                // Wait briefly for non-zero size / completed PNG write.
                if (Files.size(found) > 0) break;
            }
            Thread.sleep(40);
        }
        if (found == null) throw new IllegalStateException("screenshot file was not produced within timeout");
        JsonObject out = new JsonObject();
        out.addProperty("accepted", true);
        out.addProperty("file", "screenshots/" + found.getFileName().toString());
        out.addProperty("bytes", Files.size(found));
        String name = req.has("name") ? req.get("name").getAsString() : null;
        if (name != null) out.addProperty("requested_name", name.length() > 64 ? name.substring(0, 64) : name);
        return out;
    }

    /** Schedules graceful Minecraft shutdown on the client thread after a short delay so HTTP can flush. */
    static void scheduleQuit(Minecraft mc) {
        Thread t = new Thread(() -> {
            try {
                Thread.sleep(250);
            } catch (InterruptedException ignored) {
                Thread.currentThread().interrupt();
            }
            mc.execute(() -> {
                ArcGlDiagnostics.LOGGER.info("ArcGL Diagnostics requesting graceful Minecraft stop");
                mc.stop();
            });
        }, "ArcGL-Diag-Quit");
        t.setDaemon(true);
        t.start();
    }

    private static double requireFinite(double value, String name) {
        if (!Double.isFinite(value)) throw new IllegalArgumentException(name + " must be finite");
        return value;
    }
}
