# Stubs and placeholder responses

Remaining generic/fallback stubs in the runtime are listed here. All 47 tracked runtime bugs and HLE gaps from the initial bring-up (including `vi:u`/`vi:s`, `ILibraryAppletCreator` sub-interfaces, `fsp-srv` `cmd 22`/`201`/`202`, `set`/`audout:u` unknown command handling, and synthetic host frame fallback) have been fixed and are covered by regression tests in [`tests/BUGS_AND_GAPS.md`](tests/BUGS_AND_GAPS.md).

| Area | Stub | Evidence | TODO |
|---|---|---|---|
| Generic IPC | logging stub for unimplemented services (`runtime/ipc.c:87`) | `service_stub` marks `trace_ipc(..., stub=true)` | Replace any newly encountered service if a future game update or mode reaches it; keep returning failure/success only where the guest ignores the result. |
| HLE imports | unimplemented import slots (`runtime/dispatch.c:56`) | `trace_stub("hle", name)` | Audit remaining imports against new code paths and implement only those that affect control flow. |
| NVDRV | generic ioctl replies for unhandled ioctl IDs (`runtime/services/nvdrv.c:323`) | `core_hle::nvdrv_unknown_cmd_and_ioctl_return_error` | Implement specific ioctl reply contracts if a new ioctl ID is reached. |

A stub returning success is not evidence of a correct implementation. Update this file when a
stub is replaced or a new one is introduced. See [`tests/BUGS_AND_GAPS.md`](tests/BUGS_AND_GAPS.md) for the full list of 47 tracked runtime bugs and HLE gaps.
