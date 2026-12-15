# OpenGL Interception

## Loading model

Minecraft's LWJGL 3.4.1 `org.lwjgl.opengl.GL` class uses
`Configuration.OPENGL_LIBRARY_NAME` (`-Dorg.lwjgl.opengl.libname`) to select the
library that supplies OpenGL/WGL entry points. `Library.loadNative` treats an
absolute path as METHOD 1 and loads it directly. The resulting `SharedLibrary`
is queried for `wglGetProcAddress`; every capability lookup calls that pointer
first and falls back to `GetProcAddress` on the same library handle.

ArcGL therefore builds a small native DLL (`arcgl_gl.dll`) that exports:

- `wglGetProcAddress` and `wglGetDefaultProcAddress`;
- WGL 1.1 functions LWJGL may resolve by name (`wglCreateContext`,
  `wglDeleteContext`, `wglMakeCurrent`, `wglGetCurrentContext`, `wglGetCurrentDC`,
  `wglShareLists`, `wglCopyContext`, pixel-format helpers and swap helpers).

Our `wglGetProcAddress(name)` does the following:

1. Resolve the real function from the genuine system32 `opengl32.dll`:
   first via the real `wglGetProcAddress`, treating `1,2,3,-1/NULL` as invalid,
   then via `GetProcAddress(realOpengl32, name)` for GL 1.1/WGL 1.1 exports.
2. If a compatibility wrapper is configured for `name`, return it (with
   fallback to real if the real pointer is missing).
3. Otherwise return the real pointer unchanged.

For non-intercepted names the wrapper never fabricates behavior and does not
consume GL errors. Unknown names resolve exactly as the driver resolves them.

## Why not replace `opengl32.dll`?

Replacing or shadowing `opengl32.dll` risks system-wide behavior changes,
complicates loading the genuine DLL (same base name recursion), and interacts
unpredictably with other applications. LWJGL's documented provider override
achieves the same target-app coverage with a per-instance JVM argument, so it is
preferred. If another integration needs a full `opengl32.dll` export surface,
generated trampoline exports can be added later without changing the wrapper
core.

## GLFW and context ownership

GLFW (used by Minecraft for window/context creation) continues to call the
system WGL to create the OpenGL context. ArcGL's WGL exports forward those
calls to the same genuine system32 `opengl32.dll`. LWJGL then obtains function
pointers through ArcGL and calls those pointers for rendering. This hybrid
keeps context creation untouched while intercepting the rendering API surface.

## Error and state preservation

- ArcGL never calls `glGetError()` on the application's behalf during normal
  interception; that would consume the application's errors.
- Query calls used by a workaround (`glIsFramebuffer`, `glGetIntegerv`) do not
  generate errors for valid enumerants/names and do not clear existing errors.
- Any GL command substitution must preserve bindings, masks, scissor, viewport,
  draw/read buffers and return values; tested in `tests/`.
- Safe mode returns real pointers for every name and resolves no wrappers.
