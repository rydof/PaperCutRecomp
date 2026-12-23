# Changelog

Notable changes to Paper Cut Recomp, newest release first.

## Unreleased

### Fixed

- **Corrupted meshes after loading a stage**: missing eyes, stray lines, and stretched shapes, most often in the balloon stage. The runtime reported a ZCull storage size of 0, for which the game's allocator handed out memory that a mesh was still using.
- **Uneven frame rate**: the game's audio mixer ran on the same emulated core as every other game thread and held up about a quarter of all frames. It now runs beside the emulated cores. In the three stages measured, the average rose from 54-58 to 60 fps and the 99th percentile frame time fell from 37-44 to 17 ms.

### Added

- **Debugging**: `PAPERCUT_EPHEMERAL_SAVE=0` lets virtual-time runs use the save directory, and `PAPERCUT_ASYNC_FROM=<frame>` starts asynchronous command execution at a given frame.

## v0.2.8 - 2026-12-23

### Added

- **Kernel and IPC**: memory permission and attribute changes, further `GetInfo` and resource-limit queries, `SynchronizePreemptionState`, and full `sm:` command validation.
- **System services**: clock and time-zone services (`time:u`, `time:a`, `time:s`), `nifm:u`, `bsd:u`, and `set:sys`. `vi`, `fs`, `am`, `apm`, `hid`, `nvdrv`, and `audout:u` cover more commands and return errors for unknown ones.
- **NVN**: partial and strided texture reads and writes, and `ReportValue`.
- **Tests**: the suite now has 299 tests, 4 of which need local game files. CI runs all suites on Linux, the host unit tests on macOS, and the import binding and recompiler tests on Windows.

### Changed

- **Upscaling options** are now Off, FSR 1, and RCAS, alongside render scale from 50% to 200%. FSR 3.1 and DLSS were removed from the settings because the game provides no motion vectors; settings files that select them use FSR 1.
- **Uncapped presentation** falls back to FIFO pacing when the driver does not support `MAILBOX`.
- **Documentation** was revised throughout. Platform support is now described by what has been verified.

### Fixed

- **Torn sprites, letters, and faces**: striped pencil erasers, garbled banner letters, and stretched or missing eyes. The runtime reported the game's frame fence one frame early, so the game overwrote sprite vertices that the GPU was still reading. The fence is now reported on time. `PAPERCUT_GPU_OVERLAP=1` restores the old behavior.
- **Game imports on Windows and macOS**: the runtime looked its own functions up in an empty table on these systems, so the game's imports were not connected.
- **Windows build** and the tests on Linux and macOS, which had stopped compiling after v0.2.7.
- **Freeze during garbage collection**: pausing a thread that was asleep, or about to sleep, in `WaitSynchronization` waited forever.
- **Crash while a stage loads**: the record of a finalized memory pool was freed while textures still referred to it, so the game could be given a pool that no longer existed.
- **Reused textures**: a finalize request still in the queue no longer marks a texture as finalized if the game has initialized it again.
- **Reused images** that had been patched for controller icons get their original format back, and the guest heap is prepared for the GPU on the first frame.

## v0.2.7 - 2026-12-22

### Fixed
- **Background & border texture corruption (`runtime/nvn/vulkan/textures.c`, `runtime/nvn/vulkan/exec_copy.c`, `runtime/nvn/vulkan/vk.h`)**:
  - Restored native `VkFormat` via `vk_tex_restore_native_format()` when kept `TexBackend` images previously patched for controller-icon atlases (`BC3` -> `RGBA8`) are reused by non-atlas textures, and guarded mip `level > 0` copies from overwriting patched `RGBA8` mipmaps.
- **"Pair Controllers" `svcBreak` crash & deadlock (`runtime/services/hid.c`, `runtime/services/am.c`)**:
  - Fixed `SetNpadJoyHoldType` (cmd `120`) to read `hold_type` at offset `8` for 16-byte `{aruid, hold_type}` requests, and implemented `GetSupportedNpadStyleSet` (cmd `101`).
  - Returned signaled events for `ISelfController` cmd `9` (`GetLibraryAppletLaunchableEvent`) and `ILibraryAppletAccessor` cmd `0` (`GetAppletStateChangedEvent`), and handled `ILibraryAppletAccessor` cmds `10/20/25/30/100/101` (`PopOutData`) and `ILibraryAppletCreator` cmd `10` (`CreateStorage`).
- **Diagnostics & tests (`runtime/kernel.c`, `tests/test_hid_service.c`, `tests/core_hle/test_os_services.c`)**:
  - Added `kernel_log_guest_chain()` before `svcBreak` and regression tests for `SetNpadJoyHoldType` and `GetLibraryAppletLaunchableEvent`.

## v0.2.6 - 2026-12-22

### Changed
- **Upscaling UI (`runtime/ui/launcher.cpp`, `runtime/ui/ui_menu.cpp`, `runtime/settings.c`)**: Simplified upscaler options to **Off**, **FSR 1**, and **RCAS** (alongside Render Scale `50%`–`200%`), leaving temporal upscaling (FSR 3.1 / DLSS) out of scope for this 2D game; legacy `upscaler=fsr3` / `dlss` settings normalize to `fsr1`.

### Fixed
- **Save Editor & game save-slot alignment (`runtime/save_editor.c`, `runtime/ui/launcher.cpp`, `runtime/services/fs.c`)**:
  - Added `save_editor_resolve_slot_dir()` so the Launcher Save Editor reads and writes directly inside the active `save-<16hex>/` slot used by the game instead of the parent `save/` folder.
  - Added automatic one-time migration in `runtime/services/fs.c`: when opening a hashed save slot that does not yet have `save.bin`, any existing `save.bin` / `version.bin` in the parent `save/` folder is copied into the slot automatically.
  - Added unit tests in `tests/input_vfs/test_save_vfs.c` covering hashed slot resolution and legacy parent-save migration (233/233 passing tests).

## v0.2.5 - 2026-12-22

### Changed
- **Full `-O2` for all generated game code (`runtime/ui/launcher.cpp`)**: Restored `-O2` optimization across all generated C units in the Launcher builder for maximum runtime performance, while keeping incremental per-source object caching, atomic `.tmp` writes, POSIX process-group cancel/exit cleanup, and `PCGAME_ABI` stale-build detection.

## v0.2.4 - 2026-12-22

### Changed
- **Upscaling UI (`runtime/ui/launcher.cpp`, `runtime/ui/ui_menu.cpp`, `runtime/settings.c`)**: Simplified upscaler options to **Off**, **FSR 1**, and **RCAS** (alongside Render Scale `50%`–`200%`), leaving temporal upscaling (FSR 3.1 / DLSS) out of scope for this 2D game; legacy `upscaler=fsr3` / `dlss` settings normalize to `fsr1`.

### Fixed
- **In-Launcher incremental builds & mega-function compile speed (`runtime/ui/launcher.cpp`, `runtime/build_progress.c`)**: Packaged builds now use deterministic per-source object names (`main__main_034.o`, `gamelib_entry.o`) with timestamp/header/flags checking and atomic `.tmp` writes, skipping unchanged units instead of recompiling all 793 files from scratch. Oversized generated units with functions >= 4,000 lines (such as `main_034.c`'s 15,084-line function) are automatically compiled at `-O0`, eliminating the 10–35 minute 97% build stall.
- **Clean build cancellation & exit cleanup (`runtime/ui/launcher.cpp`)**: POSIX `run_cmd_capture` now spawns child processes in their own process group (`setpgid`) and terminates the entire process group (`SIGTERM` → `SIGKILL`) on cancel or Launcher exit, preventing orphaned `zig` / `zig clang` processes from holding `zig-cache` locks.
- **Stale `pcgame` ABI detection (`runtime/gamelib.h`, `runtime/gamelib.c`, `Makefile`, `runtime/ui/launcher.cpp`)**: Bumped `PCGAME_ABI` to `2` with a sidecar `pcgame.abi` stamp so the Launcher flags older pre-`v0.2.4` libraries as **Rebuild Required** instead of allowing Play to crash on boot.
- **Boot probe (`tools/probe.py`)**: Custom `--build-command` overrides now always execute even when `make -q pcgame papercut` reports up to date.

## v0.2.3 - 2026-12-22

### Changed
- **Upscaling UI (`runtime/ui/launcher.cpp`, `runtime/ui/ui_menu.cpp`, `runtime/settings.c`)**: Simplified upscaler options to **Off**, **FSR 1**, and **RCAS** (alongside Render Scale `50%`–`200%`), leaving temporal upscaling (FSR 3.1 / DLSS) out of scope for this 2D game; legacy `upscaler=fsr3` / `dlss` settings normalize to `fsr1`.

### Fixed
- **Code generation (`pcgen` / `tools/gen.py`)**: Emitted the three required Snipperclips Plus v1.1.0 bring-up patches (`sdk` `0x73db8`, `subsdk3` `0x397c8`, `subsdk3` `0x8fddc`) via `tools/patches.py`, resolving the `SIGABRT` (`rt_udf` trap) crash on boot for freshly generated `pcgame` libraries in packaged releases and `make gen` builds.
- **Testing**: Added unit tests for `patches.module_patches` in `tools/test_gen.py`, bringing the full automated regression suite to 231 passing tests (0 skipped, 0 xfail).

### Upgrade Note
- Users who previously generated `pcgame` with `v0.1.0`–`v0.2.2` should click **Generate & Build Game Code** once in the Launcher (**Game Files** tab) so `pcgen` rebuilds the local game library with these patches.

## v0.2.2 - 2026-12-22

### Added
- Added the official PlayPorted badge to `README.md`.

### Changed
- **Upscaling UI (`runtime/ui/launcher.cpp`, `runtime/ui/ui_menu.cpp`, `runtime/settings.c`)**: Simplified upscaler options to **Off**, **FSR 1**, and **RCAS** (alongside Render Scale `50%`–`200%`), leaving temporal upscaling (FSR 3.1 / DLSS) out of scope for this 2D game; legacy `upscaler=fsr3` / `dlss` settings normalize to `fsr1`.

### Fixed
- Starting the game from `--launcher` without `PAPERCUT_NVN_UI=1` set now enables the Vulkan UI backend automatically when Play is clicked, instead of falling back to the headless synthetic loop.
- Aligned SDL video driver selection (`x11` when `DISPLAY` is set and `SDL_VIDEODRIVER` is unset) and trailing-slash normalization between the launcher and game runtime.
- Aligned Windows `gamelib` fallback path (`<exe_dir>\data`) with the packaged launcher output directory when `LOCALAPPDATA` is unset.
- Fixed `-Wformat` warnings in `runtime/kernel.c` and `runtime/loader.c` so `make papercut` builds cleanly with zero warnings.

## v0.2.1 - 2026-12-21

### Added
- Launcher build progress and Play gating: generation, compilation, and linking now report staged progress with an overall percentage, and Play (including the Enter shortcut) stays disabled until `exefs/main`, `romfs/`, and the built `pcgame` library are present with no build running.
- Expanded the gated regression suite to 230 passing tests, covering the build-progress model/parser, generator progress protocol, and launcher CLI paths.

## v0.2.0 - 2026-12-21

### Added
- Expanded the gated regression suite to 227 passing tests, covering malformed save streams, legacy option decoding, atomic save failure cleanup, FS storage/node errors, recursive directory trees, save-root limits, and runtime error/stub dispatch paths across AM, set, VI, and FS.

### Changed
- **Upscaling UI (`runtime/ui/launcher.cpp`, `runtime/ui/ui_menu.cpp`, `runtime/settings.c`)**: Simplified upscaler options to **Off**, **FSR 1**, and **RCAS** (alongside Render Scale `50%`–`200%`), leaving temporal upscaling (FSR 3.1 / DLSS) out of scope for this 2D game; legacy `upscaler=fsr3` / `dlss` settings normalize to `fsr1`.

### Fixed
- Hardened the runtime for update/DLC edge cases by fixing all 47 tracked bugs in `tests/BUGS_AND_GAPS.md`:
  - **CPU, kernel & IPC**: atomic 128/64-bit exclusive pairs (`ldxp`/`stxp`), `SetHeapSize` 2 MiB alignment and `OutOfResource` propagation, handle-type and invalid-close validation, `setjmp` slot reuse, IPC descriptor/TLS bounds, `SFCI` validation, domain refcounting and root-close lifecycle, boot-time service registration, and NPDM `ACI0` program ID parsing.
  - **Horizon services**: unknown-command and bounds validation for `set`, `nvdrv`, `vi`, `am`, and `audout`; `vi:u`/`vi:s` dispatch; binder `QUEUE_BUFFER` replies; applet creator/accessor and `lm` packet validation; audio queue/flush/volume/close fixes; HID disconnect, handheld, SL/SR, and style/assignment reporting; FS directory cursor, save-root creation, recursive cleanup, patch/AOC storage, and save-attribute routing; Save Editor metadata, bounds, and `version.bin` validation.
  - **Graphics**: NVN level-shift and unknown-format guards, truncated shader-blob rejection, native-window/layout getters, and negative texture-index rejection.

## v0.1.0 - 2026-12-10

### Added
- **Full Snipperclips Plus v1.1.0 recompilation pipeline**: Lifts all seven Switch NSO modules (`main`, `sdk`, `subsdk0`–`subsdk4`) into a local native library (`pcgame.so` / `pcgame.dll` / `pcgame.dylib`).
- **NVN-to-Vulkan renderer**: Maxwell-to-SPIR-V shader translation, ASTC/BCn texture decoding, triple-buffered swapchain, and persistent Vulkan pipeline cache.
- **Upscaling & resolution scaling**: Render Scale (`50%`–`200%`), AMD FSR 1 (EASU + RCAS), standalone RCAS sharpening, dynamic resolution, and temporal upscalers (FSR 3.1 / DLSS when motion vectors are available, falling back to FSR 1).
- **Audio**: SDL3 `audout:u` playback with output device selection and volume control.
- **Input & dynamic prompts**: SDL3 keyboard and gamepad support, interactive key remapping with conflict swapping, automatic controller detection, and dynamic paper-craft button/keycap icon patching (Keyboard, Xbox, PlayStation, Switch Pro, Joy-Con).
- **Launcher, settings & Save Editor**: Snipperclips-themed Launcher (`--launcher`) with in-launcher codegen and Save Editor tab, F1 in-game settings menu (`papercut.ini`), persistent saves, GPU selector, and live `perfmon` HUD overlay.
- **Cross-platform support**: Windows (MSYS2 UCRT64) and macOS (Homebrew + MoltenVK) platform backends, portable `-march=x86-64-v2` builds (`NATIVE=1` opt-in), and GitHub Actions CI.

### Performance
- Lock-free per-thread direct-mapped dispatch cache.
- Preemption, async shader compilation, cached ASTC decode, and exponential backoff for static texture dirty-checking.
- Eliminated redundant `CopyBufferToTexture` pre-uploads and WC staging read-backs, for faster loading. (The 4K 60 fps originally stated here was not reproduced on 2026-12-23; see [Status](docs/STATUS.md#performance).)

### Changed
- **Upscaling UI (`runtime/ui/launcher.cpp`, `runtime/ui/ui_menu.cpp`, `runtime/settings.c`)**: Simplified upscaler options to **Off**, **FSR 1**, and **RCAS** (alongside Render Scale `50%`–`200%`), leaving temporal upscaling (FSR 3.1 / DLSS) out of scope for this 2D game; legacy `upscaler=fsr3` / `dlss` settings normalize to `fsr1`.

### Fixed
- Excluded block-compressed textures (BCn/ASTC) from resolution scaling and prevented per-frame swapchain recreation on VSync fallback / borderless fullscreen.
- Repaired save editor NRBF format, `version.bin` (4-byte) writes, `fs` `Rename`, and controller button prompt atlas patching.
