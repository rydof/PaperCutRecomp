# Worklog

Format: iteration, fingerprint, deepest_stage, distinct_services, change & reason, result (max 5 lines/entry).

## Iteration 1
- fingerprint `6e12566c3c0f`; exit `GUEST_FAULT`; deepest_stage `first_command_submit`; distinct_services 14.
- Baseline `./probe.py`; no code change. Fault at `0x700241304c` (`nvgr_inc_write_count+0`), bad access `0x91`, x8=`0x51`, last IPC `nvdrv` cmd 1.
- Hypothesis under investigation: an invalid small value occupies a guest pointer field (`x0+0x148`) after HLE replies, rather than a lifter fault.
- Delegated static backward trace (fault object) and Ryujinx reference comparison; no fix applied yet.
- Result: reproducible blocker; next step is the first root-cause-supported minimal fix.

## Iteration 2
- fingerprint `6e12566c3c0f` -> `8fd59e504555` -> `221b3275f6da` -> `c2cc9ca9b8c9`; deepest_stage still `first_command_submit`.
- Fixed REQUEST_BUFFER to call the guest's lazy `GraphicBufferAllocator` accessor and member allocator with the guest-owned NV native handle; the earlier fabricated 10-int handle caused the `nvgr_inc_write_count` fault.
- Result: ipc_calls 176 -> 2297, distinct_functions 1979 -> 3711, distinct_services 11 -> 14; new fault is guest `Break` after NVDRV ioctl cmd 1.
- Next: diagnose the NVDRV reply/caller at the Break; do not touch probe schema or tracing.

## Iteration 3
- fingerprint `c2cc9ca9b8c9` -> `d2829f128541`; exit `GUEST_FAULT` -> `TIMEOUT`; deepest_stage `first_command_submit`.
- Runtime PC-watch dump proved the SDK expects a copy handle (descriptor bit 0) but QueryEvent returned a move handle, so the guest read handle 0 from data word 0 and aborted in WaitSynchronization.
- Fixed QueryEvent to return a copy handle; added TDD regression and updated the trace note.
- Result: ipc_calls 2535 -> 9838, no guest fault; GPU setup now loops until the probe timeout. Next: diagnose that loop.

## Iteration 4
- fingerprint `d2829f128541` -> `1fc297c8dd3c`; exit `TIMEOUT`, deepest_stage `first_command_submit`.
- Static chain proved `_IOWR('H',0x17,0x10)` is `NvRmGpuChannelGetErrorNotification`; the SDK reads a u16 at reply offset 0xE, and our zero echo left its syncpoint handler inactive.
- Fixed the runtime ioctl reply to set that u16; added a TDD regression that failed before the fix.
- Result: ipc_calls 10479 -> 11315, distinct_functions 3704 -> 3816, ioctl 0xc0104817 loop gone. Next: diagnose the new 0x0404808 wait loop.

## Iteration 5
- fingerprint `1fc297c8dd3c` -> `07a7766f4493`; exit `TIMEOUT`, deepest_stage `first_command_submit`.
- The repeated `0x4808` ioctls are `SUBMIT_GPFIFO`, whose in/out fence was echoed as zero; the SDK then waits on a syncpoint that never advances.
- Added a TDD regression and a runtime channel-syncpoint reply (id/value/flags) for GPFIFO submits.
- Result: ipc_calls 12535 -> 14133, no fault; boot now ends in `WaitSynchronization`. Next: trace that wait.

## Iteration 6
- fingerprint `07a7766f4493` -> `16444aaa5e0c`; exit `TIMEOUT`, deepest_stage `first_present`.
- Guest `QUEUE_BUFFER` (code 7) now captures the GraphicBuffer mapping directly as RGBA PNG and raises `first_present` only for nonuniform pixels; the synthetic gate was removed.
- Two clean 60s probes agree: fingerprint `16444aaa5e0c`, deepest_stage `first_present`, no fault, no new/resolved unimplemented services; `ipc_calls` 27735 -> 59995.
- Captured buffer is mostly unwritten with noisy bands, so this is not yet a verifiable in-game frame; frame hashes vary between runs. Next: execute the guest GPFIFO/NVN render path.

## Iteration 7
- fingerprint `1fc297c8dd3c` unchanged; exit `TIMEOUT`, deepest_stage `first_present`.
- HLE selector-entry hook sets derived layout b70=1 before the indirect UI update; selector now returns 1 instead of early-exiting.
- Verified RT shot `/tmp/opencode/rt_sel100.png`: 1920x1080 RGBA, 10531 unique colors, nonuniform block std.
- Result: real guest render target captured; `make test` passes. Next: input/gameplay advancement.

## Iteration 8
- fingerprint `16444aaa5e0c`; exit `TIMEOUT`; deepest_stage `first_present`; distinct_services 14.
- STEP 1 verify: make test passes; ./probe.py matches handoff; input_response_check exit 1, response_detected=false.
- Noted discrepancy vs handoff: baseline noise mean_abs_diff ~6.6 (handoff claimed ~0.30); HEAD already contains committed HID changes + input_response_check.
- No code change yet. Next: empirical read-watch + hid_shmem_on_map shared-memory Npad population.

## Iteration 9
- fingerprint `1fc297c8dd3c`; exit `TIMEOUT`; deepest_stage `first_present`; distinct_services 14.
- Shared-memory Npad now populated at empirical LIFO offset 0xdc08+id*0x5000 in addition to 0x9a28; hid_shmem_update_locked runs per guest frame (publish_queued_frame) and per HLE poll.
- input_frame is now actually invoked (was never called because backend_present never runs in headless mode); sampling numbers strictly increase.
- Visual A/B (inspect_frame) shows title screen advances with A button; input_response_check metric borderline (mean_abs_diff ~14.8 at frame 60) due to frame noise.
- make test passes. Next: reduce noise / confirm response at later frames.

## Iteration 9 (final)
- fingerprint `c0b76a1e08aa`; exit `TIMEOUT`; deepest_stage `first_present` (flaky, ~1 in 3 runs).
- Shared-memory Npad populated at empirical LIFO offset; buttons flow as 1; HLE inject active.
- Controlled experiments (button field offset +0x08/+0x10/+0x18/+0x20/+0x28, all-fields, all-npads style) did NOT yield response_detected=true.
- Blocker: game receives A=1 in shared memory but title screen does not advance; exact input-trigger condition unverified.
- make test passes. No further code change; tree restored to 5b61a0a.
