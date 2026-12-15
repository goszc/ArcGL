# Third-party notices

ArcGL is an independently authored compatibility layer. It does not include or
relicense third-party source code or binaries.

| Component | Relationship | License / terms | Notes |
|---|---|---|---|
| Voxy (`MCRcortex/voxy`) | Target application mod, never bundled or redistributed | `LICENSE.md`: Copyright 2025 MCRcortex, All rights reserved, Do not redistribute | ArcGL contains no Voxy source or binaries. Research notes only reference public issue reports and observable behavior. |
| LWJGL 3 (`LWJGL/lwjgl3`) | Used by Minecraft; ArcGL integrates through LWJGL's documented `org.lwjgl.opengl.libname` configuration | BSD-3-Clause | No LWJGL source is vendored. |
| Minecraft (Mojang) | Target application, user-supplied | Mojang EULA | No game files, libraries, saves or assets are distributed by ArcGL. |
| Prism Launcher | User-installed launcher used for isolated local testing | GPL-3.0 | Not linked or redistributed. |
| Intel graphics driver / OpenGL ICD | Genuine system driver used unchanged | Intel proprietary | ArcGL loads the genuine system `opengl32.dll` by trusted path and never replaces system DLLs or drivers. |
| Khronos OpenGL headers/specs | Specification reference | Apache-2.0 (specification) / MIT-style (some headers) | ArcGL defines its own minimal ABI types instead of vendoring registry headers. |
| CMake, Ninja, Python, GitHub Actions | Build/CI tooling | Their respective OSI licenses | Not distributed with ArcGL binaries. |

If a future change adds a dependency, its license must be reviewed and recorded
here before merge. Only MIT or Apache-2.0 are acceptable for ArcGL's own code.
