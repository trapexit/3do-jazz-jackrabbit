#!/usr/bin/env python3
"""Production title clock behavior under deterministic blocking page admission."""

import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]


class TitleSceneClockTests(unittest.TestCase):
    def test_initial_and_in_script_page_admission_exclude_blocking_io(self):
        compiler = shutil.which('cc')
        if compiler is None:
            self.skipTest('host C compiler unavailable')
        scratch_root = ROOT / 'tmp'
        scratch_root.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='title-scene-clock-', dir=scratch_root) as name:
            temporary = Path(name)
            shutil.copy(ROOT / 'src/title.c', temporary / 'title.c')
            shutil.copy(ROOT / 'tools/tests/title_scene_clock_fixture.c',
                        temporary / 'fixture.c')
            shutil.copy(ROOT / 'tools/tests/title_scene_clock_game.h',
                        temporary / 'game.h')
            for header in ('level.h', 'music.h', 'scene_animation.h', 'blockfile.h',
                           'celutils.h', 'controlpad.h', 'event.h', 'mem.h'):
                (temporary / header).write_text('#pragma once\n')
            executable = temporary / 'fixture'
            subprocess.run([compiler, '-std=gnu89', '-Wall', '-Wextra', '-Werror',
                            '-I', str(temporary), str(temporary / 'fixture.c'),
                            '-o', str(executable)], check=True, cwd=ROOT,
                           capture_output=True, text=True,
                           env=dict(os.environ, TMPDIR=str(temporary)))
            subprocess.run([executable], check=True, cwd=ROOT)


if __name__ == '__main__':
    unittest.main()
