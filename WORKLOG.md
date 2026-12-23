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

## Iteration 10 (shared-memory cleanup + build green; input NOT yet verified)
- Re-read authoritative generated `f_7002784748` (sdk_059.c) in full: `nn::hid` reads Npad LIFO header `bufcount@lifo+0x08`, `tail@+0x10`, `count@+0x18`, entries `@lifo+0x20`, stride `0x30`, `sampling@entry+0x00`, `NpadFullKeyState(0x28)@entry+0x08`, `x[25]=lifo-0x28`. This matches `hid_shmem_write_lifo`.
- CORRECTED earlier misread: generated `f_70028785a4` (sdk_101.c) is **memcpy/memmove**, NOT an A-button bit test. Reverted `HID_BUTTON_A` to `(1ull << 0)` (real `nn::hid` A; consistent with HANDOFF).
- Removed duplicate `static` globals `g_hid_shmem`/`g_hid_shmem_sample`/`g_hid_frame`; dropped leftover read-watch includes (`sys/mman`,`signal`,`ucontext`); kept no-op `stdio`. No temp diagnostics committed.
- FIXED pre-existing `make test` failure (`test-binder-hle`): `publish_queued_frame` calls `input_frame` but target didn't link `hid.c`; added `__attribute__((weak)) void input_frame(uint64_t)` no-op in `binder.c` (hid.c strong def wins; matches `rt_fault_watch` weak pattern). Verified `make test-binder-hle` + full `make test` rc=0 + `make -j4 papercut`. Confirmed pre-existing at clean HEAD via `git stash`.
- Kept `__attribute__((weak)) rt_fault_watch` fallback (read-watch removed).
- Restored pre-existing lowercase `handoff.md` deletion; `HANDOFF.md` active.
- STRICT INPUT STILL NOT CONFIRMED: `python3 tools/input_response_check.py --frame 60 --timeout 90` → `response_detected=false`, `mean_abs_diff=6.698` (threshold 15.0), `pixels_gt_30_ratio=0.054`, `max_pixel_diff=109`, `correlation=0.901`. Layout provably correct; remaining suspects = render noise/flaky `first_present` vs actual input reaction; per systematic-debugging, 3+ failed fixes => question architecture, not stack another guess.

## Iteration 11 — render-noise-floor probe (fresh evidence; input reaction NOT confirmed)
- Custom probe (no code change; temp script in /tmp, not committed): at frame 60, TWO baseline (no-inject) runs + ONE injected run, native 1920x1080x4, same env as input_response_check.
- NOISE  baseline#1 vs baseline#2 : mean_abs_diff=6.558, pixels_gt_30=0.0543, max=191.25, corr=0.8940
- SIGNAL baseline#1 vs injected   : mean_abs_diff=6.882, pixels_gt_30=0.0560, max=191.25, corr=0.8874
- SIGNAL baseline#2 vs injected   : mean_abs_diff=6.116, pixels_gt_30=0.0494, max=191.25, corr=0.9090
- CONCLUSION: injected-input difference is NOT larger than baseline-vs-baseline render noise. No reliable rendered-output input signal; `response_detected=false` is due to per-run render variation (~6.5; flaky first_present/audio-pump timing) + ~0 input signal vs threshold 15. The strict two-independent-runs A/B cannot cancel noise. Layout proven correct; button bit irrelevant. make test green. NOT claiming response_detected=true.

## Iteration 12 — non-pixel input-reaction probe (fallback; still NOT confirmed)
- Concrete non-pixel check: `PAPERCUT_FNPROF=1` logs `[FN] enter=...`; frame-60 two-run compare of generated-call counts.
- no1 vs no2 (baseline vs baseline, noise): totalA=2635717 totalB=2590681 ndiff=47 distinct=4678/4678
- no1 vs yes (baseline vs injected, signal): totalA=2635717 totalB=2618547 ndiff=47 distinct=4678/4678 (same fns)
- CONCLUSION: run-to-run call-count noise (per-run frame-count variation) == injected-vs-baseline; no input REACTION signal non-pixel either. Falsified `PAPERCUT_AUDIO_OFF` noise-reduction (reverted; make test rc=0; git diff clean). Pixel `response_detected=true` unreachable given noise floor >= signal. make test green; nothing to commit; NOT claiming input verified.

## Iteration 13 (Step 1: O1 CPU vs wall measurement)
- Verified O1 (`build/papercut` + `pcgame.so -O1`): probe mode 35s `wall=35.009s cpu=36.017s ratio=1.029`; Vulkan headless 25s `wall=25.216s cpu=27.061s ratio=1.073`, `frame 27 @t=6.1s 12.7 fps max 222ms` (100% CPU-bound, ~10-40x faster than O0's 0.3-1.5 fps in HANDOFF.md).
- Discrepancy vs HANDOFF.md: no O0 `.so` backup exists in `/tmp`; `0xea01` WaitSynchronization in probe mode is `tid=0x50 handle=0x10c timeout=0x0` (non-blocking poll, not a blocking timeout).
- `make test` rc=0; `./probe.py` fingerprint `07a7766f4493` (`TIMEOUT`, `first_present`). Next: Step 2 off-CPU accounting.

## Iteration 14 (Steps 2 & 3: off-CPU accounting + 0x10c handle diagnosis)
- Added env-gated `PAPERCUT_WAIT_PROF=1` in `runtime/trace.c` + `kernel.c`/`nvn/objects.c`; top waits in 20s VK headless are `cond_wait` (worker threads waiting on main/GPU, not `present_pace` or `wait_sync`).
- Identified `0x10c` via `PAPERCUT_WAIT_TRACE=1`: created by `appletOE` cmd 0 (`am_init_once` `msg_event_r`). `0xea01` is a legitimate `timeout=0` non-blocking poll on an empty applet message queue (no signal missing).
- `make test` rc=0 (`test-trace`, `test-kernel`, `test-probe`). Next: Step 4 virtual time.

## Iteration 15 (Step 4: PAPERCUT_VIRTUAL_TIME=1)
- Implemented env-gated `PAPERCUT_VIRTUAL_TIME=1` in `runtime/kernel.c` (`rt_ticks`, `probe_random`, `guest_sleep`), `runtime/nvn/objects.c` (`nvnDeviceGetCurrentTimestampInNanoseconds`, `present_pace` calling `audout_pump`), `runtime/services/audio.c`, and `runtime/main.c`.
- Added `test_virtual_time` to `tests/test_kernel.c` (failed first, now passes); `make test-kernel test-audio-service` rc=0.
- Frame-20 Vulkan headless baseline diff dropped from ~6.5 to `mean_abs_diff=3.2410` (`pixels_gt_30_ratio=0.0165`). Next: Step 5 HID read watch & present-path check.

## Iteration 16 (Steps 5 & 6: HID read-watch + RomFS loading root cause)
- Verified `PAPERCUT_HID_READ_WATCH=1` via `rt_fault_watch` (`mprotect rc=0`): 200+ hits with advancing `sample` (6..1199) and `frame` (0..198) at `off=0x18` ("input delivered and read").
- Captured frames 20, 60, 120, 240, 360, 600, 800 (`PAPERCUT_VIRTUAL_TIME=1`): game stays on Loading screen; A/B at frame 120 showed no input response (`b1 vs b2=3.7287`, `b1 vs i1=0.6993`).
- Root cause: Ryujinx log shows 20,231 `IStorage: Read` calls during initial load; `PAPERCUT_FS_PROGRESS=1` showed `reads=7000` (~552 MB) at 90s, and `task-350` exited around ~145s after `reads=6500`. Temp diagnostics reverted; `make test` rc=0.

## Iteration 17 (Criterion 1 met: bit-identical virtual-time baseline frames)
- Locked `g_virtual_ns` to pure frame-stepped advancement (`kernel_virtual_now_ns()` read-only, `guest_sleep()` 1ms without mutating `g_virtual_ns`, `async_exec()` off under `PAPERCUT_VIRTUAL_TIME=1`, `SDL_GetTicksNS()` virtualized in `exec.c`).
- Updated `test_virtual_time` in `tests/test_kernel.c`; `make test-kernel test-audio-service` rc=0.
- Verified two consecutive baseline runs at frame 20 (`62cf403ed759...`, `mean_abs_diff=0.0000`) and frame 60 (`a6c7c1d280a8...`, `mean_abs_diff=0.0000`) are bit-identical. Next: diagnose ~145s exit during RomFS loading.

## Iteration 18 (nvnTextureGetMemoryPool fix + Makefile nvn.h dep)
- Fixed `nvnTextureGetMemoryPool` in `runtime/nvn/objects.c` / `nvn.h` to return `TEX->pool_guest` instead of `0` (fixes `signal 11 addr=0x158` when freeing loading-screen textures).
- Added `runtime/nvn/nvn.h` prerequisite to `build/nvn/%.o` in `Makefile`.
- Verified with `SAVAGEWIND_GPU=1`: passed `t=114s`, reached frame 1691, finished RomFS loading, and hit `[hid] cmd 203 unsupported` (`CreateActiveVibrationDeviceList`). Next: implement `hid` cmd 203+.

## Iteration 19 (hid cmd 203 CreateActiveVibrationDeviceList + companion commands)
- Added TDD test in `tests/test_hid_service.c` (failed on cmd 121 first, now passes) and implemented `hid` cmd 203 (`IActiveVibrationDeviceList`) + vibration/Npad/SixAxis companion commands in `runtime/services/hid.c`.
- `make test-hid-service` rc=0. Next: run `SAVAGEWIND_GPU=1` past `t=174s` to reach the Title Screen.

## Iteration 20 (All 3 /goal criteria verified: bit-identical baselines, Npad shmem reads, repeatable A/B input response)
- Fixed `runtime/services/hid.c`: single-bit Npad style (`id=0` `0x04` JoyDual, `id=8` `0x02` Handheld), removed `+0x4208` LIFO overwrite, added `PAPERCUT_HID_PULSE_MS`, gated `HLE_FUNC` behind `PAPERCUT_HID_HLE`.
- Verified Criterion 1 (bit-identical virtual-time baselines at frame 20 `62cf403ed759...` and frame 60 `a6c7c1d280a8...`, `mean_abs_diff=0.0000`), Criterion 2 (`PAPERCUT_HID_READ_WATCH=1`: 36,000+ Npad reads at `0x9a00`/`0xa0e0`/`0x31a00`/`0x320e0` with advancing `sample` 1..3273), and Criterion 3 (frame 3380 pulsed A: Run 1 `mean_abs_diff=121.5550` `pixels_gt_30_ratio=0.7246`, Run 2 `mean_abs_diff=122.0822` `pixels_gt_30_ratio=0.7277`).
- Updated `tools/input_response_check.py`; `make test` rc=0.

## Iteration 21 (Verify starting state on branch `test`)
- Branch `test` (HEAD `3491539`), `make test` rc=0, `./probe.py` `TIMEOUT` (30.058s), fingerprint `1fc297c8dd3c` (vs `07a7766f4493` in `HANDOFF.md`), `deepest_stage=first_present`, `distinct_services=14`, `ipc_calls=24127`, `distinct_functions=3834`.
- Next: inspect existing `out/frames/title_baseline_3380.png` and `out/frames/title_injected_3380.png`, then implement `hid_script_eval`, `hid_host_set_state`, and SDL3 input.

## Iteration 22 (Scripted input sequence + SDL3 keyboard/gamepad controls)
- Added `runtime/services/hid.h`, `hid_script_eval`, `hid_host_set_state`, `hid_host_set_connected`, and `PAPERCUT_HID_SCRIPT` support in `runtime/services/hid.c` with TDD tests in `tests/test_hid_service.c`.
- Added `runtime/hid_sdl.c` (SDL3 keyboard WASD/arrows/buttons + gamepad hotplug/axes/triggers) and weak `input_focus_update`/`input_handle_event` in `runtime/compat/stubs.c`.
- `make test` rc=0 and `make -j4 papercut` succeeded cleanly. Next: add multi-frame capture helper and navigate from title screen to playable level.
- Visuals: `seq3/frame_3400.png` ("Number of players: 2 Players highlighted above 1 Player, P1 JoyDual connected, P2 disconnected"); `seq3/frame_3500.png` ("Modal dialog: Prepare 2 controllers. [OK]").

## Iteration 23 (Virtual stick bits + scripted navigation into playable level)
- Added Switch `nn::hid` virtual stick-direction bit synthesis (bits 16..23) in `runtime/services/hid.c` with TDD test in `tests/test_hid_service.c`, plus `PAPERCUT_RT_SHOT_LIST`/`PAPERCUT_RT_SHOT_DIR` in `runtime/nvn/vulkan/exec.c`.
- Navigated from Title Screen to playable level (`out/frames/playable_level.png`, 1920x1080, 56480 colors, `flat_frac=0.925`) via `PAPERCUT_HID_SCRIPT="A:3260:20,DOWN+LY=-32767:3430:20,A:3480:20,A:3640:20,A:3800:20,A:3960:20,A:4120:20,A:4280:20,A:4440:20,A:4600:20"`.
- Visuals: `seq7/frame_4040.png` ("Joy-Con intro animation"); `out/frames/playable_level.png` ("Playable tutorial level: 'Let's learn the basics!' with Snip and Clip on graph paper").

## Iteration 24 (Full verification, rt_fault_watch fix, and handoff)
- Fixed `rt_fault_watch` nested SIGSEGV in `runtime/services/hid.c` using `g_hid_last_buttons`; verified `PAPERCUT_HID_READ_WATCH=1` (`[hid-watch-npad] hit #400 off=0xea00 val=0x0 btns=0x1 sample=38 frame=37`).
- Verified baselines at frame 3380 (`mean_abs_diff=2.3119`), baseline vs `A:3260:20` at frame 3380 (`mean_abs_diff=45.2076`, `pixels_gt_30_ratio=0.3829`), and `A` vs `B` on "Number of players" at frame 3480 (`mean_abs_diff=103.1240`, `pixels_gt_30_ratio=0.5917`).
- Updated `tools/input_response_check.py` (`--script`/`--alt-script`); `make test` rc=0; `./probe.py` `TIMEOUT` (30.058s), fingerprint `1fc297c8dd3c`, `deepest_stage=first_present`, `ipc_calls=24923`, `distinct_functions=3830`.

## Iteration 25 (Interactive window rendering on internal display eDP-1)
- Fixed `runtime/compat/stubs.c` (`g_settings.gpu=-1`, `vsync=VSYNC_DEFAULT`, `hdr=HDR_OFF`, `winsize_effective` 1280x720, 16:9 letterbox/pillarbox `output_scale`) and `runtime/main.c` (run `nvn_vk_ui_run()` on OS main thread).
- Updated `runtime/nvn/vulkan/device.c`: `"Paper Cut"` title/metadata, F11/Alt+Enter fullscreen toggle, `pick_internal_display()` + `SDL_HINT_VIDEO_DRIVER=x11` (selects `eDP-1 15"`, never Dell), `PAPERCUT_NO_FOCUS` flag; added `make run` in `Makefile`.
- Verified `make test` rc=0, `./probe.py` (`deepest_stage=first_present`, `fault=null`, `distinct_services=14`), hidden 1280x720 swapchain on `eDP-1` + GPU 1 (`build/window.png`), and real-time 60 fps (`~16.6 ms/frame`).

## Iteration 26 (Fix real-time frame-2/98 hang: single-core default + 16.67ms audio pump)
- Defaulted `SAVAGEWIND_ONE_CORE=1` and `SAVAGEWIND_NO_PREEMPT=1` (opt-out via `=0`) in `runtime/kernel.c` to prevent multi-core Unity JobQueue livelock.
- Changed `AUDOUT_RELEASE_DELAY_NS` to 10ms (`runtime/services/audio.c`) and `audio_pump_thread` interval to 16.67ms (`runtime/main.c`) to prevent prio-29 audio thread from starving prio-44 game threads.
- Verified `make test` rc=0, `./probe.py` (`deepest_stage=first_present`, `fault=null`), 20s real-time hidden windowed run (1057 frames, ~56-60 fps), `out/frames/window_title.png` (1280x720, 43301 colors), and `out/frames/window_playable.png` (1280x720, 42774 colors).

## Iteration 27 (Step 1: Eliminate hid_call_real symbol-table scans)
- Gated `nn::hid::GetNpadStyleSet`/`GetNpadState*`/`GetNpadStates*` in `hle_lookup_impl` (`runtime/dispatch.c`) behind `PAPERCUT_HID_HLE` with TDD test in `tests/test_hle_binding.c`, and added a 16-entry symbol cache in `hid_call_real` (`runtime/services/hid.c`).
- `make test` rc=0; 95s real-time playable-level run improved from 31.9 fps (avg 31.34ms, p50 31.82ms, 96.4% CPU) to 59.2 fps (avg 16.90ms, p50 16.68ms, p95 27.59ms, max 35.07ms, 80.3% CPU).

## Iteration 28 (Step 2: Lock-free per-thread rt_dispatch cache)
- Added 8192-entry TLS direct-mapped cache with generation invalidation in `runtime/dispatch.c` (`rt_dispatch`, `dispatch_init`, `dispatch_override`) and TDD tests in `tests/test_dispatch.c`.
- `make test-runtime test-hle-binding` rc=0; 95s real-time playable-level run improved to 59.8-59.9 fps (frames 5000..5500: avg 16.70ms, p50 16.66ms, p95 23.86ms, p99 26.93ms, max 33.69ms, 74.3% CPU).

## Iteration 29 (Step 3: Optimize pcgame.so compiler flags)
- Added `GAME_CFLAGS ?= -O2 -march=native -fPIC -fno-strict-aliasing -fwrapv` in `Makefile` and rebuilt `build/pcgame.so`.
- `./probe.py` `TIMEOUT` (30.049s), `fault=null`, `deepest_stage=first_present`, `ipc_calls=34515`; 95s real-time playable-level run locked at 60.0 fps (frames 5000..5500: avg 16.67ms, p50 16.66ms, p95 22.25ms, p99 24.57ms, max 26.07ms, 67.2% CPU).

- **2026-12-02 (Polish & Features)**: Renamed all `SavageWind` / `SAVAGEWIND_*` references to `PaperCut` / `PAPERCUT_*` (0 matches); fixed `O_APPEND` `pwrite` bug & added persistent `save/` + MS-NRBF `save_editor` + `Save Editor` launcher tab; added `gpu_preference` (`auto`/`dedicated`/`integrated`) + `perfmon.c` (FPS, 1% low, CPU/RAM HUD); modernized `paper_theme` & `launcher.cpp` (auto-sized pill tabs, zero truncation, in-launcher `gen.py` + `make pcgame` codegen). `make papercut` and `make test` pass (rc=0).

- **Cross-platform, Perf, Upscaling, Key Remap & Dynamic Icons (Phases 1–5)**: Added `windows.c`/`macos.c`/`win_compat.h` + CI; replaced `-march=native` with `x86-64-v2`, enabled `g_vk.pcache` everywhere, added texture-hash backoff & 16 MiB thread stack; ported `output_scale.c`, FSR 1/FSR 3.1, and DLSS; added interactive key remapping + live controller detection; added `controller_icons.c` + `textures.c` live hot-swap (`make test` rc=0).

- **2026-12-02 (Loading Hitch Elimination, 4K 60fps & Upscaler Verification)**:
  - Eliminated Write-Combined (WC) `vk_transient()` read-backs in `exec_copy.c` and `textures.c`, specialized `controller_icons.c` SDF rendering (`fill_circle`/`fill_rrect` + `blend_pixel_fast()`), and eliminated double-deswizzle / scattered WC writes in `textures.c:upload_levels()` (`vk.h` `icon_checked`, `deswiz_scratch`). Loading hitches on 2048x2048 atlases dropped from 535–584 ms to 68–89 ms.
  - Updated `perfmon.c:perfmon_snapshot()` to report live ongoing stalls (>500 ms).
  - Fixed `output_scale.c` (`sx`/`sy` scaling for `RS_OUT` + `dynamic_res_tick()`), wired `g_settings.sharpening` into `exec.c:post_process()` for FSR 1 and standalone RCAS, and gated `UPSCALE_FSR3`/`UPSCALE_DLSS` on `mvec_enabled()` with clean fallback to `UPSCALE_FSR1` in `device.c` and `exec.c`.
  - Verified on NVIDIA Quadro T1000 Mobile (muted `SDL_AUDIODRIVER=dummy`): True 4K (`render_scale=200`, 3840x2160) locked at **59.8–60.0 FPS** (`gpu 3.4–5.1 ms/frame`, `cpu exec 1.3–1.8 ms/frame`); 4K + FSR 1 Quality at **59.4–60.1 FPS**. Verified `button_icons` (`nintendo`/`xbox`/`playstation`), `vsync` (`on`/`off`/`adaptive`), `--launcher`, `probe.py --no-build` (`first_present`, `fault=null`), and unit/integration tests.

- **2026-12-02 (Fix Startup Vulkan Device Lost & Per-Frame Swapchain Recreation)**:
  - Fingerprint `16444aaa5e0c`, `deepest_stage=first_present`, `distinct_services=14`, `fault=null`.
  - Root cause 1: `tex_scale_group()` / `vk_make_scalable_like()` scaled block-compressed 16:9 textures (1024x576 BC1 `0x41`) below 1x (e.g. 788x443 under FSR1 Ultra Quality or 683x384 at 720p); `copy_buffer_to_texture()` then issued `vkCmdCopyBufferToImage` with `1024x576` extent past the smaller image allocation, triggering `VK_ERROR_DEVICE_LOST`. Excluded block-compressed formats via `tex_format_is_block_compressed()` (`tex_geometry.c`, `textures.c`) and added mip-bounds clamping in `exec_copy.c`.
  - Root cause 2: `device.c:frame_begin()` compared `SDL_GetWindowSizeInPixels` (1920x1043 on X11 borderless fullscreen) against `g_vk.sc_extent` (1920x1080 from `caps.currentExtent`), recreating the swapchain every frame. Tracked `sc_win_w`/`sc_win_h` in `create_swapchain()`.
  - Verified: `test_tex_geometry` + all unit tests pass, `./probe.py --no-build --seconds 15` passes, 20s windowed launch with `papercut.ini` (`fullscreen=1`, `vsync=adaptive`, `upscaler=fsr3`) runs cleanly with `swapchain_count=2` and 0 device lost, and headless scale matrix (`50%`, `75%+FSR1`, `100%+FSR3`, `200%`) loads all 7 atlases with 0 errors.

- **2026-12-02 (Eliminate CopyBufferToTexture Double-Upload & High-Contrast Keyboard Keycaps)**:
  - Added `vk_tex_for_full_copy()` in `runtime/nvn/vulkan/textures.c` / `vk.h` and used it in `exec_copy.c:copy_buffer_to_texture()` when overwriting a full texture (`level=0`, full WxH, single mip), skipping redundant `upload_texture()` (`hash_full` + `tegra_deswizzle` + `vkCmdCopyBufferToImage`) of uninitialized guest memory.
  - Headless 1080p loading benchmark improved: `upload` 338.8→205.1 MB (-40%), `tex upload` 297→7 ms (-97.6%), loading p95 33.60→21.48 ms (-36%), p99 60.95→31.36 ms (-49%), max hitch 259.95→134.56 ms (-48%), >20ms frames 85→28 (-67%).
  - Updated `controller_icons.c` keyboard keycaps to high-contrast dark charcoal (`#1C1E26`) with crisp white outer rim and pure white (`#FFFFFF`) glyph + drop shadow so letters stay readable on light/dark backgrounds and under Unity vertex-color tinting; added contrast assertion in `test_controller_icons.c`.
- **2026-12-23 (Playtest fixes and documentation review)**:
  - Frame fence reported on time (`PAPERCUT_GPU_OVERLAP` off by default): small vertex fetches overwritten under the GPU went from about 1 in 10 to 0 of 810,000.
  - Fixed a freeze in `svcSetThreadActivity` and a use of finalized memory pools; added regression tests. Local suite: 293 of 293 with game files.
  - Repaired CI on Linux, Windows, and macOS. The macOS tests exposed an empty host function table on macOS and Windows: game imports were never bound there. Fixed and tested on both.
  - Open: a thin red line seen in one frame under heavy load.
  - Revised all current documents and moved the obsolete `handoff.md` to `docs/superpowers/handoffs/2026-11-30-first-game-frame.md`; its name differed from `HANDOFF.md` only by case, which breaks checkouts on Windows and macOS.
