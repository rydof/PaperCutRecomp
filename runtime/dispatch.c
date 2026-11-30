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

// TEMPORARY LOCAL-ONLY DIAGNOSTIC (reverted before commit).
void dispatch_override(uint64_t addr, GuestFn fn);
static GuestFn orig_heap_init, orig_heap_create, orig_heap_alloc, orig_os_alloc;
static GuestFn orig_nvalloc, orig_nvthunk, orig_installed_alloc, orig_main_alloc, orig_sdk_alloc;
static GuestFn orig_central_alloc, orig_tls_value;
static uint64_t diag64(uint64_t addr) {
    if (addr < GUEST_LO || addr + 8 > GUEST_HI) return 0;
    uint64_t v;
    memcpy(&v, (const void *)(uintptr_t)addr, 8);
    return v;
}
static void trace_heap_init(Cpu *c) {
    uint64_t a0 = c->x[0], a1 = c->x[1], a2 = c->x[2], a3 = c->x[3];
    if (orig_heap_init) orig_heap_init(c);
    if (getenv("PAPERCUT_NVDRV_DUMP"))
        fprintf(stderr, "[heap] init(%llx,%llx,%llx,%llx)->%llx\n", (unsigned long long)a0,
                (unsigned long long)a1, (unsigned long long)a2, (unsigned long long)a3,
                (unsigned long long)c->x[0]);
}
static void trace_heap_create(Cpu *c) {
    uint64_t a0 = c->x[0], a1 = c->x[1], a2 = c->x[2];
    if (orig_heap_create) orig_heap_create(c);
    if (getenv("PAPERCUT_NVDRV_DUMP"))
        fprintf(stderr, "[heap] create(%llx,%llx,%llx)->%llx free=%llx size=%llx\n", (unsigned long long)a0,
                (unsigned long long)a1, (unsigned long long)a2, (unsigned long long)c->x[0],
                (unsigned long long)diag64(c->x[0] + 0x28), (unsigned long long)diag64(c->x[0] + 0x10));
}
static void trace_heap_alloc(Cpu *c) {
    uint64_t ctx = c->x[0], size = c->x[1];
    uint64_t before = diag64(ctx + 0x28);
    if (orig_heap_alloc) orig_heap_alloc(c);
    if (getenv("PAPERCUT_NVDRV_DUMP"))
        fprintf(stderr, "[heap] alloc ctx=%llx size=%llx head=%llx->%llx end=%llx result=%llx\n",
                (unsigned long long)ctx, (unsigned long long)size, (unsigned long long)before,
                (unsigned long long)diag64(ctx + 0x28), (unsigned long long)diag64(ctx + 0x10),
                (unsigned long long)c->x[0]);
}
static void trace_os_alloc(Cpu *c) {
    uint64_t self = c->x[0], size = c->x[1];
    if (getenv("PAPERCUT_NVDRV_DUMP"))
        fprintf(stderr, "[heap] os_alloc this=%llx size=%llx ctx=%llx ctxsz=%llx start=%llx\n",
                (unsigned long long)self, (unsigned long long)size, (unsigned long long)diag64(self + 0x28),
                (unsigned long long)diag64(self + 0x30), (unsigned long long)diag64(self + 0x38));
    if (orig_os_alloc) orig_os_alloc(c);
    if (getenv("PAPERCUT_NVDRV_DUMP"))
        fprintf(stderr, "[heap] os_alloc ->%llx\n", (unsigned long long)c->x[0]);
}
static void nvdbg_alloc_hooks(void) {
    // Unused overrides kept for local bring-up experiments; silence -Werror without changing behaviour.
    (void)orig_nvalloc; (void)orig_nvthunk; (void)orig_installed_alloc;
    (void)orig_main_alloc; (void)orig_sdk_alloc; (void)orig_central_alloc; (void)orig_tls_value;
    if (!getenv("PAPERCUT_NVDRV_DUMP")) return;
    orig_heap_init = dispatch_lookup(0x70023ecf24ull);
    orig_heap_create = dispatch_lookup(0x70023ecdf0ull);
    orig_heap_alloc = dispatch_lookup(0x70023ed020ull);
    orig_os_alloc = dispatch_lookup(0x70023f075cull);
    dispatch_override(0x70023ecf24ull, trace_heap_init);
    dispatch_override(0x70023ecdf0ull, trace_heap_create);
    dispatch_override(0x70023ed020ull, trace_heap_alloc);
    dispatch_override(0x70023f075cull, trace_os_alloc);
}

void dispatch_init(const PcGameTables *g) {
    g_fnprof = getenv("PAPERCUT_FNPROF") != NULL;
    ntables = 0;
    for (size_t i = 0; i < g->module_count && ntables < MAX_TABLES; i++) {
        const PcGameModule *m = &g->modules[i];
        uint64_t n = *m->fn_count;
        if (n) tables[ntables++] = (FnTable){m->fn_addrs, m->fn_ptrs, n, m->fn_addrs[0], m->fn_addrs[n - 1]};
    }
    nvdbg_alloc_hooks();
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
    // TEMPORARY LOCAL-ONLY DIAGNOSTIC (reverted before commit).
    if (pc == 0x70024567b0ull && getenv("PAPERCUT_NVDRV_DUMP")) {
        uint64_t fp = c->x[29];
        fprintf(stderr, "[bt] registerBuffer this=%llx arg=%llx\n", (unsigned long long)c->x[0],
                (unsigned long long)c->x[1]);
        for (int depth = 0; depth < 12 && fp >= GUEST_LO && fp + 16 <= GUEST_HI; depth++) {
            uint64_t next = *(uint64_t *)(uintptr_t)fp;
            uint64_t ret = *(uint64_t *)(uintptr_t)(fp + 8);
            uint64_t off = 0;
            const char *s = loader_symbol_at(ret, &off);
            fprintf(stderr, "[bt] frame[%d] fp=%llx lr=%llx (%s+%llx)\n", depth, (unsigned long long)fp,
                    (unsigned long long)ret, s ? s : "?", (unsigned long long)off);
            if (next <= fp) break;
            fp = next;
        }
    }
    if (getenv("PAPERCUT_NVDRV_DUMP") &&
        ((pc >= 0x700246e000ull && pc < 0x7002470000ull) || pc == 0x70023f579cull ||
         pc == 0x7002413540ull || pc == 0x7002413698ull || c->x[30] == 0x7002413698ull ||
         c->x[30] == 0x7002413540ull || c->x[30] == 0x700246c08cull ||
         c->x[30] == 0x700246a61cull || c->x[30] == 0x700246a644ull || c->x[30] == 0x700246a650ull ||
         (pc >= 0x700249ad84ull && pc < 0x700249af80ull))) {
        uint64_t off = 0;
        const char *sym = loader_symbol_at(pc, &off);
        fprintf(stderr, "[nvdbg] dispatch pc=%llx (%s+%llx) lr=%llx x0=%llx x1=%llx\n", (unsigned long long)pc,
                sym ? sym : "?", (unsigned long long)off, (unsigned long long)c->x[30],
                (unsigned long long)c->x[0], (unsigned long long)c->x[1]);
        if (c->x[30] == 0x700246a644ull && c->x[0] >= GUEST_LO && c->x[0] < GUEST_HI) {
            uint64_t vt = *(uint64_t *)(uintptr_t)c->x[0];
            fprintf(stderr, "[nvdbg] v28 this=%llx vt=%llx fn=%llx\n", (unsigned long long)c->x[0],
                    (unsigned long long)vt,
                    vt >= GUEST_LO && vt + 0x30 < GUEST_HI ? (unsigned long long)(*(uint64_t *)(uintptr_t)(vt + 0x28)) : 0);
        }
        if (pc >= 0x700249ad84ull && pc < 0x700249af80ull) {
            uint64_t got = 0x7002562000ull + 0xb40ull + ((pc - 0x700249ad84ull) / 16ull) * 8ull;
            uint64_t tgt = 0;
            if (got >= GUEST_LO && got + 8 <= GUEST_HI) memcpy(&tgt, (const void *)(uintptr_t)got, 8);
            fprintf(stderr, "[nvdbg] plt-target pc=%llx got=%llx tgt=%llx\n",
                    (unsigned long long)pc, (unsigned long long)got, (unsigned long long)tgt);
        }
    }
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

void nvdbg_alloc(uint64_t ptr, uint64_t size, uint64_t align, uint64_t flags) {
    if (!getenv("PAPERCUT_NVDRV_DUMP")) return;
    if ((ptr >= 0x7241670000ull && ptr < 0x7241680000ull) || size == 0x1c0ull || size == 0x1d0ull)
        fprintf(stderr, "[nvdbg] cache_small ptr=%llx size=%llx align=%llx flags=%llx lr=%llx\n",
                (unsigned long long)ptr, (unsigned long long)size, (unsigned long long)align,
                (unsigned long long)flags, (unsigned long long)0);
}

void rt_udf(Cpu *c, uint64_t pc) {
    if (getenv("PAPERCUT_NVDRV_DUMP")) {
        uint64_t slot = c->x[16];
        uint64_t ptr = slot >= GUEST_LO && slot + 8 <= GUEST_HI ? *(uint64_t *)(uintptr_t)slot : 0;
        fprintf(stderr, "[nvdbg] udf pc=%llx lr=%llx x16=%llx x17=%llx slot=%llx x19=%llx x20=%llx x0=%llx x1=%llx x2=%llx\n",
                (unsigned long long)pc, (unsigned long long)c->x[30], (unsigned long long)c->x[16],
                (unsigned long long)c->x[17], (unsigned long long)ptr, (unsigned long long)c->x[19],
                (unsigned long long)c->x[20], (unsigned long long)c->x[0], (unsigned long long)c->x[1],
                (unsigned long long)c->x[2]);
        {
            uint64_t off = 0;
            const char *s = loader_symbol_at(0x700263b95cull, &off);
            fprintf(stderr, "[nvdbg] udf caller symbol %s+%llx\n", s ? s : "?", (unsigned long long)off);
            if (c->sp >= GUEST_LO && c->sp + 64 <= GUEST_HI) {
                uint64_t fp = *(uint64_t *)(uintptr_t)(c->sp + 48);
                uint64_t ret = *(uint64_t *)(uintptr_t)(c->sp + 56);
                s = loader_symbol_at(ret, &off);
                fprintf(stderr, "[nvdbg] udf frame fp=%llx lr=%llx (%s+%llx)\n", (unsigned long long)fp,
                        (unsigned long long)ret, s ? s : "?", (unsigned long long)off);
                for (int depth = 0; depth < 8 && fp >= GUEST_LO && fp + 16 <= GUEST_HI; depth++) {
                    uint64_t next = *(uint64_t *)(uintptr_t)fp;
                    ret = *(uint64_t *)(uintptr_t)(fp + 8);
                    s = loader_symbol_at(ret, &off);
                    fprintf(stderr, "[nvdbg] udf frame[%d] fp=%llx lr=%llx (%s+%llx)\n", depth,
                            (unsigned long long)fp, (unsigned long long)ret, s ? s : "?",
                            (unsigned long long)off);
                    if (next <= fp) break;
                    fp = next;
                }
            }
        }
        fprintf(stderr, "[nvdbg] udf regs x8=%llx x9=%llx x10=%llx x11=%llx x21=%llx x22=%llx x23=%llx sp=%llx\n",
                (unsigned long long)c->x[8], (unsigned long long)c->x[9], (unsigned long long)c->x[10],
                (unsigned long long)c->x[11], (unsigned long long)c->x[21], (unsigned long long)c->x[22],
                (unsigned long long)c->x[23], (unsigned long long)c->sp);
        if (c->x[20] >= GUEST_LO && c->x[20] + 0x30 <= GUEST_HI) {
            uint64_t o = c->x[20];
            fprintf(stderr, "[nvdbg] udf obj %llx: +0=%llx +8=%llx +10=%llx +18=%llx +20=%llx +28=%llx\n",
                    (unsigned long long)o, (unsigned long long)*(uint64_t *)(uintptr_t)(o + 0x0),
                    (unsigned long long)*(uint64_t *)(uintptr_t)(o + 0x8),
                    (unsigned long long)*(uint64_t *)(uintptr_t)(o + 0x10),
                    (unsigned long long)*(uint64_t *)(uintptr_t)(o + 0x18),
                    (unsigned long long)*(uint64_t *)(uintptr_t)(o + 0x20),
                    (unsigned long long)*(uint64_t *)(uintptr_t)(o + 0x28));
        }
    }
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
