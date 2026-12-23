# Handoff: Snipperclips Plus static recompilation — first real in-game frame

> Archived working note from 2026-11-30, kept unchanged for reference. For the current state, see [Status](../../STATUS.md).

## 1. Master prompt from the user

Preserved verbatim from the session checkpoint:

> **ROLE: You are the orchestrator for the Snipperclips Plus static recompilation. Your goal is a REAL GAME FRAME rendered by our recompiled build on PC. Keep working, delegating to sub-agents as needed, until that is verified. Do not stop to ask for confirmation between steps. Only stop for the conditions in 'WHEN TO STOP'.**

Follow-ups from the user:

> **follow my initial master prompt until you have the first confirmed in game frame**

> **retry + continue**

Important gap: the checkpoint preserved the master prompt through the line referencing **“WHEN TO STOP”**, but the actual `WHEN TO STOP` conditions were not preserved in the checkpoint. A fresh session should treat that as a known missing piece.

Current harness-level objective was also active:

> **follow the master prompts until you have the first confirmed in game frame**

The latest direct user instruction, however, was to stop and write this handoff.

---

## 2. Core requirements / constraints

- Keep working until a **real in-game frame** rendered by the recompiled guest is captured and verified.
- Each iteration:
  1. Run `./probe.py`.
  2. Read only its JSON report.
  3. Fix the first reported problem.
  4. Rebuild.
  5. Rerun probe.
  6. Run `tools/compare_trace`.
  7. Append a `WORKLOG.md` entry of at most 5 lines.
  8. Commit only if progress increased.
- Use `./probe.py`, **not** `probe.sh`.
- Diagnostics must be env-gated.
- Real fixes must be committed separately from diagnostics.
- Never fake or hardcode a frame:
  - synthetic `runtime/frame.c`
  - synthetic `runtime/ui_synthetic.c`
  - clear-color buffers
  - queued non-rendered buffers  
  do **not** count as a real game frame.
- Image rule:
  - Never attach/pass image files as multimodal inputs.
  - Verify PNG/framebuffer dumps with Python `PIL`/`numpy` metrics only.
  - Ask the user only for subjective visual sanity, if ever needed.
- Do not modify without approval:
  - `tools/probe.py`
  - `probe.py`
  - `tools/compare_trace.py`
  - `runtime/trace.c/h`
  - probe schema

---

## 3. Key decisions already made

- `first_present` should be raised only by guest `IGraphicBufferProducer::QUEUE_BUFFER` code 7 with nonuniform sampled pixels.
- The synthetic milestone gate was removed.
- Queued GraphicBuffer capture is real guest memory but **not** game-rendered because GPU command buffers are not executed; it does not count.
- Chosen technical path:
  - Port SavageWindsRecomp NVN→Vulkan backend.
  - Render guest NVN textures offscreen under:
    - `PAPERCUT_NVN_UI=1`
    - `PAPERCUT_VK_HEADLESS=1`
- Default-path NVN HLE gate:
  - `nvnBootstrapLoader` / `nvnDeviceGetProcAddress` resolve to host impls only when `ui_backend_use_vulkan()` is true.
- Headless capture path:
  - surfaceless offscreen `sc_images/sc_views`
  - present shader
  - `renderer_save_texture_tex()`
  - `rt_save_png()`
  - `real_frame_write_png()`
- Guest binds vertex and fragment shaders as separate `NVNprogram` objects; backend must merge per-stage binds before compiling/drawing.

---

## 4. Current goal state

Not achieved yet.

The recompiled guest has been observed really executing Vulkan draws:

- Observed in `/tmp/opencode/copy_trace3.log`:
  - `frame 32 ... (255 draws, 0 skipped, 63 passes, ...)`

But no nonuniform real game frame has been captured and verified yet.

Current frame capture facts:

- Guest presents three 1920×1080 textures in rotation:
  - `slot=0/3 tex id=1`
  - `slot=1/3 tex id=2`
  - `slot=2/3 tex id=3`
- Logs:
  - `/tmp/opencode/present_trace.log`
  - `/tmp/opencode/present_locked.log`
- However, backend objects for later presents are stale 1×1 images:
  - `present_locked tex=... tex=1920x1080 backend=1x1`
- First present is captured at 1920×1080, but PNG is uniformly black:
  - `/tmp/opencode/nvn_first_fixed.png`
  - PIL/numpy result:
    - size `(1920, 1080)`
    - unique colors `1`
    - all pixels `(0, 0, 0, 255)`
- This black first present does **not** count.

---

## 5. Commits and branch state

Known committed baseline commits:

- `d04c033`
- `6a1384b`
- `b1b5d6a`
- `45f6b9d`
- `143c728`
- `ee18c66`

At the checkpoint, committed HEAD was still `ee18c66`; all later port/headless/fs/program-bind work remained uncommitted.

Last observed `git status --short`:

```text
 M Makefile
 M runtime/boot_stubs.c
 M runtime/dispatch.c
 M runtime/main.c
 M runtime/rt.h
 M runtime/services/fs.c
?? runtime/compat/
?? runtime/nvn/
?? runtime/ui_backend.c
?? tests/test_fs_cmd22.c
?? tests/test_fs_cmd51.c
?? tests/test_hle_binding.c
?? tests/test_nvn_program_bind.c
?? tests/test_rt_save_png.c
?? tests/test_tex_geometry.c
?? tests/test_ui_backend.c
```

Do not lose the untracked `runtime/nvn/` tree; it contains the Vulkan backend work.

No commit was made after `ee18c66` before this handoff.

---

## 6. Completed work

### Baseline
- Baseline reaches `first_present`.
- `ipc_calls=16494`.
- Writes `out/frames/frame_1.png`.

### Default-path NVN HLE gate
- Completed with `tests/test_hle_binding.c`.
- `make test` passed at that point.

### Headless boot fixes
- NVN device integers fixed:
  - `[0]=0x35`
  - `[1]=15`
- Null `NVNprogram` unbind no longer dereferences `x1`.
- `rt_crash_note` is a real function-pointer variable.

### One-shot capture gating
- Added:
  - `PAPERCUT_NVN_SHOT_AT=<frame>`
  - `PAPERCUT_NVN_SHOT_MIN=<WxH>`
- Prevents the first real 1920×1080 present from being overwritten by later 1×1 placeholders.

### Filesystem cmd 22
- Root-caused as `CreateSaveDataFileSystem`.
- Fixed in `runtime/services/fs.c` with success `Result`.
- Added `tests/test_fs_cmd22.c`.
- `make test` passed after that fix.

### Real draws root cause
- Root cause of zero draws:
  - guest binds vertex and fragment programs separately
  - backend required one `NvnProgram` containing both stages
- Added:
  - `nvn_program_bind_stage()`
  - `tests/test_nvn_program_bind.c`
- `make test-nvn-program-bind` observed RED then GREEN.
- `make -j4 pcgame papercut` succeeded after the program-combining change.
- After that, headless execution reached real texture-copy work and then real draws.

### Copy fault investigation
- Original copy fault:
  - `copy_buffer_to_texture` SIGSEGV at `runtime/nvn/vulkan/exec_copy.c:90`
  - GDB:
    - `/tmp/opencode/gdb_copy.log`
    - `/tmp/opencode/gdb_copy2.log`
- Diagnostics showed:
  - `[copy] buffer 72dcc84000 -> #132 300x300x1 target 1 f0x44 level 0 ...`
- No bad stride log was ever triggered:
  - temporary direct log added in `exec_copy.c`
  - no `bad stride` appeared
- After program merging and subsequent changes, execution advanced past the copy issue to filesystem cmd 51.

### Texture geometry helper
- Added TDD regression:
  - `tests/test_tex_geometry.c`
  - `runtime/nvn/vulkan/tex_geometry.h`
  - `runtime/nvn/vulkan/tex_geometry.c`
  - Makefile target `test-tex-geometry`
- Test observed RED with stub implementation.
- Implemented helper:
  - records `src_width/src_height/src_depth/src_levels/src_samples/src_target/src_format`
  - detects when guest texture geometry changed.
- `make test-tex-geometry` passed.
- Runtime recreation branch based on this helper was attempted, but it crashed in `libvulkan_intel.so` because the image was likely still in flight.
- That runtime recreate branch was removed.
- Helper/test currently remain but are otherwise unused in production.

---

## 7. Active / unfinished work at handoff

### Background build completed
The previously backgrounded build shell completed successfully:

```text
shell id: sh_22c723a04001d0JiM7fGik2BTb
build=0
```

It ran:

```bash
make -j4 pcgame papercut >/tmp/opencode/build_rtshot2.log 2>&1
```

Build output ended with normal linking of `build/papercut`; one warning was generated, no errors.

### Service subagent cancelled
The subagent assigned to save filesystem cmd 51 was cancelled:

```text
sessionID: ses_dd398742effePUJSkvojkaSNEt
state: cancelled
description: Implement fsp cmd51 save filesystem
```

However, partial work may exist in the working tree:

- `runtime/services/fs.c` modified by roughly 373 lines.
- `tests/test_fs_cmd51.c` untracked.

A fresh session must validate this partial work before editing it further; do not assume it is complete or correct.

### Current crash after RT capture hook
After the successful build, this render-target capture attempt was run:

```bash
rm -f /tmp/opencode/rt20.png
setarch -R env \
  PAPERCUT_NVN_UI=1 \
  PAPERCUT_VK_HEADLESS=1 \
  SAVAGEWIND_VK_NO_GMEM=1 \
  PAPERCUT_RT_SHOT=/tmp/opencode/rt20.png \
  PAPERCUT_RT_SHOT_AT=20 \
  SDL_VIDEODRIVER=dummy \
  SAVAGEWIND_ONE_CORE=1 \
  SAVAGEWIND_NO_PREEMPT=1 \
  SAVAGEWIND_FRAME_LIMIT=1 \
  timeout 90s ./build/papercut extracted >/tmp/opencode/rt20.log 2>&1
```

Result:

```text
rc=134
```

No render-target capture log appeared. No draw-stat line appeared. Fault:

```text
[fault] fault=signal 11 addr=0 host_pc=7fffa6e9fb9a host_lr=7ffff63fd0c0 (no guest thread)
[fault] fault=signal 6 addr=3e80000d814 host_pc=7ffff729a11c host_lr=7ffff63fc780 (no guest thread)
```

GDB repro:

```bash
setarch -R env PAPERCUT_NVN_UI=1 PAPERCUT_VK_HEADLESS=1 SAVAGEWIND_VK_NO_GMEM=1 SDL_VIDEODRIVER=dummy SAVAGEWIND_ONE_CORE=1 SAVAGEWIND_NO_PREEMPT=1 SAVAGEWIND_FRAME_LIMIT=1 gdb -q -batch -ex run -ex 'bt 15' -ex 'info threads' --args ./build/papercut extracted >/tmp/opencode/gdb_current.log 2>&1
```

Backtrace:

```text
Thread 15 "papercut" received signal SIGSEGV, Segmentation fault.
0x00007fffa6e9fb9a in ?? () from /usr/lib/libvulkan_intel.so
#0  0x00007fffa6e9fb9a in ?? () from /usr/lib/libvulkan_intel.so
#1  0x00007fffa6e9ff4e in ?? () from /usr/lib/libvulkan_intel.so
#2  0x00007fffa66265fb in ?? () from /usr/lib/libvulkan_intel.so
#3  0x00007fffa6627ca2 in ?? () from /usr/lib/libvulkan_intel.so
#4  0x00007fffa6acd98f in ?? () from /usr/lib/libvulkan_intel.so
#5  0x00007fffa6acb745 in ?? () from /usr/lib/libvulkan_intel.so
#6  0x00005555555fbfaa in run (arg=<optimized out>) at runtime/nvn/vulkan/record.c:224
#7  0x00007ffff7298042 in ?? () from /usr/lib/libc.so.6
```

Another thread was active in VMA allocation:

```text
Thread 31 ... VmaAllocator_T::AllocateMemory ... runtime/compat/vma/vk_mem_alloc.h:14127
```

This crash appeared before any RT capture log or draw stats. It may be related to concurrency/GPU recorder/image allocation state, but that is not yet proven. Earlier, before the texture geometry helper/present logging/RT hook and partial fs changes, the same headless configuration reached 255 draws and survived to the cmd 51 abort. Fresh session should bisect or disable recent diagnostics to isolate the regression rather than guess.

### Current code change not yet verified: render-target capture
A new env-gated diagnostic capture hook was added to `runtime/nvn/vulkan/exec.c`.

Purpose:

- The headless present path captures the boot image or stale 1×1 images.
- Real 1920×1080 game rendering is happening into NVN render targets.
- Hook captures a real color render target after draws.

Env vars:

```bash
PAPERCUT_RT_SHOT=/tmp/opencode/rt.png
PAPERCUT_RT_SHOT_AT=20
```

Location:
- after `renderer_submit()` / `gpu_unlock()` in `backend_execute()`
- outside the GPU lock because `renderer_save_texture_tex()` flushes/waits for readback.

Initial compile failed because `NvnTexture::backend` is `void *` and `NvnTexture` has no `aspect` field. It was edited to use:

```c
TexBackend *bestb = NULL;
for (int i = 0; i < st.rt.ncolor && i < 8; i++) {
    NvnTexture *t = st.rt.color[i];
    if (!t || !t->backend) continue;
    TexBackend *b = (TexBackend *)t->backend;
    if (!b->image || (b->aspect & ~VK_IMAGE_ASPECT_COLOR_BIT)) continue;
    if (t->width < 1920 || t->height < 1080) continue;
    if (!best || (uint64_t)t->width * t->height > (uint64_t)best->width * best->height) best = t, bestb = b;
}
if (best) {
    LOG(...);
    renderer_save_texture_tex(bestb, shot);
    done = true;
}
```

Build after this compile fix succeeded. Runtime capture has not succeeded.

---

## 8. Current blocker

Service blocker from earlier run:

```text
[fs] fsp-srv cmd 51 (unsupported)
FATAL: svcBreak(reason=0, info=0, size=0) at 7002660880
```

Observed in `/tmp/opencode/copy_trace3.log`:

- line 528: `frame 32 ... (255 draws, 0 skipped, ...)`
- line 564: `[fs] fsp-srv cmd 51 (unsupported)`
- line 565: `FATAL ...`

Cmd 51 is believed to be `OpenSaveDataFileSystem`; the assigned subagent was cancelled and partial work may remain.

Current newer blocker:
- Headless run with `PAPERCUT_RT_SHOT` aborts before capture with SIGSEGV in `libvulkan_intel.so` from recorder thread.
- Need isolate whether this is caused by:
  - partial fs changes,
  - present logging,
  - texture geometry helper/create_image recording,
  - RT hook,
  - or unrelated driver/concurrency instability.

Frame blocker:
- Need a nonuniform real game frame.
- Presented texture captures are black or stale 1×1.
- Need to validate a safe capture path from actual guest render targets.

Texture geometry blocker:
- Reinitializing/recreating a stale backend image triggered a driver crash:
  - `/tmp/opencode/gdb_texgeom.log`
  - `libvulkan_intel.so` SIGSEGV
- Do not re-enable that path without safe GPU sync/deferred destruction.

---

## 9. Commands and logs

### Rebuild

```bash
make -j4 pcgame papercut
```

### Headless repro

```bash
setarch -R env \
  PAPERCUT_NVN_UI=1 \
  PAPERCUT_VK_HEADLESS=1 \
  SAVAGEWIND_VK_NO_GMEM=1 \
  SDL_VIDEODRIVER=dummy \
  SAVAGEWIND_ONE_CORE=1 \
  SAVAGEWIND_NO_PREEMPT=1 \
  SAVAGEWIND_FRAME_LIMIT=1 \
  timeout 90s ./build/papercut extracted > /tmp/opencode/repro.log 2>&1
```

### Render-target capture attempt

```bash
setarch -R env \
  PAPERCUT_NVN_UI=1 \
  PAPERCUT_VK_HEADLESS=1 \
  SAVAGEWIND_VK_NO_GMEM=1 \
  PAPERCUT_RT_SHOT=/tmp/opencode/rt.png \
  PAPERCUT_RT_SHOT_AT=20 \
  SDL_VIDEODRIVER=dummy \
  SAVAGEWIND_ONE_CORE=1 \
  SAVAGEWIND_NO_PREEMPT=1 \
  SAVAGEWIND_FRAME_LIMIT=1 \
  timeout 90s ./build/papercut extracted > /tmp/opencode/rt_capture.log 2>&1
```

Then verify with Python only:

```python
from PIL import Image
import numpy as np
im = Image.open("/tmp/opencode/rt.png").convert("RGBA")
a = np.asarray(im)
flat = a.reshape(-1, 4)
u, c = np.unique(flat, axis=0, return_counts=True)
print(im.size, len(u))
for i, n in enumerate("RGBA"):
    print(n, flat[:, i].min(), flat[:, i].max(), flat[:, i].mean(), flat[:, i].std())
```

Do not visually inspect images by attaching them to the model.

### Tests

```bash
make test
make test-tex-geometry
make test-nvn-program-bind
```

### Probe / compare

```bash
./probe.py --ring 4000 --seconds 60 --out-dir /tmp/opencode/probe_next.json
python3 tools/compare_trace.py
```

Use JSON report only from `probe.py`.

### Useful logs

```text
/tmp/opencode/copy_trace3.log
/tmp/opencode/gdb_copy.log
/tmp/opencode/gdb_copy2.log
/tmp/opencode/gdb_stride.log
/tmp/opencode/gdb_watch.log
/tmp/opencode/gdb_texgeom.log
/tmp/opencode/gdb_current.log
/tmp/opencode/present_trace.log
/tmp/opencode/present_locked.log
/tmp/opencode/nvn_full_capture.log
/tmp/opencode/nvn_later_capture.log
/tmp/opencode/rt20.log
/tmp/opencode/build_rtshot2.log
```

---

## 10. Next moves for a fresh session

1. **Read this file first**, then inspect working-tree state.
2. **Validate partial fs cmd51 work**
   - Check `runtime/services/fs.c` and `tests/test_fs_cmd51.c`.
   - The subagent was cancelled; do not trust partial code blindly.
   - Add/fix focused failing test before production fix if test is incomplete.
3. **Isolate current SIGSEGV**
   - The current build aborts before RT capture, likely in Vulkan recorder/driver.
   - Compare against `/tmp/opencode/copy_trace3.log`, where execution reached 255 draws.
   - Consider temporarily disabling recent diagnostics/RT hook/present logging in a controlled way to bisect the regression.
   - Do not re-enable texture geometry recreation without safe GPU sync/deferred destruction.
4. **Verify current build after any change**
   - Run `make -j4 pcgame papercut`.
5. **Try render-target capture again**
   - Run with `PAPERCUT_RT_SHOT` and `PAPERCUT_RT_SHOT_AT`.
   - Try several `AT` values if needed, e.g. 5, 10, 20, 30.
   - Verify PNG with PIL/numpy only.
   - A real frame should have many unique colors and nonuniform channels, not a flat clear color.
6. **Finish cmd51 work**
   - Ensure `fsp-srv cmd 51 (unsupported)` and the following `svcBreak` are gone.
   - Continue fixing next unsupported service command if boot still aborts.
7. **Only after a verified real frame**
   - Run full `make test`.
   - Run `./probe.py`.
   - Run `tools/compare_trace.py`.
   - Append ≤5-line `WORKLOG.md` entry.
   - Commit only if progress increased.

---

## 11. Critical warnings

- Do **not** call a black 1920×1080 PNG a game frame.
- Do **not** call a queued GraphicBuffer a game frame.
- Do **not** use multimodal image inspection.
- Do **not** commit diagnostics mixed with real fixes.
- Do **not** overwrite or delete untracked `runtime/nvn/`.
- Do **not** modify probe tooling or trace schema without approval.
- The active goal remains: first confirmed real in-game frame rendered by the recompiled guest.
