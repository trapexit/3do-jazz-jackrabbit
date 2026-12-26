#!/usr/bin/env python3
"""Compare native48 event rules to a frozen native48 pickup.c on identical assets.

The frozen owner must implement the current native contract without compatibility
forwarders. This checks finite state/output fingerprints, not FPS or universal
behavioral equivalence.
"""
import argparse
import json
import os
from pathlib import Path
import tempfile

from run_target_smoke import (ROOT, configured_devkit, default_stock_bios, file_identity,
                              pack_diagnostic, record_inputs, run, stock_option_args, verify_run)
from release import stage_authored_dsp, stage_private, stage_sdk_boot


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--baseline-pickup', type=Path, required=True,
                        help='frozen native48 C owner; its matching header is also required')
    parser.add_argument('--baseline-header', type=Path,
                        help='matching frozen header; defaults to pickup.h beside --baseline-pickup')
    parser.add_argument('--output-dir', type=Path, required=True)
    parser.add_argument('--stage', type=Path, default=ROOT / 'takeme',
                        help='canonical runtime data tree; the game executable is built separately')
    parser.add_argument('--harness', type=Path,
                        default=ROOT.parent / 'opera-libretro/opera-test-harness')
    parser.add_argument('--core', type=Path,
                        default=ROOT.parent / 'opera-libretro/opera_libretro.so')
    parser.add_argument('--bios', type=Path,
                        help='regional BIOS override; defaults to FZ-1 on NTSC '
                             'or European FZ-10E ANVIL on PAL')
    parser.add_argument('--region', choices=('ntsc', 'pal1', 'pal2'), default='ntsc')
    parser.add_argument('--frames', type=int, default=120000)
    parser.add_argument('--skip-build', action='store_true')
    args = parser.parse_args()
    args.mode = 'events'
    if args.bios is None:
        args.bios = default_stock_bios(args.region)
    args.stage = args.stage.resolve(strict=True)
    baseline = args.baseline_pickup.resolve(strict=True)
    header = (args.baseline_header or baseline.with_name('pickup.h')).resolve(strict=True)
    output = args.output_dir.resolve()
    output.mkdir(parents=True, exist_ok=False)
    devkit = configured_devkit()
    env = os.environ.copy()
    env['TDO_DEVKIT_PATH'] = str(devkit)
    env['PATH'] = ':'.join([str(devkit / 'bin/compiler/linux'),
                            str(devkit / 'bin/tools/linux'), env['PATH']])
    build_log = 'Explicitly using integrated production objects.\n'
    if not args.skip_build:
        build_log = run(['make', '-j2', 'launchme'], env)
    (output / 'build.log').write_text(build_log)
    production_link = record_inputs(output, devkit, args)
    (output / 'baseline.json').write_text(json.dumps(
        {'path': str(baseline), **file_identity(baseline)}, indent=2) + '\n')
    if 'build/native_actor.c.o' not in production_link:
        raise RuntimeError('Production Makefile link plan omits native_actor.c')
    flags = ['armcc', '-O2', '-Ospace', '-zo', '-DNDEBUG=1', '-zpno_check_stack', '-bigend',
             '-za1', '-zi4', '-fa', '-fh', '-fx', '-fpu', 'none', '-arch', '3',
             '-apcs', '3/32/nofp/swst/wide/softfp']
    flags.append('-I' + str(ROOT / 'src'))
    flags += ['-I' + str(devkit / directory) for directory in
              ('include', 'include/3do', 'include/community', 'include/ttl')]
    checkpoints = {}
    for label, pickup in (('baseline', baseline), ('current', ROOT / 'src/pickup.c')):
        destination = output / label
        destination.mkdir()
        with tempfile.TemporaryDirectory(prefix='jazz-event-exact-') as temp_name:
            temp = Path(temp_name)
            obj = temp / 'driver.o'
            exe = destination / 'LaunchMe'
            compile_flags = flags.copy()
            if label == 'baseline':
                (destination / 'baseline-header.json').write_text(json.dumps(
                    {'path': str(header), **file_identity(header)}, indent=2) + '\n')
                # One header identity throughout the unity build. The three other C owners
                # remain current; only the selected pickup.c/.h pair is historical.
                for name in ('main.c', 'level.c', 'bonus.c'):
                    (temp / name).write_bytes((ROOT / 'src' / name).read_bytes())
                (temp / 'pickup.h').write_bytes(header.read_bytes())
                (temp / 'pickup.c').write_bytes(pickup.read_bytes())
                compile_flags.insert(1, '-I' + str(temp))
            (destination / 'compile.log').write_text(run(
                compile_flags + ['-c', str(ROOT / 'tools/tests/target_event_differential.c'),
                                 '-o', str(obj)], env))
            included = {'build/' + name + '.c.o' for name in ('main', 'level', 'bonus', 'pickup')}
            link = [arg for arg in production_link if arg not in included]
            link[link.index('-o') + 1] = str(exe)
            (destination / 'link.log').write_text(run(link + [str(obj)], env))
            run(['modbin', '--name=JazzEventExact', '--stack=16384', str(exe), str(exe)], env)
            header = exe.read_bytes()[:256]
            words = {name: int.from_bytes(header[offset:offset + 4], 'big')
                     for name, offset in (('ro', 0x14), ('rw', 0x18), ('zi', 0x20), ('stack', 0xa8))}
            if (len(header) != 256 or header[0x2c] != 0x40 or
                    int.from_bytes(header[:4], 'big') != 0xE1A00000 or
                    words['stack'] != 16384):
                raise RuntimeError('Invalid native executable/stack header')
            words['resident_section_lower_bound'] = words['ro'] + words['rw'] + words['zi']
            if words['resident_section_lower_bound'] >= 2 * 1024 * 1024:
                raise RuntimeError('Diagnostic image resident sections exceed stock DRAM')
            (destination / 'modbin.log').write_text(run(['modbin', str(exe)], env))
            (destination / 'aif.json').write_text(json.dumps(words, indent=2) + '\n')
            stage = temp / 'stage'
            stage_private(args.stage, stage, executable=exe)
            stage_sdk_boot(stage, devkit / 'takeme/System/Kernel/boot_code')
            stage_authored_dsp(stage, ROOT / 'tools/stereo_dsp.py',
                               devkit / 'takeme/System/Audio/dsp/fixedmonosample.dsp')
            image = destination / 'JazzEventExact.iso'
            artifacts = pack_diagnostic(stage, image, exe, 'JazzEventExact', destination, env)
            (destination / 'artifacts.json').write_text(json.dumps(artifacts, indent=2) + '\n')
            run_dir = destination / 'run'
            run([str(args.harness.resolve()), '--core', str(args.core.resolve()),
                 '--bios', str(args.bios.resolve()), '--title', str(image),
                 '--frames', str(args.frames), '--wall-timeout', '1800',
                 '--work-dir', str(destination / 'work'), '--output-dir', str(run_dir),
                 '--screenshot', str(run_dir / 'final.png'),
                 '--screenshot-every', '500=' + str(run_dir / 'frames'),
                 *stock_option_args(args.region)], env, cwd=args.harness.resolve().parent)
            verify_run(run_dir, args.region, args.frames)
            if file_identity(image) != artifacts['image']:
                raise RuntimeError('Diagnostic image changed while running')
            log = (run_dir / 'run.log').read_text(errors='replace')
            lines = [line[line.index('EVENT EXACT '):] for line in log.splitlines()
                     if 'EVENT EXACT ' in line]
            if 'EVENT EXACT FAIL' in log or 'EVENT EXACT PASS' not in lines:
                raise RuntimeError('Incomplete event corpus; inspect ' + str(run_dir))
            checkpoints[label] = lines
            (destination / 'checkpoints.json').write_text(json.dumps(lines, indent=2) + '\n')
    if checkpoints['baseline'] != checkpoints['current']:
        raise RuntimeError('Event state/output differs; compare both checkpoints.json files')
    print('PASS: frozen/current event corpus fingerprints agree for ' + args.region)


if __name__ == '__main__':
    main()
