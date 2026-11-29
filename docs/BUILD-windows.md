# Building Paper Cut Recomp on Windows

[Back to the README](../README.md)

Windows is kept compiling but is not a release target during the bring-up. The
supported build environment is MSYS2 UCRT64.

## Prerequisites

1. Install [MSYS2](https://www.msys2.org) and open the **UCRT64** shell.
2. Install the toolchain and dependencies:

```
pacman -S --needed base-devel mingw-w64-ucrt-x86_64-clang \
  mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja \
  mingw-w64-ucrt-x86_64-SDL3 mingw-w64-ucrt-x86_64-vulkan-loader \
  mingw-w64-ucrt-x86_64-vulkan-headers mingw-w64-ucrt-x86_64-shaderc \
  mingw-w64-ucrt-x86_64-ffmpeg mingw-w64-ucrt-x86_64-pkgconf \
  mingw-w64-ucrt-x86_64-zlib python git
```

Package names change; if one is missing, search with `pacman -Ss`.

3. Create the Python environment:

```
python -m venv tools/venv
tools/venv/Scripts/python.exe -m pip install lz4 capstone unicorn
```

## Build

From the repository root in the UCRT64 shell:

```
make gen
make -j8
```

Use `tools/venv/Scripts/python.exe` for the tools, and run `make` from the same shell
so the UCRT64 compiler is first on `PATH`.

## Run

```
build\papercut.exe --probe
build\papercut.exe
```

Logs are written to `papercut.log` next to the executable and to the terminal.

## Data folder

On Windows, settings, logs and saves live next to `papercut.exe`:

```
papercut.ini
papercut.log
save\
cache\
```

The game files are read from `extracted\` next to the executable, or from the folder
passed as the first argument.

## Notes

- The generated game library is `pcgame.dll`; the app refuses a library built for a
  different game version or CPU feature set.
- The toolchain choice is informed by Savage Wind's MSYS2 build experience. This is a
  Paper Cut build configuration; the launcher, update machinery and release packaging
  are not implemented yet.
- Report the exact compiler and package versions when a build fails.
