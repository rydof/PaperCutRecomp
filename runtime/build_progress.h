#pragma once

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    PC_BUILD_IDLE = 0,
    PC_BUILD_PREPARING,
    PC_BUILD_GENERATING,
    PC_BUILD_COMPILING,
    PC_BUILD_LINKING,
    PC_BUILD_DONE,
    PC_BUILD_FAILED,
    PC_BUILD_CANCELLED
} PcBuildPhase;

typedef struct {
    PcBuildPhase phase;
    unsigned done;
    unsigned total;
    float stage_fraction;
    float overall;
    char detail[192];
} PcBuildProgress;

void pc_build_progress_reset(PcBuildProgress *p);
void pc_build_progress_set(PcBuildProgress *p, PcBuildPhase phase, float fraction, const char *detail);
void pc_build_progress_set_counts(PcBuildProgress *p, PcBuildPhase phase, unsigned done, unsigned total, const char *detail);
bool pc_build_progress_parse_line(PcBuildProgress *p, const char *line);
float pc_build_progress_overall(const PcBuildProgress *p);
const char *pc_build_progress_phase_label(PcBuildPhase phase);
bool pc_build_progress_active(PcBuildPhase phase);
bool pc_build_ready(bool has_exefs, bool has_romfs, bool has_pcgame, bool build_running);
bool pc_build_unit_needs_o0(const char *c_path, size_t max_func_lines, size_t *out_max_lines);
