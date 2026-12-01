// The ported Vulkan present path uses OutScale to size render targets. A no-op provider leaves that struct
// uninitialised, which turns 1920x1080 guest targets into clamped 1x1 Vulkan images.
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "compat/output_scale.h"
#include "compat/settings.h"
#include "compat/window_size.h"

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

    /* Ultrawide 2560x1080 pillars to 1920x1080 centered */
    memset(&os, 0x7f, sizeof os);
    output_scale(2560, 1080, false, &os);
    assert(os.vx == 320.0 && os.vy == 0.0);
    assert(os.vw == 1920.0 && os.vh == 1080.0);

    /* Tall 1280x1024 letterboxes to 1280x720 centered */
    memset(&os, 0x7f, sizeof os);
    output_scale(1280, 1024, false, &os);
    assert(os.vx == 0.0 && os.vy == 152.0);
    assert(os.vw == 1280.0 && os.vh == 720.0);

    /* Default settings: automatic discrete GPU and HDR off */
    settings_load();
    assert(g_settings.gpu == -1);
    assert(g_settings.vsync == VSYNC_DEFAULT);
    assert(g_settings.hdr == HDR_OFF);

    /* Default window size 1280x720 when unset, or custom when set */
    g_settings.window_w = 0;
    g_settings.window_h = 0;
    WinSize ws = winsize_effective(false);
    assert(ws.w == 1280 && ws.h == 720);

    g_settings.window_w = 1920;
    g_settings.window_h = 1080;
    ws = winsize_effective(false);
    assert(ws.w == 1920 && ws.h == 1080);

    puts("test_output_scale: OK");
    return 0;
}
