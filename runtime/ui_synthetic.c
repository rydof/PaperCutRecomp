// Synthetic host present path for boot bring-up. This does not consume guest/NVN output; it publishes the deterministic
// frame produced by runtime/frame.c to an offscreen surface and a captured image. No window is created: the bring-up
// runtime must never appear on a display, take focus, or capture the pointer.
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>

#include "rt.h"
#include "trace.h"

static unsigned env_uint(const char *name, unsigned fallback) {
    const char *s = getenv(name);
    if (!s || !*s) return fallback;
    char *end = NULL;
    unsigned long v = strtoul(s, &end, 10);
    return (end && *end == '\0') ? (unsigned)v : fallback;
}

int ui_run(void) {
    const unsigned width = env_uint("SAVAGEWIND_FRAME_WIDTH", 1280u);
    const unsigned height = env_uint("SAVAGEWIND_FRAME_HEIGHT", 720u);
    const unsigned limit = env_uint("SAVAGEWIND_FRAME_LIMIT", 0u);
    const char *dump = getenv("SAVAGEWIND_FRAME_DUMP");

    frame_reset(width, height);
    LOG("[frame] synthetic source %ux%u (limit %u)\n", width, height, limit);

    if (!SDL_Init(0)) LOG("[frame] SDL_Init(0) failed: %s\n", SDL_GetError());
    SDL_Renderer *renderer = NULL;
    SDL_Texture *texture = NULL;
    SDL_Surface *surface = NULL;

    surface = SDL_CreateSurface((int)width, (int)height, SDL_PIXELFORMAT_RGBA32);
    if (surface) renderer = SDL_CreateSoftwareRenderer(surface);
    if (!renderer) LOG("[frame] software renderer unavailable: %s\n", SDL_GetError());

    if (renderer) {
        texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING,
                                    (int)width, (int)height);
        if (!texture) LOG("[frame] SDL_CreateTexture failed: %s\n", SDL_GetError());
    }

    for (;;) {
        uint64_t seq = 0;
        const uint8_t *pixels = frame_next(&seq);
        if (!pixels) {
            LOG("[frame] no pixel buffer\n");
            break;
        }
        if (seq == 1 && dump && *dump) {
            if (frame_write_ppm(dump)) LOG("[frame] captured %s\n", dump);
            else LOG("[frame] capture failed: %s\n", dump);
        }
        if (texture) {
            if (!SDL_UpdateTexture(texture, NULL, pixels, (int)(width * 4u)))
                LOG("[frame] SDL_UpdateTexture failed: %s\n", SDL_GetError());
            SDL_RenderClear(renderer);
            SDL_RenderTexture(renderer, texture, NULL, NULL);
            SDL_RenderPresent(renderer);
        }
        if (trace_stage_reached("first_command_submit")) trace_milestone("first_present");
        LOG("[frame] present #%llu %ux%u (%s)\n", (unsigned long long)seq, width, height,
            texture ? "offscreen" : "pixel-buffer only");
        if (limit && seq >= limit) break;
        plat_wait_until_ns(plat_now_ns() + 16666667ull);
    }

    if (texture) SDL_DestroyTexture(texture);
    if (renderer) SDL_DestroyRenderer(renderer);
    if (surface) SDL_DestroySurface(surface);
    SDL_Quit();
    return RT_REBOOT_NONE;
}
