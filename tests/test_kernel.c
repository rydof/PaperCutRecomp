#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#include "runtime/kernel.h"

void rt_fatal_trace(void) { abort(); }
int plat_cpu_count(void) { return 1; }

int main(void) {
    kernel_reset();
    KObject event = {.type = KOBJ_EVENT};
    uint32_t handle = kernel_new_handle(&event);
    assert(handle != 0);
    assert(handle_get(handle) == &event);

    klock();
    kernel_signal(&event);
    kunlock();
    assert(event.signaled);

    kernel_reset();
    assert(handle_get(handle) == NULL);

    puts("test_kernel: OK");
    return 0;
}
