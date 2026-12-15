---
name: Bug report
about: Report a correctness, compatibility, or regression defect in ArcGL or the diagnostics mod
title: "[bug] "
labels: bug
assignees: ''
---

## Problem
<!-- What is broken? Include the affected component (loader, WGL dispatch, framebuffer clear, indirect draw, mod endpoint, script, CI). -->

## Environment
- ArcGL commit / branch:
- GPU + driver (exact GL_VENDOR / GL_RENDERER / GL version string; state if not B580):
- Windows build and architecture:
- Java / Prism Launcher / Minecraft / Fabric / LWJGL / Voxy / Sodium / Iris versions:
- Build type (MSVC release, GCC diagnostic-only, CI artifact):
- Relevant `arcgl.cfg` flags or `ARCGL_*` overrides:

## Reproduction
<!-- Minimal, deterministic steps or command. Include camera/world details for rendering issues. -->

1.
2.
3.

## Expected
<!-- Correct API / visual behavior. For GL defects include expected values and error state. -->

## Actual
<!-- Observed behavior, GL errors, exit codes, logs. Do not fabricate measurements. -->

## Evidence
<!-- Sanitized logs, screenshots from identical camera positions, JSON results, CI run links. Keep raw logs/saves local; never attach accounts.json, session tokens, or private paths. -->

```text
paste sanitized excerpt here
```

## Sources and confidence
<!-- Upstream issue/spec links, whether reproduced locally, confidence (confirmed / hypothesis). -->

## Acceptance criteria
- [ ] Reproduction captured on affected configuration (or documented blocker).
- [ ] Fix preserves GL state, error behavior, and visual quality (no hidden geometry loss).
- [ ] Relevant unit tests and hardware validation (B580 if applicable) pass.
- [ ] Rollback path documented (safe_mode / flag off / uninstall-test.ps1).
