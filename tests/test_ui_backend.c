#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

bool ui_backend_use_vulkan(void);
bool ui_backend_headless_vulkan(void);

int main(void) {
    unsetenv("PAPERCUT_NVN_UI");
    if (ui_backend_use_vulkan()) return 1;

    setenv("PAPERCUT_NVN_UI", "0", 1);
    if (ui_backend_use_vulkan()) return 2;

    setenv("PAPERCUT_NVN_UI", "1", 1);
    if (!ui_backend_use_vulkan()) return 3;

    setenv("PAPERCUT_NVN_UI", "vulkan", 1);
    if (!ui_backend_use_vulkan()) return 4;

    unsetenv("PAPERCUT_VK_HEADLESS");
    if (ui_backend_headless_vulkan()) return 5;

    setenv("PAPERCUT_VK_HEADLESS", "0", 1);
    if (ui_backend_headless_vulkan()) return 6;

    setenv("PAPERCUT_VK_HEADLESS", "1", 1);
    if (!ui_backend_headless_vulkan()) return 7;

    return 0;
}
