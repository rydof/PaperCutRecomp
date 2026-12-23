#if !defined(_POSIX_C_SOURCE) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "runtime/kernel.h"
#include "runtime/ksync.h"
#include "runtime/rt.h"
#include "tests/harness/pc_test.h"

// (kernel.c refers to it weakly, which the macOS linker still wants defined)
const char *loader_symbol_at(uint64_t addr, uint64_t *offset) { (void)addr; (void)offset; return NULL; }

/* Horizon SVC result codes (mirrored from runtime/kernel.c) */
#define R_OK_SVC          0x0000u
#define R_OUT_OF_RESOURCE 0xD001u
#define R_INVALID_HANDLE  0xE401u
#define R_TIMEOUT         0xEA01u
#define R_CANCELLED       0xEC01u
#define R_INVALID_ENUM    0xF001u
#define R_INVALID_STATE   0xFA01u
#define R_INVALID_ADDRESS 0xCC01u
#define PSEUDO_THREAD     0xFFFF8000u

/* Minimal stubs required by runtime/kernel.c & runtime/ksync.c */
void rt_fatal_trace(void) { abort(); }
int plat_cpu_count(void) { return 8; }

uint64_t plat_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

void plat_sleep_until_ns(uint64_t t) {
    uint64_t now = plat_now_ns();
    if (now >= t) return;
    uint64_t diff = t - now;
    struct timespec ts = {.tv_sec = (time_t)(diff / 1000000000ull),
                          .tv_nsec = (long)(diff % 1000000000ull)};
    nanosleep(&ts, NULL);
}

void plat_wait_until_ns(uint64_t t) { plat_sleep_until_ns(t); }
void plat_commit(uint64_t addr, uint64_t size) { (void)addr; (void)size; }
void plat_decommit(uint64_t addr, uint64_t size) { (void)addr; (void)size; }
void plat_thread_elevate(void) {}
void plat_print_backtrace(void) {}
bool nvn_timeline(void) { return false; }
void backend_heap_set(uint64_t size) { (void)size; }
void prof_thread_name(const char *name) { (void)name; }
void crash_handler_install(void) {}
void guest_call(Cpu *c, uint64_t addr) { ((void (*)(Cpu *))(uintptr_t)addr)(c); }
uint32_t ipc_connect_named_port(const char *name) { (void)name; return 0; }
int ipc_handle_request(Cpu *c, uint32_t handle) { (void)c; (void)handle; return 0; }
uint64_t g_program_id = 0;
uint32_t vi_vsync_handle(void) { return 0; }
Module g_modules[MAX_MODULES];
int g_nmodules = 0;
void watch_retarget(uint64_t lo, uint64_t hi) { (void)lo; (void)hi; }

/* Map TLS_BASE when spawning/reusing multiple threads so thread_new memset never faults */
static bool ensure_tls_mapped(void) {
    static bool mapped = false;
    if (mapped) return true;
    void *p = mmap((void *)(uintptr_t)TLS_BASE, 0x10000, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (p == MAP_FAILED) return false;
    mapped = true;
    return true;
}

/* ------------------------------------------------------------------ ksync contention */

typedef struct {
    KMutex mtx;
    KCond cv;
    KCond arrived_cv;
    pthread_barrier_t barrier;
    uint64_t counter;
    int turn;
    int rounds;
    bool bcast_go;
    int bcast_arrived;
} KsyncStress;

static void *ksync_mutex_worker(void *arg) {
    KsyncStress *st = (KsyncStress *)arg;
    pthread_barrier_wait(&st->barrier);
    for (int i = 0; i < 4000; i++) {
        kmutex_lock(&st->mtx);
        st->counter++;
        kmutex_unlock(&st->mtx);
    }
    return NULL;
}

static void *ksync_pingpong_worker(void *arg) {
    KsyncStress *st = (KsyncStress *)arg;
    kmutex_lock(&st->mtx);
    for (int i = 0; i < st->rounds; i++) {
        while (st->turn != 1) kcond_wait(&st->cv, &st->mtx);
        st->counter += 10;
        st->turn = 0;
        kcond_signal(&st->cv);
    }
    kmutex_unlock(&st->mtx);
    return NULL;
}

static void *ksync_bcast_worker(void *arg) {
    KsyncStress *st = (KsyncStress *)arg;
    kmutex_lock(&st->mtx);
    st->bcast_arrived++;
    kcond_signal(&st->arrived_cv);
    while (!st->bcast_go) kcond_wait(&st->cv, &st->mtx);
    st->counter++;
    kmutex_unlock(&st->mtx);
    return NULL;
}

static void run_ksync_suite_for_mode(const char *mode_val) {
    setenv("PAPERCUT_KSYNC", mode_val, 1);

    KMutex m;
    kmutex_init(&m);
    PC_ASSERT(kmutex_trylock(&m), "trylock on free mutex");
    PC_ASSERT(!kmutex_trylock(&m), "trylock on held mutex fails");
    kmutex_unlock(&m);
    PC_ASSERT(kmutex_trylock(&m), "trylock after unlock");
    kmutex_unlock(&m);

    /* Timedwait timeout & re-acquired mutex */
    KCond cv;
    kcond_init(&cv);
    kmutex_lock(&m);
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_nsec += 2000000L; /* 2 ms */
    if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
    bool woke = kcond_timedwait(&cv, &m, &ts);
    PC_ASSERT(!woke, "kcond_timedwait times out");
    PC_ASSERT(!kmutex_trylock(&m), "mutex must still be held after timedwait timeout");
    kmutex_unlock(&m);
    kcond_destroy(&cv);

    /* 4-thread mutex contention */
    KsyncStress st;
    memset(&st, 0, sizeof st);
    kmutex_init(&st.mtx);
    kcond_init(&st.cv);
    kcond_init(&st.arrived_cv);
    pthread_barrier_init(&st.barrier, NULL, 4);

    pthread_t th[4];
    for (int i = 0; i < 4; i++) {
        PC_EQ_INT(pthread_create(&th[i], NULL, ksync_mutex_worker, &st), 0, "create mutex worker");
    }
    for (int i = 0; i < 4; i++) pthread_join(th[i], NULL);
    pthread_barrier_destroy(&st.barrier);
    PC_EQ_U64(st.counter, 16000, "kmutex contention lost updates");

    /* Condvar ping-pong */
    st.counter = 0;
    st.turn = 0;
    st.rounds = 200;
    pthread_t pp;
    PC_EQ_INT(pthread_create(&pp, NULL, ksync_pingpong_worker, &st), 0, "create pingpong");
    kmutex_lock(&st.mtx);
    for (int i = 0; i < st.rounds; i++) {
        st.turn = 1;
        kcond_signal(&st.cv);
        while (st.turn != 0) kcond_wait(&st.cv, &st.mtx);
        st.counter += 1;
    }
    kmutex_unlock(&st.mtx);
    pthread_join(pp, NULL);
    PC_EQ_U64(st.counter, 2200, "kcond ping-pong count");

    /* Condvar broadcast */
    st.counter = 0;
    st.bcast_go = false;
    st.bcast_arrived = 0;
    for (int i = 0; i < 4; i++) {
        PC_EQ_INT(pthread_create(&th[i], NULL, ksync_bcast_worker, &st), 0, "create bcast worker");
    }
    kmutex_lock(&st.mtx);
    while (st.bcast_arrived < 4) kcond_wait(&st.arrived_cv, &st.mtx);
    st.bcast_go = true;
    kcond_broadcast(&st.cv);
    kmutex_unlock(&st.mtx);
    for (int i = 0; i < 4; i++) pthread_join(th[i], NULL);
    PC_EQ_U64(st.counter, 4, "kcond_broadcast woke all 4");

    kcond_destroy(&st.arrived_cv);
    kcond_destroy(&st.cv);
}

/* Keep these forked first so ksync g_mode == -1 in each child */
PC_TEST_FORK(core_hle, ksync_futex_mode_contention) {
    run_ksync_suite_for_mode("1");
}

PC_TEST_FORK(core_hle, ksync_pthread_mode_contention) {
    run_ksync_suite_for_mode("0");
}

typedef struct {
    KMutex *mtx;
    pthread_barrier_t *barrier;
    _Atomic uint64_t *sum;
} InitRaceArg;

static void *ksync_first_call_worker(void *arg) {
    InitRaceArg *a = (InitRaceArg *)arg;
    pthread_barrier_wait(a->barrier);
    for (int i = 0; i < 200; i++) {
        kmutex_lock(a->mtx);
        atomic_fetch_add(a->sum, 1);
        kmutex_unlock(a->mtx);
    }
    return NULL;
}

PC_TEST_FORK(core_hle, ksync_concurrent_first_call) {
    setenv("PAPERCUT_KSYNC", "1", 1);
    KMutex mtx = KMUTEX_INIT;
    pthread_barrier_t barrier;
    pthread_barrier_init(&barrier, NULL, 4);
    _Atomic uint64_t sum = 0;
    InitRaceArg arg = {&mtx, &barrier, &sum};
    pthread_t th[4];
    for (int i = 0; i < 4; i++) {
        PC_EQ_INT(pthread_create(&th[i], NULL, ksync_first_call_worker, &arg), 0, "create init worker");
    }
    for (int i = 0; i < 4; i++) pthread_join(th[i], NULL);
    pthread_barrier_destroy(&barrier);
    PC_EQ_U64(atomic_load(&sum), 800, "concurrent first kmutex calls");
}

/* ------------------------------------------------------------------ Memory SVCs */

static void test_on_map_cb(KSharedMem *s) {
    if (s && s->guest_addr) {
        *(uint32_t *)(uintptr_t)s->guest_addr = 0x51525354u;
    }
}

PC_TEST_FORK(core_hle, kernel_memory_svcs) {
    kernel_reset();
    kernel_init();
    Cpu c = {0};

    /* SetHeapSize (0x01): valid, >HEAP_MAX, 0 shrink */
    c.x[1] = 0x200000ull; /* 2 MiB */
    rt_svc(&c, 0x01, 0);
    PC_EQ_U64(c.x[0], R_OK_SVC, "SetHeapSize 2MB");
    PC_EQ_HEX(c.x[1], HEAP_BASE, "SetHeapSize returns HEAP_BASE");
    PC_EQ_HEX(kernel_heap_size(), 0x200000ull, "kernel_heap_size");

    /* QueryMemory (0x06) inside heap */
    uint64_t qinfo[5] = {0};
    c.x[0] = (uint64_t)(uintptr_t)qinfo;
    c.x[2] = HEAP_BASE + 0x1000;
    rt_svc(&c, 0x06, 0);
    PC_EQ_U64(c.x[0], R_OK_SVC, "QueryMemory on heap");
    PC_EQ_HEX(qinfo[0], HEAP_BASE, "heap region addr");
    PC_EQ_HEX(qinfo[1], 0x200000ull, "heap region size");
    PC_EQ_U64(qinfo[2], 5, "heap region type");
    PC_EQ_U64(qinfo[3], 3, "heap region perm");

    /* SetHeapSize > HEAP_MAX */
    c.x[1] = HEAP_MAX + 0x200000ull;
    rt_svc(&c, 0x01, 0);
    PC_EQ_HEX(c.x[0], R_OUT_OF_RESOURCE, "SetHeapSize > HEAP_MAX fails");
    PC_EQ_HEX(kernel_heap_size(), 0x200000ull, "heap size unchanged on reject");

    /* Shrink heap to 0 */
    c.x[1] = 0;
    rt_svc(&c, 0x01, 0);
    PC_EQ_U64(c.x[0], R_OK_SVC, "SetHeapSize 0 shrink");
    PC_EQ_U64(kernel_heap_size(), 0, "heap size 0");

    memset(qinfo, 0, sizeof qinfo);
    c.x[0] = (uint64_t)(uintptr_t)qinfo;
    c.x[2] = HEAP_BASE;
    rt_svc(&c, 0x06, 0);
    PC_EQ_U64(qinfo[2], 0, "shrunk heap is unmapped");

    /* MapMemory / UnmapMemory (0x04 / 0x05) */
    uint8_t src[4096], dst[4096];
    memset(src, 0x5A, sizeof src);
    memset(dst, 0x00, sizeof dst);
    c.x[0] = (uint64_t)(uintptr_t)dst;
    c.x[1] = (uint64_t)(uintptr_t)src;
    c.x[2] = sizeof src;
    rt_svc(&c, 0x04, 0);
    PC_EQ_U64(c.x[0], R_OK_SVC, "MapMemory");
    PC_EQ_HEX(dst[0], 0x5Au, "MapMemory copied src->dst");
    dst[123] = 0xC3u;

    c.x[0] = (uint64_t)(uintptr_t)dst;
    c.x[1] = (uint64_t)(uintptr_t)src;
    c.x[2] = sizeof src;
    rt_svc(&c, 0x05, 0);
    PC_EQ_U64(c.x[0], R_OK_SVC, "UnmapMemory");
    PC_EQ_HEX(src[123], 0xC3u, "UnmapMemory copied dst->src");

    /* CreateTransferMemory (0x15) */
    c.x[1] = (uint64_t)(uintptr_t)src;
    c.x[2] = sizeof src;
    c.x[3] = 3;
    rt_svc(&c, 0x15, 0);
    PC_EQ_U64(c.x[0], R_OK_SVC, "CreateTransferMemory");
    uint32_t tmem_h = (uint32_t)c.x[1];
    KObject *tmem_o = handle_get(tmem_h);
    PC_ASSERT(tmem_o != NULL && tmem_o->type == KOBJ_TMEM, "KOBJ_TMEM handle");

    /* MapSharedMemory / UnmapSharedMemory (0x13 / 0x14) */
    uint32_t sh_h = 0;
    KSharedMem *shm = kernel_create_shared_memory(sizeof dst, test_on_map_cb, &sh_h);
    PC_ASSERT(shm != NULL && sh_h != 0, "create shared mem");
    memset(dst, 0xFF, sizeof dst);
    c.x[0] = sh_h;
    c.x[1] = (uint64_t)(uintptr_t)dst;
    c.x[2] = sizeof dst;
    c.x[3] = 3;
    rt_svc(&c, 0x13, 0);
    PC_EQ_U64(c.x[0], R_OK_SVC, "MapSharedMemory");
    PC_EQ_HEX(*(uint32_t *)dst, 0x51525354u, "on_map populated shmem");
    PC_EQ_HEX(dst[100], 0, "MapSharedMemory zeroed buffer before on_map");

    c.x[0] = sh_h;
    c.x[1] = (uint64_t)(uintptr_t)dst;
    c.x[2] = sizeof dst;
    rt_svc(&c, 0x14, 0);
    PC_EQ_U64(c.x[0], R_OK_SVC, "UnmapSharedMemory");

    c.x[0] = tmem_h;
    c.x[1] = (uint64_t)(uintptr_t)dst;
    c.x[2] = sizeof dst;
    rt_svc(&c, 0x13, 0);
    PC_EQ_HEX(c.x[0], R_INVALID_HANDLE, "MapSharedMemory rejects non-SHMEM handle");
}

/* ------------------------------------------------------------------ Thread & Sync SVCs */

typedef struct {
    _Atomic uint64_t child_id;
    _Atomic int child_prio_pseudo;
    _Atomic int child_core_after_move;
    _Atomic uint32_t child_core_mask;
    _Atomic int ran;
    uint32_t evt_w;
} ChildState;

static void child_thread_entry(Cpu *c) {
    ChildState *cs = (ChildState *)(uintptr_t)c->x[0];

    /* GetThreadId on PSEUDO_THREAD inside guest thread */
    c->x[1] = PSEUDO_THREAD;
    rt_svc(c, 0x25, 0);
    if (c->x[0] == R_OK_SVC) atomic_store(&cs->child_id, c->x[1]);

    /* GetThreadPriority on PSEUDO_THREAD */
    c->x[1] = PSEUDO_THREAD;
    rt_svc(c, 0x0C, 0);
    if (c->x[0] == R_OK_SVC) atomic_store(&cs->child_prio_pseudo, (int)c->x[1]);

    /* SetThreadCoreMask(PSEUDO_THREAD, ideal=2, mask=0xF) + GetCurrentProcessorNumber */
    c->x[0] = PSEUDO_THREAD;
    c->x[1] = 2;
    c->x[2] = 0xF;
    rt_svc(c, 0x0F, 0);

    rt_svc(c, 0x10, 0);
    atomic_store(&cs->child_core_after_move, (int)c->x[0]);

    c->x[2] = PSEUDO_THREAD;
    rt_svc(c, 0x0E, 0);
    if (c->x[0] == R_OK_SVC) atomic_store(&cs->child_core_mask, (uint32_t)c->x[2]);

    /* SleepThread(0) yield */
    c->x[0] = 0;
    rt_svc(c, 0x0B, 0);

    /* Signal event & exit via ExitThread (0x0A) */
    c->x[0] = cs->evt_w;
    rt_svc(c, 0x11, 0);
    atomic_store(&cs->ran, 1);

    rt_svc(c, 0x0A, 0);
}

typedef struct {
    ChildState cs;
    _Atomic uint64_t child_handle_out;
    _Atomic uint64_t child_id_by_handle;
    _Atomic int prio_before;
    _Atomic int prio_after;
    _Atomic uint32_t wait_child_res;
    _Atomic uint32_t wait_multi_res;
    _Atomic int32_t wait_multi_idx;
    _Atomic uint32_t reset_unsig_res;
    _Atomic uint32_t reset_sig_res;
    _Atomic uint32_t reset_after_res;
    _Atomic uint32_t timeout_res;
} ParentThreadTest;

static void parent_thread_entry(Cpu *c) {
    ParentThreadTest *pt = (ParentThreadTest *)(uintptr_t)c->x[0];

    /* CreateEvent (0x45) */
    rt_svc(c, 0x45, 0);
    uint32_t ew0 = (uint32_t)c->x[1], er0 = (uint32_t)c->x[2];
    rt_svc(c, 0x45, 0);
    uint32_t ew1 = (uint32_t)c->x[1], er1 = (uint32_t)c->x[2];
    pt->cs.evt_w = ew0;

    /* ResetSignal on unsignaled -> R_INVALID_STATE */
    c->x[0] = er1;
    rt_svc(c, 0x17, 0);
    atomic_store(&pt->reset_unsig_res, (uint32_t)c->x[0]);

    /* SignalEvent -> ResetSignal -> ResetSignal */
    c->x[0] = ew1;
    rt_svc(c, 0x11, 0);
    c->x[0] = er1;
    rt_svc(c, 0x17, 0);
    atomic_store(&pt->reset_sig_res, (uint32_t)c->x[0]);
    c->x[0] = er1;
    rt_svc(c, 0x17, 0);
    atomic_store(&pt->reset_after_res, (uint32_t)c->x[0]);

    /* Timeout=0 on unsignaled event */
    uint32_t hs[2] = {er0, er1};
    c->x[1] = (uint64_t)(uintptr_t)hs;
    c->x[2] = 2;
    c->x[3] = 0;
    rt_svc(c, 0x18, 0);
    atomic_store(&pt->timeout_res, (uint32_t)c->x[0]);

    /* CreateThread (0x08) */
    c->x[1] = (uint64_t)(uintptr_t)child_thread_entry;
    c->x[2] = (uint64_t)(uintptr_t)&pt->cs;
    c->x[3] = 0x7200010000ull;
    c->x[4] = 40;
    c->x[5] = 0;
    rt_svc(c, 0x08, 0);
    uint32_t ch = (uint32_t)c->x[1];
    atomic_store(&pt->child_handle_out, ch);

    /* GetThreadPriority / SetThreadPriority */
    c->x[1] = ch;
    rt_svc(c, 0x0C, 0);
    atomic_store(&pt->prio_before, (int)c->x[1]);
    c->x[0] = ch;
    c->x[1] = 28;
    rt_svc(c, 0x0D, 0);
    c->x[1] = ch;
    rt_svc(c, 0x0C, 0);
    atomic_store(&pt->prio_after, (int)c->x[1]);

    /* GetThreadId */
    c->x[1] = ch;
    rt_svc(c, 0x25, 0);
    atomic_store(&pt->child_id_by_handle, c->x[1]);

    /* StartThread (0x09) & WaitSynchronization on child handle */
    c->x[0] = ch;
    rt_svc(c, 0x09, 0);

    c->x[1] = (uint64_t)(uintptr_t)&ch;
    c->x[2] = 1;
    c->x[3] = (uint64_t)-1;
    rt_svc(c, 0x18, 0);
    atomic_store(&pt->wait_child_res, (uint32_t)c->x[0]);

    /* Multi-handle WaitSynchronization: clear er0, signal ew1, expect index=1 */
    c->x[0] = er0;
    rt_svc(c, 0x12, 0); /* ClearEvent */
    c->x[0] = ew1;
    rt_svc(c, 0x11, 0);
    c->x[1] = (uint64_t)(uintptr_t)hs;
    c->x[2] = 2;
    c->x[3] = 1000000000ull;
    rt_svc(c, 0x18, 0);
    atomic_store(&pt->wait_multi_res, (uint32_t)c->x[0]);
    atomic_store(&pt->wait_multi_idx, (int32_t)(uint32_t)c->x[1]);
}

PC_TEST_FORK(core_hle, kernel_thread_events_and_wait_sync) {
    PC_ASSERT(ensure_tls_mapped(), "mmap TLS_BASE");
    kernel_reset();
    kernel_init();

    ParentThreadTest pt;
    memset(&pt, 0, sizeof pt);
    KThread *main_t = kernel_create_main_thread((uint64_t)(uintptr_t)parent_thread_entry, 0x10000, 32);
    kernel_run_main(main_t, (uint64_t)(uintptr_t)&pt, 0, 0, 0, 0);

    pthread_join(main_t->host, NULL);

    PC_ASSERT(atomic_load(&pt.child_handle_out) != 0, "CreateThread returned handle");
    PC_EQ_INT(atomic_load(&pt.prio_before), 40, "initial priority");
    PC_EQ_INT(atomic_load(&pt.prio_after), 28, "SetThreadPriority updated prio");
    PC_EQ_INT(atomic_load(&pt.cs.child_prio_pseudo), 28, "child observed updated prio via PSEUDO_THREAD");
    PC_EQ_U64(atomic_load(&pt.cs.child_id), atomic_load(&pt.child_id_by_handle), "GetThreadId matches");
    PC_EQ_INT(atomic_load(&pt.cs.child_core_after_move), 2, "SetThreadCoreMask moved to core 2");
    PC_EQ_HEX(atomic_load(&pt.cs.child_core_mask), 0xFu, "GetThreadCoreMask returns 0xF");
    PC_EQ_INT(atomic_load(&pt.cs.ran), 1, "child ran and exited via ExitThread");
    PC_EQ_HEX(atomic_load(&pt.wait_child_res), R_OK_SVC, "WaitSynchronization on exited child");
    PC_EQ_HEX(atomic_load(&pt.wait_multi_res), R_OK_SVC, "WaitSynchronization multi-handle");
    PC_EQ_INT(atomic_load(&pt.wait_multi_idx), 1, "WaitSynchronization picked index 1");
    PC_EQ_HEX(atomic_load(&pt.reset_unsig_res), R_INVALID_STATE, "ResetSignal unsignaled -> R_INVALID_STATE");
    PC_EQ_HEX(atomic_load(&pt.reset_sig_res), R_OK_SVC, "ResetSignal signaled -> R_OK");
    PC_EQ_HEX(atomic_load(&pt.reset_after_res), R_INVALID_STATE, "ResetSignal cleared signal");
    PC_EQ_HEX(atomic_load(&pt.timeout_res), R_TIMEOUT, "WaitSynchronization timeout=0");

    kernel_stop_threads(NULL);
    kernel_reset();
}

/* CancelSynchronization + ArbitrateLock/Unlock + ProcessWideKey + AddressArbiter */
typedef struct {
    uint32_t mtx_word;
    uint32_t cond_key;
    int pred;
    uint32_t arb_word;
    _Atomic uint32_t waiter_handle;
    _Atomic uint32_t cancel_wait_res;
    _Atomic uint32_t lock_owner_seen;
    _Atomic uint32_t cond_res;
    _Atomic uint32_t arb_res;
} SyncWaitState;

static void cancel_waiter_entry(Cpu *c) {
    SyncWaitState *st = (SyncWaitState *)(uintptr_t)c->x[0];
    atomic_store(&st->waiter_handle, kernel_current_thread_handle());
    rt_svc(c, 0x45, 0);
    uint32_t er = (uint32_t)c->x[2];
    c->x[1] = (uint64_t)(uintptr_t)&er;
    c->x[2] = 1;
    c->x[3] = (uint64_t)-1;
    rt_svc(c, 0x18, 0);
    atomic_store(&st->cancel_wait_res, (uint32_t)c->x[0]);
}

static void mutex_cond_waiter_entry(Cpu *c) {
    SyncWaitState *st = (SyncWaitState *)(uintptr_t)c->x[0];
    uint32_t me = kernel_current_thread_handle();

    /* Take mutex via ArbitrateLock (after main holds it and waiter sets WAITERS_BIT) */
    uint32_t expected = st->mtx_word;
    __atomic_store_n(&st->mtx_word, expected | 0x40000000u, __ATOMIC_SEQ_CST);
    c->x[0] = expected;
    c->x[1] = (uint64_t)(uintptr_t)&st->mtx_word;
    c->x[2] = me;
    rt_svc(c, 0x1A, 0);
    atomic_store(&st->lock_owner_seen, __atomic_load_n(&st->mtx_word, __ATOMIC_SEQ_CST));

    /* WaitProcessWideKey until pred == 1 */
    uint32_t r = R_OK_SVC;
    while (!st->pred && r == R_OK_SVC) {
        c->x[0] = (uint64_t)(uintptr_t)&st->mtx_word;
        c->x[1] = (uint64_t)(uintptr_t)&st->cond_key;
        c->x[2] = me;
        c->x[3] = 2000000000ull;
        rt_svc(c, 0x1C, 0);
        r = (uint32_t)c->x[0];
    }
    atomic_store(&st->cond_res, r);

    /* Unlock via ArbitrateUnlock */
    c->x[0] = (uint64_t)(uintptr_t)&st->mtx_word;
    rt_svc(c, 0x1B, 0);
}

static void arb_waiter_entry(Cpu *c) {
    SyncWaitState *st = (SyncWaitState *)(uintptr_t)c->x[0];
    c->x[0] = (uint64_t)(uintptr_t)&st->arb_word;
    c->x[1] = 2; /* ARB_WAIT_EQ */
    c->x[2] = 7;
    c->x[3] = 2000000000ull;
    rt_svc(c, 0x34, 0);
    atomic_store(&st->arb_res, (uint32_t)c->x[0]);
}

PC_TEST_FORK(core_hle, kernel_cancel_arbiter_mutex_condvar) {
    PC_ASSERT(ensure_tls_mapped(), "mmap TLS_BASE");
    kernel_reset();
    kernel_init();

    SyncWaitState st;
    memset(&st, 0, sizeof st);
    atomic_store(&st.cancel_wait_res, 0xDEADu);
    atomic_store(&st.cond_res, 0xDEADu);
    atomic_store(&st.arb_res, 0xDEADu);

    /* 1. CancelSynchronization */
    KThread *cw = kernel_create_main_thread((uint64_t)(uintptr_t)cancel_waiter_entry, 0x10000, 32);
    kernel_run_main(cw, (uint64_t)(uintptr_t)&st, 0, 0, 0, 0);
    for (int i = 0; i < 1000; i++) {
        klock();
        bool parked = cw->in_sync_wait;
        kunlock();
        if (parked) break;
        usleep(500);
    }
    Cpu svc_c = {0};
    svc_c.x[0] = cw->handle;
    rt_svc(&svc_c, 0x19, 0);
    PC_EQ_HEX(svc_c.x[0], R_OK_SVC, "CancelSynchronization");
    pthread_join(cw->host, NULL);
    PC_EQ_HEX(atomic_load(&st.cancel_wait_res), R_CANCELLED, "wait returned R_CANCELLED");

    /* 2. ArbitrateLock/Unlock + WaitProcessWideKey/SignalProcessWideKey */
    st.mtx_word = 0x101u; /* fake owner handle */
    KThread *mw = kernel_create_main_thread((uint64_t)(uintptr_t)mutex_cond_waiter_entry, 0x10000, 32);
    kernel_run_main(mw, (uint64_t)(uintptr_t)&st, 0, 0, 0, 0);
    for (int i = 0; i < 1000; i++) {
        klock();
        bool waiting = (mw->wait_kind == WAIT_MUTEX);
        kunlock();
        if (waiting) break;
        usleep(500);
    }
    svc_c.x[0] = (uint64_t)(uintptr_t)&st.mtx_word;
    rt_svc(&svc_c, 0x1B, 0); /* ArbitrateUnlock -> hands mutex to mw */

    for (int i = 0; i < 1000; i++) {
        klock();
        bool waiting = (mw->wait_kind == WAIT_CONDVAR);
        kunlock();
        if (waiting) break;
        usleep(500);
    }
    st.pred = 1;
    svc_c.x[0] = (uint64_t)(uintptr_t)&st.cond_key;
    svc_c.x[1] = 1;
    rt_svc(&svc_c, 0x1D, 0); /* SignalProcessWideKey */
    pthread_join(mw->host, NULL);

    PC_EQ_HEX(atomic_load(&st.lock_owner_seen), mw->handle, "ArbitrateUnlock transferred mutex ownership");
    PC_EQ_HEX(atomic_load(&st.cond_res), R_OK_SVC, "WaitProcessWideKey woken with R_OK");
    PC_EQ_HEX(st.mtx_word, 0, "final ArbitrateUnlock cleared mutex word");

    /* Timeout=0 on ARB_WAIT_LESS and ARB_DEC_WAIT_LESS */
    st.arb_word = 3;
    svc_c.x[0] = (uint64_t)(uintptr_t)&st.arb_word;
    svc_c.x[1] = 0; /* ARB_WAIT_LESS */
    svc_c.x[2] = 5;
    svc_c.x[3] = 0;
    rt_svc(&svc_c, 0x34, 0);
    PC_EQ_HEX(svc_c.x[0], R_TIMEOUT, "ARB_WAIT_LESS timeout=0");

    svc_c.x[0] = (uint64_t)(uintptr_t)&st.arb_word;
    svc_c.x[1] = 1; /* ARB_DEC_WAIT_LESS */
    svc_c.x[2] = 5;
    svc_c.x[3] = 0;
    rt_svc(&svc_c, 0x34, 0);
    PC_EQ_HEX(svc_c.x[0], R_TIMEOUT, "ARB_DEC_WAIT_LESS timeout=0");
    PC_EQ_INT((int32_t)st.arb_word, 2, "ARB_DEC_WAIT_LESS decremented word");

    /* ARB_SIGNAL_MOD_EQ with 0 waiters increments value + 1 */
    svc_c.x[0] = (uint64_t)(uintptr_t)&st.arb_word;
    svc_c.x[1] = 2; /* ARB_SIGNAL_MOD_EQ */
    svc_c.x[2] = 2;
    svc_c.x[3] = 1;
    rt_svc(&svc_c, 0x35, 0);
    PC_EQ_HEX(svc_c.x[0], R_OK_SVC, "ARB_SIGNAL_MOD_EQ");
    PC_EQ_INT((int32_t)st.arb_word, 3, "ARB_SIGNAL_MOD_EQ incremented when 0 waiters");

    st.arb_word = 7;
    /* Error & fast-return cases */
    svc_c.x[0] = (uint64_t)(uintptr_t)&st.arb_word;
    svc_c.x[1] = 99; /* bad enum */
    svc_c.x[2] = 7;
    svc_c.x[3] = 0;
    rt_svc(&svc_c, 0x34, 0);
    PC_EQ_HEX(svc_c.x[0], R_INVALID_ENUM, "WaitForAddress bad type");

    svc_c.x[0] = (uint64_t)(uintptr_t)&st.arb_word;
    svc_c.x[1] = 2; /* ARB_WAIT_EQ */
    svc_c.x[2] = 8; /* mismatch */
    svc_c.x[3] = 0;
    rt_svc(&svc_c, 0x34, 0);
    PC_EQ_HEX(svc_c.x[0], R_INVALID_STATE, "WaitForAddress mismatch -> R_INVALID_STATE");

    KThread *aw = kernel_create_main_thread((uint64_t)(uintptr_t)arb_waiter_entry, 0x10000, 32);
    kernel_run_main(aw, (uint64_t)(uintptr_t)&st, 0, 0, 0, 0);
    for (int i = 0; i < 1000; i++) {
        klock();
        bool waiting = (aw->wait_kind == WAIT_ARBITER);
        kunlock();
        if (waiting) break;
        usleep(500);
    }
    svc_c.x[0] = (uint64_t)(uintptr_t)&st.arb_word;
    svc_c.x[1] = 1; /* ARB_SIGNAL_INC_EQ */
    svc_c.x[2] = 7;
    svc_c.x[3] = 1;
    rt_svc(&svc_c, 0x35, 0);
    PC_EQ_HEX(svc_c.x[0], R_OK_SVC, "SignalToAddress INC_EQ");
    PC_EQ_INT(st.arb_word, 8, "SignalToAddress INC_EQ incremented word");
    pthread_join(aw->host, NULL);
    PC_EQ_HEX(atomic_load(&st.arb_res), R_OK_SVC, "WaitForAddress woken");

    kernel_stop_threads(NULL);
    kernel_reset();
}

/* SetThreadActivity & GetThreadContext3 */
typedef struct {
    _Atomic int entered;
    _Atomic uint32_t unpaused_res;
    _Atomic uint32_t bad_addr_res;
    _Atomic uint32_t pause_res;
    _Atomic uint32_t ctx_res;
    _Atomic uint32_t resume_res;
    _Atomic uint64_t got_x5;
    _Atomic uint32_t got_psr;
    uint32_t target_handle;
    void *ctx_page;
} ActivityTestState;

static void activity_target_entry(Cpu *c) {
    ActivityTestState *as = (ActivityTestState *)(uintptr_t)c->x[0];
    c->x[5] = 0xCAFE123456789ABCull;
    c->nzcv = 0xA0000000ull;
    atomic_store(&as->entered, 1);
    while (atomic_load(&as->entered) == 1) {
        c->x[0] = 500000ull; /* 0.5ms SleepThread releases core & checks pause_point */
        rt_svc(c, 0x0B, 0);
    }
}

static void activity_controller_entry(Cpu *c) {
    ActivityTestState *as = (ActivityTestState *)(uintptr_t)c->x[0];
    Cpu svc_c = {0};

    /* GetThreadContext3 while not paused -> R_INVALID_STATE */
    svc_c.x[0] = (uint64_t)(uintptr_t)as->ctx_page;
    svc_c.x[1] = as->target_handle;
    rt_svc(&svc_c, 0x33, 0);
    atomic_store(&as->unpaused_res, (uint32_t)svc_c.x[0]);

    /* Bad out address -> R_INVALID_ADDRESS */
    uint8_t stack_ctx[0x320];
    svc_c.x[0] = (uint64_t)(uintptr_t)stack_ctx;
    svc_c.x[1] = as->target_handle;
    rt_svc(&svc_c, 0x33, 0);
    atomic_store(&as->bad_addr_res, (uint32_t)svc_c.x[0]);

    /* Pause target */
    svc_c.x[0] = as->target_handle;
    svc_c.x[1] = 1;
    rt_svc(&svc_c, 0x32, 0);
    atomic_store(&as->pause_res, (uint32_t)svc_c.x[0]);

    /* Read context */
    svc_c.x[0] = (uint64_t)(uintptr_t)as->ctx_page;
    svc_c.x[1] = as->target_handle;
    rt_svc(&svc_c, 0x33, 0);
    atomic_store(&as->ctx_res, (uint32_t)svc_c.x[0]);

    uint64_t x5 = 0;
    uint32_t psr = 0;
    memcpy(&x5, (uint8_t *)as->ctx_page + 8 * 5, 8);
    memcpy(&psr, (uint8_t *)as->ctx_page + 0x108, 4);
    atomic_store(&as->got_x5, x5);
    atomic_store(&as->got_psr, psr);

    /* Resume target and let it exit */
    atomic_store(&as->entered, 2);
    svc_c.x[0] = as->target_handle;
    svc_c.x[1] = 0;
    rt_svc(&svc_c, 0x32, 0);
    atomic_store(&as->resume_res, (uint32_t)svc_c.x[0]);
}

PC_TEST_FORK(core_hle, kernel_set_thread_activity_and_context3) {
    PC_ASSERT(ensure_tls_mapped(), "mmap TLS_BASE");
    kernel_reset();
    kernel_init();

    void *ctx_page = mmap((void *)0x7093000000ull, 0x1000, PROT_READ | PROT_WRITE,
                          MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    PC_ASSERT(ctx_page != MAP_FAILED, "mmap guest context page");

    ActivityTestState as;
    memset(&as, 0, sizeof as);
    as.ctx_page = ctx_page;

    KThread *t = kernel_create_main_thread((uint64_t)(uintptr_t)activity_target_entry, 0x10000, 44);
    as.target_handle = t->handle;
    kernel_run_main(t, (uint64_t)(uintptr_t)&as, 0, 0, 0, 0);
    while (atomic_load(&as.entered) == 0) usleep(200);

    KThread *ctrl = kernel_create_main_thread((uint64_t)(uintptr_t)activity_controller_entry, 0x10000, 20);
    ctrl->core = 1;
    kernel_run_main(ctrl, (uint64_t)(uintptr_t)&as, 0, 0, 0, 0);

    pthread_join(ctrl->host, NULL);
    pthread_join(t->host, NULL);

    PC_EQ_HEX(atomic_load(&as.unpaused_res), R_INVALID_STATE, "GetThreadContext3 on unpaused thread");
    PC_EQ_HEX(atomic_load(&as.bad_addr_res), R_INVALID_ADDRESS, "GetThreadContext3 outside guest window");
    PC_EQ_HEX(atomic_load(&as.pause_res), R_OK_SVC, "SetThreadActivity pause");
    PC_EQ_HEX(atomic_load(&as.ctx_res), R_OK_SVC, "GetThreadContext3 paused");
    PC_EQ_HEX(atomic_load(&as.got_x5), 0xCAFE123456789ABCull, "context x5");
    PC_EQ_HEX(atomic_load(&as.got_psr), 0xA0000000u, "context nzcv/psr");
    PC_EQ_HEX(atomic_load(&as.resume_res), R_OK_SVC, "SetThreadActivity resume");

    munmap(ctx_page, 0x1000);
    kernel_stop_threads(NULL);
    kernel_reset();
}

/* SetThreadActivity on a thread that sleeps in the kernel, or is on its way there: the garbage collector pauses every
   thread like this, and one that never counted as paused stopped the game for good */
typedef struct {
    _Atomic int entered, paused;
    uint32_t handle;          /* the event waited for, or the thread to pause */
    uint32_t mutex, key;
} PauseTestState;

static void pause_sync_waiter_entry(Cpu *c) {
    PauseTestState *ps = (PauseTestState *)(uintptr_t)c->x[0];
    uint32_t h = ps->mutex;   /* (the event's handle) */
    atomic_store(&ps->entered, 1);
    c->x[1] = (uint64_t)(uintptr_t)&h;
    c->x[2] = 1;
    c->x[3] = ~0ull;
    rt_svc(c, 0x18, 0);       /* WaitSynchronization, forever */
}
static void pause_condvar_waiter_entry(Cpu *c) {
    PauseTestState *ps = (PauseTestState *)(uintptr_t)c->x[0];
    atomic_store(&ps->entered, 1);
    c->x[0] = (uint64_t)(uintptr_t)&ps->mutex;
    c->x[1] = (uint64_t)(uintptr_t)&ps->key;
    c->x[2] = 0;
    c->x[3] = ~0ull;
    rt_svc(c, 0x1C, 0);       /* WaitProcessWideKeyAtomic, forever */
}
static void pause_controller_entry(Cpu *c) {
    PauseTestState *ps = (PauseTestState *)(uintptr_t)c->x[0];
    Cpu s = {0};
    s.x[0] = ps->handle;
    s.x[1] = 1;
    rt_svc(&s, 0x32, 0);
    atomic_store(&ps->paused, s.x[0] == R_OK_SVC ? 1 : -1);
}
static bool pause_wait_for(_Atomic int *v) {
    for (int i = 0; i < 4000 && !atomic_load(v); i++) usleep(500);
    return atomic_load(v) == 1;
}

PC_TEST_FORK(core_hle, pause_returns_for_a_thread_in_wait_synchronization) {
    PC_ASSERT(ensure_tls_mapped(), "mmap TLS_BASE");
    kernel_reset();
    kernel_init();
    static PauseTestState ps;
    Cpu e = {0};
    rt_svc(&e, 0x45, 0);      /* CreateEvent: never signaled */
    ps.mutex = (uint32_t)e.x[2];
    KThread *t = kernel_create_main_thread((uint64_t)(uintptr_t)pause_sync_waiter_entry, 0x10000, 44);
    ps.handle = t->handle;
    kernel_run_main(t, (uint64_t)(uintptr_t)&ps, 0, 0, 0, 0);
    bool in_wait = false;
    for (int i = 0; i < 2000 && !in_wait; i++) { usleep(500); klock(); in_wait = t->in_sync_wait; kunlock(); }
    PC_ASSERT(in_wait, "target sleeps in WaitSynchronization");
    KThread *ctrl = kernel_create_main_thread((uint64_t)(uintptr_t)pause_controller_entry, 0x10000, 20);
    kernel_run_main(ctrl, (uint64_t)(uintptr_t)&ps, 0, 0, 0, 0);
    PC_ASSERT(pause_wait_for(&ps.paused), "SetThreadActivity returned");
    klock();
    bool still = t->in_sync_wait && !t->finished;
    kunlock();
    PC_ASSERT(still, "the wait itself goes on");
}

PC_TEST_FORK(core_hle, pause_counts_a_thread_that_enters_a_wait_after_the_request) {
    PC_ASSERT(ensure_tls_mapped(), "mmap TLS_BASE");
    kernel_reset();
    kernel_init();
    static PauseTestState ps;
    KThread *t = kernel_create_main_thread((uint64_t)(uintptr_t)pause_condvar_waiter_entry, 0x10000, 44);
    klock();                  /* the target gets past the SVC's own pause point and stops at the kernel's lock */
    kernel_run_main(t, (uint64_t)(uintptr_t)&ps, 0, 0, 0, 0);
    PC_ASSERT(pause_wait_for(&ps.entered), "target runs");
    usleep(100000);
    PC_ASSERT(t->wait_kind == WAIT_NONE, "not waiting yet");
    t->pause_requested = true;  /* what SetThreadActivity leaves when it takes the lock first, before it waits */
    kunlock();
    bool paused = false;
    for (int i = 0; i < 4000 && !paused; i++) { usleep(500); klock(); paused = t->paused; kunlock(); }
    PC_ASSERT(paused, "the target counts as paused in its wait");
}

/* GetInfo (0x29) IDs 0-28 + unknown + virtual time */
PC_TEST_FORK(core_hle, kernel_get_info_all_ids_and_virtual_time) {
    kernel_reset();
    kernel_init();
    Cpu c = {0};

    g_program_id = 0x01008E20047DC000ull;

    static const uint32_t valid_ids[] = {
        0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 26, 27, 28
    };
    static const uint32_t invalid_ids[] = {24, 25, 29, 999};

    for (size_t i = 0; i < sizeof valid_ids / sizeof *valid_ids; i++) {
        c.x[1] = valid_ids[i];
        c.x[2] = 0xFFFF8001u;
        c.x[3] = 0;
        rt_svc(&c, 0x29, 0);
        PC_EQ_HEX(c.x[0], R_OK_SVC, "GetInfo valid id0");
        if (valid_ids[i] == 4) PC_EQ_HEX(c.x[1], HEAP_BASE, "GetInfo(4) HEAP_BASE");
        if (valid_ids[i] == 12) PC_EQ_HEX(c.x[1], GUEST_LO, "GetInfo(12) GUEST_LO");
        if (valid_ids[i] == 18) PC_EQ_HEX(c.x[1], g_program_id, "GetInfo(18) program_id");
        if (valid_ids[i] == 20) PC_EQ_HEX(c.x[1], TLS_BASE + TLS_SIZE - 0x1000, "GetInfo(20) user exc ctx");
    }

    for (size_t i = 0; i < sizeof invalid_ids / sizeof *invalid_ids; i++) {
        c.x[1] = invalid_ids[i];
        c.x[2] = 0xFFFF8001u;
        c.x[3] = 0;
        rt_svc(&c, 0x29, 0);
        PC_EQ_HEX(c.x[0], R_INVALID_ENUM, "GetInfo unknown id0 -> R_INVALID_ENUM");
    }

    /* Virtual time & rt_ticks */
    setenv("PAPERCUT_VIRTUAL_TIME", "1", 1);
    unsetenv("PAPERCUT_PROBE");
    PC_ASSERT(kernel_virtual_time_enabled(), "virtual time enabled");
    uint64_t t0 = kernel_virtual_now_ns();
    PC_EQ_U64(kernel_virtual_now_ns(), t0, "virtual clock freezes without frame advance");
    uint64_t tk0 = rt_ticks();
    kernel_virtual_time_advance_frame();
    uint64_t t1 = kernel_virtual_now_ns();
    uint64_t tk1 = rt_ticks();
    PC_EQ_U64(t1 - t0, 16666667ull, "advance_frame adds 16.666667ms");
    PC_ASSERT(tk1 > tk0, "rt_ticks advances with virtual frame");
}

/* ------------------------------------------------------------------ Bug Probes (PC_XFAIL) */

PC_TEST_FORK(core_hle, set_heap_size_requires_2mb_alignment) {
    kernel_reset();
    kernel_init();
    Cpu c = {0};
    c.x[1] = 0x1000ull; /* 4 KiB: not 2 MiB aligned */
    rt_svc(&c, 0x01, 0);
    PC_EQ_HEX(c.x[0], R_INVALID_ENUM, "SetHeapSize must reject unaligned 0x1000 size with R_INVALID_ENUM");
    PC_EQ_U64(kernel_heap_size(), 0, "unaligned reject leaves heap size unchanged");

    /* The size limit is checked before alignment, so oversized + unaligned is OutOfResource. */
    c.x[1] = HEAP_MAX + 0x1000ull;
    rt_svc(&c, 0x01, 0);
    PC_EQ_HEX(c.x[0], R_OUT_OF_RESOURCE,
              "SetHeapSize > HEAP_MAX returns R_OUT_OF_RESOURCE even when unaligned");
    PC_EQ_U64(kernel_heap_size(), 0, "oversized reject leaves heap size unchanged");
}

PC_TEST_FORK(core_hle, close_handle_rejects_invalid_and_double_close) {
    kernel_reset();
    kernel_init();
    Cpu c = {0};
    rt_svc(&c, 0x45, 0); /* CreateEvent */
    uint32_t ev_r = (uint32_t)c.x[2];
    c.x[0] = ev_r;
    rt_svc(&c, 0x16, 0);
    PC_EQ_HEX(c.x[0], R_OK_SVC, "first CloseHandle succeeds");
    c.x[0] = ev_r;
    rt_svc(&c, 0x16, 0);
    PC_EQ_HEX(c.x[0], R_INVALID_HANDLE, "double CloseHandle must return R_INVALID_HANDLE");

    c.x[0] = 0xDEADBEEFu;
    rt_svc(&c, 0x16, 0);
    PC_EQ_HEX(c.x[0], R_INVALID_HANDLE, "CloseHandle on invalid handle must return R_INVALID_HANDLE");
}

PC_TEST_FORK(core_hle, thread_svcs_reject_non_thread_handle_type) {
    kernel_reset();
    kernel_init();
    Cpu c = {0};
    rt_svc(&c, 0x45, 0); /* CreateEvent */
    uint32_t ev_r = (uint32_t)c.x[2];
    c.x[1] = ev_r;
    rt_svc(&c, 0x0C, 0); /* GetThreadPriority on KEvent */
    PC_EQ_HEX(c.x[0], R_INVALID_HANDLE, "GetThreadPriority must reject KEvent handle");
}

PC_TEST_FORK(core_hle, svc_memory_permission_attribute_and_bounds) {
    kernel_reset();
    kernel_init();
    Cpu c = {0};

    c.x[1] = 0x200000ull; /* 2 MiB heap */
    rt_svc(&c, 0x01, 0);
    PC_EQ_HEX(c.x[0], R_OK_SVC, "SetHeapSize(2MiB) succeeds");
    uint64_t heap_base = c.x[1];

    /* SetMemoryPermission on middle 4 KiB splits the region and updates perm */
    c.x[0] = heap_base + 0x1000ull;
    c.x[1] = 0x1000ull;
    c.x[2] = 1; /* R */
    rt_svc(&c, 0x02, 0);
    PC_EQ_HEX(c.x[0], R_OK_SVC, "SetMemoryPermission(R) on subrange succeeds");

    uint64_t qinfo[5] = {0};
    c.x[0] = (uint64_t)(uintptr_t)qinfo;
    c.x[2] = heap_base + 0x1000ull;
    rt_svc(&c, 0x06, 0);
    PC_EQ_HEX(c.x[0], R_OK_SVC, "QueryMemory on split subrange succeeds");
    PC_EQ_U64(qinfo[0], heap_base + 0x1000ull, "split region starts at subrange");
    PC_EQ_U64(qinfo[1], 0x1000ull, "split region size is 4 KiB");
    PC_EQ_U64(qinfo[3], 1ull, "split region perm is R (1)");

    /* Invalid perm, unaligned addr, zero size, out-of-bounds */
    c.x[0] = heap_base; c.x[1] = 0x1000ull; c.x[2] = 7;
    rt_svc(&c, 0x02, 0);
    PC_EQ_HEX(c.x[0], R_INVALID_ENUM, "SetMemoryPermission rejects invalid perm 7");

    c.x[0] = heap_base + 1; c.x[1] = 0x1000ull; c.x[2] = 3;
    rt_svc(&c, 0x02, 0);
    PC_EQ_HEX(c.x[0], R_INVALID_ADDRESS, "SetMemoryPermission rejects unaligned addr");

    c.x[0] = heap_base; c.x[1] = 0; c.x[2] = 3;
    rt_svc(&c, 0x02, 0);
    PC_EQ_HEX(c.x[0], 0xCA01u, "SetMemoryPermission rejects zero size");

    /* SetMemoryAttribute bounds */
    c.x[0] = heap_base; c.x[1] = 0x1000ull; c.x[2] = 0; c.x[3] = 0;
    rt_svc(&c, 0x03, 0);
    PC_EQ_HEX(c.x[0], R_OK_SVC, "SetMemoryAttribute on valid range succeeds");

    c.x[0] = 0x1000ull; c.x[1] = 0x1000ull;
    rt_svc(&c, 0x03, 0);
    PC_EQ_HEX(c.x[0], R_INVALID_ADDRESS, "SetMemoryAttribute rejects address below GUEST_LO");

    /* SynchronizePreemptionState */
    rt_svc(&c, 0x36, 0);
    PC_EQ_HEX(c.x[0], R_OK_SVC, "SynchronizePreemptionState returns R_OK");
}

PC_TEST_FORK(core_hle, svc_get_info_and_resource_limit) {
    kernel_reset();
    kernel_init();
    Cpu c = {0};

    c.x[1] = 10; c.x[2] = 0; c.x[3] = 0; /* TotalThreadTick */
    rt_svc(&c, 0x29, 0);
    PC_EQ_HEX(c.x[0], R_OK_SVC, "GetInfo(10 TotalThreadTick) succeeds");

    c.x[1] = 19; c.x[2] = 0; c.x[3] = 0; /* InitialProcessIdRange lo */
    rt_svc(&c, 0x29, 0);
    PC_EQ_HEX(c.x[0], R_OK_SVC, "GetInfo(19, 0) succeeds");
    PC_EQ_U64(c.x[1], 0x80ull, "InitialProcessIdRange lo == 0x80");

    c.x[1] = 19; c.x[2] = 0; c.x[3] = 2;
    rt_svc(&c, 0x29, 0);
    PC_EQ_HEX(c.x[0], R_INVALID_ENUM, "GetInfo(19, 2) rejects invalid id1");

    c.x[1] = 23; c.x[2] = 0; c.x[3] = 0; /* IsSvcPermitted */
    rt_svc(&c, 0x29, 0);
    PC_EQ_HEX(c.x[0], R_OK_SVC, "GetInfo(23 IsSvcPermitted) succeeds");
    PC_EQ_U64(c.x[1], 1ull, "IsSvcPermitted == 1");

    c.x[1] = 26; c.x[2] = 0; c.x[3] = 0; /* ResourceLimit */
    rt_svc(&c, 0x29, 0);
    PC_EQ_HEX(c.x[0], R_OK_SVC, "GetInfo(26 ResourceLimit) succeeds");
    uint32_t rl = (uint32_t)c.x[1];
    PC_ASSERT(rl != 0, "ResourceLimit handle is non-zero");

    for (uint32_t res = 0; res <= 4; res++) {
        c.x[1] = rl; c.x[2] = res;
        rt_svc(&c, 0x2E, 0); /* GetResourceLimitLimitValue */
        PC_EQ_HEX(c.x[0], R_OK_SVC, "GetResourceLimitLimitValue succeeds");
        PC_ASSERT(c.x[1] > 0, "resource limit > 0");

        c.x[1] = rl; c.x[2] = res;
        rt_svc(&c, 0x2F, 0); /* GetResourceLimitCurrentValue */
        PC_EQ_HEX(c.x[0], R_OK_SVC, "GetResourceLimitCurrentValue succeeds");

        c.x[1] = rl; c.x[2] = res;
        rt_svc(&c, 0x37, 0); /* GetResourceLimitPeakValue */
        PC_EQ_HEX(c.x[0], R_OK_SVC, "GetResourceLimitPeakValue succeeds");
    }

    c.x[1] = rl; c.x[2] = 5;
    rt_svc(&c, 0x2E, 0);
    PC_EQ_HEX(c.x[0], R_INVALID_ENUM, "GetResourceLimitLimitValue rejects resource > 4");

    c.x[1] = 0xDEADBEEFu; c.x[2] = 0;
    rt_svc(&c, 0x2F, 0);
    PC_EQ_HEX(c.x[0], R_INVALID_HANDLE, "GetResourceLimitCurrentValue rejects invalid handle");
}

PC_MAIN()
