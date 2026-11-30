# Stubs and placeholder responses

Every stub currently exercised by the boot path is listed here. Each entry has a TODO: replace
it with the measured guest contract before claiming the corresponding milestone complete.

| Area | Stub | Evidence | TODO |
|---|---|---|---|
| Horizon IPC | `time:u` (reported unimplemented by the probe) | `out/probe/*.json`, `distinct_unimplemented` | Implement clock/steady-clock calls from the reference trace and verify the guest consumes their outputs. |
| Horizon IPC | `nifm:u` (reported unimplemented by the probe) | `out/probe/*.json`, `distinct_unimplemented` | Implement the network-info calls actually requested during startup; do not guess return values. |
| Horizon IPC | `bsd:u` (reported unimplemented by the probe) | `out/probe/*.json`, `distinct_unimplemented` | Implement the socket calls reached by startup with measured return values. |
| Generic IPC | logging stub for unimplemented services (`runtime/ipc.c:87`) | `service_stub` marks `trace_ipc(..., stub=true)` | Replace each service as the report points at it; keep returning failure/success only where the guest ignores the result. |
| HLE imports | unimplemented import slots (`runtime/dispatch.c:56`) | `trace_stub("hle", name)` | Audit remaining imports against the boot path and implement only those that affect control flow. |
| Graphics | synthetic host frame (`runtime/frame.c`, `runtime/ui_synthetic.c`) | host-owned gradient/bar, not guest output | Replace with guest/NVN output before any frame counts toward Definition of Done. |
| NVDRV | generic ioctl success replies for unhandled ioctl IDs (`runtime/services/nvdrv.c:323`) | live trace: `nvdrv` cmd 1 dominates before the fault | Implement the specific ioctl reply contracts identified from the fault/reference analysis. |

A stub returning success is not evidence of a correct implementation. Update this file when a
stub is replaced or a new one is introduced.
