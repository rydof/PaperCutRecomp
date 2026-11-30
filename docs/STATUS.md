# Status

[Back to the README](../README.md)

This is Paper Cut's evidence board. Percentages describe completion of each listed
milestone criterion, not lines of code, synthetic test count, or effort. A row moves only
when its stated target evidence exists. Area shares add to the overall bar; each row's
weight indicates how central it is (x1 supporting, x2 important, x3 essential). After
changing a percentage or weight, run `python3 tools/status_bars.py`; use
`python3 tools/status_bars.py --check` to detect stale images.

✅ verified · 🔧 in progress · 🗺️ planned · ⛔ blocked

**Current boundary: first verified real game frame captured (1920x1080, 10531 unique colors) via `PAPERCUT_RT_SHOT`; selector gate advanced via HLE layout flag; not yet interactive.** Against the
user's local Snipperclips 1.0.0 files (main build id
`93a98177f8bc854f90a34b2947fddaf2`), all seven modules are laid out, generated, built into a
local-only `pcgame.so`, loaded and relocated. Startup reaches VI, NVDRV, and Android
`Surface` buffer allocation. A synthetic offscreen frame is produced by the host UI thread,
but no NVN/Unity frame has been submitted or presented. The guest now reaches
`BpBinder::transact` with `DEQUEUE_BUFFER` and `REQUEST_BUFFER`; host HLE replies for both
codes are covered by synthetic tests. The latest fault was traced to the reply Parcel's
shared write/read cursor: the HLE wrote fields but did not rewind before the guest read them,
so the guest saw `hasGraphicBuffer=0` and later dereferenced a null `sp<GraphicBuffer>`.
A `Parcel::setDataPosition(0)` fix is implemented and unit-tested, but has not yet been
re-verified in a bounded boot. No game frame or human playthrough is verified.

### Recompiler and game code (30%)

| | Work area | Progress | Weight | Evidence boundary |
|---|---|---|---|---|
| ✅ | **NSO parsing** | ![100%](media/progress/100.svg) | x3 | Synthetic bounds tests pass; the user's seven 1.0.0 modules were parsed locally for layout and generation |
| ✅ | **Module layout** | ![100%](media/progress/100.svg) | x3 | Local layout matched the seven expected modules and main build id `93a98177f8bc854f` |
| 🔧 | **Lift every module** | ![70%](media/progress/70.svg) | x3 | Generated C exists for all seven modules; some unsupported operations still trap at runtime |
| ✅ | **Generated game library** | ![100%](media/progress/100.svg) | x2 | Local `pcgame.so` compiled and loaded from generated modules; generated output stays ignored |
| 🔧 | **Instruction coverage** | ![15%](media/progress/15.svg) | x2 | Trap placeholders remain in generated functions; a successful code-generation pass does not prove complete semantic coverage |

### Runtime foundation (25%)

| | Work area | Progress | Weight | Evidence boundary |
|---|---|---|---|---|
| 🔧 | **Kernel and SVC** | ![40%](media/progress/40.svg) | x3 | Guest threads and SDK startup execute; guest `svcBreak` reaches diagnostics at the current VI blocker |
| 🔧 | **IPC** | ![60%](media/progress/60.svg) | x3 | Live HIPC traffic reaches file, applet, HID, and VI service handlers; many services remain stubs |
| 🔧 | **Loader and dispatch** | ![80%](media/progress/80.svg) | x3 | Seven local NSOs map and relocate and guest code runs; import coverage and failure cleanup remain incomplete |
| 🔧 | **Host import support** | ![10%](media/progress/10.svg) | x2 | Several measured service handlers run; imported-function coverage is not yet audited against the boot path |
| 🔧 | **Game-library boundary** | ![90%](media/progress/90.svg) | x2 | Generated library ABI validated and loaded locally; hardening and failure-path tests remain |

### Horizon services (20%)

| | Work area | Progress | Weight | Evidence boundary |
|---|---|---|---|---|
| 🔧 | **File system** | ![60%](media/progress/60.svg) | x3 | Live `fsp-srv` opens the user's RomFS and serves raw-image reads; higher-level file operations remain |
| 🔧 | **Input** | ![20%](media/progress/20.svg) | x2 | HID Npad initialization advances with a zeroed shared-memory input region; no host input is wired |
| 🗺️ | **Audio** | ![0%](media/progress/0.svg) | x2 | No game-facing audio service has been exercised |
| 🔧 | **Display** | ![20%](media/progress/20.svg) | x2 | VI returns a synthetic 60-byte NativeWindow Parcel; the run advances to stubbed NVDRV calls, without a renderer |
| 🔧 | **Applet lifecycle** | ![20%](media/progress/20.svg) | x1 | Applet proxy setup is used in live startup; lifecycle and events are mostly stubs |
| 🗺️ | **Time and settings** | ![0%](media/progress/0.svg) | x1 | No game-facing time or settings service has been exercised |

### Graphics (NVN → Vulkan) (15%)

| | Work area | Progress | Weight | Evidence boundary |
|---|---|---|---|---|
| 🗺️ | **NVN startup** | ![0%](media/progress/0.svg) | x3 | No NVN bootstrap has been exercised |
| 🗺️ | **Objects and command buffers** | ![0%](media/progress/0.svg) | x3 | No game command buffers have been translated |
| 🗺️ | **Shader translation** | ![0%](media/progress/0.svg) | x2 | No target shader has been translated or tested |
| ✅ | **First presented frame** | ![100%](media/progress/100.svg) | x2 | Verified 1920x1080 RGBA frame captured via `PAPERCUT_RT_SHOT` (10531 unique colors, nonuniform) |

### Boot and interaction (10%)

| | Work area | Progress | Weight | Evidence boundary |
|---|---|---|---|---|
| 🔧 | **SDK startup** | ![35%](media/progress/35.svg) | x3 | `nn::init::Start` is absent; the explicit init path reaches `nnMain` and then aborts during VI setup |
| 🗺️ | **Unity startup** | ![0%](media/progress/0.svg) | x3 | Unity has not been initialized by the host runtime |
| 🗺️ | **Title screen** | ![0%](media/progress/0.svg) | x2 | No game frame or interactive title screen exists |
| 🗺️ | **Playable level** | ![0%](media/progress/0.svg) | x2 | No human playthrough has been verified |

## Milestones

| ID | Milestone | Status | Exit criterion | Current evidence |
|---|---|---|---|---|
| M0 | Repository and docs | 🔧 in progress | Repository, documentation, and synthetic baseline | Baseline and synthetic tests exist; bring-up docs still need broader cleanup |
| M1 | Layout tooling | ✅ verified | Layout tool prints all seven modules with their build ids | Local 1.0.0 layout matched all seven expected modules and the measured main build id |
| M2 | Lift all modules | 🔧 in progress | `make gen` lifts every instruction in all seven modules | Generated C was produced for all seven modules; trap placeholders mean semantic coverage is incomplete |
| M3 | Build app + library | ✅ verified | `make -j` builds the app and translated game library | Local `make papercut` and `make -j4 pcgame` completed; library loaded by the host |
| M4 | Load and relocate | 🔧 in progress | Reaches `nn::init::Start` with every import resolved or stubbed | All seven NSOs loaded/relocated; `nn::init::Start` was absent, so the explicit fallback reached `nnMain` instead |
| M5 | SDK init | 🔧 in progress | No unhandled SVC; first service request logged | SDK startup reaches file, HID, and VI service requests; the guest then calls `svcBreak` during display setup |
| M6 | Service bring-up | 🔧 in progress | First blocking service implemented; boot advances to the next blocker | Local RomFS, HID, and VI OpenLayer setup advance to NVDRV commands; generic NVDRV replies precede a guest null dereference |
| M7 | Unity player | 🗺️ roadmap | Unity initializes its files, input, time, and renderer | Unity has not been started |
| M8 | First frame | ✅ verified | A frame is presented | Verified 1920x1080 RGBA frame captured via `PAPERCUT_RT_SHOT` (10531 unique colors, nonuniform) |
| M9 | Interactive | 🗺️ roadmap | Input reaches the game; title screen responds | No interactive game session exists |

## Evidence log

Newest first. Synthetic checks, builds, target-file measurements, and live boots are
separate kinds of evidence; none is a substitute for another.

| Date | Checkpoint | Evidence |
|---|---|---|
| 2026-11-30 | M8 first verified real frame | `PAPERCUT_RT_SHOT` captured `/tmp/opencode/rt_sel100.png` (1920x1080 RGBA, 10531 unique colors, nonuniform block std); probe `TIMEOUT` deepest_stage `first_present`, fingerprint `1fc297c8dd3c`, 21574 IPC calls, no guest fault. HLE selector-entry hook sets derived layout b70=1 before indirect UI update; selector returns 1. `make test` passes. Commit `59ec5d1` pushed to origin/test |
| 2026-11-30 | M6 binder HLE | `make test-binder-hle` passes after adding a regression for reply-Parcel rewinding. Bounded boots now reach `BpBinder::transact` code 3 (`DEQUEUE_BUFFER`) and code 1 (`REQUEST_BUFFER`) with HLE replies returning `NO_ERROR`. The previously observed `Fence::flatten` fault and zero-handle wait chain no longer appear in the latest trace. The next fault was traced to the shared write/read cursor of the reply Parcel: the HLE wrote `hasGraphicBuffer=1` and a `GraphicBuffer`, but the guest read `hasGraphicBuffer=0` because the cursor was at the end; the null output pointer was then dereferenced in `f_700244d368`. A `Parcel::setDataPosition(0)` fix is implemented and unit-tested, but a bounded boot after that fix has not yet been captured. No game-driven frame is verified |
| 2026-11-29 | M5/M6 live bring-up | Game version 1.0.0, main build id `93a98177f8bc854f90a34b2947fddaf2`; seven modules loaded and relocated. Startup entered `nnMain`, opened the 1,240,281,948-byte virtual RomFS, completed measured HID setup, and returned a 60-byte VI NativeWindow Parcel for commands 1010/2020. NVDRV cmd 0 has an A descriptor of 0x14 bytes; cmd 1 carries 12 CMIF bytes (`000000000547b0c000000000`) with X and C descriptors of 0xb0 bytes; cmd 2 carries four zero bytes. The stub returns success and 0x40 zero CMIF bytes for each. The fault report records guest PC `0x70024136c8`, fault address zero, and `x0=0`; static inspection confirms the generated function reads through `x0` at entry. This establishes a null receiver, but not which response produced it or the required Open/Ioctl output contract. No NVN/Unity initialization, frame, successful boot, or playability is verified |
| 2026-11-29 | M3/M4 target build | `make -j4 pcgame` linked the locally generated library; `make papercut` built the Linux host. `nn::init::Start` was not exported, so the explicit SDK startup fallback called `nnMain` |
| 2026-11-29 | M1/M2 target data | Local layout identified seven modules with main build id `93a98177f8bc854f`; full generation completed. Generated guest C and the library remain ignored local build outputs |
| 2026-11-29 | Research | An earlier import inventory recorded 1,214 imports, including 1,158 guest-resolved entries; integrated host-import coverage remains incomplete |
| 2026-11-29 | Research | The target is Unity `5.5.0p1` with IL2CPP; this is research, not evidence that Unity initialized |

## Next evidence to collect

1. Establish the meaning and expected outputs for the 0x14-byte Open input and the 0xb0-byte Ioctl buffers, then determine which call produces the null receiver. The current trace records scalar words and descriptor sizes but deliberately does not read descriptor contents. Implement the measured contract with synthetic tests only after its response format is established.
2. Keep adding only the service or HLE behavior demonstrated by the new boot log; leave graphics and Unity explicitly incomplete until observed.
3. Audit trap placeholders and rebuild the generated library whenever generator sources change.
4. Reach Unity initialization and an actual presented frame before advancing M7–M9; never infer playability from service stubs or a successful link.

A boot that stops at a named blocker is useful evidence. It is not a playable milestone.

Detailed checkpoint notes: [NVDRV bring-up handoff](superpowers/handoffs/2026-11-29-nvdrv-bringup.md).
