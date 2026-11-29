import tempfile
import unittest
from pathlib import Path

from tools.status_bars import weighted_mean, write_progress_svg


class StatusBarTests(unittest.TestCase):
    def test_zero_progress_stays_zero(self):
        self.assertEqual(weighted_mean([(0, 3), (0, 2)]), 0)

    def test_weighted_mean_is_exact_integer_rounding(self):
        self.assertEqual(weighted_mean([(100, 3), (0, 1)]), 75)

    def test_svg_is_written_deterministically(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "0.svg"
            write_progress_svg(path, 0)
            first = path.read_text()
            write_progress_svg(path, 0)
            self.assertEqual(path.read_text(), first)


if __name__ == "__main__":
    unittest.main()
