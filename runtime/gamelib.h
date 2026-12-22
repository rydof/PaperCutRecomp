#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "cpu.h"

#define PCGAME_ABI 2
#if defined(_WIN32)
#define PCGAME_NAME "pcgame.dll"
#define PCGAME_EXPORT __declspec(dllexport)
#elif defined(__APPLE__)
#define PCGAME_NAME "pcgame.dylib"
#define PCGAME_EXPORT __attribute__((visibility("default")))
#else
#define PCGAME_NAME "pcgame.so"
#define PCGAME_EXPORT __attribute__((visibility("default")))
#endif

typedef struct {
    const char *name;
    uint64_t base;
    uint64_t size;
    const char *build_id;
    const uint64_t *fn_addrs;
    const GuestFn *fn_ptrs;
    const uint64_t *fn_count;
} PcGameModule;

typedef struct {
    uint32_t abi;
    const char *id;
    const PcGameModule *modules;
    size_t module_count;
    const char *version;
} PcGameTables;

PCGAME_EXPORT const PcGameTables *pcgame_get_tables(void);

bool gamelib_load(const char *path, char *error, size_t error_size);
const PcGameTables *gamelib_tables(void);
const char *gamelib_cpu_problem(void);
bool gamelib_present(const char *path);
bool gamelib_abi_current(const char *path);
