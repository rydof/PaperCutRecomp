# Frequently asked questions

[Back to the README](../README.md)

## About the project

### What is Paper Cut Recomp?

A native PC port of *Snipperclips Plus – Cut it out, together!* (Nintendo Switch, v1.1.0). It translates the game's AArch64 executables into a native library on your machine and runs that library with a custom Horizon OS runtime, SDL3 input and audio, and an NVN-to-Vulkan renderer. It is not an emulator.

### Is it playable?

The stages tested so far are playable on Linux with your own extracted game files. The full game is expected to work, but this has not been confirmed by a complete playthrough. The Windows and macOS packages up to v0.2.7 are not expected to run the game: their runtime did not connect the game's imports to its own functions. The development branch fixes this, but gameplay on either system has not been recorded yet. If you play on one of them, a report is welcome. [Status](STATUS.md) lists the known issues.

### Which upscaling options are available?

Render scale (50%–200%), dynamic resolution, AMD FSR 1, and RCAS sharpening. FSR 3.1 and DLSS are not offered: they need motion vectors, which this 2D game does not provide. Older settings files that select them fall back to FSR 1.

### Why is it called “Paper Cut”?

The name refers to the game's paper-craft theme and keeps the project distinct from the game itself.

## Game files

### Which version of the game is supported?

Snipperclips Plus v1.1.0: title ID `01008E20047DC000` with update `01008E20047DC800`, `main` build ID `93a98177f8bc854f`. Snipperclips Plus v1.0.0 and the original *Snipperclips* (`0100704000B3A000`) are not supported.

### Which files are needed?

An extracted game folder with `exefs/` and `romfs/` side by side, by default under `extracted/`. See [Game files](game-files.md).

### Where can I get the game files?

Use only a copy you are legally entitled to use. This project does not provide game files, keys, firmware, or dumping or decryption tools, and does not explain how to obtain them. It does not support pirated copies.

### What must never be shared?

Game files, assets, fonts, keys, firmware, extracted data, and generated game code, including builds that contain it. See the data rules in [Contributing](../CONTRIBUTING.md).

## Building and running

### How do I build it?

Follow the guide for your platform: [Linux](linux.md), [Windows](BUILD-windows.md), or [macOS](macos.md).

### What hardware do I need?

A 64-bit computer with a Vulkan-capable GPU. Selected stages have been verified on Linux with an NVIDIA Quadro T1000 Mobile and an Intel UHD 630.

### How do I choose a GPU?

Use the GPU selector in the launcher, or set `PAPERCUT_GPU=<index>`.

### I found a bug. What should I do?

Check the known issues in [Status](STATUS.md), then open an issue with the details listed in [Contributing](../CONTRIBUTING.md).

## Copyright

*Snipperclips* is © Nintendo / SFB Games. Paper Cut Recomp is an unaffiliated fan project and does not distribute Nintendo code or assets. The legality of extracting a game for private use varies by country; follow your local law.
