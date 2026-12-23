# Handoff

Working notes for the next development session. [Status](docs/STATUS.md) is the authoritative description of the project; this page only covers work in progress.

Last updated: 2026-12-23

## Current state

- Branch `fix/nvn-pool-lifetime`, based on `test`.
- Tests: 293 of 293 with `SNIPPERCLIPS_ROMFS` set, 289 passed and 4 skipped without it. `make test` passes.

## Changes on this branch

| Change | Files |
|---|---|
| The game's frame fence is reported on time (`PAPERCUT_GPU_OVERLAP` is off by default) | `runtime/nvn/vulkan/exec.c`, `runtime/nvn/vulkan/overlap.h` |
| Pausing a thread returns when that thread is asleep or entering a wait | `runtime/kernel.c` |
| A memory pool record outlives the textures made in it | `runtime/nvn/objects.c`, `runtime/nvn/nvn.h` |
| A queued texture finalize spares a texture that was initialized again | `runtime/nvn/objects.c` |
| Regression tests for all four | `tests/core_hle/test_ksync_kernel.c`, `tests/gfx_audio/test_nvn_objects_cmdbuf.c` |
| Documentation revised | All current documents |

## Open work

1. **CI.** Every push since the evening of 2026-12-22 fails on all three platforms, and the Windows host does not compile. [Status](docs/STATUS.md#known-issues) lists the errors.
2. **Rendering glitch.** With the fence fix in place, one screenshot (stage 00, NVIDIA, 200% render scale, heavy CPU load) showed a thin red line next to Clip that was gone in the next frame. It does not appear in a fully synchronous run (`PAPERCUT_ASYNC_EXEC=0 PAPERCUT_SYNC_SUBMIT=1`). Hashing vertex and index data at submit, at translation, and after the GPU finished found no overwrites: 0 of 4.6 million comparisons before translation and 0 of 5.7 million before the GPU finished, under heavy load at 200% render scale. The cause is probably not another overwrite of vertex or index data.
3. **Not yet tested by hand.** A full playthrough, window resizing, fullscreen, finishing a stage and reloading the save, and a full multiplayer match.
4. **Performance.** 4K at 60 fps was measured on 2026-12-02 with the early fence. Measure it again with the fence reported on time.

## Useful commands

```sh
make -j$(nproc) papercut
SNIPPERCLIPS_ROMFS="$PWD/extracted/romfs" ./scripts/run_tests.sh
PAPERCUT_NVN_UI=1 build/papercut --play
```

| Variable | Effect |
|---|---|
| `PAPERCUT_GPU=<index>` | Selects the Vulkan device |
| `PAPERCUT_ASYNC_EXEC=0` | Runs command lists on the submitting thread |
| `PAPERCUT_SYNC_SUBMIT=1` | Waits for the GPU after every submission |
| `PAPERCUT_VK_RACE_PROBE=1` | Reports vertex and index data that changes while the GPU can read it |
| `PAPERCUT_VK_UBO_CHECK=1` | Does the same for uniform buffers |
