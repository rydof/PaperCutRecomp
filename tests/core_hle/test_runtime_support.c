#if !defined(_POSIX_C_SOURCE) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define MKDIR(p) _mkdir(p)
#else
#include <sys/stat.h>
#include <unistd.h>
#define MKDIR(p) mkdir((p), 0700)
#endif

#include "runtime/build_progress.h"
#include "runtime/cpu.h"
#include "runtime/gamelib.h"
#include "runtime/kernel.h"
#include "runtime/prof.h"
#include "runtime/rt.h"
#include "tests/harness/pc_test.h"

/* Declarations for runtime functions under test */
extern const char *rt_host_fn_name(uint64_t pc, uint64_t *offset);
extern void watch_retarget(uint64_t lo, uint64_t hi);
extern void vi_vsync_handle(uint32_t h);
extern void prof_svc(int nr, Cpu *c);

/* Minimal stubs for standalone linking of boot_stubs.c + prof_stub.c + gamelib.c */
Cpu *kernel_current_cpu(void) { return NULL; }
bool trace_fault_recorded(void) { return true; }
void trace_guest_fault(Cpu *c, const char *kind, uint64_t addr) {
    (void)c;
    (void)kind;
    (void)addr;
}
void trace_dump_to_path(void) {}
void plat_crash_handler_install(void) {}

static bool near_f(float a, float b) {
    return fabsf(a - b) < 1e-4f;
}

PC_TEST(core_hle, gamelib_abi_stamp_and_defaults) {
    PC_ASSERT(gamelib_tables() == NULL, "gamelib_tables() is NULL by default");

    char dir[] = "/tmp/pc_test_gamelib_XXXXXX";
#ifdef _WIN32
    PC_ASSERT(_mktemp(dir) != NULL, "mktemp dir");
    PC_ASSERT(MKDIR(dir) == 0, "mkdir");
#else
    PC_ASSERT(mkdtemp(dir) != NULL, "mkdtemp");
#endif

    char lib_path[512];
    char abi_path[512];
    snprintf(lib_path, sizeof lib_path, "%s/libpcgame.so", dir);
    snprintf(abi_path, sizeof abi_path, "%s/pcgame.abi", dir);

    FILE *f = fopen(lib_path, "wb");
    PC_ASSERT(f != NULL, "create dummy lib");
    fprintf(f, "dummy\n");
    fclose(f);

    // Missing pcgame.abi -> false
    PC_ASSERT(gamelib_present(lib_path), "dummy lib present");
    PC_ASSERT(!gamelib_abi_current(lib_path), "missing pcgame.abi returns false");

    // Matching PCGAME_ABI -> true
    f = fopen(abi_path, "wb");
    PC_ASSERT(f != NULL, "create pcgame.abi");
    fprintf(f, "%u\n", (unsigned)PCGAME_ABI);
    fclose(f);
    PC_ASSERT(gamelib_abi_current(lib_path), "matching PCGAME_ABI returns true");

    // Mismatched ABI -> false
    f = fopen(abi_path, "wb");
    PC_ASSERT(f != NULL, "overwrite pcgame.abi");
    fprintf(f, "%u\n", (unsigned)PCGAME_ABI + 1u);
    fclose(f);
    PC_ASSERT(!gamelib_abi_current(lib_path), "mismatched PCGAME_ABI returns false");

    remove(abi_path);
    remove(lib_path);
    rmdir(dir);
}

PC_TEST(core_hle, boot_stubs_and_prof_stub) {
    uint64_t off = 123;
    PC_ASSERT(rt_host_fn_name(0x1000, &off) == NULL, "rt_host_fn_name returns NULL");
    PC_ASSERT(!rt_fault_watch(0x1000, 0x2000), "rt_fault_watch returns false");

    watch_retarget(0x1000, 0x2000);
    vi_vsync_handle(1);
    prof_register(NULL);
    prof_svc(0x10, NULL);
    prof_thread_name("worker");
}

PC_TEST(core_hle, build_progress_math_and_parsing) {
    PcBuildProgress p;
    pc_build_progress_reset(&p);
    PC_EQ_INT(p.phase, PC_BUILD_IDLE, "reset phase idle");
    PC_ASSERT(near_f(p.overall, 0.0f), "reset overall 0");

    // Clamping and weighted stage math
    pc_build_progress_set(&p, PC_BUILD_PREPARING, -0.5f, "prep");
    PC_ASSERT(near_f(p.stage_fraction, 0.0f), "negative fraction clamped to 0");
    PC_ASSERT(near_f(p.overall, 0.0f), "preparing 0 -> 0.0");

    pc_build_progress_set(&p, PC_BUILD_COMPILING, 1.5f, "comp");
    PC_ASSERT(near_f(p.stage_fraction, 1.0f), "over-1 fraction clamped to 1");
    PC_ASSERT(near_f(p.overall, 0.97f), "compiling 1.0 -> 0.97");

    pc_build_progress_set_counts(&p, PC_BUILD_GENERATING, 5, 10, "gen");
    PC_ASSERT(near_f(p.stage_fraction, 0.5f), "5/10 -> 0.5");
    PC_ASSERT(near_f(p.overall, 0.02f + 0.5f * 0.38f), "generating 0.5 weighted");

    pc_build_progress_set(&p, PC_BUILD_DONE, 0.0f, "done");
    PC_EQ_INT(p.phase, PC_BUILD_DONE, "done phase");
    PC_ASSERT(near_f(p.overall, 1.0f), "done overall 1.0");

    // Parse valid line
    PC_ASSERT(pc_build_progress_parse_line(&p, "@@PAPERCUT-PROGRESS compile 3 6 main.c"),
              "parse valid compile line");
    PC_EQ_INT(p.phase, PC_BUILD_COMPILING, "parsed compiling phase");
    PC_EQ_U64(p.done, 3, "parsed done");
    PC_EQ_U64(p.total, 6, "parsed total");
    PC_ASSERT(near_f(p.stage_fraction, 0.5f), "parsed 3/6 -> 0.5");

    // Malformed lines
    PC_ASSERT(!pc_build_progress_parse_line(&p, NULL), "NULL line rejected");
    PC_ASSERT(!pc_build_progress_parse_line(&p, "not-a-progress-line"), "missing prefix rejected");
    PC_ASSERT(!pc_build_progress_parse_line(&p, "@@PAPERCUT-PROGRESS unknown 1/2"), "unknown phase rejected");
    PC_ASSERT(!pc_build_progress_parse_line(&p, "@@PAPERCUT-PROGRESS compiling abc/def"), "bad counts rejected");
}

PC_MAIN()
