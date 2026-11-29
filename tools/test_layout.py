"""Version-aware guest module layout tests using header-only synthetic NSOs."""

import tempfile
import unittest
from pathlib import Path

from tests.fixtures.nso_builder import write_header

try:
    from tools.layout import (
        LayoutError,
        MODULES_HI,
        MODULES_LO,
        checked,
        image_size,
        compute,
        problems,
        write,
    )
except ModuleNotFoundError:
    LayoutError = None
    MODULES_HI = MODULES_LO = checked = compute = image_size = problems = write = None


MAIN_ID = bytes.fromhex("93a98177f8bc854f") + bytes(24)
MODULE_NAMES = ("main", "subsdk0", "subsdk1", "subsdk2", "subsdk3", "subsdk4", "sdk")


def module_id(i):
    return i.to_bytes(8, "big") + bytes(24)


def put_module(root, name, size, build_id):
    write_header(root / name, build_id=build_id, sizes=(0x1000, 0x1000, size - 0x2000), bss=0)


class LayoutTests(unittest.TestCase):
    def require_layout(self):
        if compute is None:
            self.fail("tools.layout is not implemented")

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.exefs = Path(self.temp.name) / "exefs"
        self.exefs.mkdir()
        sizes = (0x3000, 0x2000, 0x2000, 0x2000, 0x3000, 0x2000, 0x4000)
        for i, (name, size) in enumerate(zip(MODULE_NAMES, sizes)):
            put_module(self.exefs, name, size, MAIN_ID if name == "main" else module_id(i + 1))

    def test_computes_base_addresses_in_switch_load_order(self):
        self.require_layout()
        layout = compute(self.exefs)
        sizes = (0x3000, 0x2000, 0x2000, 0x2000, 0x3000, 0x2000, 0x4000)
        expected = []
        base = 0x7000000000
        for name, size in zip(MODULE_NAMES, sizes):
            info = __import__("tools.nso", fromlist=["header"]).header(self.exefs / name)
            expected.append((name, base, size, info["build_id"]))
            base += size

        self.assertEqual(layout, expected)
        self.assertEqual(problems(layout), [])
        self.assertEqual(layout[0][1], 0x7000000000)
        self.assertEqual(layout[0][3], "93a98177f8bc854f")

    def test_requires_all_known_base_game_subsdk_modules(self):
        self.require_layout()
        (self.exefs / "subsdk4").unlink()

        with self.assertRaises(LayoutError) as raised:
            checked(self.exefs)

        self.assertIn("subsdk4", str(raised.exception))

    def test_rejects_an_unexpected_subsdk_for_known_main_id(self):
        self.require_layout()
        put_module(self.exefs, "subsdk5", 0x2000, module_id(99))

        with self.assertRaises(LayoutError) as raised:
            checked(self.exefs)

        self.assertIn("subsdk5", str(raised.exception))

    def test_requires_main_and_sdk(self):
        self.require_layout()
        (self.exefs / "main").unlink()

        with self.assertRaises(LayoutError) as raised:
            checked(self.exefs)

        self.assertIn("no main module", str(raised.exception))

    def test_reports_unknown_main_build_id(self):
        self.require_layout()
        put_module(self.exefs, "main", 0x3000, module_id(42))

        self.assertTrue(any("unknown main build id" in item for item in problems(compute(self.exefs))))

    def test_rejects_layout_past_module_address_limit(self):
        self.require_layout()
        huge = MODULES_HI - MODULES_LO + 0x1000
        put_module(self.exefs, "main", huge, MAIN_ID)

        with self.assertRaises(LayoutError) as raised:
            checked(self.exefs)

        self.assertIn("past", str(raised.exception))

    def test_writes_only_layout_files_under_requested_output(self):
        self.require_layout()
        layout = checked(self.exefs)
        out = Path(self.temp.name) / "generated"

        write(layout, out)

        self.assertEqual(sorted(p.name for p in out.iterdir()), ["layout.c", "layout.txt"])
        self.assertIn("main 0x7000000000 0x3000 93a98177f8bc854f", (out / "layout.txt").read_text())
        self.assertIn('"subsdk4"', (out / "layout.c").read_text())


if __name__ == "__main__":
    unittest.main()
