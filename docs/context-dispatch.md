# Context Dispatch and Lifecycle

ArcGL intercepts name-based GL/WGL lookups in `arcgl_gl.dll` (loaded through
LWJGL `-Dorg.lwjgl.opengl.libname`). The genuine driver entry points are
context-dependent and must never be stored in process-global variables.

## Problem in the previous layout

Previously the real pointers for `glClearNamedFramebuffer*` and
`glMultiDrawElementsIndirectCount*` were captured in global atomics by
`wglGetProcAddress`, the framebuffer fallback helpers used a process-wide
`std::once_flag`, and `currentHardwareInfo()` cached a `thread_local HGLRC`
plus profile. That is unsafe when:

- two contexts with different ICD dispatch tables are used;
- a context is deleted and a new context reuses the same `HGLRC` value;
- the first lookup happens without a current context;
- the first hardware query/call happens on the wrong context;
- the dispatch log is touched from multiple threads.

## Architecture

`src/interception/context_dispatch.{h,cpp}` implements
`ContextDispatchManager`. Each context lifetime is identified by
`(HGLRC, generation)` and owns an immutable `ContextDispatchTable` published
through `std::shared_ptr<const ContextDispatchTable>`.

Each table contains:

- real per-context pointers for `glClearNamedFramebufferfv/iv/fi`;
- separate real pointers for `glMultiDrawElementsIndirectCountARB` and the
  core alias `glMultiDrawElementsIndirectCount` (never merged);
- fallback `ClearDriverApi` pointers (`glIsFramebuffer`, `glGetIntegerv`,
  `glBindFramebuffer`, `glClearBufferfv/iv/fi`) and a `ready` flag;
- lifecycle extension pointers (`wglCreateContextAttribsARB`,
  `wglMakeContextCurrentARB`, `wglMakeContextCurrentEXT`);
- the hardware profile probed from `glGetString` on that context.

Resolution happens lazily on the first call for a context using the genuine
trusted System32 runtime (sentinel values `0,1,2,3,-1` are normalized to null).
No global table is mutated when a name is dispatched.

### Hot path

1. A wrapper obtains the current context's snapshot through
   `acquireCurrentDispatchTable()` (adapter API, see below).
2. The manager calls the cached genuine System32 `wglGetCurrentContext` export.
   No mutex and no `GetProcAddress` are used on this path.
3. A thread-local snapshot is validated against `(manager instance, HGLRC,
   atomic mutation epoch)`. On a hit the immutable table is returned directly.
4. Only a miss, a context switch, or an epoch change takes the manager mutex and
   looks up/builds the table.
5. The wrapper calls the genuine pointer from that table for the current
   context.

Stable System32 exports (`wglGetProcAddress`, `wglGetDefaultProcAddress`,
`wglGetCurrentContext`, `wglCreateContext`, `wglDeleteContext`,
`wglMakeCurrent` and the proxied WGL 1.1 exports) are cached separately at
loader load/first use; they are never mixed with context-dependent GL pointers.

### Lifecycle observation

Observed transitions notify `ContextDispatchManager` **only after the genuine
operation succeeds**:

- `wglCreateContext`, `wglCreateLayerContext`, `wglDeleteContext`,
  `wglMakeCurrent` (core `arcgl_gl.dll` exports and, when resolved through
  `wglGetProcAddress`, lifecycle forwarding wrappers);
- `wglCreateContextAttribsARB` (creates context on success);
- `wglMakeContextCurrentARB` / `wglMakeContextCurrentEXT` (switches context).

Effects:

- **Create**: invalidates any stale entry for that handle value, allocates a new
  monotonic generation, bumps the epoch.
- **Delete (success)**: erases the table and generation, invalidating the
  per-context hardware profile, bumps the epoch. A recreated handle receives a
  new generation and all genuine pointers and hardware are re-resolved.
- **MakeCurrent (success)**: bumps the epoch so every thread revalidates its
  handle instead of reusing an old snapshot.
- **Failed calls**: `false`/`nullptr` results do nothing. They never invalidate a
  valid table, generation or hardware cache.
- **No current context**: lookups return null and never create or poison an
  entry, so a later valid context resolves normally.

ArcGL never calls `wglMakeCurrent` internally to probe or switch contexts; it
only queries the genuine current context.

### What ArcGL cannot observe

GLFW creates and switches contexts by loading `%SystemRoot%\System32\opengl32.dll`
directly (or uses its own imported WGL functions). Those calls bypass
`arcgl_gl.dll`'s exports, so ArcGL cannot observe their create/delete/make-current
events. ArcGL still detects the resulting current context because every wrapper
queries `wglGetCurrentContext`; a switch to a different `HGLRC` selects that
context's table. The residual limitation is an **unobserved delete followed by
handle reuse with the exact same `HGLRC` value** (and without any observed
lifecycle notification): identity alone cannot distinguish it. Observed destroys
and observed creates invalidate the table generation and hardware profile as
described above. Documentation and tests distinguish these cases; provider
loading via ArcGL is required for full lifecycle observation. Likewise, a
caller that resolves `wglGetProcAddress` by name receives the genuine System32
export unchanged; LWJGL obtains the provider's `wglGetProcAddress` from the
`arcgl_gl.dll` export directly.

## Wrapper behavior without a compatible target

A wrapper pointer returned for context A can be invoked later without a current
context, or with a current context B where that entry point does not exist
(for example a legacy GL 1.1 context, or a sentinel/null genuine result).

ArcGL does **not** fall back to a stale pointer from another context and does
not silently call nothing for a valid call:

- When a compatible current context and genuine entry exist, the genuine
  function is always invoked (state/error semantics are unchanged).
- When there is no current context or the current context's table has no genuine
  entry, void-returning wrappers (`glClearNamedFramebuffer*`,
  `glMultiDrawElementsIndirectCount*`) fail safely as a no-op: they do not touch
  GL state, do not consume GL errors, and increment
  `context_dispatch_unresolved_calls` in the profiler snapshot. Lifecycle
  wrappers log once and return their WGL failure result (`nullptr`/`FALSE`).
  Core `wglCreateContext`/`wglDeleteContext`/`wglMakeCurrent` forwarding wrappers
  use cached System32 exports and work without a current context; extension
  lifecycle wrappers are table-backed and require a compatible current context.
- No synthetic function behavior or invented support is provided.

## Safe mode and aliases

- `safe_mode=1`: `wglGetProcAddress` returns the normalized genuine pointer for
  every name and never returns a wrapper. Core WGL exports still forward to the
  genuine System32 exports; no experimental behavior is applied.
- ARB and core indirect-count names are distinct table fields and distinct
  wrappers; `glMultiDrawElementsIndirectCountARB` never uses the core pointer
  and vice versa.
- All wrapper and WGL export prototypes keep `APIENTRY`/`WINAPI` x64 ABI.

## `wglGetProcAddress` vs `wglGetDefaultProcAddress`

- `wglGetProcAddress(name)` follows the genuine system resolver first
  (`wglGetProcAddress` on System32, then `GetProcAddress` on System32 for GL/WGL
  1.1 names), normalizes sentinel values to null, then applies wrapper selection
  for the exact wrapped names only. Unknown/unwrapped names are returned
  unchanged. Legacy names are not blindly wrapped: only the lifecycle forwarding
  names with matching signatures are observed.
- `wglGetDefaultProcAddress(name)` is intentionally **never wrapped** and never
  routed through context tables: it exposes the default/system implementation,
  not the application's ICD dispatch surface. ArcGL calls the genuine System32
  `wglGetDefaultProcAddress` first and preserves the existing fallback to the
  genuine System32 export for legacy names. On the local Windows 11 build 26300
  runtime, the genuine `wglGetDefaultProcAddress` returned null for all tested
  legacy, extension and unknown names both without and with a current context;
  ArcGL therefore returns the genuine legacy export on fallback, returns null
  for extension names such as `glClearNamedFramebufferfv`, and never returns an
  ArcGL wrapper.

## Adapter API for compatibility/draw wrappers

Header: `src/interception/context_dispatch.h`.

```cpp
std::shared_ptr<const ContextDispatchTable> acquireCurrentDispatchTable();
```

`compatibility/framebuffer_clear.cpp` uses `table->clear_named_fv/iv/fi`,
`table->clear_driver`, and `table->hardware`. `draw/indirect.cpp` uses
`table->multi_draw_count_arb` and `table->multi_draw_count_core`. The clear
policy logic in `compatibility/clear_policy.*` is unchanged (owned separately);
the adapter only changes where genuine pointers and hardware come from.

## Tests

- `tests/unit_tests.cpp`: fake per-context resolvers with deliberately different
  pointers; context switching; snapshot isolation; handle-reuse generation
  checks; observed-destroy hardware invalidation; failed create/delete/make-current
  does not invalidate; sentinel and missing entry points; no-current lookup not
  poisoning; ARB vs core aliases; safe mode genuine pointer identity; no
  recursive wrapper; concurrent threads with independent fake contexts.
- `tests/proxy_selftest.cpp` (real hardware, skips with exit 77 without a
  hardware GL 3.3 context): legacy + modern WGL contexts, no-current then valid
  lookup, two contexts/switches, non-shared/share-group isolation, shared
  context if supported, concurrent independent contexts on worker threads,
  delete/recreate, lifecycle wrapper pointer selection, default-proc behavior,
  and safe-mode genuine pointer identity.
