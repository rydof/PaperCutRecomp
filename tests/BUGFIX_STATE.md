# BUGFIX RESUME STATE

NEXT_BUG: NONE
LAST_RUN: 2026-12-20 BUG-DLC-005 fixed

## Checklist (47)
- [x] BUG-CORE-001 atomic ldxp/stxp pairs
- [x] BUG-CORE-002 clear exclusive monitor on failed stxp
- [x] BUG-CORE-003 2MiB heap size alignment
- [x] BUG-CORE-004 close handle rejects invalid/double close
- [x] BUG-CORE-005 thread svcs reject non-thread handle type
- [x] BUG-CORE-006 svc_name table alignment
- [x] BUG-CORE-007 reject bad SFCI magic
- [x] BUG-CORE-008 desc/TLS bounds
- [x] BUG-CORE-009 domain refcounts/lifecycle and safe tracing
- [x] BUG-CORE-010 LRU reuse for setjmp slots
- [x] BUG-CORE-011 storage accessor offset bounds
- [x] BUG-CORE-012 lm_logger short packet bounds
- [x] BUG-CORE-013 library applet creator service
- [x] BUG-CORE-014 set rejects unknown cmds
- [x] BUG-CORE-015 set C-buffer byte size not element count
- [x] BUG-CORE-016 nvdrv unknown commands return error
- [x] BUG-CORE-017 nvmap overflow reports error
- [x] BUG-CORE-018 vi:u/vi:s delegate to vi:m implementation
- [x] BUG-CORE-019 binder QUEUE_BUFFER returns 0
- [x] BUG-GFX-001 tegra level shift clamp
- [x] BUG-GFX-002 unknown format fallback bpb=0
- [x] BUG-GFX-003 maxwell min blob size check
- [x] BUG-GFX-004 window native handle/packaged layout getters
- [x] BUG-GFX-005 negative texture index guard
- [x] BUG-AUDIO-001 pump skips stopped output
- [x] BUG-AUDIO-002 append overflow returns error
- [x] BUG-AUDIO-003 flush releases and signals buffers
- [x] BUG-AUDIO-004 close frees outputs over 8
- [x] BUG-AUDIO-005 volume rejects NaN and clamps range
- [x] BUG-AUDIO-006 unknown audio commands return error
- [x] BUG-HID-001 disconnected players attr/battery zero
- [x] BUG-HID-002 handheld inject syncs shmem
- [x] BUG-HID-003 SL/SR map both sides and paddles
- [x] BUG-HID-004 unplug P0 restores controller type
- [x] BUG-SAVE-001 world complete uses metadata
- [x] BUG-SAVE-002 save_editor load bounds
- [x] BUG-FS-001 IDirectory read cursor and copied count
- [x] BUG-FS-002 CreateSaveData creates root and reports duplicate
- [x] BUG-FS-003 recursive dir delete/clean implemented
- [x] BUG-DLC-001 am display version from gamelib
- [x] BUG-DLC-002 expose patch and AOC storage
- [x] BUG-DLC-003 isolate save dirs by attribute
- [x] BUG-DLC-004 track HID style/hold/assignment
- [x] BUG-DLC-005 validate save schema version.bin
- [x] BUG-INT-001 parse ACI0 program id from npdm
- [x] BUG-INT-002 register time/nifm/bsd boot services
- [x] BUG-INT-003 domain root close no UAF
