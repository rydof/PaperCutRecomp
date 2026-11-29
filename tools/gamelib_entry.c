// Entry of the generated game-code library: module layout and function tables.
#include "gamelib.h"

#ifndef _WIN32
__attribute__((visibility("hidden")))
#endif
int simd_fma_unfused;
volatile int g_fnprof;
void fnprof_hit(uint64_t a, uint64_t l, uint64_t x) { (void)a; (void)l; (void)x; }

extern const PcGameModule pcgame_modules[];
extern const size_t pcgame_module_count;
extern const char pcgame_version[];

PCGAME_EXPORT const PcGameTables *pcgame_get_tables(void) {
    static PcGameTables t;
    if (!t.modules) {
        t.abi = PCGAME_ABI;
        t.id = "papercut";
        t.modules = pcgame_modules;
        t.module_count = pcgame_module_count;
        t.version = pcgame_version;
    }
    return &t;
}
