# Rollback

> **Update (2026-12-15):** Current automated testing uses normal Prism's isolated `ArcGL Lab` instance with backups under `reports/local/backups/`. Use `uninstall-test.ps1` (optionally `-RemoveLab`) or `scripts/uninstall-test.ps1`; the original `Everything Voxy` instance is never touched by these scripts.

All ArcGL changes are confined to the isolated lab/sandbox and are reversible.

## Quick rollback (disabled features, process restart)

- Set `safe_mode=1` in `arcgl.cfg` or `ARCGL_SAFE_MODE=1` in the isolated
  instance environment and restart the game. Every resolved function pointer is
  the genuine driver's pointer; no compatibility wrapper runs.
- Remove the `-Dorg.lwjgl.opengl.libname=...` JVM argument from the isolated
  lab instance's `instance.cfg` and restart; LWJGL loads the default
  `opengl32` again.

## Scripted rollback

```powershell
powershell -ExecutionPolicy Bypass -File scripts/uninstall-test.ps1
```

The uninstall script:

1. Restores `prism-data/instances/ArcGL Lab/instance.cfg` from the timestamped
   backup in `reports/local/backups/` (or strips only the ArcGL JVM argument if
   no backup exists).
2. Removes ArcGL configuration/copies from the isolated lab instance directory.
3. Leaves the original Prism Launcher data directory and all original instances
   untouched (it never writes there).
4. Optionally deletes `prism-data/` when invoked with `-RemoveSandbox`.

## Full cleanup

Deleting `prism-data/`, `arcgl_gl.dll`, `arcgl.cfg`, `build/` and local
`reports/local/` removes every artifact ArcGL creates. No system files, drivers,
registry keys or user-wide installations exist to clean up.
