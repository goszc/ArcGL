# Security policy

ArcGL is a user-space, application-local OpenGL compatibility layer. It never
installs kernel drivers, replaces system DLLs, disables security features,
modifies unrelated applications or touches original Minecraft/Prism instances.

## Reporting

Report security issues privately through GitHub Security Advisories on the
repository. Do not attach tokens, account files, personal paths, private logs,
saves or proprietary binaries. Use sanitized reproductions.

## Public repository

The ArcGL repository is public (visibility verified public on 2026-12-15).
Treat every commit, branch, issue and pull request as public. Never commit
credentials, tokens, account or session files, personal paths, usernames,
machine names, raw logs or proprietary binaries; publish only sanitized
inventory, summaries and evidence. Raw data stays in git-ignored
`reports/local/`. See `reports/public-exposure-audit.md` for the sanitized
content audit and known historical exposure.

## Trust boundaries

- The loader resolves the genuine `opengl32.dll` from the Windows System32
  directory using an absolute path and verifies the loaded module path.
- Runtime configuration is read from an explicit file or `ARCGL_*` environment
  variables. No remote configuration is fetched.
- ArcGL never logs Microsoft account tokens, session data, full personal paths
  or raw game contents. Diagnostic artifacts stay in git-ignored `reports/local`.
- Installation into a test instance is reversible and limited to an isolated
  Prism data directory. Original instances and the system installation are not
  modified.
- Unverified optimization flags default to off. Pass-through safe mode disables
  all interception.
