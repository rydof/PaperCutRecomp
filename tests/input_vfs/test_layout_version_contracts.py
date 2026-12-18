"""v1.0.0 layout & game version consistency contract tests."""
from __future__ import annotations

import re
import tempfile
import unittest
from pathlib import Path

from tests.fixtures.nso_builder import write_header
from tools import layout

REPO_ROOT = Path(__file__).resolve().parents[2]
GAME_VERSIONS_H = REPO_ROOT / "runtime" / "game_versions.h"

V100_BUILD_ID_HEX = "93a98177f8bc854f"
V100_BUILD_ID_BYTES = bytes.fromhex(V100_BUILD_ID_HEX) + bytes(24)
V100_MODULES = ("main", "subsdk0", "subsdk1", "subsdk2", "subsdk3", "subsdk4", "sdk")


def _parse_game_versions_h() -> list[tuple[str, str, bool, int, int]]:
    text = GAME_VERSIONS_H.read_text(encoding="utf-8")
    pattern = re.compile(r'X\("([^"]+)",\s*"([^"]+)",\s*(true|false),\s*(\d+),\s*(\d+)\)')
    entries = []
    for ver, bid, sup, nsub, extra in pattern.findall(text):
        entries.append((ver, bid, sup == "true", int(nsub), int(extra)))
    return entries


def _write_exefs(root: Path, main_id: bytes = V100_BUILD_ID_BYTES, modules=V100_MODULES) -> None:
    root.mkdir(parents=True, exist_ok=True)
    for idx, name in enumerate(modules):
        bid = main_id if name == "main" else ((idx + 1).to_bytes(8, "big") + bytes(24))
        write_header(root / name, build_id=bid, sizes=(0x1000, 0x1000, 0x1000), bss=0)


class LayoutVersionContractTests(unittest.TestCase):
    def test_layout_matches_runtime_game_versions_h(self) -> None:
        entries = _parse_game_versions_h()
        self.assertEqual(len(entries), 1, "expected 1 entry in runtime/game_versions.h")
        ver, bid, supported, nsub, extra = entries[0]
        self.assertEqual(ver, "1.0.0")
        self.assertEqual(bid, V100_BUILD_ID_HEX)
        self.assertTrue(supported)
        self.assertEqual(nsub, 5)
        self.assertEqual(extra, 0)

        self.assertEqual(layout.GAME_VERSIONS, {bid: ver})
        self.assertEqual(layout.GAME_SUBSDKS, {bid: [f"subsdk{i}" for i in range(nsub)]})

    def test_checked_rejects_synthetic_v110_plus_build_id(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            exefs = Path(tmp) / "exefs"
            plus_id = bytes.fromhex("1122334455667788") + bytes(24)
            _write_exefs(exefs, main_id=plus_id)

            with self.assertRaises(layout.LayoutError) as raised:
                layout.checked(exefs)

            msg = str(raised.exception)
            self.assertIn("unknown main build id", msg)
            self.assertIn("1122334455667788", msg)

    def test_checked_rejects_missing_subsdk4_and_extra_subsdk5(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            exefs_missing = Path(tmp) / "missing4"
            _write_exefs(exefs_missing, modules=("main", "subsdk0", "subsdk1", "subsdk2", "subsdk3", "sdk"))
            with self.assertRaises(layout.LayoutError) as r1:
                layout.checked(exefs_missing)
            self.assertIn("subsdk4", str(r1.exception))

            exefs_extra = Path(tmp) / "extra5"
            _write_exefs(exefs_extra, modules=V100_MODULES + ("subsdk5",))
            with self.assertRaises(layout.LayoutError) as r2:
                layout.checked(exefs_extra)
            self.assertIn("subsdk5", str(r2.exception))

    def test_c_source_emits_v100_pcgame_version(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            exefs = Path(tmp) / "exefs"
            _write_exefs(exefs)
            checked_layout = layout.checked(exefs)
            src = layout.c_source(checked_layout)
            self.assertIn('const char pcgame_version[] = "1.0.0";', src)


if __name__ == "__main__":
    unittest.main()
