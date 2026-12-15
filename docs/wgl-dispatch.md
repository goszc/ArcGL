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
WGL 1.1 names, ArcGL exports thin forwarding functions resolved lazily from the
system module. If resolution fails, functions return FALSE/null/0 consistent
with WGL failure results. `wglMakeCurrent` also updates ArcGL's thread-local
current context record after forwarding.

## Wrapped extension entry points

| Name | Wrapper | Default |
|---|---|---|
| `glClearNamedFramebufferfv` | Depth/stencil-clear fallback for DSA targets when enabled | auto off unless verified profile + flag |
| `glClearNamedFramebufferiv` | Stencil-clear fallback when enabled (same safety gate) | auto off unless verified profile + flag |
| `glClearNamedFramebufferfi` | Depth/stencil combined fallback when enabled | auto off unless verified profile + flag |
| `glClearNamedFramebufferuiv` | Pass-through (no defect reproduced for unsigned color) | off |
| `glMultiDrawElementsIndirectCountARB` | Instrumented; substitution only if semantics can be proven | off |

ArcGL is loaded once per process; real entry points are resolved lazily on the
render thread after a context is current. No per-call `LoadLibrary` or
`GetProcAddress` occurs on hot paths.
