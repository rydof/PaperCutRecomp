#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define R_AARCH64_RELATIVE 1027
#define R_AARCH64_GLOB_DAT 1025
#define R_AARCH64_JUMP_SLOT 1026

typedef struct {
    uint64_t offset;
    uint32_t type;
    uint64_t addend;
    uint64_t symbol;
} Relocation;

bool loader_apply_relocations(uint8_t *image, const Relocation *relocations, size_t count,
                              char *error, size_t error_size);
