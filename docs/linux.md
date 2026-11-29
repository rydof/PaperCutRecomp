# Paper Cut Recomp on Linux (x86-64)

[Back to the README](../README.md)

Linux with Vulkan is the reference platform. This page describes a source build; there
is no release package yet.

## Dependencies

A C/C++ toolchain, Python 3, and the development packages for:

- **SDL 3** (window, input, timing)
- **Vulkan** loader and headers
- **shaderc** (GLSL/SPIR-V compilation for the Maxwell translator)
- **FFmpeg** (libavformat, libavcodec, libavutil, libswscale; planned for any media
  playback support needed by the game)
- **zlib**, **pkg-config**, **cmake**/`make`

On Debian/Ubuntu, the package names are typically `libsdl3-dev`, `libvulkan-dev`,
`libshaderc-dev`, `libavformat-dev`, `libavcodec-dev`, `libavutil-dev`,
`libswscale-dev`, `zlib1g-dev`, `pkg-config`, `clang`, `make`.

The Python tools need `lz4`, `capstone` and `unicorn`:

```
python3 -m venv tools/venv
tools/venv/bin/pip install lz4 capstone unicorn
```

## Build

From the repository root:

```
make gen          # recompile the game's modules from extracted/
make -j8          # build the app and pcgame
```

If the build is killed for memory, retry with `make -j4`. `make runtime-objs` compiles
the runtime without linking, which is useful while the generated code is absent.

## Run

```
./build/papercut --probe        # versions, layout, library id
./build/papercut                # boot
```

The data root defaults to the folder containing `extracted/`. Logs go to
`papercut.log` and to the terminal. `PAPERCUT_LOG=debug` adds detail.

## Data folder

Settings, logs, caches and saves live in:

```
~/.local/share/papercut/
```

The game files themselves are not copied there; the app reads them from the folder you
point it at.

## Troubleshooting

**"cannot load extracted/exefs/main"** — the folder layout is wrong or the game is not
extracted. See [Game files](game-files.md).

**"is not the file the game code was built from"** — `generated/` and `extracted/` come
from different versions. Re-run `make gen` against the same files.

**It stops at `[hle] UNIMPLEMENTED`** — that is the current blocker, not a bug in your
setup. Report the line with the log.

**Vulkan device creation fails** — check that your driver supports Vulkan 1.3 and that
`vulkaninfo` works.

## Notes

The Linux build is designed for this project. Savage Wind Recomp is a technical
reference; any adapted platform components will be attributed in source and retain their
license. Paths and the launcher may evolve during bring-up.
