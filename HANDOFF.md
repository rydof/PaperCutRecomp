# Handoff: Snipperclips Plus static recompilation — Input Acceptance & Response VERIFIED

## 1. Repository state
- Branch: `wip/sharedmem-input`
- `make test`: PASSES (rc=0)
- `./probe.py`: `TIMEOUT` (30.1s), fingerprint `07a7766f4493`, `deepest_stage=first_present`, `distinct_services=14`, `ipc_calls=20687`, `distinct_functions=3818`

## 2. Verified `/goal` Criteria (ALL 3 MET)
1. **Identical baseline frame hashes (`PAPERCUT_VIRTUAL_TIME=1`):**
   - Frame 20: two consecutive runs both produced SHA-256 `62cf403ed75969be6e99ae8d7395f0a800e7c009c6b512c035069261836516d0` (`mean_abs_diff=0.0000`).
   - Frame 60: two consecutive runs both produced SHA-256 `a6c7c1d280a8776d134ce7cb0d253aae74c200e43eb98c192ca66492403b668d` (`mean_abs_diff=0.0000`).
2. **Guest reads `nn::hid` shared-memory Npad entries (`PAPERCUT_HID_READ_WATCH=1`):**
   - `mprotect(0x702e804000, 0x40000, PROT_NONE) -> 0`
   - 36,000+ `[hid-watch-npad]` hits at `off=0x9a00` (`val=0x1f`), `off=0xa0e0` (`val=0x1..0x11` LIFO count), `off=0x31a00`, `off=0x320e0`, and `0xea00..0x2ca00` with strictly advancing `sample` (`1..3273`) and `frame` (`0..3272`).
3. **Repeatable screen change vs baseline (`tools/input_response_check.py` / frame 3380):**
   - Run 1 (baseline vs pulsed A `PAPERCUT_HID_BUTTONS=1 PAPERCUT_HID_PULSE_MS=250`): `mean_abs_diff=121.5550`, `pixels_gt_30_ratio=0.7246` (Title Screen -> Menu dialog).
   - Run 2 (baseline vs pulsed A): `mean_abs_diff=122.0822`, `pixels_gt_30_ratio=0.7277` (Title Screen -> Menu dialog).

## 3. Exact Repro Commands
```bash
make test
./probe.py
python3 tools/input_response_check.py --frame 3380 --timeout 240
```
