# Status

[Back to the README](../README.md)

Estimates of where each part stands, grouped by area. "Tested in game" means played
through on Paper Cut, not merely compiled. This page is the single source of truth for
progress; the README's bars are a summary of it.

The overall bar in the README is a weighted average. Each area has its share of the
whole (the percentage in its heading). Each part has a weight inside its area: x1 an
extra, x2 important, x3 essential. An area's value is the weighted mean of its parts,
and the overall value the weighted mean of the areas. After changing a table, run
`python tools/status_bars.py` to redraw the bars.

✅ done · 🔧 in progress · 🗺️ roadmap · ⛔ blocked

**This repository is currently documentation and reconnaissance only.** No recompiler
or runtime implementation has been added to Paper Cut yet, so implementation progress
starts at 0%. Measurements in the research note were made with reference-project tools
and do not count as Paper Cut implementation. A stub that returns 0 is not progress; a
boot that stops at a named blocker is.

### Recompiler and game code (30%)

| | Part | Progress | Weight | What it means |
|---|---|---|---|---|
| 🗺️ | **NSO loading** | ![0%](media/progress/0.svg) | x3 | Paper Cut must decompress and parse all seven modules: `main`, `subsdk0`–`subsdk4`, `sdk`; not implemented. Reference measurements are recorded in [research](research/2026-11-29-bringup.md) |
| 🗺️ | **Module layout** | ![0%](media/progress/0.svg) | x3 | Paper Cut must assign the Switch load order and print the seven bases, sizes and build ids; not implemented. The values were measured with reference-project tooling |
| 🗺️ | **Lifting all modules** | ![0%](media/progress/0.svg) | x3 | `make gen` lifts every instruction of all seven modules; not run yet (M2) |
| 🗺️ | **Code generation and tables** | ![0%](media/progress/0.svg) | x2 | Per-module C, function address tables and pointer tables are written and compile (M2/M3) |
| 🗺️ | **Unsupported-instruction coverage** | ![0%](media/progress/0.svg) | x2 | The lifter handles every instruction Unity 5.5 and the SDK use; unknown until generation reports them (M2) |

### Runtime core (25%)

| | Part | Progress | Weight | What it means |
|---|---|---|---|---|
| 🗺️ | **Kernel and SVC** | ![0%](media/progress/0.svg) | x3 | Planned host support for threads, events, shared/transfer memory, handles, arbitration, wait/signal, IPC and ticks, informed by Savage Wind's implementation. Not yet implemented or exercised on Snipperclips (M4/M5) |
| 🗺️ | **IPC** | ![0%](media/progress/0.svg) | x3 | Paper Cut needs HIPC request/response and service objects. Reference implementations exist, but none are included or exercised here |
| 🗺️ | **Loader and dispatch** | ![0%](media/progress/0.svg) | x3 | Paper Cut needs NSO load, relocation, symbol resolution and guest-address dispatch. Not implemented |
| 🗺️ | **HLE registry** | ![0%](media/progress/0.svg) | x2 | Reference-project comparison found 51 of 1,214 imports with candidate host implementations; none are integrated into Paper Cut |
| 🗺️ | **Game-library boundary** | ![0%](media/progress/0.svg) | x2 | Paper Cut needs its own `pcgame` load, id check and layout tables; not implemented |

### Horizon services (20%)

| | Part | Progress | Weight | What it means |
|---|---|---|---|---|
| 🗺️ | **File system (fs)** | ![0%](media/progress/0.svg) | x3 | Implement ROM reads, async file API and directory enumeration as required by Unity (M5/M6) |
| 🗺️ | **Input (hid)** | ![0%](media/progress/0.svg) | x2 | Implement a minimal A/B/X/Y + sticks mapping through HID |
| 🗺️ | **Audio** | ![0%](media/progress/0.svg) | x2 | Bring up audio service initialisation first; sound output is a later milestone |
| 🗺️ | **Display (vi)** | ![0%](media/progress/0.svg) | x2 | Implement the display buffers and lifecycle Unity requests |
| 🗺️ | **Applet and OE** | ![0%](media/progress/0.svg) | x1 | Implement lifecycle, launch storage and shared buffers as measured from boot logs |
| 🗺️ | **Time and set** | ![0%](media/progress/0.svg) | x1 | Implement the clock and system-settings calls Unity needs |

### Graphics (NVN → Vulkan) (15%)

| | Part | Progress | Weight | What it means |
|---|---|---|---|---|
| 🗺️ | **NVN boot** | ![0%](media/progress/0.svg) | x3 | Implement the NVN bootstrap and then test Unity's device/window calls |
| 🗺️ | **NVN objects and command buffers** | ![0%](media/progress/0.svg) | x3 | Implement or selectively adapt object and command-buffer translation; Unity's usage must be measured |
| 🗺️ | **Maxwell shader translation** | ![0%](media/progress/0.svg) | x2 | Implement or adapt a translator and test against Unity's shader programs |
| 🗺️ | **First frame** | ![0%](media/progress/0.svg) | x2 | A frame presented through NVN→Vulkan (M8) |

### Boot and playability (10%)

| | Part | Progress | Weight | What it means |
|---|---|---|---|---|
| 🗺️ | **Boots to SDK init** | ![0%](media/progress/0.svg) | x3 | Reaches `nn::init::Start` and runs the SDK's initialisation (M5) |
| 🗺️ | **Boots to Unity** | ![0%](media/progress/0.svg) | x3 | Unity's player initialises its files, input, time and renderer (M7) |
| 🗺️ | **Title screen** | ![0%](media/progress/0.svg) | x2 | The game's own title screen is drawn and responds (M8/M9) |
| 🗺️ | **Playable** | ![0%](media/progress/0.svg) | x2 | A human has played a level start to finish (not this pass) |

## Milestones

| ID | Milestone | Status | Evidence |
|---|---|---|---|
| M0 | Repository and docs | 🔧 in progress | This page, the README, design and research notes |
| M1 | Layout tooling | 🗺️ roadmap | Reference measurements for seven modules are recorded in [research](research/2026-11-29-bringup.md); Paper Cut's own tooling is not implemented |
| M2 | Lift all modules | 🗺️ roadmap | `make gen` not run yet |
| M3 | Build app + library | 🗺️ roadmap | `make -j` not run yet |
| M4 | Load and relocate | 🗺️ roadmap | Reaches `nn::init::Start` with every import resolved or stubbed |
| M5 | SDK init | 🗺️ roadmap | No unhandled SVC; first service request logged |
| M6 | Service bring-up | 🗺️ roadmap | First blocker implemented; boot advances to the next |
| M7 | Unity player | 🗺️ roadmap | Unity initialises files, input, time and renderer |
| M8 | First frame | 🗺️ roadmap | A frame is presented |
| M9 | Interactive | 🗺️ roadmap | Input reaches the game; title screen responds |

## Evidence log

Newest first. Every entry names the command and the result.

| Date | Milestone | Evidence |
|---|---|---|
| 2026-11-29 | Research | Savage Wind's layout tooling printed 7 modules; `main` at `0x7000000000`, size `0x1cdc000`, build `93a98177f8bc854f`. Paper Cut's own layout tool remains unimplemented |
| 2026-11-29 | Research | Reference-project import scan: 1,214 imports, 1,158 guest-resolved, 51 candidate HLE implementations, 5 unresolved. Paper Cut has no integrated HLE code yet |
| 2026-11-29 | — | Engine version `5.5.0p1` read from `romfs/Data/globalgamemanagers`; IL2CPP and `nvnBootstrapLoader` found in `main` |
| 2026-11-29 | M0 | Initial design, implementation plan, synthetic NSO/layout/import/lift/gen/runtime/kernel/IPC tests, probe and runtime object build are complete; live game boot remains untested because `extracted/` is absent in this checkout |

## What would move the bar

1. **M2** — run `make gen` and record the function count and every unsupported
   instruction.
2. **M3** — build the app and `pcgame`, then `papercut --probe`.
3. **M4** — boot and capture the first `[hle] UNIMPLEMENTED`, `[kernel]` or guest fault.
4. **M5–M6** — implement the first blocker, one service at a time.
5. **M7–M8** — reach Unity's renderer and present a frame.

Anything else (upscalers, mods, achievements, online) is out of scope until M9.
