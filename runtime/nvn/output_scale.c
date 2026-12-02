// Output resolution (shared by the Vulkan backend and tests; each frame calls output_scale() once).
// Render targets the game sizes for 1280x720 are allocated at (sx, sy) times their size (the final image:
// the window's resolution, so the HUD and menus are sharp), and the 3D scene's at (scene_sx, scene_sy) times theirs
// (vulkan/textures.c RS_OUT / RS_SCENE); the image is then drawn into (vx, vy, vw, vh) of the window.
//
// Video > Upscaler (g_settings.upscaler):
//   Off            the 3D scene renders at the window's own pixel size (scaled by render_scale)
//   AMD FSR 1      the 3D scene renders smaller by the quality mode's factor per axis (Ultra Quality 1.3,
//                  Quality 1.5, Balanced 1.7, Performance 2.0, Ultra Performance 3.0); FSR 1 brings it to its size
//                  in the final image at the game's composite (vulkan/exec.c)
//   FSR 3 / DLSS   temporal upscalers (require motion vectors and jitter)
//
// Video > Render scale (g_settings.render_scale):
//   50%, 75%       render smaller, scaled up
//   100%           native window size
//   125%, 150%, 200%  supersampling (render larger, downscaled to the window)
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../compat/output_scale.h"
#include "../compat/settings.h"

extern bool vk_dlssg_available(void);
extern int vk_dlssg_max_mult(void);
extern bool vk_dlss_available(void);
extern bool vk_hdr_output(void);
extern bool fsr3_available(void);
extern bool mvec_enabled(void);

#define MAX_TEX 16384.0
#define BASE_W 1920.0
#define BASE_H 1080.0

static volatile int g_out_lines = 0;

bool fsr3_upscaler_enabled(void) {
    static int on = -1;
    if (on < 0) on = !getenv("PAPERCUT_FSR3") || atoi(getenv("PAPERCUT_FSR3")) != 0;
    return on;
}

bool upscaler_available(int u) {
    return u == UPSCALE_OFF
        || u == UPSCALE_FSR1
        || (u == UPSCALE_FSR3 && mvec_enabled() && fsr3_available() && fsr3_upscaler_enabled())
        || (u == UPSCALE_DLSS && mvec_enabled() && vk_dlss_available());
}

bool fsr4_offered(void) { return false; }

bool frame_gen_available(int fg) {
    return fg == FG_OFF || fg == FG_FSR3 || (fg == FG_DLSS && vk_dlssg_available());
}

bool frame_gen_hdr_sdr(void) { return vk_hdr_output(); }

bool frame_gen_mult_available(int fg, int mult) {
    if (mult == FG_MULT_MIN) return true;
    return fg == FG_DLSS && frame_gen_available(FG_DLSS) && mult <= vk_dlssg_max_mult();
}

int frame_gen_mult(int fg) {
    static int forced = -1;
    if (forced < 0) forced = getenv("PAPERCUT_FG_MULT") ? atoi(getenv("PAPERCUT_FG_MULT")) : 0;
    int m = forced ? forced : g_settings.frame_gen_mult;
    if (m < FG_MULT_MIN) m = FG_MULT_MIN;
    if (m > FG_MULT_MAX) m = FG_MULT_MAX;
    while (m > FG_MULT_MIN && !frame_gen_mult_available(fg, m)) m--;
    return m;
}

bool rt_fsr4(void) { return false; }

bool rt_fsr3(void) {
    return g_settings.upscaler == UPSCALE_FSR3 && upscaler_available(UPSCALE_FSR3);
}

bool rt_xess(void) { return false; }

bool rt_dlss(void) {
    return g_settings.upscaler == UPSCALE_DLSS && upscaler_available(UPSCALE_DLSS);
}

bool rt_temporal_upscaler(void) { return rt_fsr3() || rt_dlss(); }

const char *rt_temporal_upscaler_name(void) {
    return rt_fsr3() ? "FSR 3" : rt_dlss() ? "DLSS" : NULL;
}

int rt_antialias(void) {
    static int forced = -1;
    if (forced < 0) forced = getenv("PAPERCUT_AA") ? atoi(getenv("PAPERCUT_AA")) : -1;
    if (forced >= 0 && forced <= AA_TAA) return forced;
    if (rt_temporal_upscaler()) return AA_OFF;
    int aa = g_settings.antialias;
    return (aa >= 0 && aa <= AA_TAA) ? aa : AA_OFF;
}

bool rt_temporal(void) {
    return rt_antialias() == AA_TAA || rt_temporal_upscaler();
}

bool rt_jitter_on(void) {
    static int forced = -1;
    if (forced < 0) forced = getenv("PAPERCUT_JITTER") ? atoi(getenv("PAPERCUT_JITTER")) : -1;
    if (forced >= 0) return forced != 0;
    return rt_temporal();
}

double upscale_mode_factor(int q) {
    static const double f[UPQ_COUNT] = {1.3, 1.5, 1.7, 2.0, 3.0, 1.0, 1.0};
    return (q >= 0 && q < UPQ_COUNT) ? f[q] : 1.5;
}

bool upscale_modes_available(void) {
    static int on = -1;
    if (on < 0) on = !getenv("PAPERCUT_NO_SCALE");
    return on;
}

bool upscale_mode_is_dlaa(int q) {
    return q == UPQ_NATIVE && g_settings.upscaler == UPSCALE_DLSS;
}

bool upscale_mode_offered(int q) {
    if (q == UPQ_DYNAMIC) return true;
    if (q == UPQ_NATIVE) return rt_temporal_upscaler();
    static int any = -1;
    if (any < 0) any = getenv("PAPERCUT_UPSCALE_ANY") && atoi(getenv("PAPERCUT_UPSCALE_ANY")) != 0;
    if (q != UPQ_ULTRA_PERFORMANCE || any || !rt_temporal_upscaler()) return true;
    return !g_out_lines || g_out_lines >= 2160;
}

int upscale_quality_now(void) {
    int q = g_settings.upscale_quality;
    return upscale_mode_offered(q) ? q : (q == UPQ_NATIVE || q == UPQ_DYNAMIC ? UPQ_QUALITY : UPQ_PERFORMANCE);
}

bool render_scale_offered(int r) {
    if (r == RSCALE_100 || !rt_temporal_upscaler()) return true;
    return r < RSCALE_100 && upscale_quality_now() != UPQ_NATIVE;
}

static int fitted_from = -1;

void render_scale_fit(void) {
    int r = g_settings.render_scale;
    if (!render_scale_offered(r)) {
        if (fitted_from < 0) fitted_from = r;
        g_settings.render_scale = RSCALE_100;
    } else if (fitted_from >= 0 && r == RSCALE_100 && render_scale_offered(fitted_from)) {
        g_settings.render_scale = fitted_from;
        fitted_from = -1;
    }
}

void render_scale_chosen(void) { fitted_from = -1; }

int render_scale_now(void) {
    int r = g_settings.render_scale;
    return (r < 0 || r >= RSCALE_COUNT) ? RSCALE_100 : render_scale_offered(r) ? r : RSCALE_100;
}

static double g_dyn_factor = 1.0;

double dynamic_factor(void) { return g_dyn_factor; }
void dynamic_res_reset(void) { g_dyn_factor = 1.0; }
bool dynamic_res_active(void) {
    return g_settings.upscaler != UPSCALE_OFF && upscaler_available(g_settings.upscaler)
        && upscale_quality_now() == UPQ_DYNAMIC;
}
void dynamic_res_tick(float fps, float fps_generated, bool fg_on) {
    (void)fps_generated;
    (void)fg_on;
    if (!dynamic_res_active() || fps <= 0.0f) return;
    static int cooldown = 0;
    if (cooldown > 0) {
        cooldown--;
        return;
    }
    double target = dynamic_res_target();
    if (fps < target - 5.0 && g_dyn_factor < 2.0) {
        g_dyn_factor = fmin(2.0, g_dyn_factor + 0.1);
        cooldown = 30;
    } else if (fps > target - 1.0 && g_dyn_factor > 1.0) {
        g_dyn_factor = fmax(1.0, g_dyn_factor - 0.05);
        cooldown = 45;
    }
}
double dynamic_res_target(void) { return 60.0; }
bool dynamic_fg_disabled(void) { return false; }
bool dynamic_fg_no_gain(void) { return false; }

double upscale_factor(void) {
    int u = g_settings.upscaler;
    if (u == UPSCALE_OFF || !upscaler_available(u) || !upscale_modes_available()) return 1.0;
    if (upscale_quality_now() == UPQ_DYNAMIC) return dynamic_factor();
    return upscale_mode_factor(upscale_quality_now());
}

void output_scale(double dw, double dh, bool reshape_allowed, OutScale *o) {
    (void)reshape_allowed;
    if (dw <= 0) dw = BASE_W;
    if (dh <= 0) dh = BASE_H;
    g_out_lines = (int)dh;

    // Snipperclips keeps a 16:9 aspect ratio fitted into the window.
    double fit = fmin(dw / BASE_W, dh / BASE_H);
    bool near_fit = fabs(dw - BASE_W * fit) < 2.0 && fabs(dh - BASE_H * fit) < 2.0;

    static const double ss_f[RSCALE_COUNT] = {0.5, 0.75, 1.0, 1.25, 1.5, 2.0};
    int rsi = render_scale_now();
    double ss = (rsi >= 0 && rsi < RSCALE_COUNT) ? ss_f[rsi] : 1.0;
    double scene_div = upscale_factor();

    double sx = near_fit ? fmax(dw / BASE_W, 0.1) : fmax(fit, 0.1);
    double sy = near_fit ? fmax(dh / BASE_H, 0.1) : fmax(fit, 0.1);
    double cap = fmin(MAX_TEX / (BASE_W * sx), MAX_TEX / (BASE_H * sy));
    if (cap < 1.0) {
        sx *= cap;
        sy *= cap;
    }

    double k = ss / scene_div;
    double out_sx = fmax(sx * k, 0.25);
    double out_sy = fmax(sy * k, 0.25);
    double ocap = fmin(MAX_TEX / (BASE_W * out_sx), MAX_TEX / (BASE_H * out_sy));
    if (ocap < 1.0) {
        out_sx *= ocap;
        out_sy *= ocap;
    }
    o->sx = out_sx;
    o->sy = out_sy;
    o->shape = 1.0;

    o->scene_sx = out_sx;
    o->scene_sy = out_sy;

    if (near_fit) {
        o->vw = dw;
        o->vh = dh;
    } else {
        o->vw = BASE_W * fit;
        o->vh = BASE_H * fit;
    }
    o->vx = (dw - o->vw) / 2.0;
    o->vy = (dh - o->vh) / 2.0;
    o->crop[0] = 0.0;
    o->crop[1] = 0.0;
    o->crop[2] = 1.0;
    o->crop[3] = 1.0;
}

void output_scale_screen(double sw, double sh, int iw, int ih, OutScale *o) {
    if (iw <= 0 || ih <= 0) return;
    double fit = fmin(sw / (double)iw, sh / (double)ih);
    o->vw = iw * fit;
    o->vh = ih * fit;
    o->vx = (sw - o->vw) / 2.0;
    o->vy = (sh - o->vh) / 2.0;
    o->crop[0] = 0.0;
    o->crop[1] = 0.0;
    o->crop[2] = 1.0;
    o->crop[3] = 1.0;
}
