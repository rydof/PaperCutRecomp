# Developing Paper Cut on Linux

[Back to the README](../README.md)

Linux is the primary development target for Paper Cut Recomp.

## Toolchain

Install Clang, Make, `pkg-config`, SDL3, Vulkan, VMA, `shaderc`, `zlib`, and Python 3 (matching `.github/workflows/ci.yml`):

```sh
sudo apt-get update
sudo apt-get install -y \
  clang make pkg-config libsdl3-dev libvulkan-dev \
  libvulkan-memory-allocator-dev libshaderc-dev zlib1g-dev python3-pip
```

For the Python lifting and generation tools (`lz4`, `capstone`, `unicorn`):

```sh
python3 -m venv tools/venv
tools/venv/bin/pip install lz4 capstone unicorn
```

## Building & Running

From the repository root:

```sh
make -j$(nproc) papercut
make gen
make -j$(nproc) pcgame
make launcher
```

- `make papercut` builds `build/papercut`.
- `make gen` lifts `extracted/exefs/` into `generated/` (you can also run codegen from inside the Launcher).
- `make pcgame` compiles `generated/` into `build/pcgame.so`.
- `make launcher` runs `PAPERCUT_NVN_UI=1 build/papercut --launcher`.
- `make run` launches the game directly without the launcher (`PAPERCUT_NVN_UI=1 build/papercut`).
- Pass `NATIVE=1` to `make` to opt into `-march=native` instead of the portable `-march=x86-64-v2` default.

## Checks

```sh
make test
python3 tools/status_bars.py --check
```

## Troubleshooting

- If system `vulkan-headers` are older or missing, pass `CPATH=/path/to/vk-headers/include` to `make`.
- Use `PAPERCUT_GPU=<index>` (or the GPU selector in the Launcher) to pick a specific Vulkan device.
- **Known issue**: Intel UHD 630 (`PAPERCUT_GPU=0`, Mesa ANV) currently hits `FATAL: vkWaitSemaphores: -4 (device lost)` during startup.
- Keep extracted files and generated game code local. See [Game files](game-files.md) and [Contributing](../CONTRIBUTING.md).
