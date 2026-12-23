# Building on macOS

[Back to the README](../README.md)

macOS builds use Clang and MoltenVK from Homebrew. CI builds the runtime on Apple silicon. The macOS packages up to v0.2.7 are not expected to run the game: their runtime did not connect the game's imports to its own functions. Gameplay on macOS has not been recorded in the [evidence log](STATUS.md#evidence-log) yet.

## Dependencies

```sh
xcode-select --install
brew install llvm sdl3 vulkan-loader vulkan-headers shaderc molten-vk
curl -fsSL -o "$(brew --prefix)/include/vk_mem_alloc.h" https://raw.githubusercontent.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator/v3.2.1/include/vk_mem_alloc.h
```

Install the Python packages used for code generation:

```sh
python3 -m venv tools/venv
tools/venv/bin/pip install -r requirements-tools.txt
```

## Build and run

Place your game files under `extracted/` first; see [Game files](game-files.md).

```sh
make -j$(sysctl -n hw.ncpu) papercut
make gen
make -j$(sysctl -n hw.ncpu) pcgame
make launcher
```

This produces `build/papercut` and `build/pcgame.dylib`. Use `make run` to start the game without the launcher.

## Tests

CI runs the import binding test and the host unit tests:

```sh
make test-hle-binding
python3 scripts/run_tests.py --suite core_hle,gfx_audio,input_vfs
```
