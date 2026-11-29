#include <stdio.h>
#include <string.h>

#include "kernel.h"

#define MAX_HANDLES 4096

static KernelObjectType handles[MAX_HANDLES];
static size_t handle_count;

bool kernel_init(char *error, size_t error_size) {
    (void)error;
    (void)error_size;
    kernel_reset();
    return true;
}

void kernel_reset(void) {
    memset(handles, 0, sizeof handles);
    handle_count = 0;
}

uint32_t kernel_create_handle(KernelObjectType type) {
    for (uint32_t i = 1; i < MAX_HANDLES; i++) {
        if (handles[i] == KOBJ_INVALID) {
            handles[i] = type;
            handle_count++;
            return i;
        }
    }
    return 0;
}

KernelObjectType kernel_handle_type(uint32_t handle) {
    if (handle == 0 || handle >= MAX_HANDLES) return KOBJ_INVALID;
    return handles[handle];
}

bool kernel_close_handle(uint32_t handle) {
    if (kernel_handle_type(handle) == KOBJ_INVALID) return false;
    handles[handle] = KOBJ_INVALID;
    handle_count--;
    return true;
}

size_t kernel_handle_count(void) {
    return handle_count;
}

bool kernel_svc_log(uint32_t svc, uint64_t pc, uint64_t lr,
                    char *error, size_t error_size) {
    snprintf(error, error_size, "[svc] unknown svc=0x%x pc=%llx lr=%llx",
             svc, (unsigned long long)pc, (unsigned long long)lr);
    return false;
}
