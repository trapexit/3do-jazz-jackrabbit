"""Compile production indexed water writes for ARMv3 and compare complete HIGH4."""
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
CODE, HIGH, STACK = 0x10000, 0x30000, 0x50000
LOW = 0x70000
REGION = 0x10000
RETURN = CODE + REGION - 4
HIGH_WORDS = 0xBB09
HIGH_BYTES = (HIGH_WORDS * 2 + 3) & ~3
PAGE_WORDS = 0x3ABC
SEAM = 0x4590
OK, ARG, FORMAT = 0, 1, 2

WRAPPER = '''#include "native_nibble.h"

static
void
_water_fixture_state(NativeNibble *state_, u16 *high_, u16 *low_)
{
  state_->shadow = low_;
  state_->high = high_;
  state_->scratch = low_;
  state_->seeded = 1;
  state_->begun = 1;
  state_->history_only = 0;
  state_->dry_restore_taint = NULL;
}


static
void
_water_fixture_page(NativeNibbleRecordPage *page_, u32 origin_, u32 offset_, u32 size_)
{
  page_->count = 1;
  page_->origin = (u16)origin_;
  page_->camera_y = 100;
  page_->records[0].destination = (u16)(origin_ + offset_);
  page_->records[0].width = (u8)(NativeNibble_RECORD_VALID | (size_ & 127U));
  page_->records[0].height = (u8)(size_ >> 8);
}


int
water_fixture(u16 *high_, u32 origin_, s32 camera_, s32 previous_, s32 next_)
{
  NativeNibble state;

  _water_fixture_state(&state, high_, high_);
  return native_nibble_water_delta(&state, (u16)origin_, camera_, previous_, next_);
}


int
water_record_fixture(u16 *high_, u32 origin_, u32 offset_, u32 size_, s32 water_)
{
  NativeNibble state;
  NativeNibbleRecordPage page;

  _water_fixture_state(&state, high_, high_);
  _water_fixture_page(&page, origin_, offset_, size_);
  return native_nibble_water_record(&state, &page, 0, water_, page.camera_y);
}


int
water_restore_fixture(u16 *high_, u16 *low_, u32 origin_, u32 size_, s32 water_)
{
  NativeNibble state;
  NativeNibbleRecordPage page;
  NativeNibbleStatus status;

  _water_fixture_state(&state, high_, low_);
  _water_fixture_page(&page, origin_, 0, size_);
  status = native_nibble_water_record(&state, &page, 0, water_, page.camera_y);
  if(status != NativeNibbleStatus_OK)
    return status;
  return native_nibble_restore_record(&state, &page, 1, 0, page.camera_y);
}


int
restore_fixture(u16 *high_, u16 *low_, u32 origin_, u32 size_, s32 camera_)
{
  NativeNibble state;
  NativeNibbleRecordPage page;

  _water_fixture_state(&state, high_, low_);
  _water_fixture_page(&page, origin_, 0, (size_ & 0xffffU));
  return native_nibble_restore_record(&state, &page, (size_ >> 16), 0, camera_);
}
'''

ENTRY_SOURCE = '''        AREA |Water$$entry|, CODE, READONLY
        ENTRY
        IMPORT water_fixture
        IMPORT water_record_fixture
        IMPORT water_restore_fixture
        IMPORT restore_fixture
        B water_fixture
        B water_record_fixture
        B water_restore_fixture
        B restore_fixture
        END
'''


def arm_water_binary(source=ROOT / 'src/native_nibble.c', assembly=ROOT / 'src/native_terrain_pair.s'):
    sdk = Path(os.environ.get('TDO_DEVKIT_PATH') or (ROOT / '.devkit-path').read_text().strip())
    tools = sdk / 'bin/compiler/linux'
    (ROOT / 'tmp').mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / 'tmp', prefix='native-water-') as name:
        work = Path(name)
        wrapper = work / 'water.c'
        wrapper.write_text(WRAPPER)
        entry = work / 'entry.s'
        entry.write_text(ENTRY_SOURCE)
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
                           check=True)
        subprocess.run([tools / 'armlink', '-bin', '-noscanlib', '-remove', '-ro-base', hex(CODE),
                        '-symbols', work / 'symbols', '-o', work / 'code',
                        work / 'entry.o', work / 'water.o', work / (source.stem + '.o'),
                        work / (assembly.stem + '.o'), sdk / 'lib/community/libc.lib'],
                       cwd=work, check=True)
        entries = {parts[0]: int(parts[1], 16)
                   for line in (work / 'symbols').read_text().splitlines()
                   if (parts := line.split()) and
                   parts[0] in ('water_fixture', 'water_record_fixture', 'water_restore_fixture',
                                'restore_fixture')}
        return (work / 'code').read_bytes(), entries


def arm_water_cpu(code):
    cpu = U.Uc(U.UC_ARCH_ARM, U.UC_MODE_ARM | U.UC_MODE_BIG_ENDIAN)
    for address, size in ((CODE, REGION), (HIGH, 2 * REGION), (STACK, REGION), (LOW, 2 * REGION)):
        cpu.mem_map(address, size)
    cpu.mem_write(CODE, code)
    return cpu


def water_call(cpu, entry, seed, args):
    cpu.mem_write(HIGH, seed)
    stack = STACK + REGION - 8
    cpu.mem_write(stack, struct.pack('>i', args[3]))
    for reg, value in zip((R.UC_ARM_REG_R0, R.UC_ARM_REG_R1, R.UC_ARM_REG_R2, R.UC_ARM_REG_R3,
                           R.UC_ARM_REG_SP, R.UC_ARM_REG_LR),
                          (HIGH, *args[:3], stack, RETURN)):
        cpu.reg_write(reg, value & 0xffffffff)
    cpu.emu_start(entry, RETURN, count=1500000)
    if cpu.reg_read(R.UC_ARM_REG_PC) != RETURN:
        raise AssertionError('Water writer did not return within the instruction bound')
    return cpu.reg_read(R.UC_ARM_REG_R0), cpu.mem_read(HIGH, len(seed))


def expected_marks(seed, rows, set_bit):
    marks = bytearray(seed)
    for start in rows:
        for address in range(start, start + 81):
            page = address - PAGE_WORDS if 0x8000 > address > SEAM else address + 2 * PAGE_WORDS
            for target in (address, address + PAGE_WORDS, page):
                target &= 0xffff
                if target >= HIGH_WORDS:
                    return ARG, marks
                offset = target * 2
                for lane in (offset, offset + 1):
                    if set_bit:
                        marks[lane] |= 0x88
                    else:
                        marks[lane] &= 0x77
    return OK, marks


def expected_rectangle(seed, first, width, height):
    marks = bytearray(seed)
    for row in range(height):
        for col in range(width):
            word = first + row * 84 + col
            if word >= HIGH_WORDS:
                return ARG, marks
            marks[word * 2] |= 0x88
            marks[word * 2 + 1] |= 0x88
    return OK, marks


def expected_restore(seed, rows, width):
    # Read each word from the immediately preceding state, not a snapshot.
    marks = bytearray(seed)
    for src, dst in rows:
        for i in range(width):
            word = src + i
            if word >= HIGH_WORDS:
                word -= 3 * PAGE_WORDS
            if word < 0 or dst + i >= HIGH_WORDS:
                return FORMAT, marks
            marks[2 * (dst + i):2 * (dst + i + 1)] = marks[2 * word:2 * (word + 1)]
    return OK, marks


class NativeWaterDeltaTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        code, cls.entries = arm_water_binary()
        cls.cpu = arm_water_cpu(code)
        # A sentinel beyond the last valid halfword catches aligned tail overreach.
        cls.seed = random.Random(0x4590).randbytes(HIGH_BYTES + 8)

    def assert_delta(self, origin, camera, previous, current, rows, set_bit):
        self.assertEqual(water_call(self.cpu, self.entries['water_fixture'], self.seed,
                                    (origin, camera, previous, current)),
                         expected_marks(self.seed, rows, set_bit))

    def test_each_replica_seam_split_and_both_directions(self):
        for origin in range(SEAM - 81, SEAM + 1):
            with self.subTest(origin=hex(origin)):
                self.assert_delta(origin, 100, 100, 99, [origin], True)
                self.assert_delta(origin, 100, 100, 101, [origin], False)

    def test_raised_and_receding_tide_keep_the_original_view_endpoints(self):
        self.assert_delta(0x0AD4, 100, 105, 102, [0x0C78, 0x0C24, 0x0BD0], True)
        self.assert_delta(0x0AD5, 100, 102, 105, [0x0B7D, 0x0BD1, 0x0C25], False)
        self.assert_delta(SEAM, 100, 267, 266, [0x7C5C], True)
        self.assert_delta(SEAM, 100, 267, 268, [], False)
        self.assert_delta(0x0AD4, 100, 99, 98, [], True)

    def test_wrapped_input_keeps_the_valid_prefix_before_the_first_invalid_word(self):
        want = expected_marks(self.seed, [0x7FFF], True)
        self.assertEqual(want[0], ARG)
        self.assertNotEqual(want[1], self.seed)
        self.assert_delta(0x0AD7, -65436, -28410, -28411, [0x7FFF], True)

    def test_water_rectangle_keeps_inclusive_fringe_and_crossing_crop(self):
        for col in (2, 3):
            for width in (1, 2, 3, 4, 7, 8, 15, 16, 23, 32, 81, 82):
                with self.subTest(col=col, width=width):
                    args = (SEAM, 84 * 4 + col, (5 << 8) | width, 105)
                    want = expected_rectangle(self.seed, SEAM + 84 * 6 + col, width + 1, 6)
                    self.assertEqual(water_call(self.cpu, self.entries['water_record_fixture'],
                                                self.seed, args), want)

    def test_water_rectangle_error_keeps_only_the_in_bounds_prefix(self):
        args = (0xBB06, 0, (1 << 8) | 7, 100)
        want = expected_rectangle(self.seed, 0xBB06, 8, 4)
        self.assertEqual(want[0], ARG)
        self.assertNotEqual(want[1], self.seed)
        self.assertEqual(water_call(self.cpu, self.entries['water_record_fixture'],
                                    self.seed, args), want)

    def test_water_rectangle_stops_at_last_physical_halfword(self):
        for width in (1, 2, 3, 6, 15, 45, 82):
            with self.subTest(width=width):
                origin = HIGH_WORDS - 4 * 84 - width - 1
                args = (origin, 0, (2 << 8) | width, 100)
                want = expected_rectangle(self.seed, origin, width + 1, 5)
                self.assertEqual(water_call(self.cpu, self.entries['water_record_fixture'],
                                            self.seed, args), want)

    def test_water_record_checks_last_row_and_guard_columns_before_writing(self):
        origin = 0x0AD4
        for row, col, width in ((166, 80, 3), (166, 81, 3), (166, 83, 3),
                                (167, 0, 3), (166, 80, 83)):
            with self.subTest(row=row, col=col, width=width):
                offset = row * 84 + col
                if row == 166 and col == 80 and width == 3:
                    want = expected_rectangle(self.seed, origin + offset, width + 1, 5)
                else:
                    want = FORMAT, self.seed
                args = (origin, offset, (2 << 8) | width, 266)
                self.assertEqual(water_call(self.cpu, self.entries['water_record_fixture'],
                                            self.seed, args), want)

    def test_water_fringe_survives_restore_across_inclusive_source_seam(self):
        high = bytearray(self.seed)
        low = random.Random(0xBB08).randbytes(2 * REGION)
        left, first, next_word = 0x0AD4, 0x0AD5, 0x0AD6
        destination = SEAM + PAGE_WORDS
        seam_source = HIGH_WORDS - 1
        # A previous inclusive COLUMN wetted the seam source; after BB08
        # restoration folds to 0AD5 (not the left ring endpoint 0AD4).
        for address, lanes in ((seam_source, 0xDDDD), (left, 0x6666),
                               (first, 0x5555), (next_word, 0x5555),
                               (destination + 2, 0x5555)):
            struct.pack_into('>H', high, address * 2, lanes)
        _, expected_high = expected_rectangle(high, destination, 3, 4)
        expected_low = bytearray(low)
        for plane, seed in ((expected_high, high), (expected_low, low)):
            for target, source in enumerate((seam_source, first), destination):
                plane[target * 2:target * 2 + 2] = seed[source * 2:source * 2 + 2]

        self.cpu.mem_write(LOW, low)
        args = (LOW, destination, (1 << 8) | 2, 100)
        self.assertEqual(water_call(self.cpu, self.entries['water_restore_fixture'],
                                    bytes(high), args), (OK, expected_high))
        self.assertEqual(self.cpu.mem_read(LOW, len(low)), expected_low)

    def assert_restore(self, page, destination, width, height, camera, rows):
        low = random.Random(0x3ABC).randbytes(len(self.seed))
        expected_high = expected_restore(self.seed, rows, width)
        expected_low = expected_restore(low, rows, width)
        self.cpu.mem_write(LOW, low)
        args = (LOW, destination, (page << 16) | (height << 8) | width, camera)
        self.assertEqual(water_call(self.cpu, self.entries['restore_fixture'],
                                    self.seed, args), expected_high)
        self.assertEqual(self.cpu.mem_read(LOW, len(low)), expected_low[1])

    def test_restore_rect_keeps_aligned_pairs_and_byte_edges_on_both_pages(self):
        for page, origin, first in ((0, 0x0AD4, 0x0AD4 + 2 * PAGE_WORDS),
                                    (1, SEAM + 1 + PAGE_WORDS, 0x0AD5)):
            for phase in (0, 1):
                for width in (1, 2, 3, 4, 7, 8, 9, 27, 82):
                    with self.subTest(page=page, phase=phase, width=width):
                        rows = [(first + phase + 84 * r, origin + phase + 84 * r)
                                for r in range(12)]
                        self.assert_restore(page, origin + phase, width, 12, 100, rows)

    def test_restore_rect_must_not_copy_cropped_rows(self):
        origin = 0x0AD5
        for camera, span in ((103, range(3, 12)), (-60, range(7))):
            with self.subTest(camera=camera):
                rows = [(origin + 2 * PAGE_WORDS + 84 * r, origin + 84 * r) for r in span]
                self.assert_restore(0, origin, 5, 12, camera, rows)

    def test_multirow_restore_keeps_inclusive_source_and_first_error_prefix(self):
        origin = SEAM - 84
        rows = [(HIGH_WORDS - 1 - 84, origin), (HIGH_WORDS - 1, origin + 84),
                (0x0AD4 + 84, origin + 168)]
        self.assert_restore(0, origin, 3, 3, 100, rows)
        origin = HIGH_WORDS - 1 - 84
        rows = [(origin + PAGE_WORDS, origin), (origin + 84 + PAGE_WORDS, origin + 84)]
        self.assert_restore(1, origin, 3, 3, 100, rows)
