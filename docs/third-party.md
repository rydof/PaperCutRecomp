# Credits and third-party licenses

[Back to the README](../README.md)

- **[Savage Wind Recomp](https://github.com/Revivedx/SavageWindRecomp)** by Revivedx —
  the original static recompilation project that inspired Paper Cut (MIT).
- **[Savage Wind Recomp fork](https://github.com/rydof/SavageWindRecomp)** by rydof —
  an implementation reference for this work (MIT). Individual code components may be
  adapted where appropriate; any such use will be identified in the relevant source and
  preserve its license and attribution.
- **[LAS Recomp](https://github.com/peiikai/LASRecomp)** by peiikai — foundational work
  in the static-recompilation lineage and a technical reference (MIT).
- [Ryujinx](https://github.com/Ryujinx/Ryujinx) (MIT) — a technical reference for
  instruction field layouts.

These are inspiration and technical references at this stage; no source components from
these projects have been integrated into Paper Cut yet. If a component is adapted, this
page and the relevant source notice will identify the actual reuse and applicable license.
- [TotK Recomp](https://github.com/valentderah/totk-pc-recomp) by Valiantsin Dzerakh
  (MIT) — the generator passes that keep registers and flags in C locals
  (`tools/regs.py`, `tools/flags.py`, the flag helpers in `runtime/cpu.h`).
- The Switch homebrew community's documentation ([Switchbrew](https://switchbrew.org)).
- [Ghidra](https://github.com/NationalSecurityAgency/ghidra) and the
  [Switch Loader](https://github.com/Adubbz/Ghidra-Switch-Loader) — used for reverse
  engineering (not bundled).
- Libraries: [SDL 3](https://libsdl.org) (zlib), [FFmpeg](https://ffmpeg.org) (LGPL),
  [Dear ImGui](https://github.com/ocornut/imgui) (MIT),
  [Vulkan Memory Allocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator)
  (MIT), [SMAA](https://github.com/iryoku/smaa) (MIT),
  [AMD FidelityFX Super Resolution 1](https://github.com/GPUOpen-Effects/FidelityFX-FSR)
  (MIT), [AMD FidelityFX CAS](https://github.com/GPUOpen-Effects/FidelityFX-CAS) (MIT),
  [stb_image / stb_image_write](https://github.com/nothings/stb) (public domain / MIT),
  [shaderc](https://github.com/google/shaderc) (Apache 2.0), [Zig](https://ziglang.org)
  (MIT), [Capstone](https://www.capstone-engine.org) (BSD),
  [Unicorn](https://www.unicorn-engine.org) (GPL 2.0),
  [python-lz4](https://github.com/python-lz4/python-lz4) (BSD).

## What a release would bundle

No release exists yet. When one is made, this section will list the exact versions and
licenses of the libraries in the archive, as Savage Wind's
[third-party page](https://github.com/rydof/SavageWindRecomp/blob/test/docs/third-party.md)
does.

## What is never bundled

No Nintendo game code, assets, fonts, keys or firmware. Generated game code and builds
made from a player's own files are for that player's own use only.
