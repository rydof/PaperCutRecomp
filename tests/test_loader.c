#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "runtime/rt.h"

typedef struct {
    uint32_t name;
    uint8_t info, other;
    uint16_t shndx;
    uint64_t value, size;
} TestElf64Sym;

int main(void) {
    TestElf64Sym symbols[] = {
        {0},
        {.name = 1, .info = 0x12, .shndx = 1, .value = 0x100, .size = 0x20},
    };
    const char strings[] = "\0entry\0";
    g_nmodules = 1;
    g_modules[0] = (Module){
        .name = "main",
        .base = 0x7000000000ull,
        .size = 0x1000,
        .symtab = (uint64_t)(uintptr_t)symbols,
        .strtab = (uint64_t)(uintptr_t)strings,
        .nsyms = 2,
    };

    assert(loader_find_symbol_in("main", "entry") == 0x7000000100ull);
    uint64_t offset = 0;
    assert(strcmp(loader_symbol_at(0x7000000104ull, &offset), "entry") == 0);
    assert(offset == 4);
    assert(loader_symbol_at(0x7000002000ull, NULL) == NULL);

    puts("test_loader: OK");
    return 0;
}
