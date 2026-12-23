"""End-to-end probe tests: clean exit, deliberate fault, timeout, hang, determinism, build failure."""
from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipIf(os.name == "nt", "the probe controls the game through POSIX process groups")
class ProbeEndToEndTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        subprocess.run(["make", "probe-scenarios"], cwd=ROOT, check=True, capture_output=True)

    def run_probe(self, scenario: str, *, seconds: str = "3", **flags: str) -> dict:
        with tempfile.TemporaryDirectory() as tmp:
            cmd = [
                sys.executable, str(ROOT / "probe.py"), "--scenario", scenario,
                "--no-build", "--seconds", seconds, "--out-dir", tmp,
            ]
            for key, value in flags.items():
                cmd += ["--" + key.replace("_", "-"), value]
            proc = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, timeout=30)
            self.assertEqual(proc.returncode, 0, proc.stderr)
            self.assertLessEqual(len(proc.stdout.splitlines()), 200)
            report = json.loads(proc.stdout)  # stdout is one JSON object, nothing else
            saved = list(Path(tmp).glob("*.json"))
            self.assertEqual(len(saved), 1)
            self.assertEqual(json.loads(saved[0].read_text()), report)
            return report

    def test_clean_exit_has_full_report_shape(self):
        report = self.run_probe("clean")
        self.assertEqual(report["exit_reason"], "CLEAN_EXIT")
        self.assertIsNone(report["fault"])
        self.assertEqual(report["last_ipc"]["service"], "vi:")
        self.assertNotEqual(report["last_guest_pc"]["addr"], "0x0")
        self.assertEqual(report["progress"]["deepest_stage"], "first_present")
        self.assertLessEqual(len(report["last_events"]), 50)
        self.assertEqual(len(report["fingerprint"]), 12)

    def test_deliberate_unimplemented_service_fault_is_visible(self):
        report = self.run_probe("fault")
        self.assertEqual(report["exit_reason"], "GUEST_FAULT")
        self.assertEqual(report["last_ipc"]["service"], "nnvo:")
        self.assertEqual(report["fault"]["type"], "unimplemented service")
        self.assertNotEqual(report["fault"]["address"], "0x0")
        self.assertEqual(report["fault"]["registers"]["x0"], "0x11")
        self.assertIn("nnvo:", report["progress"]["distinct_unimplemented"])

    def test_timeout_is_reported_from_outside_the_process(self):
        report = self.run_probe("timeout", seconds="1")
        self.assertEqual(report["exit_reason"], "TIMEOUT")
        self.assertGreaterEqual(report["duration_s"], 1.0)
        self.assertTrue(report["last_events"])

    def test_hang_suspected_uses_heartbeat_stall(self):
        report = self.run_probe("hang", seconds="10", hang_after="0.5")
        self.assertEqual(report["exit_reason"], "HANG_SUSPECTED")
        self.assertLess(report["duration_s"], 5.0)

    def test_two_consecutive_runs_are_identical_except_duration(self):
        a = self.run_probe("clean")
        b = self.run_probe("clean")
        for report in (a, b):
            report.pop("duration_s")
        self.assertEqual(a, b)

    def test_build_failure_reports_first_20_error_lines(self):
        with tempfile.TemporaryDirectory() as tmp:
            script = Path(tmp) / "fail_build.sh"
            script.write_text("#!/bin/sh\nfor i in $(seq 1 25); do echo \"error line $i\" >&2; done\nexit 1\n")
            script.chmod(0o755)
            proc = subprocess.run(
                [sys.executable, str(ROOT / "probe.py"), "--build-command", str(script), "--out-dir", tmp],
                cwd=ROOT, capture_output=True, text=True, timeout=30,
            )
            report = json.loads(proc.stdout)
            self.assertEqual(report["exit_reason"], "BUILD_FAILED")
            self.assertEqual(len(report["fault"]["code_context"].splitlines()), 20)
            self.assertIn("error line 1", report["fault"]["code_context"])
            self.assertNotIn("error line 21", report["fault"]["code_context"])


if __name__ == "__main__":
    unittest.main()
