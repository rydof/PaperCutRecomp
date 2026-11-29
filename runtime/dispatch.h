#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "gamelib.h"

bool dispatch_init(const PcGameTables *tables, char *error, size_t error_size);
GuestFn dispatch_lookup(uint64_t addr);
