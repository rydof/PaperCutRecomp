# Paper Cut Recomp

**Paper Cut Recomp** is a work-in-progress static recompilation of *Snipperclips – Cut it
out, together!* / *Snipperclips Plus* (Nintendo Switch, Unity 5.5 IL2CPP) into a native
application for Windows and Linux, built from your own copy of the game.

> [!NOTE]
> **Planning and reconnaissance only; not a playable port.** The current repository
> contains documentation, not a working recompiler or runtime. The first implementation
> target is to lift every game module, load and relocate it, then boot as far as the
> Horizon service layer allows. See [Status](docs/STATUS.md) for the actual progress.

> [!IMPORTANT]
> **No game files are included.** You need your own legally obtained copy of the game,
> dumped from **your own** Nintendo Switch and extracted to `exefs/` and `romfs/`. This
> project does not provide game files, keys, firmware, dumping or decryption tools, or
> instructions on how to obtain them. The game code is recompiled locally, on your
> machine, from your files.

> [!NOTE]
> **Developed with AI.** The current reconnaissance and documentation were produced
> with AI assistance, directed and reviewed by a human; implementation work is planned
> to follow the same process. The project is inspired by the static-recompilation work
> in [Savage Wind Recomp](https://github.com/Revivedx/SavageWindRecomp). We study its
> implementation and may adapt useful MIT-licensed components, with attribution; the
> Snipperclips-specific design and development are Paper Cut's own. If you don't trust
> AI-assisted work, you can simply ignore this project.

## What this is

Snipperclips is a Unity 5.5 IL2CPP title. The Unity engine and the game's managed code
live in the Switch executable, so this project does **not** reimplement Unity: it lifts
the game's AArch64 modules to C, runs them natively, and supplies the Horizon OS
services and NVN graphics they expect.

Paper Cut Recomp is an independent project. The documented lineage includes
[LAS Recomp](https://github.com/peiikai/LASRecomp), which established the static
recompilation foundation, and [Savage Wind Recomp](https://github.com/Revivedx/SavageWindRecomp),
whose implementation is a reference for this effort. The more complete
[rydof fork](https://github.com/rydof/SavageWindRecomp) is the codebase we study when
considering reusable components. Any source code actually adapted will retain its
applicable license and attribution. The Snipperclips module analysis, Unity/IL2CPP
bring-up, service priorities and project-specific tests are developed for Paper Cut.

## Get started

**You need:** your own extracted game files (`exefs/` and `romfs/`), Linux or Windows
on x86-64, a Vulkan 1.3 GPU, and a C toolchain plus the build dependencies in
[docs/linux.md](docs/linux.md) or [docs/BUILD-windows.md](docs/BUILD-windows.md).

There is no release build yet, and the current repository snapshot contains planning
and research documents rather than an executable implementation. The intended developer
workflow is to install the dependencies, point Paper Cut at your own extracted game,
run `make gen`, build with `make -j8`, then use `./build/papercut --probe` and boot the
game. These commands will become usable as the implementation milestones land.

## Status

| Area | Share | Progress |
|---|---|---|
| Recompiler and game code | 30% | 0% — research only |
| Runtime core | 25% | 0% — not implemented |
| Horizon services | 20% | 0% — not implemented |
| Graphics (NVN → Vulkan) | 15% | 0% — not implemented |
| Boot and playability | 10% | 0% — not implemented |

The detailed table, weights, evidence and milestone log are in [Status](docs/STATUS.md).

## Controls

Not implemented yet. The first input milestone maps A/B/X/Y, the sticks, plus/minus and
the shoulders through the HID service.

## Found a bug?

Read the [FAQ](docs/FAQ.md) first. Use the latest commit, include the build id that
`papercut --probe` prints, and attach `papercut.log`. Do not attach game files, keys or
generated code.

## Contributing and building

See [CONTRIBUTING.md](CONTRIBUTING.md) and [AGENTS.md](AGENTS.md). The one hard rule:
**no Nintendo files** — no game files, assets, fonts, keys, firmware, extracted data,
generated code or saves in the repository.

## Respect copyright

- *Snipperclips* is © Nintendo / SFB Games. This is a fan project. It is not affiliated
  with, endorsed by or sponsored by Nintendo. *Nintendo Switch* is a trademark of
  Nintendo.
- This repository contains no game files, no game code (also not the C code the
  recompiler generates from it), no assets, no fonts and no keys — and release builds
  won't either.
- The game code you generate and the build made from it contain Nintendo's code. They
  are for your own use only: don't share them, upload them or ship them.
- Issues, pull requests or discussions that contain game files, keys, generated code or
  links to pirated copies will be removed. Piracy is not supported in any way.
- Follow the copyright laws of your country. Dumping a game you own for personal use is
  legal in some countries and not in others; that is your responsibility.

## Lineage, credits and license

The original [Savage Wind Recomp](https://github.com/Revivedx/SavageWindRecomp) by
Revivedx (MIT) inspired this project. Its more complete fork by
[rydof](https://github.com/rydof/SavageWindRecomp) is an implementation reference;
[LAS Recomp](https://github.com/peiikai/LASRecomp) by peiikai (MIT) is part of the
static-recompilation lineage, and [Ryujinx](https://github.com/Ryujinx/Ryujinx) (MIT)
is a technical reference. Any reused code will be identified and retain its applicable
license. The Snipperclips module analysis, Unity/IL2CPP bring-up, service priorities
and project-specific tests are developed for Paper Cut. See [Credits](docs/third-party.md)
for details.

Paper Cut Recomp's own code is under the [MIT License](LICENSE). The license covers this
project's code only: it grants nothing for Nintendo's game, which you must supply
yourself.
