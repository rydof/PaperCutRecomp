#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "runtime/ipc.h"

int main(void) {
    char error[256];
    assert(ipc_header_valid((uint32_t[]){0, 1, 0, 0}, 16, error, sizeof error));
    assert(!ipc_header_valid((uint32_t[]){0}, 4, error, sizeof error));
    assert(strstr(error, "too short") != NULL);

    puts("test_ipc: OK");
    return 0;
}
