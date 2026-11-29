# Architecture

[Back to the README](../README.md)

This page is the maintained, concrete version of the design. The full rationale and
trade-offs are in
[docs/superpowers/specs/2026-11-29-papercut-recomp-design.md](superpowers/specs/2026-11-29-papercut-recomp-design.md).

## The shape of it

```
 player's dump                         this repository
┌──────────────────┐          ┌─────────────────────────────────────────┐
│ exefs/           │          │ tools/                                  │
│  main            │  make    │  nso.py → layout.py → gen.py → C        │
│  sdk             │ ───────► │  (lifter, regs, flags, patches)         │
│  subsdk0..4      │  gen     └─────────────────────────────────────────┘
│ romfs/           │                         │
└──────────────────┘                         ▼
        │                          generated/ (ignored)
        │                          pcgame.so / pcgame.dll
        │                                    │
        │                          ┌─────────▼─────────┐
        └────────────────────────► │  runtime/         │
             read in place         │  loader, kernel,  │
                                   │  IPC, services,   │
                                   │  NVN → Vulkan     │
                                   └─────────┬─────────┘
                                             ▼
                                        native window
```

The app contains no game code. The game library contains only code generated from the
player's own files.

## Build pipeline

1. **NSO loading** — `tools/nso.py` decompresses each module's three segments and parses
   MOD0, the dynamic table, symbols and relocations.
2. **Layout** — `tools/layout.py` assigns each module a guest base in the Switch load
   order (`main`, `subsdk0`…`subsdk9`, `sdk`) and writes `layout.txt` and `layout.c`.
3. **Lifting** — `tools/gen.py` walks each module's text, lifts AArch64 to C with
   `tools/lifter.py`, and emits chunked C plus a function address table and pointer
   table per module.
4. **Optimisation** — `tools/regs.py` and `tools/flags.py` keep each function's hot
   registers and flags in C locals (`--locals`).
5. **Patching** — `tools/patches.py` replaces specific instructions only where a
   version-checked site says so. At bring-up both the site table and the patches are
   empty.
6. **Compilation** — the generated C becomes `pcgame.so` (Linux) or `pcgame.dll`
   (Windows), with a build id that encodes the generator, flags, layout and game
   version.

## Runtime layers

| Layer | Files | Responsibility |
|---|---|---|
| Platform | `runtime/platform/linux.c`, `windows.c` | window, Vulkan instance/device, timing, paths |
| Kernel | `runtime/kernel.c`, `ksync.c` | SVC dispatch, guest threads, events, handles, shared/transfer memory |
| IPC | `runtime/ipc.c` | HIPC request/response, service and domain objects |
| Services | `runtime/services/` | `fs`, `hid`, `audio`, `vi`, `am`, `time`, `set`, … |
| NVN | `runtime/nvn/` | NVN objects, command buffers, Maxwell translation, Vulkan submission |
| HLE | `runtime/hle/` | host overrides for symbols the guest cannot provide |
| Game library | `runtime/gamelib.c`, `loader.c`, `dispatch.c` | load, validate, relocate, dispatch |
| App | `runtime/main.c` | boot order and lifecycle |

## Boot order

```
plat_init
  → rt_paths_init
  → gamelib_load            (dlopen pcgame, check GAMELIB_ID)
  → loader_load             (map 7 NSOs, relocate, resolve imports)
  → dispatch_init           (guest address → C function)
  → kernel_init
  → find nn::init::Start    (in sdk)
  → kernel_run_main         (start guest)
```

The guest then runs the SDK's init path and Unity's player. Every service request,
syscall, NVN call and unresolved import is logged.

## Import resolution

`runtime/loader.c` resolves an undefined symbol in this order:

1. a host implementation registered by `HLE_FUNC` (wins over the guest SDK);
2. an export from another guest module;
3. zero for a weak undefined symbol;
4. a host stub that logs `[hle] UNIMPLEMENTED` and returns 0.

The last case is the bring-up map. A preliminary scan of the target dump using the
reference project's tooling counted 1,214 imports: 1,158 resolve to guest modules, 51
have candidate host implementations in the reference code, and 5 were unresolved. Paper
Cut has not integrated those implementations yet.

## Module layout

| Module | Base | Size | Build id |
|---|---|---|---|
| `main` | `0x7000000000` | `0x1cdc000` | `93a98177f8bc854f` |
| `subsdk0` | `0x7001cdc000` | `0x6bb000` | `85368bf46af9812d` |
| `subsdk1` | `0x7002397000` | `0x44000` | `ee4059d22a241707` |
| `subsdk2` | `0x70023db000` | `0xb000` | `a84a504a1a7409fb` |
| `subsdk3` | `0x70023e6000` | `0x1aa000` | `8afe48042b1ba5cf` |
| `subsdk4` | `0x7002590000` | `0x32000` | `417c83b5f604c1d7` |
| `sdk` | `0x70025c2000` | `0x765000` | `e8486fb9dff8295a` |

The layout is regenerated from the player's files; this table is the 1.0.0 measurement.

## Graphics

Unity's Switch backend talks NVN. `main` imports `nvnBootstrapLoader`, and `subsdk3`
contains the NVN middleware. The host intercepts the bootstrap and serves the NVN API.
Command buffers are translated to Vulkan; Maxwell shaders are translated to SPIR-V.
Unity's exact NVN call order is measured from the log.

## Versioning

- `layout.txt` and `pcgame` carry the module build ids.
- The loader refuses a module whose build id or size differs.
- Sites and patches are version-guarded and optional.
- Adding 1.1.0 means measuring its modules, adding its layout/build ids, and testing the
  same milestones.

## Where to change what

| Change | File |
|---|---|
| module order / new version | `tools/layout.py`, `tools/game_sites.py` |
| instruction support | `tools/lifter.py`, `tools/gen.py` |
| a guest instruction patch | `tools/patches.py` |
| a host symbol | `runtime/hle/*.c` with `HLE_FUNC` |
| a service | `runtime/services/*.c` |
| NVN behaviour | `runtime/nvn/` |
| boot order | `runtime/main.c` |
| progress | `docs/STATUS.md` |
