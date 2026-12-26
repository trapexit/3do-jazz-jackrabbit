#!/usr/bin/env python3
"""ANM5 source identity, seek, and checked wire fixtures independent of DOS assets."""

import os
import struct
import sys
import unittest

from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.dirname(__file__)))

from jz_scene_stream import _encode_stream, decode_stream, encode_stream, validate_stream


WIDTH, HEIGHT = 320, 200
PIXELS = WIDTH * HEIGHT
SECTOR = 2048
DIRECTORY = 20 + 768
PALETTE = tuple((4 * i, 0, 0) if i < 33 else (15, 3, 2) if i == 100 else
                (i * 13 % 256, i * 73 % 256, i * 193 % 256) for i in range(256))


def _image(indices):
    image = Image.frombytes('P', (WIDTH, HEIGHT), indices)
    image.putpalette([channel for color in PALETTE for channel in color])
    return image.convert('RGB')


def _native(indices, gain):
    colors = [struct.pack('>H', (r // 4 * gain // 512) * 1024 +
                          (g // 4 * gain // 512) * 32 + b // 4 * gain // 512)
              for r, g, b in PALETTE]
    return b''.join(colors[index] for index in indices)


def _layout(data):
    magic, count, size, windows, header_bytes = struct.unpack_from('>4s4I', data)
    directory = [struct.unpack_from('>III', data, DIRECTORY + i * 12)
                 for i in range(windows)]
    offsets = struct.unpack_from('>%dI' % count, data, DIRECTORY + windows * 12)
    return magic, size, header_bytes, directory, offsets


def _set_word(data, offset, word):
    data = bytearray(data)
    struct.pack_into('>I', data, offset, word)
    return data


def _set_byte(data, offset, value):
    data = bytearray(data)
    data[offset] = value
    return data


class SceneStreamTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        blank = bytes(PIXELS)
        canvas = bytearray(blank)
        for index in range(1, 33):
            x = index + 2 if index <= 16 else index + 4
            canvas[5 * WIDTH + x] = index
        canvas[5 * WIDTH + 19] = canvas[-1] = 33
        cls.patches = [blank, bytes(canvas), bytes(canvas)]
        cls.patch_frames = [_image(pixels) for pixels in cls.patches]
        cls.patch_stream = encode_stream(cls.patch_frames, PALETTE)

        # A full solid canvas plus two 1x1 deltas fit; the third delta forces
        # the next window. Previous-source checkpoints contain both RGB6 reds.
        canvas = bytearray(blank)
        cls.seek_indices = [blank]
        for x in range(1, 6):
            canvas[-x] = 2 if x % 2 else 3
            cls.seek_indices.append(bytes(canvas))
        cls.seek_frames = [_image(pixels) for pixels in cls.seek_indices]
        cls.seek_stream = _encode_stream(cls.seek_frames, PALETTE, 2488)

    def test_canonical_delta_groups_crop_and_zero_delta(self):
        data = self.patch_stream
        magic, size, header, windows, offsets = _layout(data)
        self.assertEqual((magic, size, header), (b'ANM5', len(data), SECTOR))
        self.assertEqual(windows[0][:2], (0, header))
        self.assertEqual(len(windows), 1)
        self.assertEqual(offsets[0], 0)
        self.assertEqual(data[20:DIRECTORY], bytes(value // 4 for rgb in PALETTE for value in rgb))
        delta = header + offsets[1]
        self.assertEqual(struct.unpack_from('>I', data, delta)[0], 2)
        geom, wh, nbytes = struct.unpack_from('>III', data, delta + 4)
        self.assertEqual((geom, wh), ((3 << 16) | (5 << 8) | 32, (34 << 16) | 1))
        self.assertEqual(data[delta + 16:delta + 48], bytes(range(1, 33)))
        second = delta + 48 + nbytes
        geom, wh, _ = struct.unpack_from('>III', data, second)
        self.assertEqual((geom, wh), ((19 << 16) | (5 << 8) | 1, (301 << 16) | 195))
        self.assertEqual(data[second + 12:second + 16], b'\x21\0\0\0')
        self.assertEqual(windows[0][2], offsets[-1] + 4)
        self.assertEqual(data[header + offsets[-1]:header + offsets[-1] + 4], bytes(4))
        oracle = [_native(pixels, 256) for pixels in self.patches]
        self.assertEqual(decode_stream(data), oracle)
        self.assertEqual(validate_stream(data, oracle), 3)
        self.assertEqual(encode_stream(iter(self.patch_frames), PALETTE), data)

    def test_rgb6_alias_and_gain_do_not_collapse_distinct_dac_colors(self):
        original = bytes([2]) * PIXELS
        changed = original[:-1] + b'\x03'
        alias = original[:-1] + bytes([100])
        frames = [_image(indices) for indices in (original, changed, alias)]
        data = encode_stream(frames, PALETTE)
        _, _, header, windows, offsets = _layout(data)
        self.assertEqual(data[header + offsets[1] + 16], 3)
        self.assertEqual(offsets[2] + 4, windows[0][2])
        self.assertEqual(validate_stream(data, frames), 3)
        with self.assertRaisesRegex(ValueError, 'frame 1 differs'):
            validate_stream(data, [frames[0], frames[0], frames[2]])
        for gain in (0, 171, 256):
            with self.subTest(gain=gain):
                self.assertEqual(decode_stream(data, gain),
                                 [_native(indices, gain) for indices in (original, changed, alias)])
        faded = decode_stream(data, 171)
        self.assertEqual(faded[0][-2:], b'\0\0')
        self.assertEqual(faded[1][-2:], b'\x04\x00')
        for gain in (-1, 257, 128.0):
            with self.assertRaisesRegex(ValueError, 'gain'):
                decode_stream(data, gain)

    def test_first_fit_windows_checkpoint_and_exact_source_identity(self):
        data = self.seek_stream
        _, size, header, windows, offsets = _layout(data)
        self.assertEqual([first for first, _, _ in windows], [0, 3, 5])
        self.assertEqual([start for _, start, _ in windows], [header, header + 4096, header + 8192])
        self.assertEqual(size, header + 12288)
        self.assertTrue(all(used <= 2488 for _, _, used in windows))
        self.assertEqual(offsets[0], 0)
        self.assertGreater(offsets[3], 0)
        self.assertGreater(offsets[5], 0)
        for _, start, used in windows:
            self.assertFalse(any(data[start + used:start + ((used + SECTOR - 1) // SECTOR) * SECTOR]))
        self.assertEqual(validate_stream(data, self.seek_frames), 6)
        self.assertEqual(decode_stream(data, 171), [_native(p, 171) for p in self.seek_indices])

        # Swapping the two red DAC indices in the checkpoint would be invisible
        # at full gain. Seek validation must compare index canvases, not pixels.
        checkpoint_slots = windows[1][1] + 16
        self.assertEqual(data[checkpoint_slots:checkpoint_slots + 3], b'\x00\x02\x03')
        bad = bytearray(data)
        bad[checkpoint_slots + 1:checkpoint_slots + 3] = b'\x03\x02'
        with self.assertRaisesRegex(ValueError, 'checkpoint differs'):
            decode_stream(bad)
        for expected in (5, self.seek_frames[:-1], self.seek_frames + self.seek_frames[:1]):
            with self.subTest(expected_type=type(expected)):
                with self.assertRaisesRegex(ValueError, 'frame count'):
                    validate_stream(data, expected)
        self.assertEqual(validate_stream(data, 6), 6)
        with self.assertRaisesRegex(ValueError, 'checkpoint and frame 1 exceed'):
            _encode_stream(self.seek_frames[:2], PALETTE, 2420)

    def test_rejects_bad_directory_patches_and_packed_rows(self):
        data = self.patch_stream
        _, _, header, windows, offsets = _layout(data)
        delta = header + offsets[1]
        pdat = delta + 48
        second = pdat + struct.unpack_from('>I', data, delta + 12)[0]
        second_pdat = second + 16
        first_row_end = second_pdat + (data[second_pdat] + 2) * 4
        tests = [
            ('total_bytes', data[:-1]),
            ('magic', _set_byte(data, 0, 0)),
            ('header extent', _set_word(data, 16, 4096)),
            ('header extent', _set_word(data, 4, 0xffffffff)),
            ('header padding', _set_byte(data, header - 1, 1)),
            ('RGB6 palette', _set_byte(data, 20, 64)),
            ('first source ordinal', _set_word(self.seek_stream, DIRECTORY + 12, 0)),
            ('window extent', _set_word(data, DIRECTORY + 4, header + 4)),
            ('window extent', _set_word(data, DIRECTORY + 8, 229380)),
            ('window padding', _set_byte(data, header + windows[0][2], 1)),
            ('start the first window', _set_word(data, DIRECTORY + 12, 4)),
            ('record extent', _set_word(data, DIRECTORY + 16, 0)),
            ('group count', _set_word(data, delta, 9)),
            ('canvas geometry', _set_word(data, second + 4, (302 << 16) | 195)),
            ('PDAT length', _set_word(data, delta + 12, 7)),
            ('palette padding', _set_byte(data, second + 13, 1)),
            ('overlapping group palette', _set_byte(data, second + 12, 1)),
            ('noncanonical', _set_byte(data, second + 12, 100)),
            ('overlapping opaque patches', _set_word(data, second, (18 << 16) | (5 << 8) | 1)),
            ('row offset', _set_byte(data, pdat, 255)),
            ('packet exceeds layer width', _set_byte(data, pdat + 1, 0x7f)),
            ('outside group palette', _set_byte(data, pdat + 2, data[pdat + 2] | 0x80)),
            ('row padding', _set_byte(data, first_row_end - 1, data[first_row_end - 1] | 1)),
            ('trailing file bytes', _set_word(data + bytes(SECTOR), 8, len(data) + SECTOR)),
        ]
        for error, bad in tests:
            with self.subTest(error=error):
                with self.assertRaisesRegex(ValueError, error):
                    validate_stream(bad)

    def test_rejects_uncovered_initial_canvas_and_invalid_source(self):
        # A complete one-pixel local patch is not a complete initial canvas.
        record = (struct.pack('>4I', 1, 1, (1 << 16) | 1, 8) + bytes(4) +
                  b'\x00\x40' + bytes(6))
        prefix = (struct.pack('>4s4I', b'ANM5', 1, SECTOR * 2, 1, SECTOR) + bytes(768) +
                  struct.pack('>4I', 0, SECTOR, len(record), 0))
        data = prefix.ljust(SECTOR, b'\0') + record.ljust(SECTOR, b'\0')
        with self.assertRaisesRegex(ValueError, 'incomplete full canvas'):
            decode_stream(data)
        with self.assertRaisesRegex(ValueError, 'at least one frame'):
            encode_stream([], PALETTE)
        with self.assertRaisesRegex(ValueError, 'nonpalette RGB'):
            encode_stream([Image.new('RGB', (WIDTH, HEIGHT), (255, 255, 255))], PALETTE)
        with self.assertRaisesRegex(ValueError, '320x200 RGB'):
            encode_stream([Image.new('RGB', (1, 1))], PALETTE)


if __name__ == '__main__':
    unittest.main()
