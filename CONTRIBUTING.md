# Contributing to ArcGL

1. Open or reference an issue describing reproduction, expected/actual behavior,
   environment (GPU, driver, Windows, game/mod versions), sanitized evidence and
   acceptance criteria.
2. Branch from `develop` using `feature/*`, `fix/*`, `perf/*`, `experiment/*`,
   `benchmark/*`, `docs/*` or `release/*`.
3. Keep commits small and use Conventional Commits
   (`feat:`, `fix:`, `perf:`, `test:`, `docs:`, `chore:`, `revert:`).
4. Build with MSVC x64 + CMake + Ninja. Run `ctest --test-dir build/Release --output-on-failure`.
5. For hardware-facing changes, record baseline and candidate measurements from
   actual B580 runs with at least five clean runs for important comparisons, plus
   correctness and stability results in `EXPERIMENTS.md`.
6. Do not copy, bundle, relicense or redistribute Voxy, Minecraft, Intel drivers
   or other third-party code/binaries. Reference public sources only.
7. Never commit `reports/local`, saves, raw logs, binaries or credentials.
8. Open a PR to `develop` using the PR template; include risk and rollback.

Never force-push shared branches. Public release or public repository changes
require explicit owner approval.
