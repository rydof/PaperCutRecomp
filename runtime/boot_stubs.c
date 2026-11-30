#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cpu.h"
#include "rt.h"
#include "trace_guest.h"

uint64_t g_program_id;
volatile int g_prof_on, g_prof_gen;

void rt_fatal_trace(void) {
    Cpu *c = kernel_current_cpu();
    if (c && !trace_fault_recorded()) trace_guest_fault(c, "abort/panic", c->pc);
    trace_dump_to_path();
    if (c) fprintf(stderr, "guest: pc=%llx sp=%llx lr=%llx\n", (unsigned long long)c->pc,
                   (unsigned long long)c->sp, (unsigned long long)c->x[30]);
    fflush(stderr);
    abort();
}
const char *rt_host_fn_name(uint64_t pc, uint64_t *offset) { (void)pc; (void)offset; return NULL; }
bool rt_fault_watch(uint64_t fault_addr, uint64_t host_pc) { (void)fault_addr; (void)host_pc; return false; }
static const char *fault_kind(const char *what) {
    if (!strcmp(what, "signal 11") || !strcmp(what, "signal 7") || !strcmp(what, "signal 8"))
        return "bad memory access";
    if (!strcmp(what, "signal 4")) return "illegal instruction";
    if (!strcmp(what, "signal 6")) return "abort/panic";
    return what;
}

void rt_fault_report(const char *what, uint64_t fault_addr, uint64_t host_pc, uint64_t host_lr) {
    Cpu *c = kernel_current_cpu();
    if (!trace_fault_recorded()) trace_guest_fault(c, fault_kind(what), fault_addr);
    if (c)
        fprintf(stderr,
                "[fault] fault=%s addr=%llx host_pc=%llx host_lr=%llx guest_pc=%llx x0=%llx x1=%llx x2=%llx x3=%llx\n",
                what, (unsigned long long)fault_addr, (unsigned long long)host_pc, (unsigned long long)host_lr,
                (unsigned long long)c->pc, (unsigned long long)c->x[0], (unsigned long long)c->x[1],
                (unsigned long long)c->x[2], (unsigned long long)c->x[3]);
    else
        fprintf(stderr, "[fault] fault=%s addr=%llx host_pc=%llx host_lr=%llx (no guest thread)\n", what,
                (unsigned long long)fault_addr, (unsigned long long)host_pc, (unsigned long long)host_lr);
    fflush(stderr);
    rt_fatal_trace();
}
void watch_retarget(uint64_t lo, uint64_t hi) { (void)lo; (void)hi; }
void crash_handler_install(void) { plat_crash_handler_install(); }
void backend_heap_set(uint64_t base, uint64_t size) { (void)base; (void)size; }
void nvn_timeline(uint64_t v) { (void)v; }
void vi_vsync_handle(uint32_t h) { (void)h; }
void prof_register(const char *name) { (void)name; }
void prof_put_gen(int gen) { (void)gen; }
