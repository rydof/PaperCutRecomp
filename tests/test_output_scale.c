// The ported Vulkan present path uses OutScale to size render targets. A no-op provider leaves that struct
// uninitialised, which turns 1920x1080 guest targets into clamped 1x1 Vulkan images.
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "compat/output_scale.h"
#include "compat/settings.h"
#include "compat/window_size.h"

bool fsr3_available(void) { return false; }
bool vk_dlss_available(void) { return false; }
bool vk_dlssg_available(void) { return false; }
bool vk_hdr_output(void) { return false; }

int main(void) {
    g_settings.render_scale = RSCALE_100;
    OutScale os;
    memset(&os, 0x7f, sizeof os);
    output_scale(1920, 1080, false, &os);
    assert(os.sx == 1.0 && os.sy == 1.0);
    assert(os.scene_sx == 1.0 && os.scene_sy == 1.0);
    assert(os.shape == 1.0);
    assert(os.vx == 0.0 && os.vy == 0.0);
    assert(os.vw == 1920.0 && os.vh == 1080.0);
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

    /* Render scale upscaling (< 100%): 50% and 75% */
    g_settings.upscaler = UPSCALE_OFF;
    g_settings.render_scale = RSCALE_50;
    assert(render_scale_now() == RSCALE_50);
    output_scale(1920, 1080, false, &os);
    assert(os.sx == 0.5 && os.sy == 0.5);
    assert(os.scene_sx == 0.5 && os.scene_sy == 0.5);

    g_settings.render_scale = RSCALE_75;
    assert(render_scale_now() == RSCALE_75);
    output_scale(1920, 1080, false, &os);
    assert(os.sx == 0.75 && os.sy == 0.75);
    assert(os.scene_sx == 0.75 && os.scene_sy == 0.75);

    /* Render scale downscaling / supersampling (> 100%): 125%, 150%, 200% */
    g_settings.render_scale = RSCALE_125;
    assert(render_scale_now() == RSCALE_125);
    output_scale(1920, 1080, false, &os);
    assert(os.sx == 1.25 && os.sy == 1.25);
    assert(os.scene_sx == 1.25 && os.scene_sy == 1.25);

    g_settings.render_scale = RSCALE_150;
    output_scale(1920, 1080, false, &os);
    assert(os.scene_sx == 1.5 && os.scene_sy == 1.5);

    g_settings.render_scale = RSCALE_200;
    output_scale(1920, 1080, false, &os);
    assert(os.scene_sx == 2.0 && os.scene_sy == 2.0);

    /* FSR 1 upscaler quality factors */
    g_settings.render_scale = RSCALE_100;
    g_settings.upscaler = UPSCALE_FSR1;
    assert(upscaler_available(UPSCALE_OFF));
    assert(upscaler_available(UPSCALE_FSR1));
    assert(upscale_mode_factor(UPQ_ULTRA) == 1.3);
    assert(upscale_mode_factor(UPQ_QUALITY) == 1.5);
    assert(upscale_mode_factor(UPQ_BALANCED) == 1.7);
    assert(upscale_mode_factor(UPQ_PERFORMANCE) == 2.0);
    assert(upscale_mode_factor(UPQ_ULTRA_PERFORMANCE) == 3.0);

    g_settings.upscale_quality = UPQ_PERFORMANCE;
    assert(upscale_quality_now() == UPQ_PERFORMANCE);
    assert(upscale_factor() == 2.0);
    output_scale(1920, 1080, false, &os);
    assert(os.sx == 0.5 && os.sy == 0.5);
    assert(os.scene_sx == 0.5 && os.scene_sy == 0.5);

    /* Temporal upscaler / jitter / AA helpers */
    assert(!upscaler_available(UPSCALE_FSR3));
    assert(!upscaler_available(UPSCALE_DLSS));
    assert(!rt_fsr3());
    assert(!rt_dlss());
    assert(!rt_temporal_upscaler());
    assert(fsr3_upscaler_enabled());
    assert(!rt_jitter_on());
    assert(rt_antialias() == AA_OFF);

    puts("test_output_scale: OK");
    return 0;
}
