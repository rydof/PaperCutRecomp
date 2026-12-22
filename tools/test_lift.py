import unittest

from tools.lifter import Lifter, Unsupported

try:
    import unicorn  # noqa: F401
    HAS_UNICORN = True
except ImportError:
    HAS_UNICORN = False


class LiftTests(unittest.TestCase):
    def setUp(self):
        self.lifter = Lifter(0x7000000000)
        self.pc = 0x7000001000

    def _lift(self, word, pc=None):
        return self.lifter.lift(word, pc or self.pc)

    def test_add_immediate_returns_generated_c_for_destination(self):
        insn = self._lift(0x91002021)
        self.assertEqual(insn.kind, "op")
        self.assertIn("c->x[1] =", insn.code)
        self.assertIn("c->x[1] + 0x8ull", insn.code)

    def test_unsupported_32_bit_logical_immediate_is_reported(self):
        with self.assertRaisesRegex(Unsupported, "logical imm N=1 32-bit"):
            self._lift(0x12400000, 0x7000001234)

    def test_unrecognized_instruction_emits_guest_trap_at_pc(self):
        insn = self._lift(0xE7FFDEFE, 0x7000001234)
        self.assertEqual(insn.kind, "trap")
        self.assertIn("rt_udf(c, 0x7000001234ull)", insn.code)

    def test_scalar_alu_and_shifts(self):
        # ADD X0, X1, X2; SUBS X3, X4, X5; AND X6, X7, X8; ORR X9, X10, X11; EOR X12, X13, X14
        for word, expected in [
            (0x8B020020, "c->x[0] ="),
            (0xEB050083, "subs64(c,"),
            (0x8A0800E6, "c->x[6] ="),
            (0xAA0B0149, "c->x[9] ="),
            (0xCA0E01AC, "c->x[12] ="),
            # MOVZ X0, #0x1234; MOVK X0, #0x5678, LSL #16; MOVN X1, #0
            (0xD2824680, "0x1234ull"),
            (0xF2AACF00, "0x5678"),
            (0x92800001, "c->x[1] ="),
            # LSLV X0, X1, X2; LSRV X0, X1, X2; ASRV X0, X1, X2; RORV X0, X1, X2
            (0x9AC22020, "c->x[0] ="),
            (0x9AC22420, "c->x[0] ="),
            (0x9AC22820, "c->x[0] ="),
            (0x9AC22C20, "c->x[0] ="),
        ]:
            insn = self._lift(word)
            self.assertIn(insn.kind, ("op", "asm"))
            self.assertIn(expected, insn.code)

    def test_bitfields_ubfm_sbfm_bfm_extr(self):
        for word in [
            0xD3401C20,  # UBFM X0, X1, #0, #7
            0x93401C20,  # SBFM X0, X1, #0, #7
            0xB3401C20,  # BFM X0, X1, #0, #7
            0x93C21020,  # EXTR X0, X1, X2, #4
        ]:
            insn = self._lift(word)
            self.assertIn(insn.kind, ("op", "asm"))
            self.assertIn("c->x[0] =", insn.code)

    def test_conditional_select_and_compare(self):
        for word, expected in [
            (0x9A820020, "COND_EQ(c)"),  # CSEL X0, X1, X2, EQ
            (0x9A820420, "COND_EQ(c)"),  # CSINC X0, X1, X2, EQ
            (0xDA820020, "COND_EQ(c)"),  # CSINV X0, X1, X2, EQ
            (0xDA820420, "COND_EQ(c)"),  # CSNEG X0, X1, X2, EQ
            (0xFA420020, "c->nzcv ="),   # CCMP X1, X2, #0, EQ
            (0xBA420020, "c->nzcv ="),   # CCMN X1, X2, #0, EQ
        ]:
            insn = self._lift(word)
            self.assertIn(insn.kind, ("op", "asm"))
            self.assertIn(expected, insn.code)

    def test_multiply_and_divide(self):
        for word in [
            0x9B020C20,  # MADD X0, X1, X2, X3
            0x9BC27C20,  # UMULH X0, X1, X2
            0x9B427C20,  # SMULH X0, X1, X2
            0x9AC20C20,  # SDIV X0, X1, X2
            0x9AC20820,  # UDIV X0, X1, X2
        ]:
            insn = self._lift(word)
            self.assertIn(insn.kind, ("op", "asm"))
            self.assertIn("c->x[0] =", insn.code)

    def test_loads_stores_pairs_and_atomics(self):
        for word, expected in [
            (0xF9400020, "LD64("),       # LDR X0, [X1]
            (0xF9000020, "ST64("),       # STR X0, [X1]
            (0xA9400820, "LD64("),       # LDP X0, X2, [X1]
            (0xA9000820, "ST64("),       # STP X0, X2, [X1]
            (0xC85F7C20, "c->x[0] ="),   # LDXR X0, [X1]
            (0xC8037C20, "c->x[3] ="),   # STXR W3, X0, [X1]
            (0xC87F0820, "c->x[0] ="),   # LDXP X0, X2, [X1]
            (0xC8230820, "c->x[3] ="),   # STXP W3, X0, X2, [X1]
        ]:
            insn = self._lift(word)
            self.assertIn(insn.kind, ("op", "asm"))
            self.assertIn(expected, insn.code)

    def test_branches(self):
        self.assertEqual(self._lift(0x14000004).kind, "b")      # B +0x10
        self.assertEqual(self._lift(0x94000004).kind, "bl")     # BL +0x10
        self.assertEqual(self._lift(0xD61F0020).kind, "br")     # BR X1
        self.assertEqual(self._lift(0xD63F0020).kind, "blr")    # BLR X1
        self.assertEqual(self._lift(0xD65F03C0).kind, "ret")    # RET
        self.assertEqual(self._lift(0x54000080).kind, "bcond")  # B.EQ +0x10
        self.assertEqual(self._lift(0xB4000080).kind, "bcond")  # CBZ X0, +0x10
        self.assertEqual(self._lift(0xB5000080).kind, "bcond")  # CBNZ X0, +0x10
        self.assertEqual(self._lift(0x36000080).kind, "bcond")  # TBZ W0, #0, +0x10
        self.assertEqual(self._lift(0x37000080).kind, "bcond")  # TBNZ W0, #0, +0x10

    def test_simd_scalar_and_vector_fp(self):
        for word in [
            0x1E622820,  # FADD D0, D1, D2
            0x1E620820,  # FMUL D0, D1, D2
            0x1F420C20,  # FMADD D0, D1, D2, D3
            0x1E624020,  # FCVT S0, D1
            0x1E622020,  # FCMP D1, D2
            0x4E62D420,  # FADD V0.4S, V1.4S, V2.4S
        ]:
            insn = self._lift(word)
            self.assertIn(insn.kind, ("op", "asm"))

    def test_advsimd_integer_lane_ops(self):
        for word in [
            0x4EA28420,  # ADD V0.4S, V1.4S, V2.4S
            0x6EA28420,  # SUB V0.4S, V1.4S, V2.4S
            0x4EA29C20,  # MUL V0.4S, V1.4S, V2.4S
            0x4EA29420,  # MLA V0.4S, V1.4S, V2.4S
            0x4F245420,  # SHL V0.4S, V1.4S, #4
            0x4F240420,  # SSHR V0.4S, V1.4S, #28
            0x6F240420,  # USHR V0.4S, V1.4S, #28
            0x4E020020,  # TBL V0.16B, {V1.16B}, V2.16B
            0x4E023820,  # ZIP1 V0.16B, V1.16B, V2.16B
            0x4E021820,  # UZP1 V0.16B, V1.16B, V2.16B
            0x4E022820,  # TRN1 V0.16B, V1.16B, V2.16B
            0x4E040C20,  # DUP V0.4S, W1
            0x4E041C20,  # INS V0.S[0], W1
            0x4E043C20,  # UMOV X0, V1.D[0]
        ]:
            insn = self._lift(word)
            self.assertIn(insn.kind, ("op", "asm"))

    def test_crc32_and_crypto(self):
        for word in [
            0x1AC24020,  # CRC32B W0, W1, W2
            0x1AC24420,  # CRC32H W0, W1, W2
            0x1AC24820,  # CRC32W W0, W1, W2
            0x9AC24C20,  # CRC32X W0, W1, X2
            0x1AC25020,  # CRC32CB W0, W1, W2
            0x1AC25420,  # CRC32CH W0, W1, W2
            0x1AC25820,  # CRC32CW W0, W1, W2
            0x9AC25C20,  # CRC32CX W0, W1, X2
            0x4E284820,  # AESE V0.16B, V1.16B
            0x4E285820,  # AESD V0.16B, V1.16B
            0x4E286820,  # AESMC V0.16B, V1.16B
            0x4E287820,  # AESIMC V0.16B, V1.16B
            0x5E280820,  # SHA1H S0, S1
            0x5E024020,  # SHA256H Q0, Q1, V2.4S
        ]:
            insn = self._lift(word)
            self.assertIn(insn.kind, ("op", "asm"))

    def test_unicorn_optional_guard(self):
        # Verify HAS_UNICORN is a bool and if available, Unicorn can be instantiated
        self.assertIsInstance(HAS_UNICORN, bool)
        if HAS_UNICORN:
            mu = unicorn.Uc(unicorn.UC_ARCH_ARM64, unicorn.UC_MODE_ARM)
            self.assertIsNotNone(mu)


if __name__ == "__main__":
    unittest.main()
