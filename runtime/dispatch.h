#pragma once
#include "gamelib.h"
void dispatch_init(const PcGameTables *tables);
GuestFn dispatch_lookup(uint64_t addr);
