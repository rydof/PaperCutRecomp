// Chooses the host present path. PAPERCUT_NVN_UI selects the ported NVN/Vulkan loop; by default the existing
// synthetic bring-up loop stays active, so this change alone cannot fabricate or alter game pixels.
#include <stdlib.h>
#include <string.h>

#include "rt.h"

bool ui_backend_use_vulkan(void) {
    const char *v = getenv("PAPERCUT_NVN_UI");
    return v && (!strcmp(v, "1") || !strcmp(v, "vulkan"));
}

bool ui_backend_headless_vulkan(void) {
    const char *v = getenv("PAPERCUT_VK_HEADLESS");
    return v && (!strcmp(v, "1") || !strcmp(v, "headless"));
}
