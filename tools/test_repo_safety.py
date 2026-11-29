"""Repository ignore rules for player-owned and generated data."""

import subprocess
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


class RepositorySafetyTests(unittest.TestCase):
    def test_user_and_generated_data_paths_are_ignored(self):
        paths = (
            "extracted/exefs/main",
            "extracted/romfs/Data/resources.assets",
            "generated/main/main.c",
            "build/papercut",
            "save/slot",
            "keys/console.keys",
            "release.nsp",
            "release.xci",
        )

        for path in paths:
            with self.subTest(path=path):
                result = subprocess.run(
                    ["git", "check-ignore", "--no-index", "-q", "--", path],
                    cwd=ROOT,
                    check=False,
                )
                self.assertEqual(result.returncode, 0, f"{path} is not ignored")


if __name__ == "__main__":
    unittest.main()
