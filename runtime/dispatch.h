#pragma once
#include "gamelib.h"
void dispatch_init(const PcGameTables *tables);
GuestFn dispatch_lookup(uint64_t addr);
// Replace a generated function at a known guest address with a host implementation. Internal guest calls are
// direct, so HLE import slots cannot intercept them; address overrides can.
void dispatch_override(uint64_t addr, GuestFn fn);
