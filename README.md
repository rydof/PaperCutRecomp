# Paper Cut Recomp

[![Listed on PlayPorted](https://playported.com/badge.svg)](https://playported.com/ports/4236-snipperclips-plus-cut-it-out-together/)

**A native static recompilation port of *Snipperclips Plus – Cut it out, together!* (v1.1.0, Nintendo Switch, Unity 5.5 IL2CPP).**
Paper Cut translates the game's own AArch64 Switch executables into a local native library and pairs it with a custom Horizon OS runtime, SDL3 input/audio, and an NVN-to-Vulkan renderer. It runs natively on Linux, Windows (MSYS2 UCRT64), and macOS (Homebrew + MoltenVK).

> [!IMPORTANT]
> **No game files are included.** The game must come from your own legally obtained copy.
> This project does not provide game files, keys, firmware, dumping/decryption tools, or
> instructions for obtaining them. Game code is generated locally from files you supply;
> generated game code and builds must not be shared.

## On the workbench

![Overall milestone progress](docs/media/progress/overall.svg)

Snipperclips Plus v1.1.0 (`01008E20047DC000` + update `01008E20047DC800`, `main` build id `93a98177f8bc854f`) is playable end-to-end with 60 fps gameplay (up to 4K60), audio, persistent saves, upscaling, and dynamic controller prompts. See [Status](docs/STATUS.md) for the milestone breakdown and [evidence log](docs/STATUS.md#evidence-log).

## Features

- **Static recompilation**: Lifts all seven Switch NSO modules (`main`, `sdk`, `subsdk0`–`subsdk4`) into a local native shared library (`pcgame.so` / `pcgame.dll` / `pcgame.dylib`).
- **NVN-to-Vulkan renderer**: Translates Maxwell shaders to SPIR-V with persistent Vulkan pipeline caching, ASTC/BCn texture decoding, triple-buffered swapchain, and 4K 60fps performance.
- **Upscaling & resolution scaling**: Render Scale (`50%`–`200%` supersampling/downscaling), AMD FSR 1 (EASU + RCAS), standalone RCAS sharpening, dynamic resolution, and temporal upscalers (FSR 3.1 / DLSS when motion vectors are available, falling back to FSR 1).
- **Audio**: SDL3 `audout:u` playback with output device selection and volume control.
- **Input & dynamic prompts**: SDL3 keyboard and gamepad support, interactive key remapping with conflict swapping, automatic controller detection, and live paper-craft button/keycap icon patching (Keyboard, Xbox, PlayStation, Switch Pro, Joy-Con). Single Joy-Con `SL`/`SR` mapping and dynamic HLE controller style transitions are still incomplete (`JoyDual`-fixed on the shmem side).
- **Launcher & in-game menu**: Snipperclips-themed Launcher (`--launcher`) with in-launcher code generation and a Save Editor tab, plus an F1 in-game settings menu (`papercut.ini`), persistent saves, GPU selector, and live performance HUD overlay (`perfmon`).

## Quick start

1. Place your extracted Snipperclips Plus v1.1.0 `exefs/` and `romfs/` folders under `extracted/` (see [Game files](docs/game-files.md)).
2. Build the host runtime, generate the local game library, and launch:

```sh
make -j$(nproc) papercut
make gen
make -j$(nproc) pcgame
make launcher
```

You can also launch directly with `PAPERCUT_NVN_UI=1 build/papercut --play` (or `make run`) to skip the launcher, and run the automated test suite with `./scripts/run_tests.sh` (or `make test` for the legacy Makefile targets). See [tests/README.md](tests/README.md) for runner options (`SNIPPERCLIPS_ROMFS`, `--suite`, `--verbose`).

See the platform guides for dependencies and setup:
- [Linux build notes](docs/linux.md)
- [Windows build notes](docs/BUILD-windows.md)
- [macOS build notes](docs/macos.md)

## Documentation & contributing

- [Status](docs/STATUS.md) — milestone progress, known limitations, and evidence log
- [Known Bugs & Gaps](tests/BUGS_AND_GAPS.md) — 47 verified runtime bugs and HLE gaps (all fixed and covered by regression tests)
- [Stubs](STUBS.md) — unimplemented services and placeholder HLE responses
- [FAQ](docs/FAQ.md) — common questions, hardware notes, and known issues
- [Architecture](docs/architecture.md) — how the recompiler, runtime, services, and renderer fit together
- [Game files](docs/game-files.md) — expected `exefs/` / `romfs/` layout and data-safety rules
- [CONTRIBUTING.md](CONTRIBUTING.md) — how to report bugs and contribute

Never commit or attach Nintendo files, extracted data, generated game code, assets, keys, firmware, or saves. Development is AI-assisted under human direction and review; see [CONTRIBUTING.md](CONTRIBUTING.md) for details.

## Credits and copyright

The original [Savage Wind Recomp](https://github.com/Revivedx/SavageWindRecomp) by Revivedx inspired the project's interest in static recompilation. Paper Cut's target analysis, Snipperclips-specific bring-up, tests, and runtime work are developed for this project. See [third-party credits](docs/third-party.md) for references and license notes.

*Snipperclips* is © Nintendo / SFB Games. Paper Cut Recomp is an unaffiliated fan project, not endorsed by Nintendo. The [MIT License](LICENSE) covers Paper Cut's own code only; it grants no rights to Nintendo's game or assets. Follow the laws where you live. Piracy is not supported.
