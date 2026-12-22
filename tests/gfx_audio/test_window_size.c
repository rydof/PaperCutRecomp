#include "tests/harness/pc_test.h"
#include "runtime/compat/window_size.h"
#include "runtime/compat/settings.h"

#include <SDL3/SDL.h>
#include <string.h>

Settings g_settings = {0};

PC_TEST(gfx_audio, window_size_dummy_driver_queries) {
    PC_ASSERT(SDL_Init(SDL_INIT_VIDEO), "SDL_Init(VIDEO) with dummy driver");

    unsigned start_disp = winsize_start_display();
    (void)start_disp;

    WinDisplay displays[WINDISPLAY_MAX];
    int count = windisplay_list(displays);
    PC_ASSERT(count >= 0, "windisplay_list >= 0");

    WinSize def_win = winsize_default(false);
    PC_ASSERT(def_win.w > 0 && def_win.h > 0, "default window dimensions positive");
    PC_EQ_STR(winsize_aspect(1920, 1080), "16:9", "1920x1080 aspect");

    char buf[128] = {0};
    winsize_name((WinSize){1920, 1080}, NULL, buf, sizeof(buf));
    PC_ASSERT(strstr(buf, "1920 x 1080") != NULL, "winsize_name formats dimensions");

    SDL_Quit();
}

PC_MAIN()
