#!/usr/bin/env python3
"""Minimal-token parallel incremental test runner for PaperCutRecomp."""
from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
import fnmatch
from functools import lru_cache
import json
import os
from pathlib import Path
import platform
import re
import shlex
import signal
import subprocess
import sys
import tempfile
import time
from typing import Optional

REPO_ROOT = Path(__file__).resolve().parents[1]
SUITES_DIR = REPO_ROOT / "tests" / "suites"
BUILD_TEST_DIR = REPO_ROOT / "build" / "test"
VK_STUB_DIR = REPO_ROOT / "tests" / "harness" / "vk_stub"

if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))


@dataclass
class TestRecord:
    suite: str
    name: str
    status: str  # PASS, SKIP, XFAIL, FAIL
    file_line: str = ""
    detail: str = ""
    hint: str = ""
    bug_id: str = ""
    extra_output: str = ""


@dataclass
class BuildOutcome:
    ok: bool
    rebuilt: bool = False
    error_loc: str = ""
    error_msg: str = ""
    compiler_output: str = ""


@dataclass
class SuiteManifest:
    name: str
    path: Path
    helpers: list[dict] = field(default_factory=list)
    c_tests: list[dict] = field(default_factory=list)
    py_tests: list[dict] = field(default_factory=list)


def _sanitize(text: str, limit: int = 220) -> str:
    cleaned = " ".join(str(text).replace("|", "/").splitlines()).strip()
    if len(cleaned) > limit:
        return cleaned[: limit - 3] + "..."
    return cleaned


def _match_filter(suite: str, test_name: str, filter_pat: Optional[str]) -> bool:
    if not filter_pat:
        return True
    full = f"{suite}::{test_name}"
    if "*" in filter_pat or "?" in filter_pat:
        return fnmatch.fnmatchcase(full, filter_pat) or fnmatch.fnmatchcase(test_name, filter_pat)
    return filter_pat in full


@lru_cache(maxsize=None)
def _pkg_config(flag: str, pkg: str) -> tuple[str, ...]:
    try:
        proc = subprocess.run(
            ["pkg-config", flag, pkg],
            capture_output=True,
            text=True,
            check=False,
        )
        if proc.returncode == 0 and proc.stdout.strip():
            return tuple(shlex.split(proc.stdout.strip()))
    except OSError:
        pass
    return ()


@lru_cache(maxsize=None)
def _brew_prefix() -> str:
    """Homebrew's folder on macOS (its headers and libraries are on no default path), else ""."""
    if sys.platform != "darwin":
        return ""
    try:
        return subprocess.run(["brew", "--prefix"], capture_output=True, text=True, check=False).stdout.strip()
    except OSError:
        return ""


def _gc_flags() -> list[str]:
    if sys.platform == "darwin":
        return ["-ffunction-sections", "-fdata-sections", "-Wl,-dead_strip"]
    return ["-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"]


def _arch_flags() -> list[str]:
    # The Makefile's baseline: 16-byte atomics compile to cmpxchg16b instead of calls into libatomic.
    return ["-march=x86-64-v2"] if platform.machine() in {"x86_64", "AMD64"} else []


# Libraries whose pkg-config file some systems lack, as in the Makefile.
_PKG_LIBS_FALLBACK = {"shaderc": ("-lshaderc_shared",)}


def _choose_compiler(entry: dict) -> str:
    if entry.get("compiler"):
        return str(entry["compiler"])
    for src in entry.get("sources", []):
        if Path(src).suffix in {".cpp", ".cc", ".cxx"}:
            return "clang++"
    return "clang"


def _build_compile_cmd(entry: dict, out_bin: Path) -> tuple[str, list[str], list[str]]:
    compiler = _choose_compiler(entry)
    cflags = _arch_flags() + list(entry.get("cflags", []))
    brew = _brew_prefix()
    if brew:
        cflags.append(f"-I{brew}/include")
    for pkg in entry.get("pkg_cflags", []):
        cflags.extend(_pkg_config("--cflags", pkg))
    if entry.get("needs_vk_stub"):
        cflags.extend(["-idirafter", str(VK_STUB_DIR.relative_to(REPO_ROOT))])

    link_flags: list[str] = [f"-L{brew}/lib"] if brew else []
    if entry.get("gc_sections"):
        link_flags.extend(_gc_flags())
    for pkg in entry.get("pkg_libs", []):
        link_flags.extend(_pkg_config("--libs", pkg) or _PKG_LIBS_FALLBACK.get(pkg, ()))
    link_flags.extend(entry.get("ldflags", []))

    sources = [str(s) for s in entry.get("sources", [])]
    cmd = [compiler, *cflags, *link_flags, "-o", str(out_bin), *sources]
    preproc_flags = _filter_preproc_flags(cflags)
    return compiler, cmd, preproc_flags


def _filter_preproc_flags(cflags: list[str]) -> list[str]:
    out: list[str] = []
    skip_next = False
    for i, tok in enumerate(cflags):
        if skip_next:
            out.append(tok)
            skip_next = False
            continue
        if tok in {"-I", "-D", "-U", "-idirafter", "-isystem", "-include"}:
            out.append(tok)
            skip_next = True
            continue
        if tok.startswith(("-std=", "-I", "-D", "-U", "-idirafter", "-isystem", "-include")):
            out.append(tok)
    return out


def _parse_dep_output(text: str) -> list[str]:
    joined = text.replace("\\\n", " ").replace("\\\r\n", " ")
    deps: list[str] = []
    seen: set[str] = set()
    for line in joined.splitlines():
        if ":" not in line:
            continue
        _, rhs = line.split(":", 1)
        for token in shlex.split(rhs):
            p = Path(token)
            if not p.is_absolute():
                p = REPO_ROOT / p
            norm = str(p.resolve())
            if norm.startswith(("/usr/", "/lib/", "/System/", "/Library/")):
                continue
            if norm not in seen:
                seen.add(norm)
                deps.append(norm)
    return deps


def _needs_rebuild(out_bin: Path, cmd: list[str]) -> bool:
    if not out_bin.is_file():
        return True
    meta_path = Path(str(out_bin) + ".deps.json")
    if not meta_path.is_file():
        return True
    try:
        meta = json.loads(meta_path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return True
    if meta.get("cmd") != cmd:
        return True
    deps = meta.get("deps")
    if not isinstance(deps, list) or not deps:
        return True
    bin_mtime = out_bin.stat().st_mtime
    for dep in deps:
        try:
            if os.path.getmtime(dep) > bin_mtime:
                return True
        except OSError:
            return True
    return False


_ERR_LINE_RE = re.compile(r"^([^:\s][^:]*):(\d+)(?::\d+)?:\s*(?:fatal\s+)?error:\s*(.+)$")


def _extract_compile_error(output: str, sources: list[str]) -> tuple[str, str]:
    for line in output.splitlines():
        m = _ERR_LINE_RE.match(line.strip())
        if m:
            path, lineno, msg = m.group(1), m.group(2), m.group(3)
            try:
                rel = Path(path).resolve().relative_to(REPO_ROOT).as_posix()
            except Exception:
                rel = path
            return f"{rel}:{lineno}", _sanitize(msg)
    first_src = sources[0] if sources else "<unknown>"
    symbols = re.findall(r'^\s*"([^"]+)", referenced from:|undefined reference to [`\']([^\']+)\'', output, re.M)
    if symbols:
        names = dict.fromkeys(apple or elf for apple, elf in symbols)
        return f"{first_src}:1", _sanitize("undefined symbols: " + ", ".join(names))
    last_line = next((l.strip() for l in output.splitlines() if l.strip()), "compile failed")
    return f"{first_src}:1", _sanitize(last_line)


def _compile_target(entry: dict, out_bin: Path) -> BuildOutcome:
    compiler, cmd, preproc_flags = _build_compile_cmd(entry, out_bin)
    if not _needs_rebuild(out_bin, cmd):
        return BuildOutcome(ok=True, rebuilt=False)

    out_bin.parent.mkdir(parents=True, exist_ok=True)
    meta_path = Path(str(out_bin) + ".deps.json")

    proc = subprocess.run(cmd, cwd=REPO_ROOT, capture_output=True, text=True, check=False)
    combined = (proc.stdout + proc.stderr).strip()
    if proc.returncode != 0:
        out_bin.unlink(missing_ok=True)
        meta_path.unlink(missing_ok=True)
        loc, msg = _extract_compile_error(combined, entry.get("sources", []))
        return BuildOutcome(ok=False, rebuilt=True, error_loc=loc, error_msg=msg, compiler_output=combined)

    sources = [str(s) for s in entry.get("sources", [])]
    dep_proc = subprocess.run(
        [compiler, "-M", *preproc_flags, *sources],
        cwd=REPO_ROOT,
        capture_output=True,
        text=True,
        check=False,
    )
    if dep_proc.returncode == 0:
        deps = _parse_dep_output(dep_proc.stdout)
    else:
        deps = [str((REPO_ROOT / s).resolve()) for s in sources]
    meta_path.write_text(json.dumps({"cmd": cmd, "deps": deps}), encoding="utf-8")
    return BuildOutcome(ok=True, rebuilt=True, compiler_output=combined)


def _parse_protocol_lines(stdout: str, default_suite: str) -> tuple[list[TestRecord], bool]:
    records: list[TestRecord] = []
    saw_protocol = False
    for raw in stdout.splitlines():
        if not raw.startswith("@@PC@@"):
            continue
        saw_protocol = True
        parts = raw[len("@@PC@@"):].split("|")
        tag = parts[0]
        if tag == "PASS" and len(parts) >= 3:
            records.append(TestRecord(suite=parts[1] or default_suite, name=parts[2], status="PASS"))
        elif tag == "SKIP" and len(parts) >= 4:
            records.append(
                TestRecord(suite=parts[1] or default_suite, name=parts[2], status="SKIP", detail=parts[3])
            )
        elif tag == "XFAIL" and len(parts) >= 6:
            records.append(
                TestRecord(
                    suite=parts[1] or default_suite,
                    name=parts[2],
                    status="XFAIL",
                    bug_id=parts[3],
                    file_line=parts[4],
                    detail=parts[5],
                )
            )
        elif tag == "FAIL" and len(parts) >= 6:
            records.append(
                TestRecord(
                    suite=parts[1] or default_suite,
                    name=parts[2],
                    status="FAIL",
                    file_line=parts[3],
                    detail=parts[4],
                    hint=parts[5],
                )
            )
    return records, saw_protocol


_ASSERT_RE = re.compile(r"([^:\s]+):(\d+):(?:\s*[^:]+:)?\s*(Assertion .*)")


def _parse_legacy_c_failure(
    suite: str,
    test_name: str,
    entry: dict,
    returncode: int,
    stdout: str,
    stderr: str,
) -> TestRecord:
    combined = (stderr + "\n" + stdout).strip()
    lines = [l.strip() for l in combined.splitlines() if l.strip()]
    first_src = entry.get("sources", ["<unknown>"])[0]
    loc = f"{first_src}:1"
    for line in lines:
        m = _ASSERT_RE.search(line)
        if m:
            loc = f"{m.group(1)}:{m.group(2)}"
            return TestRecord(
                suite=suite,
                name=test_name,
                status="FAIL",
                file_line=loc,
                detail=_sanitize(m.group(3)),
                hint="C assert failed",
                extra_output=combined,
            )
    for line in reversed(lines):
        if line.startswith("FATAL:"):
            return TestRecord(
                suite=suite,
                name=test_name,
                status="FAIL",
                file_line=loc,
                detail=_sanitize(line),
                hint="runtime FATAL()",
                extra_output=combined,
            )
    if returncode < 0:
        sig = -returncode
        try:
            sig_name = signal.Signals(sig).name
        except ValueError:
            sig_name = f"signal {sig}"
        tail = f": {_sanitize(lines[-1])}" if lines else ""
        return TestRecord(
            suite=suite,
            name=test_name,
            status="FAIL",
            file_line=loc,
            detail=f"crashed with {sig_name}{tail}",
            hint=f"process terminated by {sig_name}",
            extra_output=combined,
        )
    tail = f": {_sanitize(lines[-1])}" if lines else ""
    return TestRecord(
        suite=suite,
        name=test_name,
        status="FAIL",
        file_line=loc,
        detail=f"exit code {returncode}{tail}",
        hint="non-zero exit status",
        extra_output=combined,
    )


def _run_c_test(
    suite: str,
    entry: dict,
    out_bin: Path,
    filter_pat: Optional[str],
    verbose: bool,
) -> list[TestRecord]:
    name = entry["name"]
    is_pc_test = bool(entry.get("pc_test", False))
    env = os.environ.copy()
    env["PC_TEST_PROTOCOL"] = "1"
    for k, v in entry.get("env", {}).items():
        env[str(k)] = str(v)

    if is_pc_test:
        cmd = [str(out_bin)]
        if filter_pat:
            cmd.extend(["--filter", filter_pat])
        if verbose:
            cmd.append("--verbose")
        try:
            proc = subprocess.run(cmd, cwd=REPO_ROOT, env=env, capture_output=True, text=True, timeout=60, check=False)
        except subprocess.TimeoutExpired:
            first_src = entry.get("sources", ["<unknown>"])[0]
            return [TestRecord(suite, name, "FAIL", f"{first_src}:1", "timed out after 60s", "test hung or exceeded timeout")]
        records, saw_proto = _parse_protocol_lines(proc.stdout, suite)
        if verbose:
            non_proto = "\n".join(l for l in proc.stdout.splitlines() if not l.startswith("@@PC@@"))
            extra = "\n".join(p for p in (non_proto.strip(), proc.stderr.strip()) if p)
            if extra and records:
                records[-1].extra_output = extra
        if proc.returncode != 0 and not any(r.status == "FAIL" for r in records):
            records.append(_parse_legacy_c_failure(suite, name, entry, proc.returncode, proc.stdout, proc.stderr))
        if not saw_proto and proc.returncode == 0 and not filter_pat:
            records.append(TestRecord(suite=suite, name=name, status="PASS"))
        return records

    args_cfg = entry.get("args")
    if isinstance(args_cfg, list) and args_cfg:
        invocations: list[tuple[str, list[str]]] = []
        for item in args_cfg:
            if isinstance(item, list):
                arg_list = [str(x) for x in item]
                label = " ".join(arg_list)
            else:
                arg_list = [str(item)]
                label = str(item)
            invocations.append((f"{name}[{label}]", arg_list))
    else:
        argv = [str(x) for x in entry.get("argv", [])]
        invocations = [(name, argv)]

    results: list[TestRecord] = []
    for test_label, argv in invocations:
        if not _match_filter(suite, test_label, filter_pat):
            continue
        cmd = [str(out_bin), *argv]
        try:
            proc = subprocess.run(cmd, cwd=REPO_ROOT, env=env, capture_output=True, text=True, timeout=60, check=False)
        except subprocess.TimeoutExpired:
            first_src = entry.get("sources", ["<unknown>"])[0]
            results.append(TestRecord(suite, test_label, "FAIL", f"{first_src}:1", "timed out after 60s", "test hung or exceeded timeout"))
            continue
        records, saw_proto = _parse_protocol_lines(proc.stdout, suite)
        if saw_proto:
            if proc.returncode != 0 and not any(r.status == "FAIL" for r in records):
                records.append(_parse_legacy_c_failure(suite, test_label, entry, proc.returncode, proc.stdout, proc.stderr))
            results.extend(records)
            continue
        extra = "\n".join(p for p in (proc.stdout.strip(), proc.stderr.strip()) if p)
        if proc.returncode == 0:
            results.append(TestRecord(suite=suite, name=test_label, status="PASS", extra_output=extra if verbose else ""))
        else:
            results.append(_parse_legacy_c_failure(suite, test_label, entry, proc.returncode, proc.stdout, proc.stderr))
    return results


def _run_py_module(
    suite: str,
    py_entry: dict,
    filter_pat: Optional[str],
    verbose: bool,
) -> list[TestRecord]:
    mod_name = str(py_entry["module"])
    cmd = [sys.executable, "-m", "tests.harness.py_harness", "--suite", suite, "--module", mod_name]
    if filter_pat:
        cmd.extend(["--filter", filter_pat])
    if verbose:
        cmd.append("--verbose")
    env = os.environ.copy()
    env["PC_TEST_PROTOCOL"] = "1"
    for k, v in py_entry.get("env", {}).items():
        env[str(k)] = str(v)

    mod_file = mod_name.replace(".", "/") + ".py"
    try:
        proc = subprocess.run(cmd, cwd=REPO_ROOT, env=env, capture_output=True, text=True, timeout=120, check=False)
    except subprocess.TimeoutExpired:
        return [TestRecord(suite, mod_name, "FAIL", f"{mod_file}:1", "timed out after 120s", "python test module timed out")]

    records, saw_proto = _parse_protocol_lines(proc.stdout, suite)
    if verbose:
        non_proto = "\n".join(l for l in proc.stdout.splitlines() if not l.startswith("@@PC@@"))
        extra = "\n".join(p for p in (non_proto.strip(), proc.stderr.strip()) if p)
        if extra and records:
            records[-1].extra_output = extra
    if proc.returncode != 0 and not any(r.status == "FAIL" for r in records):
        err_lines = [l.strip() for l in (proc.stderr + "\n" + proc.stdout).splitlines() if l.strip()]
        msg = _sanitize(err_lines[-1] if err_lines else f"exit code {proc.returncode}")
        records.append(TestRecord(suite, mod_name, "FAIL", f"{mod_file}:1", msg, "python harness exited non-zero"))
    elif not saw_proto and proc.returncode == 0 and not filter_pat:
        records.append(TestRecord(suite, mod_name, "SKIP", detail="no tests discovered"))
    return records


def _discover_manifests() -> dict[str, SuiteManifest]:
    manifests: dict[str, SuiteManifest] = {}
    if not SUITES_DIR.is_dir():
        return manifests
    for path in sorted(SUITES_DIR.glob("*.json")):
        data = json.loads(path.read_text(encoding="utf-8"))
        suite_name = str(data.get("suite") or path.stem)
        py_tests: list[dict] = []
        for item in data.get("py_tests", []):
            if isinstance(item, str):
                py_tests.append({"module": item})
            else:
                py_tests.append(dict(item))
        manifests[suite_name] = SuiteManifest(
            name=suite_name,
            path=path,
            helpers=[h for h in data.get("helpers", []) if not (h.get("posix_only") and os.name == "nt")],
            c_tests=list(data.get("c_tests", [])),
            py_tests=py_tests,
        )
    return manifests


def _parse_suite_selection(raw_suites: Optional[list[str]], manifests: dict[str, SuiteManifest]) -> list[SuiteManifest]:
    if not raw_suites:
        return [manifests[k] for k in sorted(manifests)]
    selected_names: list[str] = []
    for item in raw_suites:
        for part in item.split(","):
            name = part.strip()
            if not name:
                continue
            if name not in manifests:
                known = ", ".join(sorted(manifests)) or "<none>"
                sys.stderr.write(f"error: unknown suite '{name}' (available: {known})\n")
                raise SystemExit(2)
            if name not in selected_names:
                selected_names.append(name)
    if not selected_names:
        sys.stderr.write("error: empty --suite selection\n")
        raise SystemExit(2)
    return [manifests[n] for n in selected_names]


def _list_tests(selected: list[SuiteManifest], filter_pat: Optional[str], jobs: int) -> int:
    from tests.harness import py_harness

    build_futures: list[tuple[SuiteManifest, dict, Path]] = []
    for sm in selected:
        for c_entry in sm.c_tests:
            if c_entry.get("pc_test"):
                out_bin = BUILD_TEST_DIR / sm.name / c_entry["name"]
                build_futures.append((sm, c_entry, out_bin))

    outcomes: dict[tuple[str, str], BuildOutcome] = {}
    if build_futures:
        with ThreadPoolExecutor(max_workers=jobs) as pool:
            fmap = {
                pool.submit(_compile_target, entry, out_bin): (sm.name, entry["name"], out_bin)
                for sm, entry, out_bin in build_futures
            }
            for fut, (sname, cname, _) in fmap.items():
                outcomes[(sname, cname)] = fut.result()

    rc = 0
    for sm in selected:
        for c_entry in sm.c_tests:
            cname = c_entry["name"]
            if c_entry.get("pc_test"):
                out_bin = BUILD_TEST_DIR / sm.name / cname
                outcome = outcomes[(sm.name, cname)]
                if not outcome.ok:
                    print(f"{sm.name}::{cname} (compile error: {outcome.error_msg})")
                    rc = 1
                    continue
                cmd = [str(out_bin), "--list"]
                if filter_pat:
                    cmd.extend(["--filter", filter_pat])
                env = os.environ.copy()
                env["PC_TEST_PROTOCOL"] = "1"
                proc = subprocess.run(cmd, cwd=REPO_ROOT, env=env, capture_output=True, text=True, check=False)
                for raw in proc.stdout.splitlines():
                    if raw.startswith("@@PC@@LIST|"):
                        parts = raw[len("@@PC@@LIST|"):].split("|")
                        if len(parts) >= 2:
                            print(f"{parts[0]}::{parts[1]}")
            else:
                args_cfg = c_entry.get("args")
                if isinstance(args_cfg, list) and args_cfg:
                    for item in args_cfg:
                        label = " ".join(str(x) for x in item) if isinstance(item, list) else str(item)
                        tname = f"{cname}[{label}]"
                        if _match_filter(sm.name, tname, filter_pat):
                            print(f"{sm.name}::{tname}")
                else:
                    if _match_filter(sm.name, cname, filter_pat):
                        print(f"{sm.name}::{cname}")

        if sm.py_tests:
            mods = [p["module"] for p in sm.py_tests]
            if py_harness.list_unittest_modules(sm.name, mods, filter_pat, protocol=False) != 0:
                rc = 1
    return rc


def _summarize_and_print(records: list[TestRecord], elapsed_s: float, verbose: bool) -> int:
    passed = sum(1 for r in records if r.status == "PASS")
    skipped = sum(1 for r in records if r.status == "SKIP")
    xfail = sum(1 for r in records if r.status == "XFAIL")
    failures = [r for r in records if r.status == "FAIL"]
    failed = len(failures)
    total = len(records)

    if verbose:
        for r in records:
            if r.extra_output:
                print(r.extra_output)
            if r.status == "PASS":
                print(f"PASS {r.suite}::{r.name}")
            elif r.status == "SKIP":
                print(f"SKIP {r.suite}::{r.name} ({r.detail})")
            elif r.status == "XFAIL":
                print(f"XFAIL {r.suite}::{r.name} [{r.bug_id}] | {r.file_line} | {r.detail}")
            elif r.status == "FAIL":
                print(f"FAIL {r.suite}::{r.name} | {r.file_line} | {r.detail} | hint={r.hint}")
        if failed == 0:
            print(f"PASS {passed}/{total} ({skipped} skipped, {xfail} xfail) in {elapsed_s:.2f}s")
            return 0
        print(f"FAIL {failed} failed, {passed}/{total} passed ({skipped} skipped, {xfail} xfail) in {elapsed_s:.2f}s")
        return 1

    if failed == 0:
        print(f"PASS {passed}/{total} ({skipped} skipped, {xfail} xfail) in {elapsed_s:.2f}s")
        return 0

    seen_counts: dict[tuple[str, str], int] = {}
    suppressed_counts: dict[tuple[str, str], int] = {}
    for r in failures:
        key = (r.detail, r.hint)
        count = seen_counts.get(key, 0) + 1
        seen_counts[key] = count
        if count <= 5:
            print(f"FAIL {r.suite}::{r.name} | {r.file_line} | {r.detail} | hint={r.hint}")
        else:
            suppressed_counts[key] = suppressed_counts.get(key, 0) + 1
    for extra in suppressed_counts.values():
        print(f"... (+{extra} identical failures suppressed; pass --verbose for all)")

    print(f"FAIL {failed} failed, {passed}/{total} passed ({skipped} skipped, {xfail} xfail) in {elapsed_s:.2f}s")
    return 1


def _run_self_test_fail(verbose: bool) -> int:
    t0 = time.monotonic()
    with tempfile.TemporaryDirectory() as td:
        src = Path(td) / "self_test_fail.c"
        exe = Path(td) / "self_test_fail"
        lines = [
            '#include "tests/harness/pc_test.h"',
            'PC_TEST(self_test, passing_case) { PC_EQ_INT(2, 2, "ok"); }',
            'PC_TEST(self_test, assertion_mismatch) { PC_EQ_INT(1, 2, "synthetic assertion mismatch"); }',
            'PC_XFAIL(self_test, unexpected_xpass, "BUG-SELF", "synthetic XPASS bug") { PC_EQ_INT(1, 1, "passes"); }',
        ]
        for i in range(7):
            lines.append(
                f'PC_TEST(self_test, repeated_err_{i}) {{ PC_EQ_HEX(0x0, 0xdead, "repeated failure"); }}'
            )
        lines.append("PC_MAIN()")
        src.write_text("\n".join(lines) + "\n", encoding="utf-8")

        c_entry = {
            "name": "self_test_fail",
            "sources": [str(src)],
            "cflags": ["-std=c11", "-D_GNU_SOURCE", "-Wall", "-Wextra", "-Werror", "-I."],
            "ldflags": ["-lm"],
            "pc_test": True,
        }
        outcome = _compile_target(c_entry, exe)
        if not outcome.ok:
            records = [
                TestRecord(
                    suite="self_test",
                    name="self_test_fail",
                    status="FAIL",
                    file_line=outcome.error_loc,
                    detail=f"compile error: {outcome.error_msg}",
                    hint="self-test compilation failed",
                )
            ]
        else:
            records = _run_c_test("self_test", c_entry, exe, None, verbose)
    return _summarize_and_print(records, time.monotonic() - t0, verbose)


def main(argv: Optional[list[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="PaperCutRecomp minimal-token test runner")
    parser.add_argument("--agent", action="store_true", help="Minimal agent-friendly output (default)")
    parser.add_argument("--suite", action="append", help="Suite name (repeatable or comma-separated)")
    parser.add_argument("--filter", default=None, help="Filter pattern against <suite>::<test>")
    parser.add_argument("--verbose", "-v", action="store_true", help="Show build output, stdout/stderr, and all tests")
    parser.add_argument("--list", action="store_true", help="List matching tests and exit")
    parser.add_argument("--self-test-fail", action="store_true", help="Run synthetic failure verifier")
    parser.add_argument("--jobs", "-j", type=int, default=min(os.cpu_count() or 4, 16), help="Parallel workers")
    args = parser.parse_args(argv)

    if args.self_test_fail:
        return _run_self_test_fail(args.verbose)

    manifests = _discover_manifests()
    selected = _parse_suite_selection(args.suite, manifests)
    jobs = max(1, args.jobs)

    if args.list:
        return _list_tests(selected, args.filter, jobs)

    t0 = time.monotonic()
    BUILD_TEST_DIR.mkdir(parents=True, exist_ok=True)

    # Determine which C targets need building (skip non-pc_test targets completely filtered out).
    build_items: list[tuple[str, dict, Path, bool]] = []
    for sm in selected:
        for h_entry in sm.helpers:
            out_bin = REPO_ROOT / h_entry["out"]
            build_items.append((sm.name, h_entry, out_bin, True))
        for c_entry in sm.c_tests:
            cname = c_entry["name"]
            if not c_entry.get("pc_test", False):
                args_cfg = c_entry.get("args")
                if isinstance(args_cfg, list) and args_cfg:
                    any_match = any(
                        _match_filter(
                            sm.name,
                            f"{cname}[{' '.join(str(x) for x in item) if isinstance(item, list) else str(item)}]",
                            args.filter,
                        )
                        for item in args_cfg
                    )
                else:
                    any_match = _match_filter(sm.name, cname, args.filter)
                if not any_match:
                    continue
            out_bin = BUILD_TEST_DIR / sm.name / cname
            build_items.append((sm.name, c_entry, out_bin, False))

    build_outcomes: dict[tuple[str, str, bool], BuildOutcome] = {}
    if build_items:
        with ThreadPoolExecutor(max_workers=jobs) as pool:
            fmap = {
                pool.submit(_compile_target, entry, out_bin): (sname, entry["name"], is_helper)
                for sname, entry, out_bin, is_helper in build_items
            }
            for fut, key in fmap.items():
                outcome = fut.result()
                build_outcomes[key] = outcome
                if args.verbose and outcome.rebuilt:
                    kind = "helper" if key[2] else "test"
                    print(f"[build] {kind} {key[0]}::{key[1]}")
                    if outcome.compiler_output:
                        print(outcome.compiler_output)

    # Execute C tests and Python test modules in parallel while preserving manifest order.
    ordered_tasks: list[tuple[str, object]] = []
    task_futures: dict[int, object] = {}

    with ThreadPoolExecutor(max_workers=jobs) as pool:
        idx = 0
        for sm in selected:
            helper_failed: Optional[TestRecord] = None
            for h_entry in sm.helpers:
                ho = build_outcomes.get((sm.name, h_entry["name"], True))
                if ho and not ho.ok:
                    helper_failed = TestRecord(
                        suite=sm.name,
                        name=h_entry["name"],
                        status="FAIL",
                        file_line=ho.error_loc,
                        detail=f"compile error: {ho.error_msg}",
                        hint="helper build failed",
                        extra_output=ho.compiler_output,
                    )

            for c_entry in sm.c_tests:
                cname = c_entry["name"]
                if (sm.name, cname, False) not in build_outcomes:
                    continue
                co = build_outcomes[(sm.name, cname, False)]
                if not co.ok:
                    ordered_tasks.append(
                        (
                            "static",
                            [
                                TestRecord(
                                    suite=sm.name,
                                    name=cname,
                                    status="FAIL",
                                    file_line=co.error_loc,
                                    detail=f"compile error: {co.error_msg}",
                                    hint="compilation failed",
                                    extra_output=co.compiler_output,
                                )
                            ],
                        )
                    )
                    continue
                out_bin = BUILD_TEST_DIR / sm.name / cname
                fut = pool.submit(_run_c_test, sm.name, c_entry, out_bin, args.filter, args.verbose)
                ordered_tasks.append(("future", idx))
                task_futures[idx] = fut
                idx += 1

            if helper_failed is not None:
                ordered_tasks.append(("static", [helper_failed]))

            for py_entry in sm.py_tests:
                fut = pool.submit(_run_py_module, sm.name, py_entry, args.filter, args.verbose)
                ordered_tasks.append(("future", idx))
                task_futures[idx] = fut
                idx += 1

        records: list[TestRecord] = []
        for kind, payload in ordered_tasks:
            if kind == "static":
                records.extend(payload)  # type: ignore[arg-type]
            else:
                records.extend(task_futures[payload].result())  # type: ignore[index,attr-defined]

    elapsed = time.monotonic() - t0
    return _summarize_and_print(records, elapsed, args.verbose)


if __name__ == "__main__":
    raise SystemExit(main())
