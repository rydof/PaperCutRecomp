#!/usr/bin/env python3
"""Deterministic A/B input-response check for the recompiled game.

Runs two identical headless builds, one without input and one with
PAPERCUT_HID_INJECT=1, captures the same guest render-target frame from each,
and compares them with PIL/numpy.  The check is env-gated by
PAPERCUT_INPUT_RESPONSE_CHECK=1 (passed to both runs for traceability).
"""
import argparse
import json
import os
import subprocess
import sys
import tempfile
import time
import signal
from pathlib import Path

from PIL import Image
import numpy as np

ROOT = Path(__file__).resolve().parents[1]
BINARY = ROOT / "build" / "papercut"


def run_capture(path: Path, frame: int, hid: bool, timeout: int, script: str | None = None) -> None:
    env = os.environ.copy()
    env.update({
        "SAVAGEWIND_GPU": "1",
        "PAPERCUT_NVN_UI": "1",
        "PAPERCUT_VK_HEADLESS": "1",
        "SAVAGEWIND_VK_NO_GMEM": "1",
        "PAPERCUT_VIRTUAL_TIME": "1",
        "PAPERCUT_RT_SHOT": str(path),
        "PAPERCUT_RT_SHOT_AT": str(frame),
        "PAPERCUT_INPUT_RESPONSE_CHECK": "1",
        "SDL_VIDEODRIVER": "dummy",
        "SAVAGEWIND_ONE_CORE": "1",
        "SAVAGEWIND_NO_PREEMPT": "1",
        "SAVAGEWIND_FRAME_LIMIT": "1",
    })
    if script:
        env["PAPERCUT_HID_SCRIPT"] = script
        env.pop("PAPERCUT_HID_INJECT", None)
        env.pop("PAPERCUT_HID_BUTTONS", None)
        env.pop("PAPERCUT_HID_PULSE_MS", None)
    elif hid:
        env["PAPERCUT_HID_INJECT"] = "1"
        env["PAPERCUT_HID_BUTTONS"] = "1"
        env["PAPERCUT_HID_PULSE_MS"] = "250"
        env.pop("PAPERCUT_HID_SCRIPT", None)
    else:
        env.pop("PAPERCUT_HID_INJECT", None)
        env.pop("PAPERCUT_HID_BUTTONS", None)
        env.pop("PAPERCUT_HID_PULSE_MS", None)
        env.pop("PAPERCUT_HID_SCRIPT", None)
    cmd = ["setarch", "-R", str(BINARY), "extracted"]
    logf = path.with_suffix(".log")
    with logf.open("w") as log:
        proc = subprocess.Popen(cmd, cwd=ROOT, env=env, stdout=log, stderr=subprocess.STDOUT,
                                start_new_session=True)
        deadline = time.time() + timeout
        while time.time() < deadline:
            try:
                text = logf.read_text()
            except OSError:
                text = ""
            if "saved " + str(path.name) in text or "saved " + path.name in text:
                time.sleep(1)
                break
            if proc.poll() is not None:
                break
            time.sleep(1)
        if proc.poll() is None:
            try:
                os.killpg(proc.pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                try:
                    os.killpg(proc.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
                proc.wait()


def metrics(a: np.ndarray, b: np.ndarray) -> dict:
    d = np.abs(a.astype(np.int64) - b.astype(np.int64)).mean(axis=2)
    flat_a = a.reshape(-1, a.shape[-1])
    flat_b = b.reshape(-1, b.shape[-1])
    return {
        "mean_abs_diff": float(d.mean()),
        "pixels_gt_30_ratio": float((d > 30).mean()),
        "max_pixel_diff": float(d.max()),
        "correlation": float(np.corrcoef(a.mean(axis=2).ravel(),
                                         b.mean(axis=2).ravel())[0, 1]),
        "unique_colors_a": int(len(np.unique(flat_a, axis=0))),
        "unique_colors_b": int(len(np.unique(flat_b, axis=0))),
    }


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--frame", type=int, default=3380)
    ap.add_argument("--timeout", type=int, default=240)
    ap.add_argument("--threshold", type=float, default=15.0,
                    help="mean abs diff required to count as a response")
    ap.add_argument("--script", default=None,
                    help="PAPERCUT_HID_SCRIPT for the second run")
    ap.add_argument("--alt-script", default=None,
                    help="PAPERCUT_HID_SCRIPT for the first run (e.g. A vs B)")
    args = ap.parse_args()

    if not BINARY.exists():
        print(json.dumps({"error": "missing binary", "path": str(BINARY)}))
        return 2

    with tempfile.TemporaryDirectory(prefix="input_response_") as td:
        tdir = Path(td)
        no_path = tdir / "no_input.png"
        yes_path = tdir / "with_input.png"
        run_capture(no_path, args.frame, False, args.timeout, script=args.alt_script)
        run_capture(yes_path, args.frame, True, args.timeout, script=args.script)
        if not no_path.exists() or not yes_path.exists():
            print(json.dumps({"error": "capture missing",
                              "no_input": no_path.exists(),
                              "with_input": yes_path.exists()}))
            return 2
        a = np.asarray(Image.open(no_path))
        b = np.asarray(Image.open(yes_path))
        if a.shape != b.shape:
            print(json.dumps({"error": "shape mismatch", "a": a.shape, "b": b.shape}))
            return 2
        m = metrics(a, b)
        m["frame"] = args.frame
        m["response_detected"] = m["mean_abs_diff"] >= args.threshold
        print(json.dumps(m, indent=2))
        return 0 if m["response_detected"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
