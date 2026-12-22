#!/usr/bin/env python3
"""Deterministic boot probe: build, bounded run, stable JSON report."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from datetime import datetime, timezone
from pathlib import Path

MILESTONES = [
    "none", "loader_done", "main_entered", "first_service_connect", "first_thread_spawned",
    "first_gpu_init", "first_command_submit", "first_present", "real_frame",
]
REPORT_FIELDS = [
    "exit_reason", "duration_s", "last_ipc", "last_svc", "last_guest_pc", "fault",
    "progress", "last_events", "fingerprint",
]
EXIT_REASONS = {"CLEAN_EXIT", "GUEST_FAULT", "HOST_CRASH", "TIMEOUT", "HANG_SUSPECTED", "BUILD_FAILED"}


def as_hex(value) -> str:
    if value is None:
        return "0x0"
    if isinstance(value, str):
        return value.lower() if value.lower().startswith("0x") else hex(int(value, 0))
    return hex(int(value))


def normalize_report(raw: dict, *, exit_reason: str, duration_s: float, max_events: int = 50) -> dict:
    """Turn a runtime trace dump into the fixed report shape. Never varies with wall time."""
    counters = raw.get("counters") or {}
    last_ipc = raw.get("last_ipc") or {}
    last_svc = raw.get("last_svc") or {}
    last_pc = raw.get("last_guest_pc") or {}
    fault = raw.get("fault")
    if fault:
        fault = {
            "type": fault.get("type", "unknown"),
            "address": as_hex(fault.get("address")),
            "registers": {k: as_hex(v) for k, v in sorted((fault.get("registers") or {}).items())},
            "code_context": fault.get("code_context", ""),
        }
    report = {
        "exit_reason": exit_reason,
        "duration_s": round(float(duration_s), 3),
        "last_ipc": {
            "service": last_ipc.get("service", ""),
            "cmd": int(last_ipc.get("cmd", 0) or 0),
            "result": as_hex(last_ipc.get("result")),
        },
        "last_svc": {"name": last_svc.get("name", ""), "result": as_hex(last_svc.get("result"))},
        "last_guest_pc": {
            "addr": as_hex(last_pc.get("addr")),
            "symbol_or_offset": last_pc.get("symbol_or_offset", ""),
        },
        "fault": fault,
        "progress": {
            "ipc_calls": int(counters.get("ipc_calls", 0) or 0),
            "distinct_services": int(counters.get("distinct_services", 0) or 0),
            "distinct_unimplemented": list(raw.get("unimplemented_services") or []),
            "distinct_functions": int(counters.get("distinct_functions", 0) or 0),
            "deepest_stage": raw.get("deepest_stage") or "none",
        },
        "last_events": list(raw.get("events") or [])[-max_events:],
    }
    report["fingerprint"] = fingerprint(report)
    return report


def fingerprint(report: dict) -> str:
    """Hash only failure identity; duration and log volume are deliberately excluded."""
    pc = report["last_guest_pc"]
    ipc = report["last_ipc"]
    identity = [
        report["exit_reason"], pc["addr"], pc["symbol_or_offset"],
        ipc["service"], ipc["cmd"], ipc["result"],
        (report["fault"] or {}).get("type"),
    ]
    encoded = json.dumps(identity, separators=(",", ":"), ensure_ascii=True)
    return hashlib.sha256(encoded.encode()).hexdigest()[:12]


ROOT = Path(__file__).resolve().parents[1]
EMPTY_TRACE = {
    "enabled": False, "tick": 0,
    "counters": {"ipc_calls": 0, "distinct_services": 0, "distinct_unimplemented": 0,
                 "distinct_functions": 0},
    "unimplemented_services": [], "deepest_stage": "none", "last_ipc": None,
    "last_svc": None, "last_guest_pc": None, "fault": None, "events": [],
}


DEFAULT_BUILD_COMMAND = "make -j4 pcgame papercut"


def build_if_changed(command: str, *, skip: bool) -> tuple[bool, str]:
    """make -q decides whether sources changed for the default build command."""
    if skip:
        return True, ""
    if command == DEFAULT_BUILD_COMMAND:
        query = subprocess.run(["make", "-q", "pcgame", "papercut"], cwd=ROOT, capture_output=True, text=True)
        if query.returncode == 0:
            return True, ""
    result = subprocess.run(command, cwd=ROOT, shell=True, capture_output=True, text=True)
    if result.returncode == 0:
        return True, ""
    lines = (result.stderr + result.stdout).splitlines()
    return False, "\n".join(lines[:20])


def classify(returncode: int, *, timed_out: bool, hanged: bool, raw: dict) -> str:
    if hanged:
        return "HANG_SUSPECTED"
    if timed_out:
        return "TIMEOUT"
    if raw.get("fault") or returncode < 0:
        return "GUEST_FAULT"
    return "CLEAN_EXIT" if returncode == 0 else "HOST_CRASH"


def read_seq(path: Path) -> int:
    try:
        return int(path.read_text().split()[0])
    except (OSError, ValueError, IndexError):
        return 0


def run_bounded(cmd: list[str], env: dict, trace_path: Path, heartbeat: Path,
                seconds: float, hang_after: float | None) -> tuple[int, bool, bool, float]:
    """Hard timeout and hang detection live in this parent process, not in the guest."""
    started = time.monotonic()
    proc = subprocess.Popen(cmd, cwd=ROOT, env=env, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL, start_new_session=True)
    timed_out = hanged = False
    last_seq = read_seq(heartbeat)
    last_change = started
    while proc.poll() is None:
        now = time.monotonic()
        seq = read_seq(heartbeat)
        if seq > last_seq:
            last_seq, last_change = seq, now
        if hang_after is not None and now - last_change >= hang_after:
            hanged = True
            break
        if now - started >= seconds:
            timed_out = True
            break
        time.sleep(0.1)
    if proc.poll() is None:
        os.killpg(proc.pid, signal.SIGTERM)  # lets the runtime dump its partial trace
        try:
            proc.wait(timeout=0.5)
        except subprocess.TimeoutExpired:
            os.killpg(proc.pid, signal.SIGKILL)
            proc.wait()
    return proc.returncode, timed_out, hanged, time.monotonic() - started


def emit(report: dict, out_dir: Path) -> None:
    text = json.dumps(report, separators=(",", ":"), ensure_ascii=True)
    out_dir.mkdir(parents=True, exist_ok=True)
    stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%S.%fZ")
    (out_dir / f"{stamp}.json").write_text(text + "\n")
    sys.stdout.write(text + "\n")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("game_root", nargs="?", default="extracted")
    ap.add_argument("--binary", default="build/papercut")
    ap.add_argument("--scenario", choices=("clean", "fault", "timeout", "hang"),
                    help="run the deterministic scenario fixture instead of the game")
    ap.add_argument("--seconds", type=float, default=30.0, help="hard wall-clock timeout")
    ap.add_argument("--hang-after", type=float, default=None, help="no new event for this many seconds")
    ap.add_argument("--no-build", action="store_true")
    ap.add_argument("--build-command", default=DEFAULT_BUILD_COMMAND)
    ap.add_argument("--out-dir", default="out/probe")
    ap.add_argument("--ring", type=int, default=256)
    args = ap.parse_args(argv)

    out_dir = Path(args.out_dir)
    if not out_dir.is_absolute():
        out_dir = ROOT / out_dir
    workspace = Path(tempfile.mkdtemp(prefix="boot-probe-"))
    trace_path = workspace / "trace.json"
    heartbeat = workspace / "heartbeat.txt"
    try:
        ok, build_errors = build_if_changed(args.build_command, skip=args.no_build)
        if not ok:
            started = time.monotonic()
            raw = dict(EMPTY_TRACE, fault={
                "type": "build failure", "address": "0x0", "registers": {}, "code_context": build_errors,
            })
            report = normalize_report(raw, exit_reason="BUILD_FAILED", duration_s=time.monotonic() - started)
            sys.stderr.write(build_errors + "\n")
            emit(report, out_dir)
            return 0

        env = os.environ.copy()
        env.update({
            "PAPERCUT_TRACE": "1", "PAPERCUT_TRACE_RING": str(args.ring),
            "PAPERCUT_TRACE_OUT": str(trace_path), "PAPERCUT_TRACE_HEARTBEAT": str(heartbeat),
            "PAPERCUT_PROBE": "1", "PAPERCUT_PROBE_SEED": "0x5eed1234",
            "PAPERCUT_ONE_CORE": "1", "PAPERCUT_NO_PREEMPT": "1",
            "SDL_VIDEODRIVER": "dummy", "PAPERCUT_FRAME_LIMIT": "1",
        })
        binary = ROOT / (f"build/test/probe_scenario" if args.scenario else args.binary)
        cmd = [str(binary), args.scenario if args.scenario else args.game_root]
        rc, timed_out, hanged, duration = run_bounded(
            cmd, env, trace_path, heartbeat, args.seconds, args.hang_after)
        try:
            raw = json.loads(trace_path.read_text()) if trace_path.exists() else dict(EMPTY_TRACE)
        except (OSError, ValueError):
            raw = dict(EMPTY_TRACE)
        reason = classify(rc, timed_out=timed_out, hanged=hanged, raw=raw)
        emit(normalize_report(raw, exit_reason=reason, duration_s=duration), out_dir)
        return 0
    finally:
        shutil.rmtree(workspace, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
