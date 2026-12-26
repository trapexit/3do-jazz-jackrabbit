"""Differential ARMv3 tests for both terrain-pair leaves."""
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
CODE, HIGH, STACK, LOW, SOURCE = 0x10000, 0x30000, 0x50000, 0x70000, 0x90000
REGION = 0x10000
RETURN = CODE + REGION - 4
PAGE_WORDS = 0x3ABC
PAGE_BYTES = 2 * PAGE_WORDS
PREFIX, SUFFIX = 16, 16
MAX_PAIR_BYTES = 4 * 4
BUFFER_BYTES = PREFIX + 3 * PAGE_BYTES + MAX_PAIR_BYTES + SUFFIX
DESTINATION = PREFIX
PUBLIC_LOW_BYTES = 2 * 65536
PUBLIC_HIGH_BYTES = (0xBB09 * 2 + 3) & ~3
FIXTURE = SOURCE + 1024

ENTRY_SOURCE = '''        AREA |TerrainPair$$entry|, CODE, READONLY
        ENTRY
        IMPORT native_terrain_pair_armv3
        IMPORT native_terrain_pair_xor_armv3
        IMPORT terrain_strip_fixture
        IMPORT terrain_tile_fixture
        B native_terrain_pair_armv3
        B native_terrain_pair_xor_armv3
        B terrain_strip_fixture
        B terrain_tile_fixture
        END
'''

WRAPPER = '''#include "native_nibble_internal.h"

typedef struct TerrainPairFixture
  {
    u32 raw_origin;
    u32 quads;
    int wet;
  } TerrainPairFixture;

static
void
_terrain_pair_fixture_state(NativeNibble *state_, u16 *low_, u16 *high_,
                            const TerrainPairFixture *fixture_)
{
  state_->shadow = low_;
  state_->high = high_;
  state_->scratch = low_;
  state_->camera_y = 0;
  state_->page_origin = (u16)fixture_->raw_origin;
  state_->phase = 0;
  state_->clip_width = 320;
  state_->seeded = 1;
  state_->begun = 1;
  state_->background = 1;
  state_->terrain = NativeNibbleTerrain_INITIAL;
  state_->water_y = fixture_->wet ? 0 : 1;
  state_->history_only = 0;
  state_->dry_restore_taint = NULL;
}


static
void
_terrain_pair_fixture_tile(NativeTerrainTile *tile_, NativeNibbleBlit *blit_,
                           const u32 *words_, u32 quads_)
{
  tile_->words = words_;
  tile_->coverage = NULL;
  blit_->x = 0;
  blit_->y = 0;
  blit_->source_x = 0;
  blit_->source_y = 0;
  blit_->width = (quads_ * 4U);
  blit_->rows = 1;
  blit_->repeat_x = 1;
  blit_->material = 0;
}


NativeNibbleStatus
terrain_strip_fixture(u16 *low_, u16 *high_, const u32 *words_,
                      const TerrainPairFixture *fixture_)
{
  NativeNibble state;
  NativeTerrainTile tile;
  NativeNibbleBlit blit;

  _terrain_pair_fixture_state(&state, low_, high_, fixture_);
  _terrain_pair_fixture_tile(&tile, &blit, words_, fixture_->quads);
  native_nibble_stamp_terrain_strip_tile(&state, &tile, &blit, NativeNibbleTerrain_NO_BASE, NULL);
  return NativeNibbleStatus_OK;
}


NativeNibbleStatus
terrain_tile_fixture(u16 *low_, u16 *high_, const u32 *words_,
                     const TerrainPairFixture *fixture_)
{
  NativeNibble state;
  NativeTerrainTile tile;
  NativeNibbleBlit blit;

  _terrain_pair_fixture_state(&state, low_, high_, fixture_);
  _terrain_pair_fixture_tile(&tile, &blit, words_, fixture_->quads);
  return native_nibble_stamp_terrain_tile(&state, &tile, &blit);
}
'''
SOURCE_WORDS = (
    0x1234ABCD, 0x88888888, 0xDEADBEEF, 0x8FFF0001,
    0x77778888, 0x0123FEDC, 0xF123E456, 0x89ABCDEF,
)
PUBLIC_WORDS = SOURCE_WORDS + tuple(
    (((index * 0x1F123BB5) ^ ((index + 1) * 0x88888889) ^ 0xC0DEC0DE) & 0xFFFFFFFF)
    for index in range(8, 256))


def arm_terrain_pair_binary():
    sdk = Path(os.environ.get('TDO_DEVKIT_PATH') or (ROOT / '.devkit-path').read_text().strip())
    tools = sdk / 'bin/compiler/linux'
    (ROOT / 'tmp').mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / 'tmp', prefix='native-terrain-pair-') as name:
        work = Path(name)
        wrapper = work / 'terrain_public.c'
        wrapper.write_text(WRAPPER)
        entry = work / 'entry.s'
        entry.write_text(ENTRY_SOURCE)
        source = ROOT / 'src/native_nibble.c'
        assembly = ROOT / 'src/native_terrain_pair.s'
        flags = ['-O2', '-DNDEBUG=1', '-zpno_check_stack', '-zo', '-bigend', '-za1', '-zi4',
                 '-fpu', 'none', '-arch', '3', '-apcs', '3/32/nofp/swst/wide/softfp',
                 *('-I' + str(sdk / 'include' / sub) for sub in ('', '3do', 'community', 'ttl')),
                 '-I' + str(ROOT / 'src')]
        for path in (wrapper, source):
            subprocess.run([tools / 'armcc', *flags, '-c', path, '-o', work / (path.stem + '.o')],
                           check=True, capture_output=True)
        for path in (entry, assembly):
            subprocess.run([tools / 'armasm', '-bigend', '-fpu', 'none', '-arch', '3',
                            '-apcs', '3/32/nofp/swst', path, '-o', work / (path.stem + '.o')],
                           check=True, capture_output=True)
        subprocess.run([tools / 'armlink', '-bin', '-noscanlib', '-remove', '-ro-base', hex(CODE),
                        '-symbols', work / 'symbols', '-o', work / 'code', work / 'entry.o',
                        work / 'terrain_public.o', work / 'native_nibble.o',
                        work / 'native_terrain_pair.o', sdk / 'lib/community/libc.lib'],
                       cwd=work, check=True, capture_output=True)
        names = ('native_terrain_pair_armv3', 'native_terrain_pair_xor_armv3',
                 'terrain_strip_fixture', 'terrain_tile_fixture')
        entries = {parts[0]: int(parts[1], 16)
                   for line in (work / 'symbols').read_text().splitlines()
                   if (parts := line.split()) and parts[0] in names}
        return (work / 'code').read_bytes(), entries


def arm_terrain_pair_cpu(code):
    cpu = U.Uc(U.UC_ARCH_ARM, U.UC_MODE_ARM | U.UC_MODE_BIG_ENDIAN)
    for address, size in ((CODE, REGION), (HIGH, 2 * REGION), (STACK, REGION),
                          (LOW, 2 * REGION), (SOURCE, REGION)):
        cpu.mem_map(address, size)
    cpu.mem_write(CODE, code)
    return cpu


def expected_buffers(seed, words, wet, operation):
    low = bytearray(seed)
    high = bytearray(seed)
    for index in range(0, len(words), 2):
        first, second = words[index:index + 2]
        low_word = ((first & 0xFFFF) << 16) | (second & 0xFFFF)
        first_high = first >> 16
        second_high = second >> 16
        if wet:
            if operation == 'or':
                first_high |= 0x8888
                second_high |= 0x8888
            else:
                first_high ^= 0x8888
                second_high ^= 0x8888
        high_word = (first_high << 16) | second_high
        for replica in range(3):
            offset = DESTINATION + replica * PAGE_BYTES + index * 2
            struct.pack_into('>I', low, offset, low_word)
            struct.pack_into('>I', high, offset, high_word)
    return bytes(low), bytes(high)


class NativeTerrainPairTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        code, cls.entries = arm_terrain_pair_binary()
        cls.cpu = arm_terrain_pair_cpu(code)
        cls.seed = random.Random(0x3ABC8888).randbytes(BUFFER_BYTES)
        public_seed = random.Random(0x0AD48888)
        cls.public_low_seed = public_seed.randbytes(PUBLIC_LOW_BYTES)
        cls.public_high_seed = public_seed.randbytes(PUBLIC_HIGH_BYTES)

    def public_call(self, name, raw_origin, quads, wet):
        self.cpu.mem_write(LOW, self.public_low_seed)
        self.cpu.mem_write(HIGH, self.public_high_seed)
        self.cpu.mem_write(SOURCE, struct.pack('>256I', *PUBLIC_WORDS))
        self.cpu.mem_write(FIXTURE, struct.pack('>IIi', raw_origin, quads, wet))
        stack = STACK + REGION - 16
        registers = (R.UC_ARM_REG_R0, R.UC_ARM_REG_R1, R.UC_ARM_REG_R2,
                     R.UC_ARM_REG_R3, R.UC_ARM_REG_SP, R.UC_ARM_REG_LR)
        values = (LOW, HIGH, SOURCE, FIXTURE, stack, RETURN)
        for reg, value in zip(registers, values):
            self.cpu.reg_write(reg, value)
        self.cpu.emu_start(self.entries[name], RETURN, count=1500000)
        self.assertEqual(self.cpu.reg_read(R.UC_ARM_REG_PC), RETURN,
                         'public fixture did not return within the instruction bound')
        self.assertEqual(self.cpu.reg_read(R.UC_ARM_REG_SP), stack)
        return (self.cpu.reg_read(R.UC_ARM_REG_R0),
                bytes(self.cpu.mem_read(LOW, PUBLIC_LOW_BYTES)),
                bytes(self.cpu.mem_read(HIGH, PUBLIC_HIGH_BYTES)))

    def assert_public_buffers_equal(self, strip, tile):
        self.assertEqual(strip[0], tile[0])
        for plane, strip_bytes, tile_bytes in (('LOW', strip[1], tile[1]),
                                               ('HIGH', strip[2], tile[2])):
            if strip_bytes == tile_bytes:
                continue
            mismatches = [index for index, (first, second) in
                          enumerate(zip(strip_bytes, tile_bytes)) if first != second]
            first = ', '.join(f'0x{index:x}: 0x{strip_bytes[index]:02x} != '
                              f'0x{tile_bytes[index]:02x}' for index in mismatches[:8])
            self.fail(f'{plane} differs at {len(mismatches)} bytes; first differences: {first}')

    def assert_pairs(self, name, operation, pair_count, wet):
        words = SOURCE_WORDS[:2 * pair_count]
        expected_low, expected_high = expected_buffers(self.seed, words, wet, operation)
        self.cpu.mem_write(LOW, self.seed)
        self.cpu.mem_write(HIGH, self.seed)
        self.cpu.mem_write(SOURCE, struct.pack(f'>{len(words)}I', *words))
        stack = STACK + REGION - 16
        saved = {reg: value for reg, value in zip(
            (R.UC_ARM_REG_R4, R.UC_ARM_REG_R5, R.UC_ARM_REG_R6,
             R.UC_ARM_REG_R7, R.UC_ARM_REG_R8, R.UC_ARM_REG_R9),
            (0x41424344, 0x45464748, 0x494A4B4C,
             0x4D4E4F50, 0x51525354, 0x55565758))}
        registers = (R.UC_ARM_REG_R0, R.UC_ARM_REG_R1, R.UC_ARM_REG_R2,
                     R.UC_ARM_REG_R3, R.UC_ARM_REG_SP, R.UC_ARM_REG_LR)
        values = (LOW + DESTINATION, HIGH + DESTINATION, SOURCE,
                  pair_count | wet, stack, RETURN)
        for reg, value in zip(registers, values):
            self.cpu.reg_write(reg, value)
        for reg, value in saved.items():
            self.cpu.reg_write(reg, value)
        self.cpu.emu_start(self.entries[name], RETURN, count=256)
        self.assertEqual(self.cpu.reg_read(R.UC_ARM_REG_PC), RETURN,
                         'leaf did not return within the instruction bound')
        self.assertEqual(self.cpu.reg_read(R.UC_ARM_REG_SP), stack)
        for reg, value in saved.items():
            self.assertEqual(self.cpu.reg_read(reg), value)
        actual = (bytes(self.cpu.mem_read(LOW, BUFFER_BYTES)),
                  bytes(self.cpu.mem_read(HIGH, BUFFER_BYTES)))
        self.assertEqual(actual, (expected_low, expected_high))

    def test_or_pair_counts_masks_replicas_and_sentinels(self):
        for pair_count in (2, 3, 4):
            for wet in (0, 0x88888888):
                with self.subTest(pair_count=pair_count, wet=hex(wet)):
                    self.assert_pairs('native_terrain_pair_armv3', 'or', pair_count, wet)

    def test_xor_pair_counts_masks_replicas_and_sentinels(self):
        for pair_count in (2, 3, 4):
            for wet in (0, 0x88888888):
                with self.subTest(pair_count=pair_count, wet=hex(wet)):
                    self.assert_pairs('native_terrain_pair_xor_armv3', 'xor', pair_count, wet)

    def test_public_initial_pair_odd_tails_match_generic_tile(self):
        for raw_origin, quads in ((0x0AD4, 5), (0x0AD5, 6)):
            for wet in (0, 1):
                with self.subTest(raw_origin=hex(raw_origin), quads=quads, wet=wet):
                    strip = self.public_call('terrain_strip_fixture', raw_origin, quads, wet)
                    tile = self.public_call('terrain_tile_fixture', raw_origin, quads, wet)
                    self.assertEqual(strip[0], 0)
                    self.assertEqual(tile[0], 0)
                    self.assertNotEqual(strip[1], self.public_low_seed)
                    self.assertNotEqual(strip[2], self.public_high_seed)
                    self.assert_public_buffers_equal(strip, tile)


if __name__ == '__main__':
    unittest.main()
