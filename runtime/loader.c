#include <stdio.h>
#include <string.h>

#include "loader.h"

bool loader_apply_relocations(uint8_t *image, const Relocation *relocations, size_t count,
                              char *error, size_t error_size) {
    if (!image || (!relocations && count)) {
        snprintf(error, error_size, "null relocation input");
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        const Relocation *relocation = &relocations[i];
        if (relocation->offset > 56) {
            snprintf(error, error_size, "relocation offset %llu is outside synthetic image",
                     (unsigned long long)relocation->offset);
            return false;
        }
        uint64_t *where = (uint64_t *)(void *)(image + relocation->offset);
        switch (relocation->type) {
            case R_AARCH64_RELATIVE:
                *where = relocation->addend;
                break;
            case R_AARCH64_GLOB_DAT:
            case R_AARCH64_JUMP_SLOT:
                *where = relocation->symbol + relocation->addend;
                break;
            default:
                snprintf(error, error_size, "unsupported relocation type %u", relocation->type);
                return false;
        }
    }
    return true;
}
