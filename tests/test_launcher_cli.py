import os
import subprocess
import unittest


class TestLauncherCLI(unittest.TestCase):
    BIN = os.path.join("build", "papercut")

    def test_probe_skips_launcher(self):
        env = os.environ.copy()
        env["PAPERCUT_NVN_UI"] = "1"
        res = subprocess.run(
            [self.BIN, "--probe"],
            env=env,
            capture_output=True,
            text=True,
            timeout=5,
        )
        self.assertEqual(res.returncode, 0)
        self.assertIn("papercut --probe: layout-only mode", res.stdout)

    def test_play_and_no_launcher_flags_skip_launcher(self):
        # With an invalid root, if launcher is skipped it immediately fails on gamelib/romfs
        # rather than opening a GUI window and timing out.
        for flag in ("--play", "--no-launcher"):
            env = os.environ.copy()
            env["PAPERCUT_NVN_UI"] = "1"
            res = subprocess.run(
                [self.BIN, flag, "/nonexistent_papercut_root"],
                env=env,
                capture_output=True,
                text=True,
                timeout=5,
            )
            self.assertNotEqual(res.returncode, 0)


if __name__ == "__main__":
    unittest.main()
