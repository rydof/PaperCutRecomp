#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

bool vk_imgui_backend_init(void);
void vk_imgui_backend_shutdown(void);
void vk_imgui_new_frame(void);
void vk_imgui_render_draw_data(void *draw_data, void *cmd);
void vk_imgui_fonts_changed(void);
uint64_t vk_imgui_texture_rgba(const void *rgba, int w, int h);
void vk_imgui_texture_free(uint64_t id);

#ifdef __cplusplus
}
#endif
