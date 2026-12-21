import contextlib
import io
import tempfile
import unittest
from pathlib import Path

from tools.gen import emit_progress, progress_line, safe_output_dir
from tools.layout import write


class GeneratorTests(unittest.TestCase):
    def test_rejects_output_inside_extracted_and_save_paths(self):
        with tempfile.TemporaryDirectory() as temp:
            repo = Path(temp)
            exefs = repo / "extracted" / "exefs"
            exefs.mkdir(parents=True)
            for unsafe in (
                exefs,
                exefs / "generated",
                exefs.parent,
                exefs.parent / "romfs",
                repo / "save" / "slot",
            ):
                with self.subTest(path=unsafe):
                    with self.assertRaises(ValueError):
                        safe_output_dir(exefs, unsafe)

    def test_allows_output_outside_user_data_directories(self):
        with tempfile.TemporaryDirectory() as temp:
            repo = Path(temp)
            exefs = repo / "extracted" / "exefs"
            exefs.mkdir(parents=True)
            out = repo / "generated"
            self.assertEqual(safe_output_dir(exefs, out), out.resolve())

    def test_progress_line_format(self):
        self.assertEqual(
            progress_line("generate", 12, 100, "main: 12/100 functions"),
            "@@PAPERCUT-PROGRESS generate 12 100 main: 12/100 functions",
        )
        self.assertEqual(
            progress_line("done", 1, 1, ""),
            "@@PAPERCUT-PROGRESS done 1 1 ",
        )

    def test_emit_progress_writes_protocol_line_to_stderr(self):
        buf = io.StringIO()
        with contextlib.redirect_stderr(buf):
            emit_progress("generate", 123, 1000, "main: 123/456 functions")
        self.assertEqual(
            buf.getvalue(),
            "@@PAPERCUT-PROGRESS generate 123 1000 main: 123/456 functions\n",
        )

    def test_writes_synthetic_layout_and_module_tables(self):
        with tempfile.TemporaryDirectory() as temp:
            out = Path(temp) / "generated"
            modules = [
                ("main", 0x7000000000, 0x3000, "93a98177f8bc854f"),
                ("sdk", 0x7000003000, 0x1000, "synthetic-sdk-build"),
            ]
            write(modules, out)
            layout_text = (out / "layout.txt").read_text()
            layout_c = (out / "layout.c").read_text()
            self.assertIn("main 0x7000000000 0x3000", layout_text)
            self.assertIn("const PcGameModule pcgame_modules[]", layout_c)
            self.assertIn("main_fn_addrs, main_fn_ptrs, &main_fn_count", layout_c)
            self.assertIn("const size_t pcgame_module_count", layout_c)


if __name__ == "__main__":
    unittest.main()
