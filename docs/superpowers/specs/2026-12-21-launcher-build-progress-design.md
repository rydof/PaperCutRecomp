# Launcher build gating and progress design

**Date:** 2026-12-21
**Status:** approved by the user on 2026-12-21

## Intent

Make the in-launcher game-code build trustworthy: Play stays locked until a usable `pcgame` library exists, and the build reports which stage is running, how far along it is, and what it is working on.

## Goals

- Disable Play (button and Enter shortcut) until `exefs/main`, `romfs/`, and the built `pcgame` library all exist and no build is running.
- Explain exactly what is missing via status text and tooltip.
- Show a persistent build progress panel on the Play and Game Files tabs with stage label, percent, counts, and current work item.
- Report real generation progress from `tools/gen.py`, per-file compile progress, and link/final states.
- Unlock Play automatically after a successful build.
- Keep the existing build log available for errors and details.

## Non-goals

- No automatic build on clicking Play; the user triggers Generate & Build explicitly.
- No change to the generator output or compiler toolchain.
- No new external dependencies or separate console window.

## Approaches

1. **Structured build events (chosen):** `gen.py` emits a small `@@PAPERCUT-PROGRESS` protocol line; the launcher parses it and tracks stage transitions in `BuildState`. Accurate percentages and clear stage labels.
2. **Log scraping:** reuse existing human log lines. Less code, but compile progress is missing and percentages are guesses.
3. **Separate build window:** clearer console, but breaks the launcher flow and adds window lifecycle complexity.

## Design

- Add a small C module `runtime/build_progress.{c,h}` holding a plain progress snapshot, parsing `@@PAPERCUT-PROGRESS <phase> <done> <total> <detail>` lines, and mapping stage fractions to an overall percentage (`preparing 0–2%`, `generating 2–40%`, `compiling 40–97%`, `linking 97–100%`).
- `tools/gen.py` emits generation progress weighted by module image size, including the active module and function/file counts.
- Launcher `BuildState` owns a `PcBuildProgress` protected by its existing mutex, updates it from generator lines and worker compile counters, and exposes snapshots to the UI.
- Add a paper-craft progress widget in `runtime/ui/paper_theme.{cpp,h}` (rounded track, animated stripes while active, stage/percent/detail, failure/cancel colours).
- Render the widget on the Play tab while building or after a build attempt, and above the log on the Game Files tab. The hero pill shows `Building… NN%` while active.
- Play gating uses `has_exefs && has_romfs && has_pcgame && !build_running`; the Enter shortcut uses the same flag.
- Resolve the generated layout path through the same data/development location used by the builder so packaged builds report it correctly.

## Verification

- Unit test the progress parser, clamping, and overall stage mapping.
- Test that the generator emits the protocol.
- Compile the launcher and run the gated suite (`SNIPPERCLIPS_V100_ROMFS="$(pwd)/extracted/romfs" ./scripts/run_tests.sh`), `toolchain::test_repo_safety`, and `python3 tools/status_bars.py --check`.
