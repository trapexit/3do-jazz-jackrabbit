"""The physical ledger gates queue intervals, not just their average."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from run_target_smoke import verify_performance


class RateScreenTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.stage = Path(temp.name)
        (self.stage / 'Jazz').mkdir()
        (self.stage / 'Jazz/levels.json').write_text(json.dumps({
            'episodes': [0], 'levels': [{'next_index': -1, 'secret_index': -1}],
        }))
        self.header = 'JAZZ RATE ui-scenes=0\n'
        self.sample = ('JAZZ RATE fields=360 hz=60 milli-fps=30000\n'
                       'JAZZ RATE screen frames=180 max-fields=2 over-two-fields=0\n')
        self.world = 'JAZZ RATE case=0 bonus=0 frames=180\n' + self.sample
        self.bonus = ('JAZZ RATE bonus-visit=0 frames=90 fields=180\n'
                      'JAZZ RATE bonus-final=0 frames=90 fields=180\n'
                      'JAZZ RATE case=0 bonus=1 frames=180\n') + self.sample
        self.terminal = 'JAZZ RATE PASS: levels=1 bonus-maps=1 workloads=2\n'

    def verify(self, log):
        verify_performance(log, self.stage, 'ntsc', [0], bonus_maps=[0], rate_screen=True)

    def test_split_bonus_and_world_keep_distinct_results(self):
        self.verify(self.header + self.world + self.bonus + self.terminal)
        invalid = self.bonus.replace('visit=0 frames=90 fields=180', 'visit=0 frames=90 fields=89').replace(
            'final=0 frames=90 fields=180', 'final=0 frames=90 fields=271')
        with self.assertRaisesRegex(RuntimeError, 'Invalid Bonus visit interval'):
            self.verify(self.header + self.world + invalid + self.terminal)
        with self.assertRaisesRegex(RuntimeError, 'membership'):
            self.verify(self.header + self.bonus + self.terminal)

    def test_one_early_queue_is_not_a_locked_sample(self):
        early = self.world.replace('fields=360 hz=60 milli-fps=30000',
                                   'fields=359 hz=60 milli-fps=30083')
        with self.assertRaisesRegex(RuntimeError, 'early queue'):
            self.verify(self.header + early + self.bonus + self.terminal)

    def test_fast_average_cannot_hide_one_late_queue_or_missing_intervals(self):
        late = self.world.replace('max-fields=2 over-two-fields=0',
                                  'max-fields=3 over-two-fields=1')
        with self.assertRaisesRegex(RuntimeError, '1/180 intervals over two fields'):
            self.verify(self.header + late + self.bonus + self.terminal)
        failed = self.terminal.replace('PASS', 'FAIL') + 'JAZZ RATE failed-thresholds=1\n'
        with self.assertRaisesRegex(RuntimeError, 'full workload completed; 1 threshold'):
            self.verify(self.header + late + self.bonus + failed)
        with self.assertRaisesRegex(RuntimeError, 'frame count'):
            self.verify(self.header + self.world.replace('screen frames=180', 'screen frames=179')
                        + self.bonus + self.terminal)

    def test_zero_interval_invalidates_even_a_fast_sample(self):
        world = self.world.replace('JAZZ RATE screen',
                                   'JAZZ RATE invalid same-field=1\nJAZZ RATE screen')
        with self.assertRaisesRegex(RuntimeError, '1 zero-field intervals'):
            self.verify(self.header + world + self.bonus + self.terminal)

    def test_implicit_selection_requires_all_gameplay_and_no_frontend(self):
        bonuses = ''.join(self.bonus.replace('visit=0', f'visit={n}')
                                    .replace('final=0', f'final={n}')
                                    .replace('case=0', f'case={n}') for n in range(30))
        terminal = 'JAZZ RATE PASS: levels=1 bonus-maps=30 workloads=31\n'
        verify_performance(self.header + self.world + bonuses + terminal, self.stage, 'ntsc',
                           rate_screen=True)
        with self.assertRaisesRegex(RuntimeError, 'workload membership'):
            verify_performance(self.header + bonuses + terminal, self.stage, 'ntsc', rate_screen=True)
