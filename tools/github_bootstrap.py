#!/usr/bin/env python3
"""Idempotently create ArcGL labels and tracking issues in the private repo.

Uses the authenticated GitHub CLI. Does not print or store credentials.
"""
from __future__ import annotations

import json
import subprocess
import sys

REPO = "goszc/ArcGL"

LABELS = {
    "bug": "d73a4a",
    "performance": "0e8a16",
    "regression": "b60205",
    "compatibility": "1d76db",
    "intel": "0071c5",
    "battlemage": "5319e7",
    "opengl": "fbca04",
    "voxy": "c5def5",
    "minecraft": "bfd4f2",
    "benchmark": "d4c5f9",
    "research": "f9d0c4",
    "experimental": "fef2c0",
    "confirmed": "0e8a16",
    "upstream": "ededed",
    "blocked": "000000",
    "ci": "6f42c1",
    "release": "0052cc",
    "docs": "ffffff",
}

ISSUES = [
    {
        "title": "[baseline] Establish deterministic baseline benchmarks for vanilla, Sodium and Sodium+Voxy",
        "labels": ["benchmark", "minecraft", "voxy", "research"],
        "body": """## Problem
ArcGL needs a reproducible baseline before any optimization claim.

## Reproduction / plan
- Isolated lab instance from `Everything Voxy` (MC 26.2, Fabric 0.19.5, LWJGL 3.4.1, Sodium 0.9.1, Iris 1.11.2, Voxy 0.2.19-beta).
- Fixed seed/world, camera path, resolution, settings and Java memory. Test variants: vanilla, Sodium, Sodium+Voxy (render distance / LOD distances), heavy terrain, camera movement/streaming, Iris shader packs where compatible.
- PresentMon 2.3.1 capture + game logs; 5 clean measured runs per important comparison; separate warmups/diagnostics.

## Expected
Sanitized results tied to commit SHA, GPU/driver, settings, FPS average/median, 1%/0.1% lows definition, frametime percentiles, CPU/GPU timing, VRAM/RAM, GL errors/crashes and variance.

## Actual
Pending isolated in-game launch and baseline capture.

## Evidence / environment
B580 12 GB, driver 32.0.101.8991, Windows 11 build 26300, Ryzen 7 5700X, 16 GB RAM. Raw data local only (`reports/local/`).

## Acceptance criteria
- [ ] Deterministic lab profile documented and isolated from original instances.
- [ ] At least 5 clean runs for vanilla/Sodium/Sodium+Voxy stored locally.
- [ ] Sanitized summary committed with exact commit SHA and no fabricated values.
"""
    },
    {
        "title": "[bug] DSA immutable depth clear is a silent no-op on Intel Arc B580 driver 32.0.101.8991",
        "labels": ["bug", "confirmed", "intel", "battlemage", "opengl", "voxy", "compatibility"],
        "body": """## Problem
`glClearNamedFramebufferfv` returns `GL_NO_ERROR` while leaving a DSA-created immutable depth texture unchanged when the target framebuffer is not the current draw framebuffer.

## Reproduction
1. Create a GL 3.3 core (or 4.6 core) context on B580 / 32.0.101.8991.
2. Create depth texture via `glCreateTextures` + `glTextureStorage2D(GL_DEPTH_COMPONENT24)` and FBO via `glCreateFramebuffers` + `glNamedFramebufferTexture`.
3. Pre-fill depth to `0.25` via bind + `glClearBufferfv`.
4. Bind a different FBO, call `glClearNamedFramebufferfv(target, GL_DEPTH, 0, {1.0})`, finish and read back.

Repro: `build/diag/arcgl_probe_dsa_clear.exe 3 3 1` (MSVC artifact path follows build config).

## Expected
All depth samples become `1.0`, with no GL error.

## Actual
Framebuffer is complete (`36053`), call returns `GL_NO_ERROR`, all 4096 (64x64) and 1,902,720 (1920x991) samples remain `0.25`. Bind + `glClearBufferfv` or named clear while target is bound writes `1.0`. Classic mutable objects do not reproduce.

## Evidence / sources
- `EXPERIMENTS.md` EXP-0001; local raw JSON under `reports/local/probe_dsa_*.json`.
- Public report https://github.com/MCRcortex/voxy/issues/656 (OPEN, controlled A/B) and Intel community/Magnum workaround references.
- Voxy license is all-rights-reserved; no Voxy code/JARs are copied or redistributed.

## Acceptance criteria
- [ ] ArcGL wrapper fixes depth clear only for verified hardware/profile and preserves draw/read bindings, masks, scissor and pre-existing errors.
- [ ] Safe mode returns genuine pointer.
- [ ] Proxy self-test passes on B580 and unit tests cover gating.
- [ ] Voxy distant terrain visible in-game on same camera position.
"""
    },
    {
        "title": "[performance] Investigate glMultiDrawElementsIndirectCountARB slowdown on Arc B580",
        "labels": ["performance", "intel", "battlemage", "opengl", "voxy", "research", "upstream"],
        "body": """## Problem
Public reports (Voxy #333, IGCIT #1350) claim Voxy's indirect count multi-draw takes up to 30 ms on Arc B580 (driver 32.0.101.8425). Spark may misattribute async GPU work; root cause is unconfirmed and current driver is 32.0.101.8991.

## Investigation
- Native delayed timer-query WGL microbench comparing `glMultiDrawElementsIndirectCountARB`, `glMultiDrawElementsIndirect`, `glDrawElementsIndirect`, fixed-capacity commands with zeroed inactive counts, double/triple buffers, persistent mapping and fences.
- Validate command bounds/stride/count limits and rendered output.
- Do not add synchronous readbacks or generic unsafe substitution.

## Acceptance criteria
- [ ] Reproducible native measurements across workload sizes and cold/warm caches on 8991.
- [ ] Decision KEEP/REVERT/INVESTIGATE recorded in EXPERIMENTS.md with variance and correctness.
- [ ] If no safe user-space win, document minimal reproduction for upstream.
"""
    },
    {
        "title": "[loader] Load genuine System32 opengl32.dll by trusted path in LWJGL provider",
        "labels": ["compatibility", "opengl", "research"],
        "body": """## Goal
Ensure `arcgl_gl.dll` (loaded via LWJGL `-Dorg.lwjgl.opengl.libname`) resolves only the genuine `%SystemRoot%\\System32\\opengl32.dll` and never recurses into ArcGL or loads a same-directory planted DLL.

## Implementation
- `GetSystemDirectoryW` + absolute path + `LoadLibraryExW` System32 search flags.
- Verify loaded module path and reject self module.
- Resolve real WGL exports only from that handle; sentinel pointer normalization; GL/WGL 1.1 fallback via `GetProcAddress`.

## Acceptance criteria
- [ ] Proxy self-test confirms genuine system module loaded (`loader:` log line / path verification).
- [ ] Safe mode resolves identical pointers for non-wrapped functions.
- [ ] No bare-name load of opengl32.dll for the genuine runtime.
"""
    },
    {
        "title": "[wgl] Implement wglGetProcAddress wrapper with sentinel handling and fallback",
        "labels": ["compatibility", "opengl"],
        "body": """## Goal
LWJGL 3.4.1 calls our `wglGetProcAddress` for every GL capability and falls back to `GetProcAddress` on our DLL. Implement normalized resolution:
- real driver first; invalid values 1/2/3/-1 -> null;
- fallback to genuine opengl32 exports for GL/WGL 1.1;
- wrappers only for independently gated functions; everything else returned unchanged.

## Acceptance criteria
- [ ] `arcgl_proxy_selftest` passes pointer-identity checks for non-wrapped names.
- [ ] Safe mode returns genuine pointers for all names.
- [ ] WGL core forwarding functions exported for LWJGL context handling.
"""
    },
    {
        "title": "[state] Implement context and state tracking with fail-open semantics",
        "labels": ["compatibility", "opengl", "experimental"],
        "body": """## Goal
Track context creation/current/deletion and evaluate conservative state shadowing for glUseProgram, glBindBuffer, glBindVertexArray, glBindFramebuffer, glBindTexture, glBindTextureUnit, glEnable/Disable, glViewport and glScissor.

## Constraints
- Preserve GL errors and side effects; fail open when uncertain.
- Do not skip calls until tests prove equivalence including external driver changes.
- `state_cache` flag defaults off and is independent.

## Acceptance criteria
- [ ] Per-context tracking documented and unit tested.
- [ ] Any skipped-call optimization demonstrates measurable gain with no correctness regression on B580.
"""
    },
    {
        "title": "[queries] Add delayed GPU timer-query microbenchmarks and correctness validation",
        "labels": ["benchmark", "opengl", "research"],
        "body": """## Goal
Build native x64 WGL microbenchmarks for clears, indirect draws, state calls, buffer storage/mapping/subdata, barriers/fences, compute dispatch, shader compile/link and texture upload using delayed timer-query collection without hot-path glFinish.

## Acceptance criteria
- [ ] Validate outputs so silent no-ops cannot count as performance.
- [ ] Separate CPU submission, GPU execution and explicit synchronization in results.
- [ ] Record variance/reproducibility and verify GL_VENDOR/GL_RENDERER on every run.
"""
    },
    {
        "title": "[automation] Automate isolated Prism launches, camera path, screenshots and crash recovery",
        "labels": ["benchmark", "minecraft", "voxy"],
        "body": """## Goal
Unattended launch of the isolated lab instance through Prism Launcher, wait for world readiness, deterministic camera path, screenshots, timeout, crash detection, process cleanup and recovery. No headless server substitute for rendering.

## Acceptance criteria
- [ ] Launch/log parsing rejects software renderers and verifies B580/driver strings.
- [ ] Screenshots from identical positions captured and compared.
- [ ] Timeout/cleanup leaves no duplicate game processes.
"""
    },
    {
        "title": "[compatibility] Validate Voxy distant terrain with ArcGL depth-clear workaround",
        "labels": ["compatibility", "voxy", "minecraft", "intel", "battlemage", "opengl"],
        "body": """## Goal
Prove end-to-end that the native depth-clear workaround restores Voxy 0.2.19-beta distant terrain on Minecraft 26.2 / B580 / 32.0.101.8991 without changing Voxy JARs.

## Plan
- Launch isolated lab instance with `-Dorg.lwjgl.opengl.libname=<arcgl_gl.dll>`.
- Baseline vs workaround with identical seed/camera; capture logs, GL errors and screenshots.
- Verify LOD transitions, lighting, transparency, water and stability.

## Acceptance criteria
- [ ] ArcGL loaded marker + GL vendor/renderer in log.
- [ ] Distant terrain present with workaround and absent/wrong without it (or documented if 0.2.19 changes behavior).
- [ ] Safety/rollback verified.
"""
    },
    {
        "title": "[memory] Investigate persistent mapping, buffer updates and upload overhead on Arc B580",
        "labels": ["performance", "opengl", "intel", "battlemage", "experimental"],
        "body": """## Goal
Microbenchmark glBufferStorage, persistent mapping, glMapBufferRange, glNamedBufferSubData, orphaning, glBindBufferRange, allocation pressure and upload sizes on B580 / 8991. No unsafe generic pooling; preserve lifetime/synchronization semantics.

## Acceptance criteria
- [ ] Measurements with correctness validation and variance.
- [ ] Any optimization disabled unless proven safe and faster.
"""
    },
    {
        "title": "[shaders] Investigate shader compile/link cost and program binary cache safety",
        "labels": ["performance", "opengl", "experimental"],
        "body": """## Goal
Measure shader compile/link cost in isolation and with Voxy/Iris where compatible; investigate glGetProgramBinary cache keyed by GPU/driver/source/config while preserving user caches and semantics. Flag defaults off.

## Acceptance criteria
- [ ] Cost baseline measured; cache design documented with invalidation rules.
- [ ] No semantic change or extra errors.
"""
    },
    {
        "title": "[validation] Build visual regression and API error/forwarding tests",
        "labels": ["bug", "compatibility", "opengl", "minecraft"],
        "body": """## Goal
Automated validation for API forwarding/errors, framebuffer/shader correctness, terrain visibility, textures, context switching/cleanup, and visual screenshot comparisons tolerant of nondeterministic animation without accepting missing geometry.

## Acceptance criteria
- [ ] CTest unit + hardware proxy self-test run locally and in CI (skip hardware when unavailable).
- [ ] Visual comparison workflow documented and exercised on B580.
"""
    },
    {
        "title": "[release] Set up Windows x64 CI, packaging and draft v0.0.1 release pipeline",
        "labels": ["ci", "release", "benchmark"],
        "body": """## Goal
GitHub Actions Windows x64 MSVC Debug/Release builds, CTest, formatting/static checks, artifact upload, pinned actions with least privilege. Build locally/CI artifacts without committing binaries; prepare draft release with SHA-256, notices, rollback, known issues and sanitized reports.

## Acceptance criteria
- [ ] CI compiles with MSVC + CMake + Ninja and runs unit tests.
- [ ] Local hardware validation report tied to exact commit SHA/artifact.
- [ ] Draft release prepared; publishing requires owner approval.
"""
    },
    {
        "title": "[driver-matrix] Track Intel driver versions and retire obsolete workarounds",
        "labels": ["intel", "battlemage", "research", "upstream"],
        "body": """## Goal
Maintain a matrix of Intel driver builds, native probe results and Voxy A/B results. Driver 32.0.101.8991 is the current verified profile; 32.0.101.8974 is reported upstream in Voxy #656, 32.0.101.8425 in IGCIT #1350. Re-test on approved future drivers and remove obsolete allowlist entries.

## Acceptance criteria
- [ ] Each tested driver has commit-tied evidence and profile decision.
- [ ] No driver is installed or modified without owner approval.
"""
    },
]


def run(args: list[str], check: bool = True) -> subprocess.CompletedProcess:
    return subprocess.run(args, text=True, capture_output=True, encoding="utf-8", errors="replace", check=check)


def ensure_label(name: str, color: str) -> None:
    result = run(["gh", "label", "create", name, "--repo", REPO, "--color", color, "--force"], check=False)
    if result.returncode != 0 and "already exists" not in (result.stderr or "").lower():
        print(f"label warning {name}: {result.stderr.strip()}", file=sys.stderr)


def existing_issues() -> dict[str, int]:
    result = run(["gh", "issue", "list", "--repo", REPO, "--state", "all", "--limit", "200", "--json", "number,title"])
    items = json.loads(result.stdout or "[]")
    return {item["title"]: item["number"] for item in items}


def main() -> int:
    for name, color in LABELS.items():
        ensure_label(name, color)
    existing = existing_issues()
    for issue in ISSUES:
        if issue["title"] in existing:
            print(f"exists #{existing[issue['title']]}: {issue['title']}")
            continue
        args = ["gh", "issue", "create", "--repo", REPO, "--title", issue["title"], "--body", issue["body"]]
        for label in issue["labels"]:
            args += ["--label", label]
        result = run(args)
        url = (result.stdout or "").strip()
        print(f"created: {issue['title']}\n  {url}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
