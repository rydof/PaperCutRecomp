// The guest binds vertex and fragment shaders as separate NVNprogram objects. The Vulkan executor must combine
// those per-stage binds into one program with both stages before it will compile a pipeline and draw anything.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "runtime/nvn/nvn.h"

void nvn_program_bind_stage(NvnProgram *dst, NvnProgram *src, uint32_t stage_mask);

int main(void) {
    NvnProgram vs = {0}, fs = {0}, combined = {0};
    vs.stage_mask = 1;
    vs.stages[0].code_addr = 0x1111;
    vs.stages[0].control = (void *)(uintptr_t)0x2222;
    fs.stage_mask = 2;
    fs.stages[1].code_addr = 0x3333;
    fs.stages[1].control = (void *)(uintptr_t)0x4444;

    nvn_program_bind_stage(&combined, &vs, 1);
    nvn_program_bind_stage(&combined, &fs, 2);
    assert((combined.stage_mask & 1u) && (combined.stage_mask & 2u));
    assert(combined.stages[0].code_addr == 0x1111);
    assert(combined.stages[0].control == (void *)(uintptr_t)0x2222);
    assert(combined.stages[1].code_addr == 0x3333);
    assert(combined.stages[1].control == (void *)(uintptr_t)0x4444);

    nvn_program_bind_stage(&combined, NULL, 1);
    assert(!(combined.stage_mask & 1u));
    assert((combined.stage_mask & 2u) != 0);
    assert(combined.stages[1].code_addr == 0x3333);

    puts("test_nvn_program_bind: OK");
    return 0;
}
