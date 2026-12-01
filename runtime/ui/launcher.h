#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LAUNCHER_PLAY = 0,
    LAUNCHER_QUIT = 1
} LauncherAction;

LauncherAction launcher_run(const char *root_dir, char *out_game_dir, size_t out_game_dir_cap);

#ifdef __cplusplus
}
#endif
