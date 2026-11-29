#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "dispatch.h"

#define MAX_MODULES 16

typedef struct {
    const uint64_t *addrs;
    const GuestFn *fns;
    size_t count;
} FnTable;

static FnTable tables[MAX_MODULES];
static size_t table_count;

bool dispatch_init(const PcGameTables *tables_in, char *error, size_t error_size) {
    if (!tables_in) {
        snprintf(error, error_size, "null game-library tables");
        return false;
    }
    if (tables_in->abi != PCGAME_ABI) {
        snprintf(error, error_size, "unsupported pcgame ABI %u", tables_in->abi);
        return false;
    }
    if (!tables_in->modules || tables_in->module_count > MAX_MODULES) {
        snprintf(error, error_size, "invalid pcgame module table");
        return false;
    }

    table_count = 0;
    for (size_t i = 0; i < tables_in->module_count; i++) {
        const PcGameModule *module = &tables_in->modules[i];
        if (!module->name || !module->build_id || !module->fn_addrs || !module->fn_ptrs) {
            snprintf(error, error_size, "module %zu has null ABI field", i);
            return false;
        }
        for (size_t j = 0; j < i; j++) {
            if (!strcmp(tables_in->modules[j].name, module->name)) {
                snprintf(error, error_size, "duplicate module name %s", module->name);
                return false;
            }
        }
        for (size_t j = 1; j < module->fn_count; j++) {
            if (module->fn_addrs[j - 1] >= module->fn_addrs[j]) {
                snprintf(error, error_size, "function addresses are not strictly sorted in %s", module->name);
                return false;
            }
        }
        if (module->fn_count) {
            tables[table_count++] = (FnTable){module->fn_addrs, module->fn_ptrs, module->fn_count};
        }
    }
    return true;
}

GuestFn dispatch_lookup(uint64_t addr) {
    for (size_t t = 0; t < table_count; t++) {
        size_t lo = 0;
        size_t hi = tables[t].count;
        while (lo < hi) {
            size_t mid = lo + (hi - lo) / 2;
            if (tables[t].addrs[mid] < addr) lo = mid + 1;
            else hi = mid;
        }
        if (lo < tables[t].count && tables[t].addrs[lo] == addr) return tables[t].fns[lo];
    }
    return NULL;
}
