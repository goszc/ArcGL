# ArcGL Research Notes

_Last verified: 2026-12-15 UTC against live GitHub pages, APIs and local probes._

## 1. Voxy

- Repository: https://github.com/MCRcortex/voxy (default branch `dev`, latest observed commit `1db539c0`, 2026-12-09 "fix build again").
- **License:** `LICENSE.md` says `Copyright 2025 MCRcortex / All rights reserved. / Do not redistribute.`
  (GitHub API reports `NOASSERTION`). ArcGL must not copy, vendor, patch-repackage or redistribute Voxy code or JARs. A collaborator explicitly reminded users of this in issue #656. All ArcGL work uses independent implementations and observable behavior.
- Installed in the isolated candidate instance: `voxy-0.2.19-beta.jar` (12,662,161 bytes). `fabric.mod.json` and class inspection confirm Voxy 0.2.19-beta; `DepthFramebuffer.class` references `nglClearNamedFramebufferfv`, `nglClearNamedFramebufferiv` and `glBindFramebuffer`, but **not** `glClearBufferfv`.
- `DepthFramebuffer.clear(float)` on upstream `dev` (fetched read-only 2026-12-15) still calls only `nglClearNamedFramebufferfv(this.framebuffer.id, GL_DEPTH, 0, stack.nfloat(depth))`.
- WGL provider path: Voxy calls `org.lwjgl.opengl.ARBDirectStateAccess.nglClearNamedFramebufferfv` and `ARBIndirectParameters.nglMultiDrawElementsIndirectCountARB` through LWJGL.

### Issue #656 — invisible distant terrain / depth bounds all zero

- URL: https://github.com/MCRcortex/voxy/issues/656
- State: **OPEN** (reopened 2026-08-28), created 2026-08-24, updated 2026-11-22. Labels: none.
- Reporter/controlled-test author: `FFDVDGD`; maintainer: `MCRcortex`.
- Original environment: Windows 11 build 26200, B580, Intel driver `32.0.101.8974`, Minecraft 26.2, Fabric 0.19.3, Voxy 0.2.18-beta, Sodium 0.9.1, Iris absent, render distance 2 chunks.
- Observed: LOD data exists, MDIC commands are non-zero (`opaqueDrawCount: 41439`), but no distant terrain renders. Readback of 1920x991 depth targets shows all zeroes. Reverse-Z `quads.frag` compares `gl_FragCoord.z > depthTex` and discards all LOD fragments.
- Maintainer rejected the shader-bypass workaround (disabling chunk-bound culling) as incorrect and suspected a driver bug.
- Controlled A/B follow-up: `DepthFramebuffer.clear(1.0f)` using `glClearNamedFramebufferfv` returns with no GL error while depth stays zero. Replacing only that call with saved `GL_DRAW_FRAMEBUFFER_BINDING`, `glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo)`, `glClearBufferfv(GL_DEPTH, 0, &depth)`, then restoring the binding restored distant terrain without touching shaders. Reporter cites:
  - Intel community report: `glClearNamedFramebufferfv` has no effect, bind + `glClearBufferfv` works — https://community.intel.com/t5/Graphics/OpenGL-DSA-error-glClearNamedFramebufferfv-has-no-effect-in-4-5/td-p/1156802
  - Magnum workaround `intel-windows-broken-dsa-framebuffer-clear`: https://doc.magnum.graphics/magnum/opengl-workarounds.html
- Referenced commit `141a7a42e2e37bb053cd30470db252d48f4cd4c9` ("Fix Windows Intel depth framebuffer clears on Minecraft 26.3", 2026-11-25, author `pinetreee619-rgb`) is **not merged** into `dev` as observed; it ports the non-DSA fallback. ArcGL cannot redistribute that patch; our independent implementation lives on the native interception layer and can cover the installed JAR unchanged.
- **Local reproduction (driver 32.0.101.8991):** independent WGL probe confirms the bug on the current installed driver. It is triggered with **DSA-created immutable texture/FBO objects** (`glCreateTextures` + `glTextureStorage2D` + `glCreateFramebuffers` + `glNamedFramebufferTexture`) and `glClearNamedFramebufferfv` when the target FBO is not the current draw FBO. Classic mutable objects (`glGenTextures` + `glTexImage2D` + `glGenFramebuffers` + `glFramebufferTexture2D`) do not fail; named clear while target is bound also succeeds. Details: `EXPERIMENTS.md` EXP-0001, raw local JSON in `reports/local/probe_dsa_*.json`.
- Confidence: **confirmed** for native DSA depth case on driver 8991 and independent reporter evidence for Voxy #656; exact internal ICD mechanism unknown.
- Experiment: proxy-intercepted `glClearNamedFramebufferfv` with bind + `glClearBufferfv` + binding restoration on matching profile; validate Voxy distant terrain and GL state/error invariants.

### Issue #333 — poor performance on Arc dGPUs

- URL: https://github.com/MCRcortex/voxy/issues/333
- State: **OPEN**, created 2026-02-04, updated 2026-08-12. No labels.
- Reporter `djmrFunnyMan` reports 30 ms-class Voxy cost on B580 vs <0.2 ms on Ryzen iGPU (per IGCIT #1350), links spark profiles and crash/log attachments. Comment points to IGCIT #1350 and notes Intel asked maintainer to contact directly; later comment asks for updates.
- Confidence: performance symptom reported, root cause **unverified**; spark attribution to `nglMultiDrawElementsIndirectCountARB` may be misleading because of async GPU work (reporter acknowledges this).
- Experiment: native delayed timer-query microbenchmark comparing count-ARB, MDI, single indirect draws, persistent-mapped GPU-generated command buffers, and rings on local driver 8991. Do not infer safety of a generic MDI substitution.

## 2. Intel GPU Community Issue Tracker #1350

- URL: https://github.com/IGCIT/Intel-GPU-Community-Issue-Tracker-IGCIT/issues/1350
- State: **CLOSED / COMPLETED** on 2026-02-05 (label `Support Request`); updated 2026-03-29.
- Reported: B580, driver `32.0.101.8425`, Windows 11 25H2, Ryzen 7600X, OpenGL 4.6, Voxy on MC 1.21.11. `nglMultiDrawElementsIndirectCountARB` up to ~90% of Spark frametime / up to 30 ms; Ryzen iGPU <0.2 ms. Repro steps include `/chunky start` and `/voxy import current`.
- Intel response: asked reporter to have mod developer submit a case via Intel Graphics support for B-Series; closed as completed without a fix. The issue explicitly warns that Spark may misattribute GPU async work. Intel-filed bug status is therefore not evidence of a confirmed defect.
- Cross-references Voxy #333.
- Local follow-up: measure on 32.0.101.8991 with independent native benchmark; use GPU timer queries and PresentMon, not CPU-only Spark attribution.

## 3. LWJGL 3.4.1 OpenGL loading (primary integration path)

- Repository: https://github.com/LWJGL/lwjgl3 (license BSD-3-Clause per GitHub API; LWJGL 3.5.0 bump commit observed 2026-09-01).
- Observed `org.lwjgl.opengl.GL` source:
  - `GL.create()` calls `Library.loadNative(GL.class, "org.lwjgl.opengl", Configuration.OPENGL_LIBRARY_NAME, Configuration.OPENGL_LIBRARY_NAME_DEFAULTS())`.
  - `Configuration.OPENGL_LIBRARY_NAME` is system property `org.lwjgl.opengl.libname`.
  - `Library.loadNative` METHOD 1 accepts an **absolute path** and calls `apiCreateLibrary(path)` directly.
  - The resulting `SharedLibrary.Delegate` uses the loaded library's `wglGetProcAddress` first for every GL function; if NULL it falls back to `GetProcAddress` on the same library handle.
- Local native library inspection: `lwjgl_opengl.dll` (359,936 bytes from `lwjgl-opengl-natives-windows-3.4.1.jar`) imports only `KERNEL32.dll` (`GetProcAddress`, `LoadLibraryExW`) and exports JNI stubs including `WGL_nwglGetProcAddress`, `GL45C_nglClearNamedFramebufferfv__IIIJ`, and `GL45C_glClearNamedFramebufferfi`.
- **Decision (evidence-based):** implement ArcGL as an application-local provider DLL passed via `-Dorg.lwjgl.opengl.libname=C:\...\arcgl_gl.dll` on the isolated lab instance. Export `wglGetProcAddress` plus WGL core functions; our `wglGetProcAddress` resolves real system32 pointers, sanitizes invalid sentinel returns (`1, 2, 3, -1`), falls back to `GetProcAddress(realOpengl32, name)` for GL/WGL 1.1 names, and returns ArcGL wrappers for targeted functions. This avoids placing/replacing `opengl32.dll`, avoids modifying the Java runtime, and avoids GLFW assumptions.
- Remaining verification: actual Minecraft launch must prove GLFW context creation (system WGL) interoperates with LWJGL calls routed through our provider; log marker must show ArcGL loaded and no GDI/software fallback (`GL_VENDOR=Intel`, `GL_RENDERER=Intel(R) Arc(TM) B580 Graphics`).

## 4. Related reports / venue notes

- Voxy #626: `[Intel] Visual crack between LOD and near-field rendering (since v0.2.14) #626` — referenced from #656; not yet analyzed locally.
- Voxy #301: earlier similar non-rendering report — not yet analyzed locally.
- Magnum OpenGL workarounds: `intel-windows-broken-dsa-framebuffer-clear` validates the shape of the workaround (bind + non-DSA clear), though exact state preservation and scope are implemented independently here.
- Khronos OpenGL Registry: https://registry.khronos.org/OpenGL/ (reached via browser MCP 2026-12-15) and OpenGL Wiki: https://wikis.khronos.org/opengl/ — consulted for specification semantics:
  - `glClearNamedFramebufferfv` is the DSA equivalent of binding the framebuffer and calling `glClearBufferfv`; it honors scissor, pixel ownership, depth/stencil/color write masks and clear-buffer validation. Workaround must restore draw framebuffer binding and must not change read binding, viewport, masks, scissor, draw buffers or generate extra errors.
- Intel driver release notes: current installation `32.0.101.8991` (2026-08-23); no driver update will be installed without approval. Re-test on future drivers and retire allowlist entries when fixed.

## 5. Open questions

1. Does `glClearNamedFramebufferfv` fail for DSA color/stencil clears too, or only depth on DSA-created immutable targets? Test before broadening the workaround.
2. Does `glClearNamedFramebufferfv` on a DSA target fail only when draw FBO is 0, or any different nonzero FBO? Test with another FBO bound.
3. What is the overhead of `glIsFramebuffer` + `glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING)` per wrapped clear? Measure; if material, use context-local shadow binding state with safe fallback.
4. Does driver 8991 still show the indirect-count slowdown? Benchmarks pending.
5. Does Voxy 0.2.19-beta on Minecraft 26.2 actually exhibit missing distant terrain with driver 8991 before the workaround? In-game A/B pending.
6. Does LWJGL route all relevant calls through our provider while GLFW creates the context with system WGL? In-game/instrumentation test pending.
