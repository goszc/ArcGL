# Public Repository Exposure Audit

**Date:** 2026-12-15 (UTC)

**Issue:** [#18](https://github.com/goszc/ArcGL/issues/18)

**Repository:** `goszc/ArcGL` — verified public via GitHub API on 2026-12-15 (`visibility: public`, `private: false`).

**Branch:** `docs/public-repo-hygiene` (worktree branch based on `015cbfb`; observed public `origin/develop` at `15b8788` during the audit).

> This report contains no secrets and no actual personal path strings, usernames
> or machine names. Personal values are shown only as redacted placeholders
> (`<profile>`, `<user>`, `<machine>`, `<workspace>`).

## Scope and method

- Audited all tracked files at the branch base (112 files): text regex scan for
  credentials/tokens/keys, emails, private IP addresses, Windows/POSIX user
  paths, local username/machine-name matches, local workspace paths and stale
  repository-visibility statements; checked tracked file sizes and binary
  content; reviewed license/third-party notices.
- Audited all 16 commits reachable from local and remote refs
  (`git rev-list --all`) read-only for historical exposure of the same
  patterns and for large/binary blobs. No history rewrite, force-push,
  visibility change or branch-protection change was performed.
- Tested the sanitizer in `scripts/discover_system.ps1` under Windows
  PowerShell 5.1.26100.9444 against a temporary output directory and validated
  the JSON output with a recursive checker (path/identity keys, drive-letter
  paths, username/machine name, email, private IP and token patterns).
- No GPU, Minecraft, or hardware validation was performed for this audit.

## Current-tree findings (before and after this PR)

| Check | Before fixes (`015cbfb`) | After fixes |
|---|---:|---:|
| Tracked files scanned | 112 | 112 + audit report |
| Credentials, tokens, passwords, bearer values, private keys | 0 | 0 |
| Emails | 0 | 0 |
| Real private IP addresses | 0 | 0 |
| Personal/local paths, usernames, machine identifiers | 10 fields/lines in 3 files | 0 |
| Personal profile/account names (e.g. `PsychoPlayer524`) | 0 | 0 |
| Unauthorized third-party source or binaries | 0 | 0 |
| Generated binaries, JARs, saves, raw logs or large artifacts | 0 | 0 |

Notes on the "before" findings:

- `reports/system_inventory.json` had 6 absolute `path` properties under
  `toolchain`: 5 contained the local Windows user profile path and local
  username (`cmake`, `ninja`, `python`, `gccDiagnosticOnly`,
  `gppDiagnosticOnly`), and 1 was a system Git installation path. The same file
  also exposed a machine-specific PnP device instance suffix in
  `display.gpus[0].pnPDeviceId` and a system absolute path for `wpr`.
- `docs/installation.md` had a sample command containing a generic redacted
  Windows user-profile placeholder (not an actual username) plus the author's
  local workspace path.
- `reports/upstream-lwjgl-notes.md` had the author's local workspace path in a
  launch example.
- The Windows user-profile path regex in `scripts/discover_system.ps1` is the
  sanitizer's pattern literal, not leaked data; it remains there by design.
- One phrase in `docs/http-api.md` ("the file contains a secret: never
  commit") matched a password-assignment heuristic; it is guidance text, not a
  credential.

The largest tracked file is `benchmarks/microbench_gl.cpp` (202,143 bytes of
authored C++ source); no other tracked file exceeds 100 KB. There are no
tracked `.exe`, `.dll`, `.lib`, `.jar`, `.zip`, `.png`, `.log` or `.csv`
artifacts. `THIRD_PARTY_NOTICES.md` confirms Voxy, Minecraft, Prism, LWJGL and
Intel binaries are not redistributed; `integrations/minecraft/arcgl-diagnostics`
is independently authored MIT code.

## Sanitization changes

### `reports/system_inventory.json`

- Removed all 6 nested `path` fields.
- Truncated multi-line tool `version` strings to their first line.
- Replaced the absolute `wpr` path with the leaf name `wpr.exe`; PresentMon
  entries are leaf names and `intelGpa` is empty.
- Normalized `pnpDeviceId` to hardware IDs only:
  `PCI\VEN_8086&DEV_E20B&SUBSYS_80696688&REV_00` (removed the machine-specific
  instance suffix).
- Retained OS, CPU, memory, GPU/driver/VRAM, Prism instance/mod metadata,
  Java/runtime and tool versions. `gl` remains `null` because no probe output
  was captured at collection time.
- Validation: valid JSON (UTF-8, BOM preserved), recursive path/identity scan 0,
  regex scan for local username/machine name/absolute drive paths/emails/private
  IPs/token patterns 0.

### `scripts/discover_system.ps1`

- Replaced the two-pass dictionary/PSCustomObject sanitizer with one recursive
  sanitizer that handles ordered dictionaries, `PSCustomObject`, arrays and
  scalars.
- Strips identity keys (`machine`, `user`, `username`, `computername`,
  `hostname`, `account`, `email`, `token`, `password`, `secret`) and any key
  ending in `path`/`paths` (case-insensitive), reliably covering nested
  `path`, `localPath`, `localLauncherPath`, `javaPath` and future path fields.
- Redacts `USERPROFILE`, `USERNAME` and `COMPUTERNAME` (non-empty guarded,
  longest value first), Windows/POSIX user-home paths and any other
  drive-letter absolute path; truncates `version` values to the first line.
- Collector now outputs hardware-only PnP IDs, leaf names for PresentMon/Intel
  GPA/wpr entries and a boolean `gpuZ` value.
- Validation under Windows PowerShell 5.1 (`-OutputDir <temp> -SkipFull`): exit
  code 0, valid JSON, 0 findings; nested tool objects contain only `version`
  and hardware fields, with no user/machine/path leakage. This is compatible
  with PowerShell 5.1 only (no `pwsh`/`-AsHashtable` usage).

## Documentation corrections

Updated stale statements that described the repository as private to state it
is public (visibility verified 2026-12-15) and that committed content/history
are treated as public, without claiming the earlier history was private:

- `README.md` — added public-repository/security note and audit link.
- `SECURITY.md` — added "Public repository" section (no secrets, personal
  paths, usernames or machine names; sanitized artifacts only).
- `docs/security.md` — replaced "Published artifacts" bullet with public
  repository boundary and audit reference.
- `docs/report.md` — repository row now public; inventory caveat updated to
  reflect sanitized inventory and remaining `gl: null`.
- `reports/latest-summary.md` — repository line now public.
- `reports/performance-report-2026-12-15.md` — repository line now public.
- `reports/upstream-intel-issue-draft.md` — draft note now says it is committed
  to the public repository and still requires owner approval before posting.
- `reports/upstream-lwjgl-notes.md` — local workspace path in example replaced
  with `<workspace>`.
- `docs/installation.md` — local workspace/placeholder example replaced with
  `<PrismLauncher>`/`<workspace>`.
- `.github/workflows/codeql.yml` — removed stale private-repository CodeQL
  availability comment; no CI results claimed.
- `tools/github_bootstrap.py` — docstring now refers to the public repo.
- `CHANGELOG.md` — corrected bootstrap wording and added security/audit entry.

`PROJECT_STATE.md`, `EXPERIMENTS.md`, `NEXT_STEPS.md`, `ROADMAP.md` and
`AGENTS.md` were intentionally not edited (owned by the main agent/ledger).

## Historical exposure (read-only git audit)

Because the repository is public, all reachable history is treated as public.
The historical scan found no credentials, tokens, private keys, emails, real
private IP addresses, third-party binaries or large generated blobs.

| Item | Historical exposure | Commits / refs |
|---|---|---|
| `reports/system_inventory.json`: 5 tool `path` values containing local profile path and username; 1 system Git path; machine-specific PnP device instance ID | **Present in public history** | Introduced in `6403e03` (bootstrap docs, inventory and research) and unchanged in every commit reachable from public branches through `origin/develop` `15b8788`: `6403e03`, `74cd397`, `8a228de`, `88c234a`, `3907d3a`, `25e021c`, `6b32d94`, `8111e38`, `2a80b22`, `5b2b714`, `d88d46b`, `015cbfb`, `c71958e`, `3367f51`, `15b8788`. Remote branches containing it at audit time: `develop`, `docs/next-phase-ledger`, `docs/performance-report-20261215`, `docs/project-bootstrap`, `feat/headless-diagnostics-harness`. `main` (`e15bd8e`) predates the file and is clean. |
| `docs/installation.md`: local workspace path in offline-launch example (plus a generic redacted user-profile placeholder, not an actual username) | **Present in public history** | Introduced in `6403e03`; present through `15b8788`; fixed in this PR. |
| `reports/upstream-lwjgl-notes.md`: local workspace path in launch example | **Present in public history** | Introduced in `88c234a`; present through `15b8788`; fixed in this PR. |
| Stale "private repository" wording in docs/reports/tools/comments | Present in history, non-sensitive | Corrected for the current tree; old commits still contain the wording. |
| Commit metadata | Low sensitivity | All 16 commits use GitHub noreply author emails; some merge commits use a first-name display name. No private email addresses found. |

Notes:

- The historical `scripts/discover_system.ps1` regex literal and the current
  sanitizer regex are pattern definitions, not leaked paths.
- Historical private-IP heuristic hits were false positives from Windows
  version strings (`10.0.26300`-style build numbers); strict octet checks found
  no real private IP addresses.
- A sanitized current-tree commit does not remove these strings from earlier
  commit objects, pull-request refs, caches, clones or forks.

## Recommended follow-ups (not performed; owner decision)

1. **Optional history cleanup:** Removing the old inventory paths from public
   history requires a destructive, owner-approved rewrite across all refs
   (e.g. `git filter-repo`/BFG to drop or sanitize the affected file versions,
   force-pushing, and asking GitHub Support to purge cached commit/PR views).
   Exposure is low-sensitivity (local username, tool paths and a device
   instance ID; no credentials), so the owner may reasonably accept the
   historical exposure instead. A rewrite would change commit SHAs referenced
   in reports/ledgers and cannot guarantee removal from third-party clones or
   caches. Do not run without explicit approval; coordinate with the main agent.
2. **Credential rotation:** No credentials or secrets were found in tracked
   content or reachable git history, so no rotation is indicated by this audit.
   As routine hygiene, the owner should still review GitHub Issues/PR bodies,
   Actions logs/artifacts and any local shell history outside Git if there is
   concern about pasted data; rotate any token that might have been exposed
   outside the audited content.
3. **Repository settings:** Recommend owner-enforced branch protection on
   `main` and `develop` (PR review, required status checks, block force-push
   and deletion), secret scanning with push protection, Dependabot alerts, and
   CodeQL/code-scanning where available. No visibility, protection or security
   setting was changed by this PR.
4. **Prevent recurrence:** Keep raw artifacts in git-ignored `reports/local/`,
   run system discovery only through the hardened sanitizer, and consider a
   lightweight CI/pre-commit check for personal paths/token patterns and a
   sanitizer regression test. Update `PROJECT_STATE.md` inventory/ledger rows
   from the main agent workflow (out of scope here).

## Limitations

- Regex-based scan of tracked text files and reachable git blobs; no external
  entropy/secret scanner was installed, and GitHub Issues/PR bodies, review
  comments, Actions logs/artifacts, releases, forks and caches were not
  enumerated by this audit.
- Binary detection is based on content inspection of tracked files (none
  tracked); third-party compliance relies on the license/notice review above.
- Historical findings describe reachable refs at audit time; old commit objects
  remain public until a separate owner-approved cleanup if desired.
