// A guest NVNtexture object can be reinitialised with different dimensions. Its cached Vulkan image must be
// recreated when that happens; otherwise present captures read a stale 1x1 image instead of the real frame.
#include <assert.h>
#include <stdio.h>

#include "runtime/nvn/vulkan/tex_geometry.h"

int main(void) {
    NvnTexture t = {0};
    TexBackend b = {0};
    t.width = 1920;
    t.height = 1080;
    t.format = 0x44;
    t.target = 1;

    tex_geometry_record(&t, &b);
    assert(!tex_geometry_changed(&t, &b));

    t.width = 1;
    t.height = 1;
    assert(tex_geometry_changed(&t, &b));

    // Block-compressed formats (BC1/BC3/ASTC) must never be resolution-scaled.
    NvnTexture bc1 = {.width = 1024, .height = 576, .format = 0x41, .target = 1, .flags = 8};
    assert(tex_format_is_block_compressed(&bc1));
    NvnTexture bc3 = {.width = 1024, .height = 576, .format = 0x44, .target = 1, .flags = 8};
    assert(tex_format_is_block_compressed(&bc3));
    NvnTexture astc = {.width = 1024, .height = 576, .format = 0x7d, .target = 1, .flags = 8};
    assert(tex_format_is_block_compressed(&astc));
    // Uncompressed render target formats remain eligible for resolution scaling.
    NvnTexture rgba8 = {.width = 1920, .height = 1080, .format = 0x25, .target = 1, .flags = 9};
    assert(!tex_format_is_block_compressed(&rgba8));
    NvnTexture rgba16f = {.width = 1920, .height = 1080, .format = 0x2d, .target = 1, .flags = 8};
    assert(!tex_format_is_block_compressed(&rgba16f));

    puts("test_tex_geometry: OK");
    return 0;
}
