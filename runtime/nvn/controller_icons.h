#ifndef NVN_CONTROLLER_ICONS_H
#define NVN_CONTROLLER_ICONS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "runtime/nvn/controller_atlas_map.h"
#include "runtime/compat/settings.h"

typedef struct {
    uint16_t atlas_index;
    uint16_t width;
    uint16_t height;
    uint32_t nvn_format;
    uint64_t level0_fnv1a_64;
} ControllerAtlasEntry;

uint64_t controller_icons_fnv1a_64_update(uint64_t h, const void *data, size_t len);

uint64_t controller_icons_fnv1a_64(const void *data, size_t len);

bool controller_icons_has_dim(uint32_t w, uint32_t h, uint32_t nvn_fmt);

const ControllerAtlasEntry *controller_icons_match(uint32_t w, uint32_t h, uint32_t nvn_fmt, uint64_t fnv1a_hash);

void controller_icons_decode_bc3(const uint8_t *src_blocks, uint32_t w, uint32_t h, uint8_t *dst_rgba8);

bool controller_icons_patch_atlas(const ControllerAtlasEntry *entry, const uint8_t *src_level0, size_t src_bytes,
                                  uint8_t *dst_rgba8, int ctrl_type);

#endif
