# Paper Cut Recomp

[![Listed on PlayPorted](https://playported.com/badge.svg)](https://playported.com/ports/4236-snipperclips-plus-cut-it-out-together/)

**A native PC port of *Snipperclips Plus – Cut it out, together!* (Nintendo Switch, v1.1.0), built by static recompilation.**

Paper Cut translates the game's AArch64 executables into C, compiles them into a native library on your machine, and runs that library on a custom Horizon OS runtime with SDL3 input and audio and an NVN-to-Vulkan renderer. It is not an emulator.

> [!IMPORTANT]
> **No game files are included.** You must supply files from your own legally obtained copy.
> This project does not provide game files, keys, firmware, dumping or decryption tools, or
> instructions for obtaining them. Game code is generated locally from the files you supply;
> generated code and builds that contain it must not be shared.

## Project status

![Overall milestone progress](docs/media/progress/overall.svg)

The bar is an estimate that combines finished components with gameplay verified in the running game. Most components are done; most of the gameplay still has to be verified.

Snipperclips Plus v1.1.0 boots, plays, and saves on Linux, which is the primary development platform. Based on the stages tested so far, the full game is expected to be playable, but a complete playthrough has not been carried out yet. Windows and macOS packages are published with each release, but gameplay on those two platforms has not been recorded in the project's evidence log yet.

[Status](docs/STATUS.md) lists the milestones, known issues, and the evidence behind each claim.

| Platform | Release package | Tests run by CI | Gameplay |
|---|---|---|---|
| Linux (x86-64) | AppImage | All suites | Selected stages verified on NVIDIA and Intel GPUs |
| Windows (x64) | Zip | Import binding and recompiler tests | Not yet recorded |
| macOS (Apple silicon) | Disk image | Host unit tests | Not yet recorded |

The Windows and macOS packages up to v0.2.7 are not expected to run the game: their runtime did not connect the game's imports to its own functions. v0.2.8 fixes this, but gameplay on either system has not been verified yet; see the [known issues](docs/STATUS.md#known-issues).

## Features

- **Static recompilation**: all seven game modules (`main`, `sdk`, `subsdk0`–`subsdk4`) are translated with no unsupported instructions.
- **Vulkan renderer**: Maxwell shaders are translated to SPIR-V, with a persistent pipeline cache and ASTC/BCn texture decoding.
- **Resolution scaling**: render scale from 50% to 200%, dynamic resolution, AMD FSR 1, and RCAS sharpening.
- **Audio**: SDL3 playback with output device selection and volume control.
- **Input**: keyboard and gamepad support, key remapping, automatic controller detection, and on-screen prompts that match the active device (keyboard, Xbox, PlayStation, Switch Pro, or Joy-Con).
- **Launcher**: guided code generation and build, settings, GPU selection, and a save editor.
- **In-game menu (F1)**: display, audio, and control settings, and a performance overlay.

## Quick start

1. Install the dependencies for your platform: [Linux](docs/linux.md), [Windows](docs/BUILD-windows.md), or [macOS](docs/macos.md).
2. Place your extracted Snipperclips Plus v1.1.0 `exefs/` and `romfs/` folders under `extracted/`. See [Game files](docs/game-files.md).
3. Build the runtime, generate the game library, and start the launcher:

```sh
make -j$(nproc) papercut
make gen
make -j$(nproc) pcgame
make launcher
```

To skip the launcher, use `make run`. To run the automated tests, use `./scripts/run_tests.sh`; see the [test guide](tests/README.md).

## Documentation

| Document | Contents |
|---|---|
| [Status](docs/STATUS.md) | Milestones, known issues, and evidence log |
| [FAQ](docs/FAQ.md) | Common questions |
| [Architecture](docs/architecture.md) | How the recompiler, runtime, services, and renderer fit together |
| [Game files](docs/game-files.md) | Supported version, expected folder layout, and data-safety rules |
| [Bugs and gaps](tests/BUGS_AND_GAPS.md) | Runtime bugs found so far and the regression test for each |
| [Stubs](STUBS.md) | Functions that are not implemented |
| [Boot probe](docs/development/PROBE.md) | Automated boot diagnostics |
| [Changelog](CHANGELOG.md) | Changes by release |
| [Contributing](CONTRIBUTING.md) | How to report bugs and submit changes |

## Credits and copyright

Paper Cut's runtime and renderer are adapted in part from [Savage Wind Recomp](https://github.com/Revivedx/SavageWindRecomp) by Revivedx (MIT). See [third-party credits](docs/third-party.md) for all references and licenses. Development is AI-assisted under human direction and review.

*Snipperclips* is © Nintendo / SFB Games. Paper Cut Recomp is an unaffiliated fan project and is not endorsed by Nintendo. The [MIT License](LICENSE) covers Paper Cut's own code only and grants no rights to the game or its assets. Follow the laws where you live. Piracy is not supported.
