#include "build_progress.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define ASSERT(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "ASSERT failed at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

static bool nearf(float a, float b) {
    return fabsf(a - b) < 0.0005f;
}

static bool same_progress(const PcBuildProgress *a, const PcBuildProgress *b) {
    return a->phase == b->phase &&
           a->done == b->done &&
           a->total == b->total &&
           nearf(a->stage_fraction, b->stage_fraction) &&
           nearf(a->overall, b->overall) &&
           strcmp(a->detail, b->detail) == 0;
}

static int test_ready_predicate(void) {
    ASSERT(pc_build_ready(true, true, true, false));
    ASSERT(!pc_build_ready(false, true, true, false));
    ASSERT(!pc_build_ready(true, false, true, false));
    ASSERT(!pc_build_ready(true, true, false, false));
    ASSERT(!pc_build_ready(true, true, true, true));
    return 0;
}

static int test_reset(void) {
    PcBuildProgress p;
    memset(&p, 0x7f, sizeof(p));
    pc_build_progress_reset(&p);
    ASSERT(p.phase == PC_BUILD_IDLE);
    ASSERT(p.done == 0);
    ASSERT(p.total == 0);
    ASSERT(nearf(p.stage_fraction, 0.0f));
    ASSERT(nearf(pc_build_progress_overall(&p), 0.0f));
    ASSERT(p.detail[0] == '\0');
    return 0;
}

static int test_stage_mapping(void) {
    PcBuildProgress p;
    pc_build_progress_reset(&p);

    pc_build_progress_set(&p, PC_BUILD_PREPARING, 0.5f, "prep");
    ASSERT(nearf(pc_build_progress_overall(&p), 0.01f));

    pc_build_progress_set(&p, PC_BUILD_GENERATING, 0.5f, "gen");
    ASSERT(nearf(pc_build_progress_overall(&p), 0.21f));

    pc_build_progress_set(&p, PC_BUILD_COMPILING, 0.5f, "cc");
    ASSERT(nearf(pc_build_progress_overall(&p), 0.685f));

    pc_build_progress_set(&p, PC_BUILD_LINKING, 1.0f, "ld");
    ASSERT(nearf(pc_build_progress_overall(&p), 1.0f));

    pc_build_progress_set(&p, PC_BUILD_DONE, 0.25f, "done");
    ASSERT(nearf(pc_build_progress_overall(&p), 1.0f));
    ASSERT(nearf(p.stage_fraction, 1.0f));

    pc_build_progress_set(&p, PC_BUILD_COMPILING, 0.5f, "cc");
    float saved_overall = p.overall;
    float saved_stage = p.stage_fraction;
    pc_build_progress_set(&p, PC_BUILD_FAILED, 0.1f, "failed");
    ASSERT(nearf(pc_build_progress_overall(&p), saved_overall));
    ASSERT(nearf(p.stage_fraction, saved_stage));
    ASSERT(p.phase == PC_BUILD_FAILED);
    ASSERT(strcmp(p.detail, "failed") == 0);

    pc_build_progress_set(&p, PC_BUILD_CANCELLED, 0.9f, "cancelled");
    ASSERT(nearf(pc_build_progress_overall(&p), saved_overall));
    ASSERT(nearf(p.stage_fraction, saved_stage));
    ASSERT(p.phase == PC_BUILD_CANCELLED);
    return 0;
}

static int test_clamping_and_counts(void) {
    PcBuildProgress p;
    pc_build_progress_reset(&p);

    pc_build_progress_set(&p, PC_BUILD_COMPILING, -2.0f, "low");
    ASSERT(nearf(p.stage_fraction, 0.0f));
    ASSERT(nearf(pc_build_progress_overall(&p), 0.40f));

    pc_build_progress_set(&p, PC_BUILD_COMPILING, 3.0f, "high");
    ASSERT(nearf(p.stage_fraction, 1.0f));
    ASSERT(nearf(pc_build_progress_overall(&p), 0.97f));

    pc_build_progress_set_counts(&p, PC_BUILD_COMPILING, 5, 10, "five");
    ASSERT(p.done == 5 && p.total == 10);
    ASSERT(nearf(p.stage_fraction, 0.5f));
    ASSERT(nearf(pc_build_progress_overall(&p), 0.685f));

    pc_build_progress_set_counts(&p, PC_BUILD_COMPILING, 20, 10, "over");
    ASSERT(p.done == 20 && p.total == 10);
    ASSERT(nearf(p.stage_fraction, 1.0f));

    pc_build_progress_set_counts(&p, PC_BUILD_COMPILING, 5, 0, "zero total");
    ASSERT(p.done == 5 && p.total == 0);
    ASSERT(nearf(p.stage_fraction, 0.0f));
    ASSERT(nearf(pc_build_progress_overall(&p), 0.40f));

    pc_build_progress_set_counts(&p, PC_BUILD_GENERATING, 0, 0, "empty");
    ASSERT(nearf(p.stage_fraction, 0.0f));
    ASSERT(nearf(pc_build_progress_overall(&p), 0.02f));
    return 0;
}

static int test_parser_accepts_protocol(void) {
    PcBuildProgress p;
    pc_build_progress_reset(&p);

    ASSERT(pc_build_progress_parse_line(
        &p, "@@PAPERCUT-PROGRESS generate 123 456 main: 123/456 functions"));
    ASSERT(p.phase == PC_BUILD_GENERATING);
    ASSERT(p.done == 123 && p.total == 456);
    ASSERT(strcmp(p.detail, "main: 123/456 functions") == 0);
    ASSERT(pc_build_progress_overall(&p) > 0.02f);
    ASSERT(pc_build_progress_overall(&p) < 0.40f);

    ASSERT(pc_build_progress_parse_line(&p, "@@PAPERCUT-PROGRESS compile 7 10 unit.c\r\n"));
    ASSERT(p.phase == PC_BUILD_COMPILING);
    ASSERT(p.done == 7 && p.total == 10);
    ASSERT(strcmp(p.detail, "unit.c") == 0);

    ASSERT(pc_build_progress_parse_line(&p, "@@PAPERCUT-PROGRESS link 1 1 linking"));
    ASSERT(p.phase == PC_BUILD_LINKING);
    ASSERT(nearf(pc_build_progress_overall(&p), 1.0f));

    ASSERT(pc_build_progress_parse_line(&p, "@@PAPERCUT-PROGRESS done 1 1 "));
    ASSERT(p.phase == PC_BUILD_DONE);
    ASSERT(nearf(pc_build_progress_overall(&p), 1.0f));
    return 0;
}

static int test_parser_rejects_bad_lines_without_mutation(void) {
    PcBuildProgress p;
    pc_build_progress_reset(&p);
    ASSERT(pc_build_progress_parse_line(&p, "@@PAPERCUT-PROGRESS generate 4 10 working"));
    PcBuildProgress before = p;

    ASSERT(!pc_build_progress_parse_line(&p, "plain build log line"));
    ASSERT(same_progress(&p, &before));

    ASSERT(!pc_build_progress_parse_line(&p, "@@PAPERCUT-PROGRESS bogus 4 10 nope"));
    ASSERT(same_progress(&p, &before));

    ASSERT(!pc_build_progress_parse_line(&p, "@@PAPERCUT-PROGRESS generate abc 10 nope"));
    ASSERT(same_progress(&p, &before));

    ASSERT(!pc_build_progress_parse_line(&p, "@@PAPERCUT-PROGRESS generate 4 xyz nope"));
    ASSERT(same_progress(&p, &before));

    ASSERT(!pc_build_progress_parse_line(&p, "@@PAPERCUT-PROGRESS generate -4 10 nope"));
    ASSERT(same_progress(&p, &before));

    ASSERT(!pc_build_progress_parse_line(&p, "@@PAPERCUT-PROGRESS generate 4"));
    ASSERT(same_progress(&p, &before));

    ASSERT(!pc_build_progress_parse_line(&p, "@@PAPERCUT-PROGRESS"));
    ASSERT(same_progress(&p, &before));
    return 0;
}

static int test_parser_truncates_long_detail(void) {
    PcBuildProgress p;
    pc_build_progress_reset(&p);
    char line[512];
    char detail[301];
    memset(detail, 'x', sizeof(detail) - 1);
    detail[sizeof(detail) - 1] = '\0';
    snprintf(line, sizeof(line), "@@PAPERCUT-PROGRESS generate 1 2 %s", detail);

    ASSERT(pc_build_progress_parse_line(&p, line));
    ASSERT(strlen(p.detail) == sizeof(p.detail) - 1);
    ASSERT(p.detail[sizeof(p.detail) - 1] == '\0');
    ASSERT(p.detail[0] == 'x');
    return 0;
}

static int test_active_phases(void) {
    ASSERT(!pc_build_progress_active(PC_BUILD_IDLE));
    ASSERT(pc_build_progress_active(PC_BUILD_PREPARING));
    ASSERT(pc_build_progress_active(PC_BUILD_GENERATING));
    ASSERT(pc_build_progress_active(PC_BUILD_COMPILING));
    ASSERT(pc_build_progress_active(PC_BUILD_LINKING));
    ASSERT(!pc_build_progress_active(PC_BUILD_DONE));
    ASSERT(!pc_build_progress_active(PC_BUILD_FAILED));
    ASSERT(!pc_build_progress_active(PC_BUILD_CANCELLED));
    return 0;
}

static int test_unit_needs_o0(void) {
    const char *small_path = "/tmp/papercut_test_small_unit.c";
    const char *big_path = "/tmp/papercut_test_big_unit.c";
    FILE *f = fopen(small_path, "wb");
    ASSERT(f != NULL);
    fprintf(f, "void f_1000(Cpu *c) {\n");
    for (int i = 0; i < 50; i++) fprintf(f, "    c->x[0] = %d;\n", i);
    fprintf(f, "}\n");
    fclose(f);

    size_t peak = 0;
    ASSERT(!pc_build_unit_needs_o0(small_path, 4000, &peak));
    ASSERT(peak == 52);

    f = fopen(big_path, "wb");
    ASSERT(f != NULL);
    fprintf(f, "void f_2000(Cpu *c) {\n");
    for (int i = 0; i < 4005; i++) fprintf(f, "    c->x[0] = %d;\n", i);
    fprintf(f, "}\n");
    fclose(f);

    ASSERT(pc_build_unit_needs_o0(big_path, 4000, &peak));
    ASSERT(peak == 4007);

    remove(small_path);
    remove(big_path);
    return 0;
}

int main(void) {
    if (test_ready_predicate()) return 1;
    if (test_reset()) return 1;
    if (test_stage_mapping()) return 1;
    if (test_clamping_and_counts()) return 1;
    if (test_parser_accepts_protocol()) return 1;
    if (test_parser_rejects_bad_lines_without_mutation()) return 1;
    if (test_parser_truncates_long_detail()) return 1;
    if (test_active_phases()) return 1;
    if (test_unit_needs_o0()) return 1;
    return 0;
}
