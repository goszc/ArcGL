# Installation (Isolated Test Instance Only)

> **Update (2026-12-15):** Routine automation now targets the isolated `ArcGL Lab` instance inside the normal Prism data directory (user-authorized, existing Prism account, original `Everything Voxy` untouched). `install-test.ps1` / `uninstall-test.ps1` add `-Darcgl.headless=true`, the ArcGL libname and the `ArcGL Diagnostics` mod jar only to `ArcGL Lab`, backing up `instance.cfg` under `reports/local/backups/`. The `prism-data/` offline sandbox notes below are retained for historical/offline-only use; offline launch hit Prism's first-run/account gate. See `docs/minecraft-diagnostics.md`, `docs/http-api.md` and `AGENTS.md` (Headless-First Policy).

ArcGL does not install globally. The original offline-sandbox workflow copied
Prism data into a workspace directory and cloned a lab instance. The original
Prism directory and its instances are never modified by that copy workflow.

## Prerequisites

- Windows 11 x64, Intel Arc B580 (initial target), official Intel driver.
- Prism Launcher 12 with the user's `Everything Voxy` instance.
- MSVC 2022 Build Tools (Desktop development with C++), Windows 11 SDK, CMake,
  Ninja for release builds. (MinGW can build local diagnostics only.)
- At least ~3 GB free space for the isolated Prism data copy (assets, libraries,
  Java runtime and the cloned instance).

## Steps

1. Build `arcgl_gl.dll` and tests: `./build.ps1 -Configuration Release`.
2. Prepare the isolated sandbox:
   `powershell -ExecutionPolicy Bypass -File scripts/prepare_prism_sandbox.ps1`.
   This copies Prism data to `prism-data/` without `accounts.json`, copies the
   `Everything Voxy` instance to `ArcGL Lab`, assigns a new instance UUID, and
   writes `instance.cfg`/backups inside the sandbox.
3. Install ArcGL into the lab instance only:
   `powershell -ExecutionPolicy Bypass -File scripts/install-test.ps1`.
   It adds `-Dorg.lwjgl.opengl.libname=<absolute path to arcgl_gl.dll>` to the
   lab instance's `JvmArgs`, deploys `arcgl.cfg`, and stores backups under
   `reports/local/backups/`.
4. Launch offline in the isolated sandbox:
   `C:\Users\...\PrismLauncher\prismlauncher.exe --dir C:\Projetos\ArcGL\prism-data --launch "ArcGL Lab" --offline ArcGLTest`
   (optionally `--world "New World"`).
5. Verify the log shows ArcGL initialization markers, `GL_VENDOR: Intel`,
   `GL_RENDERER: Intel(R) Arc(TM) B580 Graphics`, and the expected driver build.
   Software rendering must never be accepted.
6. Remove ArcGL with `scripts/uninstall-test.ps1`, which restores the backed-up
   `instance.cfg`/config and removes only ArcGL files from the sandbox.

## Manual configuration reference

`arcgl.cfg` (next to `arcgl_gl.dll`):

```ini
safe_mode=0
profiling=0
state_cache=0
framebuffer_clear_workaround=auto
indirect_draw_workaround=0
shader_cache=0
experimental=0
profile=auto
```

Environment overrides use `ARCGL_<KEY>` (for example `ARCGL_SAFE_MODE=1`).
Restart the game after changing flags; rollback is restart-based.
