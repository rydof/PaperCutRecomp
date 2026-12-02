// Track the guest texture geometry a Vulkan backend image was created from.
#pragma once
#include "vk.h"

void tex_geometry_record(const NvnTexture *t, TexBackend *b);
bool tex_geometry_changed(const NvnTexture *t, const TexBackend *b);
bool tex_format_is_block_compressed(const NvnTexture *t);
