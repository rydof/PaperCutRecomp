#include "compat/settings.h"
#include "compat/gpu_select.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Settings g_settings;

typedef struct {
    const char *name;
    const char *label;
    int default_scancode;
} KeyActionInfo;

// USB HID / SDL3 scancode values so settings.c does not require SDL headers.
static const KeyActionInfo k_key_actions[KA_COUNT] = {
    [KA_A]            = { "a",            "A",                 29 }, // SDL_SCANCODE_Z
    [KA_B]            = { "b",            "B",                 27 }, // SDL_SCANCODE_X
    [KA_X]            = { "x",            "X",                  6 }, // SDL_SCANCODE_C
    [KA_Y]            = { "y",            "Y",                 25 }, // SDL_SCANCODE_V
    [KA_L]            = { "l",            "L",                 20 }, // SDL_SCANCODE_Q
    [KA_R]            = { "r",            "R",                  8 }, // SDL_SCANCODE_E
    [KA_ZL]           = { "zl",           "ZL",                30 }, // SDL_SCANCODE_1
    [KA_ZR]           = { "zr",           "ZR",                32 }, // SDL_SCANCODE_3
    [KA_SL]           = { "sl",           "SL",                 0 },
    [KA_SR]           = { "sr",           "SR",                 0 },
    [KA_PLUS]         = { "plus",         "Plus (+)",          41 }, // SDL_SCANCODE_ESCAPE
    [KA_MINUS]        = { "minus",        "Minus (-)",         16 }, // SDL_SCANCODE_M
    [KA_DPAD_UP]      = { "dpad_up",      "D-Pad Up",          82 }, // SDL_SCANCODE_UP
    [KA_DPAD_DOWN]    = { "dpad_down",    "D-Pad Down",        81 }, // SDL_SCANCODE_DOWN
    [KA_DPAD_LEFT]    = { "dpad_left",    "D-Pad Left",        80 }, // SDL_SCANCODE_LEFT
    [KA_DPAD_RIGHT]   = { "dpad_right",   "D-Pad Right",       79 }, // SDL_SCANCODE_RIGHT
    [KA_LSTICK_UP]    = { "lstick_up",    "Left Stick Up",     26 }, // SDL_SCANCODE_W
    [KA_LSTICK_DOWN]  = { "lstick_down",  "Left Stick Down",   22 }, // SDL_SCANCODE_S
    [KA_LSTICK_LEFT]  = { "lstick_left",  "Left Stick Left",    4 }, // SDL_SCANCODE_A
    [KA_LSTICK_RIGHT] = { "lstick_right", "Left Stick Right",   7 }, // SDL_SCANCODE_D
    [KA_LSTICK_CLICK] = { "lstick_click", "Left Stick Click",   0 },
    [KA_RSTICK_CLICK] = { "rstick_click", "Right Stick Click",  0 },
};

void settings_default_keybinds(int out[KA_COUNT]) {
    if (!out) return;
    for (int i = 0; i < KA_COUNT; i++) {
        out[i] = k_key_actions[i].default_scancode;
    }
}

const char *settings_key_action_name(int action) {
    if (action < 0 || action >= KA_COUNT) return NULL;
    return k_key_actions[action].name;
}

const char *settings_key_action_label(int action) {
    if (action < 0 || action >= KA_COUNT) return NULL;
    return k_key_actions[action].label;
}

static void settings_set_defaults(void) {
    memset(&g_settings, 0, sizeof(g_settings));
    g_settings.fullscreen = false;
    g_settings.fullscreen_mode = FSMODE_BORDERLESS;
    g_settings.display = 0;
    g_settings.display_name[0] = '\0';
    g_settings.window_w = 1280;
    g_settings.window_h = 720;
    g_settings.render_scale = RSCALE_100;
    g_settings.volume = 1.0f;
    g_settings.audio_device[0] = '\0';
    g_settings.audio_output = AUDIO_OUT_STEREO;
    g_settings.reverb = true;
    g_settings.movie_audio = true;
    g_settings.shrine_sensor_volume = 100;
    g_settings.music_volume = 100;
    g_settings.fps_limit = FPS_DEFAULT;
    g_settings.vsync = VSYNC_FAST;
    g_settings.rumble = true;
    g_settings.rumble_strength = RUMBLE_STRENGTH_DEFAULT;
    g_settings.gpu = -1;
    g_settings.gpu_preference = GPU_PREF_AUTO;
    g_settings.perf_overlay = 0;
    g_settings.day_cycle_length = DAY_CYCLE_DEFAULT;
    g_settings.stick_cam_x = STICK_CAM_DEFAULT;
    g_settings.stick_cam_y = STICK_CAM_DEFAULT;
    g_settings.stick_deadzone[0] = STICK_DEADZONE_DEFAULT;
    g_settings.stick_deadzone[1] = STICK_DEADZONE_DEFAULT;
    g_settings.mouse_sens = MOUSE_SENS_DEFAULT;
    g_settings.mouse_sens_y = 1.0f;
    g_settings.motion_sens = 1.0f;
    g_settings.motion_sens_y = 1.0f;
    g_settings.async_shaders = true;
    g_settings.hdr = HDR_OFF;
    g_settings.fov = 100;
    g_settings.hud_size = 100;
    g_settings.menu_speed = 100;
    g_settings.haze = 100;
    g_settings.haze_low = -1;
    g_settings.bloom = true;
    g_settings.depth_of_field = true;
    g_settings.map_zoom_blur = true;
    g_settings.ambient_occlusion = true;
    g_settings.grass = true;
    g_settings.grass_quads = true;
    g_settings.lens_flare = true;
    g_settings.colour_vision_strength = COLOUR_VISION_STRENGTH_DEFAULT;
    g_settings.weapon_wear = 100;
    g_settings.stamina_drain = 100;
    g_settings.item_multiplier = 1;
    settings_default_keybinds(g_settings.keybinds);
    g_settings.game_speed = 100;
    g_settings.damage_taken = 100;
    g_settings.damage_dealt = 100;
    g_settings.menu_text_size = 100;
    snprintf(g_settings.game_dir, sizeof g_settings.game_dir, "extracted");
    snprintf(g_settings.save_dir, sizeof g_settings.save_dir, "save");
    g_settings.show_launcher = true;
}

const char *settings_file(void) {
    const char *env = getenv("PAPERCUT_INI");
    if (env && env[0]) return env;
    return "papercut.ini";
}

static char *trim_ws(char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) {
        s[--len] = '\0';
    }
    return s;
}

static bool parse_bool(const char *v) {
    if (strcmp(v, "1") == 0 || strcmp(v, "true") == 0 || strcmp(v, "yes") == 0 || strcmp(v, "on") == 0)
        return true;
    return false;
}

static float clampf_01(float v) {
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

static void settings_apply_kv(const char *key, const char *val) {
    if (strcmp(key, "fullscreen") == 0) {
        g_settings.fullscreen = parse_bool(val);
    } else if (strcmp(key, "fullscreen_mode") == 0) {
        if (strcmp(val, "auto") == 0) g_settings.fullscreen_mode = FSMODE_AUTO;
        else if (strcmp(val, "borderless") == 0) g_settings.fullscreen_mode = FSMODE_BORDERLESS;
        else if (strcmp(val, "exclusive") == 0) g_settings.fullscreen_mode = FSMODE_EXCLUSIVE;
    } else if (strcmp(key, "window_w") == 0) {
        int w = atoi(val);
        if (w >= 0) g_settings.window_w = w;
    } else if (strcmp(key, "window_h") == 0) {
        int h = atoi(val);
        if (h >= 0) g_settings.window_h = h;
    } else if (strcmp(key, "display") == 0) {
        int d = atoi(val);
        if (d >= 0) g_settings.display = d;
    } else if (strcmp(key, "display_name") == 0) {
        snprintf(g_settings.display_name, sizeof(g_settings.display_name), "%s", val);
    } else if (strcmp(key, "vsync") == 0) {
        if (strcmp(val, "off") == 0) g_settings.vsync = VSYNC_OFF;
        else if (strcmp(val, "on") == 0) g_settings.vsync = VSYNC_ON;
        else if (strcmp(val, "fast") == 0) g_settings.vsync = VSYNC_FAST;
        else if (strcmp(val, "adaptive") == 0) g_settings.vsync = VSYNC_ADAPTIVE;
    } else if (strcmp(key, "async_shaders") == 0) {
        g_settings.async_shaders = parse_bool(val);
    } else if (strcmp(key, "volume") == 0) {
        g_settings.volume = clampf_01((float)atof(val));
    } else if (strcmp(key, "audio_device") == 0) {
        snprintf(g_settings.audio_device, sizeof(g_settings.audio_device), "%s", val);
    } else if (strcmp(key, "gpu_preference") == 0) {
        int pref = gpu_pref_parse(val);
        if (pref >= 0) g_settings.gpu_preference = pref;
    } else if (strcmp(key, "gpu") == 0) {
        if (strcmp(val, "-1") == 0 || strcmp(val, "auto") == 0) {
            g_settings.gpu = -1;
        } else {
            int idx = gpu_index_parse(val);
            if (idx >= 0) g_settings.gpu = idx;
        }
    } else if (strcmp(key, "perf_overlay") == 0) {
        if (strcmp(val, "off") == 0 || strcmp(val, "0") == 0) g_settings.perf_overlay = PERF_OFF;
        else if (strcmp(val, "fps") == 0 || strcmp(val, "1") == 0) g_settings.perf_overlay = PERF_FPS;
        else if (strcmp(val, "full") == 0 || strcmp(val, "2") == 0) g_settings.perf_overlay = PERF_FULL;
    } else if (strcmp(key, "game_dir") == 0) {
        snprintf(g_settings.game_dir, sizeof(g_settings.game_dir), "%s", val);
    } else if (strcmp(key, "save_dir") == 0) {
        snprintf(g_settings.save_dir, sizeof(g_settings.save_dir), "%s", val);
    } else if (strcmp(key, "show_launcher") == 0) {
        g_settings.show_launcher = parse_bool(val);
    } else if (strcmp(key, "upscaler") == 0) {
        if (strcmp(val, "off") == 0 || strcmp(val, "0") == 0) g_settings.upscaler = UPSCALE_OFF;
        else if (strcmp(val, "metalfx") == 0 || strcmp(val, "1") == 0) g_settings.upscaler = UPSCALE_METALFX;
        else if (strcmp(val, "fsr1") == 0 || strcmp(val, "2") == 0) g_settings.upscaler = UPSCALE_FSR1;
        else if (strcmp(val, "fsr3") == 0 || strcmp(val, "3") == 0) g_settings.upscaler = UPSCALE_FSR3;
        else if (strcmp(val, "dlss") == 0 || strcmp(val, "4") == 0) g_settings.upscaler = UPSCALE_DLSS;
        else if (strcmp(val, "fsr4") == 0 || strcmp(val, "5") == 0) g_settings.upscaler = UPSCALE_FSR4;
        else if (strcmp(val, "xess") == 0 || strcmp(val, "6") == 0) g_settings.upscaler = UPSCALE_XESS;
    } else if (strcmp(key, "upscale_quality") == 0) {
        if (strcmp(val, "ultra_quality") == 0 || strcmp(val, "0") == 0) g_settings.upscale_quality = UPQ_ULTRA;
        else if (strcmp(val, "quality") == 0 || strcmp(val, "1") == 0) g_settings.upscale_quality = UPQ_QUALITY;
        else if (strcmp(val, "balanced") == 0 || strcmp(val, "2") == 0) g_settings.upscale_quality = UPQ_BALANCED;
        else if (strcmp(val, "performance") == 0 || strcmp(val, "3") == 0) g_settings.upscale_quality = UPQ_PERFORMANCE;
        else if (strcmp(val, "ultra_performance") == 0 || strcmp(val, "4") == 0) g_settings.upscale_quality = UPQ_ULTRA_PERFORMANCE;
        else if (strcmp(val, "native") == 0 || strcmp(val, "5") == 0) g_settings.upscale_quality = UPQ_NATIVE;
        else if (strcmp(val, "dynamic") == 0 || strcmp(val, "6") == 0) g_settings.upscale_quality = UPQ_DYNAMIC;
    } else if (strcmp(key, "render_scale") == 0) {
        if (strcmp(val, "50") == 0 || strcmp(val, "50%") == 0) g_settings.render_scale = RSCALE_50;
        else if (strcmp(val, "75") == 0 || strcmp(val, "75%") == 0) g_settings.render_scale = RSCALE_75;
        else if (strcmp(val, "100") == 0 || strcmp(val, "100%") == 0) g_settings.render_scale = RSCALE_100;
        else if (strcmp(val, "125") == 0 || strcmp(val, "125%") == 0) g_settings.render_scale = RSCALE_125;
        else if (strcmp(val, "150") == 0 || strcmp(val, "150%") == 0) g_settings.render_scale = RSCALE_150;
        else if (strcmp(val, "200") == 0 || strcmp(val, "200%") == 0) g_settings.render_scale = RSCALE_200;
    } else if (strcmp(key, "sharpening") == 0) {
        int s = atoi(val);
        if (s < 0) s = 0;
        if (s > 10) s = 10;
        g_settings.sharpening = s;
    } else if (strcmp(key, "button_icons") == 0) {
        if (strcmp(val, "auto") == 0) g_settings.button_icons = ICONS_AUTO;
        else if (strcmp(val, "keyboard") == 0) g_settings.button_icons = ICONS_KEYBOARD;
        else if (strcmp(val, "xbox") == 0) g_settings.button_icons = ICONS_XBOX;
        else if (strcmp(val, "playstation") == 0) g_settings.button_icons = ICONS_PLAYSTATION;
        else if (strcmp(val, "joycon") == 0 || strcmp(val, "nintendo") == 0) g_settings.button_icons = ICONS_JOYCON;
        else if (strcmp(val, "switch_pro") == 0) g_settings.button_icons = ICONS_SWITCH_PRO;
        else if (strcmp(val, "steamdeck") == 0) g_settings.button_icons = ICONS_STEAMDECK;
        else {
            int v = atoi(val);
            if (v >= 0 && v < ICONS_COUNT) g_settings.button_icons = v;
        }
    } else if (strcmp(key, "button_layout") == 0) {
        if (strcmp(val, "auto") == 0) g_settings.button_layout = BUTTON_LAYOUT_AUTO;
        else if (strcmp(val, "nintendo") == 0) g_settings.button_layout = BUTTON_LAYOUT_NINTENDO;
        else if (strcmp(val, "swap_ab") == 0) g_settings.button_layout = BUTTON_LAYOUT_SWAP_AB;
        else if (strcmp(val, "xbox") == 0) g_settings.button_layout = BUTTON_LAYOUT_XBOX;
        else if (strcmp(val, "swap_xy") == 0) g_settings.button_layout = BUTTON_LAYOUT_SWAP_XY;
        else if (strcmp(val, "gamecube") == 0) g_settings.button_layout = BUTTON_LAYOUT_GAMECUBE;
        else {
            int v = atoi(val);
            if (v >= 0 && v < BUTTON_LAYOUT_COUNT) g_settings.button_layout = v;
        }
    } else if (strncmp(key, "keybind_", 8) == 0) {
        const char *name = key + 8;
        for (int i = 0; i < KA_COUNT; i++) {
            if (strcmp(name, k_key_actions[i].name) == 0) {
                int sc = atoi(val);
                if (sc < 0) sc = 0;
                g_settings.keybinds[i] = sc;
                break;
            }
        }
    }
}

void settings_load(void) {
    settings_set_defaults();

    FILE *f = fopen(settings_file(), "r");
    if (!f) return;

    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        char *s = trim_ws(line);
        if (s[0] == '\0' || s[0] == '#' || s[0] == ';' || s[0] == '[') continue;

        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = '\0';

        char *key = trim_ws(s);
        char *val = trim_ws(eq + 1);
        if (key[0] == '\0') continue;

        settings_apply_kv(key, val);
    }

    fclose(f);
}

void settings_reload(void) {
    settings_load();
}

static const char *fsmode_str(int mode) {
    switch (mode) {
    case FSMODE_AUTO: return "auto";
    case FSMODE_EXCLUSIVE: return "exclusive";
    case FSMODE_BORDERLESS:
    default: return "borderless";
    }
}

static const char *vsync_str(int vsync) {
    switch (vsync) {
    case VSYNC_OFF: return "off";
    case VSYNC_ON: return "on";
    case VSYNC_ADAPTIVE: return "adaptive";
    case VSYNC_FAST:
    default: return "fast";
    }
}

static const char *gpu_pref_str(int pref) {
    switch (pref) {
    case GPU_PREF_DEDICATED: return "dedicated";
    case GPU_PREF_INTEGRATED: return "integrated";
    case GPU_PREF_AUTO:
    default: return "auto";
    }
}

static const char *perf_overlay_str(int mode) {
    switch (mode) {
    case PERF_FPS: return "fps";
    case PERF_FULL: return "full";
    case PERF_OFF:
    default: return "off";
    }
}

static const char *upscaler_str(int u) {
    switch (u) {
    case UPSCALE_METALFX: return "metalfx";
    case UPSCALE_FSR1: return "fsr1";
    case UPSCALE_FSR3: return "fsr3";
    case UPSCALE_DLSS: return "dlss";
    case UPSCALE_FSR4: return "fsr4";
    case UPSCALE_XESS: return "xess";
    case UPSCALE_OFF:
    default: return "off";
    }
}

static const char *upscale_quality_str(int q) {
    switch (q) {
    case UPQ_ULTRA: return "ultra_quality";
    case UPQ_BALANCED: return "balanced";
    case UPQ_PERFORMANCE: return "performance";
    case UPQ_ULTRA_PERFORMANCE: return "ultra_performance";
    case UPQ_NATIVE: return "native";
    case UPQ_DYNAMIC: return "dynamic";
    case UPQ_QUALITY:
    default: return "quality";
    }
}

static const char *render_scale_str(int r) {
    switch (r) {
    case RSCALE_50: return "50";
    case RSCALE_75: return "75";
    case RSCALE_125: return "125";
    case RSCALE_150: return "150";
    case RSCALE_200: return "200";
    case RSCALE_100:
    default: return "100";
    }
}

bool settings_save_to(const char *path) {
    if (!path || !path[0]) return false;
    FILE *f = fopen(path, "w");
    if (!f) return false;

    fprintf(f, "# PaperCutRecomp settings\n");
    fprintf(f, "fullscreen=%d\n", g_settings.fullscreen ? 1 : 0);
    fprintf(f, "fullscreen_mode=%s\n", fsmode_str(g_settings.fullscreen_mode));
    fprintf(f, "window_w=%d\n", g_settings.window_w);
    fprintf(f, "window_h=%d\n", g_settings.window_h);
    fprintf(f, "display=%d\n", g_settings.display);
    fprintf(f, "display_name=%s\n", g_settings.display_name);
    fprintf(f, "vsync=%s\n", vsync_str(g_settings.vsync));
    fprintf(f, "async_shaders=%d\n", g_settings.async_shaders ? 1 : 0);
    fprintf(f, "volume=%.3f\n", g_settings.volume);
    fprintf(f, "audio_device=%s\n", g_settings.audio_device);
    fprintf(f, "gpu_preference=%s\n", gpu_pref_str(g_settings.gpu_preference));
    fprintf(f, "gpu=%d\n", g_settings.gpu);
    fprintf(f, "perf_overlay=%s\n", perf_overlay_str(g_settings.perf_overlay));
    fprintf(f, "game_dir=%s\n", g_settings.game_dir);
    fprintf(f, "save_dir=%s\n", g_settings.save_dir);
    fprintf(f, "show_launcher=%d\n", g_settings.show_launcher ? 1 : 0);
    fprintf(f, "upscaler=%s\n", upscaler_str(g_settings.upscaler));
    fprintf(f, "upscale_quality=%s\n", upscale_quality_str(g_settings.upscale_quality));
    fprintf(f, "render_scale=%s\n", render_scale_str(g_settings.render_scale));
    fprintf(f, "sharpening=%d\n", g_settings.sharpening);
    fprintf(f, "button_icons=%d\n", g_settings.button_icons);
    fprintf(f, "button_layout=%d\n", g_settings.button_layout);
    for (int i = 0; i < KA_COUNT; i++) {
        fprintf(f, "keybind_%s=%d\n", k_key_actions[i].name, g_settings.keybinds[i]);
    }

    fclose(f);
    return true;
}

void settings_save(void) {
    settings_save_to(settings_file());
}
