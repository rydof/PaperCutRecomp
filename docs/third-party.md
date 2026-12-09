# Inspirations, references, and licenses

[Back to the README](../README.md)

## Project inspiration

- **[Savage Wind Recomp](https://github.com/Revivedx/SavageWindRecomp)** by Revivedx
  (MIT) — an inspiration for exploring static recompilation. Paper Cut's target analysis,
  Snipperclips bring-up, tests, and runtime are developed for this project.

## Bundled & adapted components

- **[Savage Wind Recomp](https://github.com/Revivedx/SavageWindRecomp)** by Revivedx and
  contributors (MIT), source revision `394b002716a32c5b2719fe01b76fc4626e92b5f5` —
  `runtime/romfs_image.c` and the NVN-to-Vulkan / runtime architecture roots. Adapted files
  retain the MIT notice.
- **[Dear ImGui](https://github.com/ocornut/imgui)** (`third_party/imgui/`, MIT) —
  powers the Paper Cut Launcher and F1 in-game settings overlay.
- **[AMD FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK)**
  (`third_party/FidelityFX/`, MIT) — powers FSR 1, FSR 3.1, and RCAS upscaling/sharpening.

## Technical references

- **[LAS Recomp](https://github.com/peiikai/LASRecomp)** by peiikai (MIT) — background
  on static recompilation.
- **[Ryujinx](https://github.com/Ryujinx/Ryujinx)** (MIT) — an instruction-format
  reference.
- **[TotK Recomp](https://github.com/valentderah/totk-pc-recomp)** by Valiantsin Dzerakh
  (MIT) — a reference for register and flag handling in generated code.
- **[Switchbrew](https://switchbrew.org)** — Switch system documentation.
- **[Ghidra](https://github.com/NationalSecurityAgency/ghidra)** and the
  **[Switch Loader](https://github.com/Adubbz/Ghidra-Switch-Loader)** — reverse-engineering
  tools; neither is bundled.

## Runtime & build dependencies

- **SDL3** (zlib) — windowing, input, and audio playback.
- **Vulkan Loader / MoltenVK** (Apache-2.0) & **Vulkan Memory Allocator** (MIT) — GPU rendering and memory management.
- **shaderc** (Apache-2.0) & **zlib** (zlib) — SPIR-V shader compilation and compression.
- **Python tooling**: `lz4` (BSD), `capstone` (BSD), and `unicorn` (GPL-2.0).

## Data that is never bundled

No Nintendo game code, assets, fonts, keys, or firmware. Generated game code and builds
made from a player's own files are for that player's own use only.
