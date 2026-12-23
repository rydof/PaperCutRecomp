# Building on Linux

[Back to the README](../README.md)

Linux is the primary development platform.

## Dependencies

Paper Cut needs Clang, Make, `pkg-config`, SDL3, the Vulkan loader and headers, Vulkan Memory Allocator, `shaderc`, `zlib`, and Python 3. On Debian or Ubuntu:

```sh
sudo apt-get update
sudo apt-get install -y \
  clang make pkg-config libsdl3-dev libvulkan-dev \
  libvulkan-memory-allocator-dev libshaderc-dev zlib1g-dev \
  python3-venv python3-pip
```

Ubuntu 24.04 does not package SDL3, and its Vulkan headers are too old. The [CI workflow](../.github/workflows/ci.yml) shows how to build SDL3 3.2.10 from source and install Vulkan-Headers 1.4.313.

Install the Python packages used for code generation:

```sh
python3 -m venv tools/venv
tools/venv/bin/pip install -r requirements-tools.txt
```

## Build and run

Place your game files under `extracted/` first; see [Game files](game-files.md).

```sh
make -j$(nproc) papercut
make gen
make -j$(nproc) pcgame
make launcher
```

| Target | Result |
|---|---|
| `make papercut` | Builds the host runtime, `build/papercut` |
| `make gen` | Translates `extracted/exefs/` into C under `generated/` |
| `make pcgame` | Compiles `generated/` into `build/pcgame.so` |
| `make launcher` | Starts the launcher, which can also generate and build the game library |
| `make run` | Starts the game without the launcher |

Builds target `x86-64-v2` by default. Add `NATIVE=1` to optimize for the machine you build on.

## Tests

```sh
./scripts/run_tests.sh
python3 tools/status_bars.py --check
```

See the [test guide](../tests/README.md) for options.

## Troubleshooting

- **Vulkan headers are missing or too old**: pass newer ones with `CPATH=/path/to/Vulkan-Headers/include make papercut`.
- **The wrong GPU is used**: set `PAPERCUT_GPU=<index>` or choose a GPU in the launcher.
