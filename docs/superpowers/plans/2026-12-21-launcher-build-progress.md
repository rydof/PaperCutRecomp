# Launcher Build Gating and Progress Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Lock Play until all game inputs and the built game library exist, and show accurate staged build progress in the launcher.

**Architecture:** A small C helper owns the build-progress snapshot, protocol parser, overall stage math, and play-readiness predicate. `tools/gen.py` emits structured progress lines during lifting; the launcher `BuildState` consumes them plus its own compile/link counters, and `paper_theme` renders a progress panel on the Play and Game Files tabs.

**Tech Stack:** C11, C++17, Dear ImGui/Vulkan/SDL3 launcher, Python 3 generator, existing unified test runner.

**Spec:** `docs/superpowers/specs/2026-12-21-launcher-build-progress-design.md`

## Global Constraints

- Never commit `extracted/`, `build/`, `save/`, or `generated/`.
- Keep `tests/BUGS_AND_GAPS.md` 5-column table unchanged.
- Final verification: `SNIPPERCLIPS_V100_ROMFS="$(pwd)/extracted/romfs" ./scripts/run_tests.sh`, `toolchain::test_repo_safety` in that run, `python3 tools/status_bars.py --check`, clean working tree.

## Review Focus

- Generator output lines that are not protocol lines must still reach the build log unchanged; malformed `@@PAPERCUT-PROGRESS` lines must be logged rather than silently swallowed.
- Very long generator details must truncate without overflowing the fixed progress snapshot.
- Failed/cancelled builds must retain the last progress fraction and never unlock Play.
- Play must stay locked when any of `exefs/main`, `romfs/`, `pcgame`, or "build not running" is false, including the Enter shortcut.
- Development-mode builds that have little or nothing to compile must still reach 100% on success.

---

### Task 1: Build progress model and readiness predicate

**Files:**
- Create: `runtime/build_progress.h`
- Create: `runtime/build_progress.c`
- Test: `tests/test_build_progress.c`
- Modify: `Makefile` (`RUNTIME_SOURCES` includes `runtime/build_progress.c`)
- Modify: `tests/suites/legacy.json` (add `test_build_progress` C test)
- Commit: `docs/superpowers/specs/2026-12-21-launcher-build-progress-design.md`, `docs/superpowers/plans/2026-12-21-launcher-build-progress.md` with this task or a preceding docs commit.

**Interfaces:**
- Produces:
  - `typedef enum { PC_BUILD_IDLE, PC_BUILD_PREPARING, PC_BUILD_GENERATING, PC_BUILD_COMPILING, PC_BUILD_LINKING, PC_BUILD_DONE, PC_BUILD_FAILED, PC_BUILD_CANCELLED } PcBuildPhase;`
  - `typedef struct { PcBuildPhase phase; unsigned done; unsigned total; float stage_fraction; float overall; char detail[192]; } PcBuildProgress;`
  - `void pc_build_progress_reset(PcBuildProgress *p);`
  - `void pc_build_progress_set(PcBuildProgress *p, PcBuildPhase phase, float fraction, const char *detail);`
  - `void pc_build_progress_set_counts(PcBuildProgress *p, PcBuildPhase phase, unsigned done, unsigned total, const char *detail);`
  - `bool pc_build_progress_parse_line(PcBuildProgress *p, const char *line);`
  - `float pc_build_progress_overall(const PcBuildProgress *p);`
  - `const char *pc_build_progress_phase_label(PcBuildPhase phase);`
  - `bool pc_build_progress_active(PcBuildPhase phase);`
  - `bool pc_build_ready(bool has_exefs, bool has_romfs, bool has_pcgame, bool build_running);`

- [ ] **Step 1: Write failing tests in `tests/test_build_progress.c`**

Tests use a tiny local `ASSERT` macro returning nonzero on failure and cover:
- `pc_build_ready(1,1,1,0)` true; each false input flips it false.
- reset gives `PC_BUILD_IDLE`, overall `0.0f`.
- stage mapping: prepare `0.5 -> 0.01f`; generate `0.5 -> 0.21f`; compile `0.5 -> 0.685f`; link `1.0 -> 1.0f`; done `1.0f`; failed/cancelled preserve previous overall.
- `pc_build_progress_set_counts` clamps negative/over-total fractions and avoids divide-by-zero for `total == 0`.
- parser accepts `@@PAPERCUT-PROGRESS generate 123 456 main: 123/456 functions`, sets generating, done/total, detail, overall in `(0.02,0.40)`.
- parser rejects a missing prefix, unknown phase token, non-numeric counts, and returns false for ordinary log lines without modifying the snapshot.
- long detail (300 chars) is truncated to `sizeof(detail)-1` with NUL terminator.
- `pc_build_progress_active` true only for preparing/generating/compiling/linking.

- [ ] **Step 2: Run test to confirm failure**

Run: `./scripts/run_tests.sh --suite legacy --filter test_build_progress --verbose` or compile directly; expected failure because `runtime/build_progress.*` does not exist.

- [ ] **Step 3: Implement `runtime/build_progress.h` and `.c`**

Use overall spans: preparing `0.00–0.02`, generating `0.02–0.40`, compiling `0.40–0.97`, linking `0.97–1.00`, done `1.0`. Failed/cancelled leave `overall` and `stage_fraction` as they were. Protocol line format is exactly `@@PAPERCUT-PROGRESS <token> <done> <total> <detail...>` with tokens `prepare`, `generate`, `compile`, `link`, `done`, `fail`, `cancel`; parse with `sscanf` and trim leading detail whitespace plus trailing CR/LF. Copy detail with `snprintf` into `detail`.

- [ ] **Step 4: Wire the test into the build and run it**

Add `tests/test_build_progress` entry to `tests/suites/legacy.json` with sources `tests/test_build_progress.c runtime/build_progress.c`, flags `-std=c11 -D_GNU_SOURCE -O2 -Wall -Wextra -Werror -I. -Iruntime`. Add `runtime/build_progress.c` to `RUNTIME_SOURCES`.

Run: `./scripts/run_tests.sh --suite legacy --filter test_build_progress --verbose`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add docs/superpowers/specs/2026-12-21-launcher-build-progress-design.md \
  docs/superpowers/plans/2026-12-21-launcher-build-progress.md \
  runtime/build_progress.h runtime/build_progress.c \
  tests/test_build_progress.c tests/suites/legacy.json Makefile
git commit -m "feat(launcher): add build progress state and readiness gating"
```

---

### Task 2: Structured generator progress events

**Files:**
- Modify: `tools/gen.py` (add `PROGRESS_PREFIX`, `progress_line`, `emit_progress`; add optional `progress` callback to `generate`; emit weighted progress from the `all` loop)
- Test: `tools/test_gen.py`

**Interfaces:**
- Produces `progress_line(phase: str, done: int, total: int, detail: str) -> str` returning one line without trailing newline, matching Task 1's parser format.
- Consumes nothing from prior tasks.

- [ ] **Step 1: Add failing test in `tools/test_gen.py`**

Import `progress_line` and assert:
- `progress_line("generate", 12, 100, "main: 12/100 functions") == "@@PAPERCUT-PROGRESS generate 12 100 main: 12/100 functions"`.
- `progress_line("done", 1, 1, "")` ends with a single trailing space? To avoid ambiguity, define format with detail always appended after space; test exact expected `"@@PAPERCUT-PROGRESS done 1 1 "`.

- [ ] **Step 2: Run `python3 -m unittest tools.test_gen -v` and confirm import failure**

- [ ] **Step 3: Implement emission in `tools/gen.py`**

Add `PROGRESS_PREFIX`, `progress_line`, `emit_progress`. In `generate(...)`, accept `progress=None`; call it at module start (`0.0`, `"Scanning <name> (<module index>/<count>)"`), after `discover()` (`0.0`, `"<name>: <n> functions discovered"`), after each chunk written (`ci/len(order)`, `"<name>: <ci>/<len(order)> functions, <nchunks> C files"`), and at module end (`1.0`, `"<name>: <n> functions"`). In `all`, compute total weight as sum of layout module sizes (minimum 1), use cumulative weighted done scaled to 1000 total units, emit `generate` events via `emit_progress`, and finish with `emit_progress("generate", 1000, 1000, "C generation complete")`. Keep the existing human-readable `progress` stderr line.

- [ ] **Step 4: Run test**

Run: `python3 -m unittest tools.test_gen -v`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add tools/gen.py tools/test_gen.py
git commit -m "feat(gen): emit structured build progress events"
```

---

### Task 3: Paper-craft progress panel widget

**Files:**
- Modify: `runtime/ui/paper_theme.h`
- Modify: `runtime/ui/paper_theme.cpp`

**Interfaces:**
- Produces `void paper_progress_panel(const char *stage, const char *detail, float fraction, ImVec4 accent, bool active);`
- Consumes nothing from prior tasks.

- [ ] **Step 1: Implement widget**

Add declaration to `paper_theme.h`. In `paper_theme.cpp`, draw a rounded `SoftCream` card with `KraftBorder` outline (about 68 px tall), stage label left, rounded percent right (`0–100%`), a 14 px rounded track, fill clamped `0..1` in `accent`, moving diagonal/vertical light stripes while `active`, and detail text clipped to panel width. Use `ImGui::GetTime()` for animation and `ImGui::PushClipRect` so long details never draw outside the card. Reserve height with `ImGui::Dummy`.

- [ ] **Step 2: Verify launcher compilation**

Run: `make -j"$(nproc)" papercut`
Expected: clean compile/link.

- [ ] **Step 3: Commit**

```bash
git add runtime/ui/paper_theme.h runtime/ui/paper_theme.cpp
git commit -m "feat(ui): add paper-craft build progress panel"
```

---

### Task 4: Launcher build state, Play gating, and progress UI

**Files:**
- Modify: `runtime/ui/launcher.cpp`

**Interfaces:**
- Consumes Task 1 APIs (`PcBuildProgress`, parser, setters, labels, `pc_build_ready`) and Task 3 `paper_progress_panel`.
- Produces internal `BuildState::snapshot()` returning progress plus `running`, `finished`, `exit_code`; `BuildState::generated_dir()` used by UI for `layout.c` status.

- [ ] **Step 1: Extend `BuildState` state and paths**

Add `PcBuildProgress progress` reset in `start()` and snapshot method. Add `generated_dir()`/`output_dir` helpers matching packaged (data dir) and development (`generated`, `build/pcgame.*`) builds. In `append_line`, call `pc_build_progress_parse_line`; protocol lines update state and are not appended to the visible log, ordinary/malformed lines are appended. Update packaged worker: set `PC_BUILD_PREPARING`, `PC_BUILD_GENERATING` before pcgen, `PC_BUILD_COMPILING` with `0/srcs.size()`, increment compile count on each successful unit, `PC_BUILD_LINKING` before link, `PC_BUILD_DONE` on success, `PC_BUILD_FAILED` on failure, `PC_BUILD_CANCELLED` when cancelled. Update dev worker to run `gen.py` and `make -j pcgame` as separate captured commands; count generated `.c` files as compile total and advance on echoed `-c` compile lines; set linking/done/failed/cancelled consistently.

- [ ] **Step 2: Gate Play**

At the start of each frame compute `snap = build_state.snapshot()`, `has_layout` from `BuildState::generated_dir()/layout.c`, and `can_play = pc_build_ready(has_exefs, has_romfs, has_pcgame, snap.running)`. Keep `last_can_play` updated for the event loop; change the Enter-key shortcut to require `last_can_play`. Use the same `can_play` for the disabled Play button. Set tooltip text by precedence: build running → "Build in progress — Play unlocks automatically when it finishes."; missing exefs → existing message; missing romfs; missing pcgame → "Game code has not been built yet. Open Game Files and click Generate & Build." Update hero pill: building shows `Building… NN%` (from overall fraction), ready shows `Ready to Play`, otherwise `Build Required`.

- [ ] **Step 3: Show progress panel**

On Play tab, when `phase != PC_BUILD_IDLE || snap.running`, draw `paper_progress_panel` between the hero and the cards, offsetting the cards' cursor y accordingly. On Game Files tab, draw it above the build log. Use phase label, `progress.detail`, overall fraction, accent `SnipCoral` on failed, `MutedInk` on cancelled, `PaperTeal` otherwise; `active = pc_build_progress_active(phase)`.

- [ ] **Step 4: Verify build and CLI smoke**

Run:
- `make -j"$(nproc)" papercut`
- `./scripts/run_tests.sh --suite legacy --filter test_build_progress`
- `./scripts/run_tests.sh --suite legacy --filter test_launcher_cli`
Expected: compile clean and tests pass.

- [ ] **Step 5: Commit**

```bash
git add runtime/ui/launcher.cpp
git commit -m "feat(launcher): gate Play on built files and show build progress"
```

---

### Task 5: Documentation, status, and full verification

**Files:**
- Modify: `docs/game-files.md` (build progress/readiness note)
- Modify: `docs/STATUS.md` (new suite count and evidence row after full run)
- Possibly modify: `README.md` if launcher instruction says build then play; add one line only if needed.

- [ ] **Step 1: Update docs**

In `docs/game-files.md`, note that the launcher tracks generation/compile/link progress and Play stays disabled until `exefs/main`, `romfs/`, and `pcgame` are present. After running the full suite, update `docs/STATUS.md` suite count (`227` → actual passed count) and add a 2026-12-21 evidence row for the build UI, parser/generator tests, and full suite result.

- [ ] **Step 2: Run full verification**

Run:
- `SNIPPERCLIPS_V100_ROMFS="$(pwd)/extracted/romfs" ./scripts/run_tests.sh`
- `python3 tools/status_bars.py --check`
- `git status -sb` (no tracked/untracked artifacts outside intended files)
Expected: full suite PASS with 0 skipped/0 xfail, `status_bars` exit 0, `test_repo_safety` included and passing.

- [ ] **Step 3: Commit**

```bash
git add docs/game-files.md docs/STATUS.md README.md
git commit -m "docs: record launcher build progress and readiness"
```
