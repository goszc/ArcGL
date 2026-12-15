package dev.arcgl.diagnostics;

import com.google.gson.JsonElement;
import com.google.gson.JsonObject;
import com.google.gson.JsonParser;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.BindException;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.net.SocketTimeoutException;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.regex.Pattern;

/**
 * Loopback-only HTTP/1.1 control server with per-session bearer authentication,
 * bounded headers/bodies and no arbitrary command/file endpoints.
 */
final class DiagnosticsHttpServer {
    private static final int MAX_HEADER_BYTES = 16 * 1024;
    private static final int MAX_BODY_BYTES = 64 * 1024;
    private static final Pattern JOB_ID = Pattern.compile("[A-Za-z0-9_-]{1,80}");
    private static final String STATUS_PHRASES = "";

    private final DiagnosticsRuntime runtime;
    private final String token;
    private final int requestedPort;
    private volatile boolean running = false;
    private volatile ServerSocket serverSocket;
    private Thread acceptThread;
    private ExecutorService workers;
    private volatile int boundPort = -1;

    DiagnosticsHttpServer(DiagnosticsRuntime runtime, int port, String token) {
        this.runtime = runtime;
        this.requestedPort = port;
        this.token = token;
    }

    synchronized void start() throws IOException {
        if (running) return;
        ServerSocket ss = null;
        IOException firstFailure = null;
        try {
            ss = new ServerSocket();
            ss.setReuseAddress(true);
            ss.bind(new InetSocketAddress(InetAddress.getByName("127.0.0.1"), requestedPort), 16);
        } catch (BindException e) {
            firstFailure = e;
            if (ss != null) try { ss.close(); } catch (IOException ignored) {}
            ss = new ServerSocket();
            ss.setReuseAddress(true);
            ss.bind(new InetSocketAddress(InetAddress.getByName("127.0.0.1"), 0), 16);
        } catch (IOException e) {
            if (ss != null) try { ss.close(); } catch (IOException ignored) {}
            throw e;
        }
        serverSocket = ss;
        boundPort = ss.getLocalPort();
        running = true;
        workers = Executors.newVirtualThreadPerTaskExecutor();
        acceptThread = new Thread(this::acceptLoop, "ArcGL-Diag-HTTP-Accept");
        acceptThread.setDaemon(true);
        acceptThread.start();
        if (firstFailure != null) {
            ArcGlDiagnostics.LOGGER.warn("ArcGL Diagnostics requested port {} unavailable ({}); bound ephemeral loopback port {}",
                    requestedPort, firstFailure.getMessage(), boundPort);
        }
    }

    synchronized void stop() {
        running = false;
        try {
            if (serverSocket != null) serverSocket.close();
        } catch (IOException ignored) {}
        if (workers != null) workers.shutdownNow();
    }

    int port() {
        return boundPort;
    }

    private void acceptLoop() {
        while (running) {
            try {
                Socket socket = serverSocket.accept();
                workers.execute(() -> handleConnection(socket));
            } catch (IOException e) {
                if (running) ArcGlDiagnostics.LOGGER.debug("ArcGL diagnostics accept error: {}", e.getMessage());
            } catch (Throwable t) {
                if (running) runtime.errors().add("http/accept", t.toString());
            }
        }
    }

    private void handleConnection(Socket socket) {
        try (Socket s = socket) {
            s.setSoTimeout(5000);
            s.setTcpNoDelay(true);
            InputStream in = s.getInputStream();
            OutputStream out = s.getOutputStream();
            Request req;
            try {
                req = readRequest(in);
            } catch (HttpError e) {
                writeResponse(out, e.status, errorBody(e.code, e.getMessage()), null);
                return;
            }
            if (req == null) return;
            if (!authorized(req)) {
                writeResponse(out, 401, errorBody("unauthorized", "missing or invalid bearer token"), null);
                return;
            }
            Response resp = route(req);
            writeResponse(out, resp.status, resp.body, resp.afterSend);
        } catch (SocketTimeoutException ignored) {
            // slow client; drop connection silently
        } catch (Throwable t) {
            runtime.errors().add("http/handler", t.getClass().getSimpleName() + ": " + t.getMessage());
        }
    }

    private Request readRequest(InputStream in) throws IOException, HttpError {
        ByteArrayOutputStream header = new ByteArrayOutputStream();
        int matched = 0;
        while (matched < 4) {
            int b = in.read();
            if (b < 0) {
                if (header.size() == 0) return null;
                throw new HttpError(400, "incomplete_request", "connection ended during headers");
            }
            header.write(b);
            if ((matched == 0 || matched == 2) && b == '\r') matched++;
            else if ((matched == 1 || matched == 3) && b == '\n') matched++;
            else matched = (b == '\r') ? 1 : 0;
            if (header.size() > MAX_HEADER_BYTES) throw new HttpError(431, "headers_too_large", "request headers exceed limit");
        }
        String headerText = header.toString(StandardCharsets.ISO_8859_1);
        String[] lines = headerText.split("\r\n");
        if (lines.length == 0) throw new HttpError(400, "bad_request", "empty request");
        String[] requestLine = lines[0].split(" ");
        if (requestLine.length != 3 || !requestLine[2].startsWith("HTTP/1.")) {
            throw new HttpError(400, "bad_request", "malformed request line");
        }
        String method = requestLine[0];
        if (!method.equals("GET") && !method.equals("POST")) throw new HttpError(405, "method_not_allowed", "only GET and POST are supported");
        String rawTarget = requestLine[1];
        int q = rawTarget.indexOf('?');
        String path = q >= 0 ? rawTarget.substring(0, q) : rawTarget;
        if (!path.startsWith("/") || path.length() > 256) throw new HttpError(400, "bad_request", "invalid path");
        Map<String, String> headers = new HashMap<>();
        for (int i = 1; i < lines.length; i++) {
            String line = lines[i];
            int colon = line.indexOf(':');
            if (colon <= 0) continue;
            headers.put(line.substring(0, colon).trim().toLowerCase(Locale.ROOT), line.substring(colon + 1).trim());
        }
        if (headers.containsKey("transfer-encoding")) {
            throw new HttpError(400, "unsupported_transfer_encoding", "chunked bodies are not supported");
        }
        int contentLength = 0;
        if (headers.containsKey("content-length")) {
            try {
                contentLength = Integer.parseInt(headers.get("content-length"));
            } catch (NumberFormatException e) {
                throw new HttpError(400, "bad_content_length", "invalid Content-Length");
            }
            if (contentLength < 0) throw new HttpError(400, "bad_content_length", "negative Content-Length");
            if (contentLength > MAX_BODY_BYTES) throw new HttpError(413, "body_too_large", "request body exceeds 64 KiB limit");
        }
        byte[] body = new byte[contentLength];
        int off = 0;
        while (off < contentLength) {
            int n = in.read(body, off, contentLength - off);
            if (n < 0) throw new HttpError(400, "incomplete_body", "connection ended during body");
            off += n;
        }
        return new Request(method, path, headers, body);
    }

    private boolean authorized(Request req) {
        String auth = req.headers.get("authorization");
        if (auth == null || !auth.startsWith("Bearer ")) return false;
        byte[] provided = auth.substring(7).getBytes(StandardCharsets.UTF_8);
        byte[] expected = token.getBytes(StandardCharsets.UTF_8);
        return MessageDigest.isEqual(provided, expected);
    }

    private Response route(Request req) {
        try {
            String path = req.path;
            if (req.method.equals("GET")) {
                switch (path) {
                    case "/status": return json(200, runtime.statusJson());
                    case "/hardware": return json(200, runtime.hardwareJson());
                    case "/metrics": return json(200, runtime.metricsJson());
                    case "/rendering": return json(200, runtime.renderingJson());
                    case "/voxy": return json(200, runtime.voxyJson());
                    case "/voxy/depth": return json(200, runtime.callOnClientThread(VoxyInspector::depthReadback, 8000));
                    case "/errors": return json(200, runtime.errorsJson());
                    case "/passes": return json(200, runtime.passesStatusJson());
                    default:
                        if (path.startsWith("/jobs/")) {
                            String rest = path.substring("/jobs/".length());
                            if (rest.endsWith("/passes")) {
                                String passJobId = rest.substring(0, rest.length() - "/passes".length());
                                if (!JOB_ID.matcher(passJobId).matches()) throw new IllegalArgumentException("invalid job id");
                                JsonObject passes = runtime.jobPassesJson(passJobId);
                                if (passes == null) return json(404, errorBody("not_found", "unknown job id"));
                                return json(200, passes);
                            }
                            if (!JOB_ID.matcher(rest).matches()) throw new IllegalArgumentException("invalid job id");
                            JsonObject job = runtime.jobJson(rest);
                            if (job == null) return json(404, errorBody("not_found", "unknown job id"));
                            return json(200, job);
                        }
                        return json(404, errorBody("not_found", "unknown endpoint"));
                }
            }
            // POST
            JsonObject body = parseBody(req.body);
            switch (path) {
                case "/camera/set": {
                    JsonObject result = runtime.callOnClientThread(() -> GameControl.applyCamera(MinecraftHolder.MC(), body), 4000);
                    return json(200, result);
                }
                case "/world/state": {
                    JsonObject result = runtime.callOnClientThread(() -> GameControl.applyWorldState(MinecraftHolder.MC(), body), 4000);
                    return json(200, result);
                }
                case "/world/load": {
                    JsonObject result = runtime.callOnClientThread(() -> GameControl.loadWorld(MinecraftHolder.MC(), body), 4000);
                    return json(result.has("already_loaded") ? 200 : 202, result);
                }
                case "/benchmark/start": {
                    JsonObject result = runtime.callOnClientThread(() -> BenchmarkManager.start(MinecraftHolder.MC(), body), 5000);
                    return json(202, result);
                }
                case "/benchmark/stop": {
                    JsonObject result = runtime.callOnClientThread(BenchmarkManager::stop, 5000);
                    return json(202, result);
                }
                case "/screenshot": {
                    JsonObject result = GameControl.takeScreenshot(MinecraftHolder.MC(), body);
                    return json(200, result);
                }
                case "/framebuffer/capture": {
                    String name = body.has("name") ? body.get("name").getAsString() : null;
                    boolean includeDepth = body.has("include_depth") && body.get("include_depth").getAsBoolean();
                    FramebufferCapture.Result result = FramebufferCapture.request(name, includeDepth);
                    return json(200, FramebufferCapture.resultJson(result, body));
                }
                case "/game/quit": {
                    JsonObject result = new JsonObject();
                    result.addProperty("accepted", true);
                    result.addProperty("note", "graceful Minecraft stop scheduled; connection may close");
                    Response r = json(202, result);
                    r.afterSend = () -> GameControl.scheduleQuit(MinecraftHolder.MC());
                    return r;
                }
                default:
                    return json(404, errorBody("not_found", "unknown endpoint"));
            }
        } catch (HttpError e) {
            return json(e.status, errorBody(e.code, e.getMessage()));
        } catch (IllegalArgumentException e) {
            return json(400, errorBody("bad_request", safeMessage(e)));
        } catch (IllegalStateException e) {
            return json(409, errorBody("conflict", safeMessage(e)));
        } catch (Exception e) {
            Throwable cause = e.getCause() != null ? e.getCause() : e;
            if (cause instanceof IllegalArgumentException) return json(400, errorBody("bad_request", safeMessage(cause)));
            if (cause instanceof IllegalStateException) return json(409, errorBody("conflict", safeMessage(cause)));
            runtime.errors().add("http/" + req.path, cause.getClass().getSimpleName() + ": " + safeMessage(cause));
            return json(500, errorBody("internal_error", cause.getClass().getSimpleName() + ": " + safeMessage(cause)));
        }
    }

    private static JsonObject parseBody(byte[] bytes) {
        if (bytes.length == 0) return new JsonObject();
        try {
            JsonElement el = JsonParser.parseString(new String(bytes, StandardCharsets.UTF_8));
            if (el == null || !el.isJsonObject()) throw new IllegalArgumentException("request body must be a JSON object");
            return el.getAsJsonObject();
        } catch (IllegalArgumentException e) {
            throw e;
        } catch (Throwable t) {
            throw new IllegalArgumentException("invalid JSON body");
        }
    }

    private JsonObject errorBody(String code, String message) {
        JsonObject o = new JsonObject();
        o.addProperty("ok", false);
        JsonObject err = new JsonObject();
        err.addProperty("code", code);
        err.addProperty("message", message == null ? code : message);
        o.add("error", err);
        return o;
    }

    private static String safeMessage(Throwable t) {
        String m = t.getMessage();
        if (m == null) return t.getClass().getSimpleName();
        return m.length() > 500 ? m.substring(0, 500) : m;
    }

    private Response json(int status, JsonObject body) {
        return new Response(status, body, null);
    }

    private void writeResponse(OutputStream out, int status, JsonObject body, Runnable afterSend) throws IOException {
        runtime.decorate(body, status < 400);
        byte[] payload = body.toString().getBytes(StandardCharsets.UTF_8);
        String headers = "HTTP/1.1 " + status + " " + reason(status) + "\r\n" +
                "Content-Type: application/json; charset=utf-8\r\n" +
                "Content-Length: " + payload.length + "\r\n" +
                "Cache-Control: no-store\r\n" +
                "Connection: close\r\n" +
                "X-Content-Type-Options: nosniff\r\n\r\n";
        out.write(headers.getBytes(StandardCharsets.ISO_8859_1));
        out.write(payload);
        out.flush();
        if (afterSend != null) afterSend.run();
    }

    private static String reason(int status) {
        return switch (status) {
            case 200 -> "OK";
            case 202 -> "Accepted";
            case 400 -> "Bad Request";
            case 401 -> "Unauthorized";
            case 404 -> "Not Found";
            case 405 -> "Method Not Allowed";
            case 409 -> "Conflict";
            case 413 -> "Payload Too Large";
            case 431 -> "Request Header Fields Too Large";
            default -> status >= 500 ? "Internal Server Error" : "Error";
        };
    }

    private record Request(String method, String path, Map<String, String> headers, byte[] body) {}

    private static final class Response {
        final int status;
        final JsonObject body;
        Runnable afterSend;
        Response(int status, JsonObject body, Runnable afterSend) {
            this.status = status;
            this.body = body;
            this.afterSend = afterSend;
        }
    }

    private static final class HttpError extends Exception {
        final int status;
        final String code;
        HttpError(int status, String code, String message) {
            super(message);
            this.status = status;
            this.code = code;
        }
    }

    /** Lazy accessor kept separate so class initialization order is simple. */
    static final class MinecraftHolder {
        private MinecraftHolder() {}
        static net.minecraft.client.Minecraft MC() {
            return net.minecraft.client.Minecraft.getInstance();
        }
    }
}
