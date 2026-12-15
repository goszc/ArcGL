---
name: Experiment record
about: Propose or record a controlled experiment (EXP-xxxx) with hypothesis, evidence, and decision
title: "[experimental] EXP-"
labels: experimental
assignees: ''
---

## Hypothesis
<!-- One hypothesis; one major variable changed. State expected outcome and failure criteria before running. -->

## Experiment ID / linked records
- Experiment ID (EXP-xxxx, recorded in EXPERIMENTS.md):
- Related issues / PRs:
- Branch / commit SHA:

## Environment
- GPU + driver / GL strings (state if not B580):
- Windows build, CPU, RAM:
- Minecraft / Fabric / LWJGL / Voxy / Sodium / Iris versions:
- Benchmark scenario, seed, camera path, settings, Java memory, cache state:
- Feature flags changed (independent flag under test; all unverified flags off):

## Changed files / build
<!-- Code or script changes, build type (MSVC release vs GCC diagnostic), how compiled and launched. -->

## Method
- Baseline vs candidate procedure:
- Warmup, measured runs (target >= 5), diagnostic vs clean separation:
- Correctness validation (API errors, framebuffer/shader/visual equivalence, screenshots from identical camera):
- Metrics and formulas:

## Results
| Metric | Baseline | Candidate | Delta % | Correctness |
|---|---:|---:|---:|---|
| avg FPS | | | | |
| 1% low FPS | | | | |
| 0.1% low FPS | | | | |
| frametime p99 (ms) | | | | |
| GPU time (ms) | | | | |

- Variance / reproducibility:
- Stability, GL errors, crashes, limitations:
- Sanitized evidence paths / raw local paths:

## Decision
<!-- KEEP / REVERT / INVESTIGATE with predeclared threshold (default noise 3%) and reasoning. -->

- Decision:
- Flags enabled by default after experiment: <!-- normally none until validated -->
- Follow-up actions / upstream evidence needed:
- Rollback:
