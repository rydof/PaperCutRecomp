#include <stdio.h>

#include "ipc.h"

bool ipc_header_valid(const uint32_t *header, size_t size,
                      char *error, size_t error_size) {
    if (!header) {
        snprintf(error, error_size, "HIPC header is null");
        return false;
    }
    if (size < 16) {
        snprintf(error, error_size, "HIPC header is too short: %zu", size);
        return false;
    }
    if (size % 4 != 0) {
        snprintf(error, error_size, "HIPC header size is not word-aligned: %zu", size);
        return false;
    }
    return true;
}
