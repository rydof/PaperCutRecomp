#!/usr/bin/env python3
"""Print what changed between two probe reports (and, optionally, a reference trace)."""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

CONTEXT = 5
RYUJINX_CALL = re.compile(r"\{([^}]+)\} KernelIpc CallCmifMethod: .*?:\s*([A-Za-z0-9_]+)")
RYUJINX_SERVICES = {
    "Sm": "sm:", "Fs": "fsp-srv", "Nv": "nvdrv", "Vi:m": "vi:", "Vi": "vi:",
    "Hid": "hid", "Bsd": "bsd:u", "Time": "time:u", "Common": "am",
    "Audio": "audio", "Set": "set", "Apm": "apm", "Lr": "lr",
}


def load(path: str) -> dict:
    return json.loads(Path(path).read_text())


def service_sequence(events: list[dict]) -> list[dict]:
    return [
        {"service": e.get("service", ""), "cmd": e.get("cmd", 0)}
        for e in events if e.get("kind") == "ipc"
    ]


def reference_divergence(ours: list[dict], ref: list[dict]) -> tuple[int | None, list[dict], list[dict]]:
    """First divergence with five events of context; method-only references compare services."""
    compare_cmds = all(e.get("cmd") is not None for e in ref)

    def key(e: dict) -> tuple[str, object]:
        return e.get("service", ""), e.get("cmd") if compare_cmds else None

    for i, (a, b) in enumerate(zip(ours, ref)):
        if key(a) != key(b):
            lo = max(0, i - CONTEXT)
            return i, ours[lo:i + 1], ref[lo:i + 1]
    if len(ours) != len(ref):
        i = min(len(ours), len(ref))
        lo = max(0, i - CONTEXT)
        return i, ours[lo:i + 1], ref[lo:i + 1]
    return None, [], []


def format_compare(a: dict, b: dict) -> str:
    lines = []
    same = a.get("fingerprint") == b.get("fingerprint")
    lines.append(f"fingerprint {'unchanged' if same else 'changed'}: {a.get('fingerprint')} -> {b.get('fingerprint')}")
    lines.append(f"exit_reason: {a.get('exit_reason')} -> {b.get('exit_reason')}")
    for key in ("ipc_calls", "distinct_services", "distinct_functions"):
        old, new = a["progress"][key], b["progress"][key]
        lines.append(f"{key}: {new - old:+d} ({old} -> {new})")
    old_stage, new_stage = a["progress"]["deepest_stage"], b["progress"]["deepest_stage"]
    lines.append(f"deepest_stage: {old_stage} -> {new_stage}")
    old_unimpl = set(a["progress"]["distinct_unimplemented"])
    new_unimpl = set(b["progress"]["distinct_unimplemented"])
    new_hits, resolved = sorted(new_unimpl - old_unimpl), sorted(old_unimpl - new_unimpl)
    lines.append(f"new unimplemented: {', '.join(new_hits) if new_hits else '(none)'}")
    lines.append(f"resolved unimplemented: {', '.join(resolved) if resolved else '(none)'}")
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("a", help="first report JSON")
    ap.add_argument("b", help="second report JSON")
    ap.add_argument("--reference", help="reference emulator trace (path and format supplied by the caller)")
    ap.add_argument("--reference-format", choices=("auto", "json", "jsonl", "text", "ryujinx"), default="auto")
    args = ap.parse_args(argv)
    print(format_compare(load(args.a), load(args.b)))
    if args.reference:
        ref = read_reference(args.reference, args.reference_format)
        ours = service_sequence(load(args.b).get("last_events", []))
        idx, a_ctx, b_ctx = reference_divergence(ours, ref)
        if idx is None:
            print("reference service sequence: identical")
        else:
            print(f"reference service sequence diverges at index {idx}")
            print(f"  ours:     {json.dumps(a_ctx)}")
            print(f"  reference:{json.dumps(b_ctx)}")
    return 0


def read_reference(path: str, fmt: str) -> list[dict]:
    """Adapter point: no emulator format is assumed until --reference-format is supplied."""
    text = Path(path).read_text()
    if fmt in ("auto", "json"):
        try:
            data = json.loads(text)
        except ValueError:
            if fmt == "json":
                raise
        else:
            events = data.get("events", data.get("service_calls", data)) if isinstance(data, dict) else data
            return [
                {"service": e.get("service", e.get("name", "")), "cmd": int(e.get("cmd", e.get("command", 0)))}
                for e in events if isinstance(e, dict)
            ]
    if fmt in ("auto", "ryujinx"):
        events = []
        for line in text.splitlines():
            m = RYUJINX_CALL.search(line)
            if not m:
                continue
            raw_service, method = m.group(1), m.group(2)
            events.append({
                "service": RYUJINX_SERVICES.get(raw_service, raw_service.lower()),
                "cmd": None, "method": method,
            })
        if events or fmt == "ryujinx":
            return events
    if fmt == "jsonl":
        return [
            {"service": e.get("service", e.get("name", "")), "cmd": int(e.get("cmd", e.get("command", 0)))}
            for e in (json.loads(line) for line in text.splitlines() if line.strip())
        ]
    return [{"service": m[0], "cmd": int(m[1])} for m in re.findall(r"([A-Za-z0-9_:-]+)\s+(\d+)", text)]


if __name__ == "__main__":
    sys.exit(main())
