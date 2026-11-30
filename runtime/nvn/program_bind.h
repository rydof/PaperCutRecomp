// Combine the guest's per-stage NVNprogram binds into the single program object the Vulkan executor compiles.
#pragma once
#include <stdint.h>

#include "nvn.h"

void nvn_program_bind_stage(NvnProgram *dst, NvnProgram *src, uint32_t stage_mask);
