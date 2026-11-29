#pragma once
#include <stddef.h>
#include <stdint.h>
#include "cpu.h"

#define PCGAME_ABI 1

#if defined(_WIN32)
#define PCGAME_EXPORT __declspec(dllexport)
#else
#define PCGAME_EXPORT __attribute__((visibility("default")))
#endif

typedef struct {
    const char *name;
    uint64_t base;
    uint64_t size;
    const char *build_id;
    const uint64_t *fn_addrs;
    const GuestFn *fn_ptrs;
    size_t fn_count;
} PcGameModule;

typedef struct {
    uint32_t abi;
    const char *id;
    const PcGameModule *modules;
    size_t module_count;
} PcGameTables;

PCGAME_EXPORT const PcGameTables *pcgame_get_tables(void);
