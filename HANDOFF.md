# Handoff: PaperCutRecomp — Cross-Platform, Optimization, Upscaling, Key Remapping & Dynamic Controller Icons

## 1. Repository State
- Branch: `test`
- `make papercut`: PASSES (with `CPATH=/home/vlad/Programming/VibeCoded_Projects/SavageWindsRecomp/build/vk-headers/include` when system `vulkan-headers` is not installed)
- Unit/integration tests: ALL PASS (`test-layout`, `test-imports`, `test-lift`, `test-gen`, `test-runtime`, `test-boot-stubs`, `test-ui-backend`, `test-frame`, `test-rt-save-png`, `test-output-scale`, `test-settings`, `test-hid-remap`, `test-controller-icons`, `test-fs-service`, `test-fs-cmd22`, `test-fs-cmd51`, `test-hid-service`, `test-vi-service`, `test-nvdrv-service`, `test-audio-service`, `test-set-service`, `test-binder-hle`, `test-hle-binding`, `test-nvn-program-bind`, `test-tex-geometry`, `test-kernel`, `test-trace`, `test-launcher-cli`, `test-save-editor`, `test-perfmon`); `./probe.py --no-build --seconds 15` PASSES (`deepest_stage=first_present`, `fault=null`, `fingerprint=16444aaa5e0c`).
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
3. **Upscaling & Downscaling (`runtime/nvn/output_scale.c`, `fsr3.cpp`, `dlss.c`, `exec.c`, `device.c`)**:
   - Added **Render Scale** (`50%`, `75%`, `100%`, `125%`, `150%`, `200%` supersampling/downscaling), **FSR 1** (EASU + RCAS), standalone **RCAS Sharpening**, and hysteresis-based **Dynamic Resolution**.
   - Temporal upscalers (**FSR 3.1**, **DLSS**) are gated on `mvec_enabled()` and cleanly fall back to **FSR 1** when motion vectors are unavailable.
   - Added Upscaler, Quality, Render Scale, and Sharpening controls to both the Launcher (`Display & Audio`) and F1 in-game menu (`Display`), persisted in `papercut.ini`.
4. **Loading & 4K 60fps Performance Optimizations (`exec_copy.c`, `textures.c`, `controller_icons.c`, `perfmon.c`)**:
   - Eliminated Write-Combined (WC) Vulkan staging memory read-backs (`vk_transient()`), double-deswizzle, and scattered WC writes in `exec_copy.c` and `textures.c`; specialized `controller_icons.c` SDF loops (`fill_circle`/`fill_rrect` + `blend_pixel_fast()`).
   - Loading hitches on 2048x2048 atlases dropped from **535–584 ms → 68–89 ms**; steady-state **True 4K (3840x2160, `render_scale=200`)** runs at **59.8–60.0 FPS** (`gpu 3.4–5.1 ms/frame`, `cpu exec 1.3–1.8 ms/frame`) on NVIDIA Quadro T1000 Mobile.
   - `perfmon_snapshot()` now injects live ongoing stall duration (>500 ms) so the overlay accurately reflects stalls.
   - Known issue: Intel UHD 630 (`PAPERCUT_GPU=0`, Mesa ANV) still hits `FATAL: vkWaitSemaphores: -4 (device lost)` during startup.
4. **Interactive Key Remapping & Live Controller Detection (`runtime/hid_sdl.c`, `settings.c`, `launcher.cpp`, `ui_menu.cpp`)**:
   - Added `KeyAction` (`KA_A`..`KA_RSTICK_CLICK`) remapping with live key capture, conflict swapping, Reset Defaults, and `papercut.ini` persistence.
   - Added live SDL3 controller detection (`CTRL_KEYBOARD`, `CTRL_XBOX`, `CTRL_PLAYSTATION`, `CTRL_JOYCON`, `CTRL_SWITCH_PRO`) + manual override (`button_icons`) and `button_layout` (Auto/Nintendo/Xbox).
5. **Dynamic Controller Icons & Key Popups (`tools/inspect_unity_atlases.py`, `runtime/nvn/controller_atlas_map.h`, `runtime/nvn/controller_icons.c`, `runtime/nvn/vulkan/textures.c`)**:
   - Cataloged 15 Unity `resources.assets` UI atlases/icons and 169 sprite rects into `controller_atlas_map.h`.
   - Implemented BC3→RGBA8 decoder and procedural paper-craft icon renderer for Keyboard (live remapped keycaps), Xbox, PlayStation, Switch Pro, and Joy-Con (pass-through), wired into `textures.c` via `glyphs_generation()` for instant hot-swapping.
6. **Startup Vulkan Device Lost & Per-Frame Swapchain Recreation Fix (`tex_geometry.c`, `textures.c`, `exec_copy.c`, `device.c`)**:
   - Excluded block-compressed formats (BCn/ASTC) from resolution scaling in `tex_scale_group()` / `vk_make_scalable_like()` (`tex_format_is_block_compressed()`), preventing `1024x576` BC1 textures from being scaled down below 1x and faulting in `vkCmdCopyBufferToImage`, and clamped `copy_buffer_to_texture()` copy extents to target mip dimensions.
   - Tracked `sc_win_w`/`sc_win_h` in `create_swapchain()` so `frame_begin()` no longer recreates the swapchain every frame when `SDL_GetWindowSizeInPixels` differs from `caps.currentExtent` on X11 borderless fullscreen.
   - Verified with `test-tex-geometry`, 20s windowed launch (`papercut.ini` with `fullscreen=1`, `vsync=adaptive`, `upscaler=fsr3` -> `swapchain_count=2`, 0 errors), and headless scale matrix (`50%`, `75%+FSR1`, `100%+FSR3`, `200%` -> 7/7 atlases, 0 errors).
7. **CopyBufferToTexture Double-Upload Elimination & High-Contrast Keyboard Keycaps (`textures.c`, `exec_copy.c`, `controller_icons.c`)**:
   - Eliminated redundant full-texture CPU uploads in `copy_buffer_to_texture()` via `vk_tex_for_full_copy()`: loading uploads dropped 338.8→205.1 MB, `tex upload` CPU time 297→7 ms, loading p99 60.95→31.36 ms, max hitch 259.95→134.56 ms.
   - Switched keyboard keycaps in `controller_icons.c` to dark charcoal fill (`#1C1E26`) with crisp white rim + pure white letter + subtle shadow for high contrast under Unity vertex tinting and on both light/dark backgrounds.

## 3. Exact Launch & Verification Commands
```bash
make -j$(nproc) papercut
make test
PAPERCUT_NVN_UI=1 build/papercut --launcher
PAPERCUT_NVN_UI=1 build/papercut --play
```
