# Stubs

This page lists functions that Paper Cut does not implement. The parts of Snipperclips Plus v1.1.0 tested so far work without them. Bugs that were found and fixed are listed separately in [Bugs and gaps](tests/BUGS_AND_GAPS.md).

| Area | Behavior today | Source |
|---|---|---|
| Unimplemented imports | Logs `[hle] UNIMPLEMENTED <name>` for the first three calls and returns 0 | `hle_unimplemented` in `runtime/dispatch.c` |
| Services marked as stubs | Answer requests and are flagged as stubs in the IPC trace | `runtime/ipc.c`, `runtime/services/` |
| `audren:u` | Not implemented; the game plays audio through `audout:u` | – |
| NVN transform feedback | Logged once and ignored: `Begin`, `End`, `Pause`, `Resume`, `DrawTransformFeedback`, and buffer binding | `runtime/nvn/cmdbuf.c` |
| NVN separate samplers | Logged once and ignored: `BindSeparateSampler`, `BindSeparateSamplers` | `runtime/nvn/cmdbuf.c` |
| Other NVN commands | Logged once and ignored: `DrawTexture`, `MultiDrawArraysIndirectCount`, `MultiDrawElementsIndirectCount`, `SetRenderEnableConditional` | `runtime/nvn/cmdbuf.c` |

A stub that returns success does not show that the behavior is correct. Update this page whenever a stub is added or replaced.
