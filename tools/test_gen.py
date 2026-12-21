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

    def test_module_patches_for_snipperclips_v100(self):
        from tools import patches

        sdk = patches.module_patches("sdk", "e8486fb9dff8295a557e6039", 0x70025c2000)
        self.assertIn(0x7002635db8, sdk)
        self.assertEqual(sdk[0x7002635db8](None, 0x7002635db8), "    return;\n")

        sub3 = patches.module_patches("subsdk3", "8afe48042b1ba5cf62586413", 0x70023e6000)
        self.assertIn(0x700241f7c8, sub3)
        self.assertIn(0x7002475ddc, sub3)
        self.assertEqual(sub3[0x700241f7c8](None, 0x700241f7c8), "    c->x[20] = 0;\n")
        self.assertIn("0x68) = 9;", sub3[0x7002475ddc](None, 0x7002475ddc))

        self.assertEqual(patches.module_patches("sdk", "0000000000000000", 0x70025c2000), {})
        self.assertEqual(patches.module_patches("other", "e8486fb9dff8295a", 0x7000000000), {})


if __name__ == "__main__":
    unittest.main()
