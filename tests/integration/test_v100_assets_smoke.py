"""Retail v1.0.0 asset smoke tests (strictly gated on SNIPPERCLIPS_V100_ROMFS)."""
from __future__ import annotations

import json
import os
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from typing import Optional

from tests.harness.py_harness import REPO_ROOT, pc_xfail
from tools import layout as layout_mod
from tools import probe as probe_mod

V100_ROMFS_RAW = os.environ.get("SNIPPERCLIPS_V100_ROMFS", "").strip()
HAS_V100_ROMFS = bool(V100_ROMFS_RAW)

_BOOT_PROBE_CACHE: dict[tuple[str, str, str], dict] = {}


def _git_common_root() -> Optional[Path]:
    try:
        proc = subprocess.run(
            ["git", "-C", str(REPO_ROOT), "rev-parse", "--git-common-dir"],
            capture_output=True,
            text=True,
            check=False,
        )
        if proc.returncode != 0:
            return None
        raw = proc.stdout.strip()
        if not raw:
            return None
        p = Path(raw)
        if not p.is_absolute():
            p = (REPO_ROOT / p).resolve()
        else:
            p = p.resolve()
        return p.parent
    except OSError:
        return None


def _resolve_build_artifact(env_var: str, filename: str) -> Optional[Path]:
    env_val = os.environ.get(env_var, "").strip()
    if env_val:
        p = Path(env_val)
        if p.is_file():
            return p
    local = REPO_ROOT / "build" / filename
    if local.is_file():
        return local
    common = _git_common_root()
    if common is not None:
        shared = common / "build" / filename
        if shared.is_file():
            return shared
    return None


def _resolve_exefs_dir(romfs_dir: Path) -> Optional[Path]:
    env_exefs = os.environ.get("SNIPPERCLIPS_V100_EXEFS", "").strip()
    if env_exefs:
        p = Path(env_exefs)
        return p if p.is_dir() else None
    sibling = romfs_dir.parent / "exefs"
    return sibling if sibling.is_dir() else None


def _run_headless_boot_once(romfs_dir: Path, exefs_dir: Path, papercut_bin: Path, pcgame_lib: Path) -> dict:
    key = (str(romfs_dir), str(exefs_dir), str(papercut_bin))
    if key in _BOOT_PROBE_CACHE:
        return _BOOT_PROBE_CACHE[key]

    with tempfile.TemporaryDirectory(prefix="pc_v100_boot_") as tmp:
        tmp_path = Path(tmp)
        if exefs_dir.parent == romfs_dir.parent and exefs_dir.name == "exefs" and romfs_dir.name == "romfs":
            game_root = romfs_dir.parent
        else:
            game_root = tmp_path / "root"
            game_root.mkdir()
            (game_root / "romfs").symlink_to(romfs_dir)
            (game_root / "exefs").symlink_to(exefs_dir)

        out_dir = tmp_path / "probe_out"
        cmd = [
            sys.executable,
            str(REPO_ROOT / "tools" / "probe.py"),
            str(game_root),
            "--binary",
            str(papercut_bin),
            "--no-build",
            "--seconds",
            "6",
            "--out-dir",
            str(out_dir),
        ]
        env = os.environ.copy()
        env["PAPERCUT_EPHEMERAL_SAVE"] = "1"
        env["PAPERCUT_DATA_ROOT"] = tmp
        env["PAPERCUT_GAME_LIB"] = str(pcgame_lib)
        env["TMPDIR"] = tmp
        proc = subprocess.run(
            cmd,
            cwd=REPO_ROOT,
            env=env,
            capture_output=True,
            text=True,
            timeout=30,
            check=False,
        )
        if proc.returncode != 0:
            raise AssertionError(f"probe.py failed ({proc.returncode}): {proc.stderr}")
        report = json.loads(proc.stdout)
        _BOOT_PROBE_CACHE[key] = report
        return report


@unittest.skipUnless(HAS_V100_ROMFS, "SNIPPERCLIPS_V100_ROMFS not set")
class TestV100AssetsSmoke(unittest.TestCase):
    def test_v100_romfs_structure_and_mount(self) -> None:
        romfs_dir = Path(V100_ROMFS_RAW)
        self.assertTrue(romfs_dir.is_dir(), f"RomFS dir missing: {romfs_dir}")

        data_dir = romfs_dir / "Data"
        self.assertTrue(data_dir.is_dir(), f"Unity Data/ directory missing in {romfs_dir}")
        self.assertTrue((data_dir / "globalgamemanagers").is_file())
        self.assertTrue(any(data_dir.glob("*.assets")), "Expected Unity .assets files in Data/")

        helper = REPO_ROOT / "build" / "test" / "integration" / "romfs_mount_smoke"
        if sys.platform.startswith("win"):
            helper = helper.with_suffix(".exe")
        self.assertTrue(helper.is_file(), f"romfs_mount_smoke helper missing: {helper}")

        proc = subprocess.run(
            [str(helper), str(romfs_dir)],
            cwd=REPO_ROOT,
            capture_output=True,
            text=True,
            timeout=30,
            check=False,
        )
        self.assertEqual(proc.returncode, 0, proc.stderr)
        info = json.loads(proc.stdout)
        self.assertGreater(info["size"], 100 * 1024 * 1024)
        self.assertEqual(info["header_magic"], 0x50)
        self.assertEqual(info["data_off"], 0x200)
        self.assertTrue(info["slices_ok"])

    def test_v100_exefs_layout_and_npdm(self) -> None:
        romfs_dir = Path(V100_ROMFS_RAW)
        exefs_dir = _resolve_exefs_dir(romfs_dir)
        if exefs_dir is None:
            self.skipTest("sibling exefs/ or SNIPPERCLIPS_V100_EXEFS not found")

        layout = layout_mod.checked(exefs_dir)
        self.assertEqual(len(layout), 7)
        main_entry = next(m for m in layout if m[0] == "main")
        main_build_id = main_entry[3][:16]
        self.assertEqual(main_build_id, "93a98177f8bc854f")
        self.assertEqual(layout_mod.GAME_VERSIONS.get(main_build_id), "1.0.0")

        npdm_path = exefs_dir / "main.npdm"
        self.assertTrue(npdm_path.is_file(), f"main.npdm missing in {exefs_dir}")
        npdm = npdm_path.read_bytes()
        self.assertGreaterEqual(len(npdm), 0x80)
        self.assertEqual(npdm[:4], b"META")
        aci0_off = struct.unpack_from("<I", npdm, 0x70)[0]
        self.assertLessEqual(aci0_off + 0x18, len(npdm))
        self.assertEqual(npdm[aci0_off : aci0_off + 4], b"ACI0")
        title_id = struct.unpack_from("<Q", npdm, aci0_off + 0x10)[0]
        self.assertEqual(f"{title_id:016X}", "01008E20047DC000")

    def _get_boot_report(self) -> dict:
        romfs_dir = Path(V100_ROMFS_RAW)
        exefs_dir = _resolve_exefs_dir(romfs_dir)
        if exefs_dir is None:
            self.skipTest("sibling exefs/ or SNIPPERCLIPS_V100_EXEFS not found")

        exe_name = "papercut.exe" if sys.platform.startswith("win") else "papercut"
        lib_name = (
            "pcgame.dll"
            if sys.platform.startswith("win")
            else ("pcgame.dylib" if sys.platform == "darwin" else "pcgame.so")
        )
        papercut_bin = _resolve_build_artifact("PAPERCUT_BIN", exe_name)
        pcgame_lib = _resolve_build_artifact("PAPERCUT_GAME_LIB", lib_name)
        if papercut_bin is None or pcgame_lib is None:
            self.skipTest("papercut or pcgame shared library not built")
        return _run_headless_boot_once(romfs_dir, exefs_dir, papercut_bin, pcgame_lib)

    def test_v100_headless_boot_smoke(self) -> None:
        report = self._get_boot_report()
        self.assertIsNone(report["fault"])
        self.assertIn(report["exit_reason"], ("TIMEOUT", "CLEAN_EXIT"))
        deepest = report["progress"]["deepest_stage"]
        self.assertIn(deepest, probe_mod.MILESTONES)
        self.assertGreaterEqual(
            probe_mod.MILESTONES.index(deepest),
            probe_mod.MILESTONES.index("first_present"),
        )
        self.assertGreaterEqual(report["progress"]["ipc_calls"], 500)
        self.assertGreaterEqual(report["progress"]["distinct_functions"], 500)

        allowed_stubs = {"time:u", "nifm:u", "bsd:u"}
        observed_stubs = set(report["progress"]["distinct_unimplemented"])
        new_regressions = observed_stubs - allowed_stubs
        self.assertEqual(
            new_regressions,
            set(),
            f"unexpected unimplemented IPC stubs beyond baseline: {sorted(new_regressions)}",
        )

    @pc_xfail(
        "BUG-INT-002",
        "v1.0.0 boot still hits unimplemented IPC stubs time:u, nifm:u, bsd:u",
    )
    def test_v100_no_unimplemented_ipc_stubs(self) -> None:
        report = self._get_boot_report()
        self.assertEqual(report["progress"]["distinct_unimplemented"], [])


if __name__ == "__main__":
    unittest.main()
