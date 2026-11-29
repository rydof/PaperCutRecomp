#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "runtime/kernel.h"

int main(void) {
    char error[256];
    assert(kernel_init(error, sizeof error));
    uint32_t handle = kernel_create_handle(KOBJ_EVENT);
    assert(handle != 0);
    assert(kernel_handle_type(handle) == KOBJ_EVENT);
    assert(kernel_close_handle(handle));
    assert(kernel_handle_type(handle) == KOBJ_INVALID);

    kernel_reset();
    assert(kernel_handle_count() == 0);
    assert(!kernel_svc_log(0x7F, 0x7000001000ull, 0x7000002000ull, error, sizeof error));
    assert(strstr(error, "svc=0x7f") != NULL);

    puts("test_kernel: OK");
    return 0;
}
