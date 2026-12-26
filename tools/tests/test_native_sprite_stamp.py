"""Differentially test aligned and shifted ARM stamps against scalar semantics."""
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
CODE, LOW, HIGH, COLORS, MASKS, STACK = range(0x10000, 0x70000, 0x10000)
PAGE = 4096
RETURN = CODE + PAGE - 4
STRIDE = 84
SAVED = tuple(getattr(R, f'UC_ARM_REG_R{i}') for i in range(4, 12))


def scalar_crop(planes, dest, packed, masks, stride, quads, rows, shift):
    expected = [bytearray(plane) for plane in planes]
    source = 0
    for row in range(rows):
        carry_mask = 0
        carry_low = 0
        carry_high = 0
        for column in range(quads):
            mask = masks[source]
            low = packed[source] & 0xffff
            high = packed[source] >> 16
            source += 1
            if (mask | carry_mask) == 0:
                continue
            if shift:
                value = (mask << shift) | carry_mask
                carry_mask = value >> 16
                mask = value & 0xffff
                value = (low << shift) | carry_low
                carry_low = value >> 16
                low = value & 0xffff
                value = (high << shift) | carry_high
                carry_high = value >> 16
                high = value & 0xffff
            if mask:
                offset = dest + ((row * STRIDE + column) * 2)
                for plane, color in zip(expected, (low, high)):
                    old, = struct.unpack_from('>H', plane, offset)
                    struct.pack_into('>H', plane, offset, ((old & ~mask) | color) & 0xffff)
        if carry_mask:
            offset = dest + ((row * STRIDE + quads) * 2)
            for plane, color in zip(expected, (carry_low, carry_high)):
                old, = struct.unpack_from('>H', plane, offset)
                struct.pack_into('>H', plane, offset, ((old & ~carry_mask) | color) & 0xffff)
        source += stride - quads
    return expected


class NativeSpriteStampTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        sdk = Path(os.environ.get('TDO_DEVKIT_PATH') or (ROOT / '.devkit-path').read_text().strip())
        tools = sdk / 'bin/compiler/linux'
        (ROOT / 'tmp').mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=ROOT / 'tmp', prefix='sprite-stamp-') as name:
            work = Path(name)
            obj = work / 'stamp.o'
            subprocess.run([tools / 'armasm', '-bigend', '-fpu', 'none', '-arch', '3',
                            '-apcs', '3/32/nofp/swst', ROOT / 'src/native_sprite_stamp.s',
                            '-o', obj], check=True)
            subprocess.run([tools / 'armlink', '-bin', '-ro-base', hex(CODE), '-entry', hex(CODE),
                            '-symbols', work / 'symbols', '-o', work / 'code', obj], check=True)
            symbols = {}
            for line in (work / 'symbols').read_text().splitlines():
                fields = line.split()
                if fields and fields[0] in ('native_sprite_stamp_armv3',
                                           'native_sprite_stamp_shift_armv3'):
                    symbols[fields[0]] = int(fields[1], 16)
            cls.entries = (symbols['native_sprite_stamp_armv3'],
                           symbols['native_sprite_stamp_shift_armv3'])
            cls.code = (work / 'code').read_bytes()

    def setUp(self):
        self.cpu = U.Uc(U.UC_ARCH_ARM, U.UC_MODE_ARM | U.UC_MODE_BIG_ENDIAN)
        for address in (CODE, LOW, HIGH, COLORS, MASKS, STACK):
            self.cpu.mem_map(address, PAGE)
        self.cpu.mem_write(CODE, self.code)
        self.cpu.mem_protect(CODE, PAGE, U.UC_PROT_READ | U.UC_PROT_EXEC)
        for address in (COLORS, MASKS):
            self.cpu.mem_protect(address, PAGE, U.UC_PROT_READ)

    def run_crop(self, rng, head, quads, rows, source_x, gap, shift, coverage):
        stride = source_x + quads + gap
        cropped_words = ((rows - 1) * stride) + quads
        masks = []
        packed = []
        mask_bytes = bytearray(cropped_words * 2)
        color_bytes = bytearray(cropped_words * 4)
        for index in range(cropped_words):
            if coverage == 'empty':
                mask = 0
            elif coverage == 'opaque':
                mask = 0xffff
            elif coverage == 'carry':
                mask = (0xf000, 0x0f00, 0x00f0, 0x000f)[index % 4]
            else:
                mask = sum(15 << (4 * lane) for lane in range(4)
                           if rng.randrange(16) & (1 << lane))
            low = rng.randrange(65536) & mask
            high = rng.randrange(65536) & mask
            masks.append(mask)
            packed.append((high << 16) | low)
            struct.pack_into('>H', mask_bytes, index * 2, mask)
            struct.pack_into('>HH', color_bytes, index * 4, high, low)

        span = ((rows - 1) * STRIDE) + quads + (1 if shift else 0)
        dest = PAGE - (span * 2)
        if ((dest >> 1) & 1) != head:
            dest -= 2
        planes = [rng.randbytes(PAGE), rng.randbytes(PAGE)]
        expected = scalar_crop(planes, dest, packed, masks, stride, quads, rows, shift)
        color_base = COLORS + PAGE - len(color_bytes)
        mask_base = MASKS + PAGE - len(mask_bytes) - ((cropped_words - source_x) & 1) * 2
        self.cpu.mem_write(COLORS, b'\xA5' * (color_base - COLORS) + color_bytes)
        self.cpu.mem_write(MASKS, b'\xA5' * (mask_base - MASKS) + mask_bytes)
        for address, plane in zip((LOW, HIGH), planes):
            self.cpu.mem_write(address, plane)

        stack_args = (stride, quads, rows) if shift == 0 else (stride, quads, rows, shift)
        stack = STACK + PAGE - (len(stack_args) * 4)
        self.cpu.mem_write(stack, struct.pack('>' + str(len(stack_args)) + 'I', *stack_args))
        registers = (LOW + dest, HIGH + dest, color_base, mask_base, stack, RETURN)
        for reg, value in zip((R.UC_ARM_REG_R0, R.UC_ARM_REG_R1, R.UC_ARM_REG_R2,
                               R.UC_ARM_REG_R3, R.UC_ARM_REG_SP, R.UC_ARM_REG_LR), registers):
            self.cpu.reg_write(reg, value)
        for index, reg in enumerate(SAVED):
            self.cpu.reg_write(reg, 0xCAFE0000 + index)
        entry = self.entries[0 if shift == 0 else 1]
        self.cpu.emu_start(entry, RETURN, count=50000)
        self.assertEqual(self.cpu.reg_read(R.UC_ARM_REG_PC), RETURN)
        self.assertEqual(self.cpu.reg_read(R.UC_ARM_REG_SP), stack)
        self.assertEqual(tuple(self.cpu.reg_read(reg) for reg in SAVED),
                         tuple(0xCAFE0000 + index for index in range(len(SAVED))))
        for address, plane in zip((LOW, HIGH), expected):
            self.assertEqual(self.cpu.mem_read(address, PAGE), plane)
        self.assertEqual(self.cpu.mem_read(color_base, len(color_bytes)), color_bytes)
        self.assertEqual(self.cpu.mem_read(mask_base, len(mask_bytes)), mask_bytes)

    def test_scalar_differential(self):
        rng = random.Random(0x84D0)
        for shift in (0, 4, 8, 12):
            for head in (0, 1):
                for quads in (1, 2, 3, 4, 5, 8, 9, 17, 18, 20, 21):
                    for rows in (1, 2, 5):
                        for source_x in (0, 1, 2):
                            for gap in (0, 1):
                                for coverage in ('empty', 'opaque', 'mixed', 'carry'):
                                    with self.subTest(shift=shift, head=head, quads=quads,
                                                      rows=rows, source_x=source_x, gap=gap,
                                                      coverage=coverage):
                                        self.run_crop(rng, head, quads, rows, source_x, gap,
                                                      shift, coverage)

    def test_unsupported_shift_preserves_everything(self):
        rng = random.Random(0x5F11)
        for shift in (0, 1, 16, 32):
            with self.subTest(shift=shift):
                planes = [rng.randbytes(PAGE), rng.randbytes(PAGE)]
                for address, plane in zip((LOW, HIGH), planes):
                    self.cpu.mem_write(address, plane)
                stack = STACK + PAGE - 16
                self.cpu.mem_write(stack, struct.pack('>4I', 3, 2, 2, shift))
                for reg, value in zip((R.UC_ARM_REG_R0, R.UC_ARM_REG_R1, R.UC_ARM_REG_R2,
                                       R.UC_ARM_REG_R3, R.UC_ARM_REG_SP, R.UC_ARM_REG_LR),
                                      (LOW + 100, HIGH + 100, COLORS + 100,
                                       MASKS + 100, stack, RETURN)):
                    self.cpu.reg_write(reg, value)
                self.cpu.emu_start(self.entries[1], RETURN, count=100)
                self.assertEqual(self.cpu.reg_read(R.UC_ARM_REG_PC), RETURN)
                self.assertEqual(self.cpu.reg_read(R.UC_ARM_REG_SP), stack)
                for address, plane in zip((LOW, HIGH), planes):
                    self.assertEqual(self.cpu.mem_read(address, PAGE), plane)


if __name__ == '__main__':
    unittest.main()
