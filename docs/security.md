# Security Model

## Assets and boundaries

- **Original user installations:** Prism Launcher's original data directory,
  existing worlds, accounts and mods are read-only to ArcGL. Sandbox scripts
  copy data into `prism-data/` inside the workspace and never write back.
- **System runtime:** ArcGL loads `C:\Windows\System32\opengl32.dll` by
  absolute path with System32 search flags and verifies the module path. No
  system DLL is renamed, copied over or replaced; no registry, service, driver
  or security setting is touched.
- **Credentials:** ArcGL never reads `accounts.json`, tokens, browser profiles
  or personal files. Offline launches use Prism's `--offline <name>` flag.
- **Public repository:** ArcGL is public (visibility verified public on
  2026-12-15); all committed content and history are treated as public.
  Committed artifacts contain only authored source, docs, sanitized JSON and
  sanitized summaries. `reports/local/`, `prism-data/`, saves, raw logs, JARs
  and proprietary binaries are git-ignored. Never commit tokens, personal
  paths, usernames or machine names; see `reports/public-exposure-audit.md`.

## Threat considerations

- **DLL hijacking:** the real OpenGL module is loaded from the Windows System32
  directory using `GetSystemDirectoryW` + absolute path and verified by path.
  The ArcGL DLL path passed via `org.lwjgl.opengl.libname` is an explicit
  absolute path in an isolated instance config.
- **Arbitrary code from config:** config files only contain booleans/integers;
  no executable hooks, plugins or remote URLs.
- **Credential leakage in logs:** logger only writes renderer/driver build, call
  counters, workaround decisions and GL enum/error metadata. No environment
  dump, file paths containing usernames, or account data.
- **Error-state interference:** wrappers avoid draining the application's GL
  error queue; tests assert pre-existing errors remain visible.
- **CI supply chain:** GitHub Actions steps are pinned to full commit SHAs and
  run with least privilege. No self-hosted runners and no secrets on forks.

## Reporting vulnerabilities

Use GitHub private vulnerability reporting for the repository. Include affected
commit, reproduction, impact and sanitized evidence. Do not open a public issue
with private data.
