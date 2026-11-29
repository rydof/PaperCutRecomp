"""Synthetic NSO parser behavior and malformed-input bounds tests."""

import struct
import tempfile
import unittest
from pathlib import Path

from tests.fixtures.nso_builder import make_nso_bytes, write_nso

try:
    from tools.nso import Nso, NsoError, header
except ModuleNotFoundError:
    Nso = NsoError = header = None


class NsoParserTests(unittest.TestCase):
    def require_parser(self):
        if Nso is None:
            self.fail("tools.nso parser is not implemented")

    def write_bytes(self, data, name="fixture.nso"):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        path = Path(temp.name) / name
        path.write_bytes(data)
        return path

    def test_parses_segments_build_id_symbols_and_relocations(self):
        self.require_parser()
        path = self.write_bytes(make_nso_bytes())

        info = header(path)
        module = Nso(path)

        self.assertEqual(info["build_id"], "0123456789abcdef")
        self.assertEqual(info["text"], (0, 0x1000))
        self.assertEqual(info["rodata"], (0x1000, 0x1000))
        self.assertEqual(info["data"], (0x2000, 0x3000))
        self.assertEqual(info["bss"], 0x100)
        self.assertEqual(module.size, 0x6000)
        self.assertEqual(module.bss_size, 0x100)
        self.assertEqual(module.exports()[0][0], "guest_export")
        self.assertEqual(module.imports()[0][0], "host_import")
        self.assertEqual(module.relocs[0], (0x3000, 1025, 2, 7))

    def test_rejects_truncated_header_with_path_in_error(self):
        self.require_parser()
        path = self.write_bytes(b"NSO0" + bytes(12))

        with self.assertRaises(NsoError) as raised:
            header(path)

        self.assertIn("fixture.nso", str(raised.exception))

    def test_rejects_wrong_magic(self):
        self.require_parser()
        data = bytearray(make_nso_bytes())
        data[:4] = b"NOPE"

        with self.assertRaises(NsoError):
            header(self.write_bytes(data))

    def test_rejects_segment_past_eof(self):
        self.require_parser()
        data = bytearray(make_nso_bytes())
        struct.pack_into("<I", data, 0x10, len(data) + 32)

        with self.assertRaises(NsoError):
            Nso(self.write_bytes(data))

    def test_rejects_overlapping_memory_segments(self):
        self.require_parser()
        data = bytearray(make_nso_bytes())
        struct.pack_into("<I", data, 0x24, 0)

        with self.assertRaises(NsoError) as raised:
            Nso(self.write_bytes(data))

        self.assertIn("overlap", str(raised.exception))

    def test_rejects_invalid_compressed_segment(self):
        self.require_parser()
        data = make_nso_bytes(compressed_text=True)

        with self.assertRaises(NsoError):
            Nso(self.write_bytes(data))

    def test_rejects_mod0_outside_image(self):
        self.require_parser()
        with self.assertRaises(NsoError):
            Nso(self.write_bytes(make_nso_bytes(bad_mod0=True)))

    def test_rejects_dynamic_table_without_terminator(self):
        self.require_parser()
        with self.assertRaises(NsoError):
            Nso(self.write_bytes(make_nso_bytes(no_dynamic_terminator=True, bss_size=0)))

    def test_rejects_out_of_range_symbol_table(self):
        self.require_parser()
        with self.assertRaises(NsoError):
            Nso(self.write_bytes(make_nso_bytes(bad_symtab=True)))

    def test_rejects_out_of_range_string_table(self):
        self.require_parser()
        with self.assertRaises(NsoError):
            Nso(self.write_bytes(make_nso_bytes(bad_strtab=True)))

    def test_rejects_out_of_range_relocation_table(self):
        self.require_parser()
        with self.assertRaises(NsoError):
            Nso(self.write_bytes(make_nso_bytes(bad_rela=True)))


if __name__ == "__main__":
    unittest.main()
