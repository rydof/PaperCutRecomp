# Changelog

All notable changes are recorded here. Entries describe repository changes and verified project milestones.

## Unreleased

### Added
- **Full Snipperclips 1.0.0 recompilation pipeline**: Lifts all seven Switch NSO modules (`main`, `sdk`, `subsdk0`–`subsdk4`) into a local native library (`pcgame.so` / `pcgame.dll` / `pcgame.dylib`).
- **NVN-to-Vulkan renderer**: Maxwell-to-SPIR-V shader translation, ASTC/BCn texture decoding, triple-buffered swapchain, and persistent Vulkan pipeline cache.
- **Upscaling & resolution scaling**: Render Scale (`50%`–`200%`), AMD FSR 1 (EASU + RCAS), standalone RCAS sharpening, dynamic resolution, and temporal upscalers (FSR 3.1 / DLSS when motion vectors are available, falling back to FSR 1).
- **Audio**: SDL3 `audout:u` playback with output device selection and volume control.
- **Input & dynamic prompts**: SDL3 keyboard and gamepad support, interactive key remapping with conflict swapping, automatic controller detection, and dynamic paper-craft button/keycap icon patching (Keyboard, Xbox, PlayStation, Switch Pro, Joy-Con).
- **Launcher, settings & Save Editor**: Snipperclips-themed Launcher (`--launcher`) with in-launcher codegen and Save Editor tab, F1 in-game settings menu (`papercut.ini`), persistent saves, GPU selector, and live `perfmon` HUD overlay.
- **Cross-platform support**: Windows (MSYS2 UCRT64) and macOS (Homebrew + MoltenVK) platform backends, portable `-march=x86-64-v2` builds (`NATIVE=1` opt-in), and GitHub Actions CI.

### Performance
- Lock-free per-thread direct-mapped dispatch cache.
- Preemption, async shader compilation, cached ASTC decode, and exponential backoff for static texture dirty-checking.
- Eliminated redundant `CopyBufferToTexture` pre-uploads and WC staging read-backs, achieving 4K 60fps steady-state performance and faster loading.

### Fixed
- Excluded block-compressed textures (BCn/ASTC) from resolution scaling and prevented per-frame swapchain recreation on VSync fallback / borderless fullscreen.
- Repaired save editor NRBF format, `version.bin` (4-byte) writes, `fs` `Rename`, and controller button prompt atlas patching.
