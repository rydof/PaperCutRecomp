#include "gamelib.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <unistd.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#endif
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static const PcGameTables *g_tables;
static char g_error[256];

const PcGameTables *gamelib_tables(void) { return g_tables; }

static bool exists(const char *p) { FILE *f = fopen(p, "rb"); if (f) fclose(f); return f != NULL; }

static bool get_exe_dir(char *out, size_t size) {
#ifdef _WIN32
    DWORD n = GetModuleFileNameA(NULL, out, (DWORD)size);
    if (n == 0 || n >= size) return false;
    char *sep = strrchr(out, '\\');
    char *fsep = strrchr(out, '/');
    if (fsep && (!sep || fsep > sep)) sep = fsep;
    if (!sep) return false;
    *sep = '\0';
    return true;
#elif defined(__APPLE__)
    uint32_t sz = (uint32_t)size;
    if (_NSGetExecutablePath(out, &sz) != 0) return false;
    char *sep = strrchr(out, '/');
    if (!sep) return false;
    *sep = '\0';
    return true;
#else
    ssize_t n = readlink("/proc/self/exe", out, size - 1);
    if (n <= 0 || (size_t)n >= size) return false;
    out[n] = '\0';
    char *sep = strrchr(out, '/');
    if (!sep) return false;
    *sep = '\0';
    return true;
#endif
}

static bool get_data_dir(char *out, size_t size) {
#ifdef _WIN32
    const char *local = getenv("LOCALAPPDATA");
    if (local && *local) {
        snprintf(out, size, "%s\\PaperCut", local);
        return true;
    }
    char exe_dir[1024];
    if (get_exe_dir(exe_dir, sizeof exe_dir)) {
        snprintf(out, size, "%s\\data", exe_dir);
        return true;
    }
    return false;
#elif defined(__APPLE__)
    const char *home = getenv("HOME");
    if (home && *home) {
        snprintf(out, size, "%s/Library/Application Support/PaperCut", home);
        return true;
    }
    return false;
#else
    const char *xdg = getenv("XDG_DATA_HOME");
    if (xdg && *xdg) {
        snprintf(out, size, "%s/PaperCut", xdg);
        return true;
    }
    const char *home = getenv("HOME");
    if (home && *home) {
        snprintf(out, size, "%s/.local/share/PaperCut", home);
        return true;
    }
    return false;
#endif
}

static bool resolve_gamelib_path(const char *path, char *out, size_t size) {
    const char *env = getenv("PAPERCUT_GAME_LIB");
    if (env && *env) {
        snprintf(out, size, "%s", env);
        return exists(out);
    }
    if (path && *path && exists(path)) {
        snprintf(out, size, "%s", path);
        return true;
    }
    snprintf(out, size, "build/" PCGAME_NAME);
    if (exists(out)) return true;

    char dir[1024];
    if (get_exe_dir(dir, sizeof dir)) {
        snprintf(out, size, "%s/" PCGAME_NAME, dir);
        if (exists(out)) return true;
    }
    if (get_data_dir(dir, sizeof dir)) {
        snprintf(out, size, "%s/" PCGAME_NAME, dir);
        if (exists(out)) return true;
    }
    snprintf(out, size, "build/" PCGAME_NAME);
    return false;
}

bool gamelib_present(const char *path) {
    if (g_tables) return true;
    char lib[1100];
    return resolve_gamelib_path(path, lib, sizeof lib);
}

bool gamelib_abi_current(const char *path) {
    if (g_tables) return g_tables->abi == PCGAME_ABI;
    char lib[1100];
    if (!resolve_gamelib_path(path, lib, sizeof lib)) return false;
    char *slash = strrchr(lib, '/');
    char *bslash = strrchr(lib, '\\');
    char *sep = (!slash || (bslash && bslash > slash)) ? bslash : slash;
    char stamp[1100];
    if (sep) {
        size_t dir_len = (size_t)(sep - lib) + 1;
        if (dir_len + sizeof("pcgame.abi") > sizeof(stamp)) return false;
        memcpy(stamp, lib, dir_len);
        memcpy(stamp + dir_len, "pcgame.abi", sizeof("pcgame.abi"));
    } else {
        snprintf(stamp, sizeof(stamp), "pcgame.abi");
    }
    FILE *f = fopen(stamp, "rb");
    if (!f) return false;
    unsigned abi = 0;
    int ok = fscanf(f, "%u", &abi);
    fclose(f);
    return ok == 1 && abi == PCGAME_ABI;
}

bool gamelib_load(const char *path, char *error, size_t error_size) {
    if (g_tables) return true;
    char lib[1100];
    resolve_gamelib_path(path, lib, sizeof lib);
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
