#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LAUNCHER_PLAY = 0,
    LAUNCHER_QUIT = 1
} LauncherAction;

LauncherAction launcher_run(const char *root_dir);

#ifdef __cplusplus
}
#endif
