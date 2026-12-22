import contextlib
import io
import os
import struct
import sys
import tempfile
import types
import unittest

try:
    import numpy as np
    from PIL import Image
    HAS_PIL_NUMPY = True
except ModuleNotFoundError:
    HAS_PIL_NUMPY = False

try:
    import capstone  # noqa: F401
except ModuleNotFoundError:
    sys.modules['capstone'] = types.ModuleType('capstone')

from tools import analyze, compare_trace, patches
if HAS_PIL_NUMPY:
    from tools import inspect_frame


class TestAnalyze(unittest.TestCase):
    def test_read_encoded_formats_and_applications(self):
        # 0x03 = udata4, 0x0B = sdata4, 0x04 = udata8, 0x0C = sdata8
        img = bytearray(64)
        struct.pack_into('<I', img, 0, 0x12345678)
        struct.pack_into('<i', img, 4, -16)
        struct.pack_into('<Q', img, 8, 0x1122334455667788)
        struct.pack_into('<q', img, 16, -32)

        # app 0x00 (abs)
        self.assertEqual(analyze.read_encoded(img, 0, 0x03, 0x1000), (0x12345678, 4))
        self.assertEqual(analyze.read_encoded(img, 4, 0x0B, 0x1000), (-16, 4))
        self.assertEqual(analyze.read_encoded(img, 8, 0x04, 0x1000), (0x1122334455667788, 8))
        self.assertEqual(analyze.read_encoded(img, 16, 0x0C, 0x1000), (-32, 8))

        # app 0x10 (pcrel: + off)
        self.assertEqual(analyze.read_encoded(img, 4, 0x1B, 0x1000), (-16 + 4, 4))
        # app 0x30 (datarel: + pc_base)
        self.assertEqual(analyze.read_encoded(img, 4, 0x3B, 0x1000), (-16 + 0x1000, 4))

        with self.assertRaises(ValueError):
            analyze.read_encoded(img, 0, 0x01, 0x1000)

    def test_eh_frame_functions(self):
        # Build synthetic .eh_frame_hdr at offset 8
        # version=1, ptr_enc=0x1B (pcrel sdata4), cnt_enc=0x03 (udata4), tbl_enc=0x3B (datarel sdata4)
        hdr = 8
        img = bytearray(64)
        img[hdr:hdr + 4] = bytes([1, 0x1B, 0x03, 0x3B])
        struct.pack_into('<i', img, hdr + 4, 0x20)   # eh_frame_ptr
        struct.pack_into('<I', img, hdr + 8, 2)      # fde_count = 2
        # Table entries: (initial_loc, fde_addr) relative to hdr (0x3B)
        struct.pack_into('<ii', img, hdr + 12, 0x100, 0x200)
        struct.pack_into('<ii', img, hdr + 20, 0x140, 0x240)

        n = types.SimpleNamespace(image=bytes(img), eh_start=hdr)
        self.assertEqual(analyze.eh_frame_functions(n), [hdr + 0x100, hdr + 0x140])

        n_empty = types.SimpleNamespace(image=bytes(img), eh_start=0)
        self.assertEqual(analyze.eh_frame_functions(n_empty), [])


class TestCompareTrace(unittest.TestCase):
    def test_service_sequence(self):
        events = [
            {'kind': 'log', 'msg': 'boot'},
            {'kind': 'ipc', 'service': 'sm:', 'cmd': 0},
            {'kind': 'ipc', 'service': 'hid', 'cmd': 10},
        ]
        self.assertEqual(
            compare_trace.service_sequence(events),
            [{'service': 'sm:', 'cmd': 0}, {'service': 'hid', 'cmd': 10}],
        )

    def test_reference_divergence(self):
        ours = [{'service': 'sm:', 'cmd': 0}, {'service': 'hid', 'cmd': 1}]
        self.assertEqual(compare_trace.reference_divergence(ours, ours), (None, [], []))

        # Service mismatch
        idx, a_ctx, b_ctx = compare_trace.reference_divergence(
            ours, [{'service': 'sm:', 'cmd': 0}, {'service': 'fs', 'cmd': 1}]
        )
        self.assertEqual(idx, 1)
        self.assertEqual(a_ctx[-1]['service'], 'hid')
        self.assertEqual(b_ctx[-1]['service'], 'fs')

        # Cmd mismatch
        idx, _, _ = compare_trace.reference_divergence(
            ours, [{'service': 'sm:', 'cmd': 0}, {'service': 'hid', 'cmd': 99}]
        )
        self.assertEqual(idx, 1)

        # Method-only reference (cmd is None -> compares services only)
        idx, _, _ = compare_trace.reference_divergence(
            ours, [{'service': 'sm:', 'cmd': None}, {'service': 'hid', 'cmd': None}]
        )
        self.assertIsNone(idx)

    def test_ryujinx_log_parsing(self):
        log_text = '\n'.join([
            '00:00:01.000 |I| HLE.OsThread.1 {Sm} KernelIpc CallCmifMethod: ISm: Initialize',
            'unrelated line',
            '00:00:01.010 |I| HLE.OsThread.1 {Hid} KernelIpc CallCmifMethod: IHidServer: CreateAppletResource',
        ])
        with tempfile.NamedTemporaryFile('w', suffix='.log', delete=False) as tf:
            tf.write(log_text)
            path = tf.name
        try:
            events = compare_trace.read_reference(path, 'ryujinx')
            self.assertEqual(len(events), 2)
            self.assertEqual(events[0]['service'], 'sm:')
            self.assertEqual(events[0]['method'], 'Initialize')
            self.assertIsNone(events[0]['cmd'])
            self.assertEqual(events[1]['service'], 'hid')
            self.assertEqual(events[1]['method'], 'CreateAppletResource')
        finally:
            os.unlink(path)

    def test_format_compare(self):
        a = {
            'fingerprint': 'abc',
            'exit_reason': 'timeout',
            'progress': {
                'ipc_calls': 10,
                'distinct_services': 2,
                'distinct_functions': 5,
                'deepest_stage': 'boot',
                'distinct_unimplemented': ['svcA', 'svcB'],
            },
        }
        b = {
            'fingerprint': 'def',
            'exit_reason': 'done',
            'progress': {
                'ipc_calls': 15,
                'distinct_services': 3,
                'distinct_functions': 8,
                'deepest_stage': 'menu',
                'distinct_unimplemented': ['svcB', 'svcC'],
            },
        }
        out = compare_trace.format_compare(a, b)
        self.assertIn('fingerprint changed: abc -> def', out)
        self.assertIn('ipc_calls: +5 (10 -> 15)', out)
        self.assertIn('new unimplemented: svcC', out)
        self.assertIn('resolved unimplemented: svcA', out)


class TestInspectFrameAndPatches(unittest.TestCase):
    def test_inspect_frame_synthetic_pngs(self):
        self.assertIsInstance(HAS_PIL_NUMPY, bool)
        if not HAS_PIL_NUMPY:
            return
        a_arr = np.zeros((24, 64, 3), dtype=np.uint8)
        b_arr = np.zeros((24, 64, 3), dtype=np.uint8)
        b_arr[4:10, 10:20] = [200, 200, 200]

        with tempfile.TemporaryDirectory() as td:
            pa = os.path.join(td, 'a.png')
            pb = os.path.join(td, 'b.png')
            Image.fromarray(a_arr).save(pa)
            Image.fromarray(b_arr).save(pb)

            la = inspect_frame.load(pa)
            lb = inspect_frame.load(pb)

            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                inspect_frame.describe(la)
                inspect_frame.compare(la, lb)
            out = buf.getvalue()
            self.assertIn('size=64x24 unique_colors=1', out)
            self.assertIn('dominant_color_frac=1.000', out)
            self.assertIn('changed_bbox x=10..19 y=4..9', out)

    def test_module_patches_edge_cases(self):
        base = 0x7100000000
        # Known module with full build_id
        p_sdk = patches.module_patches('sdk', 'e8486fb9dff8295a00001111', base)
        self.assertIn(base + 0x73db8, p_sdk)
        self.assertEqual(p_sdk[base + 0x73db8](None, 0), '    return;\n')

        # Unknown module or short/empty build_id
        self.assertEqual(patches.module_patches('unknown', 'e8486fb9dff8295a', base), {})
        self.assertEqual(patches.module_patches('sdk', 'e848', base), {})
        self.assertEqual(patches.module_patches('sdk', '', base), {})
        self.assertEqual(patches.module_patches('sdk', None, base), {})


if __name__ == '__main__':
    unittest.main()
