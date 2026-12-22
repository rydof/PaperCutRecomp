#include "runtime/nvn/controller_icons.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static ControllerAtlasEntry s_entries[CONTROLLER_ATLAS_COUNT];
static bool s_entries_init = false;

static void ensure_entries_init(void) {
    if (s_entries_init) return;
    for (uint16_t i = 0; i < CONTROLLER_ATLAS_COUNT; i++) {
        s_entries[i].atlas_index = i;
        s_entries[i].width = kControllerAtlases[i].width;
        s_entries[i].height = kControllerAtlases[i].height;
        s_entries[i].nvn_format = kControllerAtlases[i].nvn_format;
        s_entries[i].level0_fnv1a_64 = kControllerAtlases[i].level0_fnv1a_64;
    }
    s_entries_init = true;
}

uint64_t controller_icons_fnv1a_64_update(uint64_t h, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 0x100000001b3ULL;
    }
    return h;
}

uint64_t controller_icons_fnv1a_64(const void *data, size_t len) {
    return controller_icons_fnv1a_64_update(0xcbf29ce484222325ULL, data, len);
}

bool controller_icons_has_dim(uint32_t w, uint32_t h, uint32_t nvn_fmt) {
    for (uint32_t i = 0; i < CONTROLLER_ATLAS_COUNT; i++) {
        if (kControllerAtlases[i].width == w && kControllerAtlases[i].height == h &&
            kControllerAtlases[i].nvn_format == nvn_fmt) {
            return true;
        }
    }
    return false;
}

const ControllerAtlasEntry *controller_icons_match(uint32_t w, uint32_t h, uint32_t nvn_fmt, uint64_t fnv1a_hash) {
    ensure_entries_init();
    for (uint32_t i = 0; i < CONTROLLER_ATLAS_COUNT; i++) {
        if (s_entries[i].width == w && s_entries[i].height == h &&
            s_entries[i].nvn_format == nvn_fmt && s_entries[i].level0_fnv1a_64 == fnv1a_hash) {
            return &s_entries[i];
        }
    }
    return NULL;
}

// ---------------------------------------------------------------------------
// BC3 (DXT5) -> RGBA8 CPU decoder
// ---------------------------------------------------------------------------
static inline void rgb565_to_rgb888(uint16_t c, uint8_t *r, uint8_t *g, uint8_t *b) {
    uint8_t r5 = (uint8_t)((c >> 11) & 0x1f);
    uint8_t g6 = (uint8_t)((c >> 5) & 0x3f);
    uint8_t b5 = (uint8_t)(c & 0x1f);
    *r = (uint8_t)((r5 << 3) | (r5 >> 2));
    *g = (uint8_t)((g6 << 2) | (g6 >> 4));
    *b = (uint8_t)((b5 << 3) | (b5 >> 2));
}

void controller_icons_decode_bc3(const uint8_t *src_blocks, uint32_t w, uint32_t h, uint8_t *dst_rgba8) {
    uint32_t bw = (w + 3) / 4;
    uint32_t bh = (h + 3) / 4;

    for (uint32_t by = 0; by < bh; by++) {
        for (uint32_t bx = 0; bx < bw; bx++) {
            const uint8_t *blk = src_blocks + ((size_t)by * bw + bx) * 16;

            // Alpha block (bytes 0..7)
            uint8_t a0 = blk[0];
            uint8_t a1 = blk[1];
            uint8_t apal[8];
            apal[0] = a0;
            apal[1] = a1;
            if (a0 > a1) {
                for (int i = 1; i <= 6; i++)
                    apal[i + 1] = (uint8_t)(((7 - i) * a0 + i * a1 + 3) / 7);
            } else {
                for (int i = 1; i <= 4; i++)
                    apal[i + 1] = (uint8_t)(((5 - i) * a0 + i * a1 + 2) / 5);
                apal[6] = 0;
                apal[7] = 255;
            }
            uint64_t abits = 0;
            for (int i = 0; i < 6; i++) abits |= (uint64_t)blk[2 + i] << (8 * i);

            // Color block (bytes 8..15)
            uint16_t c0 = (uint16_t)(blk[8] | (blk[9] << 8));
            uint16_t c1 = (uint16_t)(blk[10] | (blk[11] << 8));
            uint8_t rgb[4][3];
            rgb565_to_rgb888(c0, &rgb[0][0], &rgb[0][1], &rgb[0][2]);
            rgb565_to_rgb888(c1, &rgb[1][0], &rgb[1][1], &rgb[1][2]);
            for (int ch = 0; ch < 3; ch++) {
                rgb[2][ch] = (uint8_t)((2 * rgb[0][ch] + rgb[1][ch] + 1) / 3);
                rgb[3][ch] = (uint8_t)((rgb[0][ch] + 2 * rgb[1][ch] + 1) / 3);
            }
            uint32_t cbits = (uint32_t)blk[12] | ((uint32_t)blk[13] << 8) |
                             ((uint32_t)blk[14] << 16) | ((uint32_t)blk[15] << 24);

            for (uint32_t py = 0; py < 4; py++) {
                uint32_t gy = by * 4 + py;
                if (gy >= h) continue;
                for (uint32_t px = 0; px < 4; px++) {
                    uint32_t gx = bx * 4 + px;
                    if (gx >= w) continue;
                    uint32_t idx = py * 4 + px;
                    uint32_t ci = (cbits >> (2 * idx)) & 3u;
                    uint32_t ai = (uint32_t)((abits >> (3 * idx)) & 7u);
                    uint8_t *out = dst_rgba8 + ((size_t)gy * w + gx) * 4;
                    out[0] = rgb[ci][0];
                    out[1] = rgb[ci][1];
                    out[2] = rgb[ci][2];
                    out[3] = apal[ai];
                }
            }
        }
    }
}

// ---------------------------------------------------------------------------
// 2D Anti-Aliased Paper-Craft RGBA8 Renderer
// ---------------------------------------------------------------------------
typedef struct { uint8_t r, g, b, a; } Color4;

static const Color4 COL_INK         = { 35,  31,  32, 255 };
static const Color4 COL_KEY_BG      = { 28,  30,  38, 255 };
static const Color4 COL_WHITE       = { 255, 255, 255, 255 };
static const Color4 COL_KEY_SHADOW  = { 12,  12,  16, 220 };
static const Color4 COL_PAPER_CREAM = { 248, 244, 232, 255 };
static const Color4 COL_PAPER_WARM  = { 235, 228, 210, 255 };
static const Color4 COL_DARK_SLATE  = { 58,  62,  72, 255 };
static const Color4 COL_MID_GRAY    = { 140, 146, 158, 255 };
static const Color4 COL_LIGHT_GRAY  = { 215, 218, 224, 255 };
static const Color4 COL_GREEN       = { 76,  187, 92, 255 };
static const Color4 COL_RED         = { 228, 72,  72, 255 };
static const Color4 COL_BLUE        = { 68,  138, 235, 255 };
static const Color4 COL_YELLOW      = { 245, 198, 52, 255 };
static const Color4 COL_PINK        = { 226, 108, 178, 255 };
static const Color4 COL_SHADOW      = { 25,  22,  24, 70 };

typedef struct {
    uint8_t *buf;
    uint32_t stride; // in pixels (atlas width)
    uint32_t rx, ry, rw, rh;
} Canvas;

static inline float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline float smoothstep(float edge0, float edge1, float x) {
    float t = clampf((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static void blend_pixel(Canvas *c, int lx, int ly, Color4 src, float cov) {
    if (lx < 0 || ly < 0 || (uint32_t)lx >= c->rw || (uint32_t)ly >= c->rh) return;
    float sa = (src.a / 255.0f) * clampf(cov, 0.0f, 1.0f);
    if (sa <= 0.001f) return;
    uint32_t by = c->ry + (c->rh - 1u - (uint32_t)ly);
    uint8_t *dst = c->buf + ((size_t)by * c->stride + (c->rx + (uint32_t)lx)) * 4;
    float da = dst[3] / 255.0f;
    float out_a = sa + da * (1.0f - sa);
    if (out_a <= 0.0001f) return;
    for (int i = 0; i < 3; i++) {
        float sc = src.r;
        if (i == 1) sc = src.g;
        else if (i == 2) sc = src.b;
        float dc = dst[i];
        float oc = (sc * sa + dc * da * (1.0f - sa)) / out_a;
        dst[i] = (uint8_t)clampf(oc + 0.5f, 0.0f, 255.0f);
    }
    dst[3] = (uint8_t)clampf(out_a * 255.0f + 0.5f, 0.0f, 255.0f);
}

static void punch_pixel(Canvas *c, int lx, int ly, float cov) {
    if (lx < 0 || ly < 0 || (uint32_t)lx >= c->rw || (uint32_t)ly >= c->rh) return;
    float k = clampf(cov, 0.0f, 1.0f);
    if (k <= 0.001f) return;
    uint32_t by = c->ry + (c->rh - 1u - (uint32_t)ly);
    uint8_t *dst = c->buf + ((size_t)by * c->stride + (c->rx + (uint32_t)lx)) * 4;
    dst[3] = (uint8_t)clampf((float)dst[3] * (1.0f - k) + 0.5f, 0.0f, 255.0f);
}

static inline void blend_pixel_fast(uint8_t *dst, Color4 src, float cov) {
    float sa = (src.a * (1.0f / 255.0f)) * cov;
    if (sa <= 0.001f) return;
    if (sa >= 0.999f) {
        dst[0] = src.r;
        dst[1] = src.g;
        dst[2] = src.b;
        dst[3] = 255;
        return;
    }
    float inv_sa = 1.0f - sa;
    float da = dst[3] * (1.0f / 255.0f);
    float out_a = sa + da * inv_sa;
    if (out_a <= 0.0001f) return;
    float inv_out_a = 1.0f / out_a;
    float w_dst = da * inv_sa;
    dst[0] = (uint8_t)clampf(((float)src.r * sa + (float)dst[0] * w_dst) * inv_out_a + 0.5f, 0.0f, 255.0f);
    dst[1] = (uint8_t)clampf(((float)src.g * sa + (float)dst[1] * w_dst) * inv_out_a + 0.5f, 0.0f, 255.0f);
    dst[2] = (uint8_t)clampf(((float)src.b * sa + (float)dst[2] * w_dst) * inv_out_a + 0.5f, 0.0f, 255.0f);
    dst[3] = (uint8_t)clampf(out_a * 255.0f + 0.5f, 0.0f, 255.0f);
}

static void fill_circle(Canvas *c, float cx, float cy, float r, Color4 fill, float outline, bool shadow) {
    float pad = outline + 3.0f;
    int x0 = (int)floorf(cx - r - pad); if (x0 < 0) x0 = 0;
    int y0 = (int)floorf(cy - r - pad); if (y0 < 0) y0 = 0;
    int x1 = (int)ceilf(cx + r + pad + 2.0f); if (x1 > (int)c->rw) x1 = (int)c->rw;
    int y1 = (int)ceilf(cy + r + pad + 2.5f); if (y1 > (int)c->rh) y1 = (int)c->rh;
    for (int y = y0; y < y1; y++) {
        uint32_t by = c->ry + (c->rh - 1u - (uint32_t)y);
        uint8_t *row = c->buf + ((size_t)by * c->stride + c->rx) * 4;
        float py = (float)y + 0.5f;
        float dy = py - cy;
        float sdy = dy - 2.0f;
        for (int x = x0; x < x1; x++) {
            float px = (float)x + 0.5f;
            float dx = px - cx;
            uint8_t *dst = row + (size_t)x * 4;
            if (shadow) {
                float sdx = dx - 1.5f;
                float ds = sqrtf(sdx * sdx + sdy * sdy) - r;
                float scov = 1.0f - smoothstep(-0.7f, 0.7f, ds - outline * 0.5f);
                if (scov > 0.001f) blend_pixel_fast(dst, COL_SHADOW, scov);
            }
            float d = sqrtf(dx * dx + dy * dy) - r;
            if (outline > 0.0f) {
                float ocov = 1.0f - smoothstep(-0.7f, 0.7f, d - outline);
                if (ocov > 0.001f) blend_pixel_fast(dst, COL_INK, ocov);
            }
            float fcov = 1.0f - smoothstep(-0.7f, 0.7f, d);
            if (fcov > 0.001f) blend_pixel_fast(dst, fill, fcov);
        }
    }
}

static void fill_rrect(Canvas *c, float cx, float cy, float hw, float hh, float r, Color4 fill, float outline, bool shadow) {
    float pad = outline + 3.0f;
    int x0 = (int)floorf(cx - hw - pad); if (x0 < 0) x0 = 0;
    int y0 = (int)floorf(cy - hh - pad); if (y0 < 0) y0 = 0;
    int x1 = (int)ceilf(cx + hw + pad + 2.0f); if (x1 > (int)c->rw) x1 = (int)c->rw;
    int y1 = (int)ceilf(cy + hh + pad + 2.5f); if (y1 > (int)c->rh) y1 = (int)c->rh;
    float ihw = hw - r, ihh = hh - r;
    for (int y = y0; y < y1; y++) {
        uint32_t by = c->ry + (c->rh - 1u - (uint32_t)y);
        uint8_t *row = c->buf + ((size_t)by * c->stride + c->rx) * 4;
        float py = (float)y + 0.5f;
        for (int x = x0; x < x1; x++) {
            float px = (float)x + 0.5f;
            uint8_t *dst = row + (size_t)x * 4;
            if (shadow) {
                float qx = fabsf((px - 1.5f) - cx) - ihw;
                float qy = fabsf((py - 2.0f) - cy) - ihh;
                float mx = qx > 0.0f ? qx : 0.0f;
                float my = qy > 0.0f ? qy : 0.0f;
                float inside = qx > qy ? qx : qy;
                float ds = sqrtf(mx * mx + my * my) + (inside < 0.0f ? inside : 0.0f) - r;
                float scov = 1.0f - smoothstep(-0.7f, 0.7f, ds - outline * 0.5f);
                if (scov > 0.001f) blend_pixel_fast(dst, COL_SHADOW, scov);
            }
            float qx = fabsf(px - cx) - ihw;
            float qy = fabsf(py - cy) - ihh;
            float mx = qx > 0.0f ? qx : 0.0f;
            float my = qy > 0.0f ? qy : 0.0f;
            float inside = qx > qy ? qx : qy;
            float d = sqrtf(mx * mx + my * my) + (inside < 0.0f ? inside : 0.0f) - r;
            if (outline > 0.0f) {
                float ocov = 1.0f - smoothstep(-0.7f, 0.7f, d - outline);
                if (ocov > 0.001f) blend_pixel_fast(dst, COL_INK, ocov);
            }
            float fcov = 1.0f - smoothstep(-0.7f, 0.7f, d);
            if (fcov > 0.001f) blend_pixel_fast(dst, fill, fcov);
        }
    }
}

// 5x7 compact bitmap font for ASCII 32..95
static const uint8_t kFont5x7[][5] = {
    {0x00,0x00,0x00,0x00,0x00}, // ' '
    {0x00,0x00,0x5F,0x00,0x00}, // '!'
    {0x00,0x07,0x00,0x07,0x00}, // '"'
    {0x14,0x7F,0x14,0x7F,0x14}, // '#'
    {0x24,0x2A,0x7F,0x2A,0x12}, // '$'
    {0x23,0x13,0x08,0x64,0x62}, // '%'
    {0x36,0x49,0x55,0x22,0x50}, // '&'
    {0x00,0x05,0x03,0x00,0x00}, // '''
    {0x00,0x1C,0x22,0x41,0x00}, // '('
    {0x00,0x41,0x22,0x1C,0x00}, // ')'
    {0x14,0x08,0x3E,0x08,0x14}, // '*'
    {0x08,0x08,0x3E,0x08,0x08}, // '+'
    {0x00,0x50,0x30,0x00,0x00}, // ','
    {0x08,0x08,0x08,0x08,0x08}, // '-'
    {0x00,0x60,0x60,0x00,0x00}, // '.'
    {0x20,0x10,0x08,0x04,0x02}, // '/'
    {0x3E,0x51,0x49,0x45,0x3E}, // '0'
    {0x00,0x42,0x7F,0x40,0x00}, // '1'
    {0x42,0x61,0x51,0x49,0x46}, // '2'
    {0x21,0x41,0x45,0x4B,0x31}, // '3'
    {0x18,0x14,0x12,0x7F,0x10}, // '4'
    {0x27,0x45,0x45,0x45,0x39}, // '5'
    {0x3C,0x4A,0x49,0x49,0x30}, // '6'
    {0x01,0x71,0x09,0x05,0x03}, // '7'
    {0x36,0x49,0x49,0x49,0x36}, // '8'
    {0x06,0x49,0x49,0x29,0x1E}, // '9'
    {0x00,0x36,0x36,0x00,0x00}, // ':'
    {0x00,0x56,0x36,0x00,0x00}, // ';'
    {0x08,0x14,0x22,0x41,0x00}, // '<'
    {0x14,0x14,0x14,0x14,0x14}, // '='
    {0x00,0x41,0x22,0x14,0x08}, // '>'
    {0x02,0x01,0x51,0x09,0x06}, // '?'
    {0x32,0x49,0x79,0x41,0x3E}, // '@'
    {0x7E,0x11,0x11,0x11,0x7E}, // 'A'
    {0x7F,0x49,0x49,0x49,0x36}, // 'B'
    {0x3E,0x41,0x41,0x41,0x22}, // 'C'
    {0x7F,0x41,0x41,0x22,0x1C}, // 'D'
    {0x7F,0x49,0x49,0x49,0x41}, // 'E'
    {0x7F,0x09,0x09,0x09,0x01}, // 'F'
    {0x3E,0x41,0x49,0x49,0x7A}, // 'G'
    {0x7F,0x08,0x08,0x08,0x7F}, // 'H'
    {0x00,0x41,0x7F,0x41,0x00}, // 'I'
    {0x20,0x40,0x41,0x3F,0x01}, // 'J'
    {0x7F,0x08,0x14,0x22,0x41}, // 'K'
    {0x7F,0x40,0x40,0x40,0x40}, // 'L'
    {0x7F,0x02,0x0C,0x02,0x7F}, // 'M'
    {0x7F,0x04,0x08,0x10,0x7F}, // 'N'
    {0x3E,0x41,0x41,0x41,0x3E}, // 'O'
    {0x7F,0x09,0x09,0x09,0x06}, // 'P'
    {0x3E,0x41,0x51,0x21,0x5E}, // 'Q'
    {0x7F,0x09,0x19,0x29,0x46}, // 'R'
    {0x46,0x49,0x49,0x49,0x31}, // 'S'
    {0x01,0x01,0x7F,0x01,0x01}, // 'T'
    {0x3F,0x40,0x40,0x40,0x3F}, // 'U'
    {0x1F,0x20,0x40,0x20,0x1F}, // 'V'
    {0x3F,0x40,0x38,0x40,0x3F}, // 'W'
    {0x63,0x14,0x08,0x14,0x63}, // 'X'
    {0x07,0x08,0x70,0x08,0x07}, // 'Y'
    {0x61,0x51,0x49,0x45,0x43}, // 'Z'
    {0x00,0x7F,0x41,0x41,0x00}, // '['
    {0x02,0x04,0x08,0x10,0x20}, // '\'
    {0x00,0x41,0x41,0x7F,0x00}, // ']'
    {0x04,0x02,0x01,0x02,0x04}, // '^'
    {0x40,0x40,0x40,0x40,0x40}, // '_'
};

static void draw_text_centered_impl(Canvas *c, const char *txt, float cx, float cy, float max_w, float max_h, Color4 col, bool punch) {
    if (!txt || !txt[0]) return;
    size_t len = strlen(txt);
    float char_w = 5.0f, gap = 1.5f;
    float total_w = (float)len * char_w + (float)(len - 1) * gap;
    float scale_x = max_w / total_w;
    float scale_y = max_h / 7.0f;
    float scale = scale_x < scale_y ? scale_x : scale_y;
    if (scale < 0.8f) scale = 0.8f;

    float start_x = cx - (total_w * scale) * 0.5f;
    float start_y = cy - (7.0f * scale) * 0.5f;

    for (size_t i = 0; i < len; i++) {
        char ch = txt[i];
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
        if (ch < 32 || ch > 95) ch = '?';
        const uint8_t *glyph = kFont5x7[ch - 32];
        float gx0 = start_x + (float)i * (char_w + gap) * scale;
        for (int col_i = 0; col_i < 5; col_i++) {
            uint8_t bits = glyph[col_i];
            for (int row_i = 0; row_i < 7; row_i++) {
                if ((bits >> row_i) & 1) {
                    int x0 = (int)floorf(gx0 + col_i * scale);
                    int y0 = (int)floorf(start_y + row_i * scale);
                    int x1 = (int)ceilf(gx0 + (col_i + 1) * scale);
                    int y1 = (int)ceilf(start_y + (row_i + 1) * scale);
                    for (int py = y0; py < y1; py++) {
                        for (int px = x0; px < x1; px++) {
                            if (punch) punch_pixel(c, px, py, 1.0f);
                            else blend_pixel(c, px, py, col, 1.0f);
                        }
                    }
                }
            }
        }
    }
}

static void draw_text_centered(Canvas *c, const char *txt, float cx, float cy, float max_w, float max_h, Color4 col) {
    draw_text_centered_impl(c, txt, cx, cy, max_w, max_h, col, false);
}

static void punch_text_centered(Canvas *c, const char *txt, float cx, float cy, float max_w, float max_h) {
    draw_text_centered_impl(c, txt, cx, cy, max_w, max_h, COL_WHITE, true);
}

static void scancode_label(int sc, char *out, size_t out_sz) {
    if (sc <= 0) {
        snprintf(out, out_sz, "-");
        return;
    }
    if (sc >= 4 && sc <= 29) { // SDL_SCANCODE_A..Z
        snprintf(out, out_sz, "%c", 'A' + (sc - 4));
        return;
    }
    if (sc >= 30 && sc <= 38) { // 1..9
        snprintf(out, out_sz, "%c", '1' + (sc - 30));
        return;
    }
    switch (sc) {
        case 39: snprintf(out, out_sz, "0"); break;
        case 40: snprintf(out, out_sz, "ENT"); break;
        case 41: snprintf(out, out_sz, "ESC"); break;
        case 42: snprintf(out, out_sz, "BSP"); break;
        case 43: snprintf(out, out_sz, "TAB"); break;
        case 44: snprintf(out, out_sz, "SPC"); break;
        case 79: snprintf(out, out_sz, ">"); break;
        case 80: snprintf(out, out_sz, "<"); break;
        case 81: snprintf(out, out_sz, "V"); break;
        case 82: snprintf(out, out_sz, "^"); break;
        case 224: case 228: snprintf(out, out_sz, "CTL"); break;
        case 225: case 229: snprintf(out, out_sz, "SHF"); break;
        case 226: case 230: snprintf(out, out_sz, "ALT"); break;
        default: snprintf(out, out_sz, "K%d", sc); break;
    }
}

static int role_to_key_action(IconRole role) {
    switch (role) {
        case ROLE_BTN_A: return KA_A;
        case ROLE_BTN_B: return KA_B;
        case ROLE_BTN_X: return KA_X;
        case ROLE_BTN_Y: return KA_Y;
        case ROLE_BTN_L: return KA_L;
        case ROLE_BTN_R: return KA_R;
        case ROLE_BTN_ZL: return KA_ZL;
        case ROLE_BTN_ZR: return KA_ZR;
        case ROLE_BTN_SL: return KA_SL;
        case ROLE_BTN_SR: return KA_SR;
        case ROLE_BTN_PLUS: return KA_PLUS;
        case ROLE_BTN_MINUS: return KA_MINUS;
        case ROLE_DPAD_UP: return KA_DPAD_UP;
        case ROLE_DPAD_DOWN: return KA_DPAD_DOWN;
        case ROLE_DPAD_LEFT: return KA_DPAD_LEFT;
        case ROLE_DPAD_RIGHT: return KA_DPAD_RIGHT;
        case ROLE_STICK_L: return KA_LSTICK_CLICK;
        case ROLE_STICK_R: return KA_RSTICK_CLICK;
        case ROLE_STICK_L_CLICK: return KA_LSTICK_CLICK;
        case ROLE_STICK_R_CLICK: return KA_RSTICK_CLICK;
        case ROLE_BTN_GENERIC: return KA_A;
        default: return -1;
    }
}

static void role_to_keyboard_label(IconRole role, char *out, size_t out_sz) {
    if (role == ROLE_ARROW_L) { snprintf(out, out_sz, "<"); return; }
    if (role == ROLE_ARROW_R) { snprintf(out, out_sz, ">"); return; }
    if (role == ROLE_STICK_L) {
        char u[8], l[8], d[8], r[8];
        scancode_label(g_settings.keybinds[KA_LSTICK_UP], u, sizeof(u));
        scancode_label(g_settings.keybinds[KA_LSTICK_LEFT], l, sizeof(l));
        scancode_label(g_settings.keybinds[KA_LSTICK_DOWN], d, sizeof(d));
        scancode_label(g_settings.keybinds[KA_LSTICK_RIGHT], r, sizeof(r));
        if (strlen(u) == 1 && strlen(l) == 1 && strlen(d) == 1 && strlen(r) == 1 &&
            u[0] != '-' && l[0] != '-' && d[0] != '-' && r[0] != '-') {
            snprintf(out, out_sz, "%c%c%c%c", u[0], l[0], d[0], r[0]);
        } else {
            snprintf(out, out_sz, "LS");
        }
        return;
    }
    if (role == ROLE_STICK_R) { snprintf(out, out_sz, "RS"); return; }
    if (role == ROLE_STICK_L_CLICK) {
        int sc = g_settings.keybinds[KA_LSTICK_CLICK];
        if (sc > 0) scancode_label(sc, out, out_sz);
        else snprintf(out, out_sz, "LS");
        return;
    }
    if (role == ROLE_STICK_R_CLICK) {
        int sc = g_settings.keybinds[KA_RSTICK_CLICK];
        if (sc > 0) scancode_label(sc, out, out_sz);
        else snprintf(out, out_sz, "RS");
        return;
    }
    if (role == ROLE_BTN_SL) {
        int sc = g_settings.keybinds[KA_SL] > 0 ? g_settings.keybinds[KA_SL] : g_settings.keybinds[KA_L];
        scancode_label(sc, out, out_sz);
        return;
    }
    if (role == ROLE_BTN_SR) {
        int sc = g_settings.keybinds[KA_SR] > 0 ? g_settings.keybinds[KA_SR] : g_settings.keybinds[KA_R];
        scancode_label(sc, out, out_sz);
        return;
    }
    int ka = role_to_key_action(role);
    if (ka >= 0 && ka < KA_COUNT) {
        scancode_label(g_settings.keybinds[ka], out, out_sz);
    } else {
        snprintf(out, out_sz, "?");
    }
}

static void draw_controller_body(Canvas *c, int ctrl_type) {
    float cx = c->rw * 0.5f, cy = c->rh * 0.5f;
    float s = (c->rw < c->rh ? c->rw : c->rh);
    float outline = clampf(s * 0.03f, 1.5f, 4.0f);

    if (ctrl_type == CTRL_KEYBOARD) {
        fill_rrect(c, cx, cy, s * 0.42f, s * 0.26f, s * 0.06f, COL_PAPER_CREAM, outline, true);
        // Keycap grid
        for (int row = 0; row < 3; row++) {
            for (int col = 0; col < 6; col++) {
                float kx = cx - s * 0.28f + col * s * 0.112f;
                float ky = cy - s * 0.11f + row * s * 0.105f;
                fill_rrect(c, kx, ky, s * 0.042f, s * 0.036f, s * 0.01f, COL_PAPER_WARM, outline * 0.5f, false);
            }
        }
        return;
    }

    Color4 body_col = COL_DARK_SLATE;
    if (ctrl_type == CTRL_XBOX) body_col = COL_PAPER_CREAM;
    else if (ctrl_type == CTRL_PLAYSTATION) body_col = COL_DARK_SLATE;
    else if (ctrl_type == CTRL_SWITCH_PRO) body_col = COL_MID_GRAY;

    // Grips + main body
    fill_rrect(c, cx - s * 0.24f, cy + s * 0.12f, s * 0.11f, s * 0.20f, s * 0.08f, body_col, outline, true);
    fill_rrect(c, cx + s * 0.24f, cy + s * 0.12f, s * 0.11f, s * 0.20f, s * 0.08f, body_col, outline, true);
    fill_rrect(c, cx, cy - s * 0.02f, s * 0.34f, s * 0.20f, s * 0.12f, body_col, outline, true);

    if (ctrl_type == CTRL_PLAYSTATION) {
        // Touchpad
        fill_rrect(c, cx, cy - s * 0.06f, s * 0.12f, s * 0.07f, s * 0.02f, COL_MID_GRAY, outline * 0.5f, false);
    } else if (ctrl_type == CTRL_XBOX) {
        // Xbox guide button
        fill_circle(c, cx, cy - s * 0.06f, s * 0.055f, COL_GREEN, outline * 0.5f, false);
    } else if (ctrl_type == CTRL_SWITCH_PRO) {
        // Center +/-
        fill_circle(c, cx - s * 0.06f, cy - s * 0.06f, s * 0.025f, COL_INK, 0.0f, false);
        fill_circle(c, cx + s * 0.06f, cy - s * 0.06f, s * 0.025f, COL_INK, 0.0f, false);
    }
}

static void render_role_icon(Canvas *c, IconRole role, int ctrl_type) {
    float cx = c->rw * 0.5f, cy = c->rh * 0.5f;
    float s = (c->rw < c->rh ? c->rw : c->rh);
    float outline = clampf(s * 0.045f, 1.5f, 3.5f);

    if (role == ROLE_CTRL_BODY_SINGLE || role == ROLE_CTRL_BODY_PAIR ||
        role == ROLE_CTRL_BODY_PRO || role == ROLE_CTRL_BODY_HANDHELD) {
        draw_controller_body(c, ctrl_type);
        return;
    }

    if (ctrl_type == CTRL_KEYBOARD) {
        char label[16] = "?";
        role_to_keyboard_label(role, label, sizeof(label));
        // Native Unity button sprites are pure white (255,255,255) alpha masks
        // multiplied by Unity UI vertex tinting (navy blue on cream paper, white on dark banners).
        // Draw a crisp rounded-square keycap silhouette in pure white and punch out the key label.
        fill_rrect(c, cx, cy, s * 0.41f, s * 0.39f, s * 0.11f, COL_WHITE, 0.0f, false);
        punch_text_centered(c, label, cx, cy, s * 0.62f, s * 0.48f);
        return;
    }

    // Gamepad roles: pure white alpha masks with punched-out glyph labels so Unity vertex tinting applies cleanly.
    const char *label = NULL;
    bool circle = true;

    if (ctrl_type == CTRL_XBOX) {
        switch (role) {
            case ROLE_BTN_A: label = "A"; break;
            case ROLE_BTN_B: label = "B"; break;
            case ROLE_BTN_X: label = "X"; break;
            case ROLE_BTN_Y: label = "Y"; break;
            case ROLE_BTN_L: case ROLE_BTN_SL: label = "LB"; circle = false; break;
            case ROLE_BTN_R: case ROLE_BTN_SR: label = "RB"; circle = false; break;
            case ROLE_BTN_ZL: label = "LT"; circle = false; break;
            case ROLE_BTN_ZR: label = "RT"; circle = false; break;
            case ROLE_BTN_PLUS: label = "MNU"; break;
            case ROLE_BTN_MINUS: label = "VW"; break;
            case ROLE_STICK_L: case ROLE_STICK_L_CLICK: label = "LS"; break;
            case ROLE_STICK_R: case ROLE_STICK_R_CLICK: label = "RS"; break;
            case ROLE_DPAD_UP: label = "^"; break;
            case ROLE_DPAD_DOWN: label = "V"; break;
            case ROLE_DPAD_LEFT: case ROLE_ARROW_L: label = "<"; break;
            case ROLE_DPAD_RIGHT: case ROLE_ARROW_R: label = ">"; break;
            default: label = "*"; break;
        }
    } else if (ctrl_type == CTRL_PLAYSTATION) {
        switch (role) {
            case ROLE_BTN_A: label = "O"; break;
            case ROLE_BTN_B: label = "X"; break;
            case ROLE_BTN_X: label = "^"; break;
            case ROLE_BTN_Y: label = "[]"; break;
            case ROLE_BTN_L: case ROLE_BTN_SL: label = "L1"; circle = false; break;
            case ROLE_BTN_R: case ROLE_BTN_SR: label = "R1"; circle = false; break;
            case ROLE_BTN_ZL: label = "L2"; circle = false; break;
            case ROLE_BTN_ZR: label = "R2"; circle = false; break;
            case ROLE_BTN_PLUS: label = "OPT"; break;
            case ROLE_BTN_MINUS: label = "SHR"; break;
            case ROLE_STICK_L: case ROLE_STICK_L_CLICK: label = "L3"; break;
            case ROLE_STICK_R: case ROLE_STICK_R_CLICK: label = "R3"; break;
            case ROLE_DPAD_UP: label = "^"; break;
            case ROLE_DPAD_DOWN: label = "V"; break;
            case ROLE_DPAD_LEFT: case ROLE_ARROW_L: label = "<"; break;
            case ROLE_DPAD_RIGHT: case ROLE_ARROW_R: label = ">"; break;
            default: label = "*"; break;
        }
    } else { // CTRL_SWITCH_PRO
        switch (role) {
            case ROLE_BTN_A: label = "A"; break;
            case ROLE_BTN_B: label = "B"; break;
            case ROLE_BTN_X: label = "X"; break;
            case ROLE_BTN_Y: label = "Y"; break;
            case ROLE_BTN_L: label = "L"; circle = false; break;
            case ROLE_BTN_R: label = "R"; circle = false; break;
            case ROLE_BTN_ZL: label = "ZL"; circle = false; break;
            case ROLE_BTN_ZR: label = "ZR"; circle = false; break;
            case ROLE_BTN_SL: label = "SL"; circle = false; break;
            case ROLE_BTN_SR: label = "SR"; circle = false; break;
            case ROLE_BTN_PLUS: label = "+"; break;
            case ROLE_BTN_MINUS: label = "-"; break;
            case ROLE_STICK_L: case ROLE_STICK_L_CLICK: label = "L"; break;
            case ROLE_STICK_R: case ROLE_STICK_R_CLICK: label = "R"; break;
            case ROLE_DPAD_UP: label = "^"; break;
            case ROLE_DPAD_DOWN: label = "V"; break;
            case ROLE_DPAD_LEFT: case ROLE_ARROW_L: label = "<"; break;
            case ROLE_DPAD_RIGHT: case ROLE_ARROW_R: label = ">"; break;
            default: label = "*"; break;
        }
    }

    if (circle) {
        fill_circle(c, cx, cy, s * 0.38f, COL_WHITE, 0.0f, false);
    } else {
        fill_rrect(c, cx, cy, s * 0.42f, s * 0.30f, s * 0.10f, COL_WHITE, 0.0f, false);
    }
    punch_text_centered(c, label, cx, cy, s * 0.56f, s * 0.44f);
}

bool controller_icons_patch_atlas(const ControllerAtlasEntry *entry, const uint8_t *src_level0, size_t src_bytes,
                                  uint8_t *dst_rgba8, int ctrl_type) {
    if (!entry || !src_level0 || !dst_rgba8) return false;
    uint32_t w = entry->width;
    uint32_t h = entry->height;

    if (entry->nvn_format == 0x44u) {
        size_t need = (size_t)((w + 3) / 4) * ((h + 3) / 4) * 16;
        if (src_bytes < need) return false;
        controller_icons_decode_bc3(src_level0, w, h, dst_rgba8);
    } else if (entry->nvn_format == 0x25u) {
        size_t need = (size_t)w * h * 4;
        if (src_bytes < need) return false;
        memcpy(dst_rgba8, src_level0, need);
    } else {
        return false;
    }

    if (ctrl_type == CTRL_JOYCON) {
        return true;
    }

    for (uint32_t i = 0; i < CONTROLLER_SPRITE_RECT_COUNT; i++) {
        const ControllerSpriteRect *r = &kControllerSpriteRects[i];
        if (r->atlas_index != entry->atlas_index) continue;
        if (r->role == ROLE_UNKNOWN) continue;
        if (r->x + r->w > w || r->y + r->h > h) continue;

        uint32_t draw_x = r->x, draw_y = r->y, draw_w = r->w, draw_h = r->h;
        bool is_body = r->role == ROLE_CTRL_BODY_SINGLE || r->role == ROLE_CTRL_BODY_PAIR ||
                       r->role == ROLE_CTRL_BODY_PRO || r->role == ROLE_CTRL_BODY_HANDHELD;
        bool is_arrow = r->role == ROLE_ARROW_L || r->role == ROLE_ARROW_R;
        if (!is_body && !is_arrow) {
            uint32_t min_dim = r->w < r->h ? r->w : r->h;
            uint32_t max_dim = r->w > r->h ? r->w : r->h;
            // Wide/tall sprite rects (e.g. tutorial banners) contain non-icon art;
            // only replace a centered square so we don't clobber surrounding pixels.
            if (max_dim > min_dim + min_dim / 3) {
                draw_w = min_dim;
                draw_h = min_dim;
                draw_x = r->x + (r->w - min_dim) / 2;
                draw_y = r->y + (r->h - min_dim) / 2;
            }
        }

        // Clear only the icon sub-rect we are about to redraw.
        for (uint32_t py = 0; py < draw_h; py++) {
            memset(dst_rgba8 + ((size_t)(draw_y + py) * w + draw_x) * 4, 0, (size_t)draw_w * 4);
        }

        Canvas c = {
            .buf = dst_rgba8,
            .stride = w,
            .rx = draw_x,
            .ry = draw_y,
            .rw = draw_w,
            .rh = draw_h,
        };
        render_role_icon(&c, r->role, ctrl_type);
    }

    return true;
}
