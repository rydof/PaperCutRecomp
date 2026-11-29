# Design Specification: Paper Cut Recomp

**Date:** 2026-11-29
**Status:** approved by the user on 2026-11-29; implementation plan prepared
**Target:** *Snipperclips – Cut it out, together!* / *Snipperclips Plus* (Nintendo Switch)
**Inspiration:** [Savage Wind Recomp](https://github.com/Revivedx/SavageWindRecomp) by Revivedx (MIT)
**Implementation reference:** [rydof's more complete fork](https://github.com/rydof/SavageWindRecomp) (MIT)
**Lineage:** [LAS Recomp](https://github.com/peiikai/LASRecomp) (MIT)
**Workspace:** `/home/vlad/Programming/VibeCoded_Projects/PaperCutRecomp`
**Remote (`origin`):** `https://github.com/rydof/PaperCutRecomp` (private, empty at design time; accessible to the current `gh` account, `rydof`)
**Branch proposal:** `main` for releases, `test` for development (chosen for this repository)

---

## 1. Intent & Why

Build a native, statically recompiled PC version of *Snipperclips*, informed by the
static-recompilation work in Savage Wind Recomp. Study its more complete fork as an
implementation reference, and selectively adapt generic, MIT-licensed components where
that is technically useful; keep the project structure, game-specific work, and
Snipperclips runtime decisions distinct.

- take the player's own extracted Switch game files (`exefs/` + `romfs/`),
- lift every AArch64 NSO module to C on the player's machine,
- load that generated code into a small host runtime that reimplements Horizon OS,
- translate the game's NVN graphics to Vulkan,
- and never distribute a single Nintendo file.

Savage Wind demonstrates that static recompilation can work end to end for a large
Switch title. Snipperclips is a smaller game with a different engine generation (Unity
5.5 IL2CPP instead of a bespoke Nintendo engine), so it is a distinct technical target:
this work will determine which parts of the approach generalise and which need new
solutions.

The first deliverable is **not** a finished game. It is a compiling, running scaffold
that lifts all seven modules, boots as far as the service layer allows, and reports
exactly where it stops. That evidence then drives the next milestone.

---

## 2. What the target actually is (measured, not assumed)

These facts were read from the dump in this workspace. They are the foundation of the
plan; if a fact changes, the plan changes.

| Fact | Value | How it was read |
|---|---|---|
| Base title ID | `01008E20047DC000` | NSP filename |
| Update title ID / version | `01008E20047DC800`, v65536 (1.1.0) | NSP filename |
| Dump in workspace | base game, main build id `93a98177f8bc854f` | NSO header |
| Engine | Unity **5.5.0p1**, IL2CPP | `globalgamemanagers` header; `libil2cpp` strings |
| Game code location | Unity engine + IL2CPP game code in `exefs/main` | strings |
| NVN | `nvnBootstrapLoader` in `main`; NVN middleware in `subsdk3` | strings |
| Audio | `nn::audio` in `sdk`; Unity audio objects in `subsdk0` | strings |
| ROM size | ~1.2 GB, 307 files, 114 `level*` scenes | `romfs/` |
| IL2CPP metadata | `romfs/Data/Managed/Metadata/global-metadata.dat` (3.2 MB) | `romfs/` |

### Modules and layout

The Switch loader places modules back to back in load order. `tools/layout.py`
computed this layout from the dump (no `rtld`; the host runtime replaces it):

```
main     0x7000000000 - 0x7001cdc000   28.9 MiB   build 93a98177f8bc854f
subsdk0  0x7001cdc000 - 0x7002397000    6.7 MiB   build 85368bf46af9812d
subsdk1  0x7002397000 - 0x70023db000    0.3 MiB   build ee4059d22a241707
subsdk2  0x70023db000 - 0x70023e6000    0.0 MiB   build a84a504a1a7409fb
subsdk3  0x70023e6000 - 0x7002590000    1.7 MiB   build 8afe48042b1ba5cf
subsdk4  0x7002590000 - 0x70025c2000    0.2 MiB   build 417c83b5f604c1d7
sdk      0x70025c2000 - 0x7002d27000    7.4 MiB   build e8486fb9dff8295a
```

`main` is almost exactly the size of Savage Wind's `main` (30.6 MiB), so the lifter's
existing scale assumptions hold.

### Import surface

All seven modules together reference **1,214 dynamic imports**:

| Resolution | Count | Meaning |
|---|---:|---|
| Resolved by another guest module | 1,158 | The real `sdk`/engine code runs; the host does not have to implement it |
| Already covered by Savage Wind HLE | 51 | `hid`, `movie`, `audio`, `vi`, `pl`, `mem`, `lmem`, `nvn`, `time`, `swkbd`, `nvnBootstrapLoader` |
| Unresolved — needs an HLE stub | 5 | `__rel_dyn_{start,end}`, `__rel_plt_{start,end}`, `nnosGetDefaultUserExceptionStackForApplication` |

This is the single most encouraging measurement in the reconnaissance. The runtime
does **not** need to reimplement Unity or the Switch SDK: those are guest code and get
lifted. It needs the kernel, IPC, the system services the SDK talks to, and NVN.

### Kernel surface

`subsdk3` and `sdk` contain the SDK's syscall stubs for `svc #0x01` through `svc #0x7f`.
Savage Wind's `runtime/kernel.c` already implements the core set (threads, events,
shared/transfer memory, handles, arbitration, wait/signal, IPC, ticks, debug output,
physical memory). Missing syscalls fall through to a logged default, which is exactly
what a bring-up needs.

---

## 3. Goals, Non-Goals, Anti-Goals

### Goals

1. **Use static recompilation, informed by prior work.** Evaluate mature generic
   components in the Savage Wind lineage and adapt only those that fit Snipperclips;
   give Paper Cut its own project identity and game-specific runtime.
2. **Lift all seven modules** into C and build them into a loadable game library.
3. **Build a host runtime** that loads that library, relocates every module, resolves
   imports, and starts the guest at `nn::init::Start`.
4. **Boot as far as the service layer allows** and produce a precise log of the first
   unimplemented service, syscall, or guest fault.
5. **Ship a complete documentation set**: README, status with progress bars, FAQ,
   game-files guide, build guides, architecture/debugging notes, research notes,
   changelog, contribution rules.
6. **Keep the repository clean**: no game files, keys, firmware, assets, generated
   code, or extracted data, at any point in git history.

### Non-Goals (this pass)

- Completing the game, or promising a playable build.
- Online/network play, achievements, mods, amiibo, photo mode, benchmark, co-op.
- Windows release packaging, macOS support, Steam Deck packaging.
- Controller remapping UI, graphics presets, upscalers, HDR.
- Supporting the 1.1.0 update before the base dump boots. It is a second version
  target, added once the base version reaches a stable milestone.

### Anti-Goals

- Do not copy assets, fonts, shaders, text, music, level files, or generated C into
  the repo.
- Do not ship or link to keys, firmware, dumping tools, or decrypted NSPs.
- Do not copy code from decompilation projects.
- Do not present a stub-filled boot as "working"; the status page must distinguish
  "boots to X" from "playable".
- Do not silently delete or overwrite the user's dump, saves, or settings.

---

## 4. Constraints

- **Player-supplied files only.** The app reads `extracted/exefs` and `extracted/romfs`
  from a folder the player chooses. The repo contains no Nintendo bytes.
- **Generated code is local.** `generated/`, `build/`, `cache/`, `save/` and
  `extracted/` are git-ignored and never published.
- **Linux first.** The development machine is Linux x86-64 with Vulkan. The code keeps
  the existing Windows paths compiling, but Windows is not a release target this pass.
- **Independent project shape.** Paper Cut has its own build identity, source layout,
  docs, and Snipperclips-focused runtime; it is not a renamed Savage Wind distribution.
- **Attribution.** `docs/third-party.md` records inspiration and technical references.
  Any source component actually adapted keeps its applicable license and copyright
  notice; do not imply code reuse that has not happened.
- **`origin` only.** The project lives at `https://github.com/rydof/PaperCutRecomp`.
  Work is committed on `test`; pushing or publishing is a separate, explicitly
  approved step, and the no-Nintendo-files rule is checked before every push.

---

## 5. Approaches considered

### A. Fork the complete Savage Wind tree and adapt it

Copy the working tree (not `.git`), remove BOTW-only features, rename the app and
adapt the generic recompiler/runtime for Snipperclips.

- **Pros:** fastest way to preserve intricate integration details and attempt a boot.
- **Cons:** project structure, naming, and docs would look derivative; extensive
  BOTW-specific assumptions would need untangling; risks obscuring which work is
  actually Snipperclips-specific.

### B. Build a distinct project and selectively adapt generic components — **recommended**

Keep Paper Cut's own repository structure, build identity, docs, status model, and
Snipperclips-focused runtime. Use Savage Wind's original project and rydof's more
complete fork as references; bring over only specific reusable components (for example,
NSO parsing/lifting, a tested generic kernel primitive, or an NVN translation unit)
after checking its dependencies, license, and game-specific assumptions. Each adapted
component retains its source attribution/license, and its changes are recorded.

- **Pros:** distinct project identity; clearer attribution; focuses work on the Unity
  title and avoids carrying unrelated features; still reuses mature components where
  they genuinely fit.
- **Cons:** more integration and verification work; the reusable boundary must be
  discovered carefully; potentially slower to first boot than copying the whole tree.

### C. Keep Savage Wind as an upstream submodule and build Snipperclips as an overlay

Keep the source project unmodified as a submodule and add a Snipperclips layer that
selects files and overrides the build.

- **Pros:** provenance is explicit and upstream fixes can be compared easily.
- **Cons:** the Makefile is not multi-game; overlays are fragile; BotW assumptions remain
  coupled to the runtime; the result still feels like a derivative rather than its own
  project.

### Recommendation

**Approach B.** It best addresses the goal of a distinct Snipperclips project while
allowing meaningful code reuse. “As much code as possible” should mean as much
technically reusable code as is justified—not copying the whole tree. We will verify
each candidate component, preserve its license and attribution, and write Snipperclips-
specific runtime code where the existing implementation does not fit.

---

## 6. Architecture

### 6.1 Repository layout

```
PaperCutRecomp/
├── README.md                 project overview, setup, status summary
├── LICENSE                   MIT + attribution
├── CONTRIBUTING.md           the no-Nintendo-files rule and workflow
├── AGENTS.md                 rules for AI/human contributors
├── CHANGELOG.md              dated, evidence-based
├── Makefile                  gen / build / test, app + game library
├── tools/                    NSO loading, layout, lifting, codegen, patches, probes
│   ├── nso.py                NSO decompression + MOD0/dynamic parsing
│   ├── layout.py             module addresses and layout.txt/layout.c
│   ├── lifter.py             AArch64 → C instruction lifting
│   ├── gen.py                whole-module code generation
│   ├── regs.py / flags.py    register/flag local optimisation
│   ├── game_sites.py         Snipperclips site table (starts empty)
│   ├── patches.py            Snipperclips patches (starts empty)
│   └── imports.py            new: import/HLE coverage report
├── runtime/
│   ├── main.c                minimal boot: paths, gamelib, loader, init
│   ├── loader.c              NSO load, relocation, symbol resolution
│   ├── dispatch.c            guest address → recompiled function; HLE registry
│   ├── gamelib.c             game-library load/validation
│   ├── kernel.c / ipc.c      Horizon kernel and IPC
│   ├── services/             fs, hid, audio, am, vi, time, ...
│   ├── nvn/                  NVN objects, Maxwell translation, Vulkan
│   ├── platform/             linux.c, windows.c
│   └── hle/                  host overrides (setjmp, nvn_boot, yaz0, ...)
├── third_party/              imgui, vma, stb, FidelityFX, ...
├── docs/
│   ├── STATUS.md             the detailed progress table
│   ├── FAQ.md
│   ├── game-files.md
│   ├── linux.md
│   ├── BUILD-windows.md
│   ├── architecture.md       this design, made concrete
│   ├── PAPERCUT-RECOMP.md  debugging notes (the SAVAGE-WIND.md analogue)
│   ├── third-party.md
│   ├── research/             measured findings, dated
│   ├── media/progress/       generated SVG bars (not game art)
│   └── superpowers/
│       ├── specs/            this document
│       └── plans/            the implementation plan
└── tests/                    synthetic fixtures and subsystem tests
```

`generated/`, `build/`, `cache/`, `save/`, `extracted/` and `*.log` are ignored.

### 6.2 Recompiler pipeline

The technical flow is informed by the reference implementation; each stage is being implemented or adapted for this target:

1. `tools/nso.py` decompresses each NSO's text/rodata/data segments and parses
   MOD0/dynamic tables.
2. `tools/layout.py` assigns guest bases and writes `layout.txt` + `layout.c`.
3. `tools/gen.py all` lifts each module into chunked C files, emitting a function
   address table and pointer table per module.
4. `tools/lifter.py` translates AArch64 instructions; `regs.py`/`flags.py` keep hot
   registers in C locals.
5. `tools/patches.py` is applied only where a site is known. For the first bring-up
   both `game_sites.py` and `patches.py` are empty and generation uses `--no-sites`.
6. The generated C compiles into `pcgame.so` (Linux) / `pcgame.dll` (Windows), loaded
   by the host at runtime. The app itself contains no game code.

Snipperclips-specific changes:

- `layout.py`'s `GAME_SUBSDKS` table gains the Snipperclips build id with all five
  subsdks, so a stray module is still rejected the way Savage Wind rejects mods.
- `gen.py` is invoked with `--no-sites` until a real site table exists; `--any-version`
  is the fallback once patterns are written.
- A new `tools/imports.py` reproduces the reconnaissance above and is run in CI/tests
  to prove the import surface has not silently grown.

### 6.3 Runtime layers

| Layer | Responsibility | Current plan |
|---|---|---|
| Platform | window, Vulkan instance/device, input events, timing, paths | Inspect reference implementation; adapt only portable pieces needed by the minimal host |
| Kernel | SVC dispatch, threads, events, shared memory, handles | Reuse or reimplement individual primitives after checking assumptions and tests |
| IPC | HIPC request/response, service objects, domain objects | Build around the measured Snipperclips service surface; reference upstream patterns |
| Services | `fs`, `hid`, `audio`, `vi`, `am`, `time`, `set`, `nifm`, `oe`, ... | Implement only services Unity requests; reuse compatible service code with attribution |
| NVN | command buffers, objects, Maxwell shaders → SPIR-V → Vulkan | Validate against Unity's usage; selectively adapt generic translation code |
| HLE | host overrides for symbols the guest cannot provide | Minimal, measured set; do not inherit title-specific hooks |
| Game library | load, validate build id, relocate, dispatch | Design a compact Snipperclips-facing ABI, informed by the reference loader |
| UI | log window, minimal overlay | Original minimal implementation |

BotW-specific features (achievements, amiibo, teleport, collectibles, cheats,
benchmark, online, mods, photo mode, save conversion, update machinery, draw distance,
HDR, upscalers) are outside this project's scope. The repository will contain only
components selected for the Snipperclips target, rather than copying the full source
tree and deleting unrelated features afterward.

### 6.4 Boot sequence

```
main()
  plat_init()                       window / Vulkan / timing
  rt_paths_init()                   data root = folder holding extracted/
  gamelib_load("extracted")         dlopen pcgame, check GAMELIB_ID
  loader_load("extracted/exefs")    map 7 NSOs at layout addresses, relocate
  dispatch_init()                   build guest-address → C-function tables
  kernel_init()                     thread/handle tables
  find nn::init::Start in sdk
  kernel_run_main(Start, stack, prio, init_sdk, init_main, fini_main)
      → sdk initialises, then main's init array
      → Unity player starts
      → Unity calls nn::nvn / nn::audio / nn::fs / nn::hid
      → host services answer or log UNIMPLEMENTED
```

The first run is expected to stop at an unimplemented service or a guest fault. The log
is the deliverable: it names the exact symbol, syscall, or PC.

### 6.5 Module layout and versioning

`layout.txt` is generated from the player's dump, so the app always matches the files
it was built from. The runtime refuses a library whose build id or module size differs.
Version support is explicit:

| Version | Main build id | Status |
|---|---|---|
| 1.0.0 (base) | `93a98177f8bc854f` | first target |
| 1.1.0 (update) | to be measured after extraction | second target |

No game-site table is needed for the first boot. Sites are added only when a specific
hook is required (for example, a frame-rate or input override), and each one is
version-guarded.

### 6.6 HLE and service strategy

- **Prefer guest code.** If the SDK module exports it, run the recompiled SDK code.
  This is why only 51 imports need host code today.
- **Stub unknown imports loudly.** `hle_unimplemented` already logs the name and
  arguments and returns 0. The bring-up uses this as a map, not as a permanent answer.
- **Implement services in dependency order:** kernel → IPC → `sm`/`sf` → `fs` →
  `set`/`time` → `hid` → `vi` → `am`/`oe` → `audio` → `nvn`. Each implementation
  replaces a stub and moves the boot one step.
- **Keep a coverage report.** `tools/imports.py` lists guest-resolved, HLE-covered and
  unresolved imports per module, and `docs/STATUS.md` quotes it.

### 6.7 Graphics

Unity's Switch backend talks NVN. `main` imports `nvnBootstrapLoader`, and `subsdk3`
contains the NVN middleware (`nvnBootstrapLoader`, `nn.nvnflinger.Main`,
`nvnTexturePoolRegister`). The host intercepts `nvnBootstrapLoader` exactly as Savage
Wind does and serves the NVN device/window/texture/command-buffer API.

The Maxwell shader translator and Vulkan renderer are reused unchanged in principle.
Risk: Unity's NVN usage differs from BotW's (window builder, texture pools, memory
pools, sync objects). Each difference appears as an unimplemented NVN function or an
invalid command buffer; both are logged.

### 6.8 Audio

Unity's audio path goes through `nn::audio` in `sdk`, with Unity-side objects in
`subsdk0`. Savage Wind's audio service is the starting point. The first milestone only
needs the service to initialise without crashing; sound is a later milestone.

### 6.9 Input

`nn::hid` is imported by `main` and `sdk`. The host reads SDL gamepad/keyboard state and
answers HID shared-memory reads. Savage Wind's input layer is large and BotW-specific;
the scaffold keeps the HID service and a minimal mapping (A/B/X/Y, sticks, plus/minus,
shoulders), and defers remapping UI.

### 6.10 Filesystem, ROM and saves

- `romfs` is served from the player's `extracted/romfs` directory.
- Unity reads `Data/globalgamemanagers`, `level*`, `resources.assets`, `Managed/`
  and `StreamingAssets/`; the FS service must handle open/read/stat/directory
  enumeration and the SDK's async file API.
- Save data (`nn::fs` save-data mount) is deferred. The first boot does not need it.
- Nothing from `romfs` is copied into the repo; the runtime reads it in place.

### 6.11 UI and settings

The scaffold uses a minimal SDL window and a text log. Savage Wind's ImGui overlay,
launcher, and 13-language settings UI are not ported this pass. Settings are a small
INI (`papercut.ini`) with window size, vsync, log level and data root.

### 6.12 Logging and diagnostics

Every log line is prefixed and timestamped. Required diagnostics:

- module load: name, base, size, symbol count, build id;
- relocation: packed-relative count, imports bound to host stubs;
- `nn::init::Start` address and calling convention;
- each unimplemented HLE call (name, x0/x1, LR), rate-limited;
- each unimplemented SVC (number, PC, registers), rate-limited;
- guest faults: PC, symbol+offset, LR, registers, recent call chain;
- NVN calls and command-buffer errors;
- a final "furthest milestone reached" summary.

A `--probe` mode prints the layout, build ids, import coverage and version without
starting the guest.

---

## 7. Status model and milestones

The status page uses the Savage Wind shape: areas with shares, parts with weights, and
generated SVG bars. Unlike Savage Wind, the first release is honest about being a
bring-up: most areas start near zero and rise only on evidence.

### Milestones

| ID | Milestone | Exit criterion (evidence) |
|---|---|---|
| M0 | Repository and docs | Tree exists, no Nintendo bytes, README/STATUS/FAQ/build docs present, `git status` clean |
| M1 | Layout | `tools/layout.py` prints all 7 modules; `layout.txt`/`layout.c` generated; build ids recorded |
| M2 | Lift | `make gen` completes for all modules; generated function counts recorded; no unsupported-instruction failures |
| M3 | Build | `make -j` links `papercut` and `pcgame.so`; `--probe` runs |
| M4 | Load | Runtime loads and relocates all 7 modules; all imports resolved or stubbed; reaches `nn::init::Start` |
| M5 | SDK init | Guest executes the SDK's init path without an unhandled SVC; first service request logged |
| M6 | Service bring-up | The first blocking service is implemented; boot advances to the next blocker (repeat) |
| M7 | Unity player | Unity's player initialises its file system, input, time and renderer; first frame submitted |
| M8 | First image | A frame is presented (splash/title/black-with-clear) through the NVN→Vulkan path |
| M9 | Interactive | Input reaches the game and the title screen responds |

The scaffold target for this pass is **M0–M4, with M5/M6 attempted and measured**. The
status page records the furthest milestone actually reached, not the intended one.

### Status areas (shares sum to 100%)

| Area | Share | Parts (weight) |
|---|---:|---|
| Recompiler and game code | 30% | NSO loading x3, layout x3, lifting x3, codegen x2, unsupported-instruction coverage x2 |
| Runtime core | 25% | kernel/SVC x3, IPC x3, loader/dispatch x3, HLE registry x2, game-library boundary x2 |
| Horizon services | 20% | fs x3, hid x2, audio x2, vi x2, am/oe x1, time/set x1 |
| Graphics (NVN→Vulkan) | 15% | NVN boot x3, objects/command buffers x3, Maxwell translation x2, first frame x2 |
| Boot and playability | 10% | boots to SDK init x3, boots to Unity x3, title screen x2, playable x2 |

Initial values are set from measurements, not optimism. For example, "lifting" starts
at 100% only after `make gen` succeeds; "first frame" stays 0 until a frame is
presented.

---

## 8. Testing and verification

| Check | Command | Pass condition |
|---|---|---|
| Layout | `tools/venv/bin/python tools/layout.py <exefs>` | 7 modules, no `LayoutError` |
| Import coverage | `tools/venv/bin/python tools/imports.py <exefs>` | report generated; unresolved list matches the documented 5 |
| Generation | `make gen` | exit 0; per-module C and tables written |
| Build | `make -j8` | app and `pcgame.so` link |
| Probe | `./build/papercut --probe` | prints versions, layout, library id |
| Boot | `PAPERCUT_LOG=debug ./build/papercut` | log ends at a named blocker, not an unexplained crash |
| Regression | `make test` | unit tests for layout/imports/codegen fixtures pass |

Tests use synthetic fixtures only. No test reads the user's game files in CI.

---

## 9. Risks and mitigations

| Risk | Likelihood | Impact | Mitigation |
|---|---|---|---|
| Unity 5.5 IL2CPP uses AArch64 instructions/patterns the lifter has not seen | Medium | High | `gen.py` reports unsupported instructions; add lifter cases with synthetic tests; use `--any-version` diagnostics |
| C++ exception unwinding through recompiled frames | Medium | High | Reuse Savage Wind's EH-frame analysis and setjmp/longjmp HLE; log the first unwind; implement the 5 unresolved symbols |
| Unity's NVN usage differs from BotW's | High | High | Intercept `nvnBootstrapLoader`; log every NVN entry point; implement in call order |
| Service semantics differ (fs async, hid shared memory, audio renderer) | High | Medium | Bring up one service at a time; use the log as the backlog |
| Guest code relies on timing/frame pacing | Medium | Medium | Reuse framepace/kernel timing; make frame rate configurable |
| Threading/job system assumptions | Medium | Medium | Kernel already models guest threads; test with 1 and 4 cores |
| Scope creep into "make it playable now" | High | High | Milestones gate the work; status is evidence-based |
| Accidental Nintendo file in git | Low | Critical | `.gitignore` from day one; pre-commit path check; no history import |

---

## 10. Documentation set

Documentation is organized for this project's own audience and bring-up milestones. Savage Wind's docs are a reference for useful topics, not a template to duplicate:

- `README.md`: what it is, what it is not, requirements, setup, current milestone,
  status table, controls (once they exist), copyright.
- `docs/STATUS.md`: detailed areas, parts, weights, evidence links, and the milestone
  log. Regenerated bars via `tools/status_bars.py`.
- `docs/FAQ.md`: "is it playable?", "where are the game files?", "why Unity?",
  "why does it stop at X?", "can I help?".
- `docs/game-files.md`: how to point the app at a legally dumped, extracted game;
  supported versions; no dumping instructions.
- `docs/linux.md`, `docs/BUILD-windows.md`: dependencies and build steps.
- `docs/architecture.md`: the concrete pipeline and runtime layers.
- `docs/PAPERCUT-RECOMP.md`: debugging notes, log formats, common blockers,
  how to add an HLE, how to add a site.
- `docs/research/2026-11-29-bringup.md`: the measurements in section 2, with commands.
- `docs/third-party.md`: licenses and attribution.
- `CHANGELOG.md`: dated entries tied to milestones.

---

## 11. What is left to the builder

- Exact per-file runtime source list for the curated build (derived by compiling and
  removing, not guessed).
- Whether the 1.1.0 update changes the module list or layout (measure after extraction).
- The first real site/patches, if the boot needs them.
- The precise set of services Unity touches first (the boot log answers this).
- NVN entry points Unity uses (the NVN log answers this).
- Whether IL2CPP exceptions are used in a way that needs guest unwinding.

These are deliberately left open: they are measured during M4–M7, not assumed now.

---

## 12. Licensing, attribution and copyright

- Original Paper Cut code: MIT, as described in `LICENSE`.
- Any source components adapted from Savage Wind Recomp, rydof's fork, LAS Recomp,
  Ryujinx or TotK Recomp retain their original license and copyright notice; document
  each actual reuse in `docs/third-party.md` and alongside the relevant source.
- *Snipperclips* is © Nintendo / SFB Games. This is an unaffiliated fan project.
- The repository contains no game code, assets, fonts, keys, firmware, extracted
  files, generated code or saves. Generated code and builds made from the player's
  files contain Nintendo code and are for the player's own use only.
- No instructions for obtaining, dumping or decrypting the game are provided.
