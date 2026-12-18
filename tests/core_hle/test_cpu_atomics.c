#if !defined(_POSIX_C_SOURCE) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include <float.h>
#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#include "runtime/cpu.h"
#include "tests/harness/pc_test.h"

#ifdef SIMD_SOFT_FMA
int simd_fma_unfused = 0;
#endif

/* Static layout guarantees required by lifted code and asm/C dispatch */
_Static_assert(sizeof(Cpu) >= 512 + 32 * 16, "Cpu size");
_Static_assert(offsetof(Cpu, sp) == 256, "Cpu.sp offset");
_Static_assert(offsetof(Cpu, pc) == 264, "Cpu.pc offset");
_Static_assert(offsetof(Cpu, nzcv) == 272, "Cpu.nzcv offset");
_Static_assert(offsetof(Cpu, tpidr) == 280, "Cpu.tpidr offset");
_Static_assert(offsetof(Cpu, tpidrro) == 288, "Cpu.tpidrro offset");
_Static_assert(offsetof(Cpu, excl_addr) == 296, "Cpu.excl_addr offset");
_Static_assert(offsetof(Cpu, excl_val) == 304, "Cpu.excl_val offset");
_Static_assert(offsetof(Cpu, thread) == 312, "Cpu.thread offset");
_Static_assert(offsetof(Cpu, fpcr) == 320, "Cpu.fpcr offset");
_Static_assert(offsetof(Cpu, fpsr) == 328, "Cpu.fpsr offset");
_Static_assert(offsetof(Cpu, excl_val2) == 336, "Cpu.excl_val2 offset");
_Static_assert(offsetof(Cpu, v) == 512, "Cpu.v offset");

static uint32_t f2u32(float f) {
    uint32_t u;
    memcpy(&u, &f, sizeof u);
    return u;
}

static float u2f32(uint32_t u) {
    float f;
    memcpy(&f, &u, sizeof f);
    return f;
}

static uint64_t f2u64(double d) {
    uint64_t u;
    memcpy(&u, &d, sizeof u);
    return u;
}

static double u2f64(uint64_t u) {
    double d;
    memcpy(&d, &u, sizeof d);
    return d;
}

static int eval_cond_packed(const Cpu *c, int cc) {
    switch (cc) {
    case CC_EQ: return COND_EQ(c);
    case CC_NE: return COND_NE(c);
    case CC_CS: return COND_CS(c);
    case CC_CC: return COND_CC(c);
    case CC_MI: return COND_MI(c);
    case CC_PL: return COND_PL(c);
    case CC_VS: return COND_VS(c);
    case CC_VC: return COND_VC(c);
    case CC_HI: return COND_HI(c);
    case CC_LS: return COND_LS(c);
    case CC_GE: return COND_GE(c);
    case CC_LT: return COND_LT(c);
    case CC_GT: return COND_GT(c);
    case CC_LE: return COND_LE(c);
    default: return -1;
    }
}

PC_TEST(core_hle, cpu_struct_offsets_and_unaligned_mem) {
    PC_EQ_U64(offsetof(Cpu, sp), 256, "sp offset");
    PC_EQ_U64(offsetof(Cpu, pc), 264, "pc offset");
    PC_EQ_U64(offsetof(Cpu, nzcv), 272, "nzcv offset");
    PC_EQ_U64(offsetof(Cpu, fpcr), 320, "fpcr offset");
    PC_EQ_U64(offsetof(Cpu, fpsr), 328, "fpsr offset");
    PC_EQ_U64(offsetof(Cpu, v), 512, "v offset");

    uint8_t buf[32];
    for (size_t off = 0; off < 8; off++) {
        memset(buf, 0xAA, sizeof buf);
        uint64_t base = (uint64_t)(uintptr_t)(buf + off);

        ST16(base, 0xBEEFu);
        PC_EQ_HEX(LD16(base), 0xBEEFu, "unaligned LD16/ST16");
        PC_EQ_HEX(buf[off + 2], 0xAAu, "ST16 must not clobber neighbor");

        ST32(base, 0xCAFEBABEu);
        PC_EQ_HEX(LD32(base), 0xCAFEBABEu, "unaligned LD32/ST32");
        PC_EQ_HEX(buf[off + 4], 0xAAu, "ST32 must not clobber neighbor");

        ST64(base, 0x0123456789ABCDEFull);
        PC_EQ_HEX(LD64(base), 0x0123456789ABCDEFull, "unaligned LD64/ST64");
        PC_EQ_HEX(buf[off + 8], 0xAAu, "ST64 must not clobber neighbor");

        ST8(base + 1, 0x5Au);
        PC_EQ_HEX(LD8(base + 1), 0x5Au, "LD8/ST8");
    }
}

PC_TEST(core_hle, cpu_nzcv_adds_subs_adcs_sbcs_logic) {
    Cpu c = {0};

    /* adds64 boundaries */
    PC_EQ_U64(adds64(&c, 0, 0), 0, "0+0");
    PC_EQ_HEX(c.nzcv, MKFLAGS(0, 1, 0, 0), "0+0 flags");

    PC_EQ_U64(adds64(&c, UINT64_MAX, 1), 0, "UINT64_MAX+1 wraps");
    PC_EQ_HEX(c.nzcv, MKFLAGS(0, 1, 1, 0), "UINT64_MAX+1 Z+C");

    PC_EQ_U64(adds64(&c, (uint64_t)INT64_MAX, 1), (uint64_t)INT64_MIN, "INT64_MAX+1");
    PC_EQ_HEX(c.nzcv, MKFLAGS(1, 0, 0, 1), "INT64_MAX+1 N+V");

    PC_EQ_U64(adds64(&c, (uint64_t)INT64_MIN, (uint64_t)INT64_MIN), 0, "INT64_MIN+INT64_MIN");
    PC_EQ_HEX(c.nzcv, MKFLAGS(0, 1, 1, 1), "INT64_MIN+INT64_MIN Z+C+V");

    /* subs64 boundaries (ARM C flag = !borrow, i.e. a >= b) */
    PC_EQ_U64(subs64(&c, 5, 5), 0, "5-5");
    PC_EQ_HEX(c.nzcv, MKFLAGS(0, 1, 1, 0), "5-5 Z+C");

    PC_EQ_U64(subs64(&c, 0, 1), UINT64_MAX, "0-1");
    PC_EQ_HEX(c.nzcv, MKFLAGS(1, 0, 0, 0), "0-1 N, C=0");

    PC_EQ_U64(subs64(&c, (uint64_t)INT64_MIN, 1), (uint64_t)INT64_MAX, "INT64_MIN-1");
    PC_EQ_HEX(c.nzcv, MKFLAGS(0, 0, 1, 1), "INT64_MIN-1 C+V");

    PC_EQ_U64(subs64(&c, 0, (uint64_t)INT64_MIN), (uint64_t)INT64_MIN, "0-INT64_MIN");
    PC_EQ_HEX(c.nzcv, MKFLAGS(1, 0, 0, 1), "0-INT64_MIN N+V");

    /* adds32 / subs32 boundaries */
    PC_EQ_U64(adds32(&c, UINT32_MAX, 1), 0, "UINT32_MAX+1");
    PC_EQ_HEX(c.nzcv, MKFLAGS(0, 1, 1, 0), "UINT32_MAX+1 Z+C");

    PC_EQ_U64(adds32(&c, (uint32_t)INT32_MAX, 1), (uint32_t)INT32_MIN, "INT32_MAX+1");
    PC_EQ_HEX(c.nzcv, MKFLAGS(1, 0, 0, 1), "INT32_MAX+1 N+V");

    PC_EQ_U64(subs32(&c, (uint32_t)INT32_MIN, 1), (uint32_t)INT32_MAX, "INT32_MIN-1");
    PC_EQ_HEX(c.nzcv, MKFLAGS(0, 0, 1, 1), "INT32_MIN-1 C+V");

    PC_EQ_U64(subs32(&c, 1, 2), UINT32_MAX, "1-2");
    PC_EQ_HEX(c.nzcv, MKFLAGS(1, 0, 0, 0), "1-2 N");

    /* adcs / sbcs / adc / sbc with carry-in 0 and 1 */
    c.nzcv = MKFLAGS(0, 0, 1, 0);
    PC_EQ_U64(adc64(&c, 10, 20), 31, "adc64 cin=1");
    PC_EQ_U64(adcs64(&c, UINT64_MAX, 0), 0, "adcs64 UINT64_MAX+0+1");
    PC_EQ_HEX(c.nzcv, MKFLAGS(0, 1, 1, 0), "adcs64 wrap with cin=1 sets Z+C");

    c.nzcv = MKFLAGS(0, 0, 0, 0);
    PC_EQ_U64(adcs64(&c, UINT64_MAX, 0), UINT64_MAX, "adcs64 UINT64_MAX+0+0");
    PC_EQ_HEX(c.nzcv, MKFLAGS(1, 0, 0, 0), "adcs64 cin=0 no carry");

    c.nzcv = MKFLAGS(0, 0, 1, 0);
    PC_EQ_U64(sbc64(&c, 10, 3), 7, "sbc64 cin=1");
    PC_EQ_U64(sbcs64(&c, 5, 5), 0, "sbcs64 5-5 with cin=1");
    PC_EQ_HEX(c.nzcv, MKFLAGS(0, 1, 1, 0), "sbcs64 5-5+1-1 -> Z+C");

    c.nzcv = MKFLAGS(0, 0, 0, 0);
    PC_EQ_U64(sbcs64(&c, 5, 5), UINT64_MAX, "sbcs64 5-5 borrow");
    PC_EQ_HEX(c.nzcv, MKFLAGS(1, 0, 0, 0), "sbcs64 borrow clears C, sets N");

    c.nzcv = MKFLAGS(0, 0, 1, 0);
    PC_EQ_U64(adcs32(&c, (uint32_t)INT32_MAX, 0), (uint32_t)INT32_MIN, "adcs32 INT32_MAX+0+1");
    PC_EQ_HEX(c.nzcv, MKFLAGS(1, 0, 0, 1), "adcs32 N+V");

    c.nzcv = MKFLAGS(0, 0, 0, 0);
    PC_EQ_U64(sbcs32(&c, 0, 0), UINT32_MAX, "sbcs32 0-0-1");
    PC_EQ_HEX(c.nzcv, MKFLAGS(1, 0, 0, 0), "sbcs32 0-0-1 N");

    /* logic64 / logic32 clear C and V */
    c.nzcv = MKFLAGS(1, 1, 1, 1);
    PC_EQ_U64(logic64(&c, 0), 0, "logic64(0)");
    PC_EQ_HEX(c.nzcv, MKFLAGS(0, 1, 0, 0), "logic64(0) Z only");

    PC_EQ_U64(logic64(&c, 1ull << 63), 1ull << 63, "logic64(msb)");
    PC_EQ_HEX(c.nzcv, MKFLAGS(1, 0, 0, 0), "logic64(msb) N only");

    PC_EQ_U64(logic32(&c, 0x80000000u), 0x80000000u, "logic32(msb)");
    PC_EQ_HEX(c.nzcv, MKFLAGS(1, 0, 0, 0), "logic32(msb) N only");

    PC_EQ_U64(logic32(&c, 42), 42, "logic32(42)");
    PC_EQ_HEX(c.nzcv, MKFLAGS(0, 0, 0, 0), "logic32(42) all clear");
}

PC_TEST(core_hle, cpu_local_flags_all_cc_vs_packed) {
    static const uint64_t vals64[] = {
        0ull, 1ull, 2ull, 0x7fffffffffffffffull, 0x8000000000000000ull,
        0x8000000000000001ull, 0xfffffffffffffffeull, 0xffffffffffffffffull,
    };
    static const uint32_t vals32[] = {
        0u, 1u, 2u, 0x7fffffffu, 0x80000000u, 0x80000001u, 0xfffffffeu, 0xffffffffu,
    };
    const int n64 = (int)(sizeof vals64 / sizeof *vals64);
    const int n32 = (int)(sizeof vals32 / sizeof *vals32);

    Cpu c = {0};
    Flags f = {0};

    for (int i = 0; i < n64; i++) {
        for (int j = 0; j < n64; j++) {
            uint64_t a = vals64[i], b = vals64[j];

            uint64_t r_sub = subs64(&c, a, b);
            uint64_t f_sub = fsub64(&f, a, b);
            PC_EQ_U64(f_sub, r_sub, "fsub64 result");
            PC_EQ_HEX(fnz_sub64(&f), c.nzcv, "fnz_sub64 vs subs64");

            for (int cc = CC_EQ; cc <= CC_LE; cc++) {
                PC_EQ_INT(fc_sub64(&f, cc), eval_cond_packed(&c, cc), "fc_sub64 cc");
            }

            uint64_t r_add = adds64(&c, a, b);
            uint64_t f_add = fadd64(&f, a, b);
            PC_EQ_U64(f_add, r_add, "fadd64 result");
            PC_EQ_HEX(fnz_add64(&f), c.nzcv, "fnz_add64 vs adds64");

            for (int cc = CC_EQ; cc <= CC_LE; cc++) {
                PC_EQ_INT(fc_add64(&f, cc), eval_cond_packed(&c, cc), "fc_add64 cc");
            }

            for (int cin = 0; cin <= 1; cin++) {
                c.nzcv = MKFLAGS(0, 0, cin, 0);
                uint64_t r_adc = adcs64(&c, a, b);
                uint64_t f_adc = adcs64f(&f, cin, a, b);
                PC_EQ_U64(f_adc, r_adc, "adcs64f result");
                PC_EQ_HEX(fnz_nz(&f), c.nzcv, "adcs64f fnz_nz");
                for (int cc = CC_EQ; cc <= CC_LE; cc++) {
                    PC_EQ_INT(fc_nz(&f, cc), eval_cond_packed(&c, cc), "adcs64f fc_nz");
                }

                c.nzcv = MKFLAGS(0, 0, cin, 0);
                uint64_t r_sbc = sbcs64(&c, a, b);
                uint64_t f_sbc = sbcs64f(&f, cin, a, b);
                PC_EQ_U64(f_sbc, r_sbc, "sbcs64f result");
                PC_EQ_HEX(fnz_nz(&f), c.nzcv, "sbcs64f fnz_nz");
                for (int cc = CC_EQ; cc <= CC_LE; cc++) {
                    PC_EQ_INT(fc_nz(&f, cc), eval_cond_packed(&c, cc), "sbcs64f fc_nz");
                }
            }
        }

        uint64_t lr = logic64(&c, vals64[i]);
        uint64_t lf = flogic64(&f, vals64[i]);
        PC_EQ_U64(lf, lr, "flogic64 result");
        PC_EQ_HEX(fnz_logic64(&f), c.nzcv, "fnz_logic64 vs logic64");
        for (int cc = CC_EQ; cc <= CC_LE; cc++) {
            PC_EQ_INT(fc_logic64(&f, cc), eval_cond_packed(&c, cc), "fc_logic64 cc");
        }
    }

    for (int i = 0; i < n32; i++) {
        for (int j = 0; j < n32; j++) {
            uint32_t a = vals32[i], b = vals32[j];

            uint32_t r_sub = subs32(&c, a, b);
            uint32_t f_sub = fsub32(&f, a, b);
            PC_EQ_U64(f_sub, r_sub, "fsub32 result");
            PC_EQ_HEX(fnz_sub32(&f), c.nzcv, "fnz_sub32 vs subs32");
            for (int cc = CC_EQ; cc <= CC_LE; cc++) {
                PC_EQ_INT(fc_sub32(&f, cc), eval_cond_packed(&c, cc), "fc_sub32 cc");
            }

            uint32_t r_add = adds32(&c, a, b);
            uint32_t f_add = fadd32(&f, a, b);
            PC_EQ_U64(f_add, r_add, "fadd32 result");
            PC_EQ_HEX(fnz_add32(&f), c.nzcv, "fnz_add32 vs adds32");
            for (int cc = CC_EQ; cc <= CC_LE; cc++) {
                PC_EQ_INT(fc_add32(&f, cc), eval_cond_packed(&c, cc), "fc_add32 cc");
            }

            for (int cin = 0; cin <= 1; cin++) {
                c.nzcv = MKFLAGS(0, 0, cin, 0);
                uint32_t r_adc = adcs32(&c, a, b);
                uint32_t f_adc = adcs32f(&f, cin, a, b);
                PC_EQ_U64(f_adc, r_adc, "adcs32f result");
                PC_EQ_HEX(fnz_nz(&f), c.nzcv, "adcs32f fnz_nz");

                c.nzcv = MKFLAGS(0, 0, cin, 0);
                uint32_t r_sbc = sbcs32(&c, a, b);
                uint32_t f_sbc = sbcs32f(&f, cin, a, b);
                PC_EQ_U64(f_sbc, r_sbc, "sbcs32f result");
                PC_EQ_HEX(fnz_nz(&f), c.nzcv, "sbcs32f fnz_nz");
            }
        }

        uint32_t lr = logic32(&c, vals32[i]);
        uint32_t lf = flogic32(&f, vals32[i]);
        PC_EQ_U64(lf, lr, "flogic32 result");
        PC_EQ_HEX(fnz_logic32(&f), c.nzcv, "fnz_logic32 vs logic32");
        for (int cc = CC_EQ; cc <= CC_LE; cc++) {
            PC_EQ_INT(fc_logic32(&f, cc), eval_cond_packed(&c, cc), "fc_logic32 cc");
        }
    }
}

PC_TEST(core_hle, cpu_bitops_and_div_edge_cases) {
    PC_EQ_HEX(ROR64(0x0123456789ABCDEFull, 0), 0x0123456789ABCDEFull, "ROR64(0)");
    PC_EQ_HEX(ROR64(0x0123456789ABCDEFull, 64), 0x0123456789ABCDEFull, "ROR64(64)");
    PC_EQ_HEX(ROR64(0x0123456789ABCDEFull, 8), 0xEF0123456789ABCDull, "ROR64(8)");
    PC_EQ_HEX(ROR32(0x12345678u, 0), 0x12345678u, "ROR32(0)");
    PC_EQ_HEX(ROR32(0x12345678u, 32), 0x12345678u, "ROR32(32)");
    PC_EQ_HEX(ROR32(0x12345678u, 4), 0x81234567u, "ROR32(4)");

    PC_EQ_U64(clz64(0), 64, "clz64(0)");
    PC_EQ_U64(clz64(1), 63, "clz64(1)");
    PC_EQ_U64(clz64(1ull << 63), 0, "clz64(msb)");
    PC_EQ_U64(clz32(0), 32, "clz32(0)");
    PC_EQ_U64(clz32(1), 31, "clz32(1)");
    PC_EQ_U64(clz32(1u << 31), 0, "clz32(msb)");

    PC_EQ_U64(cls64(0), 63, "cls64(0)");
    PC_EQ_U64(cls64(~0ull), 63, "cls64(-1)");
    PC_EQ_U64(cls64((uint64_t)INT64_MIN), 0, "cls64(INT64_MIN)");
    PC_EQ_U64(cls64((uint64_t)INT64_MAX), 0, "cls64(INT64_MAX)");
    PC_EQ_U64(cls64(0x0000ffffffffffffull), 15, "cls64(+0x0000ffff...)");
    PC_EQ_U64(cls32(0), 31, "cls32(0)");
    PC_EQ_U64(cls32(~0u), 31, "cls32(-1)");
    PC_EQ_U64(cls32(0x80000000u), 0, "cls32(INT32_MIN)");
    PC_EQ_U64(cls32(0xf0000000u), 3, "cls32(0xf0000000)");

    PC_EQ_HEX(rbit64(0x8000000000000001ull), 0x8000000000000001ull, "rbit64 symmetric");
    PC_EQ_HEX(rbit64(0x00000000000000F0ull), 0x0F00000000000000ull, "rbit64 low byte");
    PC_EQ_HEX(rbit32(0x12345678u), 0x1E6A2C48u, "rbit32");

    PC_EQ_HEX(rev16_32(0x11223344u), 0x22114433u, "rev16_32");
    PC_EQ_HEX(rev16_64(0x0102030405060708ull), 0x0201040306050807ull, "rev16_64");
    PC_EQ_HEX(rev32_64(0x0102030405060708ull), 0x0403020108070605ull, "rev32_64");

    PC_EQ_U64(udiv64(12345, 0), 0, "udiv64 div by 0");
    PC_EQ_U64(udiv32(12345, 0), 0, "udiv32 div by 0");
    PC_EQ_U64(udiv64(100, 7), 14, "udiv64(100,7)");
    PC_EQ_U64(udiv32(100, 7), 14, "udiv32(100,7)");

    PC_EQ_U64(sdiv64((uint64_t)-100, 0), 0, "sdiv64 div by 0");
    PC_EQ_U64(sdiv32((uint32_t)-100, 0), 0, "sdiv32 div by 0");
    PC_EQ_HEX(sdiv64((uint64_t)INT64_MIN, (uint64_t)-1), (uint64_t)INT64_MIN, "sdiv64 INT64_MIN/-1");
    PC_EQ_HEX(sdiv32((uint32_t)INT32_MIN, (uint32_t)-1), (uint32_t)INT32_MIN, "sdiv32 INT32_MIN/-1");
    PC_EQ_INT((int64_t)sdiv64((uint64_t)-9, 2), -4, "sdiv64(-9,2)");
    PC_EQ_INT((int32_t)sdiv32((uint32_t)-9, 2), -4, "sdiv32(-9,2)");
}

PC_TEST(core_hle, simd_portable_fp_nan_fma_helpers) {
    Cpu c = {0};

#if !defined(__cplusplus) && !defined(__aarch64__)
    /* NaN propagation: first sNaN quietened, else first qNaN, FPCR.DN returns default NaN */
    float snan1 = u2f32(0x7F800001u);
    float qnan1 = u2f32(0x7FC00042u);
    float qnan2 = u2f32(0x7FC00099u);
    float dnan_f = u2f32(0x7FC00000u);

    c.v[1] = f2u32(qnan1);
    c.v[2] = f2u32(snan1);
    fp_op_s(&c, FOP_ADD, 0, 1, 2);
    PC_EQ_HEX((uint32_t)c.v[0], 0x7FC00001u, "sNaN in op2 beats qNaN in op1 and gets quietened");

    c.v[1] = f2u32(qnan1);
    c.v[2] = f2u32(qnan2);
    fp_op_s(&c, FOP_ADD, 0, 1, 2);
    PC_EQ_HEX((uint32_t)c.v[0], f2u32(qnan1), "first qNaN wins");

    c.fpcr = FPCR_DN;
    fp_op_s(&c, FOP_ADD, 0, 1, 2);
    PC_EQ_HEX((uint32_t)c.v[0], f2u32(dnan_f), "FPCR_DN produces default NaN");
    c.fpcr = 0;

    /* Double NaN propagation */
    double dsnan = u2f64(0x7FF0000000000001ull);
    double dqnan = u2f64(0x7FF8000000000042ull);
    c.v[1] = f2u64(dqnan);
    c.v[2] = f2u64(dsnan);
    fp_op_d(&c, FOP_SUB, 0, 1, 2);
    PC_EQ_HEX((uint64_t)c.v[0], 0x7FF8000000000001ull, "double sNaN in op2 beats qNaN");

    /* FMAXNM / FMINNM treat qNaN as missing operand; FMAX/FMIN propagate NaN */
    c.v[1] = f2u32(qnan1);
    c.v[2] = f2u32(3.5f);
    fp_op_s(&c, FOP_MAXNM, 0, 1, 2);
    PC_EQ_HEX((uint32_t)c.v[0], f2u32(3.5f), "FMAXNM returns non-NaN");
    fp_op_s(&c, FOP_MAX, 0, 1, 2);
    PC_EQ_HEX((uint32_t)c.v[0], f2u32(qnan1), "FMAX propagates NaN");

    /* Exact FMA test: (1 + 2^-12) * (1 - 2^-12) + (-1) = -2^-24 (exact in float, 0 if unfused!) */
    float x = 1.0f + 0x1p-12f;
    float y = 1.0f - 0x1p-12f;
    float z = -1.0f;
#ifdef SIMD_SOFT_FMA
    simd_fma_unfused = 0;
#endif
    c.v[1] = f2u32(x);
    c.v[2] = f2u32(y);
    c.v[3] = f2u32(z);
    fp_fma_s(&c, 0, 0, 0, 1, 2, 3);
    PC_EQ_HEX((uint32_t)c.v[0], f2u32(-0x1p-24f), "fused float FMA preserves -2^-24");

    /* Double FMA: (1 + 2^-26) * (1 - 2^-26) + (-1) = -2^-52 */
    double dx = 1.0 + 0x1p-26;
    double dy = 1.0 - 0x1p-26;
    double dz = -1.0;
    c.v[4] = f2u64(dx);
    c.v[5] = f2u64(dy);
    c.v[6] = f2u64(dz);
    fp_fma_d(&c, 0, 0, 7, 4, 5, 6);
    PC_EQ_HEX((uint64_t)c.v[7], f2u64(-0x1p-52), "fused double FMA preserves -2^-52");

#ifdef SIMD_SOFT_FMA
    PC_EQ_HEX(f2u32(simd_soft_fma_s(x, y, z)), f2u32(-0x1p-24f), "simd_soft_fma_s exact");
    PC_EQ_HEX(f2u64(simd_soft_fma_d(dx, dy, dz)), f2u64(-0x1p-52), "simd_soft_fma_d exact");
    /* Directed rounding in soft FMA: +0 vs -0 cancellation under FE_DOWNWARD */
    unsigned saved_csr = _mm_getcsr();
    _mm_setcsr((saved_csr & ~0x6000u) | (1u << 13)); /* round down */
    PC_EQ_HEX(f2u32(simd_soft_fma_s(2.0f, 3.0f, -6.0f)), 0x80000000u, "soft FMA downward zero is -0");
    _mm_setcsr(saved_csr);
#endif
#endif

    /* rt_fsub_s, rt_vf32, rt_fcmp_s */
    c.v[10] = f2u32(7.5f);
    c.v[11] = f2u32(2.25f);
    rt_fsub_s(&c, 12, 10, 11);
    PC_NEAR_F(rt_vf32(&c, 12), 5.25f, 1e-6, "rt_fsub_s + rt_vf32");

    PC_EQ_HEX(rt_fcmp_s(&c, 2.0f, 2.0f), 0x60000000ull, "fcmp eq -> Z+C");
    PC_EQ_HEX(rt_fcmp_s(&c, 1.0f, 2.0f), 0x80000000ull, "fcmp lt -> N");
    PC_EQ_HEX(rt_fcmp_s(&c, 3.0f, 2.0f), 0x20000000ull, "fcmp gt -> C");
    PC_EQ_HEX(rt_fcmp_s(&c, u2f32(0x7FC00001u), 2.0f), 0x30000000ull, "fcmp unordered -> C+V");

    rt_fpcr_write(&c, 0);
}

typedef struct {
    _Alignas(16) uint64_t val64;
    _Alignas(16) uint32_t val32;
    pthread_barrier_t barrier;
} CasStressShared;

static void *cas_stress_worker(void *arg) {
    CasStressShared *sh = (CasStressShared *)arg;
    Cpu cpu = {0};
    cpu.excl_addr = ~0ull;
    pthread_barrier_wait(&sh->barrier);

    for (int i = 0; i < 10000; i++) {
        for (;;) {
            uint64_t cur = ldx64(&cpu, (uint64_t)(uintptr_t)&sh->val64);
            if (stx64(&cpu, (uint64_t)(uintptr_t)&sh->val64, cur + 1) == 0) break;
        }
        for (;;) {
            uint32_t cur = (uint32_t)ldx32(&cpu, (uint64_t)(uintptr_t)&sh->val32);
            if (stx32(&cpu, (uint64_t)(uintptr_t)&sh->val32, cur + 1) == 0) break;
        }
    }
    return NULL;
}

PC_TEST(core_hle, exclusive_ldx_stx_and_cas_stress) {
    Cpu c = {0};
    c.excl_addr = ~0ull;

    uint8_t v8 = 0x11;
    uint16_t v16 = 0x2233;
    uint32_t v32 = 0x44556677u;
    uint64_t v64 = 0x1122334455667788ull;

    /* Success paths */
    PC_EQ_HEX(ldx8(&c, (uint64_t)(uintptr_t)&v8), 0x11, "ldx8");
    PC_EQ_U64(stx8(&c, (uint64_t)(uintptr_t)&v8, 0x99), 0, "stx8 ok");
    PC_EQ_HEX(v8, 0x99, "stx8 wrote");
    PC_EQ_HEX(c.excl_addr, ~0ull, "stx8 clears excl_addr");

    PC_EQ_HEX(ldx16(&c, (uint64_t)(uintptr_t)&v16), 0x2233, "ldx16");
    PC_EQ_U64(stx16(&c, (uint64_t)(uintptr_t)&v16, 0xAABB), 0, "stx16 ok");
    PC_EQ_HEX(v16, 0xAABB, "stx16 wrote");

    PC_EQ_HEX(ldx32(&c, (uint64_t)(uintptr_t)&v32), 0x44556677u, "ldx32");
    PC_EQ_U64(stx32(&c, (uint64_t)(uintptr_t)&v32, 0xCAFEBABEu), 0, "stx32 ok");
    PC_EQ_HEX(v32, 0xCAFEBABEu, "stx32 wrote");

    PC_EQ_HEX(ldx64(&c, (uint64_t)(uintptr_t)&v64), 0x1122334455667788ull, "ldx64");
    PC_EQ_U64(stx64(&c, (uint64_t)(uintptr_t)&v64, 0xDEADBEEFCAFEBABEull), 0, "stx64 ok");
    PC_EQ_HEX(v64, 0xDEADBEEFCAFEBABEull, "stx64 wrote");

    /* Address mismatch fails and preserves memory */
    uint64_t other64 = 0x5555;
    PC_EQ_HEX(ldx64(&c, (uint64_t)(uintptr_t)&v64), 0xDEADBEEFCAFEBABEull, "ldx64 before mismatch");
    PC_EQ_U64(stx64(&c, (uint64_t)(uintptr_t)&other64, 0x9999), 1, "stx64 mismatch returns 1");
    PC_EQ_HEX(other64, 0x5555, "stx64 mismatch did not write");

    /* Interleaved write conflict fails and clears monitor */
    PC_EQ_HEX(ldx32(&c, (uint64_t)(uintptr_t)&v32), 0xCAFEBABEu, "ldx32 before conflict");
    v32 = 0x12345678u;
    PC_EQ_U64(stx32(&c, (uint64_t)(uintptr_t)&v32, 0xFFFFFFFFu), 1, "stx32 conflict fails");
    PC_EQ_HEX(v32, 0x12345678u, "stx32 conflict did not overwrite");
    PC_EQ_HEX(c.excl_addr, ~0ull, "stx32 conflict cleared excl_addr");

    /* lda / stl acquire-release helpers */
    stl64((uint64_t)(uintptr_t)&v64, 0x123456789abcdef0ull);
    PC_EQ_HEX(lda64((uint64_t)(uintptr_t)&v64), 0x123456789abcdef0ull, "lda64/stl64");
    stl32((uint64_t)(uintptr_t)&v32, 0x0badf00du);
    PC_EQ_HEX(lda32((uint64_t)(uintptr_t)&v32), 0x0badf00du, "lda32/stl32");
    stl16((uint64_t)(uintptr_t)&v16, 0x1337u);
    PC_EQ_HEX(lda16((uint64_t)(uintptr_t)&v16), 0x1337u, "lda16/stl16");
    stl8((uint64_t)(uintptr_t)&v8, 0x42u);
    PC_EQ_HEX(lda8((uint64_t)(uintptr_t)&v8), 0x42u, "lda8/stl8");

    /* 4-thread CAS stress */
    CasStressShared sh = {0};
    pthread_barrier_init(&sh.barrier, NULL, 4);
    pthread_t th[4];
    for (int i = 0; i < 4; i++) {
        PC_EQ_INT(pthread_create(&th[i], NULL, cas_stress_worker, &sh), 0, "pthread_create");
    }
    for (int i = 0; i < 4; i++) pthread_join(th[i], NULL);
    pthread_barrier_destroy(&sh.barrier);

    PC_EQ_U64(sh.val64, 40000, "stx64 multi-thread CAS lost updates");
    PC_EQ_U64(sh.val32, 40000, "stx32 multi-thread CAS lost updates");
}

typedef struct {
    _Alignas(16) volatile uint64_t pair[2];
    pthread_barrier_t barrier;
} PairRaceShared;

static void *pair_race_worker(void *arg) {
    PairRaceShared *sh = (PairRaceShared *)arg;
    Cpu cpu = {0};
    cpu.excl_addr = ~0ull;
    pthread_barrier_wait(&sh->barrier);

    for (int i = 0; i < 40000; i++) {
        for (;;) {
            uint64_t hi = 0;
            uint64_t lo = ldxp64(&cpu, (uint64_t)(uintptr_t)sh->pair, &hi);
            sched_yield();
            if (stxp64(&cpu, (uint64_t)(uintptr_t)sh->pair, lo + 1, hi + 1) == 0) break;
        }
    }
    return NULL;
}

PC_XFAIL(core_hle, ldxp_stxp_multithread_atomicity, "BUG-CORE-001",
         "ldxp64/stxp64 check-then-write is non-atomic and loses updates under contention") {
    PairRaceShared sh = {.pair = {0, 0}};
    pthread_barrier_init(&sh.barrier, NULL, 4);
    pthread_t th[4];
    for (int i = 0; i < 4; i++) {
        PC_EQ_INT(pthread_create(&th[i], NULL, pair_race_worker, &sh), 0, "pthread_create");
    }
    for (int i = 0; i < 4; i++) pthread_join(th[i], NULL);
    pthread_barrier_destroy(&sh.barrier);

    PC_EQ_U64(sh.pair[0], 160000, "ldxp64/stxp64 lost lo updates");
    PC_EQ_U64(sh.pair[1], 160000, "ldxp64/stxp64 lost hi updates");
    PC_EQ_U64(sh.pair[0], sh.pair[1], "ldxp64/stxp64 tore pair words");
}

PC_XFAIL(core_hle, stxp_failure_clears_exclusive_monitor, "BUG-CORE-002",
         "failed stxp64/stxp32 returns 1 without clearing c->excl_addr") {
    Cpu c = {0};
    c.excl_addr = ~0ull;

    _Alignas(16) uint64_t p64[2] = {10, 20};
    uint64_t hi64 = 0;
    (void)ldxp64(&c, (uint64_t)(uintptr_t)p64, &hi64);
    /* Interleaved write triggers stxp64 failure */
    p64[0] = 99;
    PC_EQ_U64(stxp64(&c, (uint64_t)(uintptr_t)p64, 1, 2), 1, "stxp64 fails on mismatch");
    PC_EQ_HEX(c.excl_addr, ~0ull, "failed stxp64 must clear c->excl_addr");

    _Alignas(8) uint32_t p32[2] = {30, 40};
    uint32_t hi32 = 0;
    (void)ldxp32(&c, (uint64_t)(uintptr_t)p32, &hi32);
    p32[1] = 88;
    PC_EQ_U64(stxp32(&c, (uint64_t)(uintptr_t)p32, 3, 4), 1, "stxp32 fails on mismatch");
    PC_EQ_HEX(c.excl_addr, ~0ull, "failed stxp32 must clear c->excl_addr");
}

PC_MAIN()
