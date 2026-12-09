# Developing Paper Cut on Windows

[Back to the README](../README.md)

Windows is supported via MSYS2 **UCRT64** with Clang and the Vulkan renderer, though Linux remains the primary development target.

## Toolchain

Use the MSYS2 **UCRT64** shell and install the required packages:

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

For the Python lifting/generation tooling (`lz4`, `capstone`, `unicorn`):

```sh
python -m venv tools/venv
tools/venv/Scripts/python.exe -m pip install lz4 capstone unicorn
```

Run `mingw32-make` (or `make`) from the UCRT64 shell so the matching compiler and `pkg-config` are on `PATH`.

## Building & Running

From the repository root:

```sh
mingw32-make -j$(nproc) papercut
mingw32-make gen
mingw32-make -j$(nproc) pcgame
mingw32-make test
```

`mingw32-make papercut` produces `build/papercut.exe`, and `mingw32-make pcgame` (after `make gen` with extracted game files) produces `build/pcgame.dll`. Launch with `PAPERCUT_NVN_UI=1 build/papercut.exe --launcher` (or `--play`).

Keep extracted files and generated game code outside version control. The repository must not contain Nintendo files, assets, keys, firmware, generated game code, or saves. See [Contributing](../CONTRIBUTING.md) for the complete data-safety rules.
