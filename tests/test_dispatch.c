#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "runtime/dispatch.h"

static void synthetic_function(Cpu *c) { c->x[0] = 0x1234; }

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

    puts("test_dispatch: OK");
    return 0;
}
