#include <string.h>

#include "program_bind.h"

// NVN binds one NVNprogram at a time for a stage bitmask (the guest uses separate vertex and fragment objects).
// The backend's program cache expects one NvnProgram containing every stage, so keep the merged view here.
void nvn_program_bind_stage(NvnProgram *dst, NvnProgram *src, uint32_t stage_mask) {
    for (uint32_t bit = 1, stage = 0; stage < 6; bit <<= 1, stage++) {
        if (!(stage_mask & bit)) continue;
        if (src && (src->stage_mask & bit)) {
            dst->stages[stage] = src->stages[stage];
            dst->stage_mask |= bit;
        } else {
            memset(&dst->stages[stage], 0, sizeof dst->stages[stage]);
            dst->stage_mask &= ~bit;
        }
    }
}
