# Status

[Back to the README](../README.md)

This is Paper Cut's evidence board. Percentages describe completion of each listed
milestone criterion, not lines of code, synthetic test count, or effort. A row moves only
when its stated target evidence exists. Area shares add to the overall bar; each row's
weight indicates how central it is (x1 supporting, x2 important, x3 essential). After
changing a percentage or weight, run `python3 tools/status_bars.py`; use
`python3 tools/status_bars.py --check` to detect stale images.

✅ verified · 🔧 in progress · 🗺️ planned · ⛔ blocked

**Current boundary: Snipperclips 1.0.0 (`93a98177f8bc854f90a34b2947fddaf2`) is playable end-to-end on Linux, Windows, and macOS, with all 47 tracked runtime bugs, edge-case gaps, and update/DLC boundaries in [`tests/BUGS_AND_GAPS.md`](../tests/BUGS_AND_GAPS.md) fixed.** Against the user's local 1.0.0 files, all seven modules are lifted, compiled into `pcgame`, and run at 60 fps (up to 4K60) with Vulkan rendering, Maxwell-to-SPIR-V shaders, SDL3 audio (`audout:u`), persistent saves + Save Editor, Launcher & F1 settings menu, upscaling/render scale (FSR 1, FSR 3.1, DLSS, RCAS), interactive key remapping, and dynamic paper-craft controller/keycap icons. Known remaining gaps: Intel UHD 630 (Mesa ANV) hits `vkWaitSemaphores: -4 (device lost)` during startup; certain in-level background sprites/props render with grey horizontal-striped/speckled texture corruption (suspected Tegra block-linear deswizzle or ASTC decode mismatch; foreground sprites are unaffected); Snipperclips 1.1.0 / Plus update support is not yet targeted; and the automated audit (`./scripts/run_tests.sh`) passes `233/233 (0 skipped, 0 xfail)` with `SNIPPERCLIPS_V100_ROMFS`.

### Recompiler and game code (30%)

| | Work area | Progress | Weight | Evidence boundary |
|---|---|---|---|---|
| ✅ | **NSO parsing** | ![100%](media/progress/100.svg) | x3 | Synthetic bounds tests pass; all seven 1.0.0 modules parsed locally for layout and generation |
| ✅ | **Module layout** | ![100%](media/progress/100.svg) | x3 | Local layout matched all seven expected modules and main build id `93a98177f8bc854f` |
| 🔧 | **Lift every module** | ![95%](media/progress/95.svg) | x3 | All seven modules lift and run the full game; rare unused opcodes remain trap-guarded |
| ✅ | **Generated game library** | ![100%](media/progress/100.svg) | x2 | Local `pcgame` shared library compiles and loads across Linux, Windows, and macOS |
| 🔧 | **Instruction coverage** | ![90%](media/progress/90.svg) | x2 | Covers full gameplay path; remaining trap placeholders are audited as encountered |

### Runtime foundation (25%)

| | Work area | Progress | Weight | Evidence boundary |
|---|---|---|---|---|
| 🔧 | **Kernel and SVC** | ![85%](media/progress/85.svg) | x3 | Guest threads, sync, TLS, heap, and virtual-time mode run full gameplay; audited `ldxp`/`stxp` atomicity, `SetHeapSize` alignment, `CloseHandle`/handle-type checks, and `setjmp` slot reuse are fixed |
| 🔧 | **IPC** | ![85%](media/progress/85.svg) | x3 | Live HIPC serves core services; audited `SFCI`/descriptor/TLS bounds, domain refcount/root-close UAF, and minimal `time:u`, `nifm:u`, `bsd:u` boot services are fixed |
| 🔧 | **Loader and dispatch** | ![95%](media/progress/95.svg) | x3 | Seven NSOs map and relocate; lock-free per-thread direct-mapped dispatch cache |
| 🔧 | **Host import support** | ![85%](media/progress/85.svg) | x2 | Required runtime imports resolved for boot/play; audited `rt_setjmp_slot` cap, shifted `svc_name()` trace table, and `binder` `QUEUE_BUFFER` reply are fixed |
| ✅ | **Game-library boundary** | ![100%](media/progress/100.svg) | x2 | Generated library ABI validated across Linux, Windows, and macOS |

### Horizon services (20%)

| | Work area | Progress | Weight | Evidence boundary |
|---|---|---|---|---|
| 🔧 | **File system** | ![85%](media/progress/85.svg) | x3 | Live `fsp-srv` serves RomFS, persistent saves, `Rename`, and NRBF save editing; `IDirectory` cursor, `CreateSaveData`, recursive dir ops, patch/AOC storage, and `FsSaveDataAttribute` routing are fixed; remaining: real v1.1.0 content/schema coverage |
| 🔧 | **Input** | ![85%](media/progress/85.svg) | x2 | SDL3 keyboard/gamepad, remapping, detection, and Npad HLE work for v1.0.0; disconnected attr/battery, handheld shmem sync, `SL`/`SR` mappings, unplug fallback, and HID style/hold/assignment tracking are fixed; remaining: v1.1.0/Plus 2-4P style transitions |
| 🔧 | **Audio** | ![85%](media/progress/85.svg) | x2 | SDL3 `audout:u` playback, device selection, and volume work; stopped-output pump, queue overflow, flush release, >8 close, volume validation, and unknown-command handling are fixed; remaining: newer Horizon audio command coverage |
| 🔧 | **Display** | ![90%](media/progress/90.svg) | x2 | VI (`vi:m`) + Android Binder HLE + SDL3/Vulkan triple-buffered swapchain; `vi:u`/`vi:s` delegate to `vi:m` and `binder` `QUEUE_BUFFER` returns `QueueBufferOutput` + `NO_ERROR` |
| 🔧 | **Applet lifecycle** | ![80%](media/progress/80.svg) | x1 | Applet proxy supports full boot/play; `IStorageAccessor` bounds, `lm` packet validation, `ILibraryAppletCreator` accessor, and `gamelib`-derived display version are fixed |
| 🔧 | **Time and settings** | ![80%](media/progress/80.svg) | x1 | `set` cmd 1, `papercut.ini` persistence, virtual-time mode, `set` command/byte-size checks, and `time:u`/`nifm:u`/`bsd:u` boot services work; remaining: full newer Horizon service surface |

### Graphics (NVN → Vulkan) (15%)

| | Work area | Progress | Weight | Evidence boundary |
|---|---|---|---|---|
| ✅ | **NVN startup** | ![100%](media/progress/100.svg) | x3 | NVN bootstrap, queues, pools, and sync primitives run live |
| 🔧 | **Objects and command buffers** | ![90%](media/progress/90.svg) | x3 | Command buffers, render scale (50%–200%), FSR 1/3.1, DLSS, icon patching, and 4K60 uploads work; `tegra_level` shift clamp, `nvn_format_info` unknown format fallback, native-window/layout getters, and negative index guard are fixed; open: certain background sprites exhibit horizontal-striped/speckled texture corruption (suspected block-linear deswizzle / ASTC decode mismatch) |
| 🔧 | **Shader translation** | ![90%](media/progress/90.svg) | x2 | Maxwell-to-SPIR-V translation with persistent Vulkan pipeline cache; truncated `<0x80` shader blobs are rejected before header reads |
| ✅ | **First presented frame** | ![100%](media/progress/100.svg) | x2 | Verified 1920x1080 and 3840x2160 (4K60) frames presented on Vulkan |

### Boot and interaction (10%)

| | Work area | Progress | Weight | Evidence boundary |
|---|---|---|---|---|
| ✅ | **SDK startup** | ![100%](media/progress/100.svg) | x3 | Explicit SDK startup sequence completes cleanly |
| ✅ | **Unity startup** | ![100%](media/progress/100.svg) | x3 | Unity 5.5.0p1 IL2CPP initializes files, input, audio, and NVN renderer |
| ✅ | **Title screen** | ![100%](media/progress/100.svg) | x2 | Title screen renders and responds to live input |
| ✅ | **Playable level** | ![100%](media/progress/100.svg) | x2 | Scripted and interactive gameplay verified with persistent saves |

## Milestones

| ID | Milestone | Status | Exit criterion | Current evidence |
|---|---|---|---|---|
| M0 | Repository and docs | ✅ verified | Repository, documentation, and synthetic baseline | Docs, build guides (Linux/Windows/macOS), and CI workflow in place |
| M1 | Layout tooling | ✅ verified | Layout tool prints all seven modules with their build ids | Local 1.0.0 layout matched all seven expected modules and main build id `93a98177f8bc854f` |
| M2 | Lift all modules | ✅ verified | `make gen` lifts all seven modules for gameplay | Generated C for all seven modules compiles and runs full gameplay |
| M3 | Build app + library | ✅ verified | `make -j` builds the app and translated game library | `make papercut` and `make pcgame` build cleanly on Linux, Windows, and macOS |
| M4 | Load and relocate | ✅ verified | Modules load and relocate with imports resolved | All seven NSOs load, relocate, and resolve imports |
| M5 | SDK init | ✅ verified | SDK startup completes without unhandled SVC | Explicit SDK startup sequence reaches `nnMain` cleanly |
| M6 | Service bring-up | ✅ verified | Required Horizon services answer live requests | `fsp-srv`, `hid`, `vi`, `nvdrv`, `audout:u`, `am`, and `set` serve live gameplay |
| M7 | Unity player | ✅ verified | Unity initializes its files, input, time, and renderer | Unity 5.5.0p1 initializes and runs at 60 fps |
| M8 | First frame | ✅ verified | A frame is presented | Verified RGBA frames presented on Vulkan up to 4K60 |
| M9 | Interactive | ✅ verified | Input reaches the game; title screen and levels respond | Interactive keyboard and gamepad play verified with persistent saves |

## Evidence log

Newest first. Synthetic checks, builds, target-file measurements, and live boots are
separate kinds of evidence; none is a substitute for another.

| Date | Checkpoint | Evidence |
|---|---|---|
| 2026-12-22 | v0.2.6 packaged launcher, save-slot sync & visual audit | Added `pcgen` v1.0.0 bring-up patches (`tools/patches.py`), Launcher Vulkan auto-enable on Play, incremental `-O2` builds with POSIX process-group cancel cleanup and `PCGAME_ABI=2` stamp, Save Editor hashed `save-<hash>/` slot resolution + legacy parent-save migration, and zero-warning `make papercut`. Gated suite passes `233/233 (0 skipped, 0 xfail)` with `SNIPPERCLIPS_V100_ROMFS`. Live AppImage gameplay verification surfaced grey horizontal-striped/speckled corruption on specific background sprites/props. |
| 2026-12-21 | Launcher build progress & Play gating | Added staged launcher build progress (weighted generator progress events, compile/link counters, paper-craft progress panel) and disabled Play/Enter until `exefs/main`, `romfs/`, and `pcgame` are present with no build running. Unit, generator, and launcher CLI tests pass; gated suite passes `230/230 (0 skipped, 0 xfail)` with `SNIPPERCLIPS_V100_ROMFS`; toolchain `test_repo_safety` and `status_bars --check` pass. |
| 2026-12-21 | Regression coverage expansion | Added malformed save/stream, legacy option, atomic save failure, FS recursive/resource-limit, and AM/set/VI/FS error-path tests. Gated suite passes `227/227 (0 skipped, 0 xfail)` with `SNIPPERCLIPS_V100_ROMFS`; toolchain `test_repo_safety` and `status_bars --check` pass. |
| 2026-12-21 | v1.0.0 47-bug audit closed | Fixed all 47 tracked runtime bugs, HLE stubs, Save Editor bounds, and update/DLC boundaries in [`tests/BUGS_AND_GAPS.md`](../tests/BUGS_AND_GAPS.md). Gated suite `PASS 218/218 (0 skipped, 0 xfail)` with `SNIPPERCLIPS_V100_ROMFS`, toolchain `test_repo_safety` passes, and the six post-fix regressions are resolved (SetHeapSize `R_OUT_OF_RESOURCE`, `gamelib_tables`/`kernel_signal` test stubs, byte-size `set` C-buffer descriptors, audio start-before-pump, and `QUEUE_BUFFER` 16-byte `QueueBufferOutput` reply). |
| 2026-12-18 | v1.0.0 audit & automated test suite | Added unified minimal-token runner (`./scripts/run_tests.sh`): `PASS 168/218 (4 skipped, 46 xfail)` ungated, `PASS 171/218 (0 skipped, 47 xfail)` with `SNIPPERCLIPS_V100_ROMFS`. Surfaced and cataloged 47 real runtime bugs, HLE stubs, and v1.1.0/Plus boundaries in [`tests/BUGS_AND_GAPS.md`](../tests/BUGS_AND_GAPS.md). |
| 2026-12-09 | Save/FS & UI polish | Fixed 4-byte `version.bin`, NRBF order/W5 UI in Save Editor, `fs` `Rename` (`0ceae9c`), footer/tutorial controller icon patching (`de2b0a0`, `0754d2b`), and redundant atlas hash/barrier overhead (`b27d653`). |
| 2026-12-02 | 4K60, upscaling, remapping & dynamic icons | Added Render Scale (`50%`–`200%`), FSR 1, FSR 3.1, DLSS, and RCAS (`4764732`), interactive key remapping and controller detection (`fcaf6ae`), dynamic paper-craft controller icons (`b67b8a9`), and 4K60 texture upload / swapchain fixes (`1ab0e40`, `a06be95`, `d5b280f`). Steady-state 4K (`render_scale=200`) measured at 59.8–60.0 fps on NVIDIA Quadro T1000 Mobile. |
| 2026-12-02 | Cross-platform, saves, launcher & perfmon | Added Windows (MSYS2 UCRT64) and macOS (Homebrew + MoltenVK) platform backends (`5c0fcfd`), portable `-march=x86-64-v2` builds (`8e2b9d7`), persistent saves + Save Editor + `perfmon` HUD (`4de5452`), and modernized Launcher with in-launcher codegen (`568b7cd`). |
| 2026-12-01 | 60 fps, SDL3 audio & ImGui UI | Enabled SDL3 `audout:u` audio playback (`270efea`), preemption/triple-buffering/async shaders/cached ASTC (`80a4091`), ImGui F1 settings menu (`836dae1`), and Snipperclips-themed Launcher (`5bc1e07`). |
| 2026-11-30 | M9 interactive playable level | Fixed Npad single-bit style and verified repeatable input response (`b53cc0b`), scripted navigation to playable level (`77366b9`), and interactive SDL3/Vulkan display (`9dc4b75`). |
| 2026-11-30 | M8 first verified real frame | `PAPERCUT_RT_SHOT` captured `/tmp/opencode/rt_sel100.png` (1920x1080 RGBA, 10531 unique colors, nonuniform block std); probe `TIMEOUT` deepest_stage `first_present`, fingerprint `1fc297c8dd3c`, 21574 IPC calls, no guest fault (`59ec5d1`). |
| 2026-11-30 | M6 binder HLE | `make test-binder-hle` passes after adding a regression for reply-Parcel rewinding. Bounded boots reach `BpBinder::transact` code 3 (`DEQUEUE_BUFFER`) and code 1 (`REQUEST_BUFFER`) with HLE replies returning `NO_ERROR`. |
| 2026-11-29 | M5/M6 live bring-up | Game version 1.0.0, main build id `93a98177f8bc854f90a34b2947fddaf2`; seven modules loaded and relocated. Startup entered `nnMain`, opened the 1,240,281,948-byte virtual RomFS, and reached VI/NVDRV. |
| 2026-11-29 | M3/M4 target build | `make -j4 pcgame` linked the locally generated library; `make papercut` built the Linux host. |
| 2026-11-29 | M1/M2 target data | Local layout identified seven modules with main build id `93a98177f8bc854f`; full generation completed. |

## Next evidence to collect

1. Investigate and fix background sprite horizontal-striped/speckled texture corruption (Tegra block-linear deswizzle / ASTC decode path).
2. Keep the 47-bug regression suite green and validate v1.1.0 / Plus update paths against real update/DLC data when available.
3. Investigate Intel UHD 630 (Mesa ANV, `PAPERCUT_GPU=0`) `vkWaitSemaphores: -4 (device lost)` during startup.
4. Measure and support Snipperclips 1.1.0 / Plus update (`01008E20047DC800`) across RomFS patch/AOC layering, `g_program_id`, style transitions, and Save Editor schema validation.
5. Expand automated CI and cross-platform test coverage across Linux, Windows, and macOS.
