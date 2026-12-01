#include <assert.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "runtime/kernel.h"

void rt_fatal_trace(void) { abort(); }
int plat_cpu_count(void) { return 1; }

uint64_t plat_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

void plat_sleep_until_ns(uint64_t t) {
    struct timespec ts = {.tv_sec = (time_t)(t / 1000000000ull), .tv_nsec = (long)(t % 1000000000ull)};
    while (nanosleep(&ts, &ts) < 0 && ts.tv_sec == 0 && ts.tv_nsec == 0) {}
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
uint64_t g_program_id;
uint32_t vi_vsync_handle(void) { return 0; }

static uint32_t g_pause_mutex, g_pause_key;
static _Atomic uint32_t g_pause_wait_result = 0xDEADBEEFu;

static void pause_waiter_entry(Cpu *c) {
    c->x[0] = (uint64_t)(uintptr_t)&g_pause_mutex;
    c->x[1] = (uint64_t)(uintptr_t)&g_pause_key;
    c->x[2] = 1;
    c->x[3] = -1;
    rt_svc(c, 0x1C, 0);
    atomic_store(&g_pause_wait_result, (uint32_t)c->x[0]);
}

static void pause_controller_entry(Cpu *c) {
    uint32_t h = (uint32_t)c->x[0];
    c->x[0] = h;
    c->x[1] = 1;  // paused
    rt_svc(c, 0x32, 0);
    c->x[0] = h;
    c->x[1] = 0;  // runnable
    rt_svc(c, 0x32, 0);
    c->x[0] = (uint64_t)(uintptr_t)&g_pause_key;
    c->x[1] = 1;
    rt_svc(c, 0x1D, 0);  // SignalProcessWideKey
}

static void test_pause_does_not_cancel_blocked_wait(void) {
    g_pause_mutex = 0;
    g_pause_key = 0;
    atomic_store(&g_pause_wait_result, 0xDEADBEEFu);

    KThread *waiter = kernel_create_main_thread((uint64_t)(uintptr_t)pause_waiter_entry, 0x10000, 44);
    KThread *controller = kernel_create_main_thread((uint64_t)(uintptr_t)pause_controller_entry, 0x10000, 10);
    controller->core = 1;
    kernel_run_main(waiter, 0, 0, 0, 0, 0);

    // The controller must not pause/signal before the waiter is actually parked. Without this barrier the signal
    // can be consumed with no waiter, and the test observes a timeout instead of the intended pause/resume path.
    bool waiting = false;
    for (int i = 0; i < 1000; i++) {
        klock();
        waiting = waiter->wait_kind == WAIT_CONDVAR;
        kunlock();
        if (waiting) break;
        usleep(1000);
    }
    assert(waiting);
    kernel_run_main(controller, waiter->handle, 0, 0, 0, 0);

    for (int i = 0; i < 1000; i++) {
        if (atomic_load(&g_pause_wait_result) != 0xDEADBEEFu) break;
        usleep(1000);
    }
    // Suspend/resume must leave a blocked synchronization wait intact: the SDK aborts on a cancelled or timed-out wait.
    assert(atomic_load(&g_pause_wait_result) == 0u);

    kernel_stop_threads(NULL);
    kernel_reset();
}

static void test_virtual_time(void) {
    setenv("PAPERCUT_VIRTUAL_TIME", "1", 1);
    kernel_reset();
    assert(kernel_virtual_time_enabled());
    uint64_t t0 = kernel_virtual_now_ns();
    uint64_t t1 = kernel_virtual_now_ns();
    assert(t1 == t0);
    uint64_t before = kernel_virtual_now_ns();
    kernel_virtual_time_advance_frame();
    uint64_t after = kernel_virtual_now_ns();
    assert(after - before == 16666667ull);
    uint64_t tk0 = rt_ticks();
    kernel_virtual_time_advance_frame();
    uint64_t tk1 = rt_ticks();
    assert(tk1 > tk0);
    unsetenv("PAPERCUT_VIRTUAL_TIME");
    kernel_reset();
}

int main(void) {
    kernel_reset();
    KObject event = {.type = KOBJ_EVENT};
    uint32_t handle = kernel_new_handle(&event);
    assert(handle != 0);
    assert(handle_get(handle) == &event);

    klock();
    kernel_signal(&event);
    kunlock();
    assert(event.signaled);

    kernel_reset();
    assert(handle_get(handle) == NULL);

    test_pause_does_not_cancel_blocked_wait();
    test_virtual_time();

    puts("test_kernel: OK");
    return 0;
}
