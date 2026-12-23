// The GPU overlap (exec.c renderer_wait_seq): whether the game's frame fence is waited for one frame late.
#pragma once
#include <stdbool.h>
#include <stdlib.h>

// env: PAPERCUT_GPU_OVERLAP, or NULL
static inline bool gpu_overlap_wanted(const char *env) { return env && atoi(env) != 0; }
