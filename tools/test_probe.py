"""Tests for the deterministic boot probe report and compare tool (failing first)."""
from __future__ import annotations

import tempfile
import unittest
from pathlib import Path

from tools.compare_trace import format_compare, read_reference, reference_divergence
from tools.probe import fingerprint, normalize_report


def raw_report(**over):
    raw = {
        "enabled": True,
        "tick": 12,
        "counters": {
            "ipc_calls": 3,
            "distinct_services": 2,
            "distinct_unimplemented": 1,
            "distinct_functions": 4,
        },
        "unimplemented_services": ["nnvo"],
        "deepest_stage": "first_service_connect",
        "last_ipc": {"service": "vi:", "cmd": 3, "result": 0},
        "last_svc": {"name": "0x18", "result": 0xE401},
        "last_guest_pc": {"addr": 0x7000001234, "symbol_or_offset": "nnMain+0x20"},
        "fault": None,
        "events": [{"seq": i, "kind": "ipc", "service": "vi:", "cmd": i} for i in range(60)],
    }
    raw.update(over)
    return raw


class ProbeReportTest(unittest.TestCase):
    def test_normalize_report_has_stable_fields_and_last_50_events(self):
        report = normalize_report(raw_report(), exit_reason="CLEAN_EXIT", duration_s=1.23456)
        self.assertEqual(
            list(report),
            ["exit_reason", "duration_s", "last_ipc", "last_svc", "last_guest_pc",
             "fault", "progress", "last_events", "fingerprint"],
        )
        self.assertEqual(report["duration_s"], 1.235)
        self.assertEqual(report["last_ipc"], {"service": "vi:", "cmd": 3, "result": "0x0"})
        self.assertEqual(report["last_svc"], {"name": "0x18", "result": "0xe401"})
        self.assertEqual(report["last_guest_pc"]["addr"], "0x7000001234")
        self.assertEqual(len(report["last_events"]), 50)
        self.assertEqual(report["last_events"][0]["seq"], 10)
        self.assertEqual(report["progress"]["deepest_stage"], "first_service_connect")
        self.assertEqual(report["progress"]["distinct_unimplemented"], ["nnvo"])

    def test_fingerprint_ignores_duration_and_events_but_tracks_identity(self):
        a = normalize_report(raw_report(), exit_reason="GUEST_FAULT", duration_s=1.0)
        b = normalize_report(raw_report(events=[]), exit_reason="GUEST_FAULT", duration_s=9.0)
        self.assertEqual(fingerprint(a), fingerprint(b))
        self.assertNotEqual(fingerprint(a), fingerprint(
            normalize_report(raw_report(), exit_reason="TIMEOUT", duration_s=1.0)))
        for change in (
            {"last_guest_pc": {"addr": 0x1, "symbol_or_offset": "x"}},
            {"last_ipc": {"service": "hid:", "cmd": 9, "result": 0}},
            {"fault": {"type": "illegal instruction", "address": "0x0",
                       "registers": {}, "code_context": ""}},
        ):
            other = normalize_report(raw_report(**change), exit_reason="GUEST_FAULT", duration_s=1.0)
            self.assertNotEqual(fingerprint(a), fingerprint(other))


class CompareTraceTest(unittest.TestCase):
    def test_compare_reports_fingerprint_progress_and_unimplemented_changes(self):
        a = normalize_report(raw_report(), exit_reason="GUEST_FAULT", duration_s=1.0)
        b = normalize_report(raw_report(counters={
            "ipc_calls": 7, "distinct_services": 3,
            "distinct_unimplemented": 2, "distinct_functions": 5,
        }, unimplemented_services=["nnvo", "hid:"]), exit_reason="GUEST_FAULT", duration_s=2.0)
        text = format_compare(a, b)
        self.assertIn("fingerprint unchanged", text)
        self.assertIn("ipc_calls: +4", text)
        self.assertIn("new unimplemented: hid:", text)
        self.assertIn("resolved unimplemented: (none)", text)

    def test_compare_resolved_unimplemented_and_fingerprint_change(self):
        a = normalize_report(raw_report(), exit_reason="GUEST_FAULT", duration_s=1.0)
        b = normalize_report(raw_report(unimplemented_services=[],
                                        counters=raw_report()["counters"] | {"distinct_unimplemented": 0}),
                             exit_reason="TIMEOUT", duration_s=2.0)
        text = format_compare(a, b)
        self.assertIn("fingerprint changed", text)
        self.assertIn("resolved unimplemented: nnvo", text)

    def test_reference_divergence_returns_five_events_of_context(self):
        ours = [{"service": "sm:", "cmd": i} for i in range(10)]
        ref = [{"service": "sm:", "cmd": i} for i in range(7)] + [
            {"service": "vi:", "cmd": 1}, {"service": "hid:", "cmd": 2}]
        idx, a_ctx, b_ctx = reference_divergence(ours, ref)
        self.assertEqual(idx, 7)
        self.assertEqual([e["cmd"] for e in a_ctx], [2, 3, 4, 5, 6, 7])
        self.assertEqual([e["cmd"] for e in b_ctx], [2, 3, 4, 5, 6, 1])
        self.assertEqual(a_ctx[-1]["service"], "sm:")
        self.assertEqual(b_ctx[-1]["service"], "vi:")

    def test_ryujinx_reference_parses_service_and_method(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "ryujinx.log"
            path.write_text(
                "00:00:10.227 |T| {Sm} KernelIpc CallCmifMethod: IUserInterface: GetService\n"
                "00:00:13.400 |S| {Common} ServiceAm GetEventHandle: Stubbed.\n"
                "00:00:13.540 |T| {Vi:m} KernelIpc CallCmifMethod: IApplicationDisplayService: OpenLayer\n"
            )
            ref = read_reference(str(path), "ryujinx")
        self.assertEqual(ref, [
            {"service": "sm:", "cmd": None, "method": "GetService"},
            {"service": "vi:", "cmd": None, "method": "OpenLayer"},
        ])

    def test_service_only_reference_divergence_ignores_our_cmd_numbers(self):
        ours = [{"service": "sm:", "cmd": 0}, {"service": "sm:", "cmd": 9}, {"service": "vi:", "cmd": 2}]
        ref = [{"service": "sm:", "cmd": None, "method": "GetService"},
               {"service": "vi:", "cmd": None, "method": "OpenDisplay"}]
        idx, a_ctx, b_ctx = reference_divergence(ours, ref)
        self.assertEqual(idx, 1)
        self.assertEqual(a_ctx[-1]["service"], "sm:")
        self.assertEqual(b_ctx[-1]["method"], "OpenDisplay")


if __name__ == "__main__":
    unittest.main()
