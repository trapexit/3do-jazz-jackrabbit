#!/usr/bin/env python3
"""Build every disc asset in takeme/ from the retail CD files and the 3DO SDK.

Put the retail files in orig/Jazz/ and select an SDK first; docs/ASSETS.md
explains both. `make assets` runs this. Each step replaces its own outputs, so
the command can be repeated. --from resumes at a named step.
"""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys

import retail

BASE = Path(__file__).resolve().parent.parent
STAGE = BASE / 'takeme'


def devkit():
    marker = BASE / '.devkit-path'
    selected = os.environ.get('TDO_DEVKIT_PATH')
    if not selected and marker.is_file():
        selected = marker.read_text().strip()
    if not selected or not (Path(selected) / 'takeme' / 'System').is_dir():
        raise SystemExit('3DO DevKit not found. Set TDO_DEVKIT_PATH to its directory.')
    return Path(selected).resolve()


def run(*command):
    print('+', ' '.join(map(str, command)), flush=True)
    result = subprocess.run([str(part) for part in command], cwd=BASE)
    if result.returncode:
        raise SystemExit(f'Failed ({result.returncode}): ' + ' '.join(map(str, command)))


def tool(name, *arguments):
    run(sys.executable, '-B', BASE / 'tools' / name, *arguments)


def verify_retail():
    tool('retail.py')


def copy_system():
    """Copy the SDK's own runtime files, keeping any that are already staged."""
    source = devkit() / 'takeme'
    STAGE.mkdir(exist_ok=True)
    if not (STAGE / 'AppStartup').exists():
        shutil.copy2(source / 'AppStartup', STAGE / 'AppStartup')
    if not (STAGE / 'System').exists():
        shutil.copytree(source / 'System', STAGE / 'System')


def banner():
    tool('jz_banner.py')
    run('3it', 'to-banner', '-o', STAGE / 'BannerScreen', BASE / 'build' / 'banner.png')


def music():
    run('make', '-C', BASE / 'tools', 'libxmp', 'all')
    tool('musenc.py', 'batch', '--all')


STEPS = {
    'verify': verify_retail,
    'system': copy_system,
    'banner': banner,
    'levels': lambda: tool('jz_convert.py'),
    'bonus': lambda: tool('jz_bonus.py'),
    'menus': lambda: tool('jz_menus.py'),
    'fonts': lambda: tool('jz_fonts.py'),
    'sounds': lambda: tool('jz_sfx.py'),
    'music': music,
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--from', dest='first', choices=STEPS, default='verify',
                        help='resume at this step')
    args = parser.parse_args()
    retail.require()
    sdk = devkit()
    host = 'win' if os.name == 'nt' else 'linux'
    os.environ['TDO_DEVKIT_PATH'] = str(sdk)
    os.environ['PATH'] = os.pathsep.join(
        [str(sdk / 'bin' / group / host) for group in ('buildtools', 'tools', 'compiler')] +
        [os.environ.get('PATH', '')])
    names = list(STEPS)
    for name in names[names.index(args.first):]:
        print(f'== {name}', flush=True)
        STEPS[name]()
    print('Assets are ready in takeme/. Run "make all" to build iso/Jazz.iso.')


if __name__ == '__main__':
    main()
