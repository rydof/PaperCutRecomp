# Inspirations, references, and licenses

[Back to the README](../README.md)

## Project inspiration

- **[Savage Wind Recomp](https://github.com/Revivedx/SavageWindRecomp)** by Revivedx
  (MIT) — an inspiration for exploring static recompilation. Paper Cut's target analysis,
  Snipperclips bring-up, tests, and runtime are developed for this project.

## Adapted components

- **[Savage Wind Recomp](https://github.com/Revivedx/SavageWindRecomp)** by Revivedx and
  contributors (MIT), source revision `394b002716a32c5b2719fe01b76fc4626e92b5f5` —
  `runtime/romfs_build.c` and `runtime/romfs_image.c` informed the virtual RomFS layout
  and file-backed read path in `runtime/romfs_image.c`. The adapted file retains the MIT
  notice. This is the only newly integrated component in this follow-up.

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

The technical references above are not bundled as source components. Any further code
adaptations must be listed here with the actual component, source revision, and license.

## Current tool dependencies

The Python tooling uses `lz4`, `capstone`, and `unicorn`; their respective licenses are
BSD, BSD, and GPL-2.0. No release currently bundles these tools or a native runtime
library. A release must list exact included versions and licenses before it is published.

## Data that is never bundled

No Nintendo game code, assets, fonts, keys, or firmware. Generated game code and builds
made from a player's own files are for that player's own use only.
