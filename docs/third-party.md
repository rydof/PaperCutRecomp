# Third-party code and references

[Back to the README](../README.md)

## Adapted and bundled code

| Project | License | Use in Paper Cut |
|---|---|---|
| [Savage Wind Recomp](https://github.com/Revivedx/SavageWindRecomp) by Revivedx and contributors, revision `394b002716a32c5b2719fe01b76fc4626e92b5f5` | MIT | Origin of `runtime/romfs_image.c` and of the runtime and NVN-to-Vulkan architecture. Adapted files keep the MIT notice. |
| [Dear ImGui](https://github.com/ocornut/imgui) (`third_party/imgui/`) | MIT | Launcher and F1 menu |
| [AMD FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) (`third_party/FidelityFX/`) | MIT | FSR and RCAS. The FSR 3.1 upscaler is bundled but not offered in the settings. |

The analysis of Snipperclips, its bring-up, and its tests were done for this project.

## Technical references

| Project | License | Reference for |
|---|---|---|
| [LAS Recomp](https://github.com/peiikai/LASRecomp) by peiikai | MIT | Static recompilation |
| [TotK Recomp](https://github.com/valentderah/totk-pc-recomp) by Valiantsin Dzerakh | MIT | Register and flag handling in generated code |
| [Ryujinx](https://github.com/Ryujinx/Ryujinx) | MIT | Instruction formats |
| [Switchbrew](https://switchbrew.org) | – | Switch system documentation |
| [Ghidra](https://github.com/NationalSecurityAgency/ghidra) and the [Switch Loader](https://github.com/Adubbz/Ghidra-Switch-Loader) | – | Reverse-engineering tools; not bundled |

## Dependencies

| Dependency | License | Use |
|---|---|---|
| SDL3 | zlib | Windowing, input, and audio |
| Vulkan Loader and MoltenVK | Apache-2.0 | Graphics |
| Vulkan Memory Allocator | MIT | GPU memory management |
| shaderc | Apache-2.0 | SPIR-V compilation |
| zlib | zlib | Compression |
| `lz4`, `capstone` (Python) | BSD | Code generation |
| `unicorn` (Python) | GPL-2.0 | Code generation and its tests |

## Never bundled

Nintendo game code, assets, fonts, keys, and firmware are never included. Generated game code and builds made from a player's files are for that player's own use.
