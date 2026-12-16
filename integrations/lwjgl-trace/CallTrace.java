package dev.arcgl.trace;

import java.lang.classfile.ClassFile;
import java.lang.classfile.ClassTransform;
import java.lang.classfile.Opcode;
import java.lang.classfile.instruction.InvokeInstruction;
import java.lang.constant.ClassDesc;
import java.lang.constant.MethodTypeDesc;
import java.lang.instrument.ClassFileTransformer;
import java.lang.instrument.Instrumentation;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.ProtectionDomain;
import java.util.Arrays;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.regex.Pattern;

/** Optional JDK 25 agent. Instruments caller bytecode, never replaces a GL invocation. */
public final class CallTrace implements ClassFileTransformer {
    private static final Pattern CALLS = Pattern.compile(
        "gl(MultiDraw.*|Draw.*|DispatchCompute.*|MemoryBarrier.*|ClientWaitSync|WaitSync|FenceSync|"
      + "Map.*Buffer.*|NamedBufferSubData|BufferSubData|GetQueryObject.*|QueryCounter|UseProgram|"
      + "BindBuffer.*|BindVertexArray|BindTexture.*|CompileShader|LinkProgram|TexStorage.*|TextureStorage.*)");
    private static final String[] PREFIXES = System.getProperty("arcgl.trace.packages", "")
        .replace('.', '/').split(",");
    private static final String THREAD = System.getProperty("arcgl.trace.thread", "Render thread");
    private static final int MAX = 2_000_000;
    private static final long[] starts = new long[MAX], durations = new long[MAX];
    private static final String[] sites = new String[MAX];
    private static final AtomicInteger failures = new AtomicInteger();
    private static volatile Thread owner;
    private static volatile int count;
    private static int dropped;
    private static long start;

    public static void premain(String args, Instrumentation instrumentation) {
        if (Arrays.stream(PREFIXES).anyMatch(String::isBlank)) return;
        Runtime.getRuntime().addShutdownHook(new Thread(CallTrace::write, "ArcGL export"));
        instrumentation.addTransformer(new CallTrace());
    }

    @Override
    public byte[] transform(ClassLoader loader, String name, Class<?> type,
                            ProtectionDomain domain, byte[] bytes) {
        if (name == null || name.startsWith("dev/arcgl/trace/") || name.startsWith("org/lwjgl/")) return null;
        boolean selected = false;
        for (String prefix : PREFIXES) if (name.startsWith(prefix)) selected = true;
        if (!selected) return null;
        try {
            var cf = ClassFile.of();
            var model = cf.parse(bytes);
            if (java.util.stream.StreamSupport.stream(model.constantPool().spliterator(), false).noneMatch(e -> e instanceof java.lang.classfile.constantpool.ClassEntry ce && ce.asInternalName().startsWith("org/lwjgl/opengl/"))) return null;
            var trace = ClassDesc.of("dev.arcgl.trace.CallTrace");
            boolean[] changed = {false};
            byte[] result = cf.transformClass(model, ClassTransform.transformingMethodBodies((builder, element) -> {
                if (element instanceof InvokeInstruction call && call.opcode() == Opcode.INVOKESTATIC
                        && call.owner().asInternalName().startsWith("org/lwjgl/opengl/")
                        && CALLS.matcher(call.name().stringValue()).matches()) {
                    changed[0] = true;
                    String site = name + "," + call.name().stringValue();
                    builder.invokestatic(trace, "begin", MethodTypeDesc.ofDescriptor("()V"));
                    builder.with(element);
                    builder.ldc(site).invokestatic(trace, "end", MethodTypeDesc.ofDescriptor("(Ljava/lang/String;)V"));
                } else {
                    builder.with(element);
                }
            }));
            return changed[0] ? result : null;
        } catch (RuntimeException ex) {
            System.err.println("ArcGL trace skipped " + name + " " + ex);
            failures.incrementAndGet();
            return null;
        }
    }

    public static void begin() {
        Thread current = Thread.currentThread();
        if (owner == null && THREAD.equals(current.getName())) {
            synchronized (CallTrace.class) {
                if (owner == null) owner = current;
            }
        }
        if (owner == current) start = System.nanoTime();
    }

    public static void end(String site) {
        if (owner != Thread.currentThread()) return;
        long elapsed = System.nanoTime() - start;
        int i = count;
        if (i >= MAX) {
            dropped++;
            return;
        }
        starts[i] = start;
        durations[i] = elapsed;
        sites[i] = site;
        count = i + 1;
    }

    private static void write() {
        Path dir = Path.of("arcgl-passes");
        try {
            Files.createDirectories(dir);
            Path path = dir.resolve("calls-" + ProcessHandle.current().pid() + ".csv");
            try (var out = Files.newBufferedWriter(path)) {
                int n = count;
                out.write("# count=" + n + " dropped=" + dropped + " transform_errors=" + failures.get() + "\n");
                out.write("start_ns,wall_ns,caller,api\n");
                for (int i = 0; i < n; i++) {
                    out.write(starts[i] + "," + durations[i] + "," + sites[i] + "\n");
                }
            }
        } catch (Exception ex) {
            System.err.println("ArcGL call export failed: " + ex.getClass().getSimpleName());
        }
    }
}
