# Handoff: Snipperclips Plus static recompilation — Smooth 60 FPS Real-Time Performance

## 1. Repository state
- Branch: `test`
- `make test`: PASSES (rc=0)
- `./probe.py`: `TIMEOUT` (30.049s), `deepest_stage=first_present`, `distinct_services=14`, `ipc_calls=34515`, `distinct_functions=3827`, `fault=null`, `fingerprint=dec6c35383cc`

## 2. Implemented Real-Time Performance & Pacing Optimizations
1. **Eliminated `hid_call_real` Symbol-Table Scans (`runtime/dispatch.c`, `runtime/services/hid.c`, `tests/test_hle_binding.c`)**:
   - Gated `nn::hid::GetNpadStyleSet`, `GetNpadState*`, and `GetNpadStates*` in `hle_lookup_impl()` behind `PAPERCUT_HID_HLE` so normal runs bind directly to the guest SDK without bouncing through HLE stubs.
   - Added a 16-entry static symbol cache in `hid_call_real()` as defense-in-depth.
2. **Lock-Free Per-Thread `rt_dispatch` Cache (`runtime/dispatch.c`, `tests/test_dispatch.c`)**:
   - Added an 8192-entry TLS direct-mapped cache (`((pc >> 2) ^ (pc >> 15)) & 8191`) with atomic generation invalidation on `dispatch_init()` and `dispatch_override()`.
3. **Optimized `pcgame.so` Compiler Flags (`Makefile`)**:
   - Added `GAME_CFLAGS ?= -O2 -march=native -fPIC -fno-strict-aliasing -fwrapv` for `build/pcgame/%.o` and `build/pcgame/gamelib_entry.o`.

## 3. Verified Before / After Metrics (95s Real-Time Playable-Level Benchmark)
- **Baseline** (`build/papercut` + `pcgame.so` at `-O1`):
  - Playable level (frames 4200..4700): **31.9 fps** (avg `31.34 ms`, p50 `31.82 ms`, p95 `40.83 ms`, p99 `51.91 ms`, max `67.84 ms`)
  - CPU: `89.50s` user (`96.4%` CPU), `13` hitches (>50ms)
- **After Optimizations**:
  - Playable level (frames 4200..4700): **60.0 fps** (avg `16.68 ms`, p50 `16.67 ms`, p95 `22.81 ms`, p99 `24.93 ms`, max `31.91 ms`)
  - Playable level steady (frames 5000..5500): **60.0 fps** (avg `16.67 ms`, p50 `16.66 ms`, p95 `22.25 ms`, p99 `24.57 ms`, max `26.07 ms`)
  - CPU: `61.32s` user (`67.2%` CPU), `4` hitches (>50ms, all during loading/transitions)
- **Visible Windowed Check on `eDP-1` (25s, `PAPERCUT_NVN_UI=1 PAPERCUT_NO_FOCUS=1`)**:
  - `avg=16.73 ms` (**59.8 fps**), `p50=16.65 ms`, `p95=20.74 ms`, `p99=22.39 ms`

## 4. Exact Launch & Verification Commands
```bash
# Interactive window (launches on internal eDP-1 display at 1280x720):
make run
# or:
PAPERCUT_NVN_UI=1 build/papercut

# Full test suite and deterministic probe:
make test
./probe.py
```
