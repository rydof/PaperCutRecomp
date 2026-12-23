"""How the test runner turns a suite entry into a compiler command (scripts/run_tests.py)."""

import importlib.util
import sys
import unittest
from pathlib import Path
from unittest import mock

_SPEC = importlib.util.spec_from_file_location(
    "run_tests", Path(__file__).resolve().parent.parent / "scripts" / "run_tests.py"
)
run_tests = importlib.util.module_from_spec(_SPEC)
sys.modules["run_tests"] = run_tests  # (its dataclasses look themselves up)
_SPEC.loader.exec_module(run_tests)

ENTRY = {"name": "t", "sources": ["t.c"], "cflags": ["-O2"], "pkg_libs": ["shaderc"], "ldflags": ["-lm"]}


def command(machine="x86_64", libs=()):
    with mock.patch.object(run_tests.platform, "machine", return_value=machine), mock.patch.object(
        run_tests, "_pkg_config", return_value=tuple(libs)
    ):
        return run_tests._build_compile_cmd(ENTRY, Path("out"))[1]


class CompileCommand(unittest.TestCase):
    def test_x86_builds_use_the_baseline_of_the_real_build(self):
        # (16-byte atomics need cmpxchg16b, else they call libatomic, which the tests don't link)
        for machine in ("x86_64", "AMD64"):
            self.assertIn("-march=x86-64-v2", command(machine))

    def test_other_machines_get_no_x86_flag(self):
        self.assertFalse([a for a in command("arm64") if a.startswith("-march")])

    def test_shaderc_comes_from_pkg_config(self):
        cmd = command(libs=["-L/opt/lib", "-lshaderc"])
        self.assertIn("-lshaderc", cmd)
        self.assertNotIn("-lshaderc_shared", cmd)

    def test_shaderc_falls_back_to_the_shared_library(self):
        self.assertIn("-lshaderc_shared", command())



class CompileErrorSummary(unittest.TestCase):
    def test_apple_link_error_names_the_symbols(self):
        out = """a.c:5:11: warning: unused variable 'x' [-Wunused-variable]
Undefined symbols for architecture arm64:
  "_foo", referenced from:
      _main in a-123.o
  "_bar", referenced from:
      _main in a-123.o
ld: symbol(s) not found for architecture arm64"""
        self.assertEqual(run_tests._extract_compile_error(out, ["a.c"]), ("a.c:1", "undefined symbols: _foo, _bar"))

    def test_elf_link_error_names_the_symbols(self):
        out = "/usr/bin/ld: a.o: in function `main':\na.c:(.text+0x5): undefined reference to `foo'"
        self.assertEqual(run_tests._extract_compile_error(out, ["a.c"]), ("a.c:1", "undefined symbols: foo"))


if __name__ == "__main__":
    unittest.main()
