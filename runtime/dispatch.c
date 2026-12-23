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
static uint32_t g_dispatch_gen = 1;

#define MAX_HLE 8192
typedef struct { const char *name; HostFn fn; } HleSlot;
static HleSlot hle_slots[MAX_HLE];
static int hle_count;

#if !defined(__APPLE__) && !defined(__linux__)
// PE/COFF: the linker sorts .hle$a < .hle$m (the entries) < .hle$z by suffix.
__attribute__((section(".hle$a"), used)) const HleImplEntry __start_hle_impls[1] = {{NULL, NULL}};
__attribute__((section(".hle$z"), used)) const HleImplEntry __stop_hle_impls[1] = {{NULL, NULL}};
#endif

HostFn hle_lookup_impl(const char *name) {
    // The ported NVN bootstrap entries are host implementations only for the Vulkan UI. On the default bring-up
    // path the game's imports must resolve directly to the guest SDK driver, as they did before the port: the
    // forwarding bodies in nvn_boot.c are not equivalent to a direct binding and regressed boot.
    if (name && !ui_backend_use_vulkan() &&
        (!strcmp(name, "nvnBootstrapLoader") || !strcmp(name, "nvnDeviceGetProcAddress")))
        return NULL;
    if (name && (!strncmp(name, "_ZN2nn3hid15GetNpadStyleSetERKj", 32) ||
                 !strncmp(name, "_ZN2nn3hid12GetNpadState", 24) ||
                 !strncmp(name, "_ZN2nn3hid13GetNpadStates", 25))) {
        const char *hid_hle = getenv("PAPERCUT_HID_HLE");
        if (!hid_hle || !*hid_hle || !strcmp(hid_hle, "0")) return NULL;
    }
    const HleImplEntry *start = __start_hle_impls, *stop = __stop_hle_impls;
    __asm__("" : "+r"(start), "+r"(stop));  // separate objects: keep the compiler from reasoning about them
    if (!start || !stop) return NULL;
    for (const HleImplEntry *p = start; p < stop; p++)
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

// Runtime-layer guest PC watch (env-gated, no generated-code edits). At PAPERCUT_WATCH_PC it records the argument
// registers and a memory window into the trace ring, so a probe report explains what a guest function saw.
//   PAPERCUT_WATCH_PC=<hex>     guest PC to match (a function entry, e.g. 0x70023f5200)
//   PAPERCUT_WATCH_REG=<0..30>  register holding the window base (default: sp)
//   PAPERCUT_WATCH_LEN=<bytes>  window size, default 0x80, max 0x400
//   PAPERCUT_WATCH_DEREF=<off>  also dump the window at the pointer stored at base+off (e.g. 0x18)
//   PAPERCUT_WATCH_SKIP=<n>     ignore the first n hits (default 0)
//   PAPERCUT_WATCH_LIMIT=<n>    dump at most n hits (default 1)
typedef struct {
    int state;  // 0 = unparsed, 1 = armed, 2 = finished
    uint64_t pc;
    int reg, deref;
    size_t len;
    unsigned skip, limit, seen, dumped;
} PcWatch;
static PcWatch g_pcwatch;

static void pcwatch_init(void) {
    const char *p = getenv("PAPERCUT_WATCH_PC");
    g_pcwatch.state = 2;
    if (!p || !*p) return;
    g_pcwatch.pc = strtoull(p, NULL, 0);
    const char *r = getenv("PAPERCUT_WATCH_REG");
    g_pcwatch.reg = r && *r ? (int)strtol(r, NULL, 0) : -1;
    const char *d = getenv("PAPERCUT_WATCH_DEREF");
    g_pcwatch.deref = d && *d ? (int)strtol(d, NULL, 0) : -1;
    const char *l = getenv("PAPERCUT_WATCH_LEN");
    long n = l && *l ? strtol(l, NULL, 0) : 0x80;
    if (n < 0) n = 0;
    if (n > 0x400) n = 0x400;
    g_pcwatch.len = (size_t)n;
    const char *s = getenv("PAPERCUT_WATCH_SKIP");
    g_pcwatch.skip = s && *s ? (unsigned)strtoul(s, NULL, 0) : 0;
    const char *m = getenv("PAPERCUT_WATCH_LIMIT");
    g_pcwatch.limit = m && *m ? (unsigned)strtoul(m, NULL, 0) : 1;
    g_pcwatch.state = 1;
}

static void pcwatch_window(const char *label, uint64_t base, size_t len) {
    for (size_t off = 0; off < len; off += 16) {
        if (!kernel_guest_readable(base + off, 16)) {
            trace_note(label, base + off, 0, "<unmapped>");
            return;
        }
        char name[48], line[96];
        snprintf(name, sizeof name, "%s+%zx", label, off);
        size_t used = 0;
        line[0] = 0;
        for (int i = 0; i < 16 && off + (size_t)i < len; i += 4) {
            uint32_t w;
            memcpy(&w, (const void *)(uintptr_t)(base + off + (size_t)i), 4);
            int wrote = snprintf(line + used, sizeof line - used, i ? " %08x" : "%08x", w);
            if (wrote > 0) used += (size_t)wrote;
        }
        trace_note(name, base + off, 0, line);
    }
}

static void pcwatch_dump(Cpu *c) {
    uint64_t base = g_pcwatch.reg >= 0 && g_pcwatch.reg < 31 ? c->x[g_pcwatch.reg] : c->sp;
    char detail[96];
    snprintf(detail, sizeof detail, "x0=%llx x1=%llx x2=%llx x3=%llx x4=%llx lr=%llx",
             (unsigned long long)c->x[0], (unsigned long long)c->x[1], (unsigned long long)c->x[2],
             (unsigned long long)c->x[3], (unsigned long long)c->x[4], (unsigned long long)c->x[30]);
    trace_note("pcwatch", g_pcwatch.pc, base, detail);
    pcwatch_window("pcwatch", base, g_pcwatch.len);
    if (g_pcwatch.deref >= 0 && kernel_guest_readable(base + (uint64_t)g_pcwatch.deref, 8)) {
        uint64_t p = *(const uint64_t *)(uintptr_t)(base + (uint64_t)g_pcwatch.deref);
        trace_note("pcwatch-ref", base + (uint64_t)g_pcwatch.deref, p, NULL);
        if (p) pcwatch_window("pcwatch-ref", p, g_pcwatch.len);
    }
}

static void pcwatch_hit(uint64_t pc, Cpu *c) {
    if (g_pcwatch.state != 1 || pc != g_pcwatch.pc) return;
    if (g_pcwatch.seen++ < g_pcwatch.skip) return;
    if (g_pcwatch.dumped >= g_pcwatch.limit) { g_pcwatch.state = 2; return; }
    g_pcwatch.dumped++;
    pcwatch_dump(c);
}

volatile int g_pcwatch_armed;
void fnwatch_hit(uint64_t addr, Cpu *c) { pcwatch_hit(addr, c); }

void dispatch_init(const PcGameTables *g) {
    g_fnprof = getenv("PAPERCUT_FNPROF") != NULL;
    pcwatch_init();
    g_pcwatch_armed = g_pcwatch.state == 1;
    ntables = 0;
    for (size_t i = 0; i < g->module_count && ntables < MAX_TABLES; i++) {
        const PcGameModule *m = &g->modules[i];
        uint64_t n = *m->fn_count;
        if (n) tables[ntables++] = (FnTable){m->fn_addrs, m->fn_ptrs, n, m->fn_addrs[0], m->fn_addrs[n - 1]};
    }
    __atomic_fetch_add(&g_dispatch_gen, 1, __ATOMIC_RELEASE);
}

void dispatch_override(uint64_t addr, GuestFn fn) {
    for (int i = 0; i < noverrides; i++)
        if (overrides[i].addr == addr) {
            overrides[i].fn = fn;
            __atomic_fetch_add(&g_dispatch_gen, 1, __ATOMIC_RELEASE);
            return;
        }
    if (noverrides == MAX_OVERRIDES) __builtin_trap();
    overrides[noverrides].addr = addr;
    overrides[noverrides].fn = fn;
    noverrides++;
    __atomic_fetch_add(&g_dispatch_gen, 1, __ATOMIC_RELEASE);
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
    static __thread struct { uint64_t addr; GuestFn fn; } tls_cache[8192];
    static __thread uint32_t tls_gen;
    uint32_t gen = __atomic_load_n(&g_dispatch_gen, __ATOMIC_RELAXED);
    if (__builtin_expect(tls_gen != gen, 0)) {
        gen = __atomic_load_n(&g_dispatch_gen, __ATOMIC_ACQUIRE);
        memset(tls_cache, 0, sizeof tls_cache);
        tls_gen = gen;
    }
    uint32_t idx = (uint32_t)(((pc >> 2) ^ (pc >> 15)) & 8191u);
    if (__builtin_expect(tls_cache[idx].addr == pc, 1)) {
        tls_cache[idx].fn(c);
        return;
    }
    GuestFn f = dispatch_lookup(pc);
    if (!f) {
        trace_guest_fault(c, "unmapped jump", pc);
        uint64_t off = 0;
        const char *s = loader_symbol_at(c->x[30], &off);
        FATAL("no function at %llx (lr=%llx %s+%llx)\n", (unsigned long long)pc,
              (unsigned long long)c->x[30], s ? s : "?", (unsigned long long)off);
    }
    tls_cache[idx].addr = pc;
    tls_cache[idx].fn = f;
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
    uint64_t off = 0;
    const char *sym = loader_symbol_at(addr, &off);
    LOG("[FN] enter=%llx lr=%llx x0=%llx %s+0x%llx\n", (unsigned long long)addr, (unsigned long long)lr,
        (unsigned long long)x0, sym ? sym : "?", (unsigned long long)off);
}
