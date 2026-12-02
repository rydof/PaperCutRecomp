#include "gamelib.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static const PcGameTables *g_tables;
static char g_error[256];

const PcGameTables *gamelib_tables(void) { return g_tables; }

static bool exists(const char *p) { FILE *f = fopen(p, "rb"); if (f) fclose(f); return f != NULL; }

bool gamelib_present(const char *path) {
    if (g_tables) return true;
    const char *env = getenv("PAPERCUT_GAME_LIB");
    return (env && exists(env)) || (path && exists(path)) || exists("build/" PCGAME_NAME);
}

bool gamelib_load(const char *path, char *error, size_t error_size) {
    if (g_tables) return true;
    char lib[1100];
    const char *env = getenv("PAPERCUT_GAME_LIB");
    if (env && *env) snprintf(lib, sizeof lib, "%s", env);
    else if (path && exists(path)) snprintf(lib, sizeof lib, "%s", path);
    else snprintf(lib, sizeof lib, "build/" PCGAME_NAME);
#ifdef _WIN32
    HMODULE h = LoadLibraryA(lib);
    if (!h) { snprintf(error, error_size, "cannot load %s (err %lu)", lib, (unsigned long)GetLastError()); return false; }
    const PcGameTables *(*entry)(void) = (const PcGameTables *(*)(void))(uintptr_t)GetProcAddress(h, "pcgame_get_tables");
    if (!entry) { FreeLibrary(h); snprintf(error, error_size, "%s has no pcgame_get_tables", lib); return false; }
#else
    void *h = dlopen(lib, RTLD_NOW | RTLD_LOCAL);
    if (!h) { snprintf(error, error_size, "cannot load %s: %s", lib, dlerror()); return false; }
    const PcGameTables *(*entry)(void) = (const PcGameTables *(*)(void))(uintptr_t)dlsym(h, "pcgame_get_tables");
    if (!entry) { dlclose(h); snprintf(error, error_size, "%s has no pcgame_get_tables", lib); return false; }
#endif
    const PcGameTables *t = entry();
    if (!t) { snprintf(error, error_size, "%s returned null tables", lib); return false; }
    if (t->abi != PCGAME_ABI) { snprintf(error, error_size, "%s has ABI %u, expected %u", lib, t->abi, PCGAME_ABI); return false; }
    if (!t->modules || !t->module_count) { snprintf(error, error_size, "%s has no modules", lib); return false; }
    g_tables = t;
    snprintf(g_error, sizeof g_error, "%s", lib);
    return true;
}

const char *gamelib_cpu_problem(void) { return NULL; }
