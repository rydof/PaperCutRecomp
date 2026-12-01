#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "runtime/dispatch.h"

void rt_thread_pause_point(void) {}
void *kernel_current_thread(void) { return NULL; }
const char *loader_symbol_at(uint64_t addr, uint64_t *offset) { (void)addr; if (offset) *offset = 0; return NULL; }
void rt_fatal_trace(void) { abort(); }

static void synthetic_function(Cpu *c) { c->x[0] = 0x1234; }
static void overriding_function(Cpu *c) { c->x[0] = 0x5678; }

int main(void) {
    const uint64_t addrs[] = {0x7000001000ull, 0x7000002000ull};
    const GuestFn fns[] = {synthetic_function, synthetic_function};
    const uint64_t function_count = 2;
    const PcGameModule module = {
        .name = "main",
        .base = 0x7000000000ull,
        .size = 0x3000,
        .build_id = "93a98177f8bc854f",
        .fn_addrs = addrs,
        .fn_ptrs = fns,
        .fn_count = &function_count,
    };
    const PcGameTables tables = {
        .abi = PCGAME_ABI,
        .id = "synthetic",
        .modules = &module,
        .module_count = 1,
    };

    dispatch_init(&tables);
    assert(dispatch_lookup(0x7000001000ull) == synthetic_function);
    assert(dispatch_lookup(0x7000002000ull) == synthetic_function);
    assert(dispatch_lookup(0x7000003000ull) == NULL);

    // A host HLE replacement must win over the generated function at a known guest address; internal calls
    // to functions such as BpBinder::transact are direct and never pass through an imported HLE slot.
    dispatch_override(0x7000001000ull, overriding_function);
    assert(dispatch_lookup(0x7000001000ull) == overriding_function);
    assert(dispatch_lookup(0x7000002000ull) == synthetic_function);

    // rt_dispatch fast-path cache: repeated calls, override invalidation, and dispatch_init invalidation.
    Cpu cpu = {0};
    cpu.pc = 0x7000002000ull;
    rt_dispatch(&cpu);
    assert(cpu.x[0] == 0x1234);
    cpu.x[0] = 0;
    rt_dispatch(&cpu);
    assert(cpu.x[0] == 0x1234);

    dispatch_override(0x7000002000ull, overriding_function);
    cpu.x[0] = 0;
    rt_dispatch(&cpu);
    assert(cpu.x[0] == 0x5678);

    dispatch_init(&tables);
    cpu.x[0] = 0;
    cpu.pc = 0x7000002000ull;
    rt_dispatch(&cpu);
    assert(cpu.x[0] == 0x5678);

    puts("test_dispatch: OK");
    return 0;
}
