// Guest address -> recompiled function lookup, and host (HLE) function registry.
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gamelib.h"
#include "hle.h"
#include "kernel.h"
#include "rt.h"
#include "trace_guest.h"

#define MAX_TABLES 16
typedef struct { const uint64_t *addrs; const GuestFn *fns; uint64_t count, lo, hi; } FnTable;
static FnTable tables[MAX_TABLES];
static int ntables;

#define MAX_OVERRIDES 16
typedef struct { uint64_t addr; GuestFn fn; } FnOverride;
static FnOverride overrides[MAX_OVERRIDES];
static int noverrides;

#define MAX_HLE 8192
typedef struct { const char *name; HostFn fn; } HleSlot;
static HleSlot hle_slots[MAX_HLE];
static int hle_count;

typedef struct { const char *name; HostFn fn; } HleImpl;
#ifdef __linux__
extern const HleImpl __start_hle_impls[] __attribute__((weak));
extern const HleImpl __stop_hle_impls[] __attribute__((weak));
#else
static const HleImpl __start_hle_impls[1], __stop_hle_impls[1];
#endif

HostFn hle_lookup_impl(const char *name) {
    const HleImpl *start = __start_hle_impls, *stop = __stop_hle_impls;
    if (!start || !stop) return NULL;
    for (const HleImpl *p = start; p < stop; p++)
        if (p->name && !strcmp(p->name, name)) return p->fn;
    return NULL;
}

static void hle_unimplemented(Cpu *c);
static __thread uint64_t unimpl_pc;

uint64_t hle_register(const char *name, HostFn fn) {
    for (int i = 0; i < hle_count; i++)
        if (!strcmp(hle_slots[i].name, name)) return HLE_BASE + 16ull * i;
    if (hle_count == MAX_HLE) FATAL("too many HLE stubs\n");
    hle_slots[hle_count].name = strdup(name);
    hle_slots[hle_count].fn = fn;
    return HLE_BASE + 16ull * hle_count++;
}

static int unimpl_counts[MAX_HLE];
static void hle_unimplemented(Cpu *c) {
    int i = (int)((unimpl_pc - HLE_BASE) / 16);
    if (i >= 0 && i < hle_count) {
        KThread *t = kernel_current_thread();
        trace_set_context(t ? t->id : 0, unimpl_pc, NULL);
        trace_stub("hle", hle_slots[i].name);
        if (unimpl_counts[i]++ < 3)
            LOG("[hle] UNIMPLEMENTED %s (x0=%llx x1=%llx lr=%llx) -> returning 0\n", hle_slots[i].name,
                (unsigned long long)c->x[0], (unsigned long long)c->x[1], (unsigned long long)c->x[30]);
    }
    c->x[0] = 0;
}

void dispatch_init(const PcGameTables *g) {
    g_fnprof = getenv("PAPERCUT_FNPROF") != NULL;
    ntables = 0;
    for (size_t i = 0; i < g->module_count && ntables < MAX_TABLES; i++) {
        const PcGameModule *m = &g->modules[i];
        uint64_t n = *m->fn_count;
        if (n) tables[ntables++] = (FnTable){m->fn_addrs, m->fn_ptrs, n, m->fn_addrs[0], m->fn_addrs[n - 1]};
    }
}

void dispatch_override(uint64_t addr, GuestFn fn) {
    for (int i = 0; i < noverrides; i++)
        if (overrides[i].addr == addr) { overrides[i].fn = fn; return; }
    if (noverrides == MAX_OVERRIDES) __builtin_trap();
    overrides[noverrides].addr = addr;
    overrides[noverrides].fn = fn;
    noverrides++;
}

GuestFn dispatch_lookup(uint64_t addr) {
    for (int i = 0; i < noverrides; i++)
        if (overrides[i].addr == addr) return overrides[i].fn;
    for (int t = 0; t < ntables; t++) {
        FnTable *ft = &tables[t];
        if (addr < ft->lo || addr > ft->hi) continue;
        uint64_t lo = 0, hi = ft->count;
        while (lo < hi) {
            uint64_t mid = (lo + hi) / 2;
            if (ft->addrs[mid] < addr) lo = mid + 1;
            else hi = mid;
        }
        if (lo < ft->count && ft->addrs[lo] == addr) return ft->fns[lo];
    }
    return NULL;
}

void rt_dispatch(Cpu *c) {
    uint64_t pc = c->pc;
    rt_thread_pause_point();
    if (trace_enabled()) {
        KThread *t = kernel_current_thread();
        trace_set_context(t ? t->id : 0, pc, NULL);
        trace_function(pc);
    }
    if (pc >= HLE_BASE && pc < HLE_BASE + HLE_SIZE) {
        int i = (int)((pc - HLE_BASE) / 16);
        if (i >= 0 && i < hle_count) {
            if (hle_slots[i].fn) { hle_slots[i].fn(c); return; }
            unimpl_pc = pc;
            hle_unimplemented(c);
            return;
        }
    }
    GuestFn f = dispatch_lookup(pc);
    if (!f) {
        trace_guest_fault(c, "unmapped jump", pc);
        uint64_t off = 0;
        const char *s = loader_symbol_at(c->x[30], &off);
        FATAL("no function at %llx (lr=%llx %s+%llx)\n", (unsigned long long)pc,
              (unsigned long long)c->x[30], s ? s : "?", (unsigned long long)off);
    }
    f(c);
}

void guest_call(Cpu *c, uint64_t addr) {
    uint64_t lr = c->x[30];
    c->x[30] = 0;
    c->pc = addr;
    rt_dispatch(c);
    c->x[30] = lr;
}

void rt_udf(Cpu *c, uint64_t pc) {
    trace_guest_fault(c, "illegal instruction", pc);
    FATAL("undefined instruction / trap at %llx\n", (unsigned long long)pc);
}
void rt_brk(Cpu *c, uint32_t imm, uint64_t pc) {
    trace_guest_fault(c, "assertion/abort", pc);
    FATAL("brk #%u at %llx\n", imm, (unsigned long long)pc);
}

volatile int g_fnprof;
void fnprof_hit(uint64_t addr, uint64_t lr, uint64_t x0) {
    LOG("[FN] enter=%llx lr=%llx x0=%llx\n", (unsigned long long)addr, (unsigned long long)lr,
        (unsigned long long)x0);
}
