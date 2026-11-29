#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "runtime/loader.h"

int main(void) {
    uint8_t image[64] = {0};
    Relocation rel[] = {
        {.offset = 0, .type = R_AARCH64_RELATIVE, .addend = 0x1234},
        {.offset = 8, .type = R_AARCH64_GLOB_DAT, .symbol = 0x5678},
    };
    char error[256];
    assert(loader_apply_relocations(image, rel, 2, error, sizeof error));
    assert(*(uint64_t *)image == 0x1234);
    assert(*(uint64_t *)(image + 8) == 0x5678);

    Relocation bad[] = {{.offset = 64, .type = R_AARCH64_RELATIVE, .addend = 1}};
    assert(!loader_apply_relocations(image, bad, 1, error, sizeof error));
    assert(strstr(error, "outside") != NULL);

    puts("test_loader: OK");
    return 0;
}
