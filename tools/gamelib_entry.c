#include "runtime/gamelib.h"

static const PcGameTables tables = {PCGAME_ABI, "dev", NULL, 0};

PCGAME_EXPORT const PcGameTables *pcgame_get_tables(void) {
    return &tables;
}
