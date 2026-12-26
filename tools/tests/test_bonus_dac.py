"""Compare the production Bonus DAC with the retail byte-array writes on every tick."""
import ctypes as C
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools'))
import jz_bonus as B


class Asset(C.Structure):
    _fields_ = [('layers', C.c_uint8), ('rgb', C.c_uint8 * 768)]


class State(C.Structure):
    _fields_ = [('asset', Asset)] + [(k, C.c_uint32) for k in
                ('base', 'target', 'progress', 'duration', 'phase')] + [('seed', C.c_int)]


class BonusDacTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        (ROOT / 'tmp').mkdir(exist_ok=True)
        scratch = tempfile.TemporaryDirectory(dir=ROOT / 'tmp')
        cls.addClassCleanup(scratch.cleanup)
        p = Path(scratch.name)
        # Adapt only the SDK scalar typedefs, not either production algorithm.
        (p / 'types.h').write_text('#pragma once\n#include <stdint.h>\n'
            'typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32;\n')
        so = p / 'dac.so'
        subprocess.run(['cc', '-std=gnu89', '-Wall', '-Wextra', '-Werror', '-shared', '-fPIC',
                        '-I', str(p), str(ROOT/'src/bonus_dac.c'), str(ROOT/'src/palette.c'),
                        '-o', str(so)], check=True)
        cls.lib = C.CDLL(str(so))
        cls.lib.bonus_dac_enter.argtypes = [C.POINTER(State), C.POINTER(C.c_uint16)]
        cls.lib.bonus_dac_arm.argtypes = [C.POINTER(State), C.c_uint32, C.c_uint32]
        cls.lib.bonus_dac_tick.argtypes = cls.lib.bonus_dac_enter.argtypes + [C.c_int, C.c_int]

    def check_sequence(self, name, target, duration, entry_steps, spin_steps, animation):
        raw = B.parse_tileset(name)[1]
        base, output = bytearray(768), bytearray(768)
        src, fade_length, step = raw, 31, 0
        state, colors = State(), (C.c_uint16 * 256)()
        state.asset.rgb[:] = raw
        self.lib.bonus_dac_enter(C.byref(state), colors)
        self.assertEqual(list(colors), [0]*256)
        for tick in range(entry_steps + duration + 3):
            if tick == entry_steps:
                src = bytes([63 if target else 0])*768
                fade_length, step = duration, 0
                self.lib.bonus_dac_arm(C.byref(state), target, duration)
            blocking = tick >= entry_steps + spin_steps
            rotate = animation(tick)
            changed = 0
            if rotate and not blocking:
                for first in (112, 192, 208, 224, 240):
                    # 3:3d9a explicitly writes forward, including the alias at slot15.
                    for j in range(16):
                        a, b = (first+j)*3, (first+((j+1)%16))*3
                        base[a:a+3] = base[b:b+3]
                    if not fade_length:
                        a = first*3
                        output[a:a+48] = base[a:a+48]
                        changed = 1
            if fade_length:
                f = step*(256//fade_length)
                if blocking and step == fade_length:
                    output[:] = src
                else:
                    output[:] = bytes(a+(1 if b>=a else -1)*(abs(b-a)*f//256)
                                      for a,b in zip(base,src))
                changed = 2
                step += 1
                if step > fade_length:
                    base[:] = src
                    fade_length = 0
            got = self.lib.bonus_dac_tick(C.byref(state), colors, rotate, blocking)
            self.assertEqual(got, changed, (name,tick))
            expected = [((r>>1)<<10)|((g>>1)<<5)|(b>>1)
                        for r,g,b in zip(output[::3],output[1::3],output[2::3])]
            self.assertEqual(list(colors), expected, (name,tick))

    def test_all_tilesets_native_alias_and_writer_extents(self):
        for name in sorted(set(B.TILESETS)):
            self.check_sequence(name, 1, 63, 79, 61, lambda _: True)
            self.check_sequence(name, 0, 31, 99, 32, lambda t: t % 11 > 2)

    def test_interrupted_entry_and_disabled_rotation(self):
        self.check_sequence('BONUSY', 0, 63, 13, 60, lambda _: True)
        self.check_sequence('BONUSY', 1, 63, 48, 61, lambda _: False)


if __name__ == '__main__':
    unittest.main()
