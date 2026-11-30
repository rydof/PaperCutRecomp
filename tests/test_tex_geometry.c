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

    puts("test_tex_geometry: OK");
    return 0;
}
