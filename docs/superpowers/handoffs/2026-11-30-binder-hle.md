# Binder HLE Bring-up Handoff

**Date:** 2026-11-30
**Branch:** `test`
**Repository state at handoff:** progress documentation committed and pushed; implementation work remains local and uncommitted.

## Purpose

Record the measured boot progress for the M6 BufferQueue HLE work so the next session can resume without repeating the fault analysis. No game-driven frame has been reached yet.

## Verified progress

- `make test-binder-hle` passes after adding a regression for reply-Parcel rewinding.
- Bounded boots reach `BpBinder::transact` with code 3 (`DEQUEUE_BUFFER`) and code 1 (`REQUEST_BUFFER`); host HLE replies return `NO_ERROR` for both.
- The previous `Fence::flatten` fault and zero-handle wait chain no longer appear in the latest trace.
- The next fault was traced to the reply Parcel's shared write/read cursor: the HLE wrote `hasGraphicBuffer=1` and a flattened `GraphicBuffer`, but the guest read `hasGraphicBuffer=0` because the cursor was already at the end. The null `sp<GraphicBuffer>` output was later dereferenced in `f_700244d368`.
- A `Parcel::setDataPosition(0)` fix is implemented in `runtime/hle/binder.c` and covered by `tests/test_binder_hle.c`, but has not yet been re-verified in a bounded boot.

## Not yet verified

- No NVN/Unity initialization, game-submitted draw, or genuine present.
- The offscreen PPM/PNG frame produced by `runtime/ui_synthetic.c` is host-owned evidence only, not a game frame.

## Next steps

1. Rebuild `pcgame` and `papercut`, then run a bounded offscreen boot to confirm the reply-Parcel rewind clears the `f_700244d368` fault.
2. Trace the flattened `GraphicBuffer` through guest unflatten/`Surface` paths and continue toward `BufferQueue::queueBuffer` / `GetScanBufferAddress`.
3. Remove temporary diagnostics before any code commit: `COPYHACK`, `SAVAGEWIND_ZERO_HANDLE_OK`, `[QEV]`, `[QIPC]`, `[ALLOC]`, `[BT]`, `[FIND]`, `[SEL]`, `[COPYQ]`, `[nvdbg]`, `[binder]`, `[ALLOCB]`, `[REGBUF]`, `[FN]`, `[REQ]`, and watch/trace hooks.
4. Rerun `make test` after cleanup.
