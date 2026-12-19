# Stubs and placeholder responses

Every stub currently exercised by the boot path is listed here. Each entry has a TODO: replace
it with the measured guest contract before claiming the corresponding milestone complete.

| Area | Stub | Evidence | TODO |
|---|---|---|---|
| Horizon IPC | `time:u` (reported unimplemented by the probe) | `out/probe/*.json`, `distinct_unimplemented` | Implement clock/steady-clock calls from the reference trace and verify the guest consumes their outputs. |
| Horizon IPC | `nifm:u` (reported unimplemented by the probe) | `out/probe/*.json`, `distinct_unimplemented` | Implement the network-info calls actually requested during startup; do not guess return values. |
| Horizon IPC | `bsd:u` (reported unimplemented by the probe) | `out/probe/*.json`, `distinct_unimplemented` | Implement the socket calls reached by startup with measured return values. |
| Horizon IPC | `vi:u` and `vi:s` (`runtime/services/vi.c:123-135`) | `core_hle::vi_u_and_vi_s_not_silent_zero_stubs` | Return `IApplicationDisplayService` or explicit error instead of silent `0`. |
| Horizon IPC | `ILibraryAppletCreator` / `IAudioController` / `IDisplayController` / `IProcessWindingController` / `IDebugFunctions` (`runtime/services/am.c:201-206`) | `core_hle::am_library_applet_creator_not_generic_ok` | Implement sub-applet accessor/controller interfaces instead of `generic_ok` returning `0`. |
| Horizon IPC | `fsp-srv` `cmd 22` (`CreateSaveDataFileSystem`) no-op & missing `cmd 201`/`202` patch/AOC storage (`runtime/services/fs.c:478-503`) | `input_vfs::bug_fs_002_create_save_cmd22_is_noop`, `input_vfs::bug_dlc_002_fsp_lacks_patch_and_aoc_storage` | Implement save creation semantics, `FsSaveDataAttribute` routing, and patch/AOC RomFS layering. |
| Horizon IPC | `set` and `audout:u` unknown commands silently return `0` (`runtime/services/set.c:16`, `runtime/services/audio.c:604,661`) | `core_hle::set_rejects_unknown_cmd_and_byte_size_hazard`, `gfx_audio::unknown_audio_ipc_cmd_returns_zero` | Return Horizon error codes on unimplemented command IDs instead of silent `0`. |
| Generic IPC | logging stub for unimplemented services (`runtime/ipc.c:87`) | `service_stub` marks `trace_ipc(..., stub=true)` | Replace each service as the report points at it; keep returning failure/success only where the guest ignores the result. |
| HLE imports | unimplemented import slots (`runtime/dispatch.c:56`) | `trace_stub("hle", name)` | Audit remaining imports against the boot path and implement only those that affect control flow. |
| Graphics | synthetic host frame (`runtime/frame.c`, `runtime/ui_synthetic.c`) | host-owned gradient/bar, not guest output | Replace with guest/NVN output before any frame counts toward Definition of Done. |
| NVDRV | generic ioctl success replies for unhandled ioctl IDs (`runtime/services/nvdrv.c:323`) | live trace: `nvdrv` cmd 1 dominates before the fault | Implement the specific ioctl reply contracts identified from the fault/reference analysis. |

A stub returning success is not evidence of a correct implementation. Update this file when a
stub is replaced or a new one is introduced. See [`tests/BUGS_AND_GAPS.md`](tests/BUGS_AND_GAPS.md) for the full list of 47 tracked runtime bugs, stubs, and v1.1.0/Plus gaps.
