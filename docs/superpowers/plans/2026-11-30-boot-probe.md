# Deterministic boot probe harness

## Goal
Add one observation-only command that produces a stable JSON report for every bounded offscreen boot.

## Files
- `runtime/trace.h`, `runtime/trace.c`: env-gated ring buffer, counters, deterministic tick clock, JSON dump.
- Hook call sites: `runtime/main.c`, `runtime/ipc.c`, `runtime/kernel.c`, `runtime/dispatch.c`, `runtime/boot_stubs.c`, plus milestone hooks in service files where already available.
- `tools/probe.py`: build, bounded run, normalize runtime JSON, print/save final report, classify exit reason.
- `tools/compare_trace`: compare fingerprints, progress deltas, unimplemented-service changes.
- `tests/test_trace.c`, `tools/test_probe.py`: failing tests first.
- `PROBE.md`: usage and field meanings.

## Order
1. Write failing unit tests for ring behavior, counters, fingerprint/report shape, and compare output.
2. Implement tracing layer and hooks.
3. Implement probe entry point and compare tool.
4. Test clean exit, deliberate unimplemented-service fault, and timeout.
5. Run twice unchanged and diff reports excluding `duration_s`.
6. Remove the earlier temporary `tools/boot_probe.py` / `probe-boot` target so there is one entry point.

## Constraints
- No lifter/recompiler changes.
- No game-behavior fixes.
- Tracing disabled by default; near-zero overhead when off.
- Deterministic tick advances per recorded event, never by wall time.
