"""The optional shoreline gate requires two complete, spatially aligned captures."""
import unittest

from run_target_smoke import (SHORELINE_RASTER_CHECKPOINTS, SHORELINE_RASTER_ROWS,
                              SHORELINE_RASTER_STRIPS, SHORELINE_RASTER_TICK_STRIDE,
                              verify_shoreline_raster)


CEL_LOG = 'tmp/shoreline-proof/shoreline-raster/cel/run1/run.log'
INDEXED_LOG = 'tmp/shoreline-proof/shoreline-raster/indexed/run1/run.log'
LAST_CHECKPOINT = SHORELINE_RASTER_CHECKPOINTS - 1


def capture(indexed):
    lines = ['NTSC system detected', f'SHORE indexed={indexed}',
             'enter level 71 (Jazz/level0071.jlv)']
    for sample in range(SHORELINE_RASTER_CHECKPOINTS):
        tick = 1 + sample * SHORELINE_RASTER_TICK_STRIDE
        lines.extend((f'RSTATE0 {sample} {sample * 3} {1452 + sample}',
                      f'RSTATE1 {sample} {10800000 + sample} {102500000 + sample}',
                      f'RSTATE2 {sample} {1552 + sample * 3} {tick}',
                      f'RSTATE3 {sample} {32000 if sample == LAST_CHECKPOINT else 3000} 32'))
        for strip in range(len(SHORELINE_RASTER_STRIPS)):
            for row in range(0, SHORELINE_RASTER_ROWS, 2):
                key = (sample << 16) | (strip << 8) | row
                lines.append(f'RLINE {key:08x} {key + 1:08x} '
                             f'{key + 2 if row + 1 < SHORELINE_RASTER_ROWS else 0:08x}')
    lines.append('SHORE matched raster census complete')
    return '\n'.join(lines) + '\n'


class ShorelineRasterTests(unittest.TestCase):
    cel = capture(0)
    indexed = capture(1)

    def compare(self, cel, indexed):
        return verify_shoreline_raster(cel, indexed, cel_location=CEL_LOG,
                                       indexed_location=INDEXED_LOG)

    def test_only_complete_aligned_arms_pass(self):
        self.compare(self.cel, self.indexed)
        for old, replacement, error in (
                ('SHORE indexed=1', 'SHORE indexed=0', 'indexed arm start'),
                ('enter level 71', 'enter level 70', 'authored WORLD71 load'),
                ('RSTATE1 1 10800001 102500001\n', '', 'checkpoint=1 RSTATE1'),
                ('RLINE 00000000 00000001 00000002\n', '', 'row-pair=0'),
                ('RLINE 00000002', 'RLINE 00000000', 'row-pair=2'),
                ('RLINE 000702a6', 'RLINE 000702a8', 'row-pair=166'),
                ('RLINE 000702a6 000702a7 00000000', 'RLINE 000702a6 000702a7 00000001',
                 'unexpected padding row'),
                ('SHORE matched raster census complete\n', '', 'incomplete indexed shoreline capture'),
                ('SHORE matched raster census complete\n',
                 'SHORE matched raster census complete\nRLINE 00000000 00000001 00000002\n',
                 'unexpected indexed record after completion'),
                ('SHORE matched raster census complete\n',
                 'SHORE matched raster census complete\nJAZZ SMOKE FAIL: route\n',
                 'indexed guest failed'),
        ):
            with self.subTest(old=old, replacement=replacement):
                with self.assertRaisesRegex(RuntimeError, error) as failure:
                    self.compare(self.cel, self.indexed.replace(old, replacement, 1))
                self.assertIn(INDEXED_LOG, str(failure.exception))

    def test_equal_but_wrong_checkpoints_do_not_pass(self):
        for old, replacement, error in (
                ('RSTATE2 5 1567 6', 'RSTATE2 5 1567 7', 'invalid cel state.*tick=7'),
                (f'RSTATE3 {LAST_CHECKPOINT} 32000 32', f'RSTATE3 {LAST_CHECKPOINT} 3000 32',
                 'both physical page selections'),
        ):
            with self.subTest(old=old):
                with self.assertRaisesRegex(RuntimeError, error):
                    self.compare(self.cel.replace(old, replacement),
                                 self.indexed.replace(old, replacement))

    def test_equal_hashes_do_not_hide_a_misaligned_checkpoint(self):
        for old, replacement in (
                ('RSTATE0 1 3 1453', 'RSTATE0 1 4 1453'),
                ('RSTATE1 1 10800001 102500001', 'RSTATE1 1 10800002 102500001'),
                ('RSTATE2 1 1555 2', 'RSTATE2 1 1556 2'),
                ('RSTATE3 1 3000 32', 'RSTATE3 1 3001 32'),
                ('RSTATE3 1 3000 32', 'RSTATE3 1 3000 31'),
        ):
            with self.subTest(old=old, replacement=replacement):
                with self.assertRaisesRegex(RuntimeError, r'Misaligned WORLD71 checkpoint=1 tick=2 camera=\(3,1453\)') as failure:
                    self.compare(self.cel, self.indexed.replace(old, replacement))
                self.assertIn(CEL_LOG, str(failure.exception))
                self.assertIn(INDEXED_LOG, str(failure.exception))

    def test_differences_report_where_and_how_far_from_shore(self):
        changed = self.indexed.replace('RLINE 00000064 00000065 00000066',
                                       'RLINE 00000064 deadbeef deadbeef')
        changed = changed.replace('RLINE 000702a6 000702a7 00000000',
                                  'RLINE 000702a6 deadbeef 00000000')
        with self.assertRaisesRegex(RuntimeError, 'RGB555 shoreline raster differs') as failure:
            self.compare(self.cel, changed)
        message = str(failure.exception)
        self.assertIn(CEL_LOG, message)
        self.assertIn(INDEXED_LOG, message)
        self.assertRegex(message, r'tick=1 camera=\(0,1452\).*x=0\.\.15 rows=100 scope=surface')
        self.assertRegex(message, r'tick=1 camera=\(0,1452\).*x=0\.\.15 rows=101 scope=near-surface')
        self.assertRegex(message, r'tick=8 camera=\(21,1459\).*x=304\.\.319 rows=166 '
                                  r'scope=outside shoreline band')
