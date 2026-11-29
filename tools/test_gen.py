import tempfile
import unittest
from pathlib import Path

from tools.gen import safe_output_dir, write_layout_outputs


class GeneratorTests(unittest.TestCase):
    def test_rejects_output_inside_extracted(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            exefs = root / "extracted" / "exefs"
            exefs.mkdir(parents=True)
            unsafe = exefs / "generated"
            with self.assertRaises(ValueError):
                safe_output_dir(exefs, unsafe)

    def test_writes_layout_and_tables_to_empty_output(self):
        with tempfile.TemporaryDirectory() as temp:
            out = Path(temp) / "generated"
            modules = [("main", 0x7000000000, 0x3000, "93a98177f8bc854f")]
            write_layout_outputs(modules, out)
            self.assertTrue((out / "layout.txt").is_file())
            self.assertTrue((out / "layout.c").is_file())


if __name__ == "__main__":
    unittest.main()
