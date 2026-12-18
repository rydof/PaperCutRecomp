"""End-to-end CLI and deterministic boot-probe integration tests."""
from __future__ import annotations

import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from typing import Optional

from tests.harness.py_harness import REPO_ROOT, pc_xfail
from tools import probe as probe_mod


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


def _resolve_papercut_bin() -> Optional[Path]:
    env_bin = os.environ.get("PAPERCUT_BIN", "").strip()
    if env_bin:
        p = Path(env_bin)
        if p.is_file():
            return p
    exe = "papercut.exe" if sys.platform.startswith("win") else "papercut"
    local = REPO_ROOT / "build" / exe
    if local.is_file():
        return local
    common = _git_common_root()
    if common is not None:
        shared = common / "build" / exe
        if shared.is_file():
            return shared
    return None


def _resolve_probe_scenario_bin() -> Optional[Path]:
    exe = "probe_scenario.exe" if sys.platform.startswith("win") else "probe_scenario"
    local = REPO_ROOT / "build" / "test" / exe
    if local.is_file():
        return local
    common = _git_common_root()
    if common is not None:
        shared = common / "build" / "test" / exe
        if shared.is_file():
            return shared
    return None


class TestPapercutCLI(unittest.TestCase):
    BIN: Optional[Path] = None

    @classmethod
    def setUpClass(cls) -> None:
        cls.BIN = _resolve_papercut_bin()

    def _require_bin(self) -> Path:
        if self.BIN is None:
            self.skipTest("papercut binary not built (set PAPERCUT_BIN or build/papercut)")
        return self.BIN

    def test_probe_layout_only_mode(self) -> None:
        bin_path = self._require_bin()
        env = os.environ.copy()
        env["PAPERCUT_NVN_UI"] = "1"
        res = subprocess.run(
            [str(bin_path), "--probe"],
            cwd=REPO_ROOT,
            env=env,
            capture_output=True,
            text=True,
            timeout=5,
            check=False,
        )
        self.assertEqual(res.returncode, 0, res.stderr)
        self.assertIn("papercut --probe: layout-only mode", res.stdout)
        self.assertIn("93a98177f8bc854f", res.stdout)

    def test_play_and_no_launcher_nonexistent_root_fail_fast(self) -> None:
        bin_path = self._require_bin()
        for flag in ("--play", "--no-launcher"):
            with self.subTest(flag=flag):
                with tempfile.TemporaryDirectory(prefix="pc_cli_") as tmp:
                    env = os.environ.copy()
                    env["PAPERCUT_NVN_UI"] = "1"
                    env["PAPERCUT_EPHEMERAL_SAVE"] = "1"
                    env["PAPERCUT_DATA_ROOT"] = tmp
                    env["SDL_VIDEODRIVER"] = "dummy"
                    env["TMPDIR"] = tmp
                    t0 = time.monotonic()
                    res = subprocess.run(
                        [str(bin_path), flag, "/nonexistent_papercut_root_e2e"],
                        cwd=REPO_ROOT,
                        env=env,
                        capture_output=True,
                        text=True,
                        timeout=5,
                        check=False,
                    )
                    elapsed = time.monotonic() - t0
                self.assertNotEqual(res.returncode, 0)
                self.assertLess(elapsed, 3.0)

    def test_bad_gamelib_env_fails_fast(self) -> None:
        bin_path = self._require_bin()
        with tempfile.TemporaryDirectory(prefix="pc_gamelib_") as tmp:
            env = os.environ.copy()
            env["PAPERCUT_NVN_UI"] = "1"
            env["PAPERCUT_EPHEMERAL_SAVE"] = "1"
            env["PAPERCUT_DATA_ROOT"] = tmp
            env["SDL_VIDEODRIVER"] = "dummy"
            env["PAPERCUT_GAME_LIB"] = "/nonexistent_papercut_gamelib_e2e.so"
            env["TMPDIR"] = tmp
            t0 = time.monotonic()
            res = subprocess.run(
                [str(bin_path), "--no-launcher", "/nonexistent_papercut_root_e2e"],
                cwd=REPO_ROOT,
                env=env,
                capture_output=True,
                text=True,
                timeout=5,
                check=False,
            )
            elapsed = time.monotonic() - t0
            log_file = Path(tmp) / "papercut.log"
            log_text = log_file.read_text(encoding="utf-8", errors="replace") if log_file.is_file() else ""
        self.assertNotEqual(res.returncode, 0)
        self.assertLess(elapsed, 3.0)
        combined = res.stderr + res.stdout + log_text
        self.assertIn("cannot load", combined)
        self.assertIn("/nonexistent_papercut_gamelib_e2e.so", combined)

    @pc_xfail(
        "BUG-INT-001",
        "main.c parses prio/stack_size from main.npdm but never populates g_program_id (svcGetInfo 18 stays 0)",
    )
    def test_main_populates_program_id_from_npdm(self) -> None:
        main_src = (REPO_ROOT / "runtime" / "main.c").read_text(encoding="utf-8")
        kernel_src = (REPO_ROOT / "runtime" / "kernel.c").read_text(encoding="utf-8")
        self.assertIn("case 18: v = g_program_id;", kernel_src)
        self.assertIn("npdm_path", main_src)
        self.assertIn("ACI0", main_src, "main.c must locate ACI0 section in main.npdm")
        self.assertRegex(
            main_src,
            re.compile(r"\bg_program_id\b"),
            "main.c must populate g_program_id from main.npdm ACI0",
        )


class TestProbeScenariosE2E(unittest.TestCase):
    _copied_local: Optional[Path] = None
    _created_dirs: list[Path] = []
    _probe_scenario: Optional[Path] = None

    @classmethod
    def setUpClass(cls) -> None:
        exe = "probe_scenario.exe" if sys.platform.startswith("win") else "probe_scenario"
        local = REPO_ROOT / "build" / "test" / exe
        resolved = _resolve_probe_scenario_bin()
        cls._probe_scenario = resolved
        if resolved is not None and not local.is_file():
            for parent in (REPO_ROOT / "build", REPO_ROOT / "build" / "test"):
                if not parent.exists():
                    parent.mkdir(parents=True, exist_ok=True)
                    cls._created_dirs.append(parent)
            shutil.copy2(resolved, local)
            cls._copied_local = local

    @classmethod
    def tearDownClass(cls) -> None:
        if cls._copied_local is not None and cls._copied_local.exists():
            cls._copied_local.unlink()
        for d in reversed(cls._created_dirs):
            try:
                d.rmdir()
            except OSError:
                pass

    def _run_scenario(self, scenario: str, *, seconds: str = "4", hang_after: Optional[str] = None) -> dict:
        if self._probe_scenario is None:
            self.skipTest("probe_scenario binary not found in build/test or git-common-root/build/test")
        with tempfile.TemporaryDirectory(prefix=f"pc_probe_{scenario}_") as tmp:
            cmd = [
                sys.executable,
                str(REPO_ROOT / "tools" / "probe.py"),
                "--scenario",
                scenario,
                "--no-build",
                "--seconds",
                seconds,
                "--out-dir",
                tmp,
            ]
            if hang_after is not None:
                cmd.extend(["--hang-after", hang_after])
            env = os.environ.copy()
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
            self.assertEqual(proc.returncode, 0, proc.stderr)
            report = json.loads(proc.stdout)
            self.assertEqual(set(report.keys()), set(probe_mod.REPORT_FIELDS))
            self.assertIn(report["exit_reason"], probe_mod.EXIT_REASONS)
            written = list(Path(tmp).glob("*.json"))
            self.assertEqual(len(written), 1)
            self.assertEqual(json.loads(written[0].read_text(encoding="utf-8")), report)
            return report

    def test_scenario_clean_contract(self) -> None:
        rep = self._run_scenario("clean")
        self.assertEqual(rep["exit_reason"], "CLEAN_EXIT")
        self.assertIsNone(rep["fault"])
        self.assertEqual(rep["progress"]["deepest_stage"], "first_present")

    def test_scenario_fault_contract(self) -> None:
        rep = self._run_scenario("fault")
        self.assertEqual(rep["exit_reason"], "GUEST_FAULT")
        self.assertIsNotNone(rep["fault"])
        self.assertEqual(rep["fault"]["type"], "unimplemented service")
        self.assertIn("nnvo:", rep["progress"]["distinct_unimplemented"])

    def test_scenario_timeout_contract(self) -> None:
        rep = self._run_scenario("timeout", seconds="1")
        self.assertEqual(rep["exit_reason"], "TIMEOUT")
        self.assertGreaterEqual(rep["duration_s"], 0.9)

    def test_scenario_hang_contract(self) -> None:
        rep = self._run_scenario("hang", seconds="8", hang_after="0.5")
        self.assertEqual(rep["exit_reason"], "HANG_SUSPECTED")
        self.assertLess(rep["duration_s"], 5.0)

    def test_deterministic_fingerprint_across_runs(self) -> None:
        clean_a = self._run_scenario("clean")
        clean_b = self._run_scenario("clean")
        fault_a = self._run_scenario("fault")
        fault_b = self._run_scenario("fault")

        self.assertEqual(clean_a["fingerprint"], clean_b["fingerprint"])
        self.assertEqual(fault_a["fingerprint"], fault_b["fingerprint"])
        self.assertNotEqual(clean_a["fingerprint"], fault_a["fingerprint"])

        clean_a.pop("duration_s")
        clean_b.pop("duration_s")
        self.assertEqual(clean_a, clean_b)


if __name__ == "__main__":
    unittest.main()
