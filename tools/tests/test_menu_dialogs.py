#!/usr/bin/env python3
"""Pad dialog headers hide baked menu art without changing their border or rows."""
from pathlib import Path
import contextlib
import hashlib
import io
import struct
import tempfile
import sys
import unittest
from unittest import mock

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import jz_menus as M
import jj1fmt as J
from celpack import decode_packed
from jz_palette import rgb15


class PadDialogHeaderTests(unittest.TestCase):
    def test_key_and_pad_dialogs_use_the_dos_panel(self):
        palette = [(value, value, value) for value in range(256)]
        palette[16] = (0, 0, 0)
        background = bytes([73]) * (M.W * M.H)
        highlight = bytes([91]) * (M.W * M.H)
        key = (1, 2, 3)
        glyph = {'pixels': bytes([240, 240, 240, 240]), 'width': 2, 'height': 2}
        font = {'glyphs': [glyph] * 96, 'space_width': 2}
        emitted = {}
        overlays = {}

        def retain(name, image, transparent):
            self.assertEqual(transparent, key)
            emitted[name] = image.copy()

        with mock.patch.object(M, 'emit', side_effect=retain), \
                mock.patch.object(M, 'emit_indexed_overlay',
                                  side_effect=lambda name, pixels: overlays.update({name: pixels})):
            M.dialog_screens(background, highlight, palette, font, key, controls_only=True)
        self.assertEqual(set(emitted), {'controls', 'joystick'})
        self.assertEqual(set(overlays), {'controls', 'joystick'})

        selected = bytearray(background)
        left, top, width, height = M.RECTS[3]
        for y in range(top, top + height):
            for x in range(left, left + width):
                selected[y * M.W + x] = highlight[y * M.W + x]

        for name, title in (('controls', 'CUSTOM KEY SETUP'),
                            ('joystick', 'DIGITAL PAD SETUP')):
            with self.subTest(dialog=name):
                expected = M.indexed(bytes(selected), M.W, M.H, palette)
                M.box(expected, (40, 41, 281, 195), palette, selected, M.shade_table(palette))
                M.text(expected, font, title, 58, 43, palette, gap=1)
                self.assertEqual(emitted[name].tobytes(), expected.tobytes())
                # DOS bevels: raised outer frame, sunken inner frame.
                for point, index in (((40, 41), 243), ((281, 41), 242), ((40, 195), 241),
                                     ((281, 195), 241), ((44, 63), 241), ((276, 63), 241),
                                     ((44, 191), 242), ((276, 191), 243), ((100, 100), 16)):
                    self.assertEqual(emitted[name].getpixel(point), palette[index], point)
                self.assertEqual(emitted[name].getpixel((0, 0)), palette[73])


def decode_member(member):
    width, height, layers, flags = struct.unpack_from('>4H', member)
    if layers > 8 or flags:
        raise AssertionError('indexed menu logical member')
    pixels = [None] * (width * height)
    for layer in range(layers):
        group, zero, offset, size = struct.unpack_from('>HHII', member, 8 + layer * 12)
        cel = member[offset:offset + size]
        if zero or group > 7 or cel[:4] != b'CCB ' or cel[80:84] != b'PDAT':
            raise AssertionError('indexed menu group/chunks')
        if struct.unpack_from('>I', cel, 84)[0] != size - 80:
            raise AssertionError('indexed menu serializes no PLUT')
        codes = decode_packed(cel[88:], width, height, 6)
        for position, code in enumerate(value for row in codes for value in row):
            if code is not None:
                if code > 31 or pixels[position] is not None:
                    raise AssertionError('indexed menu disjoint local codes')
                pixels[position] = group * 32 + code
    return width, height, pixels


def original_world_font_xlat(original):
    """Read the actual NE loader's eight MOV immediates, never RGB aliases."""
    executable = (original / 'FILE0001.EXE').read_bytes()
    if hashlib.sha256(executable).hexdigest() != (
            '928d2623282f7ddecb61946600dcdcc9e128beecb734233e8d38940992298078'):
        raise AssertionError('unbound Original NE')
    ne = struct.unpack_from('<I', executable, 0x3c)[0]
    segment_table = ne + struct.unpack_from('<H', executable, ne + 0x22)[0]
    shift = struct.unpack_from('<H', executable, ne + 0x32)[0]
    segment1 = struct.unpack_from('<H', executable, segment_table)[0] << shift
    if executable[segment1 + 0x1b2:segment1 + 0x1ba] != b'\x07FONTMN2':
        raise AssertionError('compiled GAME font source binding')
    if executable[segment1 + 0x11a4:segment1 + 0x11ad] != bytes.fromhex(
            'b98000b8fffffcf3ab'):
        raise AssertionError('compiled GAME XLAT default key255')
    xlat = [255] * 256
    for index in range(8):
        offset = segment1 + 0x11b0 + index * 6
        if executable[offset:offset + 5] != b'\x26\xc6\x85' + struct.pack('<H', 240 + index):
            raise AssertionError('compiled GAME XLAT instruction')
        xlat[240 + index] = executable[offset + 5]
    return xlat


class OriginalMenuIndexedTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.original = Path(M.ORIG)
        reader = J.Reader((cls.original / 'MENU.000').read_bytes())
        cls.raw_palette = J.rle_decode(reader, 768)
        cls.palette = J.scale_palette(list(struct.iter_unpack('3B', cls.raw_palette)))
        cls.background = J.rle_decode(reader, M.W * M.H)
        cls.highlight = J.rle_decode(reader, M.W * M.H)
        cls.font = J.load_font(str(cls.original / 'FONTMN2.0FN'))
        cls.world_xlat = original_world_font_xlat(cls.original)

    def test_mnf3_retains_raw_menu_palette_and_each_actual_glyph_index(self):
        with tempfile.TemporaryDirectory() as directory:
            with mock.patch.object(M, 'OUT', directory):
                M.font_bank(self.font, self.raw_palette)
            bank = (Path(directory) / 'menufont.bin').read_bytes()
        self.assertEqual(struct.unpack_from('>4sIII', bank),
                         (b'MNF3', 96, len(bank), 0))
        self.assertEqual(bank[16:784], self.raw_palette)
        self.assertEqual(bank[784:1360], bytes(576))  # Final owned live PLUT storage.
        end = 1360 + 96 * 12
        palettes = [self.palette] + [J.load_blocks(str(path))['palette']
                                    for path in sorted(self.original.glob('BLOCKS.[0-9][0-9][0-9]'))]
        self.assertEqual(len(palettes), 35)
        for code in range(32, 128):
            offset, size, advance = struct.unpack_from('>III', bank, 1360 + (code - 32) * 12)
            glyph_index = M.glyph_index(chr(code).lower())
            glyph = (self.font['glyphs'][glyph_index]
                     if glyph_index < len(self.font['glyphs']) else None)
            if glyph is None or code == 32:
                self.assertEqual((offset, size, advance), (0, 0, self.font['space_width']))
                continue
            source = glyph['pixels'][:glyph['width'] * glyph['height']]
            self.assertEqual(advance, glyph['width'])
            if not any(source):
                self.assertEqual((offset, size), (0, 0))
                continue
            self.assertEqual(offset, end)
            cel = bank[offset:offset + size]
            self.assertEqual(struct.unpack_from('>II', cel, 72),
                             (glyph['width'], glyph['height']))
            self.assertEqual(struct.unpack_from('>I', cel, 64)[0] & 0x17, 4)
            self.assertEqual(struct.unpack_from('>I', cel, 84)[0], size - 80)
            codes = [value for row in decode_packed(cel[88:], glyph['width'],
                                                   glyph['height'], 6) for value in row]
            self.assertEqual([None if value is None else 224 + value for value in codes],
                             [None if value == 0 else value for value in source])
            for palette in palettes:
                for mode in (0, 1, 2):
                    for world in (False, True):
                        source_indices = []
                        for value in source:
                            native = self.world_xlat[value] if world else value
                            if (native == 255 if world else native == 0):
                                source_indices.append(None)
                            elif world:
                                source_indices.append(native | (0, 32, 48)[mode])
                            else:
                                source_indices.append(native + (8 if mode else 0))
                        plut = []
                        for local in range(16, 24):
                            native = self.world_xlat[224 + local] if world else 224 + local
                            native = ((native | (0, 32, 48)[mode]) if world else
                                      native + (8 if mode else 0))
                            plut.append(rgb15(palette[native]))
                        actual = [None if value is None else plut[value - 16] for value in codes]
                        expected = [None if value is None else rgb15(palette[value])
                                    for value in source_indices]
                        self.assertEqual(actual, expected)
            end = offset + size
        self.assertEqual(end, len(bank))

    def test_actual_overlay_source_rasters_survive_all_34_world_palettes(self):
        descriptors = {
            'setup': ('GAMEPLAY OPTIONS', (50, 69, 271, 194), (68, 71)),
            # In-game captures of the DOS dialogs, which differ from the main menu.
            'load': ('LOAD GAME', (40, 40, 280, 141), (50, 41)),
            'save': ('SAVE GAME', (40, 40, 280, 141), (50, 41)),
            'controls': ('CUSTOM KEY SETUP', (40, 41, 281, 195), (58, 43)),
            'joystick': ('DIGITAL PAD SETUP', (40, 41, 281, 195), (58, 43)),
            'gameoptions': ('ESC PRESSED', (20, 20, 168, 147), (30, 21)),
        }
        with tempfile.TemporaryDirectory() as directory:
            with mock.patch.object(M, 'OUT', directory), \
                    mock.patch.object(M, 'emit'), contextlib.redirect_stdout(io.StringIO()):
                M.dialog_screens(self.background, self.highlight, self.palette,
                                 self.font, (1, 2, 3))
            banks = {name: (Path(directory) / (name + '-overlay.bin')).read_bytes()
                     for name in descriptors}
        palettes = [J.load_blocks(str(path))['palette']
                    for path in sorted(self.original.glob('BLOCKS.[0-9][0-9][0-9]'))]
        self.assertEqual(len(palettes), 34)
        for name, (title, rect, origin) in descriptors.items():
            bank = banks[name]
            self.assertEqual(struct.unpack_from('>4sHH', bank), (b'MDB2', 1, 0))
            offset, size = struct.unpack_from('>II', bank, 8)
            self.assertEqual(offset + size, len(bank))
            width, height, raster = decode_member(bank[offset:offset + size])
            self.assertEqual((width, height), (320, 200))
            expected = [None] * (width * height)
            left, top, right, bottom = rect
            for y in range(top, bottom):
                for x in range(left, right + 1):
                    expected[y * width + x] = 31
            for x0, y0, x1, y1, lit, shade in (
                    (left, top, right, bottom - 1, 13, 15),
                    (left + 4, top + 21, right - 4, bottom - 5, 15, 13)):
                for x in range(x0, x1 + 1):
                    expected[y0 * width + x] = lit
                    expected[y1 * width + x] = shade
                for y in range(y0, y1 + 1):
                    expected[y * width + x0] = lit
                    expected[y * width + x1] = shade
                expected[y1 * width + x0] = shade
                expected[y0 * width + x1] = shade
            x, y = origin
            for character in title:
                index = M.glyph_index(character)
                glyph = self.font['glyphs'][index]
                if glyph is None or character == ' ':
                    x += self.font['space_width'] + 2
                    continue
                for row in range(glyph['height']):
                    for column in range(glyph['width']):
                        value = glyph['pixels'][row * glyph['width'] + column]
                        if value:
                            expected[(y + row) * width + x + column] = self.world_xlat[value]
                x += glyph['width'] + 1
            self.assertEqual(raster, expected)
            for palette in palettes:
                actual = [None if value is None else rgb15(palette[value]) for value in raster]
                oracle = [None if value is None else rgb15(palette[value]) for value in expected]
                self.assertEqual(actual, oracle)
            # The panel is opaque index31; outside coverage remains absent.
            self.assertEqual(raster[0], None)
            self.assertIn(31, raster)
            # Same source packet bytes are reused for every palette; no RGB bake.
            self.assertLessEqual(((len(bank) + 2047) // 2048) * 2048, 10240)


if __name__ == '__main__':
    unittest.main()
