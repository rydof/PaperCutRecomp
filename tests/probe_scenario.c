// Scenario fixture for end-to-end probe tests. Emits a deterministic trace, then exits/faults/hangs.
// Not part of the recompiled game or its runtime; only used by tools/test_probe.py.
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "trace.h"

static void boot_events(void) {
    trace_init();
    trace_set_context(0x50, 0x7000001000ull, "main+0x0");
    trace_milestone("loader_done");
    trace_milestone("main_entered");
    trace_thread(0x50, 0x7000001000ull, true, 0x7000001000ull);
    trace_mem(0x7240000000ull, 0x100000ull, "SetHeapSize");
    trace_svc(0x01, 0, false);
    trace_set_context(0x51, 0x7000002000ull, "sm_GetService+0x10");
    trace_ipc("sm:", 1, 0, false);
    trace_milestone("first_service_connect");
    trace_set_context(0x52, 0x7000003000ull, "vi_Initialize+0x20");
    trace_ipc("vi:", 3, 0, false);
    trace_mem(0x7100000000ull, 0x4000ull, "MapSharedMemory");
    for (int i = 0; i < 16; i++) trace_svc(0x0b, 0, false);  // heartbeat crosses an 8-event boundary
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    boot_events();
    if (!strcmp(argv[1], "clean")) {
        trace_milestone("first_present");
        trace_dump_to_path();
        return 0;
    }
    if (!strcmp(argv[1], "fault")) {
        trace_set_context(0x52, 0x7000003456ull, "nvdrv_QueryEvent+0x40");
        trace_ipc("nnvo:", 7, 0xdead, true);
        uint64_t regs[8] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
        trace_fault("unimplemented service", 0x7000003456ull, regs, 8, "aa bb cc dd ee ff 00 11");
        trace_dump_to_path();
        raise(SIGABRT);
        _exit(134);
    }
    if (!strcmp(argv[1], "timeout") || !strcmp(argv[1], "hang")) {
        for (;;) pause();
    }
    return 2;
}
