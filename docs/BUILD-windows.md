# Building on Windows

[Back to the README](../README.md)

Windows builds use Clang in the MSYS2 **UCRT64** environment. Gameplay on Windows has not been recorded in the [evidence log](STATUS.md#evidence-log) yet.

> [!WARNING]
> The development branch does not currently compile on Windows; see the [known issues](STATUS.md#known-issues). The v0.2.7 release predates this problem.

## Dependencies

In the MSYS2 **UCRT64** shell:

```sh
pacman -S --needed \
  mingw-w64-ucrt-x86_64-clang \
  mingw-w64-ucrt-x86_64-make \
  mingw-w64-ucrt-x86_64-pkgconf \
  mingw-w64-ucrt-x86_64-sdl3 \
  mingw-w64-ucrt-x86_64-vulkan-loader \
  mingw-w64-ucrt-x86_64-vulkan-headers \
  mingw-w64-ucrt-x86_64-vulkan-memory-allocator \
  mingw-w64-ucrt-x86_64-shaderc \
  mingw-w64-ucrt-x86_64-zlib \
  mingw-w64-ucrt-x86_64-python \
  mingw-w64-ucrt-x86_64-python-pip
```

Install the Python packages used for code generation:

```sh
python -m venv tools/venv
tools/venv/Scripts/python.exe -m pip install -r requirements-tools.txt
```

## Build and run

Place your game files under `extracted/` first; see [Game files](game-files.md). Run these commands from the UCRT64 shell so that the matching compiler and `pkg-config` are on `PATH`:

```sh
mingw32-make -j$(nproc) papercut
mingw32-make gen
mingw32-make -j$(nproc) pcgame
PAPERCUT_NVN_UI=1 build/papercut.exe --launcher
```

This produces `build/papercut.exe` and `build/pcgame.dll`. Use `--play` instead of `--launcher` to start the game directly.

## Tests

CI is set up to run the host unit tests:

```sh
python3 scripts/run_tests.py --suite core_hle,gfx_audio,input_vfs
```
