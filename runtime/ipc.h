#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool ipc_header_valid(const uint32_t *header, size_t size,
                      char *error, size_t error_size);
