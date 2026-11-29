"""Synthetic dynamic-import classification and deterministic CLI tests."""

import json
import tempfile
import unittest
from pathlib import Path

try:
    from tools.imports import ImportReport, format_text, main, scan
except ModuleNotFoundError:
    ImportReport = format_text = main = scan = None


class FakeModule:
    def __init__(self, name, imports=(), exports=()):
        self.name = name
        self._imports = [(symbol, 0x22 if weak else 0x12, 0, 0, 0) for symbol, weak in imports]
        self._exports = [(symbol, 0x12, 1, 0, 0) for symbol in exports]

    def imports(self):
        return self._imports

    def exports(self):
        return self._exports


class ImportTests(unittest.TestCase):
    def require_imports(self):
        if scan is None:
            self.fail("tools.imports scanner is not implemented")

    def test_classifies_guest_hle_weak_and_unresolved_imports(self):
        self.require_imports()
        modules = {
            "main": FakeModule("main", (("guest_only", 0), ("hle_only", 0), ("missing", 0), ("weak_only", 1)), ("main_export",)),
            "sdk": FakeModule("sdk", (("guest_only", 0), ("shared", 0)), ("guest_only", "duplicate")),
            "subsdk0": FakeModule("subsdk0", (("shared", 0),), ("duplicate",)),
        }

        report = scan(modules, {"hle_only"})

        self.assertEqual(report.by_module["main"]["guest"], ["guest_only"])
        self.assertEqual(report.by_module["main"]["hle"], ["hle_only"])
        self.assertEqual(report.by_module["main"]["weak"], ["weak_only"])
        self.assertEqual(report.by_module["main"]["unresolved"], ["missing"])
        self.assertEqual(report.duplicate_exports, ["duplicate"])

    def test_shared_import_is_reported_in_each_module_but_once_in_totals(self):
        self.require_imports()
        modules = {
            "main": FakeModule("main", (("shared", 0),)),
            "sdk": FakeModule("sdk", (), ("shared",)),
        }

        report = scan(modules, set())

        self.assertEqual(report.by_module["main"]["guest"], ["shared"])
        self.assertEqual(report.total["guest"], 1)

    def test_json_output_is_deterministic_and_parseable(self):
        self.require_imports()
        modules = {"sdk": FakeModule("sdk", (("missing", 0),), ())}
        report = scan(modules, set())

        first = report.json()
        second = report.json()

        self.assertEqual(first, second)
        parsed = json.loads(first)
        self.assertEqual(parsed["total"], {"guest": 0, "hle": 0, "weak": 0, "unresolved": 1})

    def test_cli_missing_exefs_returns_nonzero(self):
        self.require_imports()
        with tempfile.TemporaryDirectory() as temp:
            missing = Path(temp) / "missing"
            self.assertEqual(main([str(missing), "--json"]), 1)

    def test_text_output_is_sorted_and_readable(self):
        self.require_imports()
        report = scan({"sdk": FakeModule("sdk", (("missing", 0),), ())}, set())

        text = format_text(report)

        self.assertIn("sdk: guest=0 hle=0 weak=0 unresolved=1", text)
        self.assertIn("total: guest=0 hle=0 unresolved=1 weak=0", text)


if __name__ == "__main__":
    unittest.main()
