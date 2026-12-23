import tempfile
import unittest
from pathlib import Path

from tools.status_bars import (
    parse_status_progress,
    sync_progress,
    weighted_mean,
    write_progress_svg,
)


SAMPLE_STATUS = """### Tooling (75%)

| State | Part | Progress | Weight | Meaning |
|---|---|---|---|---|
| ✅ | parser | ![100%](media/progress/100.svg) | x3 | done |
| 🔧 | generator | ![50%](media/progress/50.svg) | x1 | partial |

### Runtime (25%)

| State | Part | Progress | Weight | Meaning |
|---|---|---|---|---|
| 🗺️ | boot | ![0%](media/progress/0.svg) | x1 | pending |
"""


class StatusBarTests(unittest.TestCase):
    def test_zero_progress_stays_zero(self):
        self.assertEqual(weighted_mean([(0, 3), (0, 2)]), 0)

    def test_weighted_mean_is_exact_integer_rounding(self):
        self.assertEqual(weighted_mean([(100, 3), (0, 1)]), 75)

    def test_svg_is_written_deterministically_with_paper_workbench_style(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "0.svg"
            write_progress_svg(path, 50)
            first = path.read_text(encoding="utf-8")
            write_progress_svg(path, 50)
            self.assertEqual(path.read_text(encoding="utf-8"), first)
            self.assertIn("#f3ead8", first)
            self.assertIn("#29251f", first)
            self.assertIn("#c45b42", first)

    def test_status_aggregates_parts_and_area_shares(self):
        areas, overall, detail_values = parse_status_progress(SAMPLE_STATUS)
        self.assertEqual(areas, {"Tooling": 87, "Runtime": 0})
        self.assertEqual(overall, 65)
        self.assertEqual(detail_values, {0, 50, 100})

    def test_status_rejects_missing_progress_areas_with_line_context(self):
        with self.assertRaisesRegex(ValueError, r"line 1: no progress areas"):
            parse_status_progress("No progress table here\n")

    def test_status_rejects_malformed_area_heading(self):
        with self.assertRaisesRegex(ValueError, r"line 1: malformed progress area heading"):
            parse_status_progress("### Tooling 100%\n")

    def test_status_rejects_duplicate_area_names(self):
        invalid = SAMPLE_STATUS.replace("Runtime (25%)", "Tooling (25%)")
        with self.assertRaisesRegex(ValueError, r"line 8: duplicate progress area 'Tooling'"):
            parse_status_progress(invalid)

    def test_status_rejects_area_without_progress_rows(self):
        with self.assertRaisesRegex(ValueError, r"line 1: area 'Tooling' has no progress rows"):
            parse_status_progress("### Tooling (100%)\n")

    def test_status_rejects_area_shares_that_do_not_total_100(self):
        invalid = SAMPLE_STATUS.replace("Tooling (75%)", "Tooling (70%)")
        with self.assertRaisesRegex(ValueError, "area shares must sum to 100"):
            parse_status_progress(invalid)

    def test_status_rejects_detail_row_missing_progress_image(self):
        invalid = SAMPLE_STATUS.replace(
            "![50%](media/progress/50.svg)", "progress missing"
        )
        with self.assertRaisesRegex(ValueError, r"line 6: malformed progress row"):
            parse_status_progress(invalid)

    def test_status_rejects_progress_path_that_disagrees_with_percentage(self):
        invalid = SAMPLE_STATUS.replace(
            "![100%](media/progress/100.svg)", "![100%](media/progress/99.svg)"
        )
        with self.assertRaisesRegex(
            ValueError, r"line 5: progress image path does not match percentage"
        ):
            parse_status_progress(invalid)

    def test_status_rejects_out_of_range_percentages(self):
        invalid = SAMPLE_STATUS.replace(
            "![100%](media/progress/100.svg)", "![101%](media/progress/101.svg)"
        )
        with self.assertRaisesRegex(ValueError, r"line 5: percentage must be between 0 and 100"):
            parse_status_progress(invalid)

    def test_weighted_mean_rejects_non_positive_weights(self):
        with self.assertRaisesRegex(ValueError, "weight must be positive"):
            weighted_mean([(50, 0)])

    def test_weighted_mean_rejects_out_of_range_values(self):
        with self.assertRaisesRegex(ValueError, "percentage must be between 0 and 100"):
            weighted_mean([(101, 1)])

    def test_check_reports_missing_and_stale_svg_without_writing(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            status_path = root / "STATUS.md"
            output_dir = root / "progress"
            status_path.write_text(SAMPLE_STATUS, encoding="utf-8")

            missing = sync_progress(status_path, output_dir, check=True)
            self.assertIn(output_dir / "overall.svg", missing)
            self.assertFalse(output_dir.exists())

            self.assertEqual(sync_progress(status_path, output_dir), [])
            target = output_dir / "overall.svg"
            original = target.read_text(encoding="utf-8")
            target.write_text("stale", encoding="utf-8")
            stale = sync_progress(status_path, output_dir, check=True)
            self.assertIn(target, stale)
            self.assertEqual(target.read_text(encoding="utf-8"), "stale")
            self.assertNotEqual(original, target.read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
