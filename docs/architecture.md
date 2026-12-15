# Architecture

ArcGL is an application-local native OpenGL interception and compatibility layer
for Windows x64. It sits between the application's GL function lookup and the
genuine Windows/Intel OpenGL runtime.

```mermaid
flowchart TD
    subgraph Game[JVM process: isolated Prism lab instance]
        MC[Minecraft 26.2 / Fabric] --> MOD[Voxy + Sodium + Iris]
        MOD --> LWJGL[LWJGL 3.4.1<br/>org.lwjgl.opengl.libname]
        LWJGL -->|wglGetProcAddress + GetProcAddress| PROXY[arcgl_gl.dll]
        PROXY --> CFG[arcgl.cfg + ARCGL_* env]
        PROXY --> HW[hardware profile<br/>Intel B580 / driver allowlist]
        PROXY --> COMPAT[compatibility modules]
        COMPAT --> FBC[Depth clear workaround]
        COMPAT --> IND[Indirect draw analysis/workaround]
        PROXY --> PROF[optional buffered profiler]
    end
    PROXY -->|LoadLibraryExW absolute trusted path| SYSOP[Genuine C:\Windows\System32\opengl32.dll]
    SYSOP --> ICD[Official Intel OpenGL ICD]
    ICD --> B580[Intel Arc B580]
```

## Design goals

1. **Native execution:** the official Intel OpenGL ICD does the rendering; no
   Vulkan/Zink/DirectX translation, no system DLL replacement, no kernel
   components and no registry changes.
2. **Application-local and reversible:** only an isolated Prism data directory
   is touched; the original instances, system files and driver remain unchanged.
3. **Fail open / safe by default:** unrecognized hardware, drivers, function
   pointers or config states pass through unchanged. Unknown names return the
   genuine driver's result. Invalid `wglGetProcAddress` sentinel values
   (`1,2,3,-1`) are normalized to null before fallback/return.
4. **Correctness before performance:** each optimization is independent, off by
   default unless verified, and validated for state, error and visual semantics.
5. **Evidence-tied results:** measurements record commit SHA, GPU, driver,
   Windows, Java, game/mod versions, settings and raw local data.
6. **Low disabled overhead:** when interception is not enabled, wrappers either
   are not returned to the caller or immediately forward with one branch.

## Module layout

| Module | Responsibility |
|---|---|
| `src/core` | Config, logging, process lifetime, error handling, shared ABI types |
| `src/loader` | Trusted absolute-path load of genuine system32 `opengl32.dll`, real entry-point resolution |
| `src/interception` | Name-to-wrapper dispatch used by `wglGetProcAddress`; per-context immutable dispatch tables (`HGLRC` + generation), lifecycle hooks and real-pointer resolution |
| `src/wgl` | WGL core exports and `wglGetProcAddress` implementation |
| `src/state` | Context tracking and conservative state observation/shadow candidates |
| `src/draw` | Indirect draw analysis and optional indirect-count strategies |
| `src/shaders` | Shader/program binary cache research hooks (off by default) |
| `src/memory` | Buffer mapping/upload/pooling research hooks (no unsafe pooling) |
| `src/synchronization` | Fence/barrier instrumentation and validation helpers |
| `src/compatibility` | Verified workarounds such as the DSA depth-clear fallback |
| `src/profiling` | Opt-in atomic counters and buffered snapshots; no per-call disk I/O |
| `src/hardware` | Intel Battlemage/driver detection and flag gating |

## Runtime data flow for a wrapped clear

1. LWJGL resolves `glClearNamedFramebufferfv` once during `GL.createCapabilities()`.
2. ArcGL's `wglGetProcAddress` returns our wrapper only when the workaround flag is
   permitted and the genuine driver resolves the original function; safe mode
   always returns the genuine pointer. No real pointer is stored globally by
   the lookup.
3. On each call, the wrapper obtains the current context's immutable
   `ContextDispatchTable` snapshot through `acquireCurrentDispatchTable()`
   (`src/interception/context_dispatch.h`: HGLRC identity + generation,
   thread-local snapshot validated by an atomic mutation epoch). It uses only
   that context's genuine clear pointer, clear-fallback driver API and hardware
   profile; there is no global mutex or `GetProcAddress` on the hit path.
4. The compatibility module decides conservatively:
   - pass-through if disabled / unknown hardware / target is 0 / target is the
     current draw FBO / target is not a framebuffer / buffer is not depth;
   - otherwise query draw binding, bind target, call `glClearBufferfv`, and
     restore the previous draw binding in all paths.
5. The real function pointer always comes from the genuine system32 module
   resolved for the current context; no recursive call into ArcGL can occur.
   Observed context create/delete/make-current transitions invalidate stale
   tables, generations and cached hardware profiles. See
   `docs/context-dispatch.md`.

## Interception path selection

Three approaches were evaluated:

1. **Application-local `opengl32.dll` beside the Java executable:** requires
   changing the runtime directory or relying on DLL search order, and complicates
   safe loading of the genuine DLL with the same base name.
2. **LWJGL interception via `org.lwjgl.opengl.libname`:** documented LWJGL 3.4.1
   hook, accepts an absolute path, no runtime/system modification, and routes
   GL function lookup through our DLL's `wglGetProcAddress`. **Selected.**
3. **Fabric compatibility mod / Mixin into Voxy:** Voxy is all-rights-reserved
   and version-fragile; a mod would target one mod build. Kept only as a
   potential application-specific integration if a generic wrapper cannot safely
   infer command-buffer semantics (e.g. indirect draw optimization).

## Threading and contexts

WGL contexts are created by GLFW through the genuine system WGL; LWJGL calls
and GL function dispatch pass through ArcGL. Genuine GL entry points and the
hardware profile are stored in immutable per-context dispatch tables keyed by
`HGLRC` identity + generation, published through `std::shared_ptr` and cached
per thread against the current `HGLRC` and an atomic mutation epoch. Stable
System32 WGL exports are cached separately. Context lifecycle transitions
observed through ArcGL's core exports and lifecycle extension wrappers
(`wglCreateContext`, `wglCreateLayerContext`, `wglDeleteContext`,
`wglMakeCurrent`, `wglCreateContextAttribsARB`, `wglMakeContextCurrentARB/EXT`)
invalidate affected tables and profiles only on success; failed calls do not
modify state. GLFW may call System32 WGL directly, which ArcGL cannot observe;
see `docs/context-dispatch.md` for that limitation and the behavior of wrappers
invoked without a compatible current context. Operations that depend on current
bindings query the real driver unless a conservative per-context cache has been
proven complete. Shared resources between contexts remain owned by the driver;
ArcGL does not wrap object handles.
