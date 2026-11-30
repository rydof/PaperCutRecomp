// Synthetic bring-up frame producer. This is deliberately independent of SDL and of the guest: it gives the host a
// deterministic image source so the first frame can be built, tested, and captured before real NVN presentation exists.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rt.h"

static uint8_t *g_pixels;
static unsigned g_w, g_h;
static uint64_t g_seq, g_drawn;

void frame_reset(unsigned width, unsigned height) {
    free(g_pixels);
    g_pixels = NULL;
    g_w = width;
    g_h = height;
    g_seq = 0;
    g_drawn = 0;
    if (width == 0 || height == 0) return;
    g_pixels = (uint8_t *)calloc((size_t)width * (size_t)height * 4u, 1);
}

const uint8_t *frame_next(uint64_t *seq) {
    if (!g_pixels) return NULL;
    g_seq++;
    g_drawn++;
    if (seq) *seq = g_seq;

    const unsigned bar_w = g_w / 8u ? g_w / 8u : 1u;
    const unsigned bar_h = g_h / 4u ? g_h / 4u : 1u;
    const unsigned step = g_w / 4u ? g_w / 4u : 1u;
    const unsigned span = g_w > bar_w ? g_w - bar_w : 1u;
    const unsigned bar_x = (unsigned)((g_seq * step) % span);
    const unsigned bar_y = g_h > bar_h ? (g_h - bar_h) / 2u : 0u;
    const unsigned denom_x = g_w > 1 ? g_w - 1u : 1u;
    const unsigned denom_y = g_h > 1 ? g_h - 1u : 1u;

    for (unsigned y = 0; y < g_h; y++) {
        uint8_t *row = g_pixels + (size_t)y * g_w * 4u;
        for (unsigned x = 0; x < g_w; x++) {
            uint8_t *p = row + (size_t)x * 4u;
            bool marker = x >= bar_x && x < bar_x + bar_w && y >= bar_y && y < bar_y + bar_h;
            p[0] = marker ? 255u : (uint8_t)(x * 255u / denom_x);
            p[1] = marker ? 255u : (uint8_t)(y * 255u / denom_y);
            p[2] = marker ? 255u : 128u;
            p[3] = 255u;
        }
    }
    return g_pixels;
}

bool frame_write_ppm(const char *path) {
    if (!path || !g_pixels) return false;
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    char header[64];
    int n = snprintf(header, sizeof header, "P6\n%u %u\n255\n", g_w, g_h);
    if (n <= 0 || (size_t)n >= sizeof header || fwrite(header, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        return false;
    }
    bool ok = true;
    for (size_t i = 0; i < (size_t)g_w * (size_t)g_h; i++) {
        const uint8_t *p = g_pixels + i * 4u;
        if (fwrite(p, 1, 3, f) != 3) { ok = false; break; }
    }
    return fclose(f) == 0 && ok;
}

int frame_width(void) { return (int)g_w; }
int frame_height(void) { return (int)g_h; }
uint64_t frame_count(void) { return g_drawn; }
