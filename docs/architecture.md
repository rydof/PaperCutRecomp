# How Paper Cut is organized

[Back to the README](../README.md)

Paper Cut statically recompiles Snipperclips' AArch64 Switch executables into C, compiles them into a local shared library (`pcgame.so` / `pcgame.dll` / `pcgame.dylib`), and executes them on a host runtime with Horizon OS service HLE, SDL3 input/audio, and an NVN-to-Vulkan renderer.

## Pipeline from game files to a frame

1. **Supply local game files**: The user provides their own extracted `exefs/` and `romfs/` directories (kept outside version control).
2. **Parse & lay out (`tools/nso.py`, `tools/layout.py`, `tools/imports.py`)**: Validates NSO headers and build ids, assigns guest addresses, and inventories imports.
3. **Lift & generate (`tools/lifter.py`, `tools/gen.py`, `tools/gamelib_entry.c`)**: Translates AArch64 instructions across all seven modules into C and emits dispatch tables.
4. **Load & execute (`runtime/main.c`, `runtime/loader.c`, `runtime/dispatch.c`, `runtime/gamelib.c`)**: Reserves guest address space, loads `pcgame`, maps NSOs, resolves imports, and dispatches guest calls through a lock-free per-thread direct-mapped cache.
5. **Horizon OS services (`runtime/kernel.c`, `runtime/ksync.c`, `runtime/ipc.c`, `runtime/services/`)**: Handles threads, sync primitives, HIPC/CMIF messages, and Android Binder HLE (`runtime/hle/binder.c`).
6. **Render & present (`runtime/nvn/`)**: Translates NVN command buffers and Maxwell shaders into Vulkan/SPIR-V, decodes ASTC/BCn textures, patches dynamic controller icons, applies optional upscaling (Render Scale, FSR 1, FSR 3.1, DLSS, RCAS), and presents via SDL3.

## Where to find each subsystem

| Subsystem | Key files |
|---|---|
| Recompiler toolchain | `tools/nso.py`, `tools/layout.py`, `tools/imports.py`, `tools/lifter.py`, `tools/gen.py`, `tools/gamelib_entry.c` |
| Atlas & status tools | `tools/inspect_unity_atlases.py`, `tools/status_bars.py`, `probe.py` |
| Runtime core & kernel | `runtime/main.c`, `runtime/loader.c`, `runtime/dispatch.c`, `runtime/gamelib.c`, `runtime/kernel.c`, `runtime/ksync.c`, `runtime/ipc.c` |
| Platform backends | `runtime/platform/linux.c`, `runtime/platform/windows.c`, `runtime/platform/macos.c`, `runtime/platform.h` |
| Horizon services | `runtime/services/{fs,hid,vi,am,nvdrv,audio,set}.c`, `runtime/romfs_image.c`, `runtime/hid_sdl.c` |
| HLE & compat | `runtime/hle/{binder,setjmp}.c`, `runtime/compat/stubs.c`, `runtime/boot_stubs.c` |
| NVN HLE & scaling | `runtime/nvn/{nvn_boot,objects,cmdbuf,formats,astc,tegra,output_scale,controller_icons,program_bind}.c` |
| Maxwell → SPIR-V | `runtime/nvn/maxwell/translate.c`, `runtime/nvn/vulkan/{shaders,spirv}.c` |
| Vulkan backend | `runtime/nvn/vulkan/{device,exec,exec_copy,exec_feedback,record,textures,tex_geometry,vram,dlss}.c`, `vma.cpp` |
| Launcher, UI & tools | `runtime/ui/{launcher,ui_menu,paper_theme}.cpp`, `runtime/{settings,save_editor,perfmon,trace}.c` |

The project keeps game-derived code local to each player's machine and tracks verified milestones in [Status](STATUS.md).
