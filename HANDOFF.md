# Handoff: Snipperclips Plus static recompilation

## 1. Repository state
- Branch: `wip/sharedmem-input`
- HEAD: `ae15f21` + uncommitted `WORKLOG.md` / `HANDOFF.md` updates (about to commit)
- Untracked: `MASTER_PROMPT.md`, `tools/inspect_frame.py`
- `make test`: PASSES (rc=0)
- `./probe.py`: `TIMEOUT` (30.1s), fingerprint `07a7766f4493`, `deepest_stage=first_present`, `distinct_services=14`, `ipc_calls=20687`, `distinct_functions=3818`

## 2. Verified facts (this session)
1. **CPU vs Wall (`-O1`):** Probe mode 35s `wall=35.009s cpu=36.017s ratio=1.029`; Vulkan headless 25s `wall=25.216s cpu=27.061s ratio=1.073`, **`12.7 - 31.4 fps`** (100% CPU-bound, ~10-40x faster than `-O0`'s `0.3-1.5 fps` in prior handoff). No `-O0` `.so` backup exists in `/tmp`.
2. **Off-CPU accounting (`PAPERCUT_WAIT_PROF=1`, committed `97abc7f`):** Top waits in 20s VK headless are `cond_wait` (worker threads), not `present_pace` or `wait_sync`.
3. **Handle `0x10c` (`0xea01` WaitSynchronization):** Created by `appletOE` cmd 0 (`am_init_once` `msg_event_r`). `0xea01` is a legitimate `timeout=0` non-blocking poll on an empty applet message queue (no signal missing).
4. **Virtual time (`PAPERCUT_VIRTUAL_TIME=1`, committed `ae15f21`):** Hooks `rt_ticks()`, `probe_random()`, `guest_sleep()`, `nvnDeviceGetCurrentTimestampInNanoseconds()`, `present_pace()` (calling `audout_pump()`), and `audio.c`. Cuts frame-20 baseline noise from ~6.5 to `mean_abs_diff=3.2410`.
5. **HID shared memory (`"input delivered and read"`):** `input_frame(script_frame)` is called in `runtime/nvn/vulkan/device.c:3569`. Temporary `rt_fault_watch` (`mprotect rc=0`) confirmed 200+ guest reads with advancing `sample` (`6..1199`) and `frame` (`0..198`) at `off=0x18`.
6. **Why input has not yet changed the screen:** Frames 20, 60, 120, 240, 360, 600, 800 all remain on the auto-save / "Loading..." screen. Comparing against `docs/Ryujinx/Logs/Ryujinx_*.log` shows Unity's `AsyncReadManager` / `UnityPreload` performs **20,231 `IStorage: Read` calls** during initial loading. With `PAPERCUT_FS_PROGRESS=1`, `papercut` reached `reads=7000` (~552 MB) at 90s, and exited around ~145s after `reads=6500` in a 180s run.

## 3. Next steps
1. Capture the exit code and last 30 lines of a 150s+ Vulkan headless run (redirected to a file, NEVER an unread `subprocess.PIPE`) to see why `papercut` exited around ~145s after `reads=6500` (e.g., fault, `svcBreak`, or missing service/FS call).
2. Fix that blocker so RomFS loading completes (~20,231 reads) and reaches the title screen.
3. Re-run `rt_fault_watch` on the title screen to verify Npad reads at `0x9a00+` / `0xdc08+`, then run the A/B input test with `PAPERCUT_VIRTUAL_TIME=1`.

## 4. Resume commands
```bash
make test
./probe.py
```
