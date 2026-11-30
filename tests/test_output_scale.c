// The ported Vulkan present path uses OutScale to size render targets. A no-op provider leaves that struct
// uninitialised, which turns 1920x1080 guest targets into clamped 1x1 Vulkan images.
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "compat/output_scale.h"

int main(void) {
    OutScale os;
    memset(&os, 0x7f, sizeof os);
    output_scale(1280, 720, false, &os);
    assert(os.sx == 1.0 && os.sy == 1.0);
    assert(os.scene_sx == 1.0 && os.scene_sy == 1.0);
    assert(os.shape == 1.0);
    assert(os.vx == 0.0 && os.vy == 0.0);
    assert(os.vw == 1280.0 && os.vh == 720.0);
    assert(os.crop[0] == 0.0 && os.crop[1] == 0.0);
    assert(os.crop[2] == 1.0 && os.crop[3] == 1.0);

    memset(&os, 0x7f, sizeof os);
    output_scale(960, 540, false, &os);
    output_scale_screen(1280, 720, 960, 540, &os);
    assert(os.vx == 0.0 && os.vy == 0.0);
    assert(os.vw == 1280.0 && os.vh == 720.0);
    assert(os.crop[0] == 0.0 && os.crop[1] == 0.0);
    assert(os.crop[2] == 1.0 && os.crop[3] == 1.0);

    puts("test_output_scale: OK");
    return 0;
}
