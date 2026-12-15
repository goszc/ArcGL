# WGL Dispatch and Loader Details

## Trusted system loader

ArcGL locates the Windows directory with `GetSystemDirectoryW`, constructs
`<SystemDir>\opengl32.dll` and loads it with `LoadLibraryExW` using
`LOAD_LIBRARY_SEARCH_SYSTEM32` after resolving the absolute path. It then:

1. compares the loaded module's full path against the expected System32 path;
2. compares its base name against our own module to reject recursion;
3. resolves `wglGetProcAddress`, `wglGetDefaultProcAddress` and all proxied WGL
   entry points from that module only;
4. never uses a bare-name `LoadLibraryW("opengl32.dll")` for the real runtime.

If any step fails, WGL proxy exports fail with a clear `ERROR_MOD_NOT_FOUND`
and `wglGetProcAddress` returns null rather than silently loading something else.

## Sentinel values

`wglGetProcAddress` implementations are permitted to return small sentinel
values (`1`, `2`, `3`, `-1`) for unsupported functions on some ICDs. ArcGL
normalizes any pointer whose `intptr_t` value is 0, 1, 2, 3 or -1 to null before
falling back to `GetProcAddress` on the genuine module.

## WGL core exports

Because LWJGL's provider falls back to `GetProcAddress` on `arcgl_gl.dll` for
WGL 1.1 names, ArcGL exports thin forwarding functions resolved from the
genuine System32 module. Stable System32 exports are cached separately from
context-dependent GL pointers (`getExportCached` / dedicated cached lifecycle
exports); failures return FALSE/null/0 consistent with WGL failure results.
`wglCreateContext`, `wglCreateLayerContext`, `wglDeleteContext` and
`wglMakeCurrent` notify `ContextDispatchManager` only after the genuine call
succeeds. `wglMakeCurrent` never changes the application's current context
beyond forwarding the application's own request.

## Wrapped extension entry points

| Name | Wrapper | Default |
|---|---|---|
| `glClearNamedFramebufferfv` | Depth-clear fallback for DSA targets when enabled; real driver pointer resolved per current context | auto off unless verified profile + flag |
| `glClearNamedFramebufferiv` | Stencil-clear fallback when enabled (same safety gate) | auto off unless verified profile + flag |
| `glClearNamedFramebufferfi` | Depth/stencil combined fallback when enabled | auto off unless verified profile + flag |
| `glClearNamedFramebufferuiv` | Pass-through (no defect reproduced for unsigned color) | off |
| `glMultiDrawElementsIndirectCountARB` | Instrumented; ARB real pointer kept distinct from core; substitution only if semantics can be proven | off |
| `glMultiDrawElementsIndirectCount` | Instrumented core alias; separate real pointer from ARB | off |
| `wglCreateContextAttribsARB` | Lifecycle observer; forwards to current context's genuine extension pointer | non-safe mode |
| `wglMakeContextCurrentARB` / `wglMakeContextCurrentEXT` | Lifecycle observer when resolved; forwards genuine pointer | non-safe mode |

`wglGetDefaultProcAddress` never returns wrappers and is not routed through
context tables. ArcGL calls the genuine default proc first, then falls back to
the genuine System32 export for legacy names; extension names resolve to null.
See `docs/context-dispatch.md` for the measured Windows 11 behavior and details.

ArcGL is loaded once per process. Genuine GL entry points live in immutable
per-context dispatch tables keyed by `HGLRC` + generation and are resolved
lazily when that context first calls a wrapper; safe mode returns the genuine
pointers with no wrappers. No per-call `LoadLibrary`, global mutex or
`GetProcAddress` occurs on hot paths. GLFW may create/switch contexts through
System32 directly; those calls are not observed by ArcGL, although current
context switches are detected via the cached `wglGetCurrentContext` query. See
`docs/context-dispatch.md` for limitations and failure semantics (wrapped call
without compatible current context increments `context_dispatch_unresolved_calls`
and fails safely without calling a stale pointer).
