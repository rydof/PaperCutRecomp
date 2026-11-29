#pragma once
#include <stdint.h>

typedef struct Cpu {
    uint64_t x[32];
    uint64_t sp;
    uint64_t pc;
    uint64_t nzcv;
} Cpu;

typedef void (*GuestFn)(Cpu *);
