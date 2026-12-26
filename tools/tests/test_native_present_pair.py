"""SDK ARMv3 indexed-pair projection against independent RGB555 output."""
import os
from pathlib import Path
import random
import struct
import subprocess
import tempfile
import unittest

import unicorn as U
from unicorn import arm_const as R

ROOT = Path(__file__).resolve().parents[2]
CODE, LOW, HIGH, DATA, DEST, STACK = range(0x10000, 0x70000, 0x10000)
RETURN = CODE + 4092
PAGE = 4096
STRIDE = 168
GROUP_BYTES = 16 * 16 * 16 * 4
SAVED = tuple(getattr(R, f'UC_ARM_REG_R{i}') for i in range(4, 12))


def projection(cpu, entry, count, use_group, source, colors):
    rows = [sum(row, ()) for row in source]
    signs = []
    for base, shift in ((LOW, 0), (HIGH, 4)):
        offset = PAGE - STRIDE - count * 4
        address = base + offset
        plane = bytearray([0xA5]) * PAGE
        for row in range(2):
            for quad in range(count * 2):
                pixels = rows[row][quad * 4:quad * 4 + 4]
                word = sum(((value >> shift) & 15) << (col * 4) for col, value in enumerate(pixels))
                struct.pack_into('>H', plane, offset + row * STRIDE + quad * 2, word)
        cpu.mem_write(base, bytes(plane))
        signs.append(address)

    cpu.mem_write(DEST, bytes([0x5A]) * PAGE)
    out = DEST + PAGE - count * 32
    stack = STACK + PAGE - 8
    cpu.mem_write(stack, struct.pack('>2I', count, use_group))
    for reg, value in zip((R.UC_ARM_REG_R0, R.UC_ARM_REG_R1, R.UC_ARM_REG_R2, R.UC_ARM_REG_R3,
                           R.UC_ARM_REG_SP, R.UC_ARM_REG_LR), (out, *signs, DATA, stack, RETURN)):
        cpu.reg_write(reg, value)
    for i, reg in enumerate(SAVED):
        cpu.reg_write(reg, 0xCAFE0000 + i)
    cpu.emu_start(entry, RETURN, count=8000)

    actual = cpu.mem_read(DEST, PAGE)
    expected = bytearray([0x5A]) * (out - DEST)
    for upper, lower in zip(*rows):
        expected.extend(struct.pack('>2H', colors[upper], colors[lower]))
    return (actual, expected, cpu.reg_read(R.UC_ARM_REG_PC), cpu.reg_read(R.UC_ARM_REG_SP),
            cpu.reg_read(R.UC_ARM_REG_R0), tuple(cpu.reg_read(reg) for reg in SAVED), stack)


class NativePresentPairTests(unittest.TestCase):
    def test_repeat_flat_and_mixed_paths(self):
        sdk = Path(os.environ.get('TDO_DEVKIT_PATH') or (ROOT / '.devkit-path').read_text().strip())
        tools = sdk / 'bin/compiler/linux'
        (ROOT / 'tmp').mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=ROOT / 'tmp', prefix='present-pair-') as name:
            work = Path(name)
            obj = work / 'pair.o'
            subprocess.run([tools / 'armasm', '-bigend', '-fpu', 'none', '-arch', '3',
                            '-apcs', '3/32/nofp/swst', ROOT / 'src/native_present_pair.s', '-o', obj],
                           check=True)
            subprocess.run([tools / 'armlink', '-bin', '-ro-base', hex(CODE), '-entry', hex(CODE),
                            '-symbols', work / 'symbols', '-o', work / 'code', obj], check=True)
            symbol, = [line.split()[1] for line in (work / 'symbols').read_text().splitlines()
                       if line.startswith('native_present_repeat_pair_armv3 ')]
            code = (work / 'code').read_bytes()

        cpu = U.Uc(U.UC_ARCH_ARM, U.UC_MODE_ARM | U.UC_MODE_BIG_ENDIAN)
        for address in (CODE, LOW, HIGH, DEST, STACK):
            cpu.mem_map(address, PAGE)
        cpu.mem_map(DATA, GROUP_BYTES + PAGE)
        cpu.mem_write(CODE, code)
        cpu.mem_protect(CODE, PAGE, U.UC_PROT_READ | U.UC_PROT_EXEC)
        for address in (LOW, HIGH, DATA):
            cpu.mem_protect(address, GROUP_BYTES + PAGE if address == DATA else PAGE, U.UC_PROT_READ)
        rng = random.Random(0x3D0)
        colors = rng.sample(range(0x8000), 256)
        palette = struct.pack('>256I', *colors)
        table = struct.pack('>4096I', *(colors[16 * group + even] << 16 | colors[16 * group + odd]
                                        for group in range(16) for odd in range(16) for even in range(16)))
        for use_group in (0, 1):
            cpu.mem_write(DATA, (table if use_group else b'') + palette)
            for blocks in (1, 2, 3, 4, 5, 7, 8, 9, 16, 32, 39, 40):
                for pattern in ('random', 'flat', 'bank', 'prior', 'two_back', 'one_diff', 'mixed'):
                    source = [[], []]
                    for i in range(blocks):
                        # Mixed blocks switch solid, group, palette and copy
                        # paths inside one call, including split-row variants.
                        kind = (rng.choice(('flat', 'half_flat', 'bank', 'bank_split', 'bank_stray',
                                            'random', 'prior', 'two_back'))
                                if pattern == 'mixed' else pattern)
                        bank = rng.randrange(16) * 16
                        for row in range(2):
                            if kind == 'flat' or (kind == 'half_flat' and row == 0):
                                indices = (rng.randrange(256),) * 8
                            elif kind == 'bank':
                                indices = tuple((i * 16) % 256 + rng.randrange(16) for _ in range(8))
                            elif kind == 'bank_split':
                                indices = tuple((bank + row * 16) % 256 + rng.randrange(16)
                                                for _ in range(8))
                            elif kind == 'bank_stray':
                                indices = tuple(bank + rng.randrange(16) for _ in range(8))
                                if row == 1:
                                    lane = rng.randrange(8)
                                    indices = (indices[:lane] + (indices[lane] ^ 16,)
                                               + indices[lane + 1:])
                            elif kind in ('prior', 'one_diff') and i >= 4:
                                indices = source[row][i - 4]
                                if kind == 'one_diff' and row == (i % 2):
                                    lane = i % 8
                                    indices = (indices[:lane] + (indices[lane] ^ (16 if i % 3 else 1),)
                                               + indices[lane + 1:])
                            elif kind == 'two_back' and i >= 8:
                                indices = source[row][i - 8]
                            else:
                                indices = tuple(rng.randrange(256) for _ in range(8))
                            source[row].append(indices)
                    with self.subTest(use_group=use_group, blocks=blocks, pattern=pattern):
                        actual, expected, pc, sp, r0, saved, stack = projection(
                            cpu, int(symbol, 16), blocks, use_group, source, colors)
                        self.assertEqual(actual, expected)
                        self.assertEqual((pc, sp, r0), (RETURN, stack, DEST + PAGE))
                        self.assertEqual(saved, tuple(0xCAFE0000 + i for i in range(len(SAVED))))
