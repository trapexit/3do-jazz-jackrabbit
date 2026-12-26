#!/usr/bin/env python3
"""Build the production-rule test disc and prove restart persistence in Opera.

The driver controls player positions; it is not an input-driven playthrough.
Requires the same reviewed staged assets as the normal project build.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import struct
import sys
import tempfile
import time
import zlib
from typing import NamedTuple

ROOT = Path(__file__).resolve().parents[2]
COMMAND_LOG = None
sys.path.insert(0, str(ROOT / 'tools'))
from jz_scene_stream import decode_stream
from release import stage_authored_dsp, stage_private, stage_sdk_boot, verify_image_members
from runtime_assets import validate_assets, validate_launchme
from storage_journal import ColdStorageJournal, STORAGE_OPTIONS, STORAGE_PHASES


def wait_for_image_capacity(image):
    # Reflink stages need one image, not a second full asset tree. Measure
    # immediately before packing; a pre-build check can be invalidated by
    # unrelated filesystem consumers while the diagnostic compiles.
    required = 700000000
    deadline = time.monotonic() + 1200
    while shutil.disk_usage(image.parent).free < required:
        if time.monotonic() >= deadline:
            raise RuntimeError('Insufficient free space for diagnostic image: ' + str(image))
        time.sleep(30)


def pack_diagnostic(stage, image, executable, label, output, env):
    expected = {p.relative_to(stage).as_posix(): file_identity(p)
                for p in sorted(stage.rglob('*')) if p.is_file()}
    exe = file_identity(executable)
    if expected.get('LaunchMe') != exe:
        raise RuntimeError('Diagnostic stage does not contain the admitted executable')
    wait_for_image_capacity(image)
    packed = run(['3dt', 'pack', str(stage), '-o', str(image), '--volume-label', label], env)
    (output / 'pack.log').write_text(packed)
    if 'development signature' in packed.lower():
        raise RuntimeError('Diagnostic image contains a development signature')
    image_pin = file_identity(image)
    text = run(['3dt', 'verify', '--format', 'json', str(image)], env)
    (output / 'signature.json').write_text(text)
    signatures = json.loads(text)
    if len(signatures) != 1 or signatures[0]['status'] != 'valid':
        raise RuntimeError('Diagnostic image signature verification failed')
    listing = run(['3dt', 'list', '--format', 'file-offsets', str(image)], env)
    (output / 'file-offsets.log').write_text(listing)
    members, extents, tags, metadata = verify_image_members(image, stage, listing, expected)
    if file_identity(image) != image_pin:
        raise RuntimeError('Diagnostic image changed during verification')
    return {'executable': exe, 'image': image_pin, 'signature': signatures[0],
            'staged_members': expected, 'members': members, 'extents': extents,
            'romtags': tags, 'image_metadata': metadata}


def run(command, env, cwd=ROOT):
    result = subprocess.run(command, cwd=cwd, env=env, text=True,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if COMMAND_LOG is not None:
        with COMMAND_LOG.open('a') as journal:
            journal.write(json.dumps(
                {'argv': list(map(str, command)), 'cwd': str(cwd),
                 'returncode': result.returncode, 'output': result.stdout}) + '\n')
    if result.returncode:
        raise RuntimeError(result.stdout)
    return result.stdout


def file_identity(path):
    with path.open('rb') as stream:
        digest = hashlib.file_digest(stream, 'sha256').hexdigest()
    return {'bytes': path.stat().st_size, 'sha256': digest}


def record_inputs(output, devkit, args):
    normal = validate_launchme(ROOT, ROOT / 'takeme')
    receipt = output / 'normal-build.json'
    receipt.write_text(json.dumps(normal, indent=2) + '\n')
    paths = list((ROOT / 'src').glob('*'))
    paths += list((ROOT / 'tools/tests').glob('*'))
    paths += [path for path in (ROOT / 'tools').iterdir()
              if path.suffix in ('.py', '.c', '.h') or path.name == 'Makefile']
    paths += [ROOT / 'Makefile', ROOT / '.devkit-path']
    source = {str(path.relative_to(ROOT)): file_identity(path)
              for path in sorted(paths) if path.is_file()}
    assets = {str(path.relative_to(args.stage)): file_identity(path)
              for path in sorted(args.stage.rglob('*')) if path.is_file()}
    tools = [devkit / 'bin/compiler/linux/armcc',
             devkit / 'bin/compiler/linux/armasm',
             devkit / 'bin/compiler/linux/armlink',
             devkit / 'bin/tools/linux/modbin',
             devkit / 'bin/tools/linux/3dt',
             devkit / 'takeme/System/Audio/dsp/fixedmonosample.dsp',
             devkit / 'takeme/System/Kernel/boot_code',
             args.harness.resolve(), args.core.resolve(), args.bios.resolve()]
    identities = {str(path): file_identity(path) for path in tools}
    manifest = {'sources': source, 'staged_files': assets, 'tools': identities,
                'normal_build': file_identity(receipt),
                'region': args.region, 'runtime_stage': str(args.stage),
                'scope': ('Cold CEL/indexed RGB555 replay of authored WORLD71'
                          if args.mode == 'shoreline-raster' else
                          'Controlled-position production-rule checks, not an input-only campaign')}
    (output / 'inputs.json').write_text(json.dumps(manifest, indent=2) + '\n')
    return normal['link_argv']


def configured_devkit():
    return Path(os.environ.get('TDO_DEVKIT_PATH') or
                (ROOT / '.devkit-path').read_text().strip()).resolve()


def default_stock_bios(region):
    filename = 'panafz1.bin' if region == 'ntsc' else 'panafz10e-anvil.bin'
    return ROOT.parent / '3do-roms' / filename


def stock_options(region):
    return {'opera_region': region, 'opera_mem_capacity': '21',
            'opera_cpu_overclock': '1.0x (12.50Mhz)', 'opera_cd_speed': '2x',
            'opera_swi_hle': 'disabled', 'opera_high_resolution': 'disabled',
            'opera_vdlp_bypass_clut': 'disabled', 'opera_kprint': 'enabled'}


def stock_option_args(region):
    return [part for key, value in stock_options(region).items()
            for part in ('--option', key + '=' + value)]


def verify_run(directory, region, frames):
    metrics = json.loads((directory / 'metrics.json').read_text())
    if (metrics.get('status') != 'ok' or metrics.get('exit_code') != 0 or
            metrics.get('frames_run') != frames or metrics.get('video_frames') != frames):
        raise RuntimeError('Incomplete harness run; inspect ' + str(directory))
    options = {entry['key']: entry['value'] for entry in metrics['core_options']}
    if (len(options) != len(metrics['core_options']) or
            any(options.get(key) != value for key, value in stock_options(region).items())):
        raise RuntimeError('Effective core configuration differs from stock profile')
    log = (directory / 'run.log').read_text(errors='replace')
    displays = set(re.findall(r'^(NTSC|PAL) system detected[ \t]*$', log, re.M))
    display = 'NTSC' if region == 'ntsc' else 'PAL'
    if displays != {display}:
        observed = ', '.join(sorted(displays)) if displays else 'no display mode'
        raise RuntimeError(f'Portfolio reported {observed}; expected {display} for {region}; '
                           'check the BIOS in ' + str(directory))
    step = metrics.get('screenshot_every_step')
    if not Path(metrics['screenshot_path']).is_file():
        raise RuntimeError('Missing requested final presentation capture')
    if step is not None and (step <= 0 or metrics.get('screenshot_every_written') != frames // step):
        raise RuntimeError('Missing requested periodic presentation captures')
    return metrics


SMOKE_TERMINALS = {
    'mechanics-system': (3, 'clock, pause and native timing'),
    'mechanics-combat': (3, 'weapons, hostiles and guardians'),
    'mechanics-motion-player': (3, 'native player motion and death precedence'),
    'mechanics-motion-actors': (3, 'native bridges and actor vectors'),
    'events': (3, 'native generators, event children and indexed reflection'),
    'raster': (3, 'indexed raster primitive full physical history and RGB555'),
    'world-delivery': (3, 'held WORLD packets and ordered glyph retirement'),
    'campaign-prelude': (3, 'authored residency and bonus palettes'),
    'campaign-rgb6': (3, 'deferred RGB6 palette admission and fades'),
    'campaign-attract': (3, 'all four authored attract demonstrations'),
    'campaign-raster': (3, 'indexed HUD, backdrop and collision bounds'),
    'campaign-rewards': (3, 'campaign and standalone Bonus rewards'),
    'campaign-storage': (3, 'campaign checkpoint restart and fixed episode records'),
    'campaign': (3, 'transitions, rewards, all pickups, legitimate scoring and NVRAM'),
    'storage': (1, 'cold settings and campaign journal'),
    'bonus': (3, 'interactive Bonus controls and full native physical history'),
    'environment': (3, 'environment98304 transforms and real4/6/9 banks6144 members'),
    'presentation': (1, 'visible storage failures and complete episode ending timelines'),
    'audio': (1, 'original SFX ring, stereo DAC and real music worker ownership'),
    'menu-flow-campaign': (1, 'production menu campaign, save and setup'),
    'menu-flow-scenes': (1, 'production menu attract, score and scene routes'),
}


def smoke_boot_score(log, mode, *, ending=None):
    count, message = SMOKE_TERMINALS[mode]
    if ending is not None:
        message = f'visible storage failures and selected episode ending {ending}'
    outcomes = [line for line in log.splitlines() if line.startswith(
        ('JAZZ SMOKE PASS:', 'JAZZ SMOKE FAIL:'))]
    if outcomes != ['JAZZ SMOKE PASS: ' + message] * count or 'JAZZ SMOKE FAIL:' in log:
        raise RuntimeError('Missing, failed or unexpected %s terminal evidence' % mode)
    scores = re.findall(r'^SMOKE boot loaded-score=(\d+)$', log, re.M)
    if len(scores) != 1:
        raise RuntimeError('Missing or ambiguous %s boot score evidence' % mode)
    return int(scores[0])


SHORELINE_RASTER_ARMS = ('cel', 'indexed')
MENU_FLOW_ARMS = ('campaign', 'scenes')
SHORELINE_RASTER_STRIPS = ((0, 16), (16, 304), (304, 320))
SHORELINE_RASTER_ROWS = 167
SHORELINE_RASTER_CHECKPOINTS = 32
SHORELINE_RASTER_TICK_STRIDE = 1


class ShorelineState(NamedTuple):
    camera: tuple[int, int]
    player_fixed: tuple[int, int]
    water_y: int
    tick: int
    page_origin: int
    palette_progress: int


def _shoreline_checkpoint(sample, state):
    x, y = state.camera
    return (f'WORLD71 checkpoint={sample} tick={state.tick} camera=({x},{y}) '
            f'water-world-y={state.water_y} surface-row={state.water_y - y} '
            f'page-origin=0x{state.page_origin:04x}')


def _parse_shoreline_raster(log, arm, location):
    records = []
    for number, line in enumerate(log.splitlines(), 1):
        if line.startswith(('JAZZ SMOKE FAIL:', 'required asset ')):
            raise RuntimeError(f'{location}:{number}: {arm} guest failed: {line}')
        if line.startswith(('SHORE', 'enter level ', 'RSTATE', 'RLINE')):
            records.append((number, line))
    records = iter(records)

    def take(pattern, expected):
        number, line = next(records, (None, ''))
        if number is None:
            raise RuntimeError(f'{location}: incomplete {arm} shoreline capture; expected {expected}')
        match = re.fullmatch(pattern, line)
        if match is None:
            raise RuntimeError(f'{location}:{number}: {arm} expected {expected}; got {line!r}')
        return match

    begin = f'SHORE indexed={int(arm == "indexed")}'
    take(begin, f'{arm} arm start ({begin})')
    take(r'enter level 71 \(Jazz/level0071\.jlv\)', 'authored WORLD71 load')
    checkpoints = []
    for sample in range(SHORELINE_RASTER_CHECKPOINTS):
        pairs = []
        for part in range(4):
            match = take(rf'RSTATE{part} {sample} (-?\d+) (-?\d+)',
                         f'checkpoint={sample} RSTATE{part}')
            pairs.append(tuple(map(int, match.groups())))
        camera, player, (water_y, tick), (page_origin, palette) = pairs
        state = ShorelineState(camera, player, water_y, tick, page_origin, palette)
        checkpoint = _shoreline_checkpoint(sample, state)
        # The two physical ring halves share their boundary origin (0x4590).
        if (tick != 1 + sample * SHORELINE_RASTER_TICK_STRIDE or
                not 0 < water_y - camera[1] < SHORELINE_RASTER_ROWS - 1 or
                not 0x0AD4 <= page_origin <= 0x804C or palette < 0):
            raise RuntimeError(f'{location}: invalid {arm} state at {checkpoint}: {state}')
        strips = []
        for strip, (first_x, end_x) in enumerate(SHORELINE_RASTER_STRIPS):
            rows = []
            for row in range(0, SHORELINE_RASTER_ROWS, 2):
                key = (sample << 16) | (strip << 8) | row
                match = take(rf'RLINE {key:08x} ([0-9a-f]{{8}}) ([0-9a-f]{{8}})',
                             f'{checkpoint} x={first_x}..{end_x - 1} row-pair={row}')
                rows.append(int(match[1], 16))
                if row + 1 < SHORELINE_RASTER_ROWS:
                    rows.append(int(match[2], 16))
                elif match[2] != '00000000':
                    raise RuntimeError(f'{location}: {arm} unexpected padding row at {checkpoint} '
                                       f'x={first_x}..{end_x - 1} after row={row}')
            strips.append(rows)
        checkpoints.append((state, strips))
    take('SHORE matched raster census complete', 'shoreline raster completion')
    extra = next(records, None)
    if extra is not None:
        raise RuntimeError(f'{location}:{extra[0]}: unexpected {arm} record after completion: {extra[1]!r}')
    states = [state for state, _ in checkpoints]
    origins = [state.page_origin for state in states]
    if not (min(origins) < 0x4590 < max(origins) and
            len({state.camera[0] for state in states}) > 1 and
            len({state.camera[1] for state in states}) > 1 and
            len({state.water_y for state in states}) > 1):
        raise RuntimeError(f'{location}: {arm} WORLD71 capture did not cover camera motion, '
                           'moving water and both physical page selections')
    return checkpoints


def _shoreline_row_ranges(rows):
    first = last = rows[0]
    ranges = []
    for row in rows[1:] + [None]:
        if row == last + 1:
            last = row
        else:
            ranges.append(str(first) if first == last else f'{first}..{last}')
            first = last = row
    return ','.join(ranges)


def verify_shoreline_raster(cel_log, indexed_log, *, cel_location, indexed_location):
    cel = _parse_shoreline_raster(cel_log, 'cel', cel_location)
    indexed = _parse_shoreline_raster(indexed_log, 'indexed', indexed_location)
    locations = f'CEL log: {cel_location}\nExact indexed log: {indexed_location}'
    for sample, ((cel_state, _), (indexed_state, _)) in enumerate(zip(cel, indexed)):
        if cel_state != indexed_state:
            raise RuntimeError(f'Misaligned {_shoreline_checkpoint(sample, cel_state)}\n'
                               f'{locations}\nCEL state: {cel_state}\nIndexed state: {indexed_state}')

    differences = []
    for sample, ((state, cel_strips), (_, indexed_strips)) in enumerate(zip(cel, indexed)):
        surface = state.water_y - state.camera[1]
        checkpoint = _shoreline_checkpoint(sample, state)
        for (first_x, end_x), cel_rows, indexed_rows in zip(
                SHORELINE_RASTER_STRIPS, cel_strips, indexed_strips):
            scopes = {'surface': [], 'near-surface': [], 'outside shoreline band': []}
            for row, (cel_hash, indexed_hash) in enumerate(zip(cel_rows, indexed_rows)):
                if cel_hash != indexed_hash:
                    scope = ('surface' if row == surface else
                             'near-surface' if surface - 3 <= row <= surface + 4 else
                             'outside shoreline band')
                    scopes[scope].append(row)
            for scope, rows in scopes.items():
                if rows:
                    differences.append(f'{checkpoint} x={first_x}..{end_x - 1} '
                                       f'rows={_shoreline_row_ranges(rows)} scope={scope}')
    if differences:
        raise RuntimeError(f'RGB555 shoreline raster differs\n{locations}\n' + '\n'.join(differences))


def _reachable_worlds(stage):
    routes = json.loads((stage / 'Jazz/levels.json').read_text())
    reachable = set()
    pending = list(routes['episodes'])
    while pending:
        level = pending.pop()
        if level < 0 or level in reachable:
            continue
        reachable.add(level)
        entry = routes['levels'][level]
        pending.extend((entry['next_index'], entry['secret_index']))
    return reachable


def _verify_shoreline_intervals(coverage_line, interval_line, frames, fields):
    coverage = re.fullmatch(r'shoreline visible=(\d+) hardware=(\d+)', coverage_line)
    intervals = re.fullmatch(r'shoreline max-fields=(\d+) over-two-fields=(\d+)', interval_line)
    if coverage is None:
        raise RuntimeError('Missing shoreline visible/hardware summary')
    if intervals is None:
        raise RuntimeError('Missing shoreline interval summary')
    visible, hardware = map(int, coverage.groups())
    if visible != frames or hardware != frames:
        raise RuntimeError('Shoreline must be visible and hardware-drawn in all measured frames: '
                           f'{visible} visible, {hardware} hardware, {frames} measured')
    return _verify_rate_intervals(*map(int, intervals.groups()), frames, fields, 'Shoreline')


def _verify_rate_intervals(max_fields, over_two, frames, fields, label):
    # The longest interval occurs at least once; the other long intervals take at least 3 fields.
    minimum_fields = max_fields + 3 * max(0, over_two - 1)
    maximum_fields = over_two * max_fields + (frames - over_two) * min(max_fields, 2)
    if (not 0 <= over_two <= frames or not 0 < max_fields <= fields or
            (over_two > 0) != (max_fields > 2) or
            not minimum_fields <= fields <= maximum_fields):
        raise RuntimeError(f'{label} intervals disagree with measured guest fields')
    return max_fields, over_two


def _verify_rate_profile(records, frames, fields, key):
    profile = re.fullmatch(r'profile frames=([0-9]+) max-fields=([0-9]+) '
                           r'over-two-fields=([0-9]+)', next(records, ''))
    if profile is None or int(profile[1]) != frames:
        raise RuntimeError(f'Missing or invalid rate profile frame count for {key}')
    _verify_rate_intervals(int(profile[2]), int(profile[3]), frames, fields, 'Rate profile')
    if not re.fullmatch(r'profile-pit input-us=[0-9]+ advance-us=[0-9]+ '
                        r'draw-us=[0-9]+ present-us=[0-9]+', next(records, '')):
        raise RuntimeError(f'Missing or invalid rate profile guest timer probe for {key}')


def verify_performance(log, stage, region, worlds=(), *, shoreline=False,
                       bonus_maps=(), rate_profile=False, rate_screen=False):
    if rate_screen and (rate_profile or shoreline or region != 'ntsc'):
        raise ValueError('The rate screen requires NTSC gameplay without profiling')
    if bonus_maps and (shoreline or (worlds and not rate_screen)):
        raise ValueError('Focused Bonus rate is exclusive with WORLD and shoreline')
    if rate_profile and (shoreline or not (worlds or bonus_maps)):
        raise ValueError('The rate profile requires focused WORLD or Bonus cases')
    if shoreline:
        worlds = (71,)
    focused = bool(worlds or bonus_maps)
    reachable = set() if bonus_maps and not worlds else _reachable_worlds(stage)
    if worlds and not set(worlds) <= reachable:
        raise RuntimeError('Focused WORLD rate case is outside the campaign roster')
    if worlds:
        reachable = set(worlds)
    selected_bonus = set(bonus_maps) if focused else range(30)
    gameplay = {(level, 0) for level in reachable} | {(bonus, 1) for bonus in selected_bonus}
    # GameState values printed by target_performance.c; page 3 is navigation.
    navigation = {(state, 3) for state in (1, 2, 3)}
    frontend = {(state, 0) for state in (1, 2, 3, 5, 6, 7, 11, 13, 15)}
    frontend.update(((13, 1), (13, 2)))
    frontend.update(navigation)
    if focused or rate_screen:
        navigation.clear()
        frontend.clear()
    ui_marker = 'ui-scenes=%d' % len(frontend)
    roster = 'levels=%d bonus-maps=%d workloads=%d' % (
        len(reachable), len(selected_bonus), len(gameplay) + len(frontend))
    lines = [line.removeprefix('JAZZ RATE ') for line in log.splitlines()
             if line.startswith('JAZZ RATE ')]
    passed = lines[-1:] == ['PASS: ' + roster]
    failed = (len(lines) >= 2 and lines[-2] == 'FAIL: ' + roster and
              re.fullmatch(r'failed-thresholds=([1-9]\d*)', lines[-1]))
    complete = (passed or failed) and lines.count(ui_marker) == 1
    hz = 60 if region == 'ntsc' else 50
    seen = [{}, {}]
    nav = set()
    misses = []
    records = iter(lines[:-1] if passed else lines[:-2] if failed else lines)
    if shoreline:
        if (next(records, '') != ui_marker or
                next(records, '') != 'shoreline=71 camera=1,1452' or
                next(records, '') != 'shoreline player=164,1562 warmup=30'):
            raise RuntimeError('Missing or wrong authored WORLD71 shoreline start')
    for line in records:
        if line == ui_marker:
            continue
        match = re.fullmatch(r'ui=(\d+) page=(\d+) worst-frame=(\d+)', line)
        if match is not None:
            state, page, frame = map(int, match.groups())
            key = state, page
            worst = re.fullmatch(r'navigation worst-fields=(\d+)', next(records, ''))
            if (key not in navigation or key not in seen[1] or key in nav or frame >= 180 or
                    worst is None or not 0 < int(worst[1])):
                raise RuntimeError('Invalid navigation interval for ' + str(key))
            if int(worst[1]) > 2:
                misses.append(f'Invalid navigation interval for {key}: '
                              f'frame {frame} took {worst[1]} fields, limit 2')
            nav.add(key)
            continue
        visit_map = None
        visit_frames = visit_fields = 0
        visit_final = False
        while visit := re.fullmatch(r'bonus-(visit|final)=(\d+) frames=(\d+) fields=(\d+)', line):
            slot, count, elapsed = map(int, visit.groups()[1:])
            if (visit_final or (visit_map is not None and slot != visit_map) or
                    (slot, 1) not in gameplay or not 0 < count <= 180 - visit_frames or
                    elapsed < count - int(not rate_screen)):
                raise RuntimeError('Invalid Bonus visit interval: ' + line)
            visit_map = slot
            visit_frames += count
            visit_fields += elapsed
            visit_final = visit[1] == 'final'
            line = next(records, '')
        if visit_map is not None and not line and not complete:
            break
        ui = line.startswith('ui=')
        pattern = (r'ui=(\d+) page=(\d+) frames=(\d+)' if ui else
                   r'case=(\d+) bonus=(\d+) frames=(\d+)')
        match = re.fullmatch(pattern, line)
        if match is None:
            raise RuntimeError('Unexpected rendering-rate marker: ' + line)
        first, second, frames = map(int, match.groups())
        key = first, second
        planet = ui and first == 15
        if (key in seen[ui] or
                (key not in (frontend if ui else gameplay) and
                 not (not focused and not rate_screen and planet and 1 <= second <= 4)) or
                not 0 < frames <= (720 if planet and second == 0 else 180) or
                (frames != 180 and not planet)):
            raise RuntimeError('Unexpected rendering-rate workload: ' + line)
        sample = re.fullmatch(r'fields=(\d+) hz=(\d+) milli-fps=(\d+)', next(records, ''))
        if sample is None and line == lines[-1] and misses and not complete:
            break
        if sample is None:
            raise RuntimeError('Missing rate sample for ' + str(key))
        fields, frequency, milli_fps = map(int, sample.groups())
        bonus = not ui and second == 1
        if bonus:
            if not visit_final or (visit_map, visit_frames, visit_fields) != (first, frames, fields):
                raise RuntimeError('Bonus rate sample disagrees with completed visit intervals for ' +
                                   str(key))
        elif visit_map is not None:
            raise RuntimeError('Unexpected Bonus visit interval before ' + str(key))
        # The first queue of each measured interval can land before a VBL.
        # Later queues need new fields. For Bonus enforce this per visit above.
        if (fields < (1 if bonus else max(1, frames - 1)) or frequency != hz or
                milli_fps != frames * hz * 1000 // fields):
            raise RuntimeError('Invalid rendering-rate sample for ' + str(key))
        if fields * 30 > frames * hz:
            kind = 'frontend' if ui else 'gameplay'
            misses.append(f'Found insufficient rendering rate for {kind} {key}: '
                          f'{frames} frames in {fields} fields at {hz} Hz, '
                          f'limit {frames * hz // 30}')
        if shoreline:
            longest, late = _verify_shoreline_intervals(next(records, ''), next(records, ''),
                                                        frames, fields)
            if late:
                misses.append(f'Shoreline cadence missed the two-field limit: '
                              f'{late}/{frames} presentations, longest {longest} fields')
        if rate_profile:
            _verify_rate_profile(records, frames, fields, key)
        if rate_screen:
            interval_line = next(records, '')
            if invalid := re.fullmatch(r'invalid same-field=(\d+)', interval_line):
                raise RuntimeError(f'Rate screen {key}: {invalid[1]} zero-field intervals')
            score = re.fullmatch(r'screen frames=([0-9]+) max-fields=([0-9]+) '
                                 r'over-two-fields=([0-9]+)', interval_line)
            if score is None or int(score[1]) != frames:
                raise RuntimeError(f'Missing or invalid rate screen frame count for {key}')
            longest, late = _verify_rate_intervals(int(score[2]), int(score[3]), frames, fields,
                                                   'Rate screen')
            # Every queue follows a successful queue, including the warmup baseline.
            minimum = longest + 3 * max(0, late - 1) + (frames - max(1, late))
            if fields < minimum:
                raise RuntimeError(f'Rate screen intervals omit a queued field for {key}')
            if late:
                misses.append(f'Rate screen {key}: {late}/{frames} intervals over two fields, '
                              f'longest {longest}')
            elif fields != 2 * frames:
                raise RuntimeError(f'Rate screen {key}: early queue in paced sample '
                                   f'({frames} frames in {fields} fields)')
        seen[ui][key] = frames, fields
    if not complete:
        if misses:
            raise RuntimeError(misses[0] + ' (full workload did not complete)')
        raise RuntimeError('Rendering-rate gate did not complete the full workload')
    windows = sorted((page, frames, fields) for (state, page), (frames, fields) in seen[1].items()
                     if state == 15 and page != 0)
    if nav != navigation or seen[0].keys() != gameplay or not frontend <= seen[1].keys():
        raise RuntimeError('Rendering-rate workload membership or planet windows are incomplete')
    if not focused and not rate_screen and (
            not windows or [p for p, _, _ in windows] != list(range(1, len(windows) + 1)) or
            any(n != 180 for _, n, _ in windows[:-1]) or
            sum(n for _, n, _ in windows) != seen[1][15, 0][0] or
            sum(f for _, _, f in windows) > seen[1][15, 0][1]):
        raise RuntimeError('Rendering-rate workload membership or planet windows are incomplete')
    if failed and int(failed[1]) != len(misses):
        raise RuntimeError('Rendering-rate failure count disagrees with measured thresholds')
    if misses:
        summary = f' (full workload completed; {len(misses)} threshold failures)' if failed else ''
        raise RuntimeError(misses[0] + summary)


def ending_crc_source(stage, *, ending=None):
    routes = json.loads((stage / 'Jazz/levels.json').read_text())
    values = []
    spans = []
    prefixes = [episode['end_prefix'] for episode in routes['episode_metadata']]
    if ending is None:
        prefixes.extend(('Jazz/startup', 'Jazz/bonus', 'Jazz/endlevel'))
    for scene, prefix in enumerate(prefixes):
        if ending is not None and scene + 1 != ending:
            continue
        path = stage / (prefix + '.json')
        for page, metadata in enumerate(json.loads(path.read_text())):
            if metadata['frames'] <= 1:
                continue
            animation = stage / (prefix + str(page) + '.anm')
            data = animation.read_bytes()
            crcs = [zlib.crc32(frame) & 0xffffffff
                    for frame in decode_stream(data, gain=255)]
            if (len(crcs) != metadata['frames'] or
                    len(metadata['rgb555_crcs']) != metadata['frames']):
                raise RuntimeError('Incomplete independent ending-frame fingerprints: ' + str(path))
            half = decode_stream(data, gain=128)
            spans.append((scene, page, len(values), len(crcs),
                          zlib.crc32(half[len(crcs) // 2]), zlib.crc32(half[-1])))
            values.extend(crcs)
    source = ['#include "game.h"', 'static const u32 kCrcs[] = {']
    for first in range(0, len(values), 8):
        source.append('  ' + ', '.join('0x%08XU' % value for value in values[first:first + 8]) + ',')
    source += ['};', 'typedef struct { u32 scene, page, first, count, middle, final; } CrcSpan;',
               'static const CrcSpan kSpans[] = {']
    source += ['  {%dU, %dU, %dU, %dU, 0x%08XU, 0x%08XU},' % span for span in spans]
    source += ['};', 'u32 ending_smoke_expected_crc(u32 scene_, u32 page_, u32 frame_)',
               '{', '  u32 i;', '  for(i = 0; i < sizeof(kSpans) / sizeof(kSpans[0]); i++)',
               '    if(kSpans[i].scene == scene_ && kSpans[i].page == page_ && frame_ < kSpans[i].count)',
               '      return kCrcs[kSpans[i].first + frame_];',
               '  game_asset_panic("Jazz/ending-crc", "fixture frame index");',
               '  return 0;', '}']
    source += ['u32 ending_smoke_expected_half_crc(u32 scene_, u32 page_, int final_)',
               '{', '  u32 i;', '  for(i = 0; i < sizeof(kSpans) / sizeof(kSpans[0]); i++)',
               '    if(kSpans[i].scene == scene_ && kSpans[i].page == page_)',
               '      return final_ ? kSpans[i].final : kSpans[i].middle;',
               '  game_asset_panic("Jazz/ending-crc", "fixture fade frame index");',
               '  return 0;', '}']
    return '\n'.join(source) + '\n'



def write_audio_fixtures(stage):
    for name, frames, phase in (('STEREO', 8190, False), ('STEREOODD', 8189, False),
                                ('PHASE', 8190, True), ('PHASEODD', 8189, True)):
        data = bytearray(2048)
        struct.pack_into('>4sIII', data, 0, b'M3B1', 44100, 2, frames * 4)
        position = 0
        # Preserve the tiny final packet inside its safe DMA owner, independent
        # of the production codec's owner planner.
        for packets in ((4094,), (4030,), (64, frames - 8188)):
            for channel in range(2):
                begin = position
                for count in packets:
                    data.extend(struct.pack('>H', count))
                    if phase:
                        values = [(((index * 97 + 1234) % 24000) - 12000)
                                  if channel == 0 else
                                  (((index * 173 + 6543) % 16000) - 8000)
                                  for index in range(begin, begin + count)]
                        data.extend(struct.pack('>%dh' % count, *values))
                    else:
                        data.extend(struct.pack('>h', 12000 if channel == 0 else -8000) * count)
                    if not (count & 1):
                        data.extend(b'\0\0')
                    begin += count
            position += sum(packets)
        data.extend(bytes(-len(data) % 2048))
        (stage / 'Jazz/MUS' / (name + '.MUS')).write_bytes(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--harness', type=Path,
                        default=ROOT.parent / 'opera-libretro/opera-test-harness')
    parser.add_argument('--core', type=Path,
                        default=ROOT.parent / 'opera-libretro/opera_libretro.so')
    parser.add_argument('--bios', type=Path,
                        help='regional BIOS override; defaults to FZ-1 on NTSC '
                             'or European FZ-10E ANVIL on PAL')
    parser.add_argument('--output-dir', type=Path, required=True)
    parser.add_argument('--stage', type=Path, default=ROOT / 'takeme',
                        help='canonical runtime data tree; the game executable is built separately')
    parser.add_argument('--region', choices=('ntsc', 'pal1', 'pal2'), default='ntsc')
    parser.add_argument('--frames', type=int,
                        help='override the guest-field horizon (rate: 360000, events: 58000, '
                             'environment: 26000, mechanics: 300000, raster: 240000, '
                             'shoreline-raster: 2700 per arm)')
    parser.add_argument('--performance', action='store_true',
                        help='Enforce 30 rendered FPS across 120 workloads plus planet windows, '
                             'and at most two video fields per menu-navigation frame')
    parser.add_argument('--world', type=int, action='append', default=[],
                       help='With --performance, time only this reachable WORLD (repeatable); '
                            'not a full release rate gate')
    parser.add_argument('--shoreline', action='store_true',
                       help='With --performance, require WORLD71 shoreline at 30 FPS '
                            'with no presentation over two fields')
    parser.add_argument('--bonus-map', type=int, choices=range(30), action='append',
                       default=[], metavar='N',
                       help='With --performance, time only Bonus map N (0-29, repeatable); '
                            'not a full release rate gate')
    parser.add_argument('--rate-profile', action='store_true',
                        help='Add a guest timer probe to focused WORLD or Bonus rate runs')
    parser.add_argument('--profile', action='store_true',
                        help='With --performance --rate-profile, add JAZZ_PROFILE phase '
                             'instrumentation (LDPROF/HWPROF) to focused WORLD/Bonus runs')
    parser.add_argument('--rate-screen', action='store_true',
                        help='NTSC gameplay: show final measured scores (D-pad Left/Right). '
                             'Repeat --world and/or --bonus-map, or omit both for all campaign '
                             'worlds and all 30 bonus maps. Requires two fields per queue.')
    parser.add_argument('--mode', choices=('mechanics', 'mechanics-system', 'mechanics-combat',
                                          'mechanics-motion', 'mechanics-motion-player',
                                          'mechanics-motion-actors', 'events', 'raster',
                                          'shoreline-raster',
                                          'world-delivery', 'campaign', 'campaign-main', 'campaign-prelude', 'campaign-rgb6', 'campaign-raster',
                                          'campaign-attract', 'campaign-rewards', 'campaign-storage',
                                          'storage', 'bonus', 'environment', 'presentation', 'audio', 'menu-flow'),
                        help='Run one diagnostic slice or mechanics cohort; shoreline-raster '
                             'compares two cold boots and is not in the default suite')
    parser.add_argument('--ending', type=int, choices=range(1, 11),
                        help='With --mode presentation, check only this ending (1–10); '
                             'not a full presentation qualification')
    parser.add_argument('--skip-build', action='store_true',
                        help='Use production objects already rebuilt for this integration')
    args = parser.parse_args()
    if args.ending is not None and (args.mode != 'presentation' or args.performance):
        parser.error('--ending requires --mode presentation without --performance')
    if args.world and (not args.performance or args.mode):
        parser.error('--world requires --performance without --mode')
    if args.shoreline and (not args.performance or args.mode):
        parser.error('--shoreline requires --performance without --mode')
    if args.bonus_map and (not args.performance or args.mode):
        parser.error('--bonus-map requires --performance without --mode')
    if args.rate_screen and (not args.performance or args.mode or args.region != 'ntsc' or
                             args.shoreline or args.rate_profile):
        parser.error('--rate-screen requires NTSC --performance without --mode, --shoreline '
                     'or --rate-profile')
    if args.shoreline and (args.world or args.bonus_map):
        parser.error('--shoreline not allowed with argument --world or --bonus-map')
    if args.world and args.bonus_map and not args.rate_screen:
        parser.error('--world not allowed with argument --bonus-map without --rate-screen')
    if len(set(args.bonus_map)) != len(args.bonus_map):
        parser.error('--bonus-map indices must not repeat')
    if args.rate_profile and not (args.world or args.bonus_map):
        parser.error('--rate-profile requires --performance with --world or --bonus-map')
    if args.profile and not args.rate_profile:
        parser.error('--profile requires --rate-profile')
    if args.mode == 'shoreline-raster' and args.performance:
        parser.error('--mode shoreline-raster cannot be combined with --performance')
    standalone_campaign = args.mode == 'campaign-main'
    if standalone_campaign:
        args.mode = 'campaign'
    if args.bios is None:
        args.bios = default_stock_bios(args.region)
    args.stage = args.stage.resolve(strict=True)
    if args.world:
        worlds = set(args.world)
        if len(worlds) != len(args.world):
            parser.error('--world indices must not repeat')
        unreachable = worlds - _reachable_worlds(args.stage)
        if unreachable:
            parser.error('not in the campaign roster: ' + ', '.join(map(str, sorted(unreachable))))
    output = args.output_dir.resolve()
    output.mkdir(parents=True, exist_ok=False)
    global COMMAND_LOG
    COMMAND_LOG = output / 'commands.jsonl'
    if args.performance:
        # Rate qualification includes menus and Bonus. Reject stale authored
        # inputs before building or spending a full regional guest horizon on
        # an image that cannot enter the workload.
        with tempfile.TemporaryDirectory(prefix='rate-assets-', dir=output) as verification:
            asset_proof = validate_assets(ROOT, args.stage, Path(verification))
        (output / 'runtime-assets.json').write_text(json.dumps(asset_proof, indent=2) + '\n')
    devkit = configured_devkit()
    env = os.environ.copy()
    env['TDO_DEVKIT_PATH'] = str(devkit)
    env['PATH'] = ':'.join([str(devkit / 'bin/compiler/linux'),
                            str(devkit / 'bin/tools/linux'), env['PATH']])
    # Included drivers and separately linked owners must share current headers.
    build_log = 'Using explicitly prebuilt production objects.\n' if args.skip_build else \
        run(['make', '-j2', 'launchme'], env)
    (output / 'build.log').write_text(build_log)
    production_link = record_inputs(output, devkit, args)
    root_output = output
    modes = ('rate',) if args.performance else (
        (args.mode,) if args.mode else ('mechanics', 'events', 'raster', 'world-delivery',
                                      'campaign', 'storage', 'bonus', 'environment',
                                      'presentation', 'audio'))
    # Independent cold fixtures keep unrelated diagnostic code out of the
    # campaign's stock PCM reservation.
    expanded_modes = []
    for mode in modes:
        if mode == 'mechanics':
            expanded_modes.extend(('mechanics-system', 'mechanics-combat',
                                   'mechanics-motion-player', 'mechanics-motion-actors'))
        elif mode == 'mechanics-motion':
            expanded_modes.extend(('mechanics-motion-player', 'mechanics-motion-actors'))
        elif mode == 'campaign':
            if not standalone_campaign:
                expanded_modes.extend(('campaign-attract', 'campaign-prelude', 'campaign-rgb6', 'campaign-raster'))
            expanded_modes.extend(('campaign-rewards', 'campaign-storage', 'campaign'))
        else:
            expanded_modes.append(mode)
    modes = tuple(expanded_modes)
    arms = {'shoreline-raster': SHORELINE_RASTER_ARMS, 'menu-flow': MENU_FLOW_ARMS}
    runs = ((mode, arm) for mode in modes for arm in arms.get(mode, (None,)))
    shoreline_logs = {}
    shoreline_stage = None
    for mode, arm in runs:
        shore_arm = arm if mode == 'shoreline-raster' else None
        menu_arm = arm if mode == 'menu-flow' else None
        # The complete raster grid alone needs over 106,000 stock NTSC
        # fields of SDK memcmp work; a 90,000-field boot cannot finish it.
        # The stock environment run needs more than 18,000 fields to finish
        # the complete authored palette corpus and all three loaded-world cases.
        # Stock NTSC finishes the collision prelude after 29,000 fields and
        # needs over 90,000 per campaign boot to finish the episode record.
        # The completed NTSC/PAL rate runs used 360,000 fields. The old
        # 90,000 limit stopped in the WORLD roster, before all Bonus cases.
        default_frames = {'mechanics-system': 300000, 'mechanics-combat': 300000,
                          'mechanics-motion-player': 300000, 'mechanics-motion-actors': 300000,
                          'rate': 360000, 'raster': 240000,
                          'world-delivery': 12000, 'shoreline-raster': 2700,
                          'events': 58000, 'bonus': 90000, 'environment': 26000,
                          'campaign-attract': 36000,
                          'campaign-prelude': 36000, 'campaign-rgb6': 36000, 'campaign-raster': 36000, 'campaign': 120000,
                          'campaign-rewards': 36000, 'campaign-storage': 36000,
                          'storage': 1200, 'presentation': 90000, 'menu-flow': 120000}.get(mode, 18000)
        if args.shoreline:
            default_frames = 6000
        elif args.world or args.bonus_map:
            default_frames = 12000 + 2500 * (len(args.world) + len(args.bonus_map))
        frames = args.frames if args.frames is not None else default_frames
        # NTSC mechanics and both PAL raster runs reached guest terminals
        # before the old watchdog but did not record their full horizons.
        # PAL2 Bonus passed its guest checks but reached only 74,113 of
        # 90,000 fields in 600 host seconds. Keep the full guest horizon.
        wall_timeout = {'mechanics-system': 3000, 'mechanics-combat': 3000,
                        'mechanics-motion-player': 3000, 'mechanics-motion-actors': 3000,
                        'rate': 2400, 'raster': 3300,
                        'storage': 30, 'shoreline-raster': 45, 'presentation': 1800,
                        'menu-flow': 1800, 'campaign': 1100, 'bonus': 1200}.get(mode, 600)
        output = root_output if args.performance else root_output / mode
        if arm is not None:
            output /= arm
            output.mkdir(parents=True)
        elif not args.performance:
            output.mkdir()
        # Stock Opera namespaces per-game NVRAM by the disc basename.
        # The storage and scoring fixtures use separate paths, but one title.
        labels = {'mechanics-motion-player': 'JazzSmokeMotionPlayer',
                  'mechanics-motion-actors': 'JazzSmokeMotionActors',
                  'campaign-storage': 'JazzSmokeCampaign'}
        if shore_arm is not None:
            label = 'JazzShoreCEL' if shore_arm == 'cel' else 'JazzShoreIndexed'
        elif menu_arm is not None:
            label = 'JazzSmokeMenu' + menu_arm.title()
        else:
            label = 'JazzRate' if args.performance else labels.get(mode, 'JazzSmoke' + mode.title())
        storage_mode = mode == 'storage'
        with tempfile.TemporaryDirectory(prefix='jazz-target-smoke-',
                                         dir=output if storage_mode or shore_arm is not None else None) as temp:
            temp = Path(temp)
            obj = temp / 'smoke.o'
            exe = output / 'LaunchMe'
            flags = ['armcc', '-O2', '-DNDEBUG=1', '-zpno_check_stack', '-bigend',
                     '-za1', '-zi4', '-fa', '-fh', '-fx', '-fpu', 'none', '-arch', '3',
                     '-apcs', '3/32/nofp/swst/wide/softfp',
                     '-I' + str(devkit / 'include'),
                     '-I' + str(devkit / 'include/3do'),
                     '-I' + str(devkit / 'include/community'),
                     '-I' + str(ROOT / 'src')]
            flags.append('-I' + str(devkit / 'include/ttl'))
            if args.ending is not None:
                flags.append(f'-DJAZZ_SMOKE_ENDING={args.ending}')
            if menu_arm is not None:
                flags.append(f'-DJAZZ_SMOKE_MENU_{menu_arm.upper()}=1')
            if args.shoreline:
                flags.append('-DJAZZ_RATE_SHORELINE=1')
            elif args.world:
                flags.append('-DJAZZ_RATE_WORLDS=' + ','.join(map(str, sorted(args.world))))
            if args.bonus_map:
                flags.append('-DJAZZ_RATE_BONUS_MAPS=' + ','.join(map(str, sorted(args.bonus_map))))
            if args.rate_screen:
                cases = (len(args.world) + len(args.bonus_map) or
                         len(_reachable_worlds(args.stage)) + 30)
                flags.append(f'-DJAZZ_RATE_SCREEN={cases}')
            if args.rate_profile:
                flags.append('-DJAZZ_RATE_PROFILE=1')
            if args.profile:
                flags.append('-DJAZZ_PROFILE=1')
            # These larger fixture images must retain stock contiguous PCM/atlas
            # reservations; reduce only their compiled code, never asset capacity.
            # The rate-screen driver is also sectioned: its resident review/sweep
            # code otherwise crowds out SfxInit's required contiguous 198656-byte
            # MEMTYPE_AUDIO PCM bucket (the same admission class as the fixture
            # modes). Field timing is VBL hardware-counted, so -Ospace does not
            # perturb the measurement.
            if (not args.performance and mode in ('mechanics-system', 'mechanics-combat',
                                                  'mechanics-motion-player',
                                                  'mechanics-motion-actors', 'events', 'raster',
                                                  'campaign', 'campaign-attract', 'campaign-prelude',
                                                  'campaign-rgb6',
                                                  'campaign-raster', 'bonus', 'campaign-rewards', 'campaign-storage',
                                                  'presentation', 'audio', 'menu-flow',
                                                  'environment')) or args.rate_screen:
                flags.append('-Ospace')
            # The existing armlink -remove pass discards uncalled per-function areas.
            if mode in ('mechanics-system', 'mechanics-combat', 'mechanics-motion-player',
                        'mechanics-motion-actors', 'events', 'campaign',
                        'campaign-attract', 'campaign-prelude', 'campaign-rgb6', 'campaign-raster', 'bonus',
                        'campaign-rewards', 'campaign-storage',
                        'presentation', 'audio', 'menu-flow', 'environment') or args.rate_screen:
                flags.append('-zo')
            objects = [obj]
            io_mode = mode in ('audio', 'presentation', 'menu-flow')
            event_mode = mode == 'events'
            raster_mode = mode in ('raster', 'world-delivery', 'shoreline-raster')
            bonus_mode = mode == 'bonus'
            mechanics_mode = mode.startswith('mechanics-')
            environment_mode = mode == 'environment'
            driver = ROOT / 'tools/tests' / (
                'target_performance.c' if args.performance else
                ('target_storage_smoke.c' if storage_mode else
                 ('target_io_smoke.c' if io_mode else
                  ('target_raster_smoke.c' if raster_mode else
                   ('target_event_smoke.c' if event_mode else
                    ('target_bonus_smoke.c' if bonus_mode else
                     ('target_environment_smoke.c' if environment_mode else 'target_smoke.c')))))))
            if shore_arm is not None:
                driver = ROOT / 'tools/tests/target_shoreline_raster.c'
                flags.append(f'-DJAZZ_SHORELINE_INDEXED={int(shore_arm == "indexed")}')
            elif not args.performance and not storage_mode:
                if mode == 'campaign-attract':
                    flags.extend(('-DJAZZ_SMOKE_CAMPAIGN=1', '-DJAZZ_SMOKE_CAMPAIGN_ATTRACT=1'))
                elif mode == 'campaign-prelude':
                    flags.extend(('-DJAZZ_SMOKE_CAMPAIGN=1', '-DJAZZ_SMOKE_CAMPAIGN_PRELUDE=1'))
                elif mode == 'campaign-rgb6':
                    flags.extend(('-DJAZZ_SMOKE_CAMPAIGN=1', '-DJAZZ_SMOKE_CAMPAIGN_RGB6=1'))
                elif mechanics_mode:
                    flags.extend(('-DJAZZ_SMOKE_MECHANICS=1',
                                  '-DJAZZ_SMOKE_' +
                                  ('MECHANICS_MOTION' if mode.startswith('mechanics-motion-') else
                                   mode.replace('-', '_').upper()) + '=1'))
                    if mode.startswith('mechanics-motion-'):
                        flags.append('-DJAZZ_SMOKE_' + mode.replace('-', '_').upper() + '=1')
                else:
                    flags.append('-DJAZZ_SMOKE_' + mode.replace('-', '_').upper() + '=1')
            compile_log = run(flags + ['-c', str(driver), '-o', str(obj)], env)
            modules = ['main'] if io_mode else (
                ['main', 'level'] if event_mode or raster_mode or environment_mode or
                mechanics_mode else ['main', 'level', 'bonus'])
            if mechanics_mode:
                modules += ['native_actor', 'player']
            if not args.performance and not storage_mode:
                if event_mode:
                    modules += ['pickup', 'boss']
                    fixture = ROOT / 'tools/tests/event_pipeline_smoke.inc'
                    source = temp / 'boss_fixture.c'
                    source.write_text('#define JAZZ_SMOKE_BOSS_FIXTURE\n#include "' +
                                      str(ROOT / 'src/boss.c') +
                                      '"\n#include "' + str(fixture) + '"\n')
                    fixture_obj = temp / 'boss_fixture.o'
                    compile_log += run(flags + ['-c', str(source), '-o', str(fixture_obj)], env)
                    objects.append(fixture_obj)
                elif environment_mode:
                    modules.append('pickup')
                elif not io_mode and not bonus_mode and not environment_mode and not raster_mode:
                    modules += ['pickup', 'boss', 'bullets']
                    fixture = ROOT / 'tools/tests/hostile_smoke.inc'
                    for name in ('boss', 'bullet'):
                        source = temp / (name + '_fixture.c')
                        source.write_text('#define JAZZ_SMOKE_' + name.upper() +
                                          '_FIXTURE\n#include "' + str(fixture) + '"\n')
                        fixture_obj = temp / (name + '_fixture.o')
                        compile_log += run(flags + ['-c', str(source), '-o', str(fixture_obj)], env)
                        objects.append(fixture_obj)
                extra_fixtures = {
                    'presentation': [('menu', 'storage_smoke.inc', 'MENU'),
                                     ('title', 'ending_smoke.inc', 'TITLE')],
                    'menu-flow': [('menu', 'menu_flow_smoke.inc', 'MENU'),
                                  ('title', 'menu_flow_title_smoke.inc', 'TITLE')],
                    'audio': [('music', 'music_smoke.inc', 'MUSIC'),
                              ('audio', 'audio_smoke.inc', 'AUDIO')],
                }
                for module, include, macro in extra_fixtures.get(mode, []):
                    source = temp / (module + '_fixture.c')
                    fixture = ROOT / 'tools/tests' / include
                    source.write_text('#define JAZZ_SMOKE_' + macro +
                                      '_FIXTURE\n#include "' + str(fixture) + '"\n')
                    fixture_obj = temp / (module + '_fixture.o')
                    compile_log += run(flags + ['-c', str(source), '-o', str(fixture_obj)], env)
                    objects.append(fixture_obj)
                    modules.append(module)
                if mode == 'presentation':
                    source = temp / 'ending_crc.c'
                    source.write_text(ending_crc_source(args.stage, ending=args.ending))
                    fixture_obj = source.with_suffix('.o')
                    compile_log += run(flags + ['-c', str(source), '-o', str(fixture_obj)], env)
                    objects.append(fixture_obj)
            link = production_link.copy()
            if storage_mode:
                owners = {'build/save.c.o', 'build/newgame_save.c.o'}
                if not owners.issubset(link):
                    raise RuntimeError('Production Makefile link plan omits a storage owner')
                link = [arg for arg in link if not arg.startswith('build/') or arg in owners]
            else:
                if 'build/native_actor.c.o' not in link:
                    raise RuntimeError('Production Makefile link plan omits native_actor.c')
                included = {'build/' + name + '.c.o' for name in modules}
                link = [arg for arg in link if arg not in included]
            if args.profile and args.performance:
                # The profiled driver (#include main/level/bonus) and the
                # separately linked owners share headers whose structs carry
                # #ifdef JAZZ_PROFILE fields (NativeHw shifts 'active' by the
                # profiler counters). Recompile every linked production object
                # with the same JAZZ_PROFILE setting so all sides agree on the
                # layout. The production build receipts stay non-profiled; this
                # only affects the diagnostic link.
                for arg in list(link):
                    if arg.startswith('build/') and arg.endswith('.c.o'):
                        source = ROOT / 'src' / Path(arg).with_suffix('').name
                        replacement = temp / Path(arg).name
                        compile_log += run(flags + ['-c', str(source),
                                                    '-o', str(replacement)], env)
                        link[link.index(arg)] = str(replacement)
            link[link.index('-o') + 1] = str(exe)
            link.extend(map(str, objects))
            # A sectioned driver cannot discard unreachable areas inside reused
            # monolithic objects. Section every C owner in these oversized fixtures.
            if mode in ('mechanics-system', 'mechanics-combat', 'mechanics-motion-player',
                        'mechanics-motion-actors', 'events', 'campaign',
                        'campaign-attract', 'campaign-prelude', 'campaign-rgb6', 'campaign-raster', 'bonus',
                        'campaign-rewards', 'campaign-storage',
                        'presentation', 'audio', 'menu-flow', 'environment'):
                replacements = {}
                for arg in link:
                    if arg.startswith('build/') and arg.endswith('.c.o'):
                        source = ROOT / 'src' / Path(arg).with_suffix('').name
                        replacement = temp / Path(arg).name
                        owner_flags = flags
                        if mode == 'presentation' and arg == 'build/scene_animation.c.o':
                            # Qualify the shipping -O2 decoder, not an -Ospace-only variant.
                            owner_flags = [flag for flag in flags if flag != '-Ospace']
                        compile_log += run(owner_flags + ['-c', str(source), '-o', str(replacement)], env)
                        replacements[arg] = str(replacement)
                link = [replacements.get(arg, arg) for arg in link]
            (output / 'compile.log').write_text(compile_log)
            (output / 'link.log').write_text(run(link, env))
            run(['modbin', '--name=' + label, '--stack=8192', str(exe), str(exe)], env)
            header = exe.read_bytes()[:256]
            if (len(header) != 256 or header[0x2c] != 0x40 or
                    int.from_bytes(header[:4], 'big') != 0xE1A00000):
                raise RuntimeError('Invalid 3DO executable header')
            words = {name: int.from_bytes(header[offset:offset + 4], 'big')
                     for name, offset in (('ro', 0x14), ('rw', 0x18),
                                          ('zi', 0x20), ('stack', 0xa8))}
            if words['stack'] != 8192:
                raise RuntimeError('Diagnostic stack metadata differs from requested size')
            words['resident_section_lower_bound'] = words['ro'] + words['rw'] + words['zi']
            if words['resident_section_lower_bound'] >= 2 * 1024 * 1024:
                raise RuntimeError('Diagnostic image resident sections exceed stock DRAM')
            (output / 'modbin.log').write_text(run(['modbin', str(exe)], env))
            (output / 'aif.json').write_text(json.dumps(words, indent=2) + '\n')
            stage = temp / 'stage'
            stage_private(args.stage, stage, executable=exe)
            boot_proof = stage_sdk_boot(stage, devkit / 'takeme/System/Kernel/boot_code')
            (output / 'sdk-boot.json').write_text(json.dumps(boot_proof, indent=2) + '\n')
            dsp_proof = stage_authored_dsp(
                stage, ROOT / 'tools/stereo_dsp.py',
                devkit / 'takeme/System/Audio/dsp/fixedmonosample.dsp')
            (output / 'authored-dsp.json').write_text(json.dumps(dsp_proof, indent=2) + '\n')
            if mode == 'audio':
                write_audio_fixtures(stage)
            image = output / (label + '.iso')
            artifacts = pack_diagnostic(stage, image, exe, label, output, env)
            (output / 'artifacts.json').write_text(json.dumps(
                {**artifacts, 'bootstrap_romtag': {'type': 0x0d, 'version': 2, 'revision': 5},
                 'diagnostic_stack_bytes': 8192,
                 'shipping_stack_bytes': 8192}, indent=2) + '\n')
            if shore_arm is not None:
                members = artifacts['staged_members']
                if shoreline_stage is None:
                    shoreline_stage = members
                else:
                    changed = sorted(member for member in shoreline_stage.keys() | members.keys()
                                     if member != 'LaunchMe' and
                                     shoreline_stage.get(member) != members.get(member))
                    if changed:
                        raise RuntimeError('Shoreline arms staged different data: ' + ', '.join(changed))
            # The snapshot is written by the smaller storage fixture, then
            # independently cold-loaded alongside the earned episode record.
            work = (root_output / 'campaign-work' if mode in ('campaign-storage', 'campaign')
                    else output / 'work')
            saved_score = None
            numbers = (1, 2) if mode == 'campaign' else (1,)
            extra_options = []
            if storage_mode:
                journal = ColdStorageJournal(work, image)
                numbers = range(1, len(STORAGE_PHASES) + 1)
                extra_options = [part for key, value in STORAGE_OPTIONS.items()
                                 for part in ('--option', key + '=' + value)]
            for number in numbers:
                directory = output / ('run' + str(number))
                result = run([str(args.harness.resolve()),
                              '--core', str(args.core.resolve()), '--bios',
                              str(args.bios.resolve()), '--title', str(image),
                              '--frames', str(frames), '--wall-timeout',
                              str(wall_timeout),
                              '--work-dir', str(work), '--output-dir', str(directory),
                              '--screenshot', str(directory / 'final.png'),
                              *([] if args.performance or shore_arm is not None else
                                ['--screenshot-every', '500=' + str(directory / 'frames')]),
                              *(['--audio', str(directory / 'audio.wav')]
                                if mode == 'audio' else []),
                              *extra_options,
                              *stock_option_args(args.region)], env,
                             cwd=args.harness.resolve().parent)
                print(result.strip())
                log = (directory / 'run.log').read_text(errors='replace')
                metrics = verify_run(directory, args.region, frames)
                if file_identity(image) != artifacts['image']:
                    raise RuntimeError('Diagnostic image changed while running')
                if shore_arm is not None:
                    if metrics.get('title_path') != str(image) or metrics.get('work_dir') != str(work):
                        raise RuntimeError(f'Shoreline {shore_arm} run used the wrong image or work directory')
                    shoreline_logs[shore_arm] = log, directory / 'run.log'
                    continue
                if args.performance:
                    for line in log.splitlines():
                        if 'JAZZ RATE' in line:
                            print(line)
                    verify_performance(log, args.stage, args.region, args.world,
                                       shoreline=args.shoreline, bonus_maps=args.bonus_map,
                                       rate_profile=args.rate_profile, rate_screen=args.rate_screen)
                    continue
                try:
                    terminal_mode = f'{mode}-{menu_arm}' if menu_arm is not None else mode
                    boot_score = smoke_boot_score(log, terminal_mode, ending=args.ending)
                except RuntimeError as error:
                    raise RuntimeError('%s; inspect %s' % (error, directory)) from error
                if mode == 'campaign':
                    if 'SMOKE boot campaign-snapshot=retained' not in log:
                        raise RuntimeError('Campaign did not load the independent storage fixture snapshot')
                    submitted = [int(line.split('SMOKE qualifying total=')[1].split()[0])
                                 for line in log.splitlines()
                                 if 'SMOKE qualifying total=' in line]
                    if number == 1:
                        if not submitted:
                            raise RuntimeError('Campaign did not submit its real qualifying total')
                        saved_score = submitted[-1]
                    elif boot_score != saved_score:
                        raise RuntimeError('Restart did not load the previously submitted score')
                if storage_mode:
                    journal.check_boot(number, log, metrics, directory)
                # Match the shipping stack request; this does not measure peak use.
                print('PASS', mode if arm is None else f'{mode}/{arm}', 'run', number, 'boot score', boot_score,
                      'frames', metrics.get('frames_run'))
    if args.mode == 'shoreline-raster':
        cel_log, cel_location = shoreline_logs['cel']
        indexed_log, indexed_location = shoreline_logs['indexed']
        verify_shoreline_raster(cel_log, indexed_log,
                                cel_location=cel_location, indexed_location=indexed_location)
        print('PASS: authored WORLD71 CEL vs indexed RGB555 at all 32 matched paints')
    elif args.shoreline:
        print('PASS: authored WORLD71 hardware shoreline at least 30 rendered FPS')
    elif args.rate_screen:
        print('PASS: selected NTSC gameplay cases in Opera; every presentation interval '
              'exactly two fields. Physical results must be read on the console.')
    elif args.rate_profile:
        kind, cases = ('WORLD', args.world) if args.world else ('Bonus', args.bonus_map)
        print(f'PASS: focused {kind} rate cases at least 30 rendered FPS with guest timer '
              'probe enabled: ' + ', '.join(map(str, sorted(cases))))
    elif args.bonus_map:
        print('PASS: focused Bonus rate cases at least 30 rendered FPS: ' +
              ', '.join(map(str, sorted(args.bonus_map))))
    elif args.world:
        print('PASS: focused WORLD rate cases at least 30 rendered FPS: ' +
              ', '.join(map(str, sorted(args.world))))
    elif args.performance:
        print('PASS: 120 workloads plus planet windows at least 30 rendered FPS; '
              'menu navigation at most two fields per frame on stock 12.5-MHz, '
              '2-MiB DRAM/1-MiB VRAM, 2x-CD 3DO')
    else:
        if args.ending is not None:
            print(f'PASS: focused ending {args.ending} only (not full presentation qualification)')
            return
        print('PASS: native diagnostic slices:', ', '.join(modes))


if __name__ == '__main__':
    main()
