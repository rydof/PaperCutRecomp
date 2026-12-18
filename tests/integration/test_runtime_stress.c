#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "runtime/hle.h"
#include "runtime/ipc.h"
#include "runtime/kernel.h"
#include "runtime/nvn/nvn.h"
#include "runtime/romfs_image.h"
#include "runtime/services/hid.h"
#include "tests/harness/pc_test.h"

/* ------------------------------------------------------------------ stubs */
void rt_fatal_trace(void) { abort(); }
int plat_cpu_count(void) { return 4; }

uint64_t plat_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

void plat_sleep_until_ns(uint64_t t) {
    uint64_t now = plat_now_ns();
    if (t <= now) return;
    struct timespec ts = {
        .tv_sec = (time_t)(t / 1000000000ull),
        .tv_nsec = (long)(t % 1000000000ull),
    };
#ifdef __linux__
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) {}
#else
    uint64_t rem = t - now;
    struct timespec rel = {.tv_sec = (time_t)(rem / 1000000000ull), .tv_nsec = (long)(rem % 1000000000ull)};
    while (nanosleep(&rel, &rel) < 0 && errno == EINTR) {}
#endif
}

void plat_wait_until_ns(uint64_t t) { plat_sleep_until_ns(t); }
void plat_commit(uint64_t addr, uint64_t size) { (void)addr; (void)size; }
void plat_decommit(uint64_t addr, uint64_t size) { (void)addr; (void)size; }
void plat_thread_elevate(void) {}
void plat_print_backtrace(void) {}
int plat_protect(uint64_t addr, uint64_t size, int prot) { (void)addr; (void)size; (void)prot; return 0; }
const char *plat_symbol(uint64_t pc, uint64_t *offset) {
    (void)pc;
    if (offset) *offset = 0;
    return NULL;
}
void prof_thread_name(const char *name) { (void)name; }
void crash_handler_install(void) {}
void guest_call(Cpu *c, uint64_t addr) { ((void (*)(Cpu *))(uintptr_t)addr)(c); }
void backend_heap_set(uint64_t size) { (void)size; }
bool nvn_timeline(void) { return false; }
uint32_t vi_vsync_handle(void) { return 0; }
uint64_t g_program_id = 0;
Module g_modules[MAX_MODULES];
int g_nmodules = 0;
void watch_retarget(uint64_t lo, uint64_t hi) { (void)lo; (void)hi; }
uint64_t loader_find_symbol_in(const char *module, const char *name) { (void)module; (void)name; return 0; }
uint64_t loader_find_symbol(const char *name) { (void)name; return 0; }

/* Headless NVN backend/renderer stubs for runtime/nvn/cmdbuf.c */
static uint64_t g_sim_present_count = 0;
uint64_t renderer_present_count(void) { return g_sim_present_count; }
NvnTexture *nvn_texture_host(uint64_t guest) { (void)guest; return NULL; }
void nvn_sync_in_list(uint64_t guest) { (void)guest; }

extern Service *hid_service_new(void);

extern const HleImplEntry __start_hle_impls[] __attribute__((weak));
extern const HleImplEntry __stop_hle_impls[] __attribute__((weak));

static HostFn find_hle_fn(const char *name) {
    const HleImplEntry *start = __start_hle_impls;
    const HleImplEntry *stop = __stop_hle_impls;
    if (!start || !stop) return NULL;
    for (const HleImplEntry *p = start; p < stop; p++) {
        if (p->name && strcmp(p->name, name) == 0) return p->fn;
    }
    return NULL;
}

/* ------------------------------------------------------------------ 1. kernel thread storm */
static uint32_t g_ts_mutex = 0;
static uint32_t g_ts_cond = 0;
static _Atomic int g_ts_signal_ready = 0;
static _Atomic int g_ts_handoffs = 0;
static _Atomic int g_ts_child_ran = 0;
static _Atomic int g_ts_waiter_done = 0;
static _Atomic int g_ts_signaler_done = 0;
static _Alignas(16) uint8_t g_ts_child_stack[4096];

static void guest_mutex_lock(Cpu *c, uint32_t *m, uint32_t self) {
    for (;;) {
        uint32_t expected = 0;
        if (__atomic_compare_exchange_n(m, &expected, self, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
            return;
        }
        if ((expected & 0x40000000u) ||
            __atomic_compare_exchange_n(m, &expected, expected | 0x40000000u, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
            c->x[0] = expected & ~0x40000000u;
            c->x[1] = (uint64_t)(uintptr_t)m;
            c->x[2] = self;
            rt_svc(c, 0x1A, 0); /* ArbitrateLock */
            if ((__atomic_load_n(m, __ATOMIC_SEQ_CST) & ~0x40000000u) == self) return;
        }
    }
}

static void guest_mutex_unlock(Cpu *c, uint32_t *m, uint32_t self) {
    uint32_t expected = self;
    if (__atomic_compare_exchange_n(m, &expected, 0, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
        return;
    }
    c->x[0] = (uint64_t)(uintptr_t)m;
    rt_svc(c, 0x1B, 0); /* ArbitrateUnlock */
}

static void ts_child_entry(Cpu *c) {
    uint32_t self = kernel_current_thread_handle();
    for (int i = 0; i < 4; i++) {
        guest_mutex_lock(c, &g_ts_mutex, self);
        atomic_fetch_add(&g_ts_child_ran, 1);
        guest_mutex_unlock(c, &g_ts_mutex, self);
    }
    rt_svc(c, 0x0A, 0); /* ExitThread */
}

static void ts_waiter_entry(Cpu *c) {
    uint32_t self = kernel_current_thread_handle();
    guest_mutex_lock(c, &g_ts_mutex, self);
    while (!atomic_load(&g_ts_signal_ready)) {
        c->x[0] = (uint64_t)(uintptr_t)&g_ts_mutex;
        c->x[1] = (uint64_t)(uintptr_t)&g_ts_cond;
        c->x[2] = self;
        c->x[3] = (uint64_t)-1;
        rt_svc(c, 0x1C, 0); /* WaitProcessWideKey */
    }
    atomic_fetch_add(&g_ts_handoffs, 1);
    guest_mutex_unlock(c, &g_ts_mutex, self);

    /* Spawn child via svcCreateThread + svcStartThread, join via WaitSynchronization, close handle. */
    c->x[1] = (uint64_t)(uintptr_t)ts_child_entry;
    c->x[2] = 0;
    c->x[3] = (uint64_t)(uintptr_t)(g_ts_child_stack + sizeof g_ts_child_stack);
    c->x[4] = 40;
    c->x[5] = 0;
    rt_svc(c, 0x08, 0); /* CreateThread */
    if (c->x[0] == 0) {
        uint32_t child_h = (uint32_t)c->x[1];
        c->x[0] = child_h;
        rt_svc(c, 0x09, 0); /* StartThread */

        uint32_t handles[1] = {child_h};
        c->x[1] = (uint64_t)(uintptr_t)handles;
        c->x[2] = 1;
        c->x[3] = (uint64_t)-1;
        rt_svc(c, 0x18, 0); /* WaitSynchronization */

        c->x[0] = child_h;
        rt_svc(c, 0x16, 0); /* CloseHandle */
    }

    /* Exercise event create + close handle reuse inside guest thread. */
    rt_svc(c, 0x45, 0); /* CreateEvent */
    if (c->x[0] == 0) {
        uint32_t w = (uint32_t)c->x[1];
        uint32_t r = (uint32_t)c->x[2];
        c->x[0] = w;
        rt_svc(c, 0x16, 0);
        c->x[0] = r;
        rt_svc(c, 0x16, 0);
    }

    atomic_store(&g_ts_waiter_done, 1);
    rt_svc(c, 0x0A, 0); /* ExitThread */
}

static void ts_signaler_entry(Cpu *c) {
    uint32_t self = kernel_current_thread_handle();
    guest_mutex_lock(c, &g_ts_mutex, self);
    atomic_store(&g_ts_signal_ready, 1);
    if (__atomic_load_n(&g_ts_cond, __ATOMIC_SEQ_CST) != 0) {
        c->x[0] = (uint64_t)(uintptr_t)&g_ts_cond;
        c->x[1] = 1;
        rt_svc(c, 0x1D, 0); /* SignalProcessWideKey */
    }
    guest_mutex_unlock(c, &g_ts_mutex, self);
    atomic_store(&g_ts_signaler_done, 1);
    rt_svc(c, 0x0A, 0); /* ExitThread */
}

PC_TEST_FORK(integration, kernel_thread_storm) {
    setenv("PAPERCUT_THREAD_STACK_MB", "1", 1);
#ifdef MAP_FIXED_NOREPLACE
    int map_flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE;
#else
    int map_flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE;
#endif
    void *tls = mmap((void *)(uintptr_t)TLS_BASE, TLS_SIZE, PROT_READ | PROT_WRITE, map_flags, -1, 0);
    PC_ASSERT(tls == (void *)(uintptr_t)TLS_BASE, "mmap TLS_BASE for kernel thread TLS slots");

    for (int cycle = 0; cycle < 32; cycle++) {
        kernel_reset();

        KObject probe_ev = {.type = KOBJ_EVENT};
        uint32_t probe_h = kernel_new_handle(&probe_ev);
        PC_EQ_HEX(probe_h, 0x101u, "first handle after kernel_reset must be 0x101 (no leaks)");
        kernel_reset();

        g_ts_mutex = 0;
        g_ts_cond = 0;
        atomic_store(&g_ts_signal_ready, 0);
        atomic_store(&g_ts_handoffs, 0);
        atomic_store(&g_ts_child_ran, 0);
        atomic_store(&g_ts_waiter_done, 0);
        atomic_store(&g_ts_signaler_done, 0);

        KThread *waiter = kernel_create_main_thread((uint64_t)(uintptr_t)ts_waiter_entry, 0x10000, 36);
        KThread *signaler = kernel_create_main_thread((uint64_t)(uintptr_t)ts_signaler_entry, 0x10000, 44);
        PC_ASSERT(waiter != NULL && signaler != NULL, "threads allocated");
        uint32_t wh = waiter->handle;
        uint32_t sh = signaler->handle;

        kernel_run_main(waiter, 0, 0, 0, 0, 0);

        if ((cycle % 2) == 0) {
            bool parked = false;
            for (int w = 0; w < 2000; w++) {
                klock();
                parked = (waiter->wait_kind == WAIT_CONDVAR) || atomic_load(&g_ts_waiter_done);
                kunlock();
                if (parked) break;
                usleep(200);
            }
            PC_ASSERT(parked, "waiter failed to park on condvar");
        }

        kernel_run_main(signaler, 0, 0, 0, 0, 0);

        bool done = false;
        for (int w = 0; w < 5000; w++) {
            if (atomic_load(&g_ts_waiter_done) && atomic_load(&g_ts_signaler_done)) {
                done = true;
                break;
            }
            usleep(200);
        }
        PC_ASSERT(done, "kernel thread storm cycle deadlocked");

        kernel_stop_threads(NULL);
        kernel_reset();

        PC_EQ_INT(atomic_load(&g_ts_handoffs), 1, "condvar handoff must complete once per cycle");
        PC_EQ_INT(atomic_load(&g_ts_child_ran), 4, "child thread mutex loop must complete 4 times");
        PC_EQ_INT((int)g_ts_mutex, 0, "mutex must be unlocked at end of cycle");
        PC_ASSERT(handle_get(wh) == NULL && handle_get(sh) == NULL, "handles cleared by kernel_reset");
    }

    munmap(tls, TLS_SIZE);
}

/* ------------------------------------------------------------------ 2. IPC domain churn */
typedef struct {
    int created;
    int closed;
} DomTracker;

static void dom_sub_on_close(Service *s) {
    DomTracker *tr = (DomTracker *)s->state;
    tr->closed++;
    free((void *)s->name);
    free(s);
}

static void dom_sub_handler(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    resp->result = 0;
    OUT(uint32_t, 0) = req->cmd;
    resp_size(resp, 4);
}

static void dom_root_on_close(Service *s) {
    DomTracker *tr = (DomTracker *)s->state;
    tr->closed++;
}

static void dom_uaf_on_close(Service *s) {
    int *freed = (int *)s->state;
    *freed = 1;
    free((void *)s->name);
    free(s);
}

static void dom_root_handler(Service *s, IpcReq *req, IpcResp *resp) {
    DomTracker *tr = (DomTracker *)s->state;
    if (req->cmd == 1) {
        tr->created++;
        Service *sub = service_new("domsub", dom_sub_handler, tr);
        sub->on_close = dom_sub_on_close;
        ipc_return_object(resp, sub);
    }
    resp->result = 0;
}

static void ipc_build_cmif_req(uint32_t *msg, uint32_t type, uint32_t cmd,
                               const void *data, uint32_t data_len,
                               bool domain, uint8_t dcmd, uint32_t dobj) {
    memset(msg, 0, 0x100);
    uint32_t sfci_words = 4 + (data_len + 3) / 4;
    uint32_t payload_words = sfci_words + (domain ? 4 : 0);
    uint32_t raw_words = payload_words + 4; /* includes alignment padding */

    msg[0] = type;
    msg[1] = raw_words;

    /* msg is 16-byte aligned, so msg+2 is at +8, aligned -> msg+4 (+0x10). */
    uint8_t *payload = (uint8_t *)(msg + 4);
    if (domain) {
        payload[0] = dcmd;
        payload[1] = 0;
        uint16_t dsize = (uint16_t)(sfci_words * 4);
        memcpy(payload + 2, &dsize, sizeof dsize);
        memcpy(payload + 4, &dobj, sizeof dobj);
        payload += 16;
    }
    if (!domain || dcmd != 2) {
        memcpy(payload, "SFCI", 4);
        memcpy(payload + 8, &cmd, sizeof cmd);
        if (data && data_len > 0) memcpy(payload + 16, data, data_len);
    }
}

static uint32_t ipc_read_sfco_result(const uint32_t *msg, bool domain, uint32_t *out_word, uint32_t *out_dom_id) {
    const uint32_t *out = msg + 4;
    if (domain) {
        uint32_t ndom = out[0];
        out += 4;
        if (out_dom_id) *out_dom_id = ndom > 0 ? out[4 + 0] : 0;
    }
    if (out_word) *out_word = out[4];
    return out[2];
}

PC_TEST_FORK(integration, ipc_domain_churn) {
    kernel_reset();
    _Alignas(16) uint32_t msg[64];
    Cpu cpu = {0};
    cpu.tpidrro = (uint64_t)(uintptr_t)msg;

    DomTracker tr = {0};
    Service *root_svc = service_new("domroot", dom_root_handler, &tr);
    root_svc->on_close = dom_root_on_close;
    tr.created++;

    IpcResp fake_resp = {0};
    ipc_return_object(&fake_resp, root_svc);

    /* Connect to sm: just to verify named port lookup, then open session directly for root_svc. */
    uint32_t sm_h = ipc_connect_named_port("sm:");
    PC_ASSERT(sm_h != 0, "sm: named port must connect");

    KSession *sess = calloc(1, sizeof *sess);
    sess->obj.type = KOBJ_SESSION;
    sess->svc = root_svc;
    root_svc->refs = 1;
    uint32_t sess_h = kernel_new_handle(&sess->obj);
    PC_ASSERT(sess_h != 0, "session handle must allocate");

    /* Convert session to domain (control type=5, cmd=0). */
    ipc_build_cmif_req(msg, 5, 0, NULL, 0, false, 0, 0);
    PC_EQ_INT(ipc_handle_request(&cpu, sess_h), 0, "ConvertCurrentObjectToDomain succeeds");
    uint32_t root_id = 0;
    PC_EQ_INT((int)ipc_read_sfco_result(msg, false, &root_id, NULL), 0, "ConvertCurrentObjectToDomain SFCO ok");
    PC_EQ_INT((int)root_id, 1, "root domain object id must be 1");
    PC_ASSERT(sess->domain != NULL, "session must now have a domain");

    /* Wave 1: allocate 200 domain objects (slots 2..201). */
    uint32_t ids[200] = {0};
    for (int i = 0; i < 200; i++) {
        ipc_build_cmif_req(msg, 4, 1, NULL, 0, true, 1, root_id);
        PC_EQ_INT(ipc_handle_request(&cpu, sess_h), 0, "alloc domain obj wave 1");
        uint32_t new_id = 0;
        PC_EQ_INT((int)ipc_read_sfco_result(msg, true, NULL, &new_id), 0, "alloc domain obj sfco ok");
        PC_ASSERT(new_id >= 2 && new_id < 256, "domain id in valid range");
        PC_ASSERT(sess->domain->objs[new_id] != NULL, "domain slot populated");
        PC_EQ_INT(sess->domain->objs[new_id]->refs, 1, "domain object refcount starts at 1");
        ids[i] = new_id;
    }
    PC_EQ_INT(tr.created, 201, "1 root + 200 sub objects created");
    PC_EQ_INT(tr.closed, 0, "no objects closed yet");

    /* Close first 100 objects -> frees 100 slots. */
    for (int i = 0; i < 100; i++) {
        ipc_build_cmif_req(msg, 4, 0, NULL, 0, true, 2, ids[i]);
        PC_EQ_INT(ipc_handle_request(&cpu, sess_h), 0, "close domain obj");
        PC_ASSERT(sess->domain->objs[ids[i]] == NULL, "closed domain slot cleared");
        ids[i] = 0;
    }
    PC_EQ_INT(tr.closed, 100, "100 sub objects closed and on_close invoked");

    /* Wave 2: allocate 100 more objects -> cumulative 300 (>256!), must reuse slots 2..101. */
    for (int i = 0; i < 100; i++) {
        ipc_build_cmif_req(msg, 4, 1, NULL, 0, true, 1, root_id);
        PC_EQ_INT(ipc_handle_request(&cpu, sess_h), 0, "alloc domain obj wave 2");
        uint32_t new_id = 0;
        PC_EQ_INT((int)ipc_read_sfco_result(msg, true, NULL, &new_id), 0, "alloc wave 2 sfco ok");
        PC_ASSERT(new_id >= 2 && new_id < 256, "reused domain slot stays below 256 limit");
        ids[i] = new_id;
    }
    PC_EQ_INT(tr.created, 301, "1 root + 300 sub objects created across waves");

    /* Close all 200 active sub-objects. */
    for (int i = 0; i < 200; i++) {
        ipc_build_cmif_req(msg, 4, 0, NULL, 0, true, 2, ids[i]);
        PC_EQ_INT(ipc_handle_request(&cpu, sess_h), 0, "close remaining domain obj");
        PC_ASSERT(sess->domain->objs[ids[i]] == NULL, "domain slot cleared");
    }
    PC_EQ_INT(tr.closed, 300, "all 300 sub objects closed with balanced refcounts");

    /* Wave 3: another 100 alloc + close cycle to confirm continued reuse stability. */
    for (int i = 0; i < 100; i++) {
        ipc_build_cmif_req(msg, 4, 1, NULL, 0, true, 1, root_id);
        PC_EQ_INT(ipc_handle_request(&cpu, sess_h), 0, "alloc wave 3");
        uint32_t new_id = 0;
        ipc_read_sfco_result(msg, true, NULL, &new_id);
        PC_ASSERT(new_id >= 2 && new_id < 256, "wave 3 id valid");
        ipc_build_cmif_req(msg, 4, 0, NULL, 0, true, 2, new_id);
        PC_EQ_INT(ipc_handle_request(&cpu, sess_h), 0, "close wave 3");
    }
    PC_EQ_INT(tr.created, 401, "total 401 created");
    PC_EQ_INT(tr.closed, 400, "all 400 sub objects closed");

    /* Close root domain object (id=1) and then session handle. */
    ipc_build_cmif_req(msg, 4, 0, NULL, 0, true, 2, root_id);
    PC_EQ_INT(ipc_handle_request(&cpu, sess_h), 0, "close root domain obj");
    PC_EQ_INT(tr.closed, 401, "root service on_close invoked when refcount reaches 0");

    ipc_build_cmif_req(msg, 2, 0, NULL, 0, false, 0, 0);
    PC_EQ_INT(ipc_handle_request(&cpu, sess_h), 0, "close domain session");

    ipc_build_cmif_req(msg, 2, 0, NULL, 0, false, 0, 0);
    PC_EQ_INT(ipc_handle_request(&cpu, sm_h), 0, "close sm session");

    free((void *)root_svc->name);
    free(root_svc);
    free(sess->domain);
    free(sess);
    kernel_reset();
}

PC_XFAIL(integration, ipc_close_root_domain_uaf, "BUG-INT-003",
         "ipc.c leaves sess->svc dangling after domain root on_close frees Service") {
    kernel_reset();
    _Alignas(16) uint32_t msg[64];
    Cpu cpu = {0};
    cpu.tpidrro = (uint64_t)(uintptr_t)msg;

    int svc_freed = 0;
    Service *svc = service_new("domuaf", dom_sub_handler, &svc_freed);
    svc->on_close = dom_uaf_on_close;

    KSession *sess = calloc(1, sizeof *sess);
    sess->obj.type = KOBJ_SESSION;
    sess->svc = svc;
    svc->refs = 1;
    uint32_t sess_h = kernel_new_handle(&sess->obj);

    ipc_build_cmif_req(msg, 5, 0, NULL, 0, false, 0, 0);
    PC_EQ_INT(ipc_handle_request(&cpu, sess_h), 0, "ConvertCurrentObjectToDomain");

    ipc_build_cmif_req(msg, 4, 0, NULL, 0, true, 2, 1);
    PC_EQ_INT(ipc_handle_request(&cpu, sess_h), 0, "close root domain obj 1");

    PC_ASSERT(sess->svc == NULL || !svc_freed,
              "sess->svc must not dangle after domain root on_close frees Service");
}

/* ------------------------------------------------------------------ 3. NVN cmdbuf churn */
static size_t current_heap_used(void) {
#if defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 33))
    struct mallinfo2 mi = mallinfo2();
    return mi.uordblks;
#else
    return 0;
#endif
}

PC_TEST_FORK(integration, nvn_cmdbuf_churn) {
    HostFn cb_init = find_hle_fn("nvnCommandBufferInitialize");
    HostFn cb_finalize = find_hle_fn("nvnCommandBufferFinalize");
    HostFn cb_add_mem = find_hle_fn("nvnCommandBufferAddCommandMemory");
    HostFn cb_begin = find_hle_fn("nvnCommandBufferBeginRecording");
    HostFn cb_end = find_hle_fn("nvnCommandBufferEndRecording");
    HostFn cb_is_rec = find_hle_fn("nvnCommandBufferIsRecording");
    HostFn cb_set_vp = find_hle_fn("nvnCommandBufferSetViewport");
    HostFn cb_clear = find_hle_fn("nvnCommandBufferClearColor");
    HostFn cb_draw = find_hle_fn("nvnCommandBufferDrawArrays");
    HostFn cb_bind_prog = find_hle_fn("nvnCommandBufferBindProgram");
    HostFn cb_used = find_hle_fn("nvnCommandBufferGetCommandMemoryUsed");

    PC_ASSERT(cb_init && cb_finalize && cb_add_mem && cb_begin && cb_end && cb_is_rec &&
                  cb_set_vp && cb_clear && cb_draw && cb_bind_prog && cb_used,
              "NVN command buffer HLE functions registered");

    const uint64_t pool_bytes = 256u * 1024u;
    uint8_t *pool_mem = calloc(1, pool_bytes);
    PC_ASSERT(pool_mem != NULL, "allocate guest command memory pool");

    struct {
        uint64_t host_ptr;
        NvnPool pool;
    } fake_pool = {0};
    fake_pool.pool.storage = (uint64_t)(uintptr_t)pool_mem;
    fake_pool.pool.size = pool_bytes;
    fake_pool.host_ptr = (uint64_t)(uintptr_t)&fake_pool.pool;

    float clear_rgba[4] = {0.25f, 0.5f, 0.75f, 1.0f};
    g_sim_present_count = 0;

    size_t warmup_heap = 0;
    for (int frame = 0; frame < 10; frame++) {
        g_sim_present_count = (uint64_t)frame;
        g_opt_cb_unlink = (frame & 1); /* exercise both O(1) and linear unlink paths */

        for (int iter = 0; iter < 50; iter++) {
            uint64_t guest_cb[4] = {0};
            Cpu c = {0};
            c.x[0] = (uint64_t)(uintptr_t)guest_cb;
            cb_init(&c);
            PC_EQ_U64(c.x[0], 1, "nvnCommandBufferInitialize returns 1");
            PC_ASSERT(guest_cb[0] != 0, "guest cmdbuf stores host pointer");

            /* Reuse overlapping 4 KiB windows so old shadows get killed and enter graveyard. */
            uint64_t off = (uint64_t)((iter % 8) * 2048u);
            c = (Cpu){0};
            c.x[0] = (uint64_t)(uintptr_t)guest_cb;
            c.x[1] = (uint64_t)(uintptr_t)&fake_pool.host_ptr;
            c.x[2] = off;
            c.x[3] = 4096u;
            cb_add_mem(&c);

            c = (Cpu){0};
            c.x[0] = (uint64_t)(uintptr_t)guest_cb;
            cb_begin(&c);

            c = (Cpu){0};
            c.x[0] = (uint64_t)(uintptr_t)guest_cb;
            cb_is_rec(&c);
            PC_EQ_U64(c.x[0], 1, "recording active after BeginRecording");

            /* Record enough commands to span multiple shadow blocks (first block is 0x200). */
            for (int d = 0; d < 12; d++) {
                c = (Cpu){0};
                c.x[0] = (uint64_t)(uintptr_t)guest_cb;
                c.x[1] = 0;
                c.x[2] = 0;
                c.x[3] = 1280;
                c.x[4] = 720;
                cb_set_vp(&c);

                c = (Cpu){0};
                c.x[0] = (uint64_t)(uintptr_t)guest_cb;
                c.x[1] = 0;
                c.x[2] = (uint64_t)(uintptr_t)clear_rgba;
                c.x[3] = 0xFu;
                cb_clear(&c);

                c = (Cpu){0};
                c.x[0] = (uint64_t)(uintptr_t)guest_cb;
                c.x[1] = 0;
                c.x[2] = 0x3Fu;
                cb_bind_prog(&c);

                c = (Cpu){0};
                c.x[0] = (uint64_t)(uintptr_t)guest_cb;
                c.x[1] = 4;
                c.x[2] = 0;
                c.x[3] = 3;
                cb_draw(&c);
            }

            c = (Cpu){0};
            c.x[0] = (uint64_t)(uintptr_t)guest_cb;
            cb_used(&c);
            PC_ASSERT(c.x[0] > 0, "command memory accounting advanced");

            c = (Cpu){0};
            c.x[0] = (uint64_t)(uintptr_t)guest_cb;
            cb_end(&c);
            PC_ASSERT(c.x[0] != 0, "EndRecording returns non-null handle");

            c = (Cpu){0};
            c.x[0] = (uint64_t)(uintptr_t)guest_cb;
            cb_finalize(&c);
            PC_EQ_U64(guest_cb[0], 0, "Finalize clears guest cmdbuf pointer");
        }

        if (frame % 3 == 2) {
            cmdbuf_pool_gone(fake_pool.pool.storage, fake_pool.pool.storage + pool_bytes);
        }
        if (frame == 4) {
            warmup_heap = current_heap_used();
        }
    }

    size_t end_heap = current_heap_used();
    if (warmup_heap > 0 && end_heap > warmup_heap) {
        size_t growth = end_heap - warmup_heap;
        PC_ASSERT(growth < (2u << 20), "graveyard reclamation failed to bound cmdbuf heap growth");
    }

    cmdbuf_pool_gone(fake_pool.pool.storage, fake_pool.pool.storage + pool_bytes);
    free(pool_mem);
}

/* ------------------------------------------------------------------ 4. HID shmem concurrency */
#define HID_NPAD_BASE       0x9a00u
#define HID_NPAD_LIFO_OFF   0x28u
#define HID_NPAD_ENTRY_SZ   0x30u
#define HID_NPAD_LIFO_CNT   17u

typedef struct {
    uint8_t *shmem;
    _Atomic int writer_done;
    _Atomic uint64_t reads_ok;
    _Atomic int error_flag;
    char error_msg[128];
} HidStressCtx;

static void *hid_reader_thread(void *arg) {
    HidStressCtx *ctx = (HidStressCtx *)arg;
    uint8_t *lifo = ctx->shmem + HID_NPAD_BASE + HID_NPAD_LIFO_OFF;
    uint64_t prev_sample = 0;

    while (!atomic_load(&ctx->writer_done) || atomic_load(&ctx->reads_ok) < 64) {
        uint64_t tail = __atomic_load_n((uint64_t *)(lifo + 0x10), __ATOMIC_ACQUIRE);
        if (tail >= HID_NPAD_LIFO_CNT) {
            snprintf(ctx->error_msg, sizeof ctx->error_msg, "invalid LIFO tail %llu", (unsigned long long)tail);
            atomic_store(&ctx->error_flag, 1);
            return NULL;
        }
        uint8_t *e = lifo + 0x20 + (size_t)tail * HID_NPAD_ENTRY_SZ;

        uint64_t s0_a = __atomic_load_n((uint64_t *)(e + 0x00), __ATOMIC_ACQUIRE);
        uint64_t s1 = 0, buttons = 0, stick_l = 0;
        memcpy(&s1, e + 0x08, 8);
        memcpy(&buttons, e + 0x10, 8);
        memcpy(&stick_l, e + 0x18, 8);
        uint64_t s0_b = __atomic_load_n((uint64_t *)(e + 0x00), __ATOMIC_ACQUIRE);

        if (s0_a == 0 || s0_a != s0_b) {
            /* Writer wrapped around and is updating this exact slot; retry. */
            if (atomic_load(&ctx->writer_done)) {
                /* Wait briefly once writer finished; if still inconsistent it's a real bug. */
                sched_yield();
                s0_a = __atomic_load_n((uint64_t *)(e + 0x00), __ATOMIC_ACQUIRE);
                memcpy(&s1, e + 0x08, 8);
                s0_b = __atomic_load_n((uint64_t *)(e + 0x00), __ATOMIC_ACQUIRE);
                if (s0_a == 0 || s0_a != s0_b || s0_a != s1) {
                    snprintf(ctx->error_msg, sizeof ctx->error_msg, "settled LIFO entry torn s0=%llu/%llu s1=%llu",
                             (unsigned long long)s0_a, (unsigned long long)s0_b, (unsigned long long)s1);
                    atomic_store(&ctx->error_flag, 1);
                    return NULL;
                }
            }
            continue;
        }

        if (s0_a != s1) {
            snprintf(ctx->error_msg, sizeof ctx->error_msg, "LIFO s0=%llu != s1=%llu",
                     (unsigned long long)s0_a, (unsigned long long)s1);
            atomic_store(&ctx->error_flag, 1);
            return NULL;
        }
        if (s0_a < prev_sample) {
            snprintf(ctx->error_msg, sizeof ctx->error_msg, "non-monotonic sample %llu < %llu",
                     (unsigned long long)s0_a, (unsigned long long)prev_sample);
            atomic_store(&ctx->error_flag, 1);
            return NULL;
        }

        int32_t lx = (int32_t)(uint32_t)(stick_l & 0xFFFFFFFFu);
        int32_t ly = (int32_t)(uint32_t)(stick_l >> 32);
        if (ly != -lx) {
            snprintf(ctx->error_msg, sizeof ctx->error_msg, "torn stick state lx=%d ly=%d", lx, ly);
            atomic_store(&ctx->error_flag, 1);
            return NULL;
        }
        (void)buttons;
        prev_sample = s0_a;
        atomic_fetch_add(&ctx->reads_ok, 1);
    }
    return NULL;
}

PC_TEST_FORK(integration, hid_shmem_concurrency) {
    unsetenv("PAPERCUT_HID_SCRIPT");
    unsetenv("PAPERCUT_HID_INJECT");
    unsetenv("PAPERCUT_HID_READ_WATCH");
    unsetenv("PAPERCUT_HID_STYLE");

    kernel_reset();
    Service *hid = hid_service_new();
    PC_ASSERT(hid != NULL, "hid service created");

    IpcReq req = {.cmd = 0};
    IpcResp resp = {0};
    hid->handler(hid, &req, &resp);
    PC_EQ_INT((int)resp.result, 0, "GetAppletResource succeeds");
    PC_EQ_INT(resp.nobjects, 1, "GetAppletResource returns 1 object");
    Service *applet = resp.objects[0];

    req = (IpcReq){.cmd = 0};
    resp = (IpcResp){0};
    applet->handler(applet, &req, &resp);
    PC_EQ_INT((int)resp.result, 0, "GetSharedMemoryHandle succeeds");
    PC_EQ_INT(resp.ncopy, 1, "GetSharedMemoryHandle returns 1 copy handle");

    KObject *shm_obj = handle_get(resp.copy_handles[0]);
    PC_ASSERT(shm_obj && shm_obj->type == KOBJ_SHMEM, "shared memory handle resolves to KSharedMem");
    KSharedMem *shm = (KSharedMem *)shm_obj;

    uint8_t *shmem_buf = calloc(1, 0x40000u);
    PC_ASSERT(shmem_buf != NULL, "allocate 256 KiB HID shmem buffer");
    shm->guest_addr = (uint64_t)(uintptr_t)shmem_buf;
    PC_ASSERT(shm->on_map != NULL, "HID shmem has on_map callback");
    shm->on_map(shm);

    HidStressCtx ctx = {
        .shmem = shmem_buf,
        .writer_done = 0,
        .reads_ok = 0,
        .error_flag = 0,
    };

    pthread_t reader;
    PC_EQ_INT(pthread_create(&reader, NULL, hid_reader_thread, &ctx), 0, "spawn HID reader thread");

    const uint64_t frames = 6000;
    for (uint64_t f = 1; f <= frames; f++) {
        uint64_t btns = (f & 1u) ? HID_BTN_A : HID_BTN_B;
        int32_t lx = (int32_t)((f % 1000u) * 16u);
        int32_t ly = -lx;
        hid_host_set_state(0, btns, lx, ly, 0, 0);
        input_frame(f);
    }
    atomic_store(&ctx.writer_done, 1);
    pthread_join(reader, NULL);

    PC_EQ_INT(atomic_load(&ctx.error_flag), 0, ctx.error_msg[0] ? ctx.error_msg : "reader encountered error");
    PC_ASSERT(atomic_load(&ctx.reads_ok) >= 64, "reader observed sufficient consistent snapshots");

    /* Verify final LIFO ring state across all 17 slots after writer quiesces. */
    uint8_t *lifo = shmem_buf + HID_NPAD_BASE + HID_NPAD_LIFO_OFF;
    uint64_t bufcount = 0, tail = 0, count = 0;
    memcpy(&bufcount, lifo + 0x08, 8);
    memcpy(&tail, lifo + 0x10, 8);
    memcpy(&count, lifo + 0x18, 8);
    PC_EQ_U64(bufcount, HID_NPAD_LIFO_CNT, "LIFO buffer count is 17");
    PC_EQ_U64(count, HID_NPAD_LIFO_CNT, "LIFO count saturated at 17");
    PC_ASSERT(tail < HID_NPAD_LIFO_CNT, "LIFO tail in range");

    uint64_t tail_sample = 0;
    memcpy(&tail_sample, lifo + 0x20 + (size_t)tail * HID_NPAD_ENTRY_SZ, 8);
    PC_EQ_U64(tail_sample, frames + 1u, "final tail sample equals initial map + frames");

    for (uint64_t age = 0; age < HID_NPAD_LIFO_CNT; age++) {
        uint64_t idx = (tail + HID_NPAD_LIFO_CNT - age) % HID_NPAD_LIFO_CNT;
        uint8_t *e = lifo + 0x20 + (size_t)idx * HID_NPAD_ENTRY_SZ;
        uint64_t s0 = 0, s1 = 0;
        memcpy(&s0, e + 0x00, 8);
        memcpy(&s1, e + 0x08, 8);
        PC_EQ_U64(s0, s1, "settled LIFO entry s0 == s1");
        PC_EQ_U64(s0, tail_sample - age, "LIFO entry sample sequence contiguous");
    }

    free(shmem_buf);
    free((void *)applet->name);
    free(applet);
    free((void *)hid->name);
    free(hid);
    kernel_reset();
}

/* ------------------------------------------------------------------ 5. RomFS FD leak stress */
static int count_open_fds(void) {
#ifdef __linux__
    DIR *d = opendir("/proc/self/fd");
    if (!d) return -1;
    int count = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        count++;
    }
    closedir(d);
    return count;
#else
    return 0;
#endif
}

static void remove_tree_recursive(const char *path) {
    DIR *d = opendir(path);
    if (!d) {
        unlink(path);
        return;
    }
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        char child[1024];
        snprintf(child, sizeof child, "%s/%s", path, ent->d_name);
        struct stat st;
        if (lstat(child, &st) == 0 && S_ISDIR(st.st_mode)) {
            remove_tree_recursive(child);
        } else {
            unlink(child);
        }
    }
    closedir(d);
    rmdir(path);
}

PC_TEST_FORK(integration, romfs_fd_leak_stress) {
    const char *tmp_base = getenv("TMPDIR");
    if (!tmp_base || !*tmp_base) tmp_base = "/tmp";
    char root[512];
    snprintf(root, sizeof root, "%s/pc_romfs_fd_XXXXXX", tmp_base);
    PC_ASSERT(mkdtemp(root) != NULL, "mkdtemp synthetic RomFS root");

    /* Build a 50-file synthetic tree (5 subdirs x 10 files). */
    for (int d = 0; d < 5; d++) {
        char dir_path[640];
        snprintf(dir_path, sizeof dir_path, "%s/sub_%d", root, d);
        if (mkdir(dir_path, 0755) != 0) {
            remove_tree_recursive(root);
            PC_ASSERT(false, "mkdir synthetic RomFS subdir");
        }
        for (int f = 0; f < 10; f++) {
            char file_path[768];
            snprintf(file_path, sizeof file_path, "%s/file_%02d.bin", dir_path, f);
            size_t len = 128u + (size_t)((d * 10 + f) * 17u);
            uint8_t buf[1024];
            for (size_t k = 0; k < len; k++) buf[k] = (uint8_t)((d * 31 + f * 7 + (int)k) & 0xFF);
            int fd = open(file_path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
            if (fd < 0) {
                remove_tree_recursive(root);
                PC_ASSERT(false, "create synthetic RomFS file");
            }
            ssize_t w = write(fd, buf, len);
            close(fd);
            if (w != (ssize_t)len) {
                remove_tree_recursive(root);
                PC_ASSERT(false, "write synthetic RomFS file");
            }
        }
    }

    int fd_before = count_open_fds();
    PC_ASSERT(fd_before >= 0, "count /proc/self/fd before");

    bool all_ok = true;
    char fail_hint[128] = {0};

    /* Also verify error path does not leak FDs. */
    char err[256] = {0};
    RomfsImage *bad = romfs_image_open("/nonexistent_romfs_stress_dir", err, sizeof err);
    if (bad != NULL) {
        romfs_image_close(bad);
        all_ok = false;
        snprintf(fail_hint, sizeof fail_hint, "nonexistent romfs dir unexpectedly opened");
    }

    for (int iter = 0; iter < 15 && all_ok; iter++) {
        RomfsImage *img = romfs_image_open(root, err, sizeof err);
        if (!img) {
            all_ok = false;
            snprintf(fail_hint, sizeof fail_hint, "romfs_image_open failed: %.80s", err);
            break;
        }
        uint64_t sz = romfs_image_size(img);
        if (sz <= 0x200) {
            romfs_image_close(img);
            all_ok = false;
            snprintf(fail_hint, sizeof fail_hint, "romfs size too small");
            break;
        }

        uint8_t hdr[0x50] = {0};
        if (romfs_image_pread(img, hdr, sizeof hdr, 0) != (ssize_t)sizeof hdr) {
            romfs_image_close(img);
            all_ok = false;
            snprintf(fail_hint, sizeof fail_hint, "header pread failed");
            break;
        }
        uint64_t magic = 0;
        memcpy(&magic, hdr, sizeof magic);
        if (magic != 0x50) {
            romfs_image_close(img);
            all_ok = false;
            snprintf(fail_hint, sizeof fail_hint, "header magic mismatch");
            break;
        }

        /* Read entire image in 2048-byte slices spanning multiple files + tables. */
        uint8_t chunk[2048];
        for (uint64_t off = 0; off < sz; off += sizeof chunk) {
            uint64_t n = sz - off < sizeof chunk ? sz - off : sizeof chunk;
            if (romfs_image_pread(img, chunk, n, off) != (ssize_t)n) {
                all_ok = false;
                snprintf(fail_hint, sizeof fail_hint, "slice pread failed at %llu", (unsigned long long)off);
                break;
            }
        }
        romfs_image_close(img);
    }

    remove_tree_recursive(root);

    int fd_after = count_open_fds();
    PC_ASSERT(all_ok, fail_hint[0] ? fail_hint : "romfs stress failed");
    PC_EQ_INT(fd_after, fd_before, "RomfsImage open/pread/close must not leak file descriptors");
}

PC_MAIN()
