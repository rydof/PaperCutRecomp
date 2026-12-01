# Handoff: PaperCutRecomp — Polish, Save Editor, GPU Selection, PerfMon & Modern Launcher

## 1. Repository State
- Branch: `test`
- `make papercut`: PASSES
- `make test`: PASSES (rc=0, including `test-audio-service`, `test-settings`, `test-launcher-cli`, `test-fs-cmd51`, `test-save-editor`, `test-perfmon`)
- Naming audit: `grep -rniE "savage.?wind" runtime/ tests/ tools/ Makefile` returns **0 matches** (all `SAVAGEWIND_*` env vars/macros/strings renamed to `PAPERCUT_*` / `PaperCut`).

## 2. Completed Features
1. **PaperCut Naming Cleanup**:
   - Renamed all `SAVAGEWIND_*` env vars, macros, log/config paths, `VkApplicationInfo`, and comments to `PAPERCUT_*` / `PaperCut` across `runtime/`, `tests/`, `tools/`, `Makefile`, and docs.
2. **Persistent Saves & Snipperclips Save Editor (`runtime/services/fs.c`, `runtime/save_editor.h`, `runtime/save_editor.c`, `tests/test_save_editor.c`)**:
   - Fixed `O_APPEND` + `pwrite` bug in `runtime/services/fs.c` and added persistent `save/` directory resolution (`PAPERCUT_SAVE_DIR` > `g_settings.save_dir` > `"save"`, with `PAPERCUT_EPHEMERAL_SAVE=1` / `PAPERCUT_VIRTUAL_TIME=1` / `PAPERCUT_PROBE=1` preserving ephemeral temp dirs).
   - Implemented MS-NRBF `ProgressStruct` reader/writer (`version.bin` + `save.bin`) with all 100 US English level names across Worlds 1–5, Party Mode, and Harder Challenges.
3. **Integrated / Dedicated GPU Selection (`runtime/compat/settings.h`, `runtime/compat/gpu_select.h`, `runtime/settings.c`, `runtime/nvn/vulkan/device.c`)**:
   - Added `gpu_preference` (`auto` / `dedicated` / `integrated`), `PAPERCUT_GPU` keyword/index parsing, and `papercut.ini` persistence for `gpu_preference`, `gpu`, `perf_overlay`, `game_dir`, and `save_dir`.
4. **Performance Monitor & HUD Overlay (`runtime/perfmon.c`, `runtime/compat/perfmon.h`, `runtime/ui/ui_menu.cpp`, `tests/test_perfmon.c`)**:
   - Implemented `perfmon_frame()` and `perfmon_snapshot()` with 240-frame ring buffer, FPS, 1% low, 0.1% low, frame-time sparkline, CPU %, RSS RAM MB, and GPU name.
   - Added `Performance Overlay` (`Off`, `FPS Only`, `FPS + Stats`) to both the F1 in-game menu and the launcher, plus fixed `ui_menu.cpp` `io.DeltaTime` and VSync enum mapping.
5. **Modernized PaperCut Launcher (`runtime/ui/paper_theme.h`, `runtime/ui/paper_theme.cpp`, `runtime/ui/launcher.h`, `runtime/ui/launcher.cpp`, `runtime/main.c`)**:
   - Modernized `paper_theme` with multi-weight/size `PaperFonts`, softer 1px borders, card drop shadows, auto-sized `paper_pill_tab` & `paper_button_auto` (eliminating all button/tab text truncation), and `1080x720` resizable window.
   - Added **Save Editor** tab, **GPU Preference** & **Performance Overlay** controls, and **Game Files** tab with folder pickers + live background codegen & build (`tools/gen.py` + `make pcgame`).

## 3. Exact Launch & Verification Commands
```bash
# Launch with PaperCut Launcher:
make launcher
# or:
PAPERCUT_NVN_UI=1 build/papercut --launcher

# Launch straight into the game (skipping launcher):
PAPERCUT_NVN_UI=1 build/papercut --play

# Force Integrated or Dedicated GPU via env:
PAPERCUT_GPU=integrated PAPERCUT_NVN_UI=1 build/papercut --play
PAPERCUT_GPU=dedicated  PAPERCUT_NVN_UI=1 build/papercut --play

# Full test suite and deterministic probe:
make test
./probe.py
```
