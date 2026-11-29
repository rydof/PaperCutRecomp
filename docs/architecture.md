# How Paper Cut is organized

[Back to the README](../README.md)

This page separates the code that exists today from the longer-term shape of the
project. Paper Cut is still a synthetic bring-up scaffold; the intended end-to-end route
below has not been exercised on Snipperclips.

## The current slice

| Piece | What is present | What is not verified |
|---|---|---|
| `tools/nso.py` | NSO header, segment, symbol, and relocation parsing with synthetic fixtures | Parsing all target modules from game files |
| `tools/layout.py` | Version-aware guest address layout and synthetic layout tests | Regenerating the target layout from local game files |
| `tools/imports.py` | Import inventory and classification output | Resolving imports in a running guest |
| `tools/lifter.py`, `tools/gen.py` | A small instruction subset and layout-output scaffold | Full-module translation and a compilable game library |
| `runtime/dispatch.c`, `loader.c` | Synthetic function dispatch and bounded relocation helper | Mapping and loading real NSOs or resolving their imports |
| `runtime/kernel.c`, `ipc.c` | Small handle/reset and HIPC-header validation primitives | Guest-thread execution and real service traffic |
| `runtime/main.c` | Layout-only `--probe` and an explicit scaffold blocker message | Game launch, SDK initialization, or rendering |

These boundaries are intentionally explicit: a passing synthetic test is evidence for
that unit, not proof that the full pipeline works.

## Intended route from files to a frame

1. The developer supplies their own extracted game files. They remain outside the repo;
   generation output is local and is not shared.
2. The tools validate module headers and build ids, then calculate guest addresses.
3. A complete lifter translates every supported AArch64 instruction into C and emits
   function-address tables. The current generator has not reached this stage.
4. A native host loads the locally generated library, establishes guest memory and
   dispatch, then starts the guest entry point.
5. Host implementations answer only the Horizon requests the game actually makes.
   Their order is determined by boot logs, not guessed in advance.
6. Unity's NVN calls are translated to Vulkan, and a frame is presented.

Steps 3–6 are target architecture, not current capability. In particular, this checkout
has no complete game-library loader, Horizon service layer, or NVN renderer.

## Where to make changes

| Work | Files |
|---|---|
| NSO parsing and layout | `tools/nso.py`, `tools/layout.py` |
| Import inventory | `tools/imports.py` |
| Instruction lifting and generation | `tools/lifter.py`, `tools/gen.py` |
| Version-specific sites and patches | `tools/game_sites.py`, `tools/patches.py` |
| Synthetic runtime boundary | `runtime/gamelib.h`, `runtime/loader.c`, `runtime/dispatch.c` |
| Kernel and IPC scaffold | `runtime/kernel.c`, `runtime/ipc.c` |
| App probe | `runtime/main.c` |
| Progress and evidence | `docs/STATUS.md`, `tools/status_bars.py` |

The project aims to keep game-derived code local to each player's machine and to record
what each milestone actually proves in [Status](STATUS.md).
