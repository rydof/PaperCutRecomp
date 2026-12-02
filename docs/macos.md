# Developing Paper Cut on macOS

[Back to the README](../README.md)

macOS is supported via Homebrew with Clang, SDL3, and the Vulkan renderer on MoltenVK, though Linux remains the primary development target.

## Toolchain

Install Xcode Command Line Tools and the required Homebrew packages:

```sh
xcode-select --install
brew install llvm sdl3 vulkan-loader vulkan-headers shaderc molten-vk
```

For the Python lifting/generation tooling (`lz4`, `capstone`, `unicorn`):

```sh
python3 -m venv tools/venv
tools/venv/bin/python -m pip install lz4 capstone unicorn
```

## Building & Checks

From the repository root:

```sh
make papercut
make test
```

`make papercut` produces `build/papercut`, and `make pcgame` (after `make gen` with extracted game files) produces `build/pcgame.dylib`.

Keep extracted files and generated game code outside version control. The repository must not contain Nintendo files, assets, keys, firmware, generated game code, or saves. See [Contributing](../CONTRIBUTING.md) for the complete data-safety rules.
