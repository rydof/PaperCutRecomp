#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "runtime/gamelib.h"
#include "runtime/dispatch.h"

static void synthetic_function(Cpu *c) { c->x[0] = 0x1234; }

int main(void) {
    uint64_t addrs[] = {0x7000001000ull, 0x7000002000ull};
    GuestFn fns[] = {synthetic_function, synthetic_function};
    PcGameModule module = {
        .name = "main",
        .base = 0x7000000000ull,
        .size = 0x3000,
        .build_id = "93a98177f8bc854f",
        .fn_addrs = addrs,
        .fn_ptrs = fns,
        .fn_count = 2,
    };
    PcGameTables tables = {.abi = PCGAME_ABI, .id = "synthetic", .modules = &module, .module_count = 1};

    char error[256];
    assert(dispatch_init(&tables, error, sizeof error));
    assert(dispatch_lookup(0x7000001000ull) == synthetic_function);
    assert(dispatch_lookup(0x7000003000ull) == NULL);

    module.fn_addrs = (uint64_t[]){0x7000002000ull, 0x7000001000ull};
    assert(!dispatch_init(&tables, error, sizeof error));
    assert(strstr(error, "sorted") != NULL);

    puts("test_dispatch: OK");
    return 0;
}
