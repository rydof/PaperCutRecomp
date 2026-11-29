#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    KOBJ_INVALID = 0,
    KOBJ_EVENT = 1,
    KOBJ_THREAD = 2,
    KOBJ_SESSION = 3,
} KernelObjectType;

bool kernel_init(char *error, size_t error_size);
void kernel_reset(void);
uint32_t kernel_create_handle(KernelObjectType type);
KernelObjectType kernel_handle_type(uint32_t handle);
bool kernel_close_handle(uint32_t handle);
size_t kernel_handle_count(void);
bool kernel_svc_log(uint32_t svc, uint64_t pc, uint64_t lr,
                    char *error, size_t error_size);
