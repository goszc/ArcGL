## Problem
<!-- What problem does this PR solve? Link the issue and affected component. -->

Closes #

## Root cause
<!-- Confirmed root cause with evidence. If unconfirmed, state hypothesis and what this PR does/does not prove. -->

## Justification
<!-- Why this approach is correct and minimal. Note alternatives considered and why rejected. -->

## Changes
<!-- Bullet list of the meaningful changes and files/areas touched. -->

-

## Before / After
<!-- Real measurements only, tied to baseline/candidate commits and hardware. For non-performance changes state "N/A (correctness/CI/docs)" or include correctness evidence. Raw data stays local. -->

| Metric | Baseline | Candidate | Delta % | Decision |
|---|---:|---:|---:|---|
| avg FPS | | | | |
| 1% low FPS | | | | |
| 0.1% low FPS | | | | |
| frametime p99 (ms) | | | | |
| GPU time (ms) | | | | |

- Baseline commit:
- Candidate commit:
- Comparator output (`compare_results.py`): KEEP / REVERT / INVESTIGATE reason:

## Environment
- GPU + driver / GL_VENDOR / GL_RENDERER / GL version:
- Windows build and architecture:
- Build type (MSVC Debug/Release via CI, local GCC diagnostic-only if applicable):
- Minecraft / Fabric / LWJGL / Voxy / Sodium / Iris versions (if applicable):
- Feature flags / `arcgl.cfg` settings:
- Was B580 hardware validation performed locally? State exact evidence or "not performed" (CI has no B580):

## Screenshots / Evidence
<!-- Identical-camera screenshots, sanitized logs, test output, CI run links. Never include tokens, accounts.json, session files, saves, or raw private logs. -->

-

## Risks
<!-- Correctness/visual regressions, performance risk, driver-version sensitivity, security/path implications, compatibility impact. -->

## Rollback
<!-- How to revert safely: safe_mode=1 / disable specific flag / uninstall-test.ps1 / revert commit. Confirm original Prism instances are untouched. -->

## Checklist
- [ ] Linked issue(s) and scope described above.
- [ ] Unit tests / CTest pass locally or in CI (hardware tests skip with exit 77 where no B580 is available).
- [ ] Hardware B580 validation performed when the change affects GL/driver behavior, or explicitly marked not performed.
- [ ] Visual/API correctness verified (no hidden geometry loss or error-state changes).
- [ ] Benchmarks use at least 5 clean runs for performance claims; no fabricated or zero-filled unavailable metrics.
- [ ] No secrets, tokens, accounts files, saves, raw private logs, or binaries committed.
- [ ] Project context docs updated if a milestone/state changed (`PROJECT_STATE.md`, `EXPERIMENTS.md`, `NEXT_STEPS.md`).
