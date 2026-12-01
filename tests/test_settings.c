#include "compat/settings.h"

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
    assert(g_settings.hdr == HDR_OFF);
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
    assert(g_settings.show_launcher == false);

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
    fprintf(f, "  window_w = 2560  \n");
    fprintf(f, "window_h=1440\n");
    fprintf(f, "volume=0.5\n");
    fprintf(f, "audio_device=Speakers (Realtek High Definition Audio)\n");
    fprintf(f, "show_launcher=0\n");
    fclose(f);

    settings_load();

    assert(g_settings.fullscreen_mode == FSMODE_BORDERLESS); /* default preserved */
    assert(g_settings.vsync == VSYNC_FAST);                 /* default preserved */
    assert(g_settings.window_w == 2560);
    assert(g_settings.window_h == 1440);
    assert(fabsf(g_settings.volume - 0.5f) < 0.001f);
    assert(strcmp(g_settings.audio_device, "Speakers (Realtek High Definition Audio)") == 0);
    assert(g_settings.show_launcher == false);

    unlink(path);
}

int main(void) {
    test_defaults();
    test_round_trip();
    test_corrupt_and_unknown_keys();
    printf("test_settings: all tests passed\n");
    return 0;
}
