#include "tests/harness/pc_test.h"
#include "runtime/nvn/astc.h"
#include "runtime/nvn/tegra.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static void store_u64_le(uint8_t *dst, uint64_t v) {
    for (int i = 0; i < 8; i++) dst[i] = (uint8_t)(v >> (i * 8));
}

static uint64_t bitrev64_test(uint64_t v) {
    v = ((v >> 1) & 0x5555555555555555ull) | ((v & 0x5555555555555555ull) << 1);
    v = ((v >> 2) & 0x3333333333333333ull) | ((v & 0x3333333333333333ull) << 2);
    v = ((v >> 4) & 0x0F0F0F0F0F0F0F0Full) | ((v & 0x0F0F0F0F0F0F0F0Full) << 4);
    v = ((v >> 8) & 0x00FF00FF00FF00FFull) | ((v & 0x00FF00FF00FF00FFull) << 8);
    v = ((v >> 16) & 0x0000FFFF0000FFFFull) | ((v & 0x0000FFFF0000FFFFull) << 16);
    return (v >> 32) | (v << 32);
}

static void wbits_set(uint64_t *w_lo, uint64_t *w_hi, int pos, int n, uint32_t val) {
    for (int i = 0; i < n; i++) {
        int b = pos + i;
        uint64_t bit = (uint64_t)((val >> i) & 1u);
        if (b < 64) *w_lo |= bit << b;
        else *w_hi |= bit << (b - 64);
    }
}

static void make_void_extent_block(uint8_t blk[16], bool hdr, uint32_t reserved2,
                                   uint32_t s0, uint32_t s1, uint32_t t0, uint32_t t1,
                                   uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    uint64_t lo = 0x1FCull;
    if (hdr) lo |= (1ull << 9);
    lo |= (uint64_t)(reserved2 & 3u) << 10;
    lo |= (uint64_t)(s0 & 0x1FFFu) << 12;
    lo |= (uint64_t)(s1 & 0x1FFFu) << 25;
    lo |= (uint64_t)(t0 & 0x1FFFu) << 38;
    lo |= (uint64_t)(t1 & 0x1FFFu) << 51;
    store_u64_le(blk, lo);
    // UNORM16 RGBA little-endian: top byte is at odd offsets 9, 11, 13, 15.
    blk[8] = 0x12;  blk[9] = r;
    blk[10] = 0x34; blk[11] = g;
    blk[12] = 0x56; blk[13] = b;
    blk[14] = 0x78; blk[15] = a;
}

static uint8_t astc_interp_expected(uint8_t e0, uint8_t e1, int w, bool srgb) {
    int c0 = srgb ? ((int)e0 << 8) | 0x80 : (int)e0 * 257;
    int c1 = srgb ? ((int)e1 << 8) | 0x80 : (int)e1 * 257;
    int v16 = (c0 * (64 - w) + c1 * w + 32) >> 6;
    return (uint8_t)(v16 >> 8);
}

// ---- ASTC tests ----

PC_TEST(gfx_audio, astc_void_extent_footprints) {
    static const uint32_t footprints[][2] = {
        {4, 4}, {5, 4}, {5, 5}, {6, 6}, {8, 8}, {10, 8}, {12, 12}
    };
    uint8_t blk_all_ones[16];
    make_void_extent_block(blk_all_ones, false, 3,
                           0x1FFF, 0x1FFF, 0x1FFF, 0x1FFF, 0x12, 0xAB, 0xCD, 0xEF);
    uint8_t blk_bounded[16];
    make_void_extent_block(blk_bounded, false, 3,
                           10, 200, 30, 400, 0x77, 0x88, 0x99, 0xAA);

    uint8_t out[12 * 12 * 4];
    for (size_t f = 0; f < sizeof(footprints) / sizeof(footprints[0]); f++) {
        uint32_t bw = footprints[f][0], bh = footprints[f][1];
        for (int srgb = 0; srgb <= 1; srgb++) {
            memset(out, 0, sizeof(out));
            PC_ASSERT(astc_decode_block(blk_all_ones, bw, bh, srgb != 0, out),
                      "all-ones void-extent must decode");
            for (uint32_t i = 0; i < bw * bh; i++) {
                PC_EQ_INT(out[4 * i + 0], 0x12, "void-extent R");
                PC_EQ_INT(out[4 * i + 1], 0xAB, "void-extent G");
                PC_EQ_INT(out[4 * i + 2], 0xCD, "void-extent B");
                PC_EQ_INT(out[4 * i + 3], 0xEF, "void-extent A");
            }
            memset(out, 0, sizeof(out));
            PC_ASSERT(astc_decode_block(blk_bounded, bw, bh, srgb != 0, out),
                      "bounded void-extent must decode");
            for (uint32_t i = 0; i < bw * bh; i++) {
                PC_EQ_INT(out[4 * i + 0], 0x77, "bounded R");
                PC_EQ_INT(out[4 * i + 1], 0x88, "bounded G");
                PC_EQ_INT(out[4 * i + 2], 0x99, "bounded B");
                PC_EQ_INT(out[4 * i + 3], 0xAA, "bounded A");
            }
        }
    }
}

PC_TEST(gfx_audio, astc_linear_vs_srgb_rounding) {
    // Construct a 4x4 block with QUANT_3 (trits, unq = {0, 32, 64}) and CEM 0 (L direct: e0=0, e1=1).
    // With w = 32:
    //   linear: e0=0, e1=257 -> ((0*32 + 257*32 + 32) >> 6) >> 8 = 129 >> 8 = 0
    //   sRGB:   e0=128, e1=384 -> ((128*32 + 384*32 + 32) >> 6) >> 8 = 256 >> 8 = 1
    // mode: m&3=1 (r|=2), (m>>2)&3=0 (wx=b+4=4, wy=a+2), bit4=1 (r=3 -> quant=1=QUANT_3), a=2 (wy=4)
    uint64_t lo = 0x0051ull;  // mode 0x51: 4x4 QUANT_3 (26 weight bits)
    // pcount=1 (bits 11..12 = 0), cem=0 (bits 13..16 = 0)
    // Endpoints at bits 17..32 (QUANT_256): cv[0] = 0, cv[1] = 1
    lo |= (0ull << 17) | (1ull << 25);

    // Weights in reverse stream: 16 trits (4 groups of 5: 3 full 8-bit T=0xB5 for all 1s, plus 1 trit = 1 -> T=1)
    uint64_t rev_lo = 0, rev_hi = 0;
    // Group 0 (weights 0..4): 8-bit T = 0xB5 -> t[0..4] = 1 -> w = 32
    wbits_set(&rev_lo, &rev_hi, 0, 8, 0xB5);
    // Group 1 (weights 5..9): T = 0xB5
    wbits_set(&rev_lo, &rev_hi, 8, 8, 0xB5);
    // Group 2 (weights 10..14): T = 0xB5
    wbits_set(&rev_lo, &rev_hi, 16, 8, 0xB5);
    // Group 3 (weight 15): 2 bits of T -> 1 (t[0] = 1)
    wbits_set(&rev_lo, &rev_hi, 24, 2, 1);

    uint64_t blk_hi = bitrev64_test(rev_lo);
    uint64_t blk_lo = lo | bitrev64_test(rev_hi);
    uint8_t blk[16];
    store_u64_le(blk, blk_lo);
    store_u64_le(blk + 8, blk_hi);

    uint8_t out_lin[4 * 4 * 4], out_srgb[4 * 4 * 4];
    PC_ASSERT(astc_decode_block(blk, 4, 4, false, out_lin), "linear QUANT_3 block decode");
    PC_ASSERT(astc_decode_block(blk, 4, 4, true, out_srgb), "sRGB QUANT_3 block decode");

    for (int i = 0; i < 16; i++) {
        PC_EQ_INT(out_lin[4 * i + 0], 0, "linear (0*32 + 257*32 + 32)>>14 == 0");
        PC_EQ_INT(out_lin[4 * i + 3], 255, "L direct alpha == 255");
        PC_EQ_INT(out_srgb[4 * i + 0], 1, "sRGB (128*32 + 384*32 + 32)>>14 == 1");
        PC_EQ_INT(out_srgb[4 * i + 3], 255, "L direct sRGB alpha == 255");
    }

    // Second rounding check: 4x4 QUANT_4 (unq = {0, 21, 43, 64}) with CEM 12 (RGBA direct, 8 bytes)
    // mode 0x0042: m&3=2 (r=4 -> quant=2=QUANT_4), a=2 -> 4x4, 32 weight bits.
    static const uint8_t wq4[4] = {0, 21, 43, 64};
    uint64_t lo2 = 0x0042ull | (12ull << 13);  // pcount=1, CEM=12
    const uint8_t cv[8] = {10, 200, 50, 120, 100, 20, 200, 40};  // e0={10,50,100,200}, e1={200,120,20,40} (sum 160 <= 340)
    uint64_t hi2 = 0;
    for (int i = 0; i < 8; i++) wbits_set(&lo2, &hi2, 17 + i * 8, 8, cv[i]);
    uint64_t rev2_lo = 0;
    for (int i = 0; i < 16; i++) rev2_lo |= (uint64_t)(i & 3) << (2 * i);
    hi2 |= bitrev64_test(rev2_lo);
    uint8_t blk2[16];
    store_u64_le(blk2, lo2);
    store_u64_le(blk2 + 8, hi2);

    for (int srgb = 0; srgb <= 1; srgb++) {
        uint8_t rgba[4 * 4 * 4];
        PC_ASSERT(astc_decode_block(blk2, 4, 4, srgb != 0, rgba), "QUANT_4 CEM 12 decode");
        for (int i = 0; i < 16; i++) {
            int w = wq4[i & 3];
            uint8_t exp_r = astc_interp_expected(10, 200, w, srgb != 0);
            uint8_t exp_g = astc_interp_expected(50, 120, w, srgb != 0);
            uint8_t exp_b = astc_interp_expected(100, 20, w, srgb != 0);
            uint8_t exp_a = astc_interp_expected(200, 40, w, srgb != 0);
            PC_EQ_INT(rgba[4 * i + 0], exp_r, "QUANT_4 R rounding");
            PC_EQ_INT(rgba[4 * i + 1], exp_g, "QUANT_4 G rounding");
            PC_EQ_INT(rgba[4 * i + 2], exp_b, "QUANT_4 B rounding");
            PC_EQ_INT(rgba[4 * i + 3], exp_a, "QUANT_4 A rounding");
        }
    }
}

PC_TEST(gfx_audio, astc_decode_ldr_non_aligned) {
    // 7x5 image on 4x4 blocks -> 2x2 = 4 blocks
    uint8_t blocks[4 * 16];
    const uint8_t colors[4][4] = {
        {10, 20, 30, 255},
        {40, 50, 60, 200},
        {70, 80, 90, 150},
        {100, 110, 120, 100},
    };
    for (int i = 0; i < 4; i++) {
        make_void_extent_block(blocks + i * 16, false, 3,
                               0x1FFF, 0x1FFF, 0x1FFF, 0x1FFF,
                               colors[i][0], colors[i][1], colors[i][2], colors[i][3]);
    }
    uint8_t out[7 * 5 * 4 + 32];
    memset(out, 0x5A, sizeof(out));
    astc_decode_ldr(blocks, 7, 5, 4, 4, false, out);
    for (uint32_t y = 0; y < 5; y++) {
        for (uint32_t x = 0; x < 7; x++) {
            int bi = (y >= 4 ? 2 : 0) + (x >= 4 ? 1 : 0);
            PC_EQ_MEM(out + (y * 7 + x) * 4, colors[bi], 4, "7x5 clipped quadrant texel");
        }
    }
    for (size_t i = 7 * 5 * 4; i < sizeof(out); i++) {
        PC_EQ_INT(out[i], 0x5A, "no write past end of 7x5 output");
    }

    // Also 11x7 image on 5x5 blocks -> 3x2 = 6 blocks
    uint8_t blocks5[6 * 16];
    for (int i = 0; i < 6; i++) {
        make_void_extent_block(blocks5 + i * 16, false, 3,
                               0x1FFF, 0x1FFF, 0x1FFF, 0x1FFF,
                               (uint8_t)(i * 30), (uint8_t)(i * 20), (uint8_t)(i * 10), 255);
    }
    uint8_t out5[11 * 7 * 4];
    astc_decode_ldr(blocks5, 11, 7, 5, 5, false, out5);
    for (uint32_t y = 0; y < 7; y++) {
        for (uint32_t x = 0; x < 11; x++) {
            uint32_t bi = (y / 5) * 3 + (x / 5);
            const uint8_t *p = out5 + (y * 11 + x) * 4;
            PC_EQ_INT(p[0], bi * 30, "11x7 5x5 R");
            PC_EQ_INT(p[1], bi * 20, "11x7 5x5 G");
            PC_EQ_INT(p[2], bi * 10, "11x7 5x5 B");
            PC_EQ_INT(p[3], 255, "11x7 5x5 A");
        }
    }
}

PC_TEST(gfx_audio, astc_error_and_hdr_blocks) {
    static const uint8_t magenta[4] = {0xFF, 0x00, 0xFF, 0xFF};
    uint8_t out[6 * 6 * 4];
    uint8_t blk[16];

    // 1. HDR void-extent (bit 9 set)
    make_void_extent_block(blk, true, 3, 0x1FFF, 0x1FFF, 0x1FFF, 0x1FFF, 0x11, 0x22, 0x33, 0x44);
    PC_ASSERT(!astc_decode_block(blk, 4, 4, false, out), "HDR void-extent returns false");
    for (int i = 0; i < 16; i++) PC_EQ_MEM(out + 4 * i, magenta, 4, "HDR void-extent magenta");

    // 2. Void-extent with invalid reserved bits (!= 3)
    make_void_extent_block(blk, false, 2, 0x1FFF, 0x1FFF, 0x1FFF, 0x1FFF, 0x11, 0x22, 0x33, 0x44);
    PC_ASSERT(!astc_decode_block(blk, 4, 4, false, out), "bad reserved bits returns false");
    for (int i = 0; i < 16; i++) PC_EQ_MEM(out + 4 * i, magenta, 4, "bad reserved magenta");

    // 3. Void-extent with inverted extent (s0 >= s1)
    make_void_extent_block(blk, false, 3, 500, 100, 10, 200, 0x11, 0x22, 0x33, 0x44);
    PC_ASSERT(!astc_decode_block(blk, 4, 4, false, out), "inverted extent returns false");
    for (int i = 0; i < 16; i++) PC_EQ_MEM(out + 4 * i, magenta, 4, "inverted extent magenta");

    // 4. Illegal block mode (low 4 bits zero)
    memset(blk, 0, sizeof(blk));
    PC_ASSERT(!astc_decode_block(blk, 4, 4, false, out), "all-zero block returns false");
    for (int i = 0; i < 16; i++) PC_EQ_MEM(out + 4 * i, magenta, 4, "illegal mode magenta");

    // 5. Weight grid exceeds block footprint (wx=6, wy=4 decoded as 4x4)
    // mode: m&3=2, m>>2&3=0 -> wx = b+4; set b=2 (bits 7..8 = 2 -> wx=6), a=2 -> wy=4
    store_u64_le(blk, 0x0142ull);
    store_u64_le(blk + 8, 0);
    PC_ASSERT(!astc_decode_block(blk, 4, 4, false, out), "wx > bw returns false");
    for (int i = 0; i < 16; i++) PC_EQ_MEM(out + 4 * i, magenta, 4, "wx > bw magenta");

    // 6. Dual-plane + 4 partitions (illegal combination)
    // mode 0x0441 (4x4, dual=1, quant=0), pcount=4 (bits 11..12 = 3 -> 3 << 11)
    store_u64_le(blk, 0x0441ull | (3ull << 11));
    store_u64_le(blk + 8, 0);
    PC_ASSERT(!astc_decode_block(blk, 4, 4, false, out), "dual-plane + 4 partitions returns false");
    for (int i = 0; i < 16; i++) PC_EQ_MEM(out + 4 * i, magenta, 4, "dual+4p magenta");

    // 7. Invalid footprint dimensions
    PC_ASSERT(!astc_decode_block(blk, 3, 4, false, out), "bw=3 invalid");
    PC_ASSERT(!astc_decode_block(blk, 4, 13, false, out), "bh=13 invalid");

    // 8. HDR endpoint mode (cem=2) inside valid 1-partition 4x4 block -> decodes endpoints to magenta
    store_u64_le(blk, 0x0042ull | (2ull << 13));
    store_u64_le(blk + 8, 0);
    PC_ASSERT(astc_decode_block(blk, 4, 4, false, out), "HDR endpoint mode decodes partition");
    for (int i = 0; i < 16; i++) PC_EQ_MEM(out + 4 * i, magenta, 4, "HDR endpoint magenta");
}

PC_TEST(gfx_audio, astc_dual_plane_and_multi_partition) {
    // Dual-plane 4x4 block: mode 0x0441 -> wx=4, wy=4, d=1, quant=0 (QUANT_2: weights {0, 64}, 32 wbits)
    // pcount=1, cem=12 (RGBA direct: 8 bytes -> ccount=8).
    // cbits = 111 - 32 - 0 - 2 = 77 -> QUANT_256 fits (64 <= 77)!
    // ccs at below - 2 = (128 - 32) - 2 = 94 (2 bits): set ccs = 3 (alpha uses plane 1, RGB uses plane 0).
    uint64_t lo = 0x0441ull | (12ull << 13);
    uint64_t hi = 0;
    const uint8_t ep[8] = {10, 200, 20, 210, 30, 220, 40, 240};  // e0={10,20,30,40}, e1={200,210,220,240}
    for (int i = 0; i < 8; i++) wbits_set(&lo, &hi, 17 + i * 8, 8, ep[i]);
    // ccs = 3 at bit 94
    wbits_set(&lo, &hi, 94, 2, 3);
    // 32 weight bits in reverse: texel i has plane0 = (i & 1), plane1 = ((i >> 1) & 1)
    uint64_t rev_lo = 0;
    for (int i = 0; i < 16; i++) {
        uint64_t p0 = (uint64_t)(i & 1);
        uint64_t p1 = (uint64_t)((i >> 1) & 1);
        rev_lo |= (p0 << (2 * i)) | (p1 << (2 * i + 1));
    }
    hi |= bitrev64_test(rev_lo);
    uint8_t blk_dp[16];
    store_u64_le(blk_dp, lo);
    store_u64_le(blk_dp + 8, hi);

    uint8_t out_dp[4 * 4 * 4];
    PC_ASSERT(astc_decode_block(blk_dp, 4, 4, false, out_dp), "dual-plane block must decode");
    for (int i = 0; i < 16; i++) {
        int p0 = i & 1;
        int p1 = (i >> 1) & 1;
        PC_EQ_INT(out_dp[4 * i + 0], p0 ? 200 : 10, "dual-plane R follows plane 0");
        PC_EQ_INT(out_dp[4 * i + 1], p0 ? 210 : 20, "dual-plane G follows plane 0");
        PC_EQ_INT(out_dp[4 * i + 2], p0 ? 220 : 30, "dual-plane B follows plane 0");
        PC_EQ_INT(out_dp[4 * i + 3], p1 ? 240 : 40, "dual-plane A follows plane 1 (ccs=3)");
    }

    // Multi-partition 4x4 block: pcount=2, seed=42, shared CEM=0 (L direct, enc = 0 in bits 23..28),
    // mode=0x0042 (4x4, QUANT_4, 32 wbits), weights all 0 -> picks e0 of each partition!
    uint64_t lo_mp = 0x0042ull | (1ull << 11) | (42ull << 13);  // enc=0 -> base=0 -> cem[0]=cem[1]=0
    uint64_t hi_mp = 0;
    // Endpoints at bit 29 (QUANT_256: 4 bytes fit in cbits = 99 - 32 = 67):
    // part 0: (25, 25), part 1: (215, 215)
    wbits_set(&lo_mp, &hi_mp, 29, 8, 25);
    wbits_set(&lo_mp, &hi_mp, 37, 8, 25);
    wbits_set(&lo_mp, &hi_mp, 45, 8, 215);
    wbits_set(&lo_mp, &hi_mp, 53, 8, 215);
    uint8_t blk_mp[16];
    store_u64_le(blk_mp, lo_mp);
    store_u64_le(blk_mp + 8, hi_mp);

    uint8_t out_mp[4 * 4 * 4];
    PC_ASSERT(astc_decode_block(blk_mp, 4, 4, false, out_mp), "2-partition block must decode");
    int count_p0 = 0, count_p1 = 0;
    for (int i = 0; i < 16; i++) {
        uint8_t v = out_mp[4 * i + 0];
        PC_EQ_INT(out_mp[4 * i + 1], v, "partition L G==R");
        PC_EQ_INT(out_mp[4 * i + 2], v, "partition L B==R");
        PC_EQ_INT(out_mp[4 * i + 3], 255, "partition L A==255");
        if (v == 25) count_p0++;
        else if (v == 215) count_p1++;
        else PC_ASSERT(false, "unexpected texel value in 2-partition block");
    }
    PC_ASSERT(count_p0 > 0 && count_p1 > 0, "both partitions must appear in 4x4 block");
}

// ---- Tegra tests ----

PC_TEST(gfx_audio, tegra_block_height_and_layout_init) {
    PC_EQ_U64(tegra_default_block_height_log2(1), 0, "hb=1 -> bh_log2=0");
    PC_EQ_U64(tegra_default_block_height_log2(8), 0, "hb=8 -> bh_log2=0");
    PC_EQ_U64(tegra_default_block_height_log2(9), 1, "hb=9 -> bh_log2=1");
    PC_EQ_U64(tegra_default_block_height_log2(16), 1, "hb=16 -> bh_log2=1");
    PC_EQ_U64(tegra_default_block_height_log2(17), 2, "hb=17 -> bh_log2=2");
    PC_EQ_U64(tegra_default_block_height_log2(32), 2, "hb=32 -> bh_log2=2");
    PC_EQ_U64(tegra_default_block_height_log2(33), 3, "hb=33 -> bh_log2=3");
    PC_EQ_U64(tegra_default_block_height_log2(64), 3, "hb=64 -> bh_log2=3");
    PC_EQ_U64(tegra_default_block_height_log2(65), 4, "hb=65 -> bh_log2=4");
    PC_EQ_U64(tegra_default_block_height_log2(1024), 4, "hb=1024 -> bh_log2=4 cap");

    const FormatInfo *rgba8 = nvn_format_info(0x25);
    TexLayout t2d = {.width = 256, .height = 128, .depth = 1, .layers = 1, .levels = 1, .fmt = rgba8};
    tegra_layout_init(&t2d);
    PC_EQ_U64(t2d.block_height_log2, 4, "2D h=128 -> bh=4");
    PC_EQ_U64(t2d.block_depth_log2, 0, "2D -> bd=0");

    // 3D 16-GOB budget: depth claims GOBs first, height gives way
    const FormatInfo *rgba16f = nvn_format_info(0x2D);
    TexLayout t3d_16 = {.width = 256, .height = 32, .depth = 16, .layers = 1, .levels = 1, .fmt = rgba16f};
    tegra_layout_init(&t3d_16);
    PC_EQ_U64(t3d_16.block_depth_log2, 4, "3D depth=16 -> bd=4");
    PC_EQ_U64(t3d_16.block_height_log2, 0, "3D 16-GOB budget -> bh=0");

    TexLayout t3d_4 = {.width = 128, .height = 128, .depth = 4, .layers = 1, .levels = 1, .fmt = rgba8};
    tegra_layout_init(&t3d_4);
    PC_EQ_U64(t3d_4.block_depth_log2, 2, "3D depth=4 -> bd=2");
    PC_EQ_U64(t3d_4.block_height_log2, 2, "3D 16-GOB budget -> bh=4-2=2");
}

PC_TEST(gfx_audio, tegra_mip_levels_and_sizes) {
    const FormatInfo *rgba8 = nvn_format_info(0x25);
    TexLayout t = {.width = 256, .height = 128, .depth = 1, .layers = 1, .levels = 9, .fmt = rgba8};
    tegra_layout_init(&t);

    uint64_t prev_off = 0;
    for (uint32_t lv = 0; lv < t.levels; lv++) {
        LevelLayout l = tegra_level(&t, lv);
        uint32_t ew = 256u >> lv; if (!ew) ew = 1;
        uint32_t eh = 128u >> lv; if (!eh) eh = 1;
        PC_EQ_U64(l.w, ew, "mip width");
        PC_EQ_U64(l.h, eh, "mip height");
        PC_EQ_U64(l.d, 1, "mip depth");
        PC_ASSERT(l.offset >= prev_off, "mip offset monotonic");
        // Block height must shrink so 8 << bh doesn't overshoot excessively
        if (lv > 0) {
            LevelLayout prev = tegra_level(&t, lv - 1);
            PC_ASSERT(l.block_height_log2 <= prev.block_height_log2, "block height shrinks monotonically");
        }
        prev_off = l.offset;
    }
    LevelLayout last = tegra_level(&t, 8);
    PC_EQ_U64(last.w, 1, "final mip 1x1 w");
    PC_EQ_U64(last.h, 1, "final mip 1x1 h");
    PC_EQ_U64(last.block_height_log2, 0, "final mip bh_log2 == 0");

    uint64_t single_layer = tegra_layer_size(&t);
    PC_ASSERT(single_layer > last.offset, "layer size includes last mip");
    PC_EQ_U64(tegra_total_size(&t), single_layer, "single layer total == layer size");

    TexLayout zero_layers = t;
    zero_layers.layers = 0;
    PC_EQ_U64(tegra_total_size(&zero_layers), single_layer, "layers==0 defaults to 1 layer");

    // Array alignment: layers > 1 aligns layer size to 512 << block_height_log2
    TexLayout arr = t;
    arr.layers = 6;
    uint64_t aligned_layer = tegra_layer_size(&arr);
    uint64_t align_unit = 512ull << arr.block_height_log2;
    PC_EQ_U64(aligned_layer % align_unit, 0, "multi-layer aligned to level-0 block size");
    PC_ASSERT(aligned_layer >= single_layer, "aligned layer >= unaligned layer");
    PC_EQ_U64(tegra_total_size(&arr), aligned_layer * 6, "total size = 6 * aligned layer");

    // 3D mip shrinking block depth
    TexLayout t3 = {.width = 32, .height = 32, .depth = 16, .layers = 1, .levels = 6, .fmt = rgba8};
    tegra_layout_init(&t3);
    LevelLayout l3_0 = tegra_level(&t3, 0);
    LevelLayout l3_4 = tegra_level(&t3, 4);
    PC_EQ_U64(l3_0.block_depth_log2, 4, "3D level 0 bd=4");
    PC_EQ_U64(l3_4.d, 1, "3D level 4 d=1");
    PC_EQ_U64(l3_4.block_depth_log2, 0, "3D level 4 bd shrinks to 0");
}

PC_TEST(gfx_audio, tegra_swizzle_deswizzle_roundtrip) {
    static const struct {
        uint32_t wb, hb, d, bpb;
    } cases[] = {
        {17, 1, 1, 4},     // 1D non-64B
        {1, 9, 1, 4},      // narrow 4B/row, odd height
        {3, 7, 1, 4},      // narrow 12B/row, odd height
        {7, 17, 1, 4},     // narrow 28B/row, odd height
        {15, 33, 1, 4},    // 60B/row, odd height
        {37, 19, 1, 1},    // 1 bpb
        {37, 19, 1, 2},    // 2 bpb
        {37, 19, 1, 4},    // 4 bpb
        {37, 19, 1, 8},    // 8 bpb
        {37, 19, 1, 16},   // 16 bpb (ASTC/BC3/RGBA32F)
        {11, 13, 5, 4},    // 3D odd dims
        {20, 9, 7, 16},    // 3D 16 bpb
    };
    const FormatInfo custom_fmt_base = {1, 1, 1, FMT_COLOR, NULL};
    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        uint32_t wb = cases[c].wb, hb = cases[c].hb, d = cases[c].d, bpb = cases[c].bpb;
        FormatInfo fmt = custom_fmt_base;
        fmt.bpb = (uint8_t)bpb;
        TexLayout t = {.width = wb, .height = hb, .depth = d, .layers = 1, .levels = 1, .fmt = &fmt};
        tegra_layout_init(&t);
        LevelLayout lv = tegra_level(&t, 0);
        uint64_t swz_size = tegra_layer_size(&t);
        size_t lin_size = (size_t)wb * hb * d * bpb;

        uint8_t *orig = malloc(lin_size);
        uint8_t *swz = malloc((size_t)swz_size + 64);
        uint8_t *back = malloc(lin_size + 64);
        PC_ASSERT(orig && swz && back, "malloc roundtrip buffers");

        for (size_t i = 0; i < lin_size; i++) {
            orig[i] = (uint8_t)((i * 131u + c * 17u + (i >> 8)) & 0xFFu);
        }
        memset(swz, 0xCC, (size_t)swz_size + 64);
        memset(back, 0xA5, lin_size + 64);

        tegra_swizzle(orig, swz, wb, hb, d, bpb, lv.block_height_log2, lv.block_depth_log2);
        for (size_t i = (size_t)swz_size; i < (size_t)swz_size + 64; i++) {
            PC_EQ_INT(swz[i], 0xCC, "tegra_swizzle must not overrun swizzled buffer");
        }
        tegra_deswizzle(swz, back, wb, hb, d, bpb, lv.block_height_log2, lv.block_depth_log2);
        PC_EQ_MEM(back, orig, lin_size, "swizzle -> deswizzle bit-exact roundtrip");
        for (size_t i = lin_size; i < lin_size + 64; i++) {
            PC_EQ_INT(back[i], 0xA5, "tegra_deswizzle must not overrun linear buffer");
        }

        free(orig);
        free(swz);
        free(back);
    }
}

PC_TEST_FORK(gfx_audio, tegra_level_shift_ge_32_ub) {
    const FormatInfo *rgba8 = nvn_format_info(0x25);
    TexLayout t = {.width = 256, .height = 128, .depth = 1, .layers = 1, .levels = 1, .fmt = rgba8};
    tegra_layout_init(&t);
    volatile uint32_t lvl = 32;
    LevelLayout lv = tegra_level(&t, lvl);
    PC_EQ_U64(lv.w, 1, "level >= 32 should clamp mip width to 1");
    PC_EQ_U64(lv.h, 1, "level >= 32 should clamp mip height to 1");
}

// ---- Formats tests ----

PC_TEST(gfx_audio, formats_table_coverage) {
    // R8
    for (uint32_t f = 0x01; f <= 0x04; f++) {
        const FormatInfo *fi = nvn_format_info(f);
        PC_EQ_INT(fi->bpb, 1, "R8 bpb");
        PC_EQ_INT(fi->bw, 1, "R8 bw");
        PC_EQ_INT(fi->bh, 1, "R8 bh");
        PC_EQ_INT(fi->kind, FMT_COLOR, "R8 kind");
    }
    // RGBA8 & RGBA8_SRGB
    for (uint32_t f = 0x25; f <= 0x28; f++) {
        const FormatInfo *fi = nvn_format_info(f);
        PC_EQ_INT(fi->bpb, 4, "RGBA8 bpb");
        PC_EQ_INT(fi->kind, FMT_COLOR, "RGBA8 kind");
    }
    PC_EQ_INT(nvn_format_info(0x38)->bpb, 4, "RGBA8_SRGB bpb");
    PC_EQ_INT(nvn_format_info(0x38)->kind, FMT_COLOR, "RGBA8_SRGB kind");

    // Depth & Depth-Stencil
    PC_EQ_INT(nvn_format_info(0x33)->bpb, 4, "D32F bpb");
    PC_EQ_INT(nvn_format_info(0x33)->kind, FMT_DEPTH, "D32F kind");
    PC_EQ_INT(nvn_format_info(0x34)->bpb, 4, "D24X8/D32F kind=depth bpb");
    PC_EQ_INT(nvn_format_info(0x34)->kind, FMT_DEPTH, "D24X8/D32F kind");
    PC_EQ_INT(nvn_format_info(0x35)->bpb, 4, "D24S8 bpb");
    PC_EQ_INT(nvn_format_info(0x35)->kind, FMT_DEPTH_STENCIL, "D24S8 kind");

    // BC1..BC7 (0x41..0x50)
    static const uint8_t bc_bpb[16] = {8, 8, 16, 16, 8, 8, 16, 16, 8, 8, 16, 16, 16, 16, 16, 16};
    for (uint32_t i = 0; i < 16; i++) {
        const FormatInfo *fi = nvn_format_info(0x41 + i);
        PC_EQ_INT(fi->bpb, bc_bpb[i], "BC bpb");
        PC_EQ_INT(fi->bw, 4, "BC bw");
        PC_EQ_INT(fi->bh, 4, "BC bh");
        PC_EQ_INT(fi->kind, FMT_COMPRESSED, "BC kind");
    }

    // ASTC 4x4..12x12 linear (0x79..0x86) + sRGB (0x87..0x94)
    static const uint8_t astc_dims[14][2] = {
        {4, 4}, {5, 4}, {5, 5}, {6, 5}, {6, 6}, {8, 5}, {8, 6},
        {8, 8}, {10, 5}, {10, 6}, {10, 8}, {10, 10}, {12, 10}, {12, 12}
    };
    for (uint32_t i = 0; i < 14; i++) {
        const FormatInfo *lin = nvn_format_info(0x79 + i);
        const FormatInfo *srg = nvn_format_info(0x87 + i);
        PC_EQ_INT(lin->bpb, 16, "ASTC linear bpb");
        PC_EQ_INT(lin->bw, astc_dims[i][0], "ASTC linear bw");
        PC_EQ_INT(lin->bh, astc_dims[i][1], "ASTC linear bh");
        PC_EQ_INT(lin->kind, FMT_COMPRESSED, "ASTC linear kind");
        PC_EQ_INT(srg->bpb, 16, "ASTC sRGB bpb");
        PC_EQ_INT(srg->bw, astc_dims[i][0], "ASTC sRGB bw");
        PC_EQ_INT(srg->bh, astc_dims[i][1], "ASTC sRGB bh");
        PC_EQ_INT(srg->kind, FMT_COMPRESSED, "ASTC sRGB kind");
    }

    // BGRA8 (0x98..0x9B)
    for (uint32_t f = 0x98; f <= 0x9B; f++) {
        const FormatInfo *fi = nvn_format_info(f);
        PC_EQ_INT(fi->bpb, 4, "BGRA8 bpb");
        PC_EQ_INT(fi->kind, FMT_COLOR, "BGRA8 kind");
    }

    // Format 0 / out-of-range report unknown (bpb=0)
    const FormatInfo *f0 = nvn_format_info(0);
    const FormatInfo *foob = nvn_format_info(0xFFFFu);
    PC_ASSERT(f0 != NULL && foob != NULL, "fallback returns non-NULL");
    PC_EQ_INT(f0->bw, 1, "fallback bw=1");
    PC_EQ_INT(f0->bh, 1, "fallback bh=1");
    PC_EQ_INT(foob->bpb, 0, "out-of-range fallback bpb=0");
}

PC_TEST_FORK(gfx_audio, format_zero_unknown_nonzero_fallback) {
    const FormatInfo *f0 = nvn_format_info(0);
    const FormatInfo *fbad = nvn_format_info(0xDEADu);
    PC_EQ_INT(f0->bpb, 0, "NVN_FORMAT_NONE (0) should have bpb=0");
    PC_EQ_INT(fbad->bpb, 0, "unknown format should report bpb=0");
}

PC_TEST_FORK(gfx_audio, tegra_swizzle_deswizzle_region_partial_and_strided) {
    TexLayout t = {
        .width = 64, .height = 32, .depth = 1, .layers = 1, .levels = 1,
        .fmt = nvn_format_info(0x25), /* RGBA8 */
    };
    tegra_layout_init(&t);
    uint64_t total = tegra_total_size(&t);
    uint8_t *swizzled = calloc(1, total);
    uint8_t *linear = malloc(64 * 32 * 4);
    for (size_t i = 0; i < 64 * 32 * 4; i++) linear[i] = (uint8_t)((i * 7 + 3) & 0xFF);
    tegra_swizzle(linear, swizzled, 64, 32, 1, 4, t.block_height_log2, t.block_depth_log2);

    /* Partial 16x8 sub-rect at (12, 6) with custom row stride 128 */
    uint8_t patch[8 * 128] = {0};
    for (uint32_t y = 0; y < 8; y++) {
        for (uint32_t x = 0; x < 16 * 4; x++) patch[y * 128 + x] = (uint8_t)(0xA0 + y + x);
    }
    tegra_swizzle_region(patch, swizzled, 64, 32, 1, 12, 6, 0, 16, 8, 1, 4,
                         t.block_height_log2, t.block_depth_log2, 128, 0);

    uint8_t readback[8 * 128] = {0};
    tegra_deswizzle_region(swizzled, readback, 64, 32, 1, 12, 6, 0, 16, 8, 1, 4,
                           t.block_height_log2, t.block_depth_log2, 128, 0);
    for (uint32_t y = 0; y < 8; y++) {
        PC_ASSERT(memcmp(patch + y * 128, readback + y * 128, 16 * 4) == 0,
                  "partial strided region round-trips");
    }

    free(swizzled);
    free(linear);
}

PC_MAIN()
