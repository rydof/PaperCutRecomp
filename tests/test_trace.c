// Failing-first tests for the boot probe tracing layer.
// Each scenario runs in its own process so env-cached configuration is fresh.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "trace.h"

static char *dump_json(void) {
    char *buf = NULL;
    size_t len = 0;
    FILE *f = open_memstream(&buf, &len);
    assert(f);
    trace_dump_json(f);
    fclose(f);
    return buf;
}

static void scenario_disabled(void) {
    unsetenv("PAPERCUT_TRACE");
    unsetenv("PAPERCUT_TRACE_RING");
    trace_init();
    assert(!trace_enabled());
    trace_set_context(0x50, 0x7000001234ull, "fn+0x10");
    trace_milestone("loader_done");
    trace_ipc("vi:", 3, 0, false);
    assert(trace_tick() == 0);
    char *j = dump_json();
    assert(strstr(j, "\"enabled\":false"));
    assert(strstr(j, "\"events\":[]"));
    assert(strstr(j, "\"ipc_calls\":0"));
    free(j);
}

static void scenario_ring(void) {
    setenv("PAPERCUT_TRACE", "1", 1);
    setenv("PAPERCUT_TRACE_RING", "4", 1);
    trace_init();
    assert(trace_enabled());
    for (int i = 1; i <= 6; i++) {
        char name[32];
        snprintf(name, sizeof name, "stage%d", i);
        trace_milestone(name);
    }
    assert(trace_tick() == 6);
    char *j = dump_json();
    assert(strstr(j, "\"tick\":6"));
    assert(strstr(j, "\"seq\":3"));
    assert(strstr(j, "\"seq\":6"));
    assert(!strstr(j, "\"seq\":2"));
    int n = 0;
    for (char *p = j; (p = strstr(p, "\"seq\":")); p++) n++;
    assert(n == 4);  // bounded to the last PAPERCUT_TRACE_RING events
    free(j);
}

static void scenario_counters(void) {
    setenv("PAPERCUT_TRACE", "1", 1);
    setenv("PAPERCUT_TRACE_RING", "8", 1);
    trace_init();
    trace_set_context(0x50, 0x7000001000ull, "main+0x0");
    trace_milestone("first_present");
    trace_milestone("real_frame");
    trace_milestone("loader_done");  // must not regress deepest_stage
    assert(trace_stage_reached("first_present"));
    assert(trace_stage_reached("real_frame"));
    assert(trace_stage_reached("main_entered"));  // earlier stages are implied by the deepest one
    assert(!trace_stage_reached("not_a_stage"));
    trace_ipc("vi:", 1, 0, false);
    trace_ipc("vi:", 2, 0, false);
    trace_ipc("nnvo", 7, 0xdead, true);
    trace_function(0x7000001000ull);
    trace_function(0x7000001000ull);
    trace_function(0x7000002000ull);
    char *j = dump_json();
    assert(strstr(j, "\"ipc_calls\":3"));
    assert(strstr(j, "\"distinct_services\":2"));
    assert(strstr(j, "\"distinct_unimplemented\":1"));
    assert(strstr(j, "\"distinct_functions\":2"));
    assert(strstr(j, "\"deepest_stage\":\"real_frame\""));
    assert(strstr(j, "\"nnvo\""));
    free(j);
}

static void scenario_fault(void) {
    setenv("PAPERCUT_TRACE", "1", 1);
    setenv("PAPERCUT_TRACE_RING", "8", 1);
    trace_init();
    trace_set_context(0x50, 0x7000001234ull, "main+0x20");
    assert(!trace_fault_recorded());
    uint64_t regs[4] = {0x11, 0x22, 0x33, 0x44};
    trace_fault("bad memory access", 0xdeadbeefull, regs, 4, "aa bb cc dd ee ff 00 11");
    assert(trace_fault_recorded());
    char *j = dump_json();
    assert(strstr(j, "\"fault\":{\"type\":\"bad memory access\""));
    assert(strstr(j, "\"address\":\"0xdeadbeef\""));
    assert(strstr(j, "\"x0\":\"0x11\""));
    assert(strstr(j, "\"code_context\":\"aa bb cc dd ee ff 00 11\""));
    assert(strstr(j, "\"last_guest_pc\":{\"addr\":\"0x7000001234\""));
    assert(strstr(j, "\"symbol_or_offset\":\"main+0x20\""));
    free(j);
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    if (!strcmp(argv[1], "disabled")) scenario_disabled();
    else if (!strcmp(argv[1], "ring")) scenario_ring();
    else if (!strcmp(argv[1], "counters")) scenario_counters();
    else if (!strcmp(argv[1], "fault")) scenario_fault();
    else return 2;
    return 0;
}
