"""Stock qualification requires the actual guest profile and measured release rates."""
from contextlib import redirect_stderr
from io import StringIO
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
from run_target_smoke import main, stock_options, verify_performance, verify_run


class ReleaseRateTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.stage = Path(temp.name)
        jazz = self.stage / 'Jazz'
        jazz.mkdir()
        (jazz / 'levels.json').write_text(json.dumps({
            'episodes': [0], 'levels': [
                {'next_index': 1, 'secret_index': -1},
                {'next_index': -1, 'secret_index': 0},
            ],
        }))

    def test_rate_gate_rejects_obsolete_assets_before_guest_timing(self):
        old_background = self.stage / 'Jazz' / 'Bonus' / 'BONUS2' / 'bg.cel'
        old_background.parent.mkdir(parents=True)
        old_background.write_bytes(b'legacy bonus background')
        argv = ['run_target_smoke.py', '--performance', '--skip-build',
                '--stage', str(self.stage), '--output-dir', str(self.stage / 'test-output')]
        with patch.object(sys, 'argv', argv), patch('run_target_smoke.COMMAND_LOG'):
            with self.assertRaisesRegex(ValueError, r'Bonus/BONUS2/bg\.cel: retired'):
                main()

    def trace(self, hz):
        def row(kind, frames, fields=None):
            if fields is None:
                fields = frames * hz // 30
            return [f'JAZZ RATE {kind} frames={frames}',
                    f'JAZZ RATE fields={fields} hz={hz} milli-fps={frames * hz * 1000 // fields}']

        lines = []
        for state in (1, 3, 2, 13, 11, 5, 6, 7):
            lines += row(f'ui={state} page=0', 180)
        lines += row('ui=15 page=1', 180)
        lines += row('ui=15 page=2', 120, 119)
        lines += row('ui=15 page=0', 300, 180 * hz // 30 + 120)
        for page in (1, 2):
            lines += row(f'ui=13 page={page}', 180)
        for state in (1, 3, 2):
            lines += row(f'ui={state} page=3', 180)
            lines += [f'JAZZ RATE ui={state} page=3 worst-frame=179',
                      'JAZZ RATE navigation worst-fields=2']
        lines.append('JAZZ RATE ui-scenes=14')
        for level in range(2):
            lines += row(f'case={level} bonus=0', 180)
        for bonus in range(30):
            lines += [f'JAZZ RATE bonus-final={bonus} frames=180 fields={180 * hz // 30}']
            lines += row(f'case={bonus} bonus=1', 180)
        lines.append('JAZZ RATE PASS: levels=2 bonus-maps=30 workloads=46')
        return '\n'.join(lines) + '\n'

    def test_threshold_equality_accepts_complete_ntsc_and_pal_logs(self):
        verify_performance(self.trace(60), self.stage, 'ntsc')
        verify_performance(self.trace(50), self.stage, 'pal1')
        verify_performance(self.trace(50), self.stage, 'pal2')

    def test_focused_world_uses_regional_limit_and_requires_the_selected_cases(self):
        log = ('JAZZ RATE ui-scenes=0\n'
               'JAZZ RATE case=1 bonus=0 frames=180\n'
               'JAZZ RATE fields=300 hz=50 milli-fps=30000\n'
               'JAZZ RATE PASS: levels=1 bonus-maps=0 workloads=1\n')
        verify_performance(log, self.stage, 'pal1', [1])
        with self.assertRaisesRegex(RuntimeError, 'insufficient rendering rate'):
            verify_performance(log.replace('fields=300 hz=50 milli-fps=30000',
                                           'fields=301 hz=50 milli-fps=29900'),
                               self.stage, 'pal1', [1])
        with self.assertRaisesRegex(RuntimeError, 'Unexpected rendering-rate workload'):
            verify_performance(log.replace('case=1', 'case=0'), self.stage, 'pal1', [1])
        with self.assertRaisesRegex(RuntimeError, 'workload membership'):
            verify_performance(log.splitlines()[0] + '\n' + log.splitlines()[-1],
                               self.stage, 'pal1', [1])
        with self.assertRaisesRegex(RuntimeError, 'Unexpected rendering-rate marker'):
            verify_performance(log, self.stage, 'pal1')

    def test_world_profile_is_additive_and_allows_zero_guest_timer_phases(self):
        log = ('JAZZ RATE ui-scenes=0\n'
               'JAZZ RATE case=1 bonus=0 frames=180\n'
               'JAZZ RATE fields=359 hz=60 milli-fps=30083\n'
               'JAZZ RATE profile frames=180 max-fields=3 over-two-fields=31\n'
               'JAZZ RATE profile-pit input-us=0 advance-us=110 draw-us=200 present-us=0\n'
               'JAZZ RATE PASS: levels=1 bonus-maps=0 workloads=1\n')
        verify_performance(log, self.stage, 'ntsc', [1], rate_profile=True)
        with self.assertRaisesRegex(RuntimeError, 'Unexpected rendering-rate marker'):
            verify_performance(log, self.stage, 'ntsc', [1])
        for text, replacement, error in (
            ('profile frames=180', 'profile frames=179', 'frame count'),
            ('profile frames=180', 'profile frames=\uff11\uff18\uff10', 'frame count'),
            ('max-fields=3', 'max-fields=0', 'intervals disagree'),
            ('max-fields=3', 'max-fields=1', 'intervals disagree'),
            ('over-two-fields=31', 'over-two-fields=180', 'intervals disagree'),
            ('advance-us=110', 'advance-us=-1', 'guest timer probe'),
            ('draw-us=200 present-us=0', 'present-us=0 draw-us=200', 'guest timer probe'),
            ('JAZZ RATE profile frames=180 max-fields=3 over-two-fields=31\n', '',
             'frame count'),
            ('JAZZ RATE profile-pit input-us=0 advance-us=110 draw-us=200 present-us=0\n', '',
             'guest timer probe'),
        ):
            with self.subTest(text=text, replacement=replacement):
                with self.assertRaisesRegex(RuntimeError, error):
                    verify_performance(log.replace(text, replacement),
                                       self.stage, 'ntsc', [1], rate_profile=True)
        slow = log.replace('fields=359 hz=60 milli-fps=30083', 'fields=361 hz=60 milli-fps=29916')
        with self.assertRaisesRegex(RuntimeError, 'insufficient rendering rate'):
            verify_performance(slow, self.stage, 'ntsc', [1], rate_profile=True)

    def test_focused_bonus_checks_exact_cases_and_roster_without_frontend(self):
        def row(slot):
            return (f'JAZZ RATE bonus-visit={slot} frames=80 fields=100\n'
                    f'JAZZ RATE bonus-final={slot} frames=100 fields=200\n'
                    f'JAZZ RATE case={slot} bonus=1 frames=180\n'
                    'JAZZ RATE fields=300 hz=50 milli-fps=30000\n'
                    'JAZZ RATE profile frames=180 max-fields=3 over-two-fields=30\n'
                    'JAZZ RATE profile-pit input-us=0 advance-us=10 draw-us=20 present-us=30\n')

        head = 'JAZZ RATE ui-scenes=0\n'
        tail = 'JAZZ RATE PASS: levels=0 bonus-maps=2 workloads=2\n'
        log = head + row(0) + row(29) + tail
        verify_performance(log, self.stage, 'pal1', bonus_maps=[29, 0], rate_profile=True)
        dry = '\n'.join(line for line in log.splitlines() if 'profile' not in line)
        verify_performance(dry, self.stage, 'pal1', bonus_maps=[29, 0])
        for trace, error in (
            (head + row(29) + tail, 'workload membership'),
            (head + row(0) + row(0) + tail, 'Unexpected rendering-rate workload'),
            (head + row(0) + row(28) + tail, 'Invalid Bonus visit interval'),
            (log.replace('levels=0', 'levels=1'), 'Unexpected rendering-rate marker'),
            (log.replace('case=29 bonus=1', 'case=29 bonus=0'), 'Unexpected rendering-rate workload'),
            (log.replace(tail, 'JAZZ RATE ui=15 page=1 frames=180\n' + tail),
             'Unexpected rendering-rate workload'),
        ):
            with self.subTest(error=error, trace=trace):
                with self.assertRaisesRegex(RuntimeError, error):
                    verify_performance(trace, self.stage, 'pal1', bonus_maps=[0, 29],
                                       rate_profile=True)

    def test_rate_cli_rejects_invalid_probe_and_bonus_scopes_before_setup(self):
        for flags, error in (
            (['--performance', '--rate-profile'], '--rate-profile requires'),
            (['--performance', '--shoreline', '--rate-profile'], '--rate-profile requires'),
            (['--bonus-map', '0'], '--bonus-map requires'),
            (['--performance', '--mode', 'bonus', '--bonus-map', '0'], '--bonus-map requires'),
            (['--performance', '--bonus-map', '-1'], 'invalid choice'),
            (['--performance', '--bonus-map', '30'], 'invalid choice'),
            (['--performance', '--bonus-map', '0', '--bonus-map', '0'], 'must not repeat'),
            (['--performance', '--world', '0', '--bonus-map', '0'], 'not allowed with argument'),
            (['--performance', '--shoreline', '--bonus-map', '0'], 'not allowed with argument'),
        ):
            with self.subTest(flags=flags):
                output = self.stage / 'unused'
                argv = ['run_target_smoke.py', '--stage', str(self.stage),
                        '--output-dir', str(output), *flags]
                with patch.object(sys, 'argv', argv), redirect_stderr(StringIO()) as stderr:
                    with self.assertRaises(SystemExit) as exc:
                        main()
                self.assertEqual(exc.exception.code, 2)
                self.assertRegex(stderr.getvalue(), error)
                self.assertFalse(output.exists())

    def test_terminal_marker_cannot_replace_missing_or_failed_evidence(self):
        trace = self.trace(60)
        for sample, replacement, message in (
            ('JAZZ RATE fields=360 hz=60 milli-fps=30000\n', '', 'Missing rate sample'),
            ('fields=360 hz=60 milli-fps=30000', 'fields=361 hz=60 milli-fps=29916', 'insufficient'),
            ('fields=360 hz=60 milli-fps=30000', 'fields=360 hz=50 milli-fps=25000', 'Invalid'),
            ('case=1 bonus=0 frames=180\nJAZZ RATE fields=360 hz=60 milli-fps=30000',
             'case=1 bonus=0 frames=180\nJAZZ RATE fields=178 hz=60 milli-fps=60674', 'Invalid'),
            ('fields=360 hz=60 milli-fps=30000', 'fields=360 hz=60 milli-fps=30001', 'Invalid'),
            ('navigation worst-fields=2', 'navigation worst-fields=3', 'navigation interval'),
            ('JAZZ RATE ui=15 page=2 frames=120\nJAZZ RATE fields=119 hz=60 milli-fps=60504\n',
             '', 'planet windows are incomplete'),
            ('case=1 bonus=0 frames=180', 'case=0 bonus=0 frames=180', 'Unexpected rendering-rate workload'),
        ):
            with self.subTest(sample=sample, replacement=replacement):
                self.assertIn(sample, trace)
                with self.assertRaisesRegex(RuntimeError, message):
                    verify_performance(trace.replace(sample, replacement, 1), self.stage, 'ntsc')

    def test_horizon_does_not_hide_a_measured_rate_failure(self):
        prefix = self.trace(50).split('JAZZ RATE case=0 bonus=1', 1)[0]
        with self.assertRaisesRegex(RuntimeError, 'did not complete the full workload'):
            verify_performance(prefix, self.stage, 'pal2')

        slow = prefix.replace('case=1 bonus=0 frames=180\n'
                              'JAZZ RATE fields=300 hz=50 milli-fps=30000',
                              'case=1 bonus=0 frames=180\n'
                              'JAZZ RATE fields=1382 hz=50 milli-fps=6512')
        with self.assertRaisesRegex(RuntimeError, r'gameplay \(1, 0\): 180 frames in 1382 fields '
                                                  r'at 50 Hz, limit 300 \(full workload did not complete\)'):
            verify_performance(slow + 'JAZZ RATE case=0 bonus=1 frames=180\n', self.stage, 'pal2')

    def test_completed_failed_roster_is_not_an_incomplete_capture(self):
        complete = self.trace(60).replace(
            'case=1 bonus=0 frames=180\nJAZZ RATE fields=360 hz=60 milli-fps=30000',
            'case=1 bonus=0 frames=180\nJAZZ RATE fields=361 hz=60 milli-fps=29916')
        complete = complete.replace('PASS: levels=2 bonus-maps=30 workloads=46',
                                    'FAIL: levels=2 bonus-maps=30 workloads=46\n'
                                    'JAZZ RATE failed-thresholds=1')
        with self.assertRaisesRegex(RuntimeError, r'full workload completed; 1 threshold failures'):
            verify_performance(complete, self.stage, 'ntsc')
        with self.assertRaisesRegex(RuntimeError, 'failure count disagrees'):
            verify_performance(complete.replace('failed-thresholds=1', 'failed-thresholds=2'),
                               self.stage, 'ntsc')

    def test_bonus_aggregate_reconciles_each_independent_present_interval(self):
        log = self.trace(60)
        final = 'JAZZ RATE bonus-final=20 frames=180 fields=360'
        split = ('JAZZ RATE bonus-visit=20 frames=94 fields=188\n'
                 'JAZZ RATE bonus-final=20 frames=86 fields=172')
        verify_performance(log.replace(final, split), self.stage, 'ntsc')
        for ledger, error in (
            ('', 'disagrees with completed visit intervals'),
            (split.replace('86 fields', '85 fields'), 'disagrees with completed visit intervals'),
            (split.replace('fields=172', 'fields=173'), 'disagrees with completed visit intervals'),
            (split.replace('bonus-final=20', 'bonus-final=21'), 'Invalid Bonus visit interval'),
            (split.replace('bonus-final=20', 'bonus-visit=20'), 'disagrees with completed visit intervals'),
            ('\n'.join(reversed(split.splitlines())), 'Invalid Bonus visit interval'),
        ):
            with self.subTest(ledger=ledger):
                with self.assertRaisesRegex(RuntimeError, error):
                    verify_performance(log.replace(final, ledger), self.stage, 'ntsc')

        # Two visits can each queue their first screen before a field boundary.
        minimum = split.replace('fields=188', 'fields=93').replace('fields=172', 'fields=85')
        sample = ('case=20 bonus=1 frames=180\n'
                  'JAZZ RATE fields=360 hz=60 milli-fps=30000')
        corrected = log.replace(final, minimum).replace(
            sample, 'case=20 bonus=1 frames=180\nJAZZ RATE fields=178 hz=60 milli-fps=60674')
        verify_performance(corrected, self.stage, 'ntsc')


class ShorelineRateTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.stage = Path(temp.name)
        jazz = self.stage / 'Jazz'
        jazz.mkdir()
        levels = [{'next_index': -1, 'secret_index': -1}] * 72
        levels[0] = {'next_index': 71, 'secret_index': -1}
        (jazz / 'levels.json').write_text(json.dumps({'episodes': [0], 'levels': levels}))

    def trace(self, hz=60, fields=360, longest=None, late=None):
        if longest is None:
            longest = 3 if fields > 360 else 2
        if late is None:
            late = max(0, fields - 360)
        return ('JAZZ RATE ui-scenes=0\n'
                'JAZZ RATE shoreline=71 camera=1,1452\n'
                'JAZZ RATE shoreline player=164,1562 warmup=30\n'
                'JAZZ RATE case=71 bonus=0 frames=180\n'
                f'JAZZ RATE fields={fields} hz={hz} milli-fps={180 * hz * 1000 // fields}\n'
                'JAZZ RATE shoreline visible=180 hardware=180\n'
                f'JAZZ RATE shoreline max-fields={longest} over-two-fields={late}\n'
                'JAZZ RATE PASS: levels=1 bonus-maps=0 workloads=1\n')

    def test_shoreline_regions_use_the_existing_aggregate_threshold(self):
        for region, hz, fields in (('ntsc', 60, 360), ('pal1', 50, 300), ('pal2', 50, 300)):
            with self.subTest(region=region):
                verify_performance(self.trace(hz, fields), self.stage, region, shoreline=True)
                with self.assertRaisesRegex(RuntimeError, 'insufficient rendering rate'):
                    verify_performance(self.trace(hz, fields + 1),
                                       self.stage, region, shoreline=True)
        with self.assertRaisesRegex(RuntimeError, 'Invalid rendering-rate sample'):
            verify_performance(self.trace(50, 300), self.stage, 'ntsc', shoreline=True)

    def test_shoreline_requires_exact_start_workload_and_all_presentations(self):
        trace = self.trace()
        for text, replacement, error in (
            ('camera=1,1452', 'camera=1,1453', 'wrong authored WORLD71 shoreline start'),
            ('player=164,1562', 'player=164,1563', 'wrong authored WORLD71 shoreline start'),
            ('warmup=30', 'warmup=0', 'wrong authored WORLD71 shoreline start'),
            ('case=71', 'case=0', 'Unexpected rendering-rate workload'),
            ('bonus=0', 'bonus=1', 'Unexpected rendering-rate workload'),
            ('frames=180', 'frames=179', 'Unexpected rendering-rate workload'),
            ('visible=180', 'visible=179', 'visible and hardware-drawn in all measured frames'),
            ('hardware=180', 'hardware=179', 'visible and hardware-drawn in all measured frames'),
            ('JAZZ RATE shoreline max-fields=2 over-two-fields=0\n',
             '', 'Missing shoreline interval summary'),
            ('max-fields=2', 'max-fields=3', 'intervals disagree'),
            ('over-two-fields=0', 'over-two-fields=1', 'intervals disagree'),
            ('over-two-fields=0', 'over-two-fields=180', 'intervals disagree'),
        ):
            with self.subTest(text=text, replacement=replacement):
                with self.assertRaisesRegex(RuntimeError, error):
                    verify_performance(trace.replace(text, replacement),
                                       self.stage, 'ntsc', shoreline=True)

    def test_average_over_30_fails_when_any_frame_misses_cadence(self):
        log = self.trace(60, 359, longest=3, late=31)
        log = log.replace('PASS: levels=1 bonus-maps=0 workloads=1',
                          'FAIL: levels=1 bonus-maps=0 workloads=1\n'
                          'JAZZ RATE failed-thresholds=1')
        with self.assertRaisesRegex(RuntimeError, 'cadence missed.*31/180 presentations'):
            verify_performance(log, self.stage, 'ntsc', shoreline=True)

    def test_shoreline_log_and_dry_world_log_are_not_interchangeable(self):
        trace = self.trace()
        dry = '\n'.join(line for line in trace.splitlines() if 'shoreline' not in line)
        verify_performance(dry, self.stage, 'ntsc', [71])
        with self.assertRaisesRegex(RuntimeError, 'wrong authored WORLD71 shoreline start'):
            verify_performance(dry, self.stage, 'ntsc', shoreline=True)
        with self.assertRaisesRegex(RuntimeError, 'Unexpected rendering-rate marker'):
            verify_performance(trace, self.stage, 'ntsc', [71])

    def test_shoreline_cli_requires_performance_and_excludes_other_scopes(self):
        for flags, error in (
            ([], '--shoreline requires --performance'),
            (['--performance', '--mode', 'raster'], '--shoreline requires --performance'),
            (['--performance', '--world', '71'], 'not allowed with argument --shoreline|'
                                                 'not allowed with argument --world'),
        ):
            with self.subTest(flags=flags):
                argv = ['run_target_smoke.py', '--shoreline', '--output-dir',
                        str(self.stage / 'unused'), *flags]
                with patch.object(sys, 'argv', argv), redirect_stderr(StringIO()) as stderr:
                    with self.assertRaises(SystemExit) as exc:
                        main()
                self.assertEqual(exc.exception.code, 2)
                self.assertRegex(stderr.getvalue(), error)


class StockDisplayTests(unittest.TestCase):
    def test_pal_core_override_does_not_qualify_an_ntsc_bios(self):
        with tempfile.TemporaryDirectory() as temp:
            run = Path(temp)
            screenshot = run / 'final.png'
            screenshot.touch()
            (run / 'metrics.json').write_text(json.dumps({
                'status': 'ok', 'exit_code': 0, 'frames_run': 180, 'video_frames': 180,
                'core_options': [{'key': key, 'value': value}
                                 for key, value in stock_options('pal1').items()],
                'screenshot_path': str(screenshot),
            }))
            boot = run / 'run.log'
            for text, observed in (('NTSC system detected\n', 'NTSC'),
                                   ('Portfolio started\n', 'no display mode')):
                with self.subTest(text=text):
                    boot.write_text(text)
                    with self.assertRaisesRegex(RuntimeError,
                                                f'reported {observed}; expected PAL'):
                        verify_run(run, 'pal1', 180)
            boot.write_text('PAL system detected\n')
            verify_run(run, 'pal1', 180)
