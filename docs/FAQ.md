# Questions from the workbench

[Back to the README](../README.md)

## Project state

### What is Paper Cut Recomp?

A native static recompilation port of *Snipperclips – Cut it out, together!* (v1.0.0, Nintendo Switch, Unity 5.5 IL2CPP). It translates the game's AArch64 executables into a local native library and runs them with a custom Horizon OS runtime, SDL3 input/audio, and an NVN-to-Vulkan renderer. It is not an emulator.

### Can I play it now?

Yes. Snipperclips 1.0.0 is playable end-to-end on Linux, Windows, and macOS using your own legally obtained extracted game files (`exefs/` and `romfs/`). See [Status](STATUS.md) and [Known Bugs & Gaps](../tests/BUGS_AND_GAPS.md) for the milestone breakdown, known runtime bugs, and unimplemented HLE stubs.

### What features are included?

- **60 fps gameplay** (up to 4K60 on capable GPUs) with Vulkan rendering and persistent pipeline caching.
- **Upscaling & resolution scaling**: Render Scale (`50%`–`200%`), AMD FSR 1 (EASU + RCAS), standalone RCAS sharpening, dynamic resolution, and FSR 3.1 / DLSS (falling back to FSR 1 when motion vectors are unavailable).
- **Audio**: SDL3 `audout:u` playback with device selection and volume control.
- **Controls & dynamic prompts**: SDL3 keyboard and gamepad support, interactive key remapping with conflict swapping, automatic controller detection, and live paper-craft button/keycap icons (Keyboard, Xbox, PlayStation, Switch Pro, Joy-Con).
- **Launcher & in-game menu**: Snipperclips-themed Launcher (`--launcher`) with in-launcher codegen and Save Editor tab, plus an F1 in-game settings menu (`papercut.ini`), persistent saves, GPU selector, and live `perfmon` HUD.

### Why the name “Paper Cut”?

It nods to the paper-craft theme of Snipperclips while giving the project its own name.

## Game files and safety

### Which version is the first target?

The base game (1.0.0), title id `01008E20047DC000`, `main` build id `93a98177f8bc854f`. The 1.1.0 / Plus update (`01008E20047DC800`) is a future target.

### What files does the toolchain expect?

An extracted game folder with `exefs/` and `romfs/` side by side (by default under `extracted/`). See [Game files](game-files.md).

### Where do I get game files?

Use only a copy you are legally entitled to use. This project does not provide game files, keys, firmware, dumping/decryption tools, or instructions for obtaining them.

### Can I use a downloaded NSP?

Paper Cut does not provide or support pirated copies. Follow the laws where you live.

### What must never be shared?

Do not commit or attach game files, assets, fonts, keys, firmware, extracted data, generated game code, or saves. The data-safety rules are in [CONTRIBUTING.md](../CONTRIBUTING.md).

## Building and running

### How do I build and run it?

From the repository root:

```sh
make -j$(nproc) papercut
make gen
make -j$(nproc) pcgame
make launcher
```

Use `PAPERCUT_NVN_UI=1 build/papercut --play` (or `make run`) to launch directly without the launcher, and `./scripts/run_tests.sh` (or `make test`) to run the test suite. See [Linux](linux.md), [Windows](BUILD-windows.md), and [macOS](macos.md) for platform dependencies.

### What hardware is required?

A 64-bit system with a Vulkan-capable GPU, SDL3, and `shaderc`. Linux is the primary development target; Windows (MSYS2 UCRT64) and macOS (Homebrew + MoltenVK) are also supported.

**Known issues**:
- Intel UHD 630 on Linux (Mesa ANV, `PAPERCUT_GPU=0`) currently hits `FATAL: vkWaitSemaphores: -4 (device lost)` during startup.
- Certain in-level background sprites/props currently render with grey horizontal-striped/speckled texture corruption (suspected Tegra block-linear deswizzle or ASTC decode mismatch; foreground gameplay sprites are unaffected).

### How can I help?

Read [CONTRIBUTING.md](../CONTRIBUTING.md), test on your hardware, or open an issue with logs if you hit a bug.

## Copyright

*Snipperclips* is © Nintendo / SFB Games. Paper Cut is an unaffiliated fan project. It does not distribute Nintendo code or assets. The legality of private game extraction varies by location; follow local law. Piracy is not supported.
