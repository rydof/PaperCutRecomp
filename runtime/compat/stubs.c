// Compile-time bridge for the ported NVN/Vulkan backend. BOTW-only facilities (upscalers, menus,
// frame pacing, performance overlay, settings, glyph/text redraw, ...) are absent from PaperCutRecomp;
// these no-op definitions keep the backend linkable without changing the existing runtime. No pixels are
// fabricated here: the UI present path in runtime/ui_synthetic.c is still the one main() uses.
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#include "compat/framegen.h"
#include "compat/game_sites.h"
#include "compat/imageload.h"
#include "compat/output_scale.h"
#include "compat/perfcount.h"
#include "compat/settings.h"
#include "compat/window_size.h"
#include "nvn/maxwell/shader.h"
#include "rt.h"

// Backend data the ported code reads and writes.
__attribute__((weak)) Settings g_settings = { .gpu = -1, .vsync = VSYNC_DEFAULT, .hdr = HDR_OFF, .async_shaders = true };
GameSites g_site;
FgVk g_fg_vk;
_Atomic uint64_t g_perfcount[PC_COUNT];
_Atomic int64_t g_texmem[TM_COUNT], g_texmem_n[TM_COUNT];
int (*g_gpu_heaps)(uint64_t *, uint64_t *, uint64_t *, uint32_t *, int);
volatile int g_debug_frame_request, g_fg_active, g_gpuprof_request;
volatile int g_opt_dispatch_fast, g_record_frames, g_skip_fs_off;
uint64_t g_mem_direct_lo, g_mem_direct_hi;
char g_window_shot_request[256];

uint64_t shader_code_hash(const uint8_t *code, size_t max_size, int stage, uint32_t *bin_size) {
    size_t n = maxwell_binary_size(code, max_size, stage);
    if (bin_size) *bin_size = (uint32_t)n;
    uint64_t h = 0xcbf29ce484222325ull ^ n ^ ((uint64_t)stage << 56);
    for (size_t i = 0; i < n; i++) h = (h ^ code[i]) * 0x100000001B3ull;
    return h ? h : 1;
}

// Every other optional entry point is a no-op returning zero.
#define STUB(name) long name(void) { return 0; }
#define WEAK_STUB(name) __attribute__((weak)) long name(void) { return 0; }

// The present shader's readback reaches this bridge as RGBA8; write it with the same PNG encoder as real frames.
bool rt_save_png(const char *path, const unsigned char *rgba, int w, int h) {
    if (!path || !*path || !rgba || w <= 0 || h <= 0) return false;
    return real_frame_write_png(path, rgba, (unsigned)w, (unsigned)h);
}

// create_instance() parses this into the Vulkan application version and puts it in the engine name.
const char *rt_version(void) { return "0.4.1-alpha.4"; }

// Fit 16:9 inside (dw, dh) with centered letterboxing/pillarboxing.
void output_scale(double dw, double dh, bool reshape_allowed, OutScale *o) {
    (void)reshape_allowed;
    if (!o) return;
    memset(o, 0, sizeof *o);
    o->sx = 1.0;
    o->sy = 1.0;
    o->scene_sx = 1.0;
    o->scene_sy = 1.0;
    o->shape = dw > 0.0 && dh > 0.0 ? (dw / dh) * (9.0 / 16.0) : 1.0;
    if (dw > 0.0 && dh > 0.0) {
        double target_aspect = 16.0 / 9.0;
        double aspect = dw / dh;
        if (aspect > target_aspect) {
            o->vh = dh;
            o->vw = dh * target_aspect;
            o->vx = (dw - o->vw) * 0.5;
            o->vy = 0.0;
        } else if (aspect < target_aspect) {
            o->vw = dw;
            o->vh = dw / target_aspect;
            o->vx = 0.0;
            o->vy = (dh - o->vh) * 0.5;
        } else {
            o->vw = dw;
            o->vh = dh;
            o->vx = 0.0;
            o->vy = 0.0;
        }
    }
    o->crop[2] = 1.0;
    o->crop[3] = 1.0;
}

void output_scale_screen(double sw, double sh, int iw, int ih, OutScale *o) {
    if (!o || iw <= 0 || ih <= 0) return;
    double kx = sw / (double)iw, ky = sh / (double)ih;
    o->vx *= kx;
    o->vy *= ky;
    o->vw *= kx;
    o->vh *= ky;
}

STUB(bench_hide_hud);
STUB(blood_moon_frame);
STUB(boot_splash_active);
STUB(boot_splash_close);
STUB(boot_splash_draw);
STUB(boot_splash_open);
STUB(collectibles_ground_put);
STUB(collectibles_ground_wanted);
STUB(color_grade_get);
STUB(color_lut_free);
STUB(color_lut_load);
STUB(colour_vision_matrix);
STUB(control_enabled);
STUB(control_fail);
STUB(control_field_int);
STUB(control_frame);
STUB(control_prof_thread);
STUB(control_register);
bool dynamic_fg_disabled(void) { return false; }
void dynamic_res_tick(float fps, float fps_generated, bool fg_on) { (void)fps; (void)fps_generated; (void)fg_on; }
void fg_destroy(void) {}
bool fg_dispatch(VkCommandBuffer cb, const FgConfig *c, const FgFrame *f) { (void)cb; (void)c; (void)f; return false; }
STUB(fnprof_frame);
bool frame_gen_available(int fg) { (void)fg; return false; }
int frame_gen_mult(int fg) { (void)fg; return 1; }
STUB(framepace_dialogue_ui);
STUB(framepace_in_event);
STUB(framepace_loading_ui);
STUB(framepace_map_ui);
STUB(framepace_menu_ui);
STUB(framepace_on);
STUB(framepace_paused);
STUB(framepace_period_ns);
STUB(framepace_presented);
STUB(framepace_quick_ui);
STUB(framepace_script_frame);
STUB(framepace_shop_panes);
STUB(framepace_target);
STUB(framepace_title_ui);
STUB(freecam_active);
STUB(fs_inventory_clip_layout);
STUB(fsr3_api_wanted);
STUB(fsr3_available);
STUB(fsr3_dispatch);
STUB(fsr3_jitter_phases);
bool fsr3_upscaler_enabled(void) { return false; }
STUB(fsr4_available);
STUB(fsr_api_dispatch);
STUB(fsr_api_present);
STUB(fsr_api_probe);
STUB(fsr_api_usable);
STUB(glyphs_apply);
STUB(glyphs_apply_layout);
STUB(glyphs_console);
STUB(glyphs_draw_layout);
STUB(glyphs_draw_sheet);
STUB(glyphs_generation);
STUB(glyphs_is_layout_icon);
STUB(glyphs_sheet_known);
STUB(hw_illust_draw);
STUB(hw_illust_which);
STUB(input_aiming);
__attribute__((weak)) void input_focus_update(void *w) { (void)w; }
__attribute__((weak)) void input_frame(uint64_t frame) { (void)frame; }
__attribute__((weak)) void input_handle_event(const void *e) { (void)e; }
STUB(input_mouse_update);
STUB(input_user_blocked);
WEAK_STUB(menu_apply_window_requests);
WEAK_STUB(menu_handle_event);
WEAK_STUB(menu_is_open);
WEAK_STUB(menu_render);
WEAK_STUB(menu_render_needed);
WEAK_STUB(menu_test_close);
WEAK_STUB(menu_test_open);
WEAK_STUB(menu_tex_known);
STUB(motion_before_sdl_init);
STUB(mvec_camera);
STUB(mvec_camera_now);
STUB(mvec_camera_only);
STUB(mvec_draw_begin);
STUB(mvec_draw_commit);
STUB(mvec_enabled);
STUB(mvec_for_framegen);
STUB(mvec_guest_write);
STUB(mvec_history_info);
STUB(mvec_masked);
STUB(mvec_reprojection);
STUB(mvec_resolve);
STUB(mvec_sync);
STUB(mvec_view_enabled);
STUB(online_camera_set);
STUB(online_wants_camera);
float output_pause_extra_y(void) { return 0.0f; }
bool output_tall_map(float shape) { (void)shape; return false; }
float output_view_shape(void) { return 1.0f; }
float output_window_shape(void) { return 1.0f; }
STUB(photo_saved);
STUB(prof_acc_add_gen);
STUB(prof_frame);
STUB(prof_gpu_enabled);
STUB(prof_gpu_finish_hook);
STUB(prof_site_dyn);
STUB(prof_ticks_per_ns);
STUB(quick_replace_active);
STUB(reboot_test_frame);
int rt_antialias(void) { return 0; }
STUB(rt_camera_rune_active);
void (*rt_crash_note)(void);  // a variable, not a function: the Vulkan recorder installs its crash note here
bool rt_fsr3(void) { return false; }
bool rt_fsr4(void) { return false; }
bool rt_jitter_on(void) { return false; }
void rt_jitter_set_phases(uint32_t n) { (void)n; }
void rt_jitter_set_size(uint32_t w, uint32_t h) { (void)w; (void)h; }
STUB(rt_link_damage_ns);
STUB(rt_link_mounted);
int rt_reboot_requested(void) { return 0; }
bool rt_temporal_upscaler(void) { return false; }
STUB(rt_window_icon);
bool rt_xess(void) { return false; }
__attribute__((weak)) void settings_load(void) {
    g_settings.gpu = -1;
    g_settings.vsync = VSYNC_DEFAULT;
    g_settings.hdr = HDR_OFF;
}
unsigned shadow_map_size(unsigned long long frame) { (void)frame; return 0; }
STUB(smaa_area_tex);
STUB(smaa_hlsl_src);
STUB(smaa_search_tex);
STUB(test_warp_frame);
STUB(text_redraw_generation);
STUB(text_redraw_sheet);
STUB(text_sheet_info);
STUB(text_sheet_known);
STUB(text_upscale);
int upscale_quality_now(void) { return 0; }
STUB(vk_dlss_apply);
STUB(vk_dlss_available);
STUB(vk_dlssg_dispatch);
STUB(vk_dlssg_live);
int vk_dlssg_max_mult(void) { return 1; }
STUB(vk_dlssg_release);
STUB(vk_dlss_init);
STUB(vk_dlss_required_device_extensions);
STUB(vk_dlss_required_instance_extensions);
STUB(vk_dlss_shutdown);
STUB(vk_hdr_image_gone);
STUB(vk_hdr_nits);
STUB(vk_hdr_params);
STUB(vk_hdr_record);
STUB(vk_hdr_source);
STUB(vk_hdr_tonemap_source);
STUB(weather_frame);
__attribute__((weak)) void winsize_apply(void *sdl_window) { (void)sdl_window; }
__attribute__((weak)) bool winsize_config_active(void) { return false; }
__attribute__((weak)) void winsize_config_size(unsigned display, int *w, int *h, int *min_w, int *min_h) {
    (void)display;
    if (w) *w = 0;
    if (h) *h = 0;
    if (min_w) *min_w = 0;
    if (min_h) *min_h = 0;
}
__attribute__((weak)) WinSize winsize_effective(bool fullscreen) {
    (void)fullscreen;
    int w = g_settings.window_w > 0 ? g_settings.window_w : 1280;
    int h = g_settings.window_h > 0 ? g_settings.window_h : 720;
    return (WinSize){w, h};
}
__attribute__((weak)) void winsize_refresh(void *sdl_window) { (void)sdl_window; }
__attribute__((weak)) float winsize_refresh_rate(void) { return 0.0f; }
__attribute__((weak)) unsigned winsize_start_display(void) { return 0; }
__attribute__((weak)) bool winsize_virtual(int *w, int *h) {
    if (w) *w = 0;
    if (h) *h = 0;
    return false;
}
STUB(xess_available);
STUB(xess_dispatch);
STUB(xess_jitter_phases);
STUB(xess_output_changed);
STUB(xess_probe);
STUB(xess_required_device_extensions);
STUB(xess_required_instance_extensions);
STUB(xess_usable);
