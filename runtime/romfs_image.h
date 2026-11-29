// Adapted from Savage Wind Recomp runtime/romfs_build.h and romfs_image.h.
// Copyright (c) 2026 Revivedx and the Savage Wind Recomp contributors.
// SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

typedef struct RomfsImage RomfsImage;

RomfsImage *romfs_image_open(const char *dir, char *error, size_t error_size);
uint64_t romfs_image_size(const RomfsImage *image);
ssize_t romfs_image_pread(RomfsImage *image, void *dst, uint64_t size, uint64_t offset);
void romfs_image_close(RomfsImage *image);
