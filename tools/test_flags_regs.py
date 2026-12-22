import os
import subprocess
import sys
import tempfile
import unittest

from tools import flags, regs


class TestFlags(unittest.TestCase):
    def test_effect_kinds_and_errors(self):
        self.assertEqual(flags.effect('subs64(c, a, b);'), (False, 'sub64'))
        self.assertEqual(flags.effect('adds32(c, a, b);'), (False, 'add32'))
        self.assertEqual(flags.effect('logic64(c, a, b);'), (False, 'logic64'))
        self.assertEqual(flags.effect('if (COND_LT(c)) goto L;'), (True, None))
        self.assertEqual(flags.effect('c->x[0] = adc64(c, a, b);'), (True, None))
        self.assertEqual(flags.effect('c->x[0] = adcs64(c, a, b);'), (True, 'nz'))
        self.assertEqual(flags.effect('c->x[0] = sbcs32(c, a, b);'), (True, 'nz'))
        self.assertEqual(flags.effect('c->x[0] = c->nzcv;'), (True, None))
        self.assertEqual(flags.effect('c->nzcv = c->x[0];'), (False, 'nz'))

        with self.assertRaises(flags.FlagError):
            flags.effect('subs64(c, a, b); adds32(c, x, y);')

    def test_plan_and_rewrite_single_kind_sub_add_logic(self):
        code = [
            'subs64(c, c->x[1], c->x[2]);',
            'if (COND_LT(c)) goto L1;',
            'adds32(c, c->x[3], c->x[4]);',
            'if (COND_EQ(c)) goto L2;',
            'logic64(c, c->x[5], c->x[6]);',
            'if (COND_NE(c)) goto L3;',
        ]
        effects = [flags.effect(s) for s in code]
        succ = [[1], [2], [3], [4], [5], []]
        p = flags.plan(effects, succ, mems=set(), exits=set())
        self.assertTrue(p.used)
        self.assertEqual(p.decl(), 'Flags F = {0};')
        self.assertEqual(p.reader[1], 'sub64')
        self.assertEqual(p.reader[3], 'add32')
        self.assertEqual(p.reader[5], 'logic64')
        self.assertEqual(p.pack, [False] * 6)

        self.assertEqual(p.rewrite(0, code[0]), 'fsub64(&F, c->x[1], c->x[2]);')
        self.assertEqual(p.rewrite(1, code[1]), 'if (fc_sub64(&F, CC_LT)) goto L1;')
        self.assertEqual(p.rewrite(2, code[2]), 'fadd32(&F, c->x[3], c->x[4]);')
        self.assertEqual(p.rewrite(3, code[3]), 'if (fc_add32(&F, CC_EQ)) goto L2;')
        self.assertEqual(p.rewrite(4, code[4]), 'flogic64(&F, c->x[5], c->x[6]);')
        self.assertEqual(p.rewrite(5, code[5]), 'if (fc_logic64(&F, CC_NE)) goto L3;')

    def test_carry_chains_adcs_sbcs(self):
        code = [
            'adds64(c, c->x[0], c->x[1]);',
            'c->x[2] = adcs64(c, c->x[3], c->x[4]);',
            'c->x[5] = adc64(c, c->x[6], c->x[7]);',
            'subs32(c, c->x[0], c->x[1]);',
            'c->x[2] = sbcs32(c, c->x[3], c->x[4]);',
            'c->x[5] = sbc32(c, c->x[6], c->x[7]);',
        ]
        effects = [flags.effect(s) for s in code]
        succ = [[1], [2], [3], [4], [5], []]
        p = flags.plan(effects, succ, mems=set(), exits=set())
        self.assertEqual(p.reader[1], 'add64')
        self.assertEqual(p.reader[2], 'nz')
        self.assertEqual(p.reader[4], 'sub32')
        self.assertEqual(p.reader[5], 'nz')
        self.assertIn('adcs64f(&F, fc_add64(&F, CC_CS), ', p.rewrite(1, code[1]))
        self.assertIn('adc64f(fc_nz(&F, CC_CS), ', p.rewrite(2, code[2]))
        self.assertIn('sbcs32f(&F, fc_sub32(&F, CC_CS), ', p.rewrite(4, code[4]))
        self.assertIn('sbc32f(fc_nz(&F, CC_CS), ', p.rewrite(5, code[5]))

    def test_mixed_kind_packed_fallback_and_mrs_msr(self):
        # 0: branch to 1 (subs64) or 2 (adds64), both merge at 3 (COND_EQ)
        code = [
            'if (c->x[0]) goto L1;',
            'subs64(c, c->x[1], c->x[2]);',
            'adds64(c, c->x[1], c->x[2]);',
            'if (COND_EQ(c)) goto L2;',
            'c->x[3] = c->nzcv;',
            'c->nzcv = c->x[3];',
        ]
        effects = [flags.effect(s) for s in code]
        succ = [[1, 2], [3], [3], [4], [5], []]
        p = flags.plan(effects, succ, mems=set(), exits={5})
        self.assertTrue(p.pack[1])
        self.assertTrue(p.pack[2])
        self.assertEqual(p.reader[3], 'nz')
        self.assertEqual(p.reader[4], 'nz')
        self.assertEqual(p.exit[5], 'nz')
        self.assertIn('F.nz = fnz_sub64(&F);', p.rewrite(1, code[1]))
        self.assertIn('F.nz = fnz_add64(&F);', p.rewrite(2, code[2]))
        self.assertEqual(p.rewrite(3, code[3]), 'if (fc_nz(&F, CC_EQ)) goto L2;')
        self.assertEqual(p.rewrite(4, code[4]), 'c->x[3] = fnz_nz(&F);')
        self.assertEqual(p.rewrite(5, code[5]), 'F.nz = c->x[3];')
        self.assertEqual(p.publish(5), 'c->nzcv = fnz_nz(&F); ')

    def test_after_call_reload_and_entry(self):
        # 0: call (mem), 1: COND_EQ (reads flags from call), 2: exit
        code = [
            'rt_call(c);',
            'if (COND_EQ(c)) goto L;',
        ]
        effects = [flags.effect(s) for s in code]
        succ = [[1], []]
        p = flags.plan(effects, succ, mems={0}, exits={1})
        self.assertTrue(p.load[0])
        self.assertEqual(p.after_call, 1)
        self.assertEqual(p.reader[1], 'nz')
        self.assertEqual(p.reload(0), ' F.nz = c->nzcv;')
        self.assertIsNone(p.exit[1])

        # Entry flags reaching a read
        p_entry = flags.plan([(True, None)], [[]], mems=set(), exits=set())
        self.assertTrue(p_entry.entry)
        self.assertTrue(p_entry.entry_read)
        self.assertEqual(p_entry.decl(), 'Flags F = {.nz = c->nzcv};')

    def test_rewrite_leftover_raises(self):
        p = flags.Plan(1)
        with self.assertRaises(flags.FlagError):
            p.rewrite(0, 'if (COND_EQ(c)) goto L;')


class TestRegs(unittest.TestCase):
    def test_helpers(self):
        self.assertEqual(regs.name(0), 'x0')
        self.assertEqual(regs.name(regs.SP), 'sp_')
        self.assertEqual(regs.cpu(0), 'c->x[0]')
        self.assertEqual(regs.cpu(regs.SP), 'c->sp')

        txt = f'c->x[0] = c->sp; {regs.OPAQUE}c->x[9] = 1;{regs.END} c->x[1] += 2;'
        self.assertEqual(regs.visible(txt), 'c->x[0] = c->sp;  c->x[1] += 2;')
        self.assertEqual(regs.refs(txt), [0, regs.SP, 1])
        self.assertEqual(regs.written(txt), {0, 1})
        self.assertEqual(regs.strip(f'{regs.SPILL}a{regs.RELOAD}{regs.RELOAD_CALL}{regs.OPAQUE}b{regs.END}'), 'ab')

    def test_hot_local_promotion_and_dirty_tracking(self):
        texts = [
            f'c->x[0] = 1; c->x[1] = 2;',
            f'c->x[0] = c->x[0] + c->x[2];',
            f'{regs.SPILL}return;',
        ]
        succ = [[1], [2], []]
        p = regs.plan(texts, succ, clean=set(), n_locals=2)
        # x0 used 3 times, x1 used 1, x2 used 1 -> tie-break picks x0, x1
        self.assertEqual(p.regs, [0, 1])
        self.assertEqual(p.decl(), 'uint64_t x0 = c->x[0], x1 = c->x[1];')
        self.assertEqual(p.spill[2], {0, 1})
        self.assertEqual(p.resolve(0, texts[0]), 'x0 = 1; x1 = 2;')
        self.assertEqual(p.resolve(1, texts[1]), 'x0 = x0 + c->x[2];')
        self.assertEqual(p.resolve(2, texts[2]), 'c->x[0] = x0; c->x[1] = x1; return;')

    def test_call_spill_and_caller_vs_callee_saved(self):
        texts = [
            'c->x[0] = 10; c->x[19] = 20; c->sp = 30;',
            f'{regs.SPILL}fn(c);{regs.RELOAD_CALL}',
        ]
        succ = [[1], []]
        # Default: callee-saved (X19-X29, SP) are kept
        p_kept = regs.plan(texts, succ, clean={1}, n_locals=6, kept=regs.CALLEE_SAVED)
        res_kept = p_kept.resolve(1, texts[1])
        self.assertIn('c->x[0] = x0;', res_kept)
        self.assertIn('c->x[19] = x19;', res_kept)
        self.assertIn('c->sp = sp_;', res_kept)
        self.assertIn('x0 = c->x[0];', res_kept)
        self.assertNotIn('x19 = c->x[19];', res_kept)
        self.assertNotIn('sp_ = c->sp;', res_kept)

        # no_callee_saved_trust: kept=frozenset() reloads X19 and SP too
        p_no_trust = regs.plan(texts, succ, clean={1}, n_locals=6, kept=frozenset())
        res_no_trust = p_no_trust.resolve(1, texts[1])
        self.assertIn('x0 = c->x[0];', res_no_trust)
        self.assertIn('x19 = c->x[19];', res_no_trust)
        self.assertIn('sp_ = c->sp;', res_no_trust)

    def test_svc_opaque_patch_and_setjmp_full_reload(self):
        texts = [
            'c->x[0] = 1; c->x[19] = 2;',
            f'{regs.SPILL}{regs.OPAQUE}rt_svc(c);{regs.END}{regs.RELOAD}',
            f'{regs.SPILL}setjmp_call(c);{regs.RELOAD}',
        ]
        succ = [[1], [2], []]
        p = regs.plan(texts, succ, clean={1, 2}, n_locals=6)
        # After clean={1}, dirty is cleared so 2 spills nothing, but RELOAD reloads all locals
        res1 = p.resolve(1, texts[1])
        self.assertIn('c->x[0] = x0;', res1)
        self.assertIn('rt_svc(c);', res1)
        self.assertIn('x0 = c->x[0];', res1)
        self.assertIn('x19 = c->x[19];', res1)

        res2 = p.resolve(2, texts[2])
        self.assertNotIn('c->x[0] = x0;', res2)
        self.assertIn('x0 = c->x[0];', res2)
        self.assertIn('x19 = c->x[19];', res2)


class TestPasses(unittest.TestCase):
    def test_passes_grouping_and_fallbacks(self):
        log_content = '\n'.join([
            '[fshash] 0xaaaa',
            '[draw] 0 | rt 0 RGBA8_UNORM | count 12',
            '[draw] 1 | rt 0 RGBA8_UNORM | count 24',
            '[draw] 2 | rt 1 R8_UNORM | count 6',
            '[fshash] 0xbbbb',
            '[draw] 3 | no_rt_here',
        ])
        with tempfile.NamedTemporaryFile('w', suffix='.log', delete=False) as tf:
            tf.write(log_content)
            path = tf.name
        try:
            out = subprocess.check_output([sys.executable, 'tools/passes.py', path], text=True)
            lines = out.strip().splitlines()
            self.assertEqual(len(lines), 3)
            self.assertIn('x2', lines[0])
            self.assertIn('0xaaaa', lines[0])
            self.assertIn('RGBA8_UNORM', lines[0])
            self.assertIn('count 12', lines[0])
            self.assertIn('x1', lines[1])
            self.assertIn('R8_UNORM', lines[1])
            self.assertIn('0xbbbb', lines[2])
            self.assertIn('?', lines[2])
            self.assertIn('count 0', lines[2])
        finally:
            os.unlink(path)


if __name__ == '__main__':
    unittest.main()
