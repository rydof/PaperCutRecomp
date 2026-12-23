# Boot probe

One bounded offscreen boot produces one compact JSON object on stdout and a copy in `out/probe/<timestamp>.json`.

## Run

    ./probe.py                         # build if changed, 30 s hard timeout
    make probe                         # same
    ./probe.py --seconds 10 --hang-after 3
    ./probe.py --scenario clean         # also: fault, timeout, hang

## Compare

    tools/compare_trace old.json new.json
    tools/compare_trace old.json new.json --reference ref.json --reference-format json

Reference traces use a caller-supplied path and format (`json`, `jsonl`, `text`, `ryujinx`, or `auto`); no emulator format is assumed. Ryujinx CMIF logs are compared by service name because their method names have no numeric cmif ids.

## Report (fixed fields)

- `exit_reason`: `CLEAN_EXIT`, `GUEST_FAULT`, `HOST_CRASH`, `TIMEOUT`, `HANG_SUSPECTED`, `BUILD_FAILED`
- `duration_s`, `last_ipc`, `last_svc`, `last_guest_pc`
- `fault`: type, address, registers, 16 guest bytes or symbol/offset code context
- `progress`: IPC calls, distinct services/unimplemented/functions, deepest stage
- `last_events`: last 50 ring entries; `fingerprint`: 12 hex chars, excludes duration and event volume

Milestones: loader_done → main_entered → first_service_connect → first_thread_spawned → first_gpu_init → first_command_submit → first_present.

## Determinism

Fixed RNG seed (`PAPERCUT_PROBE_SEED`), fake 19.2 MHz clock, serial guest scheduling, dummy SDL video, and no network/input/save backends. Override scheduling with `PAPERCUT_PROBE_SERIAL_OFF=1`. Tracing is compiled in by default but off at runtime unless `PAPERCUT_TRACE=1`; `-DPAPERCUT_TRACE=0` compiles hooks out. Ring size defaults to 256 (`--ring` / `PAPERCUT_TRACE_RING`, max 4096). Scenario fixtures are byte-identical except `duration_s`; the real game's own wall-clock waits can still vary event volume, so compare fingerprints and deepest stage for progress.
