# LWJGL call-site tracing (diagnostics only)

JDK 25. Set JAVA_HOME, run ./integrations/lwjgl-trace/test.ps1. Add -javaagent:<absolute-path>/build/call-trace/arcgl-calls.jar and -Darcgl.trace.packages=<comma-separated-class-prefixes> to an isolated JVM with the frame CSV exporter from PR #27 enabled. The default thread name is Render thread. Omit the agent for rollback. Do not use this for clean performance comparisons.

The agent instruments selected invokestatic LWJGL calls in caller classes at load time. It preserves arguments and results, measures normal returns on the first matching thread, and assumes no nested instrumented calls. It records at most two million calls and exports at JVM shutdown. No argument capture, per-call disk access or GL state changes. Caller prefix coverage is partial. Counts are submissions, not generated commands. Use python tools/analyze_calls.py <frames.csv> <calls.csv> on files from one JVM only. The tool rejects incomplete traces and reports per-API wall times in ms. Numbered MDIC entries are invocation order within each frame. A CPU wall interval includes Java, scheduling, timer overhead and driver time.

## EXP-0011 | B580 static terrain

Two broad trace attempts had one transformation error each and were rejected. Restricted to the 23 observed caller classes from the Voxy rendering and diagnostics packages, the run completed with 950155 events across JVM lifetime, zero drops and zero transformation errors. Hidden 1280x720, same PR #21 DLL and PR #27 JAR, 5 s warmup after 15 s settle, 30 s measurement, pass timing every 16 frames without child markers. This is a high-overhead diagnostic run.

| API | Measured count | Mean wall ms |
|---|---:|---:|
| MDICountARB first | 3144 | 0.206527 |
| MDICountARB second | 3144 | 6.451269 |
| MDICountARB third | 3144 | 0.143911 |
| glMemoryBarrier | 128966 | 0.000086 |
| glFenceSync | 6288 | 0.107910 |
| glGetQueryObjecti | 12624 | 0.014481 |
| glGetQueryObjectui64 | 9448 | 0.000824 |
| glDispatchCompute | 12576 | 0.000407 |
| glDispatchComputeIndirect | 18864 | 0.011026 |
| glUseProgram | 53448 | 0.000118 |

No glClientWaitSync, glMapBufferRange or glNamedBufferSubData observed in this scope. The second submission was 6.409 ms on the 197 sampled frames vs temporal wall 6.420 ms, Pearson r=0.999995. Same-frame correlations of this submission wall with prior build GPU, opaque GPU and temporal GPU were 0.925, 0.749 and 0.430 respectively. Render thread CPU summed to 32.8% of total render wall (coarse JVM clock). The timing is consistent with prior GPU work delaying submission. Correlation cannot distinguish queue pressure, buffer reuse or internal driver synchronization. ETW scheduler stacks are still needed. No workaround justified.
