#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "../ipc.h"

bool fs_service_init(const char *romfs_root, char *error, size_t error_size);
Service *fs_service_new(void);
