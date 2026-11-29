# NVDRV Bring-up Handoff

**Date:** 2026-11-29
**Branch:** `test`
**Pushed checkpoint:** `f000605` (`runtime: add bounded NVDRV request tracing`)
**Repository state at handoff:** clean and synced with `origin/test`

## Purpose

Resume the M6 bring-up from the first repeatable failure after VI OpenLayer. The host has
not reached NVN initialization, Unity, a rendered frame, or gameplay. The immediate goal
is to establish the NVDRV Open/Ioctl request and response contract from measured guest
behavior before implementing a service handler.

## Work saved

- `1bb04df` added the startup scaffold and recorded the boot through VI setup.
- `1734f9a` connected the guest crash hook to the Linux platform handler and reports the
  fault address, host PC/LR, guest PC, and guest `x0`–`x3`. `tests/test_boot_stubs.c`
  exercises the report and handler installation.
- `f000605` added a formatter for bounded NVDRV stub traces. It logs up to 16 bytes of
  CMIF scalar request and response data and the X/A/B/C descriptor sizes. It does not
  dereference descriptor pointers or log descriptor contents or addresses.
- The GitHub repository description was updated and verified as:
  “Clean-room Nintendo Switch recompilation of Snipperclips (Unity 5.5/IL2CPP) targeting
  native Linux/Vulkan. Early bring-up reaches startup services; graphics and gameplay are
  not yet implemented.”

## Verification and live result

- `make test` passed, including the IPC trace formatter test and crash-report test.
- `make papercut` passed. The build still reports existing `uint64_t` format warnings and
  an `_GNU_SOURCE` redefinition warning.
- `python3 tools/status_bars.py --check` and `git diff --check` passed.
- The plan's direct command `tools/venv/bin/python tools/test_layout.py` failed because
  running that file directly cannot import the `tests` package. Its layout tests pass
  through `make test`.
- The local Snipperclips 1.0.0 boot loaded and relocated all seven modules. `nn::init::Start`
  was absent, so the explicit startup fallback entered `nnMain`. FS, HID, and VI setup ran;
  the run stopped before graphics/Unity.
- The latest run reproduces a SIGSEGV at guest PC `0x70024136c8`, fault address zero,
  with guest `x0=0`. The generated function at that address begins with a read through
  `x0`. The process exits 134 after the runtime reports the fault and aborts.

## Measured NVDRV trace

The run is against the user's local base game, version 1.0.0, main build id
`93a98177f8bc854f90a34b2947fddaf2`. No dump-derived files or paths were added to git.

| Command | CMIF request | Descriptor sizes | Stub reply |
|---|---|---|---|
| 0 | no scalar bytes | A: `0x14` | success, `0x40` zero CMIF bytes |
| 1 | `000000000547b0c000000000` (three little-endian words: `0`, `0xc0b04705`, `0`) | X: `0xb0`, C: `0xb0` | success, `0x40` zero CMIF bytes |
| 2 | `00000000` | none | success, `0x40` zero CMIF bytes |

The SIGSEGV follows these requests. This timing and `x0=0` do not prove which request or
reply produced the null receiver. In particular, the C descriptor contents and expected
Ioctl output have not been established. Do not turn the request order into a service
implementation assumption.

## Next work

1. Read the current local IPC parser, NVDRV trace formatter, and crash-report path before
   editing; the checkpoint is pushed and the worktree was clean.
2. Trace the guest-side caller and relevant SDK behavior around the measured request. Use
   local generated output only for analysis; do not copy generated code, symbols, or
   disassembly into tracked files.
3. Determine what the 20-byte A descriptor represents and what the 0xb0-byte X/C buffers
   mean, including the expected Ioctl output. If buffer inspection is required, validate
   guest address ranges and inspect only a small bounded amount locally; never log or
   commit game assets or arbitrary descriptor contents.
4. Establish which response causes the null receiver. If the contract becomes clear,
   write a focused M6 plan with synthetic HIPC tests and stop for human review before
   implementing that service. If it remains unclear, record the missing evidence in
   `docs/STATUS.md` and stop without returning success from a stub.
5. Keep graphics, Unity, frame, and playability claims at their current evidence boundary.

## Resume prompt

See the standalone [continuation prompt](2026-11-29-nvdrv-bringup-prompt.md).
