import unittest

from tools.lifter import Unsupported, lift_instruction


class Cpu:
    def __init__(self):
        self.x = [0] * 32
        self.x[31] = 0
        self.nzcv = 0
        self.v = [0] * 32
        self.sp = 0


class LiftTests(unittest.TestCase):
    def test_add_immediate_updates_destination(self):
        cpu = Cpu()
        cpu.x[1] = 7
        out = lift_instruction(0x91002021, 0x1000, cpu)
        self.assertEqual(out["kind"], "add_imm")
        self.assertEqual(out["rd"], 1)
        self.assertEqual(out["rn"], 1)
        self.assertEqual(out["imm"], 8)

    def test_unsupported_names_address_and_word(self):
        with self.assertRaises(Unsupported) as raised:
            lift_instruction(0xFFFFFFFF, 0x7040001234, Cpu())
        self.assertIn("0x7040001234", str(raised.exception))
        self.assertIn("ffffffff", str(raised.exception))


if __name__ == "__main__":
    unittest.main()
