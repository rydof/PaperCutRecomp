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

    // Verify pure-white alpha mask on keyboard keycap: opaque white + punched-out alpha==0 pixels
    int opaque_white_px = 0, punched_px = 0;
    for (uint32_t py = 0; py < rect_a->h; py++) {
        for (uint32_t px = 0; px < rect_a->w; px++) {
            const uint8_t *p = crop_kb1 + (py * rect_a->w + px) * 4;
            if (p[3] > 0) {
                assert(p[0] == 255 && p[1] == 255 && p[2] == 255);
                if (p[3] == 255) opaque_white_px++;
            } else {
                punched_px++;
            }
        }
    }
    assert(opaque_white_px > 100 && punched_px > 20);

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

static const ControllerSpriteRect *find_rect_on_atlas(uint16_t atlas_index, IconRole role) {
    for (uint32_t i = 0; i < CONTROLLER_SPRITE_RECT_COUNT; i++) {
        if (kControllerSpriteRects[i].atlas_index == atlas_index &&
            kControllerSpriteRects[i].role == role) {
            return &kControllerSpriteRects[i];
        }
    }
    return NULL;
}

static uint8_t *alloc_atlas_src(const ControllerAtlasMeta *meta, size_t *out_bytes) {
    size_t src_bytes = (meta->nvn_format == 0x44u)
                           ? (size_t)((meta->width + 3) / 4) * ((meta->height + 3) / 4) * 16
                           : (size_t)meta->width * meta->height * 4;
    uint8_t *src = calloc(1, src_bytes);
    assert(src != NULL);
    for (size_t i = 0; i < src_bytes; i++) src[i] = (uint8_t)((i * 13 + 7) & 0xFF);
    *out_bytes = src_bytes;
    return src;
}

static ControllerAtlasEntry make_atlas_entry(uint16_t atlas_index) {
    const ControllerAtlasMeta *meta = &kControllerAtlases[atlas_index];
    ControllerAtlasEntry entry = {
        .atlas_index = atlas_index,
        .width = meta->width,
        .height = meta->height,
        .nvn_format = meta->nvn_format,
        .level0_fnv1a_64 = meta->level0_fnv1a_64,
    };
    return entry;
}

static uint64_t hash_rect_pixels(const uint8_t *rgba, uint32_t atlas_w, const ControllerSpriteRect *r) {
    uint64_t h = 14695981039346656037ULL;
    for (uint32_t py = 0; py < r->h; py++) {
        const uint8_t *row = rgba + ((size_t)(r->y + py) * atlas_w + r->x) * 4;
        h = controller_icons_fnv1a_64_update(h, row, (size_t)r->w * 4);
    }
    return h;
}

static void test_atlas_rects_no_overlap_and_valid_roles(void) {
    for (uint32_t i = 0; i < CONTROLLER_SPRITE_RECT_COUNT; i++) {
        const ControllerSpriteRect *a = &kControllerSpriteRects[i];
        assert(a->role != ROLE_UNKNOWN);
        assert(a->role != ROLE_BTN_GENERIC);
        for (uint32_t j = i + 1; j < CONTROLLER_SPRITE_RECT_COUNT; j++) {
            const ControllerSpriteRect *b = &kControllerSpriteRects[j];
            if (a->atlas_index != b->atlas_index) continue;
            bool overlap_x = a->x < b->x + b->w && b->x < a->x + a->w;
            bool overlap_y = a->y < b->y + b->h && b->y < a->y + a->h;
            assert(!(overlap_x && overlap_y));
        }
    }
    printf("  [PASS] test_atlas_rects_no_overlap_and_valid_roles\n");
}

static void test_keyboard_buttons_pairwise_distinct(void) {
    const ControllerAtlasMeta *meta = &kControllerAtlases[0];
    ControllerAtlasEntry entry = make_atlas_entry(0);
    size_t src_bytes = 0;
    uint8_t *src = alloc_atlas_src(meta, &src_bytes);
    uint8_t *out = malloc((size_t)meta->width * meta->height * 4);
    assert(out != NULL);

    settings_default_keybinds(g_settings.keybinds);
    assert(controller_icons_patch_atlas(&entry, src, src_bytes, out, CTRL_KEYBOARD));

    static const IconRole roles[] = {
        ROLE_BTN_A, ROLE_BTN_B, ROLE_BTN_X, ROLE_BTN_Y,
        ROLE_BTN_L, ROLE_BTN_R, ROLE_BTN_ZL, ROLE_BTN_ZR,
        ROLE_BTN_PLUS, ROLE_BTN_MINUS
    };
    const size_t n = sizeof(roles) / sizeof(roles[0]);
    uint64_t hashes[sizeof(roles) / sizeof(roles[0])];

    for (size_t i = 0; i < n; i++) {
        const ControllerSpriteRect *r = find_rect_on_atlas(0, roles[i]);
        assert(r != NULL);
        hashes[i] = hash_rect_pixels(out, meta->width, r);
    }
    for (size_t i = 0; i < n; i++) {
        for (size_t j = i + 1; j < n; j++) {
            assert(hashes[i] != hashes[j]);
        }
    }

    free(out);
    free(src);
    printf("  [PASS] test_keyboard_buttons_pairwise_distinct\n");
}

static void test_upright_glyph_orientation(void) {
    const ControllerAtlasMeta *meta = &kControllerAtlases[0];
    ControllerAtlasEntry entry = make_atlas_entry(0);
    size_t src_bytes = 0;
    uint8_t *src = alloc_atlas_src(meta, &src_bytes);
    uint8_t *out = malloc((size_t)meta->width * meta->height * 4);
    assert(out != NULL);

    settings_default_keybinds(g_settings.keybinds);
    g_settings.keybinds[KA_A] = 15; // SDL_SCANCODE_L ('L')
    assert(controller_icons_patch_atlas(&entry, src, src_bytes, out, CTRL_KEYBOARD));

    const ControllerSpriteRect *r = find_rect_on_atlas(0, ROLE_BTN_A);
    assert(r != NULL);

    uint32_t mid_x = r->x + r->w / 2;
    uint32_t mid_y = r->y + r->h / 2;
    int lower_right_punched = 0;
    int upper_right_punched = 0;

    for (uint32_t buf_y = r->y; buf_y < r->y + r->h; buf_y++) {
        for (uint32_t buf_x = mid_x; buf_x < r->x + r->w; buf_x++) {
            const uint8_t *p = out + ((size_t)buf_y * meta->width + buf_x) * 4;
            if (p[3] == 0) {
                if (buf_y < mid_y) lower_right_punched++;
                else upper_right_punched++;
            }
        }
    }
    assert(lower_right_punched > upper_right_punched);

    free(out);
    free(src);
    printf("  [PASS] test_upright_glyph_orientation\n");
}

static void test_pure_white_alpha_mask_invariant(void) {
    const ControllerAtlasMeta *meta = &kControllerAtlases[0];
    ControllerAtlasEntry entry = make_atlas_entry(0);
    size_t src_bytes = 0;
    uint8_t *src = alloc_atlas_src(meta, &src_bytes);
    uint8_t *out = malloc((size_t)meta->width * meta->height * 4);
    assert(out != NULL);

    static const int ctrl_types[] = {
        CTRL_KEYBOARD, CTRL_XBOX, CTRL_PLAYSTATION, CTRL_SWITCH_PRO
    };
    static const IconRole btn_roles[] = {
        ROLE_BTN_A, ROLE_BTN_B, ROLE_BTN_X, ROLE_BTN_Y,
        ROLE_BTN_L, ROLE_BTN_R, ROLE_BTN_ZL, ROLE_BTN_ZR,
        ROLE_BTN_SL, ROLE_BTN_SR, ROLE_BTN_PLUS, ROLE_BTN_MINUS
    };

    settings_default_keybinds(g_settings.keybinds);
    for (size_t c = 0; c < sizeof(ctrl_types) / sizeof(ctrl_types[0]); c++) {
        assert(controller_icons_patch_atlas(&entry, src, src_bytes, out, ctrl_types[c]));
        for (size_t ri = 0; ri < sizeof(btn_roles) / sizeof(btn_roles[0]); ri++) {
            const ControllerSpriteRect *r = find_rect_on_atlas(0, btn_roles[ri]);
            if (!r) continue;
            int opaque_count = 0;
            int punched_count = 0;
            for (uint32_t py = 0; py < r->h; py++) {
                for (uint32_t px = 0; px < r->w; px++) {
                    const uint8_t *p = out + ((size_t)(r->y + py) * meta->width + (r->x + px)) * 4;
                    if (p[3] > 0) {
                        assert(p[0] == 255 && p[1] == 255 && p[2] == 255);
                        if (p[3] == 255) opaque_count++;
                    } else {
                        punched_count++;
                    }
                }
            }
            assert(opaque_count > 0 && punched_count > 0);
        }
    }

    free(out);
    free(src);
    printf("  [PASS] test_pure_white_alpha_mask_invariant\n");
}

static void test_unbound_fallback(void) {
    const ControllerAtlasMeta *meta = &kControllerAtlases[0];
    ControllerAtlasEntry entry = make_atlas_entry(0);
    size_t src_bytes = 0;
    uint8_t *src = alloc_atlas_src(meta, &src_bytes);
    size_t rgba_bytes = (size_t)meta->width * meta->height * 4;
    uint8_t *out_unbound = malloc(rgba_bytes);
    uint8_t *out_explicit = malloc(rgba_bytes);
    uint8_t *out_baseline = malloc(rgba_bytes);
    assert(out_unbound && out_explicit && out_baseline);

    settings_default_keybinds(g_settings.keybinds);
    g_settings.keybinds[KA_SL] = 0;
    g_settings.keybinds[KA_SR] = 0;
    g_settings.keybinds[KA_LSTICK_UP] = 0;
    g_settings.keybinds[KA_LSTICK_DOWN] = 0;
    g_settings.keybinds[KA_LSTICK_LEFT] = 0;
    g_settings.keybinds[KA_LSTICK_RIGHT] = 0;
    assert(controller_icons_patch_atlas(&entry, src, src_bytes, out_unbound, CTRL_KEYBOARD));

    // Explicit KA_SL = KA_L and KA_SR = KA_R should produce identical ROLE_BTN_SL / ROLE_BTN_SR
    g_settings.keybinds[KA_SL] = g_settings.keybinds[KA_L];
    g_settings.keybinds[KA_SR] = g_settings.keybinds[KA_R];
    assert(controller_icons_patch_atlas(&entry, src, src_bytes, out_explicit, CTRL_KEYBOARD));

    const ControllerSpriteRect *r_sl = find_rect_on_atlas(0, ROLE_BTN_SL);
    const ControllerSpriteRect *r_sr = find_rect_on_atlas(0, ROLE_BTN_SR);
    assert(r_sl != NULL && r_sr != NULL);
    assert(hash_rect_pixels(out_unbound, meta->width, r_sl) ==
           hash_rect_pixels(out_explicit, meta->width, r_sl));
    assert(hash_rect_pixels(out_unbound, meta->width, r_sr) ==
           hash_rect_pixels(out_explicit, meta->width, r_sr));

    // ROLE_STICK_L must not render "K0" (unaffected by KA_LSTICK_* == 0)
    const ControllerSpriteRect *r_stick_l = find_rect_on_atlas(0, ROLE_STICK_L);
    if (r_stick_l) {
        assert(hash_rect_pixels(out_unbound, meta->width, r_stick_l) ==
               hash_rect_pixels(out_explicit, meta->width, r_stick_l));
    }

    free(out_unbound);
    free(out_explicit);
    free(out_baseline);
    free(src);
    printf("  [PASS] test_unbound_fallback\n");
}

static void test_live_keybind_remap_isolation(void) {
    const ControllerAtlasMeta *meta = &kControllerAtlases[0];
    ControllerAtlasEntry entry = make_atlas_entry(0);
    size_t src_bytes = 0;
    uint8_t *src = alloc_atlas_src(meta, &src_bytes);
    size_t rgba_bytes = (size_t)meta->width * meta->height * 4;
    uint8_t *out_before = malloc(rgba_bytes);
    uint8_t *out_after = malloc(rgba_bytes);
    assert(out_before && out_after);

    settings_default_keybinds(g_settings.keybinds);
    assert(controller_icons_patch_atlas(&entry, src, src_bytes, out_before, CTRL_KEYBOARD));

    g_settings.keybinds[KA_A] = 4;  // 'A'
    g_settings.keybinds[KA_B] = 5;  // 'B'
    g_settings.keybinds[KA_X] = 27; // 'X'
    assert(controller_icons_patch_atlas(&entry, src, src_bytes, out_after, CTRL_KEYBOARD));

    for (uint32_t i = 0; i < CONTROLLER_SPRITE_RECT_COUNT; i++) {
        const ControllerSpriteRect *r = &kControllerSpriteRects[i];
        if (r->atlas_index != 0) continue;
        uint64_t h_before = hash_rect_pixels(out_before, meta->width, r);
        uint64_t h_after = hash_rect_pixels(out_after, meta->width, r);
        if (r->role == ROLE_BTN_A || r->role == ROLE_BTN_B || r->role == ROLE_BTN_X) {
            assert(h_before != h_after);
        } else {
            assert(h_before == h_after);
        }
    }

    free(out_before);
    free(out_after);
    free(src);
    printf("  [PASS] test_live_keybind_remap_isolation\n");
}

static void test_wide_rect_preserves_margins(void) {
    // Atlas 5, rect 67: 406x128 ROLE_STICK_L (AR 3.17). Only the centered 128x128
    // should be redrawn; margins outside that square must be preserved.
    const ControllerSpriteRect *r = &kControllerSpriteRects[67];
    assert(r->atlas_index == 5 && r->role == ROLE_STICK_L);
    assert(r->w == 406 && r->h == 128);
    const ControllerAtlasMeta *meta = &kControllerAtlases[r->atlas_index];
    ControllerAtlasEntry entry = make_atlas_entry(r->atlas_index);
    size_t src_bytes = 0;
    uint8_t *src = alloc_atlas_src(meta, &src_bytes);
    size_t rgba_bytes = (size_t)meta->width * meta->height * 4;
    uint8_t *baseline = malloc(rgba_bytes);
    uint8_t *out = malloc(rgba_bytes);
    assert(baseline && out);

    settings_default_keybinds(g_settings.keybinds);
    assert(controller_icons_patch_atlas(&entry, src, src_bytes, baseline, CTRL_JOYCON));
    assert(controller_icons_patch_atlas(&entry, src, src_bytes, out, CTRL_KEYBOARD));

    uint32_t min_dim = r->h; // 128
    uint32_t draw_x = r->x + (r->w - min_dim) / 2;
    uint32_t draw_y = r->y;
    for (uint32_t py = 0; py < r->h; py++) {
        for (uint32_t px = 0; px < r->w; px++) {
            uint32_t ax = r->x + px;
            uint32_t ay = r->y + py;
            bool in_draw = ax >= draw_x && ax < draw_x + min_dim && ay >= draw_y && ay < draw_y + min_dim;
            size_t off = ((size_t)ay * meta->width + ax) * 4;
            if (!in_draw) {
                assert(memcmp(baseline + off, out + off, 4) == 0);
            }
        }
    }
    // Ensure the centered icon was actually drawn.
    bool any_diff = false;
    for (uint32_t py = 0; py < min_dim && !any_diff; py++) {
        for (uint32_t px = 0; px < min_dim; px++) {
            size_t off = ((size_t)(draw_y + py) * meta->width + (draw_x + px)) * 4;
            if (memcmp(baseline + off, out + off, 4) != 0) { any_diff = true; break; }
        }
    }
    assert(any_diff);

    free(baseline);
    free(out);
    free(src);
    printf("  [PASS] test_wide_rect_preserves_margins\n");
}

int main(void) {
    printf("Running test_controller_icons...\n");
    test_bc3_decode();
    test_match_hit_and_miss();
    test_patch_atlas_and_remap();
    test_atlas_rects_no_overlap_and_valid_roles();
    test_keyboard_buttons_pairwise_distinct();
    test_upright_glyph_orientation();
    test_pure_white_alpha_mask_invariant();
    test_unbound_fallback();
    test_live_keybind_remap_isolation();
    test_wide_rect_preserves_margins();
    printf("All controller_icons tests passed!\n");
    return 0;
}
