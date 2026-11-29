#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include "cpu.h"
#include "rt.h"

uint64_t g_program_id;
volatile int g_prof_on, g_prof_gen;

void rt_fatal_trace(void) {
    Cpu *c = kernel_current_cpu();
    if (c) fprintf(stderr, "guest: pc=%llx sp=%llx lr=%llx\n", (unsigned long long)c->pc,
                   (unsigned long long)c->sp, (unsigned long long)c->x[30]);
    fflush(stderr);
    abort();
}
const char *rt_host_fn_name(uint64_t pc, uint64_t *offset) { (void)pc; (void)offset; return NULL; }
bool rt_fault_watch(uint64_t fault_addr, uint64_t host_pc) { (void)fault_addr; (void)host_pc; return false; }
void rt_fault_report(const char *what, uint64_t fault_addr, uint64_t host_pc, uint64_t host_lr) {
    (void)host_pc; (void)host_lr;
    FATAL("%s at %llx\n", what, (unsigned long long)fault_addr);
}
void watch_retarget(uint64_t lo, uint64_t hi) { (void)lo; (void)hi; }
void crash_handler_install(void) {}
void backend_heap_set(uint64_t base, uint64_t size) { (void)base; (void)size; }
void nvn_timeline(uint64_t v) { (void)v; }
void vi_vsync_handle(uint32_t h) { (void)h; }
void prof_register(const char *name) { (void)name; }
void prof_put_gen(int gen) { (void)gen; }
