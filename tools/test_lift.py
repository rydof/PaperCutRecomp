import unittest

from tools.lifter import Lifter, Unsupported


class LiftTests(unittest.TestCase):
    def setUp(self):
        self.lifter = Lifter(0x7000000000)

    def test_add_immediate_returns_generated_c_for_destination(self):
        insn = self.lifter.lift(0x91002021, 0x7000001000)
        self.assertEqual(insn.kind, "op")
        self.assertIn("c->x[1] =", insn.code)
        self.assertIn("c->x[1] + 0x8ull", insn.code)

    def test_unsupported_32_bit_logical_immediate_is_reported(self):
        with self.assertRaisesRegex(Unsupported, "logical imm N=1 32-bit"):
            self.lifter.lift(0x12400000, 0x7000001234)

    def test_unrecognized_instruction_emits_guest_trap_at_pc(self):
        insn = self.lifter.lift(0xE7FFDEFE, 0x7000001234)
        self.assertEqual(insn.kind, "trap")
        self.assertIn("rt_udf(c, 0x7000001234ull)", insn.code)


if __name__ == "__main__":
    unittest.main()
