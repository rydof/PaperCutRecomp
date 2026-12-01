# Handoff: Snipperclips Plus static recompilation — Interactive Window Rendering

## 1. Repository state
- Branch: `test` (committed and pushed to `origin/test`; user visually confirmed interactive window, keyboard, and Xbox controller)
- `make test`: PASSES (rc=0)
- `./probe.py`: `TIMEOUT` (30.057s), `deepest_stage=first_present`, `distinct_services=14`, `ipc_calls=24739`, `distinct_functions=3830`, `fault=null`

## 2. Implemented Interactive Window & Real-Time Fixes
1. **Default GPU, VSync, Window Size, and Aspect Scaling (`runtime/compat/stubs.c`, `tests/test_output_scale.c`)**:
   - `settings_load()` / `g_settings`: `gpu = -1` (automatic discrete-first -> GPU 1 `Quadro T1000`), `vsync = VSYNC_DEFAULT` (`VSYNC_FAST` / `MAILBOX`/`IMMEDIATE`), `hdr = HDR_OFF`.
   - `winsize_effective()`: defaults to `1280x720`.
   - `output_scale()`: centered 16:9 letterboxing/pillarboxing for arbitrary window sizes.
2. **Main-Thread SDL3/Vulkan Loop (`runtime/main.c`)**:
   - When `PAPERCUT_NVN_UI=1`, `nvn_vk_ui_run()` runs directly on the OS main thread while guest main runs on its pthread.
3. **Internal Display Placement & Window Polish (`runtime/nvn/vulkan/device.c`, `Makefile`)**:
   - `pick_internal_display()` + `SDL_HINT_VIDEO_DRIVER=x11` (when `DISPLAY` is set) places the window on `eDP-1 15" (1920,0 1920x1080)`, never the external Dell monitor.
   - Window title/metadata set to `"Paper Cut"`; `F11` or `Alt+Enter` toggles fullscreen; `PAPERCUT_NO_FOCUS=1` adds `SDL_WINDOW_NOT_FOCUSABLE`.
   - `make run` builds and launches `PAPERCUT_NVN_UI=1 build/papercut`.
4. **Real-Time Stability (`runtime/kernel.c`, `runtime/services/audio.c`, `runtime/main.c`)**:
   - `SAVAGEWIND_ONE_CORE` and `SAVAGEWIND_NO_PREEMPT` default to `1` (opt-out with `=0`) to prevent multi-core Unity JobQueue livelock.
   - `AUDOUT_RELEASE_DELAY_NS` set to 10ms and `audio_pump_thread` paced to 16.67ms (60 Hz) so the prio-29 audio thread never starves prio-44 game threads.

## 3. Verified Metrics
- **Real-time hidden windowed run (20s, `SAVAGEWIND_HIDDEN=1`)**: reached frame 1057 in 18.96s (~56–60 fps) with no freeze or crash.
- **Windowed Title Screen (`out/frames/window_title.png`, frame 3250)**: `1280x720`, `unique_colors=43301`, `flat_frac=0.864`, `edge_density=0.0187`.
- **Windowed Playable Level (`out/frames/window_playable.png`, frame 4700)**: `1280x720`, `unique_colors=42774`, `flat_frac=0.874`, `edge_density=0.0060`.

## 4. Exact Launch & Verification Commands
```bash
# Interactive window (launches on internal eDP-1 display at 1280x720):
make run
# or:
PAPERCUT_NVN_UI=1 build/papercut

# Controls:
# - Left Stick: W/A/S/D | D-Pad: Arrow keys
# - A: Z / Return / Space | B: X / Backspace | X: C | Y: V
# - L/R: Q/E | ZL/ZR: 1/3 | PLUS: Esc/Tab | MINUS: M
# - Fullscreen toggle: F11 or Alt+Enter
# - Gamepad: SDL3 hotplug supported automatically
```

## 5. Next Milestone
- Profile and optimize real-time FPS / frame-time pacing (user noted it feels a bit laggy in live play).
