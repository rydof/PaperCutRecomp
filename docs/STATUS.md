# Status

[Back to the README](../README.md)

**Target:** Snipperclips Plus v1.1.0 (`01008E20047DC000` + update `01008E20047DC800`), `main` build ID `93a98177f8bc854f90a34b2947fddaf2`.

This is the only supported version, because the project translates that exact build of the game. Snipperclips Plus v1.0.0 (without the update) and the original *Snipperclips* have not been tested and are not expected to work.

The game boots, plays, and saves on Linux. Testing so far covers the menus and a selection of early stages. The full game is expected to be playable, but this is an assumption until a complete playthrough confirms it. The game has been run on an NVIDIA Quadro T1000 Mobile and an Intel UHD 630. Windows and macOS packages are published with each release, but gameplay on them has not been recorded here yet.

Automated tests on the Linux development machine: 299 pass with local game files; 295 pass and 4 are skipped without them. CI passes on Linux, Windows, and macOS. Windows runs the import binding test and the recompiler's tests only, because the C suites need `fork` and `mmap`.

## Performance

Measured on 2026-12-23 on the development laptop, in one stage for 40 seconds per run, with VSync and upscaling off. The game targets 60 fps.

| GPU | 1080p (100% render scale) | 4K (200% render scale) |
|---|---|---|
| NVIDIA Quadro T1000 Mobile | 56 fps | 57 fps |
| Intel UHD 630 | 45 fps | 18 fps |

Values are medians. The slowest frame in each two-second interval typically took about 40 ms on the NVIDIA GPU, so short stutters are visible. A steady 60 fps was not reached in any configuration. The NVIDIA result is about the same at both resolutions, which suggests that the GPU is not the limit there.

## Known issues

| Issue | Details |
|---|---|
| Brief rendering glitch | A thin red line appeared next to a character in one screenshot, under heavy CPU load at 200% render scale. It has not been seen again in 26 further stage visits under the same load, and its cause is not known. |
| Windows and macOS packages up to v0.2.7 | The runtime looked its own functions up in an empty table on these systems, so the game's imports were not connected and the game is not expected to run. Fixed on the development branch, where CI tests it on both systems; no package contains the fix yet. |
| Full playthrough | Not yet carried out. Later stages, stage completion across all worlds, and the ending are untested. |
| Windows and macOS gameplay | Not recorded. |
| Multiplayer matches | Player selection opens, but a full Party or Blitz match, which needs at least two controllers, has not been verified. |

[Bugs and gaps](../tests/BUGS_AND_GAPS.md) lists the bugs fixed so far. [Stubs](../STUBS.md) lists functions that are not implemented.

## Progress

Each percentage is an estimate of how much of a work area has been shown to work, not lines of code or number of tests. Areas count toward the overall figure by the share in their heading, and rows by their weight: x1 supporting, x2 important, x3 essential.

✅ verified · 🔧 in progress · 🗺️ planned · ⛔ blocked

### Recompiler and game code (20%)

| | Work area | Progress | Weight | Evidence |
|---|---|---|---|---|
| ✅ | **NSO parsing** | ![100%](media/progress/100.svg) | x3 | Bounds tests pass; all seven v1.1.0 modules parse |
| ✅ | **Module layout** | ![100%](media/progress/100.svg) | x3 | All seven modules match the expected layout and `main` build ID `93a98177f8bc854f` |
| ✅ | **Lift every module** | ![100%](media/progress/100.svg) | x3 | All seven modules (6,514,238 `.text` words) translate with no unsupported instructions |
| ✅ | **Generated game library** | ![100%](media/progress/100.svg) | x2 | Compiles, loads, and runs on Linux. CI has no game files, so it does not build the library on any platform |
| ✅ | **Instruction coverage** | ![100%](media/progress/100.svg) | x2 | No unsupported instructions. The 161 `rt_udf` sites are 118 data or padding words and 43 intentional guest traps |

### Runtime foundation (18%)

| | Work area | Progress | Weight | Evidence |
|---|---|---|---|---|
| 🔧 | **Kernel and SVC** | ![95%](media/progress/95.svg) | x3 | Threads, synchronization, TLS, memory, and virtual time work in the stages tested. Thread pausing no longer waits forever for a sleeping thread |
| 🔧 | **IPC** | ![95%](media/progress/95.svg) | x3 | HIPC and domain sessions serve all services the game uses; malformed requests, bounds, and session lifetimes are tested |
| 🔧 | **Loader and dispatch** | ![95%](media/progress/95.svg) | x3 | All seven modules load, relocate, and dispatch through a per-thread cache |
| 🔧 | **Host import support** | ![85%](media/progress/85.svg) | x2 | Every import needed to boot and play is resolved; unused imports remain [stubs](../STUBS.md) |
| ✅ | **Game-library boundary** | ![100%](media/progress/100.svg) | x2 | The library ABI is versioned and checked on load; verified with the Linux library |

### Horizon services (14%)

| | Work area | Progress | Weight | Evidence |
|---|---|---|---|---|
| 🔧 | **File system** | ![90%](media/progress/90.svg) | x3 | RomFS, saves, directories, save attributes, patch and add-on storage, and the save editor are tested |
| 🔧 | **Input** | ![90%](media/progress/90.svg) | x2 | Keyboard, gamepads, remapping, and controller detection work; rumble, pairing styles, and unplugging are covered by unit tests |
| 🔧 | **Audio** | ![95%](media/progress/95.svg) | x2 | `audout:u` playback, device selection, and volume work. `audren:u` is not implemented; the game does not need it to play |
| 🔧 | **Display** | ![95%](media/progress/95.svg) | x2 | VI, the Android binder, and the swapchain work. Layer and display queries are tested |
| 🔧 | **Applet lifecycle** | ![90%](media/progress/90.svg) | x1 | The applet proxy supports boot, play, and controller pairing; storage bounds and unknown commands are tested |
| 🔧 | **Time and settings** | ![95%](media/progress/95.svg) | x1 | Clock, time zone, language, region, and firmware queries, plus the network services the game opens at boot, are tested |

### Graphics (NVN → Vulkan) (11%)

| | Work area | Progress | Weight | Evidence |
|---|---|---|---|---|
| ✅ | **NVN startup** | ![100%](media/progress/100.svg) | x3 | Bootstrap, queues, memory pools, and sync objects run live |
| 🔧 | **Objects and command buffers** | ![95%](media/progress/95.svg) | x3 | All commands the game uses are implemented. Transform feedback, separate samplers, and a few unused draws remain [stubs](../STUBS.md) |
| 🔧 | **Shader translation** | ![90%](media/progress/90.svg) | x2 | The game's Maxwell shaders translate to SPIR-V; pipelines are cached on disk |
| ✅ | **First presented frame** | ![100%](media/progress/100.svg) | x2 | Verified at 1920×1080 and 3840×2160 |

### Boot and interaction (7%)

| | Work area | Progress | Weight | Evidence |
|---|---|---|---|---|
| ✅ | **SDK startup** | ![100%](media/progress/100.svg) | x3 | The SDK startup sequence completes |
| ✅ | **Unity startup** | ![100%](media/progress/100.svg) | x3 | Unity 5.5.0p1 starts its files, input, audio, and renderer |
| ✅ | **Title screen** | ![100%](media/progress/100.svg) | x2 | Renders and responds to input |
| ✅ | **First playable stage** | ![100%](media/progress/100.svg) | x2 | A stage loads, responds to input, and saves on Linux with NVIDIA and Intel GPUs |

### Verified gameplay (30%)

These rows count only what has been observed in the running game. The areas above can be nearly complete while this one is not.

| | Work area | Progress | Weight | Evidence |
|---|---|---|---|---|
| 🔧 | **Full playthrough on Linux** | ![10%](media/progress/10.svg) | x3 | Selected early stages load and respond to input. Finishing a stage and reloading the save, later stages, and the ending are unverified |
| 🔧 | **Multiplayer** | ![10%](media/progress/10.svg) | x2 | Player selection opens; no full Party or Blitz match has been played |
| 🔧 | **Steady 60 fps** | ![60%](media/progress/60.svg) | x2 | About 56 fps at 1080p on a Quadro T1000 and 45 fps on a UHD 630, with short stutters; see [Performance](#performance) |
| 🗺️ | **Gameplay on Windows** | ![0%](media/progress/0.svg) | x2 | Not recorded |
| 🗺️ | **Gameplay on macOS** | ![0%](media/progress/0.svg) | x2 | Not recorded |

## Milestones

| ID | Milestone | Status | Exit criterion |
|---|---|---|---|
| M0 | Repository and documentation | ✅ | Repository, build guides, and synthetic tests exist |
| M1 | Layout tools | ✅ | All seven modules are listed with their build IDs |
| M2 | Translation | ✅ | `make gen` translates all seven modules |
| M3 | Application and library | ✅ | `make` builds the runtime and the game library |
| M4 | Loading | ✅ | Modules load and relocate with their imports resolved |
| M5 | SDK startup | ✅ | The SDK starts without an unhandled system call |
| M6 | Services | ✅ | The Horizon services the game needs answer live requests |
| M7 | Unity player | ✅ | Unity starts its files, input, time, and renderer |
| M8 | First frame | ✅ | A frame is presented |
| M9 | Interactive | ✅ | The title screen and stages respond to input |

## Evidence log

Newest first. Entries record what was observed on that date and are not updated afterwards, so older rows can mention features that have since changed.

| Date | Checkpoint | Evidence |
|---|---|---|
| 2026-12-23 | Performance measured again | Median frame rate while playing one stage, 1080p / 4K: NVIDIA Quadro T1000 56.4 / 56.5 fps (lowest two-second interval 50.2 / 46.1), Intel UHD 630 45.3 / 18.2 fps (39.3 / 17.0). VSync and upscaling off, 40 seconds per run. This replaces the 4K figure of 59.8–60.0 fps from 2026-12-02, which was not reproduced. |
| 2026-12-23 | CI and game imports on Windows and macOS | CI passes on Linux, Windows, and macOS. The macOS tests showed that game imports were never bound to the runtime on macOS and Windows; `test-hle-binding` now passes on both. |
| 2026-12-23 | Playtest: rendering, freeze, and crash fixes | Under heavy load, sprites and faces tore on both test GPUs. About 1 in 10 small vertex reads was overwritten by the game while the GPU could still read it; with the frame fence reported on time, none of 810,000 was. Also fixed a freeze during garbage collection and an intermittent crash while a stage loads. After the fixes, two 7-minute runs under load on the NVIDIA GPU made 32 stage visits without a crash, freeze, or lost device. Tests: 293 of 293 with game files, 289 with 4 skipped without. |
| 2026-12-22 | Kernel/IPC/HLE/NVN completeness & 287-test suite | Hardened `SetMemoryPermission` region splitting, `GetInfo` IDs 10/19/23/26/27, `GetResourceLimit*`, `sm:` validation, `vi`/`set`/`set:sys`/`time:a`/`time:s`/`fs`/`am`/`apm`/`hid`, partial+strided `nvnTextureWriteTexels`/`ReadTexels`, and `nvnCommandBufferReportValue` with unit tests. Gated suite passes `287/287 (0 skipped, 0 xfail)` with `SNIPPERCLIPS_ROMFS`; ungated CI passes `283/287`; `make test` and live 15s Vulkan probes on both `PAPERCUT_GPU=0` and `PAPERCUT_GPU=1` pass (`deepest_stage=first_present`, `fault=null`). |
| 2026-12-22 | v0.2.6 packaged launcher, save-slot sync & visual audit | Added `pcgen` v1.1.0 bring-up patches (`tools/patches.py`), Launcher Vulkan auto-enable on Play, incremental `-O2` builds with POSIX process-group cancel cleanup and `PCGAME_ABI=2` stamp, Save Editor hashed `save-<hash>/` slot resolution + legacy parent-save migration, and zero-warning `make papercut`. Gated suite passes `233/233 (0 skipped, 0 xfail)` with `SNIPPERCLIPS_ROMFS`. Live AppImage gameplay verification surfaced grey horizontal-striped/speckled corruption on specific background sprites/props. |
| 2026-12-21 | Launcher build progress & Play gating | Added staged launcher build progress (weighted generator progress events, compile/link counters, paper-craft progress panel) and disabled Play/Enter until `exefs/main`, `romfs/`, and `pcgame` are present with no build running. Unit, generator, and launcher CLI tests pass; gated suite passes `230/230 (0 skipped, 0 xfail)` with `SNIPPERCLIPS_ROMFS`; toolchain `test_repo_safety` and `status_bars --check` pass. |
| 2026-12-21 | Regression coverage expansion | Added malformed save/stream, legacy option, atomic save failure, FS recursive/resource-limit, and AM/set/VI/FS error-path tests. Gated suite passes `227/227 (0 skipped, 0 xfail)` with `SNIPPERCLIPS_ROMFS`; toolchain `test_repo_safety` and `status_bars --check` pass. |
| 2026-12-21 | v1.1.0 47-bug audit closed | Fixed all 47 tracked runtime bugs, HLE stubs, Save Editor bounds, and update/DLC boundaries in [`tests/BUGS_AND_GAPS.md`](../tests/BUGS_AND_GAPS.md). Gated suite `PASS 218/218 (0 skipped, 0 xfail)` with `SNIPPERCLIPS_ROMFS`, toolchain `test_repo_safety` passes, and the six post-fix regressions are resolved (SetHeapSize `R_OUT_OF_RESOURCE`, `gamelib_tables`/`kernel_signal` test stubs, byte-size `set` C-buffer descriptors, audio start-before-pump, and `QUEUE_BUFFER` 16-byte `QueueBufferOutput` reply). |
| 2026-12-18 | v1.1.0 audit & automated test suite | Added unified minimal-token runner (`./scripts/run_tests.sh`): `PASS 168/218 (4 skipped, 46 xfail)` ungated, `PASS 171/218 (0 skipped, 47 xfail)` with `SNIPPERCLIPS_ROMFS`. Surfaced and cataloged 47 real runtime bugs, HLE stubs, and v1.1.0/Plus boundaries in [`tests/BUGS_AND_GAPS.md`](../tests/BUGS_AND_GAPS.md). |
| 2026-12-09 | Save/FS & UI polish | Fixed 4-byte `version.bin`, NRBF order/W5 UI in Save Editor, `fs` `Rename` (`0ceae9c`), footer/tutorial controller icon patching (`de2b0a0`, `0754d2b`), and redundant atlas hash/barrier overhead (`b27d653`). |
| 2026-12-02 | 4K60, upscaling, remapping & dynamic icons | Added Render Scale (`50%`–`200%`), FSR 1, FSR 3.1, DLSS, and RCAS (`4764732`), interactive key remapping and controller detection (`fcaf6ae`), dynamic paper-craft controller icons (`b67b8a9`), and 4K60 texture upload / swapchain fixes (`1ab0e40`, `a06be95`, `d5b280f`). Steady-state 4K (`render_scale=200`) measured at 59.8–60.0 fps on NVIDIA Quadro T1000 Mobile. |
| 2026-12-02 | Cross-platform, saves, launcher & perfmon | Added Windows (MSYS2 UCRT64) and macOS (Homebrew + MoltenVK) platform backends (`5c0fcfd`), portable `-march=x86-64-v2` builds (`8e2b9d7`), persistent saves + Save Editor + `perfmon` HUD (`4de5452`), and modernized Launcher with in-launcher codegen (`568b7cd`). |
| 2026-12-01 | 60 fps, SDL3 audio & ImGui UI | Enabled SDL3 `audout:u` audio playback (`270efea`), preemption/triple-buffering/async shaders/cached ASTC (`80a4091`), ImGui F1 settings menu (`836dae1`), and Snipperclips-themed Launcher (`5bc1e07`). |
| 2026-11-30 | M9 interactive playable level | Fixed Npad single-bit style and verified repeatable input response (`b53cc0b`), scripted navigation to playable level (`77366b9`), and interactive SDL3/Vulkan display (`9dc4b75`). |
| 2026-11-30 | M8 first verified real frame | `PAPERCUT_RT_SHOT` captured a frame (1920x1080 RGBA, 10531 unique colors, nonuniform block std); probe `TIMEOUT` deepest_stage `first_present`, fingerprint `1fc297c8dd3c`, 21574 IPC calls, no guest fault (`59ec5d1`). |
| 2026-11-30 | M6 binder HLE | `make test-binder-hle` passes after adding a regression for reply-Parcel rewinding. Bounded boots reach `BpBinder::transact` code 3 (`DEQUEUE_BUFFER`) and code 1 (`REQUEST_BUFFER`) with HLE replies returning `NO_ERROR`. |
| 2026-11-29 | M5/M6 live bring-up | Game version Snipperclips Plus v1.1.0, main build id `93a98177f8bc854f90a34b2947fddaf2`; seven modules loaded and relocated. Startup entered `nnMain`, opened the 1,240,281,948-byte virtual RomFS, and reached VI/NVDRV. |
| 2026-11-29 | M3/M4 target build | `make -j4 pcgame` linked the locally generated library; `make papercut` built the Linux host. |
| 2026-11-29 | M1/M2 target data | Local layout identified seven modules with main build id `93a98177f8bc854f`; full generation completed. |

## Next steps

1. Find the cause of the rendering glitch listed under known issues.
2. Complete a full playthrough on Linux and record the result.
3. Publish packages with the import fix, and record gameplay on Windows and macOS.
4. Verify a full multiplayer match with two or more controllers.
5. Reach a steady 60 fps on the test laptop.
6. Measure Snipperclips Plus v1.0.0.

## Maintaining this page

Change a percentage only when there is evidence for it, then run `python3 tools/status_bars.py` to redraw the bars. `python3 tools/status_bars.py --check` reports images that are out of date.
