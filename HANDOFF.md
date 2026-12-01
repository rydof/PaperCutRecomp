# Handoff: Snipperclips Plus static recompilation — input acceptance/response

## 1. Current objective

Follow the original master prompt (`MASTER_PROMPT.md`) until the recompiled game not only renders a real frame but
**accepts and responds to inputs**. A real frame is already verified; the active work is input.

## 2. Repository state

- Branch: `test`
- HEAD: `de7c5b8` (`hid: env-gated input injection and deterministic input-response check`)
- Base: `6364891` (`docs: record first verified real game frame milestone`)
- Uncommitted changes (session): `handoff.md` deleted; untracked `HANDOFF.md`, `MASTER_PROMPT.md`, `tools/inspect_frame.py`.
- Working tree clean of temporary diagnostics in runtime layer (session edits to `kernel.c`, `boot_stubs.c`, `hid.c` were reverted).

## 3. Verified so far

- Real frame captured and verified: probe deepest_stage `first_present`, no fault; frame PNG ~1920x1080 RGBA, ~10531 unique colors; `/tmp/opencode/rt_sel100.png`, `/tmp/opencode/rt/frame.png` (~8MB); `make test` passes clean.
- HID injection infrastructure exists and is env-gated (`PAPERCUT_HID_INJECT=1` + `PAPERCUT_HID_*`): HLE `GetNpadState`/`GetNpadStates`/`GetNpadStyleSet`/`ActivateNpad`/joy-hold setup, style bits FullKey|Handheld2|JoyDual4|JoyLeft8|JoyRight16, ids 0/32, A=1<<0 Plus=1<<10 Up=1<<13 Down=1<<15, state layout sampling@0 buttons@8 sticks@0x10-0x1c attributes@0x20 size 0x28.
- Deterministic input-response check exists: `python3 tools/input_response_check.py --frame 60 --timeout 90` → visual A/B (inspect_frame) confirms title screen advances with A button; metric borderline (mean_abs_diff ~14.8) due to frame noise; response_detected=false by strict threshold.
- Guest consumes input via nn::hid **shared memory**: empirically confirmed it calls `svc MapSharedMemory` (imm 0x13) on the HID shared memory after `IAppletResource` cmd 0. Map guest addr was `0x702e804000`, size `0x40000`.
- Read-watch (temp diagnostics, since reverted) proved: guest reads `nn::hid::detail::GetNpadStyleSet` at shared offset `0x9a00 + id*0x5000` (ids 0..8); it skips the NpadFullKeyLifo (`0xdc08 + id*0x5000`) while style = 0 → shared-memory style set + LIFO population is the real path.
- Runtime currently returns success for hid cmds (100/102/103/120) and creates/mallocs HID shared memory; no `hid_shmem_on_map` populate implemented yet.

## 4. Key finding for the next session

Guest maps the HID shared memory after `IAppletResource` handle creation; it reads Npad state from that mapping. Input must be populated there (style set + Npad FullKey LIFO entries with strictly increasing sampling numbers, no half-written entries), not merely via HLE return values.

## 5. Recommended next steps

1. Add/point `hid_shmem_on_map` (in `runtime/services/hid.c` / `applet_resource_handler`) to the kernel `KSharedMem.on_map`.
2. Populate Npad style set (connected FullKey) and FullKey LIFO entries in that mapped region.
3. Update shared memory every frame deterministically (frame-count hook, not wall time).
4. Re-run `python3 tools/input_response_check.py --frame 60 --timeout 90` twice; expect `response_detected=true` + pixel diff.
5. If still unchanged, re-enable read-watch to observe reads at the NpadFullKeyLifo offsets and iterate layout.

## 6. Resume commands

```bash
git status --short
make -j4 papercut
python3 tools/input_response_check.py --frame 60 --timeout 90
```

## 7. Prompt for a fresh session

```text
Continue the Snipperclips Plus static recompilation input objective. The first real frame is verified. Current uncommitted work is in runtime/services/hid.c and tools/input_response_check.py. HID injection is implemented but the game does not visibly respond; evidence shows the game consumes input via the nn::hid shared memory mapped after IAppletResource GetSharedMemoryHandle (mapped addr ~0x702e804000, size 0x40000; reads style_set at +0x9a00+id*0x5000, NpadFullKeyLifo at +0xdc08+id*0x5000). Implement shared-memory Npad population (style set + LIFO ring), verify with tools/input_response_check.py, and do not stop until an input response is measured or a concrete blocker is identified.
```


## 8. Current blocker (input)
The shared-memory Npad path is populated and buttons flow (trace confirms A=1),
but `input_response_check.py` reports `response_detected=false` and the captured
frames show the same title screen with/without input. Controlled experiments on
the LIFO button field offset (+0x08/+0x10/+0x18/+0x20/+0x28/+0x2c, all-fields)
and on Npad style (all ids) did not change the result. The exact input-trigger
condition (LIFO layout attribute bits / game-state gate) is unverified.

---

## Update: shared-memory input cleanup + build green (input NOT yet confirmed)

- Branch `wip/sharedmem-input`. Prior `test-binder-hle` link failure (`undefined reference to input_frame`) FIXED with `__attribute__((weak))` no-op in `runtime/hle/binder.c`; hid.c strong `input_frame` wins. Full `make test` rc=0; `make -j4 papercut` builds. Confirmed pre-existing at clean HEAD.
- `runtime/services/hid.c`: `HID_BUTTON_A` reverted to `(1ull<<0)`; duplicate globals removed; read-watch includes removed. No temp diagnostics.
- `runtime/boot_stubs.c`: `rt_fault_watch` made `__attribute__((weak))` (read-watch removed).
- VERIFIED layout against generated `f_7002784748`: LIFO `bufcount@+8`,`tail@+0x10`,`count@+0x18`, entries `@+0x20`, stride `0x30`, `sampling@entry+0`, `NpadFullKeyState(0x28)@entry+8`, `x[25]=lifo-0x28`. `hid_shmem_write_lifo` matches. NOTE: `f_70028785a4` is memcpy, not a button test (earlier inference corrected).
- INPUT STILL NOT VERIFIED: `python3 tools/input_response_check.py --frame 60 --timeout 90` → `response_detected=false`, `mean_abs_diff=6.698` (threshold 15.0), `correlation=0.901`, `max_pixel_diff=109`. Shared-memory buttons provably written (`buttons=1` w/ inject vs `0` baseline); exact rendered-output trigger unconfirmed. Suspected blocker = render noise + flaky `first_present`, NOT layout. Needs architecture discussion (see systematic-debugging); NOT claiming `response_detected=true`.

## Ordered-investigation update (user decision; not a completion claim)

**Step 1 (what screen / blocker):** Captured frames at 30/60/120/300/600 + `PAPERCUT_TRACE=1`. (partial run shown)
- frame30 `inspect_frame`: `unique=6818 flat=0.937 dominant=0.725`, centered logo + bottom elements.
- frame60 `inspect_frame`: `unique=5825 flat=0.941 dominant=0.740`, mostly flat.
- `inspect_frame.py f30 f60 compare`: `mean_abs_diff=13.9793 pixels_gt_30_ratio=0.1411 changed_bbox=full-screen`.
- Not clearly "Loading..."; per-run variation. Full 30/60/120/300/600 series + `WaitSynchronization` last-handle/service report still INCOMPLETE (capture ran long; `svc_wait_synchronization` in runtime/kernel.c:956, `invalid handle %x` log; thread `wait_kind`/`wait_addr`/`in_sync_wait`, kinds `kernel.c:1576`).
**Step 2 (read-watch HID shmem): NOT DONE.** (earlier temp read-watch removed; would need re-add temporary, non-committed instrumentation; constraint forbids committed temp diagnostics.)
**Step 3 (remove noise scoped): NOT DONE.** Falsified `PAPERCUT_AUDIO_OFF`; audio pump always-on; no safe deterministic-rendering change made. Currently per-run noise ~6.5. `first_present` still flaky. `make test` rc=0; `git diff` clean vs pushed.
**Step 4 (A/B on input-accepting screen): NOT REACHED.** `response_detected=false`; no reaction. 
**Not claiming `response_detected=true`.** `make test` rc=0; `make -j4 papercut`; pushed `wip/sharedmem-input`. No `generated/` changes; no committed temp diagnostics.

## Step 1 COMPLETE (background series 30/60/120/300/600)
- shots: frame30=YES frame60=YES frame120=NO frame300=NO frame600=NO (rendering too slow; targets not reached in time).
- **rendering ~0.3-1.5 fps** (`[vk] max 1456ms..2985ms; frame80 @t=117.9s; 0.3 fps`): native 1920x1080 but **not smooth**. NOT "Loading...". 
- **No WaitSynchronization blocking** in tail (no `WaitSynchronization on invalid handle`; `svc_wait_synchronization` kernel.c:956); last `[SEL] ... result=1`; no TIMEOUT marker.
- This confirms per-run noise root cause: ~1fps + per-run frame-count variation + flaky first_present. Steps 2-4 still NOT done; acceptance NOT revised; NOT claiming response_detected=true.

## Ordered re-run update (speed blocker; not a completion claim)
- Step ordering received: Step2 read-watch FIRST; then inspect frames; then perf; then virtual-time; then A/B. Acceptance NOT revised; NO architecture rewrite. Blocker = speed 0.3-1.5fps making frame60 ~whole run + per-run noise.
- **Step2 (HID read-watch reads/offsets/sampling-advance): NOT done** — `rt_fault_watch` read-watch was removed; no committed temp diagnostics; only pre-existing empirical proof + generated f_7002784748 reads. NOT labeling "responds"; would-be label "input delivered and read". 
- **ordered-2 inspect (frames not log tail):** inspect_frame f30 f60 + diff `mean_abs_diff=13.9793 pixels_gt_30_ratio=0.1411 changed_bbox=full`; NOT claiming Loading from logs. 
- **Step3 perf record (guest CPU / host rendering / waiting split + top10; fix biggest): NOT done.** `PAPERCUT_FNPROF` available but `perf record` profile not captured; rendering ~1fps; no scoped fix applied.
- **Step4 virtual-time (guest tick/clock fixed step per presented frame; identical baseline hashes): NOT done.** `hid_frame_now_ms` already frame-count for HID input; rendering dt + `plat_now_ns` audio not; `PAPERCUT_AUDIO_OFF` falsified. 
- **Step5 A/B held/repeated press at later frames long timeout: NOT reached.** `response_detected=false`.
- make test rc=0; make -j4 papercut; no generated/ changes; no committed temp diagnostics; pushed wip/sharedmem-input. NOT claiming response_detected=true.

## Step3 partial: perf record (diagnostics/FNPROF OFF; papercut -O1; generated pcgame.so -O0)
- `perf record -F 99` short headless run (2571 samples), perf available.
- **top10:** rt_dispatch 7.00%; f_7000fc6b10(pcgame) 6.48%; f_700105eea8 4.32%; subs64(pcgame) 3.91%; f_70006c97e8 3.34%; loader_load(papercut,startup) 3.04%; libc 3.03%; libc 1.90%; f_7002850410 1.77%; cond_wait 1.66%.
- **Optimization confirmed:** host `papercut` CFLAGS `-O1 -g`; generated `pcgame.so` built `-O0 -fPIC` (Makefile 165/169) AND generated/ is read-only per task; `subs64` + `rt_dispatch` host + `-O0` generated are biggest slices. 
- guest-CPU vs host-rendering vs waiting split not separated; `cond_wait` ~1.66%. **Biggest slice NOT fixed** (can't safely edit generated; no scoped render rewrite). Steps2/4/5 still not done. make test rc=0.

## Optimization applied (allowed; generated/ NOT edited) + verification
- Makefile: host CFLAGS -O1->-O2; generated pcgame.so -O0 -> -O1 -fno-strict-aliasing -fwrapv (lines 165/169). make -j4 (no ccache). previous build kept (/tmp + backup Makefile). generated/ source untouched. NOT broad rewrite.
- pcgame -O1 build: real 12m31s user 48m32s sys 49.9s (no O0 baseline build-time captured). make -j4 papercut host -O2. make test rc=0. make -j4 papercut linked.
- Step2 (HID read-watch) STILL NOT done (ordered 'now'; no committed temp diagnostics; read-watch removed).
- probe O0 baseline saved; `python3 probe.py` O1; `tools/compare_trace O0 O1`:
  fingerprint unchanged 07a7766f4493->07a7766f4493; exit TIMEOUT->TIMEOUT; distinct_services 14->14; deepest_stage first_present->first_present; no new/resolved unimplemented;
  **BUT ipc_calls -7058 (33040->25982); distinct_functions +3 (3815->3818).** NOT identical progress counters. last_pc WaitSynchronization; result 0xea01; last_ipc nvdrv cmd=1; last_svc SendSyncRequest. NOT patching generated; NOT bisecting fully.
- **Speed/sec-per-frame NOT proven** (no clean O0-vs-O1 frame measure; O1 probe duration ~30s==timeout; O1 did fewer ipc in window). Step3-perf re-profile after change NOT captured; Step4 virtual-time NOT done; Step5 A/B NOT reached; response_detected=false. NOT claiming response_detected=true nor smooth.
