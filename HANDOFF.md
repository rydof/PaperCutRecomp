# Handoff: Snipperclips Plus static recompilation — SDL3 Controls, Scripted Input & Playable Level

## 1. Repository state
- Branch: `test` (no branches merged; awaiting user visual confirmation of title-screen and playable-level frames)
- `make test`: PASSES (rc=0)
- `./probe.py`: `TIMEOUT` (30.058s), fingerprint `1fc297c8dd3c`, `deepest_stage=first_present`, `distinct_services=14`, `ipc_calls=24923`, `distinct_functions=3830`, `fault=null`

## 2. Implemented Features
1. **Real SDL3 keyboard & gamepad controls (`runtime/hid_sdl.c`, `runtime/services/hid.h`, `runtime/services/hid.c`)**:
   - Keyboard: `W/A/S/D` (Left Stick), Arrow keys (D-pad), `Z/Return/Space` (`A`), `X/Backspace` (`B`), `C` (`X`), `V` (`Y`), `Q` (`L`), `E` (`R`), `1` (`ZL`), `3` (`ZR`), `Escape/Tab` (`PLUS`), `M` (`MINUS`).
   - Gamepad: hotplug (`SDL_EVENT_GAMEPAD_ADDED`/`REMOVED`), buttons, triggers (`ZL`/`ZR`), and Y-inverted axes with deadzone, mapped into `nn::hid` shared memory (`Npad id=0` JoyDual and `id=8` Handheld, plus `id=1..7` when connected).
   - `PAPERCUT_HID_INJECT=1` env injection preserved for tests.
2. **Scripted input sequence (`PAPERCUT_HID_SCRIPT`)**:
   - Frame-based `BUTTON:START_FRAME:HOLD_FRAMES` (e.g. `A:3260:20,DOWN+LY=-32767:3430:20,...`), with `nn::hid` virtual stick-direction bit synthesis (bits 16..23) in `runtime/services/hid.c`.
   - Multi-frame capture helper `PAPERCUT_RT_SHOT_LIST` / `PAPERCUT_RT_SHOT_DIR` in `runtime/nvn/vulkan/exec.c`.

## 3. Verified Metrics & Frames (Awaiting User Visual Confirmation)
- **Title Screen baseline vs A (`out/frames/verify_base1_3380.png` vs `out/frames/verify_A1_3380.png`)**: `mean_abs_diff=45.2076`, `pixels_gt_30_ratio=0.3829` (Title Screen -> "Number of players").
- **Baseline 1 vs Baseline 2 at frame 3380 (`out/frames/verify_base1_3380.png` vs `out/frames/verify_base2_3380.png`)**: `mean_abs_diff=2.3119`, `pixels_gt_30_ratio=0.0153`.
- **A vs B on "Number of players" at frame 3480 (`out/frames/verify_A_3480.png` vs `out/frames/verify_B_3480.png`)**: `mean_abs_diff=103.1240`, `pixels_gt_30_ratio=0.5917`.
- **HID read-watch (`PAPERCUT_HID_READ_WATCH=1`, `PAPERCUT_HID_SCRIPT="A:20:30"`)**: `[hid-watch-npad] hit #400 off=0xea00 val=0x0 btns=0x1 sample=38 frame=37`.
- **Playable tutorial level (`out/frames/playable_level.png`)**: 1920x1080, 56480 unique colors, `flat_frac=0.925`, showing Snip and Clip on graph paper ("Let's learn the basics!").

## 4. Exact Repro Commands
```bash
make test
./probe.py
python3 tools/inspect_frame.py out/frames/title_baseline_3380.png out/frames/title_injected_3380.png
python3 tools/inspect_frame.py out/frames/verify_A_3480.png out/frames/verify_B_3480.png
python3 tools/inspect_frame.py out/frames/playable_level.png
```

## 5. Next Steps / Fresh-Session Prompt
1. Wait for user visual confirmation of `out/frames/title_baseline_3380.png`, `out/frames/title_injected_3380.png`, and `out/frames/playable_level.png`.
2. Once confirmed, merge branches as requested by the user and continue gameplay/rendering/audio verification.
