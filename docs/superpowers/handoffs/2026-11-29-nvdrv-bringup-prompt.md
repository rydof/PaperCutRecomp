# Continuation Prompt: NVDRV Bring-up

Continue Paper Cut's Snipperclips 1.0.0 bring-up from the pushed `test` branch checkpoint
`f000605` (or a later commit if present). Read `CONTRIBUTING.md`, `AGENTS.md`,
`docs/STATUS.md`, and the [NVDRV handoff](2026-11-29-nvdrv-bringup.md) before changing
anything. Preserve all local game files and ignored generated/build outputs.

The Linux host loads and relocates all seven modules, enters `nnMain` through the explicit
startup fallback because `nn::init::Start` is absent, and reaches VI OpenLayer setup. It
then receives generic NVDRV replies and faults at guest PC `0x70024136c8` with fault
address zero and `x0=0`. No NVN/Unity initialization, frame, or gameplay is verified.

The bounded trace recorded:

- cmd 0: no scalar CMIF bytes; one A descriptor of `0x14` bytes;
- cmd 1: scalar bytes `000000000547b0c000000000`; X and C descriptors each `0xb0` bytes;
- cmd 2: scalar bytes `00000000`;
- each generic stub reply reports success and `0x40` zero CMIF bytes.

Descriptor contents are not currently logged, and the trace does not identify which reply
caused the null receiver. The Ioctl output contract is unknown.

Proceed as follows:

1. Inspect the current runtime and plan; do not assume the worktree still matches this
   handoff.
2. Trace the guest-side caller and SDK request path for these NVDRV calls. Keep any
   generated-code inspection local and ephemeral.
3. Establish the meaning of the A/X/C descriptors and expected Open/Ioctl outputs. If
   bounded local buffer inspection is necessary, validate guest ranges and keep it limited
   to the needed bytes. Do not persist game data, symbols, paths, or disassembly.
4. Add or refine synthetic tests before changing runtime behavior. Keep request logging
   bounded and avoid descriptor addresses or contents in normal logs.
5. Only implement NVDRV behavior after the observed contract identifies the needed
   response. Write a focused M6 plan with synthetic HIPC tests and stop for human review
   before implementing that service. If evidence remains insufficient, update
   `docs/STATUS.md` and stop rather than guessing.
6. Run relevant tests/builds and record the game version, main build id, checkpoint, and
   exact observed result in `docs/STATUS.md`. Never claim a successful boot or playability
   without the required evidence.

Do not alter unrelated work, commit generated guest output, or push further changes unless
the user requests saving/pushing that new checkpoint.
