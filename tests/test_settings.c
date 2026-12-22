#include "compat/settings.h"
#include "compat/gpu_select.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void test_defaults(void) {
    setenv("PAPERCUT_INI", "/tmp/papercut_nonexistent_test.ini", 1);
    unlink("/tmp/papercut_nonexistent_test.ini");

    settings_load();

    assert(g_settings.fullscreen == false);
    assert(g_settings.fullscreen_mode == FSMODE_BORDERLESS);
    assert(g_settings.window_w == 1280);
    assert(g_settings.window_h == 720);
    assert(g_settings.display == 0);
    assert(strcmp(g_settings.display_name, "") == 0);
    assert(g_settings.vsync == VSYNC_FAST);
    assert(g_settings.async_shaders == true);
    assert(fabsf(g_settings.volume - 1.0f) < 0.001f);
    assert(strcmp(g_settings.audio_device, "") == 0);
    assert(g_settings.show_launcher == true);
    assert(g_settings.gpu == -1);
    assert(g_settings.gpu_preference == GPU_PREF_AUTO);
    assert(g_settings.perf_overlay == PERF_OFF);
    assert(strcmp(g_settings.game_dir, "extracted") == 0);
    assert(strcmp(g_settings.save_dir, "save") == 0);
    assert(g_settings.hdr == HDR_OFF);
}

static void test_gpu_pref_parse(void) {
    assert(gpu_pref_parse("auto") == GPU_PREF_AUTO);
    assert(gpu_pref_parse("dedicated") == GPU_PREF_DEDICATED);
    assert(gpu_pref_parse("discrete") == GPU_PREF_DEDICATED);
    assert(gpu_pref_parse("dgpu") == GPU_PREF_DEDICATED);
    assert(gpu_pref_parse("integrated") == GPU_PREF_INTEGRATED);
    assert(gpu_pref_parse("igpu") == GPU_PREF_INTEGRATED);
    assert(gpu_pref_parse(NULL) == -1);
    assert(gpu_pref_parse("") == -1);
    assert(gpu_pref_parse("0") == -1);
    assert(gpu_pref_parse("garbage") == -1);
}

static void test_round_trip(void) {
    const char *path = "/tmp/papercut_test_roundtrip.ini";
    setenv("PAPERCUT_INI", path, 1);
    unlink(path);

    settings_load();
    g_settings.fullscreen = true;
    g_settings.fullscreen_mode = FSMODE_EXCLUSIVE;
    g_settings.window_w = 1920;
    g_settings.window_h = 1080;
    g_settings.display = 2;
    snprintf(g_settings.display_name, sizeof(g_settings.display_name), "%s", "DELL U2723QE");
    g_settings.vsync = VSYNC_OFF;
    g_settings.async_shaders = false;
    g_settings.volume = 0.65f;
    snprintf(g_settings.audio_device, sizeof(g_settings.audio_device), "%s", "Headphones (USB Audio Device)");
    g_settings.gpu_preference = GPU_PREF_DEDICATED;
    g_settings.gpu = 1;
    g_settings.perf_overlay = PERF_FULL;
    snprintf(g_settings.game_dir, sizeof(g_settings.game_dir), "%s", "/tmp/papercut_game");
    snprintf(g_settings.save_dir, sizeof(g_settings.save_dir), "%s", "/tmp/papercut_save");
    g_settings.show_launcher = false;

    settings_save();

    /* Clobber in-memory settings before reloading */
    memset(&g_settings, 0, sizeof(g_settings));
    settings_load();

    assert(g_settings.fullscreen == true);
    assert(g_settings.fullscreen_mode == FSMODE_EXCLUSIVE);
    assert(g_settings.window_w == 1920);
    assert(g_settings.window_h == 1080);
    assert(g_settings.display == 2);
    assert(strcmp(g_settings.display_name, "DELL U2723QE") == 0);
    assert(g_settings.vsync == VSYNC_OFF);
    assert(g_settings.async_shaders == false);
    assert(fabsf(g_settings.volume - 0.65f) < 0.002f);
    assert(strcmp(g_settings.audio_device, "Headphones (USB Audio Device)") == 0);
    assert(g_settings.gpu_preference == GPU_PREF_DEDICATED);
    assert(g_settings.gpu == 1);
    assert(g_settings.perf_overlay == PERF_FULL);
    assert(strcmp(g_settings.game_dir, "/tmp/papercut_game") == 0);
    assert(strcmp(g_settings.save_dir, "/tmp/papercut_save") == 0);
    assert(g_settings.show_launcher == false);

    /* Second round-trip with integrated + fps overlay + gpu -1 + upscaler/render_scale/sharpening */
    g_settings.gpu_preference = GPU_PREF_INTEGRATED;
    g_settings.gpu = -1;
    g_settings.perf_overlay = PERF_FPS;
    g_settings.upscaler = UPSCALE_FSR1;
    g_settings.upscale_quality = UPQ_BALANCED;
    g_settings.render_scale = RSCALE_150;
    g_settings.sharpening = 7;
    settings_save();

    memset(&g_settings, 0, sizeof(g_settings));
    settings_load();

    assert(g_settings.gpu_preference == GPU_PREF_INTEGRATED);
    assert(g_settings.gpu == -1);
    assert(g_settings.perf_overlay == PERF_FPS);
    assert(g_settings.upscaler == UPSCALE_FSR1);
    assert(g_settings.upscale_quality == UPQ_BALANCED);
    assert(g_settings.render_scale == RSCALE_150);
    assert(g_settings.sharpening == 7);

    unlink(path);
}

static void test_corrupt_and_unknown_keys(void) {
    const char *path = "/tmp/papercut_test_corrupt.ini";
    setenv("PAPERCUT_INI", path, 1);

    FILE *f = fopen(path, "w");
    assert(f != NULL);
    fprintf(f, "# comment\n");
    fprintf(f, "; semicolon comment\n");
    fprintf(f, "\n");
    fprintf(f, "[Section]\n");
    fprintf(f, "line_without_equals\n");
    fprintf(f, "=missing_key\n");
    fprintf(f, "unknown_key=some_value\n");
    fprintf(f, "fullscreen_mode=garbage\n");
    fprintf(f, "vsync=invalid\n");
    fprintf(f, "gpu_preference=invalid\n");
    fprintf(f, "gpu=not_a_number\n");
    fprintf(f, "perf_overlay=invalid\n");
    fprintf(f, "  window_w = 2560  \n");
    fprintf(f, "window_h=1440\n");
    fprintf(f, "volume=0.5\n");
    fprintf(f, "audio_device=Speakers (Realtek High Definition Audio)\n");
    fprintf(f, "show_launcher=0\n");
    fclose(f);

    settings_load();

    assert(g_settings.fullscreen_mode == FSMODE_BORDERLESS); /* default preserved */
    assert(g_settings.vsync == VSYNC_FAST);                 /* default preserved */
    assert(g_settings.gpu_preference == GPU_PREF_AUTO);     /* default preserved */
    assert(g_settings.gpu == -1);                           /* default preserved */
    assert(g_settings.perf_overlay == PERF_OFF);            /* default preserved */
    assert(g_settings.window_w == 2560);
    assert(g_settings.window_h == 1440);
    assert(fabsf(g_settings.volume - 0.5f) < 0.001f);
    assert(strcmp(g_settings.audio_device, "Speakers (Realtek High Definition Audio)") == 0);
    assert(g_settings.show_launcher == false);

    /* Numeric perf_overlay and gpu_preference aliases */
    f = fopen(path, "w");
    assert(f != NULL);
    fprintf(f, "gpu_preference=discrete\n");
    fprintf(f, "perf_overlay=1\n");
    fclose(f);
    settings_load();
    assert(g_settings.gpu_preference == GPU_PREF_DEDICATED);
    assert(g_settings.perf_overlay == PERF_FPS);

    f = fopen(path, "w");
    assert(f != NULL);
    fprintf(f, "gpu_preference=igpu\n");
    fprintf(f, "perf_overlay=2\n");
    fclose(f);
    settings_load();
    assert(g_settings.gpu_preference == GPU_PREF_INTEGRATED);
    assert(g_settings.perf_overlay == PERF_FULL);

    /* Legacy temporal upscaler values normalize to FSR 1 */
    f = fopen(path, "w");
    assert(f != NULL);
    fprintf(f, "upscaler=fsr3\n");
    fclose(f);
    settings_load();
    assert(g_settings.upscaler == UPSCALE_FSR1);

    f = fopen(path, "w");
    assert(f != NULL);
    fprintf(f, "upscaler=dlss\n");
    fclose(f);
    settings_load();
    assert(g_settings.upscaler == UPSCALE_FSR1);

    f = fopen(path, "w");
    assert(f != NULL);
    fprintf(f, "gpu_preference=dgpu\n");
    fprintf(f, "perf_overlay=0\n");
    fclose(f);
    settings_load();
    assert(g_settings.gpu_preference == GPU_PREF_DEDICATED);
    assert(g_settings.perf_overlay == PERF_OFF);

    unlink(path);
}

static void test_keybinds_and_controller_round_trip(void) {
    char path[256];
    snprintf(path, sizeof(path), "/tmp/papercut_test_kb_%d.ini", (int)getpid());
    setenv("PAPERCUT_INI", path, 1);

    unlink(path);
    settings_load();
    assert(g_settings.button_icons == ICONS_AUTO);
    assert(g_settings.button_layout == BUTTON_LAYOUT_AUTO);
    assert(g_settings.keybinds[KA_A] == 29);
    assert(g_settings.keybinds[KA_LSTICK_UP] == 26);
    assert(settings_key_action_name(KA_A) != NULL);
    assert(settings_key_action_label(KA_A) != NULL);

    g_settings.button_icons = ICONS_PLAYSTATION;
    g_settings.button_layout = BUTTON_LAYOUT_XBOX;
    g_settings.keybinds[KA_A] = 44; // SDL_SCANCODE_SPACE
    g_settings.keybinds[KA_B] = 42; // SDL_SCANCODE_BACKSPACE
    g_settings.keybinds[KA_SL] = 10;
    assert(settings_save_to(path));

    g_settings.button_icons = ICONS_AUTO;
    g_settings.button_layout = BUTTON_LAYOUT_AUTO;
    g_settings.keybinds[KA_A] = 0;
    g_settings.keybinds[KA_B] = 0;
    g_settings.keybinds[KA_SL] = 0;

    settings_load();
    assert(g_settings.button_icons == ICONS_PLAYSTATION);
    assert(g_settings.button_layout == BUTTON_LAYOUT_XBOX);
    assert(g_settings.keybinds[KA_A] == 44);
    assert(g_settings.keybinds[KA_B] == 42);
    assert(g_settings.keybinds[KA_SL] == 10);

    unlink(path);
}

int main(void) {
    test_defaults();
    test_gpu_pref_parse();
    test_round_trip();
    test_corrupt_and_unknown_keys();
    test_keybinds_and_controller_round_trip();
    printf("test_settings: all tests passed\n");
    return 0;
}
