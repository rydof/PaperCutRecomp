# Handoff: PaperCutRecomp — Audio, Pacing, Custom Menu & PaperCut Launcher

## 1. Repository State
- Branch: `test`
- `make papercut`: PASSES
- `make test`: PASSES (rc=0, including `test-audio-service`, `test-settings`, `test-launcher-cli`)
- `./probe.py`: `TIMEOUT` (30.057s), `deepest_stage=first_present`, `distinct_services=14`, `ipc_calls=32638`, `distinct_functions=3827`, `fault=null`, `fingerprint=16444aaa5e0c`

## 2. Completed Milestones (Ordered by Difficulty)
1. **Working Audio (`runtime/services/audio.h`, `runtime/services/audio.c`, `runtime/main.c`, `tests/test_audio_service.c`)**:
   - Implemented full `audout:u` / `IAudioOut` PCM16 playback via SDL3 (`SDL_OpenAudioDeviceStream` + `SDL_PutAudioStreamData`), paced by `SDL_GetAudioStreamQueued()`.
   - Added `audio_devices_list()`, `audio_device_get()` / `audio_device_set()` (hot-switching), `audio_volume_get()` / `audio_volume_set()`, and `audio_play_test_chime()`.
   - Preserved deterministic `audout_pump()` fallback for `PAPERCUT_VIRTUAL_TIME=1`, `PAPERCUT_NO_AUDIO=1`, and `PAPERCUT_AUDIO_NO_SDL`.
2. **Frame Drops & Pacing Fixes (`runtime/kernel.c`, `runtime/nvn/objects.c`, `runtime/compat/stubs.c`, `runtime/nvn/vulkan/textures.c`, `Makefile`)**:
   - Enabled `SAVAGEWIND_NO_PREEMPT=0` by default in `runtime/kernel.c` and added 750 µs early wakeup in `present_pace()`.
   - Fixed `vk_dlssg_max_mult()` stub from `0` to `1` so Vulkan swapchain uses 3 images instead of 2.
   - Enabled `async_shaders = true` by default and added deterministic `sha256sum`-based `TRANSLATOR_ID` / `SPIRV_ID` in `Makefile`.
   - Buffered CPU ASTC decode in cached `__thread` scratch memory before sequential `memcpy` to write-combined BAR staging memory.
3. **Custom In-Game Settings Menu (`runtime/settings.c`, `runtime/window_size.c`, `runtime/ui/ui_menu.cpp`, `runtime/ui/paper_theme.cpp`, `runtime/nvn/vulkan/imgui_glue.cpp`, `third_party/imgui/`)**:
   - Implemented `papercut.ini` persistence (`settings_load()` / `settings_save()`) and SDL3 display/monitor/resolution switching (`Windowed`, `Windowed Borderless`, `Exclusive Fullscreen`).
   - Built a Snipperclips craft-paper themed Dear ImGui overlay toggled via **F1** (or **Esc** when open, or gamepad **L+R+Start**) with Display Mode, Output Monitor, Resolution, VSync, Audio Device + Test Sound + Master Volume, Async Shaders + FPS readout.
4. **Snipperclips-Themed PaperCut Launcher (`runtime/ui/launcher.h`, `runtime/ui/launcher.cpp`, `runtime/main.c`)**:
   - Built a standalone SDL3 + Vulkan + ImGui launcher (`980x640`) with a warm cream graph-paper canvas, Snip-coral & Clip-gold cutout motifs, and 4 top notebook tabs (`Play`, `Display & Audio`, `Co-op & Controls`, `Game Files`).
   - Added `--launcher`, `--play`, and `--no-launcher` CLI flags; `--probe`, `PAPERCUT_VK_HEADLESS=1`, and `PAPERCUT_VIRTUAL_TIME=1` always skip the launcher.

## 3. Exact Launch & Verification Commands
```bash
# Launch with PaperCut Launcher:
make launcher
# or:
PAPERCUT_NVN_UI=1 build/papercut --launcher

# Launch straight into the game (skipping launcher):
PAPERCUT_NVN_UI=1 build/papercut --play

# Full test suite and deterministic probe:
make test
./probe.py
```
