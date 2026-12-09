// Boot probe tracing layer. Enabled by PAPERCUT_TRACE=1; compiled out with -DPAPERCUT_TRACE=0.
#include "trace.h"
#include "platform.h"

#if PAPERCUT_TRACE
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_SERVICES 128
#define MAX_NAME 48
#define MAX_SYMBOL 96
#define MAX_CODE 96
#define MAX_FN_SLOTS 8192
#define MAX_RING 4096

typedef enum { EV_MILESTONE = 1, EV_IPC, EV_SVC, EV_THREAD, EV_WAIT, EV_MEM, EV_FAULT, EV_STUB,
               EV_NOTE } EventKind;

typedef struct {
    uint64_t seq, tid, pc, v0, v1;
    EventKind kind;
    bool stub, flag;
    char name[MAX_NAME], symbol[MAX_SYMBOL], extra[MAX_CODE];
} TraceEvent;

typedef struct { uint64_t addr; bool used; } FnSlot;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_dump_lock = PTHREAD_MUTEX_INITIALIZER;
static bool g_init, g_enabled, g_wait_prof;
static TraceEvent *g_ring;
static int g_cap, g_head;  // g_head: next slot to write
static uint64_t g_seq;
static const char *(*g_symbolizer)(uint64_t addr, uint64_t *offset);
static int g_heartbeat_fd = -1;
static char g_out_path[512];

static uint64_t g_ipc_calls;
static char g_services[MAX_SERVICES][MAX_NAME], g_unimpl[MAX_SERVICES][MAX_NAME];
static int g_nservices, g_nunimpl;
static FnSlot g_fns[MAX_FN_SLOTS];
static int g_nfns;
static const char *g_milestones[] = {
    "loader_done", "main_entered", "first_service_connect", "first_thread_spawned",
    "first_gpu_init", "first_command_submit", "first_present", "real_frame",
};
static int g_deepest = -1;

typedef struct { char service[MAX_NAME]; uint32_t cmd, result; bool set; } LastIpc;
typedef struct { char name[MAX_NAME]; uint32_t result; bool set; } LastSvc;
typedef struct { uint64_t addr; char symbol[MAX_SYMBOL]; bool set; } LastPc;
typedef struct {
    char type[MAX_NAME];
    uint64_t addr;
    uint64_t regs[32];
    int nregs;
    char code[MAX_CODE];
    bool set;
} Fault;
static LastIpc g_last_ipc;
static LastSvc g_last_svc;
static LastPc g_last_pc;
static Fault g_fault;

static __thread uint64_t t_tid, t_pc, t_wait_ns;
static __thread char t_symbol[MAX_SYMBOL];

static void copy(char *dst, size_t n, const char *src) {
    if (!src) { dst[0] = 0; return; }
    size_t i = 0;
    while (i + 1 < n && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = 0;
}

static void add_unique(char (*list)[MAX_NAME], int *count, const char *name) {
    if (!name) return;
    for (int i = 0; i < *count; i++)
        if (!strcmp(list[i], name)) return;
    if (*count >= MAX_SERVICES) return;
    copy(list[*count], MAX_NAME, name);
    (*count)++;
}

static uint64_t fn_hash(uint64_t x) {
    x ^= x >> 33; x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33; x *= 0xc4ceb9fe1a85ec53ULL;
    return x ^ (x >> 33);
}

static void heartbeat(uint64_t seq, bool force) {
    if (g_heartbeat_fd < 0 || (!force && seq % 8)) return;
    char buf[32];
    int n = snprintf(buf, sizeof buf, "%020llu\n", (unsigned long long)seq);
    if (n > 0) (void)pwrite(g_heartbeat_fd, buf, (size_t)n, 0);
}

// Called with g_lock held.
static void record(EventKind kind, const char *name, uint64_t v0, uint64_t v1,
                   const char *extra, bool stub, bool flag) {
    g_seq++;
    TraceEvent *e = &g_ring[g_head];
    e->seq = g_seq;
    e->tid = t_tid;
    e->pc = t_pc;
    e->v0 = v0;
    e->v1 = v1;
    e->kind = kind;
    e->stub = stub;
    e->flag = flag;
    copy(e->name, sizeof e->name, name);
    e->symbol[0] = 0;
    if (t_symbol[0]) copy(e->symbol, sizeof e->symbol, t_symbol);
    else if (g_symbolizer) {
        uint64_t off = 0;
        const char *sym = g_symbolizer(t_pc, &off);
        if (sym) snprintf(e->symbol, sizeof e->symbol, "%s+0x%llx", sym, (unsigned long long)off);
    }
    g_last_pc.addr = t_pc;
    copy(g_last_pc.symbol, sizeof g_last_pc.symbol, e->symbol);
    g_last_pc.set = true;
    copy(e->extra, sizeof e->extra, extra);
    g_head = (g_head + 1) % g_cap;
    heartbeat(g_seq, false);
}

// The probe parent sends SIGTERM before SIGKILL so a bounded run still leaves a valid partial trace.
static void trace_term_handler(int sig) {
    (void)sig;
    trace_dump_to_path();
    _exit(0);
}

void trace_init(void) {
    if (g_init) return;
    g_init = true;
    const char *wp = getenv("PAPERCUT_WAIT_PROF");
    g_wait_prof = PAPERCUT_TRACE && wp && *wp && strcmp(wp, "0");
    const char *on = getenv("PAPERCUT_TRACE");
    g_enabled = PAPERCUT_TRACE && on && *on && strcmp(on, "0");
    if (!g_enabled) {
        if (g_wait_prof) {
            if (!getenv("PAPERCUT_TRACE_NO_ATEXIT")) atexit(trace_dump_to_path);
#ifdef SIGTERM
        #ifdef SIGTERM
    signal(SIGTERM, trace_term_handler);
#endif
#endif
        }
        return;
    }
    int cap = PAPERCUT_TRACE_RING_DEFAULT;
    const char *s = getenv("PAPERCUT_TRACE_RING");
    if (s && *s) {
        long n = strtol(s, NULL, 10);
        if (n > 0) cap = n > MAX_RING ? MAX_RING : (int)n;
    }
    g_cap = cap > 0 ? cap : PAPERCUT_TRACE_RING_DEFAULT;
    g_ring = calloc((size_t)g_cap, sizeof *g_ring);
    const char *hb = getenv("PAPERCUT_TRACE_HEARTBEAT");
    if (hb && *hb) g_heartbeat_fd = open(hb, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    const char *out = getenv("PAPERCUT_TRACE_OUT");
    if (out && *out) copy(g_out_path, sizeof g_out_path, out);
    if (!getenv("PAPERCUT_TRACE_NO_ATEXIT")) atexit(trace_dump_to_path);
#ifdef SIGTERM
    signal(SIGTERM, trace_term_handler);
#endif
}

bool trace_enabled(void) { return g_enabled; }
uint64_t trace_tick(void) { return g_seq; }

void trace_set_context(uint64_t tid, uint64_t pc, const char *symbol_or_offset) {
    t_tid = tid;
    t_pc = pc;
    copy(t_symbol, sizeof t_symbol, symbol_or_offset);
}

void trace_set_symbolizer(const char *(*fn)(uint64_t addr, uint64_t *offset)) { g_symbolizer = fn; }

bool trace_fault_recorded(void) { return g_enabled && g_fault.set; }

bool trace_stage_reached(const char *name) {
    if (!g_enabled || !name) return false;
    for (int i = 0; i < (int)(sizeof g_milestones / sizeof *g_milestones); i++)
        if (!strcmp(name, g_milestones[i])) return i <= g_deepest;
    return false;
}

void trace_milestone(const char *name) {
    if (!g_enabled || !name) return;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < (int)(sizeof g_milestones / sizeof *g_milestones); i++)
        if (!strcmp(name, g_milestones[i]) && i > g_deepest) g_deepest = i;
    record(EV_MILESTONE, name, 0, 0, NULL, false, false);
    pthread_mutex_unlock(&g_lock);
}

void trace_ipc(const char *service, uint32_t cmd, uint32_t result, bool stub) {
    if (!g_enabled) return;
    pthread_mutex_lock(&g_lock);
    g_ipc_calls++;
    add_unique(g_services, &g_nservices, service);
    if (stub) add_unique(g_unimpl, &g_nunimpl, service);
    copy(g_last_ipc.service, sizeof g_last_ipc.service, service);
    g_last_ipc.cmd = cmd;
    g_last_ipc.result = result;
    g_last_ipc.set = true;
    record(EV_IPC, service, cmd, result, NULL, stub, false);
    pthread_mutex_unlock(&g_lock);
}

static const char *svc_name(uint32_t imm) {
    static const struct { uint32_t id; const char *name; } names[] = {
        {0x01, "SetHeapSize"}, {0x02, "SetMemoryPermission"}, {0x03, "SetMemoryAttribute"},
        {0x04, "MapMemory"}, {0x05, "UnmapMemory"}, {0x06, "QueryMemory"},
        {0x07, "ExitProcess"}, {0x08, "CreateThread"}, {0x09, "StartThread"},
        {0x0A, "ExitThread"}, {0x0B, "SleepThread"}, {0x0C, "GetThreadPriority"},
        {0x0D, "SetThreadPriority"}, {0x0E, "GetThreadCoreMask"}, {0x0F, "SetThreadCoreMask"},
        {0x10, "GetCurrentProcessorNumber"}, {0x11, "SignalEvent"}, {0x12, "ClearEvent"},
        {0x13, "GetRandomBytes"}, {0x14, "SetSharedMemoryAttribute"}, {0x15, "GetSharedMemoryAttribute"},
        {0x16, "CreateEvent"}, {0x17, "CreateSharedMemory"}, {0x18, "SendSyncRequest"},
        {0x19, "CloseHandle"}, {0x1A, "ArbitrateLock"}, {0x1B, "ArbitrateUnlock"},
        {0x1C, "WaitProcessWideKey"}, {0x1D, "SignalProcessWideKey"}, {0x1E, "GetSystemTick"},
        {0x1F, "ConnectToNamedPort"}, {0x20, "SendSyncRequestWithUserBuffer"},
        {0x21, "SendAsyncRequestWithUserBuffer"}, {0x22, "GetProcessId"}, {0x23, "GetThreadId"},
        {0x24, "Break"}, {0x25, "OutputDebugString"}, {0x26, "GetInfo"}, {0x27, "MapSharedMemory"},
        {0x28, "UnmapSharedMemory"}, {0x29, "CreateTransferMemory"}, {0x2A, "CloseHandle2"},
        {0x2B, "ResetSignal"}, {0x2C, "WaitSynchronization"}, {0x2D, "CancelSynchronization"},
        {0x2E, "ArbitrateLock2"}, {0x2F, "CreateSession"}, {0x30, "AcceptSession"},
        {0x31, "ReplyAndReceive"}, {0x32, "ReplyAndReceiveWithUserBuffer"}, {0x33, "CreateMemoryBlock"},
        {0x34, "WaitForAddress"}, {0x35, "SignalToAddress"}, {0x36, "SynchronizePreemptionState"},
        {0x37, "GetResourceLimitLimitValue"}, {0x38, "GetResourceLimitCurrentValue"},
        {0x3B, "CreateCodeMemory"}, {0x3C, "ControlCodeMemory"}, {0x3D, "SleepThread64"},
        {0x40, "GetProcessInfo"}, {0x41, "GetThreadInfo"}, {0x43, "CreateThread64"},
        {0x45, "CreateEvent"}, {0x46, "GetMultiWaitHolder"},
    };
    for (size_t i = 0; i < sizeof names / sizeof *names; i++)
        if (names[i].id == imm) return names[i].name;
    return NULL;
}

void trace_svc(uint32_t imm, uint32_t result, bool stub) {
    if (!g_enabled) return;
    char name[MAX_NAME];
    const char *known = svc_name(imm);
    if (known) copy(name, sizeof name, known);
    else snprintf(name, sizeof name, "svc0x%02x", imm);
    pthread_mutex_lock(&g_lock);
    copy(g_last_svc.name, sizeof g_last_svc.name, name);
    g_last_svc.result = result;
    g_last_svc.set = true;
    record(EV_SVC, name, imm, result, NULL, stub, false);
    pthread_mutex_unlock(&g_lock);
}

void trace_stub(const char *kind, const char *name) {
    if (!g_enabled || !name) return;
    pthread_mutex_lock(&g_lock);
    add_unique(g_unimpl, &g_nunimpl, name);
    record(EV_STUB, name, 0, 0, kind, true, false);
    pthread_mutex_unlock(&g_lock);
}

void trace_thread(uint64_t tid, uint64_t pc, bool create, uint64_t entry) {
    if (!g_enabled) return;
    pthread_mutex_lock(&g_lock);
    record(EV_THREAD, create ? "create" : "exit", entry, 0, NULL, false, create);
    pthread_mutex_unlock(&g_lock);
    (void)tid; (void)pc;  // context is set by the hook at the call site
}

void trace_wait(const char *kind) {
    if (!g_enabled) return;
    pthread_mutex_lock(&g_lock);
    record(EV_WAIT, kind ? kind : "event", 0, 0, NULL, false, false);
    pthread_mutex_unlock(&g_lock);
}

void trace_mem(uint64_t addr, uint64_t size, const char *what) {
    if (!g_enabled) return;
    pthread_mutex_lock(&g_lock);
    record(EV_MEM, what ? what : "map", addr, size, NULL, false, false);
    pthread_mutex_unlock(&g_lock);
}

void trace_fault(const char *type, uint64_t addr, const uint64_t *regs, size_t nregs,
                 const char *code_context) {
    if (!g_enabled) return;
    pthread_mutex_lock(&g_lock);
    copy(g_fault.type, sizeof g_fault.type, type);
    g_fault.addr = addr;
    g_fault.nregs = nregs > 32 ? 32 : (int)nregs;
    for (int i = 0; i < g_fault.nregs; i++) g_fault.regs[i] = regs ? regs[i] : 0;
    copy(g_fault.code, sizeof g_fault.code, code_context);
    g_fault.set = true;
    record(EV_FAULT, type, addr, t_pc, code_context, false, true);
    pthread_mutex_unlock(&g_lock);
    heartbeat(g_seq, true);
}

void trace_note(const char *name, uint64_t v0, uint64_t v1, const char *detail) {
    if (!g_enabled || !name) return;
    pthread_mutex_lock(&g_lock);
    record(EV_NOTE, name, v0, v1, detail, false, false);
    pthread_mutex_unlock(&g_lock);
}

void trace_function(uint64_t pc) {
    if (!g_enabled) return;
    pthread_mutex_lock(&g_lock);
    uint64_t h = fn_hash(pc) & (MAX_FN_SLOTS - 1);
    for (int i = 0; i < MAX_FN_SLOTS; i++) {
        FnSlot *s = &g_fns[(h + (uint64_t)i) & (MAX_FN_SLOTS - 1)];
        if (!s->used) {
            s->used = true;
            s->addr = pc;
            g_nfns++;
            break;
        }
        if (s->addr == pc) break;
    }
    pthread_mutex_unlock(&g_lock);
}

static void json_str(FILE *out, const char *s) {
    fputc('"', out);
    for (; s && *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') { fputc('\\', out); fputc((char)ch, out); }
        else if (ch == '\n') fputs("\\n", out);
        else if (ch < 0x20) fprintf(out, "\\u%04x", ch);
        else fputc((char)ch, out);
    }
    fputc('"', out);
}

static void dump_event(FILE *out, const TraceEvent *e) {
    fprintf(out, "{\"seq\":%llu,\"tick\":%llu,\"tid\":\"0x%llx\",\"pc\":\"0x%llx\",\"kind\":\"",
            (unsigned long long)e->seq, (unsigned long long)e->seq,
            (unsigned long long)e->tid, (unsigned long long)e->pc);
    const char *kind = e->kind == EV_MILESTONE ? "milestone" : e->kind == EV_IPC ? "ipc" :
        e->kind == EV_SVC ? "svc" : e->kind == EV_THREAD ? "thread" :
        e->kind == EV_WAIT ? "wait" : e->kind == EV_MEM ? "mem" :
        e->kind == EV_STUB ? "stub" : e->kind == EV_NOTE ? "note" : "fault";
    fputs(kind, out);
    fputs("\",\"symbol_or_offset\":", out);
    json_str(out, e->symbol);
    if (e->kind == EV_IPC) {
        fputs(",\"service\":", out); json_str(out, e->name);
        fprintf(out, ",\"cmd\":%u,\"result\":\"0x%x\",\"stub\":%s",
                (unsigned)e->v0, (unsigned)e->v1, e->stub ? "true" : "false");
    } else if (e->kind == EV_SVC) {
        fputs(",\"name\":", out); json_str(out, e->name);
        fprintf(out, ",\"imm\":%u,\"result\":\"0x%x\",\"stub\":%s",
                (unsigned)e->v0, (unsigned)e->v1, e->stub ? "true" : "false");
    } else if (e->kind == EV_THREAD) {
        fputs(",\"action\":", out); json_str(out, e->name);
        fprintf(out, ",\"entry\":\"0x%llx\",\"create\":%s",
                (unsigned long long)e->v0, e->flag ? "true" : "false");
    } else if (e->kind == EV_WAIT) {
        fputs(",\"wait\":", out); json_str(out, e->name);
    } else if (e->kind == EV_MEM) {
        fputs(",\"what\":", out); json_str(out, e->name);
        fprintf(out, ",\"address\":\"0x%llx\",\"size\":%llu",
                (unsigned long long)e->v0, (unsigned long long)e->v1);
    } else if (e->kind == EV_FAULT) {
        fputs(",\"type\":", out); json_str(out, e->name);
        fprintf(out, ",\"address\":\"0x%llx\"", (unsigned long long)e->v0);
    } else if (e->kind == EV_STUB) {
        fputs(",\"name\":", out); json_str(out, e->name);
        fputs(",\"subsystem\":", out); json_str(out, e->extra);
        fputs(",\"stub\":true", out);
    } else if (e->kind == EV_NOTE) {
        fputs(",\"name\":", out); json_str(out, e->name);
        fprintf(out, ",\"v0\":\"0x%llx\",\"v1\":\"0x%llx\"",
                (unsigned long long)e->v0, (unsigned long long)e->v1);
        fputs(",\"detail\":", out); json_str(out, e->extra);
    } else {
        fputs(",\"milestone\":", out); json_str(out, e->name);
    }
    fputc('}', out);
}

void trace_dump_json(FILE *out) {
    if (!out) return;
    if (!g_enabled) {
        fputs("{\"enabled\":false,\"tick\":0,\"counters\":{\"ipc_calls\":0,\"distinct_services\":0,"
              "\"distinct_unimplemented\":0,\"distinct_functions\":0},\"unimplemented_services\":[],"
              "\"deepest_stage\":\"none\",\"last_ipc\":null,\"last_svc\":null,\"last_guest_pc\":null,"
              "\"fault\":null,\"events\":[]}", out);
        return;
    }
    pthread_mutex_lock(&g_lock);
    fprintf(out, "{\"enabled\":true,\"tick\":%llu,\"counters\":{\"ipc_calls\":%llu,"
                 "\"distinct_services\":%d,\"distinct_unimplemented\":%d,\"distinct_functions\":%d},"
                 "\"unimplemented_services\":[",
            (unsigned long long)g_seq, (unsigned long long)g_ipc_calls, g_nservices, g_nunimpl, g_nfns);
    for (int i = 0; i < g_nunimpl; i++) {
        if (i) fputc(',', out);
        json_str(out, g_unimpl[i]);
    }
    fputs("],\"deepest_stage\":", out);
    json_str(out, g_deepest >= 0 ? g_milestones[g_deepest] : "none");
    fputs(",\"last_ipc\":", out);
    if (g_last_ipc.set) {
        fputs("{\"service\":", out); json_str(out, g_last_ipc.service);
        fprintf(out, ",\"cmd\":%u,\"result\":\"0x%x\"}", g_last_ipc.cmd, g_last_ipc.result);
    } else fputs("null", out);
    fputs(",\"last_svc\":", out);
    if (g_last_svc.set) {
        fputs("{\"name\":", out); json_str(out, g_last_svc.name);
        fprintf(out, ",\"result\":\"0x%x\"}", g_last_svc.result);
    } else fputs("null", out);
    fputs(",\"last_guest_pc\":", out);
    if (g_last_pc.set) {
        fprintf(out, "{\"addr\":\"0x%llx\",\"symbol_or_offset\":", (unsigned long long)g_last_pc.addr);
        json_str(out, g_last_pc.symbol);
        fputc('}', out);
    } else fputs("null", out);
    fputs(",\"fault\":", out);
    if (g_fault.set) {
        fputs("{\"type\":", out); json_str(out, g_fault.type);
        fprintf(out, ",\"address\":\"0x%llx\",\"registers\":{", (unsigned long long)g_fault.addr);
        for (int i = 0; i < g_fault.nregs; i++) {
            if (i) fputc(',', out);
            fprintf(out, "\"x%d\":\"0x%llx\"", i, (unsigned long long)g_fault.regs[i]);
        }
        fputs("},\"code_context\":", out);
        json_str(out, g_fault.code);
        fputc('}', out);
    } else fputs("null", out);
    fputs(",\"events\":[", out);
    uint64_t first = g_seq > (uint64_t)g_cap ? g_seq - (uint64_t)g_cap : 0;
    for (uint64_t i = first; i < g_seq; i++) {
        if (i > first) fputc(',', out);
        dump_event(out, &g_ring[i % (uint64_t)g_cap]);
    }
    fputs("]}", out);
    pthread_mutex_unlock(&g_lock);
}

#define MAX_WAIT_PROF 256
typedef struct {
    char kind[24];
    uint64_t tag;
    uint64_t count;
    uint64_t total_ns;
    uint64_t max_ns;
} WaitProfEntry;
static WaitProfEntry g_wait_prof_entries[MAX_WAIT_PROF];
static int g_wait_prof_n;

void trace_wait_prof_record(const char *kind, uint64_t tag, uint64_t ns) {
    if (!kind) return;
    t_wait_ns += ns;
    if (!g_wait_prof) return;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < g_wait_prof_n; i++) {
        WaitProfEntry *e = &g_wait_prof_entries[i];
        if (e->tag == tag && !strcmp(e->kind, kind)) {
            e->count++;
            e->total_ns += ns;
            if (ns > e->max_ns) e->max_ns = ns;
            pthread_mutex_unlock(&g_lock);
            return;
        }
    }
    if (g_wait_prof_n < MAX_WAIT_PROF) {
        WaitProfEntry *e = &g_wait_prof_entries[g_wait_prof_n++];
        copy(e->kind, sizeof e->kind, kind);
        e->tag = tag;
        e->count = 1;
        e->total_ns = ns;
        e->max_ns = ns;
    }
    pthread_mutex_unlock(&g_lock);
}

uint64_t trace_frame_wait_ns_reset(void) {
    uint64_t v = t_wait_ns;
    t_wait_ns = 0;
    return v;
}

void trace_wait_ns_add(uint64_t ns) { t_wait_ns += ns; }

void trace_wait_prof_dump(FILE *out) {
    if (!out) return;
    if (!g_wait_prof && g_wait_prof_n == 0) return;
    pthread_mutex_lock(&g_lock);
    int n = g_wait_prof_n;
    WaitProfEntry sorted[MAX_WAIT_PROF];
    if (n > 0) memcpy(sorted, g_wait_prof_entries, (size_t)n * sizeof sorted[0]);
    pthread_mutex_unlock(&g_lock);
    for (int i = 0; i < n; i++) {
        for (int j = i + 1; j < n; j++) {
            if (sorted[j].total_ns > sorted[i].total_ns) {
                WaitProfEntry tmp = sorted[i];
                sorted[i] = sorted[j];
                sorted[j] = tmp;
            }
        }
    }
    fprintf(out, "[wait-prof] top %d blocking waits (of %d):\n", n < 10 ? n : 10, n);
    for (int i = 0; i < n && i < 10; i++) {
        WaitProfEntry *e = &sorted[i];
        fprintf(out, "  #%d %-16s tag=0x%llx count=%llu total=%.3f ms max=%.3f ms\n",
                i + 1, e->kind, (unsigned long long)e->tag, (unsigned long long)e->count,
                e->total_ns / 1e6, e->max_ns / 1e6);
    }
    fflush(out);
}

void trace_dump_to_path(void) {
    if (g_wait_prof) trace_wait_prof_dump(stderr);
    if (!g_enabled || !g_out_path[0]) return;
    pthread_mutex_lock(&g_dump_lock);
    FILE *f = fopen(g_out_path, "wb");
    if (f) {
        trace_dump_json(f);
        fclose(f);
    }
    pthread_mutex_unlock(&g_dump_lock);
}
#endif
