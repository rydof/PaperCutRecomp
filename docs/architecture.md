# Architecture

[Back to the README](../README.md)

Paper Cut translates the game's AArch64 Switch executables into C, compiles them into a native library (`pcgame.so`, `.dll`, or `.dylib`), and runs that library on a host runtime. The runtime implements the parts of Horizon OS the game uses and translates its NVN graphics calls to Vulkan.

## From game files to a frame

1. **Input**: the player supplies extracted `exefs/` and `romfs/` folders, which stay outside version control.
2. **Layout** (`tools/nso.py`, `tools/layout.py`, `tools/imports.py`): checks the NSO headers and build IDs, assigns guest addresses, and lists imports.
3. **Translation** (`tools/lifter.py`, `tools/gen.py`): turns the AArch64 instructions of all seven modules into C and emits the dispatch tables.
4. **Loading** (`runtime/loader.c`, `runtime/dispatch.c`, `runtime/gamelib.c`): reserves the guest address space, loads the game library, maps the modules, resolves imports, and dispatches guest calls through a per-thread cache.
5. **System services** (`runtime/kernel.c`, `runtime/ipc.c`, `runtime/services/`): provide threads, synchronization, IPC, and the Horizon services.
6. **Rendering** (`runtime/nvn/`): translates NVN command buffers and Maxwell shaders to Vulkan and SPIR-V, decodes textures, applies resolution scaling, and presents the frame through SDL3.

## Command submission and memory

On the Switch, submitting a command list returns immediately and the GPU reads memory when it reaches each command. Paper Cut keeps that model:

- Submits, fences, presents, and texture finalization run in order on one queue thread (`runtime/nvn/objects.c`).
- Commands read guest memory when they run, not when they are recorded. The game relies on NVN fences to know when it can reuse memory.
- Vertex and index data in the guest heap can be read by the GPU in place. A fence must therefore not be reported as complete before the GPU has finished with the work it covers. `PAPERCUT_GPU_OVERLAP=1` relaxes this rule; it is off by default because the game then overwrites vertices that are still in use.

## Source map

| Subsystem | Files |
|---|---|
| Recompiler | `tools/{nso,layout,imports,lifter,gen,passes,patches}.py`, `tools/gamelib_entry.c` |
| Runtime core | `runtime/{main,loader,dispatch,gamelib}.c` |
| Kernel and IPC | `runtime/{kernel,ksync,ipc}.c` |
| Platform backends | `runtime/platform/{linux,windows,macos}.c`, `runtime/platform.h` |
| Horizon services | `runtime/services/{fs,hid,vi,am,nvdrv,audio,set}.c`, `runtime/romfs_image.c`, `runtime/hid_sdl.c` |
| Other HLE | `runtime/hle/{binder,setjmp}.c`, `runtime/compat/stubs.c`, `runtime/boot_stubs.c` |
| NVN | `runtime/nvn/{nvn_boot,objects,cmdbuf,formats,astc,tegra,output_scale,controller_icons,program_bind}.c` |
| Shader translation | `runtime/nvn/maxwell/translate.c`, `runtime/nvn/vulkan/{shaders,spirv}.c` |
| Vulkan backend | `runtime/nvn/vulkan/{device,exec,exec_copy,exec_feedback,record,textures,tex_geometry,vram}.c`, `runtime/nvn/vulkan/vma.cpp` |
| Launcher and menus | `runtime/ui/{launcher,ui_menu,paper_theme}.cpp`, `runtime/{settings,save_editor,build_progress}.c` |
| Diagnostics | `runtime/{trace,perfmon}.c`, `tools/probe.py`, `tools/compare_trace.py`, `tools/inspect_frame.py` |

The FSR 3.1 and DLSS sources (`runtime/nvn/vulkan/fsr3.cpp`, `dlss.c`) remain in the tree but cannot be selected: both need motion vectors, which the game does not provide.
