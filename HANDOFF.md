# Handoff: PaperCutRecomp — Cross-Platform, Optimization, Upscaling, Key Remapping & Dynamic Controller Icons

## 1. Repository State
- Branch: `test`
- `make papercut`: PASSES
- `make test`: PASSES (rc=0, including `test-output-scale`, `test-settings`, `test-hid-remap`, `test-controller-icons`, `test-audio-service`, `test-launcher-cli`, `test-fs-cmd51`, `test-save-editor`, `test-perfmon`)
- Naming audit: `grep -rniE "savage.?wind" runtime/ tests/ tools/ Makefile` returns **0 matches**.

## 2. Completed Features
1. **Cross-Platform Portability (Linux, Windows, macOS)**:
   - Added `runtime/platform/windows.c`, `runtime/platform/win_compat.h`, and `runtime/platform/macos.c`; removed legacy `runtime/linux.c` & `runtime/linux_compat.h`.
   - Made `runtime/compat/stubs.c`, `runtime/gamelib.c`, `runtime/services/hid.c`, `runtime/kernel.c`, `runtime/perfmon.c`, `runtime/ui/launcher.cpp`, and `Makefile` portable across Linux, Windows (MSYS2 UCRT64), and macOS (Homebrew + MoltenVK).
   - Added `.github/workflows/ci.yml`, updated `docs/BUILD-windows.md`, and created `docs/macos.md`.
2. **Universal Hardware Optimization**:
   - Replaced `-march=native` with portable `-march=x86-64-v2` (`NATIVE=1` opt-in).
   - Enabled `g_vk.pcache` across all graphics/compute pipeline creation sites.
   - Added exponential backoff (120→960 frames) for static texture dirty-checking on Linux/macOS, relaxed `g_dispatch_gen` fast-path, and reduced default guest thread stack to 16 MiB (`PAPERCUT_THREAD_STACK_MB`).
3. **Upscaling & Downscaling (`runtime/nvn/output_scale.c`, `fsr3.cpp`, `dlss.c`, `exec.c`)**:
   - Added **Render Scale** (`50%`, `75%`, `100%`, `125%`, `150%`, `200%` supersampling/downscaling), **FSR 1** (EASU + RCAS), **FSR 3.1** (via `third_party/FidelityFX`), and **NVIDIA DLSS** (NGX runtime).
   - Added Upscaler, Quality, Render Scale, and Sharpening controls to both the Launcher (`Display & Audio`) and F1 in-game menu (`Display`), persisted in `papercut.ini`.
4. **Interactive Key Remapping & Live Controller Detection (`runtime/hid_sdl.c`, `settings.c`, `launcher.cpp`, `ui_menu.cpp`)**:
   - Added `KeyAction` (`KA_A`..`KA_RSTICK_CLICK`) remapping with live key capture, conflict swapping, Reset Defaults, and `papercut.ini` persistence.
   - Added live SDL3 controller detection (`CTRL_KEYBOARD`, `CTRL_XBOX`, `CTRL_PLAYSTATION`, `CTRL_JOYCON`, `CTRL_SWITCH_PRO`) + manual override (`button_icons`) and `button_layout` (Auto/Nintendo/Xbox).
5. **Dynamic Controller Icons & Key Popups (`tools/inspect_unity_atlases.py`, `runtime/nvn/controller_atlas_map.h`, `runtime/nvn/controller_icons.c`, `runtime/nvn/vulkan/textures.c`)**:
   - Cataloged 15 Unity `resources.assets` UI atlases/icons and 169 sprite rects into `controller_atlas_map.h`.
   - Implemented BC3→RGBA8 decoder and procedural paper-craft icon renderer for Keyboard (live remapped keycaps), Xbox, PlayStation, Switch Pro, and Joy-Con (pass-through), wired into `textures.c` via `glyphs_generation()` for instant hot-swapping.

## 3. Exact Launch & Verification Commands
```bash
make -j$(nproc) papercut
make test
PAPERCUT_NVN_UI=1 build/papercut --launcher
PAPERCUT_NVN_UI=1 build/papercut --play
```
