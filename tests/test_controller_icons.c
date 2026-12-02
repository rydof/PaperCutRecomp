#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "runtime/nvn/controller_icons.h"

static void test_bc3_decode(void) {
    // 4x4 block: alpha endpoints a0=255, a1=0, all indices = 0 -> alpha=255
    // color c0=0xF800 (red: 255, 0, 0), c1=0x001F (blue: 0, 0, 255)
    // indices: pixel 0 -> 0 (red), pixel 1 -> 1 (blue), pixel 2 -> 2 (2/3 red + 1/3 blue)
    uint8_t blk[16] = {
        255, 0, 0, 0, 0, 0, 0, 0, // alpha
        0x00, 0xF8,               // c0 = red
        0x1F, 0x00,               // c1 = blue
        0x24, 0x00, 0x00, 0x00    // pixel 0=0, pixel 1=1, pixel 2=2, rest=0 (0b00_10_01_00 = 0x24)
    };
    uint8_t rgba[4 * 4 * 4];
    controller_icons_decode_bc3(blk, 4, 4, rgba);

    // Pixel 0: red, alpha 255
    assert(rgba[0] == 255 && rgba[1] == 0 && rgba[2] == 0 && rgba[3] == 255);
    // Pixel 1: blue, alpha 255
    assert(rgba[4] == 0 && rgba[5] == 0 && rgba[6] == 255 && rgba[7] == 255);
    // Pixel 2: interpolated (170, 0, 85, 255)
    assert(rgba[8] == 170 && rgba[9] == 0 && rgba[10] == 85 && rgba[11] == 255);
    printf("  [PASS] test_bc3_decode\n");
}

static void test_match_hit_and_miss(void) {
    const ControllerAtlasMeta *m = &kControllerAtlases[0];
    assert(controller_icons_has_dim(m->width, m->height, m->nvn_format));
    assert(!controller_icons_has_dim(123, 456, 0x44u));

    const ControllerAtlasEntry *hit = controller_icons_match(m->width, m->height, m->nvn_format, m->level0_fnv1a_64);
    assert(hit != NULL);
    assert(hit->atlas_index == 0);

    const ControllerAtlasEntry *miss = controller_icons_match(m->width, m->height, m->nvn_format, m->level0_fnv1a_64 ^ 1ULL);
    assert(miss == NULL);
    printf("  [PASS] test_match_hit_and_miss\n");
}

static void test_patch_atlas_and_remap(void) {
    // Use atlas 1 (2048x1024, BC3) or find an atlas that has a ROLE_BTN_A rect
    const ControllerSpriteRect *rect_a = &kControllerSpriteRects[0];
    for (uint32_t i = 0; i < CONTROLLER_SPRITE_RECT_COUNT; i++) {
        if (kControllerSpriteRects[i].role == ROLE_BTN_A) {
            rect_a = &kControllerSpriteRects[i];
            break;
        }
    }

    const ControllerAtlasMeta *meta = &kControllerAtlases[rect_a->atlas_index];
    ControllerAtlasEntry entry = {
        .atlas_index = rect_a->atlas_index,
        .width = meta->width,
        .height = meta->height,
        .nvn_format = meta->nvn_format,
        .level0_fnv1a_64 = meta->level0_fnv1a_64,
    };

    size_t src_bytes = (meta->nvn_format == 0x44u)
                           ? (size_t)((meta->width + 3) / 4) * ((meta->height + 3) / 4) * 16
                           : (size_t)meta->width * meta->height * 4;
    uint8_t *src = calloc(1, src_bytes);
    assert(src != NULL);
    // Fill with non-zero pattern so outside-rect preservation is meaningful
    for (size_t i = 0; i < src_bytes; i++) src[i] = (uint8_t)((i * 13 + 7) & 0xFF);

    size_t rgba_bytes = (size_t)meta->width * meta->height * 4;
    uint8_t *baseline = malloc(rgba_bytes);
    uint8_t *out_kb1 = malloc(rgba_bytes);
    uint8_t *out_kb2 = malloc(rgba_bytes);
    uint8_t *out_xbox = malloc(rgba_bytes);
    uint8_t *out_ps = malloc(rgba_bytes);
    uint8_t *out_pro = malloc(rgba_bytes);
    assert(baseline && out_kb1 && out_kb2 && out_xbox && out_ps && out_pro);

    assert(controller_icons_patch_atlas(&entry, src, src_bytes, baseline, CTRL_JOYCON));
    settings_default_keybinds(g_settings.keybinds);
    assert(controller_icons_patch_atlas(&entry, src, src_bytes, out_kb1, CTRL_KEYBOARD));
    assert(controller_icons_patch_atlas(&entry, src, src_bytes, out_xbox, CTRL_XBOX));
    assert(controller_icons_patch_atlas(&entry, src, src_bytes, out_ps, CTRL_PLAYSTATION));
    assert(controller_icons_patch_atlas(&entry, src, src_bytes, out_pro, CTRL_SWITCH_PRO));

    // Verify outside-rect pixels are 100% preserved (find a pixel outside all rects of this atlas)
    for (uint32_t y = 0; y < meta->height; y += 17) {
        for (uint32_t x = 0; x < meta->width; x += 17) {
            bool inside = false;
            for (uint32_t i = 0; i < CONTROLLER_SPRITE_RECT_COUNT; i++) {
                const ControllerSpriteRect *r = &kControllerSpriteRects[i];
                if (r->atlas_index == entry.atlas_index &&
                    x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h) {
                    inside = true;
                    break;
                }
            }
            if (!inside) {
                size_t off = ((size_t)y * meta->width + x) * 4;
                assert(memcmp(baseline + off, out_xbox + off, 4) == 0);
                assert(memcmp(baseline + off, out_kb1 + off, 4) == 0);
            }
        }
    }

    // Verify inside-rect pixels differ per controller type
    size_t rect_bytes = (size_t)rect_a->w * rect_a->h * 4;
    uint8_t *crop_kb1 = malloc(rect_bytes);
    uint8_t *crop_xbox = malloc(rect_bytes);
    uint8_t *crop_ps = malloc(rect_bytes);
    uint8_t *crop_pro = malloc(rect_bytes);
    for (uint32_t py = 0; py < rect_a->h; py++) {
        size_t row_off = ((size_t)(rect_a->y + py) * meta->width + rect_a->x) * 4;
        memcpy(crop_kb1 + py * rect_a->w * 4, out_kb1 + row_off, rect_a->w * 4);
        memcpy(crop_xbox + py * rect_a->w * 4, out_xbox + row_off, rect_a->w * 4);
        memcpy(crop_ps + py * rect_a->w * 4, out_ps + row_off, rect_a->w * 4);
        memcpy(crop_pro + py * rect_a->w * 4, out_pro + row_off, rect_a->w * 4);
    }
    assert(memcmp(crop_kb1, crop_xbox, rect_bytes) != 0);
    assert(memcmp(crop_xbox, crop_ps, rect_bytes) != 0);
    assert(memcmp(crop_ps, crop_pro, rect_bytes) != 0);

    // Remap KA_A and verify Keyboard keycap pixels change
    g_settings.keybinds[KA_A] = 4; // SDL_SCANCODE_A (differs from default)
    assert(controller_icons_patch_atlas(&entry, src, src_bytes, out_kb2, CTRL_KEYBOARD));
    uint8_t *crop_kb2 = malloc(rect_bytes);
    for (uint32_t py = 0; py < rect_a->h; py++) {
        size_t row_off = ((size_t)(rect_a->y + py) * meta->width + rect_a->x) * 4;
        memcpy(crop_kb2 + py * rect_a->w * 4, out_kb2 + row_off, rect_a->w * 4);
    }
    assert(memcmp(crop_kb1, crop_kb2, rect_bytes) != 0);

    // Verify high contrast on keyboard keycap: dark interior + bright white glyph pixels
    int dark_px = 0, bright_px = 0;
    for (uint32_t py = rect_a->h / 4; py < (rect_a->h * 3) / 4; py++) {
        for (uint32_t px = rect_a->w / 4; px < (rect_a->w * 3) / 4; px++) {
            const uint8_t *p = crop_kb1 + (py * rect_a->w + px) * 4;
            if (p[3] > 200) {
                int lum = (p[0] + p[1] + p[2]) / 3;
                if (lum <= 48) dark_px++;
                else if (lum >= 240) bright_px++;
            }
        }
    }
    assert(dark_px > 100 && bright_px > 20);

    free(crop_kb1);
    free(crop_kb2);
    free(crop_xbox);
    free(crop_ps);
    free(crop_pro);
    free(baseline);
    free(out_kb1);
    free(out_kb2);
    free(out_xbox);
    free(out_ps);
    free(out_pro);
    free(src);
    printf("  [PASS] test_patch_atlas_and_remap\n");
}

int main(void) {
    printf("Running test_controller_icons...\n");
    test_bc3_decode();
    test_match_hit_and_miss();
    test_patch_atlas_and_remap();
    printf("All controller_icons tests passed!\n");
    return 0;
}
