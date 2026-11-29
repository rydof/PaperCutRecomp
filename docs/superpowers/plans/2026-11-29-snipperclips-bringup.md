# Snipperclips Bring-up Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build Paper Cut's own, testable M0–M5 foundation: parse and lay out the base game's seven NSO modules, lift them into a local `pcgame` library, load and relocate that library in a minimal host, and record the furthest boot point honestly.

**Architecture:** Keep Paper Cut's structure and identity. Inspect the Savage Wind projects as technical references and selectively adapt only generic components that pass dependency, game-assumption, and license review. The pipeline is Python NSO parsing/layout/import analysis → AArch64-to-C generation → `pcgame` library → C host loader/dispatch/kernel → named boot diagnostics. M6 is evidence-gated: implement only the first service shown to block the actual boot; do not guess a service or protocol before the log exists.

**Tech Stack:** Python 3 (tools: `lz4`, `capstone`, `unicorn`), C11, Make, Linux x86-64/Vulkan as the maintained target, Windows compile compatibility, SDL3 for host platform input/window work when required.

**Spec:** `docs/superpowers/specs/2026-11-29-papercut-recomp-design.md`

## Global Constraints

- Primary target: Snipperclips 1.0.0, title ID `01008E20047DC000`, main build id `93a98177f8bc854f`.
- The 1.1.0 update (`01008E20047DC800`, v65536) is a later target; do not add it in this pass.
- Linux x86-64 with Vulkan is maintained; Windows must keep compiling; macOS is not a target.
- Read only the player's own `exefs/` and `romfs/`; never commit Nintendo files, keys, firmware, assets, fonts, extracted data, generated guest code, disassembly, or saves.
- Use synthetic fixtures in tests and CI. A live-dump check is local-only and must not write dump-derived files into tracked paths.
- Preserve guest FP/SIMD semantics, calling conventions, and compiler flags unless a measured issue requires a separately tested change.
- Keep generated output in ignored `generated/` and build output in ignored `build/`; never hand-edit generated files.
- When adapting code, verify its actual upstream license, retain notices, and document the specific component actually used in `docs/third-party.md`. Inspiration/reference credit is not a claim that code has been reused.
- Local git work is on `test`; do not push, publish, merge, or alter the remote without separate explicit approval.
- Update `docs/STATUS.md` only from test/build/boot evidence; never infer playability from a successful link or stubbed boot.

## Review Focus

- **Truncated, malformed, or internally inconsistent NSOs:** parser fails with a bounded, actionable error and never reads outside the file/image. Pin in `tools/test_nso.py`.
- **Missing, foreign, or reordered modules:** the 1.0.0 layout validates `main`, `subsdk0`–`subsdk4`, and `sdk`, preserves load order, and rejects an unexpected known-version `subsdk`. Pin in `tools/test_layout.py`.
- **Unsupported AArch64 instructions and FP/SIMD edge behavior:** generation identifies the exact module/address/word, and supported arithmetic/flags/vector cases retain reference semantics. Pin in `tools/test_lift.py` and synthetic CPU tests.
- **Import/relocation mismatches:** duplicate exports, unresolved strong imports, weak imports, wrong build ids, and absent required modules produce deterministic diagnostics rather than a silent null call. Pin in import and loader tests.
- **Unsafe output/data paths:** generation cannot overwrite `extracted/`, `romfs/`, `exefs/`, saves, or arbitrary paths supplied as the input dump. Pin in generator path tests and a repository path audit.

---

## File Structure

Create a compact project implementation with these responsibilities; retain the repository's existing docs unless a task below updates them.

| Path | Responsibility |
|---|---|
| `Makefile` | Linux/Windows target selection; `gen`, `all`, `runtime-objs`, `test`, `probe` targets; separate host and game-library compilation flags. |
| `requirements-tools.txt` | Python generator/test dependencies, pinned only where the reference's compatible versions are verified. |
| `tools/nso.py` | Bounded NSO parsing/decompression and dynamic symbol/relocation metadata. |
| `tools/layout.py` | Version-aware module discovery, guest address assignment, validation, `layout.txt`/`layout.c` generation. |
| `tools/imports.py` | Per-module guest/HLE/unresolved import report; no game-specific byte strings or outputs committed. |
| `tools/lifter.py`, `tools/gen.py`, `tools/analyze.py`, `tools/regs.py`, `tools/flags.py`, `tools/passes.py`, `tools/simd_c.py` | AArch64 decoding/lifting and generated C/table output; selectively adapt only reviewed components. |
| `tools/game_sites.py`, `tools/patches.py` | Empty, version-aware site/patch sources for the initial build; no guessed patches. |
| `tools/test_*.py`, `tests/` | Synthetic NSO, layout, lifter, import, ABI, runtime, repository-safety, and status-bar tests. |
| `tools/status_bars.py` | Deterministic weighted status summary and generated SVG progress bars. |
| `runtime/cpu.h`, `runtime/simd*.h` | Guest CPU ABI, memory access, arithmetic and SIMD semantics required by the lifter. |
| `runtime/gamelib.h`, `runtime/gamelib.c`, `tools/gamelib_entry.c` | Paper Cut game-library ABI, validation and load boundary. |
| `runtime/loader.c`, `runtime/dispatch.c` | NSO image map, relocations, export/import resolution, address-to-function dispatch, loud HLE fallback. |
| `runtime/kernel.c`, `runtime/ksync.c`, `runtime/ipc.c`, corresponding headers | Minimum kernel/thread/SVC/HIPC support needed to enter `nn::init::Start` and report the next blocker. |
| `runtime/hle/` | Only import overrides required by the measured target; unresolved imports log name, arguments, and caller. |
| `runtime/main.c`, `runtime/platform/linux.c`, `runtime/platform/windows.c` | CLI, data-root selection, probe, boot sequence, platform memory/logging. Window/graphics initialization is deferred until the boot log requires it. |
| `runtime/services/` | Only a service proven necessary by the first boot blocker; no speculative service stubs in this plan. |
| `.gitignore`, `LICENSE`, `docs/third-party.md`, `docs/STATUS.md`, `docs/architecture.md`, `docs/PAPERCUT-RECOMP.md`, `CHANGELOG.md` | Data-safety, actual source attribution, evidence, debugging and milestone records. |
| `generated/`, `build/` | Local-only generated C and build products; ignored and never committed. |

## Shared Interfaces

Use these interfaces unless source inspection shows a required ABI incompatibility; any change must be made consistently in the producer, consumer, and tests before proceeding:

- `tools/nso.py`: `header(path) -> dict` reports segment offsets/sizes, BSS size, and build id; `Nso(path)` exposes `image`, `size`, `build_id`, `syms`, `relocs`, `imports()`, and `exports()`.
- `tools/layout.py`: `compute(exefs) -> list[tuple[name, base, size, build_id]]`; `problems(layout) -> list[str]`; `checked(exefs)` raises `LayoutError`; `write(layout, outdir)` writes only `layout.txt` and `layout.c` inside `outdir`.
- `tools/imports.py`: `scan(exefs, hle_names) -> ImportReport`; `ImportReport` contains sorted per-module and aggregate guest-resolved, HLE-candidate, weak, and unresolved records; command line is `python tools/imports.py <exefs>`.
- `runtime/cpu.h`: `typedef void (*GuestFn)(Cpu *)`; preserve the guest register/stack/flags/vector-state contract in the reference implementation where it passes the review above.
- `runtime/gamelib.h`: `PcGameModule` contains `name`, `base`, `size`, `build_id`, sorted `fn_addrs`, `fn_ptrs`, and `fn_count`; `PcGameTables` contains `abi`, `id`, `modules`, `module_count`, and `version`; the library exports `pcgame_get_tables(void)`.
- Runtime-facing error APIs return `bool` and write a reason into `(char *error, size_t error_size)` rather than terminating the process. Initial signatures: `gamelib_load(const char *path, char *error, size_t error_size)`, `gamelib_tables(void)`, `loader_load(const char *exefs, const PcGameTables *tables, char *error, size_t error_size)`, `dispatch_init(const PcGameTables *tables, char *error, size_t error_size)`, `dispatch_lookup(uint64_t guest_addr) -> GuestFn`.
- HLE fallback functions use the same `GuestFn` signature, set the guest result register to the documented bring-up value only after logging, and rate-limit repeated logs without suppressing the first call.

---

### Task 1: Repository baseline and source-reuse audit

**Files:**
- Modify: `docs/superpowers/specs/2026-11-29-papercut-recomp-design.md` (mark approved for planning/implementation)
- Create or update: `.gitignore`, `requirements-tools.txt`, `CHANGELOG.md`
- Modify: `docs/third-party.md`, `docs/STATUS.md`
- Test: `tools/test_repo_safety.py`

**Interfaces:**
- Consumes: approved design and current research note.
- Produces: a local-only `test` branch baseline, a reviewed adaptation ledger, and a synthetic safety check that later tasks must keep passing.

- [x] **Step 1: Add repository-safety tests** in `tools/test_repo_safety.py`. Exercise `git check-ignore` on candidate input/output paths and assert that `extracted/`, `generated/`, `build/`, `save/`, `*.keys`, `*.nsp`, and `*.xci` are ignored. Synthetic test-fixture data is enforced by fixture builders in later subsystem tasks, not by inspecting source text.
- [x] **Step 2: Run the safety test against the current tree.** Run: `python3 -m unittest tools.test_repo_safety -v`. Expected: PASS for already-covered ignore rules; any failure identifies the missing pattern or unsafe tracked path.
- [x] **Step 3: Audit candidate upstream components** in the original Savage Wind project, rydof's fork, and LAS Recomp. Record component path, source repository/revision if available, license file, transitive dependencies, game-specific assumptions, and the decision (adapt, reference only, reject) in a temporary local audit; add only verified, actually adapted components to `docs/third-party.md`.
- [x] **Step 4: Add only missing ignore rules and the tool dependency declaration.** Keep `extracted/`, `generated/`, `build/`, caches, saves, logs, fonts, dumps, and keys out of git; use only Python dependencies required for generation/tests.
- [x] **Step 5: Initialize local git on `test` only if no repository exists, stage the approved docs/baseline, inspect staged names, and commit.** Do not push. Confirm `git remote -v` does not trigger authentication or network access; add the documented `origin` URL only if still empty and without contacting it.
- [x] **Step 6: Run the safety test and git ignore audit.** Run: `python3 -m unittest tools.test_repo_safety -v` and `git check-ignore -v extracted/exefs/main generated/main/main.c build/papercut save/slot`. Expected: all four paths are ignored; no test imports or reads the real dump.

### Task 2: Synthetic NSO parsing and Snipperclips layout

**Files:**
- Create or adapt: `tools/nso.py`, `tools/layout.py`
- Create: `tools/test_nso.py`, `tools/test_layout.py`, `tests/fixtures/nso_builder.py`
- Modify: `Makefile` (`test-layout`)

**Interfaces:**
- Consumes: Task 1 safety test and adaptation ledger.
- Produces: the shared `header`, `Nso`, `compute`, `checked`, `problems`, and `write` interfaces above.

- [ ] **Step 1: Write a minimal synthetic NSO builder** in `tests/fixtures/nso_builder.py` and tests for uncompressed segments, build-id extraction, BSS, MOD0 parsing, symbols, and relocations. Use a hand-built fixture with no copyrighted bytes.
- [ ] **Step 2: Add failing malformed-input tests:** truncated header; non-`NSO0` magic; segment extending past EOF; decompression-size mismatch; MOD0 outside the image; missing dynamic-table terminator; out-of-range symbol/string/relocation table. Expect a controlled `NsoError` (introduce this exception type) with source path/field, never `IndexError`/process crash. Run: `python3 -m unittest tools.test_nso tools.test_layout -v`. Expected before implementation: failures for missing `NsoError`/validation, not interpreter crashes.
- [ ] **Step 3: Implement bounded parsing and checked decompression** in `tools/nso.py`. Preserve the reference NSO structure only after the Task 1 review; wrap invalid input in `NsoError`.
- [ ] **Step 4: Add layout tests** for the measured 1.0.0 module IDs/order and exact base arithmetic, 4 KiB rounding, `main`/`sdk` required, missing or unexpected known-version subsdk rejection, unknown build id reporting, and `MODULES_END` overflow. Pin `main` at `0x7000000000` with build id `93a98177f8bc854f`; the known module set is `main`, `subsdk0`–`subsdk4`, `sdk`.
- [ ] **Step 5: Implement layout validation.** Use load order `main`, `subsdk0`…`subsdk9`, `sdk`; for the known main build id `93a98177f8bc854f`, accept only `subsdk0`–`subsdk4`; compute addresses from image sizes, not hardcoded dump sizes. Emit the existing measured table for local comparison, not as the source of truth.
- [ ] **Step 6: Run parser/layout tests.** Run: `python3 -m unittest tools.test_nso tools.test_layout -v`. Expected: all tests pass, including bounds/error cases.
- [ ] **Step 7: Add `make test-layout`, run it, and commit this task.** No real game files are used by the tests.

### Task 3: Import-coverage inventory

**Files:**
- Create: `tools/imports.py`, `tools/test_imports.py`
- Modify: `Makefile` (`test-imports`), `docs/architecture.md`, `docs/STATUS.md`

**Interfaces:**
- Consumes: Task 2 `Nso.imports()`/`exports()` and versioned layout.
- Produces: the shared `scan(exefs, hle_names) -> ImportReport` interface and deterministic text/JSON output for probe/debugging.

- [ ] **Step 1: Add synthetic import classification tests** with two synthetic modules: guest export resolution, host HLE candidate, unresolved strong import, weak import, duplicate export, and same symbol imported by multiple modules. Verify stable sort order and module-level plus aggregate counts. Run: `python3 -m unittest tools.test_imports -v`. Expected before implementation: `ImportReport`/`scan` are missing.
- [ ] **Step 2: Implement `ImportReport` and `scan`.** Guest exports take precedence over HLE candidates; report duplicate exports as explicit diagnostics; never silently mark an unresolved strong symbol covered.
- [ ] **Step 3: Add CLI output tests** for exit status, deterministic output, and JSON parsing. The CLI accepts only a user-provided ExeFS path and must not write a dump-derived report into the repository by default.
- [ ] **Step 4: Run the synthetic tests.** Run: `python3 -m unittest tools.test_imports -v`. Expected: all classification cases pass without game files.
- [ ] **Step 5: Run a local-only comparison against the user's own base ExeFS** when available. Expected reference comparison: 1,214 dynamic imports, with 1,158 guest-resolved, 51 candidate HLE implementations, and 5 unresolved; differences must be investigated, not forced to these constants. Do not store raw symbols, a report, or paths in the repository.
- [ ] **Step 6: Update architecture/status prose to clearly label these counts as reconnaissance and not integrated host coverage, then commit.**

### Task 4: Lifter and all-module code generation

**Files:**
- Create or adapt: `tools/lifter.py`, `tools/gen.py`, `tools/analyze.py`, `tools/regs.py`, `tools/flags.py`, `tools/passes.py`, `tools/simd_c.py`, `tools/game_sites.py`, `tools/patches.py`
- Create: `tools/test_lift.py`, `tools/test_gen.py`
- Modify: `Makefile` (`gen`, `gen-objs`, `test-lift`, `test-gen`), `.gitignore`
- Local ignored outputs only: `generated/`, `build/`

**Interfaces:**
- Consumes: Tasks 1–3, `Nso`, `checked`, and import audit.
- Produces: `make gen` invoking the generator with the user's `extracted/exefs`, creating `generated/layout.txt`, `generated/layout.c`, and per-module generated C/table files; no generated output is tracked.

- [ ] **Step 1: Add synthetic lift tests** for representative arithmetic, conditional flags, direct/indirect branches, load/store width and sign extension, and FP/SIMD behavior supported by the selected lowering mode. Assert exact state transitions using a synthetic `Cpu` input/output, not only generated source text.
- [ ] **Step 2: Add an unsupported-instruction test** asserting the error includes module name, guest address, and instruction word and exits generation nonzero without emitting a partial library that appears successful. Run: `python3 -m unittest tools.test_lift tools.test_gen -v`. Expected before implementation: unsupported decoding or generation test fails with the missing diagnostic.
- [ ] **Step 3: Implement/adapt only the reviewed lifter/generator components.** Keep `game_sites.py`/`patches.py` empty for the base first pass; do not guess binary patches. Preserve source notices and record each actual adaptation.
- [ ] **Step 4: Add a synthetic `gen.py` integration test.** Generate a tiny synthetic module into a temporary directory, verify `layout.txt`, `layout.c`, function address table, pointer table, and generated C compile with the declared C compiler.
- [ ] **Step 5: Add guarded `make gen` and output-path tests.** Default input is `extracted/exefs`; output is exactly `generated/`. Reject an output path inside or equal to `extracted`, `extracted/romfs`, `extracted/exefs`, `save`, or the input directory; never delete existing user files. Assert each rejected path fails before writing or deleting anything.
- [ ] **Step 6: Run Python generator tests.** Run: `python3 -m unittest tools.test_lift tools.test_gen -v`. Expected: synthetic output is reproducible and compiles; unsupported op reports the exact PC.
- [ ] **Step 7: Run `make gen` locally against the user's own base files only.** Record game version/build id, module count, functions per module, unsupported instructions, duration, and output path in a local note first. Do not copy generated C, function names derived from the game, or disassembly into docs/git. If generation fails, fix the lifter with a synthetic regression before retrying.
- [ ] **Step 8: Commit generator sources/tests only; confirm `git status --short` contains no `generated/` or dump-derived files.**

### Task 5: Game-library ABI, guest memory loader, relocations, and dispatch

**Files:**
- Create or adapt: `runtime/cpu.h`, `runtime/simd.h`, `runtime/simd_fp.h`, `runtime/simd_softfma.h`, `runtime/rt.h`
- Create or adapt: `runtime/gamelib.h`, `runtime/gamelib.c`, `runtime/loader.c`, `runtime/dispatch.c`, `runtime/hle.h`, `runtime/hle/unimplemented.c`, `tools/gamelib_entry.c`
- Create: `tests/test_gamelib.c`, `tests/test_loader.c`, `tests/test_dispatch.c`, `tools/test_gamelib_fixture.c`
- Modify: `Makefile` (`pcgame`, `test-runtime`), `docs/third-party.md`

**Interfaces:**
- Consumes: Task 4 generated module table contract and the shared `PcGameModule`, `PcGameTables`, `GuestFn` interfaces.
- Produces: `gamelib_load`, `gamelib_tables`, `loader_load`, `dispatch_init`, and `dispatch_lookup` as defined in Shared Interfaces.

- [ ] **Step 1: Add ABI tests with a synthetic shared library.** Verify supported ABI and id load; wrong ABI, missing symbol, null tables, unsorted function addresses, duplicate module names, and wrong/missing module build id fail with a specific error.
- [ ] **Step 2: Add loader/relocation tests** using synthetic in-memory modules: `R_AARCH64_RELATIVE`, `GLOB_DAT`, `JUMP_SLOT`, relative packed relocations if required by the measured NSOs, guest-to-guest export binding, HLE binding, weak zero import, and unresolved strong import. Assert relocated values and exact failure diagnostics. Run: `make test-runtime`. Expected before implementation: ABI/loader cases fail because the runtime APIs and test fixture do not exist.
- [ ] **Step 3: Implement the stable ABI and library boundary.** Use platform library loading (`dlopen`/`dlsym` on Linux, matching Windows APIs); validate the library id and all module build ids before exposing any table to the loader.
- [ ] **Step 4: Implement safe guest image mapping and relocations.** Map each module at the layout base with the page-rounded size; check segment/image bounds and address overflow; reject duplicate/overlapping ranges; keep mapping state local to the current boot and release it on failure.
- [ ] **Step 5: Implement dispatch and explicit HLE fallback.** Binary-search sorted per-module function tables; log and rate-limit the first unresolved HLE call with name, x0, x1, and LR; never treat unresolved strong imports as a successful guest function.
- [ ] **Step 6: Run runtime unit tests and link a synthetic `pcgame` fixture.** Run: `make test-runtime`. Expected: ABI/relocation/dispatch tests pass without user game files; fixture library loads then rejects mutated metadata as specified.
- [ ] **Step 7: Run `make runtime-objs` and commit.** Preserve only adaptations that pass tests; document actual reused files and notices.

### Task 6: Kernel/SVC entry and minimal boot diagnostics

**Files:**
- Create or adapt: `runtime/kernel.c`, `runtime/kernel.h`, `runtime/ksync.c`, `runtime/ksync.h`, `runtime/ipc.c`, `runtime/ipc.h`
- Create or adapt: `runtime/main.c`, `runtime/platform.h`, `runtime/platform/linux.c`, `runtime/platform/windows.c`, `runtime/paths.c`, `runtime/paths.h`
- Create: `tests/test_kernel.c`, `tests/test_ipc.c`, `tests/test_cli.c`
- Modify: `Makefile` (`papercut`, `probe`, `runtime-objs`, `test`), `docs/PAPERCUT-RECOMP.md`

**Interfaces:**
- Consumes: Task 5 loaded modules/tables and `dispatch_lookup`.
- Produces: a minimal CLI (`papercut --probe`, `papercut [extracted-root]`), an explicit `kernel_init`/guest-thread entry boundary, rate-limited SVC/HIPC diagnostics, and one-line furthest-milestone result.

- [ ] **Step 1: Add synthetic kernel and IPC tests before implementation.** Cover handle allocation/lookup/close, event wait/signal, thread lifecycle/reset, HIPC request header bounds, domain conversion if used, and unsupported SVC logging. Include reset/reboot test proving no guest pointers or handles survive a boot reset.
- [ ] **Step 2: Inspect candidate kernel/IPC components and their reset, synchronization, memory-map, and host-thread assumptions.** Add only components needed to get to `nn::init::Start`; avoid BotW memory-size, title patch, graphics, save, and UI hooks. Read/obey the repository's guest ABI rules. Run the new tests from Step 1 before implementation and verify they fail for the missing interfaces/behavior.
- [ ] **Step 3: Implement kernel/SVC and minimal HIPC support.** Implement known required SVCs from the actual SDK path; unknown SVCs log number, PC, registers and return the defined error rather than silently succeeding. Reset per-boot state through `RT_ON_RESET` where applicable.
- [ ] **Step 4: Implement the boot sequence:** parse/validate the input root; load library; load/relocate modules; initialize dispatch/kernel; locate the known `nn::init::Start` mangled export; initialize the main guest thread using the SDK-provided entry ABI; capture guest faults with PC/LR and recent call context.
- [ ] **Step 5: Make `--probe` non-booting and safe.** It reports the seven module names, guest bases, sizes/build ids, base version match, and library id/presence; a missing library must not prevent a layout-only probe. Invalid path or version mismatch yields nonzero exit and no writes to the input tree.
- [ ] **Step 6: Run synthetic tests and build targets.** Run: `make test` and `make runtime-objs`. Expected: no game files needed for tests, all runtime objects compile on Linux, and the `--probe` argument parser tests pass.
- [ ] **Step 7: Build and verify Windows compilation with the configured UCRT64 toolchain when available.** Record if unavailable rather than claiming Windows validation. Commit with tests and actual platform coverage.

### Task 7: M4/M5 local validation and first-blocker report

**Files:**
- Create: `tools/status_bars.py`, `tools/test_status_bars.py`
- Modify: `docs/STATUS.md`, `docs/architecture.md`, `docs/PAPERCUT-RECOMP.md`, `docs/FAQ.md`, `CHANGELOG.md`, `README.md`
- Test: all synthetic test suites; local-only live game validation

**Interfaces:**
- Consumes: Tasks 1–6, user's local extracted base game, and debug log output.
- Produces: an evidence-backed milestone record and a precise M6 decision; no promise of playability.

- [ ] **Step 1: Run all no-game-data tests from a clean build directory.** Run: `make test`, `tools/venv/bin/python tools/test_layout.py`, `make runtime-objs`, and `git diff --check`. Expected: tests pass and paths remain clean.
- [ ] **Step 2: Run local layout/import tools against the user's own Snipperclips 1.0.0 files.** Confirm the main id `93a98177f8bc854f`, all seven modules, and import counts; store no raw dump-derived report in git.
- [ ] **Step 3: Run `make gen` and `make -j8`.** If OOM-killed, retry `make -j4`. Expected: local generated library builds; if not, report the exact failing module/instruction/toolchain, not a successful milestone.
- [ ] **Step 4: Run `./build/papercut --probe`.** Expected: module layout and IDs are shown, library identity is checked, and no guest code starts.
- [ ] **Step 5: Run `PAPERCUT_LOG=debug ./build/papercut <user-extracted-root>` once and record the furthest milestone, last HLE/SVC/IPC/NVN/guest-fault line, game version, and main build id.** Do not include game files, symbols, generated C, or machine-specific dump paths in tracked docs.
- [ ] **Step 6: Update `docs/STATUS.md` from evidence only.** M4 requires all seven modules loaded/relocated, imports resolved or loudly stubbed, and `nn::init::Start` found. M5 requires SDK init to run to the first service request without an unhandled SVC. A boot that stops earlier records the earlier result, not M4/M5.
- [ ] **Step 7: M6 gate.** If the first blocker is a specific service request whose command, buffers, and expected result can be established from the guest SDK and logs, record those facts and write a separate focused implementation plan with synthetic HIPC tests. Stop for user review before implementing that service. If the protocol cannot yet be established, record the missing evidence and stop; do not return success from a stub or implement speculative graphics/services.
- [ ] **Step 8: Write `tools/test_status_bars.py` first.** Assert 0% remains 0%, weighted inputs calculate exactly, invalid/missing bars fail clearly, and a second run produces no diff. Run: `python3 -m unittest tools.test_status_bars -v`. Expected: FAIL because the status-bar module/CLI is not implemented.
- [ ] **Step 9: Implement `tools/status_bars.py`.** Read progress and weights in `docs/STATUS.md`, compute each area's weighted mean and the 30/25/20/15/10 overall mean, and write deterministic SVG bars without changing unrelated docs. Provide `--check` to verify outputs without writing.
- [ ] **Step 10: Run documentation link/whitespace checks and status-bar generation.** Run: `python3 -m unittest tools.test_status_bars -v`, `python3 tools/status_bars.py --check`, and `git diff --check`. Expected: all local links resolve, weighted outputs match `docs/STATUS.md` and the README summary, and no code/build claim exceeds recorded evidence. Commit docs and tests; do not push.

## Completion Criteria

- Paper Cut's sources and tests can be built without Nintendo files.
- Synthetic NSO/layout/import/lift/library/loader/dispatch/kernel/IPC tests pass.
- All seven target modules can be generated locally from the user's own base dump, or a specific reproducible blocker is recorded without claiming success.
- The app and `pcgame` build locally; `--probe` validates the layout without starting guest code.
- Boot reaches the furthest point established by evidence and emits an actionable blocker.
- No game files, generated code, disassembly, saves, keys, or machine-specific paths enter git history; upstream code reuse is attributed at the component level.
- M6 service implementation remains bounded to the first measured blocker and may require a separate follow-up plan.
- No push, release, or playability claim is made by this plan.
