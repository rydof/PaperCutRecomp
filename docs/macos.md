# Developing Paper Cut on macOS

[Back to the README](../README.md)

macOS is supported via Homebrew with Clang, SDL3, and the Vulkan renderer on MoltenVK, though Linux remains the primary development target.

## Toolchain

Install Xcode Command Line Tools and the required Homebrew packages:

```sh
xcode-select --install
brew install llvm sdl3 vulkan-loader vulkan-headers shaderc molten-vk
curl -fsSL -o "$(brew --prefix)/include/vk_mem_alloc.h" https://raw.githubusercontent.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator/v3.2.1/include/vk_mem_alloc.h
```

For the Python lifting/generation tooling (`lz4`, `capstone`, `unicorn`):

```sh
python3 -m venv tools/venv
tools/venv/bin/python -m pip install lz4 capstone unicorn
```

## Building & Running

From the repository root:

```sh
make -j$(sysctl -n hw.ncpu) papercut
make gen
make -j$(sysctl -n hw.ncpu) pcgame
make test
```

`make papercut` produces `build/papercut`, and `make pcgame` (after `make gen` with extracted game files) produces `build/pcgame.dylib`. Launch with `PAPERCUT_NVN_UI=1 build/papercut --launcher` (or `--play`).

Keep extracted files and generated game code outside version control. The repository must not contain Nintendo files, assets, keys, firmware, generated game code, or saves. See [Contributing](../CONTRIBUTING.md) for the complete data-safety rules.
