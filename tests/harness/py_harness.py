"""Shared Python unittest harness emitting @@PC@@ structured test lines."""
from __future__ import annotations

import argparse
import contextlib
import fnmatch
import importlib
import inspect
import io
import os
import subprocess
import sys
import traceback
import unittest
from pathlib import Path
from typing import Iterable, Optional

REPO_ROOT = Path(__file__).resolve().parents[2]


def pc_xfail(bug_id: str, hint: str = ""):
    """Mark a unittest test method as an expected failure tied to a bug ID."""
    def decorator(func):
        func.__pc_xfail__ = (str(bug_id), str(hint))
        func.__unittest_expecting_failure__ = True
        return func

    return decorator


def _sanitize(text: str, limit: int = 220) -> str:
    cleaned = " ".join(str(text).replace("|", "/").splitlines()).strip()
    if len(cleaned) > limit:
        return cleaned[: limit - 3] + "..."
    return cleaned


def _rel_path(filename: str) -> str:
    try:
        return Path(filename).resolve().relative_to(REPO_ROOT).as_posix()
    except Exception:
        return Path(filename).name if filename else "<unknown>"


def _extract_location(tb, test: unittest.TestCase) -> str:
    if tb is not None:
        frames = traceback.extract_tb(tb)
        chosen = None
        for frame in reversed(frames):
            norm = frame.filename.replace("\\", "/")
            if "/unittest/" not in norm:
                chosen = frame
                break
        if chosen is None and frames:
            chosen = frames[-1]
        if chosen is not None:
            return f"{_rel_path(chosen.filename)}:{chosen.lineno}"
    return _method_location(test)


def _method_location(test: unittest.TestCase) -> str:
    method_name = getattr(test, "_testMethodName", None)
    if method_name:
        method = getattr(test, method_name, None)
        if method is not None:
            try:
                src_file = inspect.getsourcefile(method) or ""
                _, lineno = inspect.getsourcelines(method)
                return f"{_rel_path(src_file)}:{lineno}"
            except Exception:
                pass
    try:
        src_file = inspect.getsourcefile(type(test)) or ""
        _, lineno = inspect.getsourcelines(type(test))
        return f"{_rel_path(src_file)}:{lineno}"
    except Exception:
        return "<unknown>:0"


def _format_err(err, test: unittest.TestCase) -> tuple[str, str, str]:
    exc_type, exc_val, tb = err
    loc = _extract_location(tb, test)
    msg = str(exc_val).strip()
    method_name = getattr(test, "_testMethodName", test.id())
    if issubclass(exc_type, AssertionError):
        if " : " in msg:
            diff_part, hint_part = msg.split(" : ", 1)
            diff = _sanitize(diff_part)
            hint = _sanitize(hint_part)
        else:
            diff = _sanitize(msg) if msg else "AssertionError"
            hint = _sanitize(f"{method_name} assertion failed")
    else:
        name = exc_type.__name__
        diff = _sanitize(f"{name}: {msg}" if msg else name)
        hint = _sanitize(f"uncaught {name} in {method_name}")
    return loc, diff, hint


def _match_filter(suite_name: str, test_id: str, filter_pat: Optional[str]) -> bool:
    if not filter_pat:
        return True
    full = f"{suite_name}::{test_id}"
    if "*" in filter_pat or "?" in filter_pat:
        return fnmatch.fnmatchcase(full, filter_pat) or fnmatch.fnmatchcase(test_id, filter_pat)
    return filter_pat in full


def resolve_papercut_binary(repo_root: Path = REPO_ROOT) -> Optional[Path]:
    exe = "papercut.exe" if sys.platform.startswith("win") else "papercut"
    local = repo_root / "build" / exe
    if local.is_file():
        return local
    try:
        proc = subprocess.run(
            ["git", "-C", str(repo_root), "rev-parse", "--git-common-dir"],
            capture_output=True,
            text=True,
            check=False,
        )
        if proc.returncode == 0:
            common_dir = proc.stdout.strip()
            if common_dir:
                common_path = Path(common_dir)
                if not common_path.is_absolute():
                    common_path = (repo_root / common_path).resolve()
                else:
                    common_path = common_path.resolve()
                shared = common_path.parent / "build" / exe
                if shared.is_file():
                    return shared
    except OSError:
        pass
    return None


def _prepare_test_case(test: unittest.TestCase) -> None:
    cls = type(test)
    if cls.__name__ == "TestLauncherCLI" and hasattr(cls, "BIN"):
        resolved = resolve_papercut_binary(REPO_ROOT)
        if resolved is not None:
            cls.BIN = str(resolved)
        else:
            cls.__unittest_skip__ = True
            cls.__unittest_skip_why__ = "build/papercut not built"


def _iter_tests(suite: unittest.TestSuite) -> Iterable[unittest.TestCase]:
    for item in suite:
        if isinstance(item, unittest.TestSuite):
            yield from _iter_tests(item)
        else:
            yield item


def _load_modules(modules: Iterable[str]) -> tuple[list[unittest.TestCase], list[tuple[str, str, BaseException]]]:
    loader = unittest.TestLoader()
    tests: list[unittest.TestCase] = []
    import_errors: list[tuple[str, str, BaseException]] = []
    for mod_name in modules:
        try:
            mod = importlib.import_module(mod_name)
        except BaseException as exc:
            mod_file = mod_name.replace(".", "/") + ".py"
            import_errors.append((mod_name, mod_file, exc))
            continue
        suite = loader.loadTestsFromModule(mod)
        for t in _iter_tests(suite):
            if type(t).__name__ == "_FailedTest":
                exc = getattr(t, "_exception", RuntimeError("failed to load module"))
                import_errors.append((t.id(), mod_name.replace(".", "/") + ".py", exc))
                continue
            _prepare_test_case(t)
            tests.append(t)
    return tests, import_errors


class _PcProtocolResult(unittest.TestResult):
    def __init__(self, suite_name: str, emit_fn, verbose: bool) -> None:
        super().__init__()
        self.suite_name = suite_name
        self.emit = emit_fn
        self.verbose = verbose
        self.pc_passed = 0
        self.pc_skipped = 0
        self.pc_xfailed = 0
        self.pc_failed = 0
        self._subtest_failed: set[str] = set()

    def addSuccess(self, test: unittest.TestCase) -> None:
        super().addSuccess(test)
        if test.id() in self._subtest_failed:
            return
        self.pc_passed += 1
        self.emit(f"@@PC@@PASS|{self.suite_name}|{test.id()}")

    def addSkip(self, test: unittest.TestCase, reason: str) -> None:
        super().addSkip(test, reason)
        self.pc_skipped += 1
        self.emit(f"@@PC@@SKIP|{self.suite_name}|{test.id()}|{_sanitize(reason or 'skipped')}")

    def addFailure(self, test: unittest.TestCase, err) -> None:
        super().addFailure(test, err)
        self.pc_failed += 1
        loc, diff, hint = _format_err(err, test)
        self.emit(f"@@PC@@FAIL|{self.suite_name}|{test.id()}|{loc}|{diff}|{hint}")

    def addError(self, test: unittest.TestCase, err) -> None:
        super().addError(test, err)
        self.pc_failed += 1
        loc, diff, hint = _format_err(err, test)
        self.emit(f"@@PC@@FAIL|{self.suite_name}|{test.id()}|{loc}|{diff}|{hint}")

    def addSubTest(self, test: unittest.TestCase, subtest: unittest.TestCase, err) -> None:
        super().addSubTest(test, subtest, err)
        if err is not None:
            self._subtest_failed.add(test.id())
            self.pc_failed += 1
            loc, diff, hint = _format_err(err, test)
            self.emit(f"@@PC@@FAIL|{self.suite_name}|{subtest.id()}|{loc}|{diff}|{hint}")

    def addExpectedFailure(self, test: unittest.TestCase, err) -> None:
        super().addExpectedFailure(test, err)
        self.pc_xfailed += 1
        method_name = getattr(test, "_testMethodName", "")
        method = getattr(test, method_name, None) if method_name else None
        bug_id, xhint = getattr(method, "__pc_xfail__", ("xfail", "expected failure"))
        loc, diff, _ = _format_err(err, test)
        reason = _sanitize(f"{xhint}: {diff}" if xhint and diff else (xhint or diff))
        self.emit(f"@@PC@@XFAIL|{self.suite_name}|{test.id()}|{_sanitize(bug_id, 64)}|{loc}|{reason}")

    def addUnexpectedSuccess(self, test: unittest.TestCase) -> None:
        super().addUnexpectedSuccess(test)
        self.pc_failed += 1
        method_name = getattr(test, "_testMethodName", "")
        method = getattr(test, method_name, None) if method_name else None
        bug_id, xhint = getattr(method, "__pc_xfail__", ("xfail", "expected failure"))
        loc = _method_location(test)
        self.emit(
            f"@@PC@@FAIL|{self.suite_name}|{test.id()}|{loc}|"
            f"unexpected pass (XPASS) for {_sanitize(bug_id, 64)}|{_sanitize(xhint or 'expected failure')}"
        )


def run_unittest_modules(
    suite_name: str,
    modules: Iterable[str],
    filter_pat: Optional[str] = None,
    verbose: bool = False,
) -> int:
    """Discover and run unittest modules, emitting @@PC@@ protocol lines."""
    if str(REPO_ROOT) not in sys.path:
        sys.path.insert(0, str(REPO_ROOT))

    real_stdout = sys.stdout

    def emit(line: str) -> None:
        real_stdout.write(line + "\n")
        real_stdout.flush()

    tests, import_errors = _load_modules(modules)
    result = _PcProtocolResult(suite_name, emit, verbose)

    for mod_name, mod_file, exc in import_errors:
        if _match_filter(suite_name, mod_name, filter_pat):
            result.pc_failed += 1
            emit(
                f"@@PC@@FAIL|{suite_name}|{mod_name}|{mod_file}:1|"
                f"{_sanitize(f'{type(exc).__name__}: {exc}')}|module failed to import"
            )

    filtered_suite = unittest.TestSuite(
        t for t in tests if _match_filter(suite_name, t.id(), filter_pat)
    )

    if verbose:
        filtered_suite.run(result)
    else:
        sink = io.StringIO()
        with contextlib.redirect_stdout(sink), contextlib.redirect_stderr(sink):
            filtered_suite.run(result)

    return 0 if result.pc_failed == 0 else 1


def list_unittest_modules(
    suite_name: str,
    modules: Iterable[str],
    filter_pat: Optional[str] = None,
    protocol: bool = False,
) -> int:
    if str(REPO_ROOT) not in sys.path:
        sys.path.insert(0, str(REPO_ROOT))
    tests, import_errors = _load_modules(modules)
    for mod_name, mod_file, exc in import_errors:
        if _match_filter(suite_name, mod_name, filter_pat):
            if protocol:
                print(
                    f"@@PC@@FAIL|{suite_name}|{mod_name}|{mod_file}:1|"
                    f"{_sanitize(f'{type(exc).__name__}: {exc}')}|module failed to import"
                )
            else:
                print(f"{suite_name}::{mod_name} (import error)")
            return 1
    for t in tests:
        if not _match_filter(suite_name, t.id(), filter_pat):
            continue
        if protocol:
            print(f"@@PC@@LIST|{suite_name}|{t.id()}")
        else:
            print(f"{suite_name}::{t.id()}")
    return 0


def main(argv: Optional[list[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="PaperCutRecomp Python unittest harness")
    parser.add_argument("--suite", required=True)
    parser.add_argument("--module", action="append", required=True, dest="modules")
    parser.add_argument("--filter", default=None)
    parser.add_argument("--verbose", "-v", action="store_true")
    parser.add_argument("--list", action="store_true")
    args = parser.parse_args(argv)

    protocol = os.environ.get("PC_TEST_PROTOCOL") == "1"
    if args.list:
        return list_unittest_modules(args.suite, args.modules, args.filter, protocol=protocol)
    return run_unittest_modules(args.suite, args.modules, args.filter, args.verbose)


if __name__ == "__main__":
    raise SystemExit(main())
