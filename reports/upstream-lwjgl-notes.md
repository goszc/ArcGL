# Upstream LWJGL Notes

_Last verified: 2026-12-15 UTC against GitHub releases/tags/commits and raw
sources at tag `3.4.3` and `master`, plus local 3.4.1 native library and lab
launch logs._

## Conclusion

**No LWJGL upstream issue or pull request is required at this time.** The
driver defect reproduced through Voxy
(`nglClearNamedFramebufferfv` on Intel Windows) is an Intel OpenGL ICD bug; LWJGL
only resolves and forwards function pointers. The application-local provider
override (`org.lwjgl.opengl.libname`) is a documented LWJGL feature, works with
the installed 3.4.1 in Minecraft 26.2, and needed no LWJGL changes. Nothing has
been posted upstream; any future public contact requires owner approval.

## What was verified

### Installed version and behavior

- Minecraft 26.2 on the ArcGL lab instance reports backend
  `LWJGL version 3.4.1-snapshot` and uses LWJGL 3.4.1.
- Launching `ArcGL Lab` with
  `-Dorg.lwjgl.opengl.libname=C:\Projetos\ArcGL\build\diag\arcgl_gl.dll`
  loads the ArcGL provider DLL. Local logs (`build/diag/arcgl.log`) show the
  provider loaded, hardware `Intel(R) Arc(TM) B580 Graphics`,
  GL `3.3.0 - Build 32.0.101.8991`, `driver="32.0.101.8991"` and
  `verifiedFramebufferProfile=true`; no software/GDI fallback was observed.
- GLFW still creates the WGL context through the system OpenGL runtime
  (`opengl32.dll`); LWJGL's GL calls and extension function lookups go through
  the provider library because the provider exports `wglGetProcAddress` and the
  WGL/GL 1.1 entry points LWJGL needs. ArcGL resolves the genuine System32
  `opengl32.dll` by absolute path and forwards unknown functions.
- The local `lwjgl_opengl.dll` (359,936 bytes from
  `lwjgl-opengl-natives-windows-3.4.1.jar`) imports only `KERNEL32.dll`
  (`GetProcAddress`, `LoadLibraryExW`) and exports JNI stubs such as
  `WGL_nwglGetProcAddress`, `GL45C_nglClearNamedFramebufferfv__IIIJ`, and
  `GL45C_glClearNamedFramebufferfi`.

### LWJGL source verification (tag 3.4.3 and master)

Checked raw sources:
- `modules/lwjgl/opengl/src/main/java/org/lwjgl/opengl/GL.java`
- `modules/lwjgl/core/src/main/java/org/lwjgl/system/Library.java`
- `modules/lwjgl/core/src/main/java/org/lwjgl/system/Configuration.java`

Findings (identical shape in 3.4.3 and master):

1. `GL.loadNative()` calls
   `Library.loadNative(GL.class, "org.lwjgl.opengl",
   Configuration.OPENGL_LIBRARY_NAME, Configuration.OPENGL_LIBRARY_NAME_DEFAULTS())`.
   `Configuration.OPENGL_LIBRARY_NAME` is the system property
   `org.lwjgl.opengl.libname` (documented as "Similar to LIBRARY_NAME for the
   OpenGL library"). `org.lwjgl.opengl.explicitInit` is the separate explicit
   init property.
2. `Library.loadNative` METHOD 1 checks `Paths.get(name).isAbsolute()` and, for
   an absolute path, calls `apiCreateLibrary(name)` (`LoadLibrary` on Windows)
   directly. No LWJGL library-path search or hash check is applied to the
   provider path.
3. In `GL.create(SharedLibrary)`, the Windows branch resolves
   `GetProcAddress = library.getFunctionAddress("wglGetProcAddress")` from the
   loaded library. Its `SharedLibrary.Delegate.getFunctionAddress` calls that
   `wglGetProcAddress` first; if it returns NULL, it falls back to
   `library.getFunctionAddress(functionName)` (i.e. `GetProcAddress` on the
   same provider handle). Core GL 1.1/WGL names are therefore exported by the
   provider and resolved by the fallback, while extension names come from the
   provider's `wglGetProcAddress`.
4. `GL.create()` catches `Throwable` from `loadNative()` and then tries
   EGL/OSMesa fallbacks. If `org.lwjgl.opengl.libname` points to a missing or
   unloadable DLL, the thrown loader error is swallowed (with an `apiLog`
   message when debug logging is on) and the user can end up with the generic
   `There is no OpenGL context management API available.` instead of the
   original cause.

### Releases and activity

- Latest release: **LWJGL 3.4.3**, published 2026-08-23T21:31:07Z (tag commit
  `30fac9b95f`). Also 3.4.2 (2026-07-13, `32593afe25`), 3.4.1 (2026-02-03,
  `b800ccffab`), 3.4.0 (2026-01-18, `2edd24d6db`).
- `master` commits: version bump to 3.5.0 on 2026-09-01 (`7e99ad9317`);
  through 2026-09-02 commits are Vulkan/bgfx/harfbuzz/mimalloc/spng/OpenCL
  updates and core library-path hardening (`harden getLibraryPath fallback`,
  `avoid dlopen in dl_iterate_phdr callback`, macOS path fixes, deadlock fix
  when resolving library path, DEBUG-only lookup perf). No 3.5.0 release yet;
  GL provider loading logic is unchanged on master.
- Release notes 3.4.2: OpenGL binding change is only "Added missing APPLE
  extensions (#1105)". 3.4.2 also changes the default memory backend on JDK 25+
  to FFM downcalls/upcalls, which does not affect the provider-loading path
  used here. 3.4.3 notes cover bgfx/glfw/harfbuzz/KTX/libffi/lmdb/mimalloc/
  OpenXR/rpmalloc/SDL/Shaderc/Vulkan and core fixes (including handling of
  `long` arguments in runtime-generated downcalls); no relevant OpenGL loader
  behavior change.
- GitHub issue search for `OPENGL_LIBRARY_NAME` returned 0 issues; search for
  `libname opengl` returned unrelated reports (no known defect around using an
  absolute provider path).

## Optional upstream suggestions (notes only — do not file without approval)

1. **Diagnostics improvement (core):** when an explicit
   `org.lwjgl.opengl.libname` path fails to load, propagate or clearly log that
   original `UnsatisfiedLinkError` instead of silently falling through to
   EGL/OSMesa and eventually reporting "There is no OpenGL context management
   API available." This is a quality-of-diagnostics enhancement only; our
   current workflow works because ArcGL logs are checked and debug logging can
   reveal the loader message. Not a blocker, not filed.
2. **Not an LWJGL bug:** the DSA named-clear no-op must be reported to Intel
   (see `reports/upstream-intel-issue-draft.md`), not LWJGL. Voxy's use of
   `ARBDirectStateAccess.nglClearNamedFramebufferfv` via LWJGL is valid.
3. **Future Minecraft/LWJGL updates:** if Minecraft later ships LWJGL 3.4.2+ /
   3.5.x (FFM backend on Java 25+), re-verify the `libname` override and our
   provider DLL under that build. No upstream request needed for 3.4.1; note
   for ArcGL's own future compatibility testing.

## References

- LWJGL repository: https://github.com/LWJGL/lwjgl3
- Release 3.4.3: https://github.com/LWJGL/lwjgl3/releases/tag/3.4.3
- `GL.java` at 3.4.3:
  https://github.com/LWJGL/lwjgl3/blob/3.4.3/modules/lwjgl/opengl/src/main/java/org/lwjgl/opengl/GL.java
- `Library.java` at 3.4.3:
  https://github.com/LWJGL/lwjgl3/blob/3.4.3/modules/lwjgl/core/src/main/java/org/lwjgl/system/Library.java
- `Configuration.java` at 3.4.3:
  https://github.com/LWJGL/lwjgl3/blob/3.4.3/modules/lwjgl/core/src/main/java/org/lwjgl/system/Configuration.java
- LWJGL 3.4.1 native jar inspection: local notes in `reports/research.md`
  Section 4 and extracted DLL under git-ignored/local `reports/local/lwjgl/`.
