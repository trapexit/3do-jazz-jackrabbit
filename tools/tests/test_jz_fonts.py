#!/usr/bin/env python3
"""Actual PANEL/FONTS parity through HDB3, independent GDB3/QPN3 and HIX2."""

import contextlib
import hashlib
import io
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import jj1fmt as J
from celpack import decode_packed
from jz_palette import encode_indexed_member, rgb15
import jz_fonts as F
import runtime_assets as R

from hud_codec_fixtures import malformed_hud_banks, quad_panel, wrap_panel


def panel_pixels(panel):
    """Independent bounded QPN3 byte walker, not the producer/consumer decoder."""
    if len(panel) < 16:
        raise AssertionError('QPN3 truncated header')
    magic, width, height, count, rows, map_bytes = struct.unpack_from('>4s4HI', panel)
    if (magic, width, height, rows) != (b'QPN3', 336, 32, 32) or not 1 <= count <= 2688:
        raise AssertionError('QPN3 header')
    map_start = 16 + count * 4 + rows * 2
    end = map_start + map_bytes
    if end > len(panel) or len(panel) != (end + 3) & ~3 or any(panel[end:]):
        raise AssertionError('QPN3 extent/padding')
    dictionary = struct.unpack_from('>%dI' % count, panel, 16)
    offsets = struct.unpack_from('>32H', panel, 16 + count * 4)
    if offsets[0] or any(a >= b for a, b in zip(offsets, offsets[1:])):
        raise AssertionError('QPN3 row ordering')
    pixels = []
    frequencies = [0] * count
    for row, start in enumerate(offsets):
        stop = offsets[row + 1] if row + 1 < rows else map_bytes
        if not start < stop <= map_bytes:
            raise AssertionError('QPN3 row extent')
        cursor = map_start + start
        for _ in range(84):
            if cursor >= map_start + stop:
                raise AssertionError('QPN3 truncated row')
            code = panel[cursor]
            cursor += 1
            if code & 128:
                if cursor >= map_start + stop:
                    raise AssertionError('QPN3 truncated two-byte ID')
                code = ((code & 127) << 8) | panel[cursor]
                cursor += 1
                if code < 128:
                    raise AssertionError('QPN3 noncanonical ID')
            if code >= count:
                raise AssertionError('QPN3 dictionary ID')
            frequencies[code] += 1
            pair = dictionary[code]
            low, high = pair >> 16, pair & 65535
            pixels.extend(((low >> (pixel * 4)) & 15) |
                          (((high >> (pixel * 4)) & 15) << 4) for pixel in range(4))
        if cursor != map_start + stop:
            raise AssertionError('QPN3 trailing row bytes')
    ranked = sorted(zip(dictionary, frequencies), key=lambda item: (-item[1], item[0]))
    if (len(set(dictionary)) != count or not all(frequencies) or
            list(dictionary) != [pair for pair, _ in ranked]):
        raise AssertionError('QPN3 frequency/numeric dictionary order')
    return width, height, pixels


def glyph_members(bank):
    """Retained independent coded6 walk with disjoint coverage and full identity."""
    magic, count, reserved = struct.unpack_from('>4sHH', bank)
    if (magic, count, reserved) != (b'GDB3', 119, 0):
        raise AssertionError('GDB3 directory')
    previous = 8 + count * 8
    members = []
    for index in range(count):
        offset, size = struct.unpack_from('>II', bank, 8 + index * 8)
        if offset != ((previous + 3) & ~3) or not size:
            raise AssertionError('GDB3 member order/alignment')
        member = bank[offset:offset + size]
        width, height, layers, flags = struct.unpack_from('>4H', member)
        if not width or not height or layers > 8 or flags:
            raise AssertionError('GDB3 logical geometry')
        pixels = [None] * (width * height)
        layer_end = 8 + layers * 12
        previous_group = -1
        for layer in range(layers):
            group, zero, start, length = struct.unpack_from('>HHII', member, 8 + layer * 12)
            if not previous_group < group < 8 or zero or start != ((layer_end + 3) & ~3):
                raise AssertionError('GDB3 layer order/alignment')
            cel = member[start:start + length]
            if len(cel) != length or cel[:4] != b'CCB ' or cel[80:84] != b'PDAT':
                raise AssertionError('GDB3 CEL chunks')
            if struct.unpack_from('>I', cel, 4)[0] != 80:
                raise AssertionError('GDB3 CCB extent')
            if struct.unpack_from('>II', cel, 72) != (width, height):
                raise AssertionError('GDB3 layer geometry')
            ccb_flags, = struct.unpack_from('>I', cel, 12)
            pre0, = struct.unpack_from('>I', cel, 64)
            if ccb_flags & 0x30 != 0x30 or pre0 & 0x17 != 4:
                raise AssertionError('coded6 opaque literal black')
            if struct.unpack_from('>I', cel, 84)[0] != length - 80:
                raise AssertionError('GDB3 has no serialized PLUT')
            values = decode_packed(cel[88:], width, height, 6)
            for position, code in enumerate(value for row in values for value in row):
                if code is not None:
                    if code > 31 or pixels[position] is not None:
                        raise AssertionError('GDB3 P-mode/disjoint coverage')
                    pixels[position] = group * 32 + code
            previous_group = group
            layer_end = start + length
        if layer_end != size:
            raise AssertionError('GDB3 member exact extent')
        members.append((width, height, pixels))
        previous = offset + size
    if previous != len(bank):
        raise AssertionError('GDB3 bank exact extent')
    return members


def logical_members(bank):
    """Read the wrapper, map original IDs, and route panel42 only through QPN3."""
    if len(bank) < 32 or len(bank) > 49152:
        raise AssertionError('HDB3 owner/header extent')
    header = struct.unpack_from('>4sHH6I', bank)
    magic, count, panel_id, glyph_at, glyph_bytes, panel_at, panel_bytes, zero1, zero2 = header
    if ((magic, count, panel_id, glyph_at, zero1, zero2) != (b'HDB3', 120, 42, 32, 0, 0)
            or panel_at != (glyph_at + glyph_bytes + 3) & ~3
            or panel_at + panel_bytes != len(bank)
            or any(bank[glyph_at + glyph_bytes:panel_at])):
        raise AssertionError('HDB3 wrapper ranges/alignment/reserved')
    members = glyph_members(bank[glyph_at:glyph_at + glyph_bytes])
    members.insert(panel_id, panel_pixels(bank[panel_at:]))
    return members


class NativeHudAssetTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.bank = F.build_native_hud()
        cls.cel_bank = F.build_hud_bank()
        cls.cels = logical_members(cls.cel_bank)
        original = Path(F.ORIG)
        cls.panel = J.rle_decode(J.Reader((original / 'PANEL.000').read_bytes()), 46272)
        font_data = (original / 'FONTS.000').read_bytes()
        cls.font_digest = hashlib.sha256(font_data).hexdigest()
        reader = J.Reader(font_data)
        cls.glyphs = []
        cls.glyph_headers = []
        for _ in range(reader.u16()):
            header = reader.block(8)
            native_width, height = struct.unpack_from('<HH', header)
            width = native_width * 4
            planar = reader.block(width * height)
            plane_bytes = width * height // 4
            pixels = bytes(planar[(position % 4) * plane_bytes + position // 4]
                           for position in range(width * height))
            cls.glyphs.append((width, height, pixels))
            cls.glyph_headers.append(header)
        cls.palette = J.load_blocks(str(original / 'BLOCKS.000'))['palette']

    def member(self, index):
        offset, width, height, length = struct.unpack_from('>IHHI', self.bank, 16 + index * 12)
        self.assertEqual(length, width * height)
        return width, height, self.bank[offset:offset + length]

    def assert_source(self, index, width, height, source, key=None):
        self.assertEqual(self.member(index),
                         (width, height, bytes(128 if value == key else value
                                               for value in source)))
        self.assertEqual(self.cels[index],
                         (width, height, [None if value == key else value for value in source]))

    def test_header_directory_and_bounded_aligned_payload(self):
        self.assertEqual(struct.unpack_from('>4sIHHI', self.bank),
                         (b'HIX2', len(self.bank), 120, 0, 16 + 120 * 12))
        self.assertEqual(len(self.bank), 47256)
        self.assertEqual(len(self.bank), F.HUD_NATIVE_SOURCE_BYTES)
        self.assertEqual(F.HUD_BANK_CAPACITY, 49152)
        self.assertLessEqual(len(self.cel_bank), F.HUD_BANK_CAPACITY)
        self.assertEqual(len(self.cels), 120)
        previous_end = 16 + 120 * 12
        for member in range(120):
            offset, width, height, length = struct.unpack_from('>IHHI', self.bank,
                                                              16 + member * 12)
            self.assertEqual(offset, (previous_end + 3) & ~3)
            self.assertEqual(length, width * height)
            self.assertEqual(self.bank[previous_end:offset], bytes(offset - previous_end))
            previous_end = offset + length
        self.assertEqual(previous_end, len(self.bank))

    def test_glyph_payloads_are_unchanged_coded6_for_all119_original_ids(self):
        glyph_at, glyph_bytes = struct.unpack_from('>II', self.cel_bank, 8)
        glyphs = self.cel_bank[glyph_at:glyph_at + glyph_bytes]
        for original in range(120):
            if original == 42:
                continue
            ordinal = original if original < 42 else original - 1
            offset, size = struct.unpack_from('>II', glyphs, 8 + ordinal * 8)
            width, height, source = self.member(original)
            keyed = original in (19, 20, 21) or original >= 83
            expected = encode_indexed_member(source, width, height, 128 if keyed else None)
            with self.subTest(original=original, ordinal=ordinal):
                self.assertEqual(glyphs[offset:offset + size], expected)

    def test_qpn3_numeric_nibbles_and_dictionary_id_boundary(self):
        width, height, pixels = panel_pixels(quad_panel())
        self.assertEqual((width, height), (336, 32))
        self.assertEqual(pixels, [0x40, 0x51, 0x62, 0x73] * 2688)
        ids = [[0] * 84 for _ in range(32)]
        for code in range(1, 129):
            ids[code // 84][code % 84] = code
        panel = quad_panel(ids, list(range(129)))
        decoded = panel_pixels(panel)[2]
        for row in range(32):
            for quad in range(84):
                pair = ids[row][quad]
                expected = [((pair >> (pixel * 4)) & 15) << 4 for pixel in range(4)]
                self.assertEqual(decoded[(row * 336 + quad * 4):(row * 336 + quad * 4 + 4)],
                                 expected)
        R.validate_hud(wrap_panel(self.cel_bank, panel))

    def test_real_publication_validator_rejects_malformed_external_owners(self):
        R.validate_hud(self.cel_bank)
        for reason, malformed in malformed_hud_banks(self.cel_bank):
            with self.subTest(reason=reason):
                with self.assertRaises(ValueError):
                    R.validate_hud(malformed)

    def test_publication_validator_compares_all120_original_source_identities(self):
        expected = {}
        for original in range(120):
            width, height, pixels = self.member(original)
            keyed = original in (19, 20, 21) or original >= 83
            expected[original] = (width, height, pixels, 128 if keyed else None, False)
        R.validate_hud(self.cel_bank, expected)
        for original in (0, 41, 42, 43, 119):
            changed = dict(expected)
            width, height, pixels, key, masked = changed[original]
            changed[original] = (width, height, bytes((pixels[0] ^ 1,)) + pixels[1:], key, masked)
            with self.subTest(original=original):
                with self.assertRaises(ValueError):
                    R.validate_hud(self.cel_bank, changed)

    def test_independent_walker_rejects_malformed_external_owners(self):
        for reason, malformed in malformed_hud_banks(self.cel_bank):
            with self.subTest(reason=reason):
                with self.assertRaises((AssertionError, struct.error, IndexError)):
                    logical_members(malformed)

    def test_physical_panel_includes_sixteen_pixel_source_row_spill(self):
        expected = bytes(self.panel[y * 320 + x]
                         for y in range(32) for x in range(336))
        self.assert_source(42, 336, 32, expected)
        for y in range(32):
            self.assertEqual(expected[y * 336 + 320:(y + 1) * 336],
                             self.panel[(y + 1) * 320:(y + 1) * 320 + 16])
        self.assertGreater(max(expected), 31)

    def test_all_native_text_cache_sources_are_opaque_exact_indices(self):
        for symbol in range(40):
            expected = bytes(self.panel[(40 + y) * 320 + symbol * 8 + x]
                             for y in range(8) for x in range(8))
            with self.subTest(symbol=symbol):
                self.assert_source(43 + symbol, 8, 8, expected)

    def test_all_digits_and_digit_cache_sources_are_exact(self):
        for symbol in range(13):
            expected = bytes(self.panel[(48 + y) * 320 + symbol * 8 + x]
                             for y in range(7) for x in range(8))
            self.assert_source(symbol, 8, 7, expected)
        self.assertEqual((F.HUD_NATIVE_PANEL_INDEX, F.HUD_NATIVE_CACHE_TEXT_FIRST,
                          F.HUD_NATIVE_CACHE_TEXT_COUNT, F.HUD_NATIVE_TALLY_FIRST,
                          F.HUD_NATIVE_MEMBER_COUNT), (42, 43, 40, 83, 120))

    def test_weapon_planes_and_each_rolling_source_row_are_exact(self):
        for weapon in range(6):
            expected = bytearray()
            for row in range(26):
                base = 55 * 320 + weapon * 2048 + row * 64
                expected.extend(self.panel[base + plane * 16 + column]
                                for column in range(16) for plane in range(4))
            self.assert_source(13 + weapon, 64, 26, expected)
            for row in range(26):
                self.assertEqual(self.cels[13 + weapon][2][row * 64:(row + 1) * 64],
                                 list(expected[row * 64:(row + 1) * 64]))

    def test_font_messages_preserve_key254_and_every_original_index(self):
        for member, text in ((19, 'PAUSE'), (20, 'GET READY'), (21, 'TIME UP')):
            width = sum(16 if letter == ' ' else self.glyphs[ord(letter) - 65][0]
                        for letter in text)
            height = max(self.glyphs[ord(letter) - 65][1] for letter in text if letter != ' ')
            expected = bytearray([254]) * (width * height)
            x = 0
            for letter in text:
                if letter == ' ':
                    x += 16
                    continue
                glyph_width, glyph_height, source = self.glyphs[ord(letter) - 65]
                for y in range(glyph_height):
                    expected[y * width + x:y * width + x + glyph_width] = (
                        source[y * glyph_width:(y + 1) * glyph_width])
                x += glyph_width
            self.assert_source(member, width, height, expected, 254)

    def test_energy_columns_preserve_native_indices_before_hdx_stretch(self):
        for member, color in enumerate((31, 24, 17, 80) + tuple(range(32, 48)), 22):
            self.assert_source(member, 1, 7, bytes([color]) * 7)

    def test_all_original_glyphs_decode_losslessly_through_both_directories(self):
        self.assertEqual(self.font_digest,
                         '50e3d4906b28950d03e8401272b94c22bc0c051a4b4fc2fa2b19f7fa79145dd3')
        decoded = F.load_tally_glyphs()
        for symbol, (width, height, source) in enumerate(self.glyphs):
            self.assertEqual(decoded[symbol], (width, height, source, self.glyph_headers[symbol]))
            self.assert_source(83 + symbol, width, height, source, 254)
            raster = self.cels[83 + symbol][2]
            for position, value in enumerate(source):
                if value == 0:
                    self.assertEqual(raster[position], 0)  # Opaque black, never a key.
                if value == 30:
                    self.assertEqual(raster[position], 30)  # Not low4 alias14.

    def test_all_34_original_palettes_retain_every_hud_pixel_and_fade_identity(self):
        paths = sorted(Path(F.ORIG).glob('BLOCKS.[0-9][0-9][0-9]'))
        self.assertEqual(len(paths), 34)
        for path in paths:
            palette = J.load_blocks(str(path))['palette']
            # Test direct OUTPUT and transformed OUTPUT, including color aliases.
            outputs = (palette, [(min((r // 4 + 15) * 2, 63) * 4, g // 8 * 4,
                                  b // 8 * 4) for r, g, b in palette])
            for output in outputs:
                groups = [[rgb15(output[group * 32 + local]) for local in range(32)]
                          for group in range(8)]
                for member, (_, _, indices) in enumerate(self.cels):
                    source = self.member(member)[2]
                    keyed = member in (19, 20, 21) or member >= 83
                    expected = [None if keyed and value == 128 else rgb15(output[value])
                                for value in source]
                    actual = [None if value is None else groups[value >> 5][value & 31]
                              for value in indices]
                    with self.subTest(palette=path.name, member=member):
                        self.assertEqual(actual, expected)
                        self.assertEqual([value is not None for value in indices],
                                         [not (keyed and value == 128) for value in source])

    def test_composed_proportional_tally_text_matches_original_rasters(self):
        for text in ('TIME ', 'ENEMIES', 'ITEMS', 'PERFECT', 'SCORE',
                     '0123456789', '100%', '0001230', 'PAUSE', 'GET READY', 'TIME UP'):
            symbols = [None if char == ' ' else ord(char) - 65 if char.isalpha()
                       else 36 if char == '%' else 26 + int(char) for char in text]
            width = sum(16 if symbol is None else self.glyphs[symbol][0] for symbol in symbols)
            height = max(self.glyphs[symbol][1] for symbol in symbols if symbol is not None)
            expected = [199] * (width * height)
            actual = expected.copy()
            x = 0
            for symbol in symbols:
                if symbol is None:
                    x += 16
                    continue
                glyph_width, glyph_height, source = self.glyphs[symbol]
                raster = self.cels[83 + symbol][2]
                for y in range(glyph_height):
                    for column in range(glyph_width):
                        position = y * glyph_width + column
                        destination = y * width + x + column
                        if source[position] != 254:
                            expected[destination] = source[position]
                        if raster[position] is not None:
                            actual[destination] = raster[position]
                x += glyph_width
            self.assertEqual(actual, expected)
            if text in ('PAUSE', 'GET READY', 'TIME UP'):
                message = {'PAUSE': 19, 'GET READY': 20, 'TIME UP': 21}[text]
                message_width, message_height, message_pixels = self.cels[message]
                self.assertEqual((width, height), (message_width, message_height))
                self.assertEqual(actual, [199 if value is None else value
                                          for value in message_pixels])

    def test_real_hud_producer_emits_complete_protocol_and_member_manifest(self):
        with tempfile.TemporaryDirectory() as directory:
            with mock.patch.object(F, 'OUT', directory), \
                    contextlib.redirect_stdout(io.StringIO()):
                F.main([])
            output = Path(directory)
            self.assertEqual((output / 'hud.bin').read_bytes(), self.cel_bank)
            self.assertEqual((output / 'native_hud.bin').read_bytes(), self.bank)
            manifest = json.loads((output / 'hud.json').read_text())
            self.assertEqual(manifest['format'], 'HDB3')
            self.assertEqual(manifest['bytes'], len(self.cel_bank))
            self.assertEqual(manifest['owner_bytes'], 49152)
            self.assertEqual(manifest['hix_bytes'], 47256)
            self.assertEqual([member['id'] for member in manifest['members']], list(range(120)))
            self.assertEqual([member['kind'] for member in manifest['members']],
                             ['panel' if index == 42 else 'glyph' for index in range(120)])
            self.assertEqual([member['ordinal'] for member in manifest['members']
                              if member['kind'] == 'glyph'], list(range(119)))
            self.assertEqual(manifest['members'][42]['name'], 'panel')
            self.assertEqual(manifest['members'][83]['name'], 'hud_tally0')

    def test_invalid_original_source_never_publishes_over_existing_outputs(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            original = root / 'original'
            output = root / 'output'
            original.mkdir()
            output.mkdir()
            (original / 'PANEL.000').write_bytes((Path(F.ORIG) / 'PANEL.000').read_bytes())
            font = bytearray((Path(F.ORIG) / 'FONTS.000').read_bytes())
            struct.pack_into('<H', font, 0, 0)
            (original / 'FONTS.000').write_bytes(font)
            sentinels = {'hud.bin': b'previous runtime owner',
                         'hud.json': b'previous complete metadata',
                         'native_hud.bin': b'previous oracle', 'untouched.cel': b'untouched'}
            for name, content in sentinels.items():
                (output / name).write_bytes(content)
            with mock.patch.object(F, 'ORIG', str(original)), \
                    mock.patch.object(F, 'OUT', str(output)):
                with self.assertRaisesRegex(ValueError, 'completion glyph count'):
                    F.convert_hud()
            self.assertEqual({path.name: path.read_bytes() for path in output.iterdir()},
                             sentinels)

    def test_native_only_cli_never_reads_palette_or_changes_existing_cels(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            sentinels = {'hud.bin': b'existing HDB3', 'hud.json': b'existing metadata',
                         'panel.cel': b'existing panel CEL'}
            for name, content in sentinels.items():
                (output / name).write_bytes(content)
            with mock.patch.object(F, 'OUT', directory), \
                    mock.patch.object(F, 'convert_hud', side_effect=AssertionError('CEL regen')), \
                    mock.patch.object(F.J, 'load_blocks', side_effect=AssertionError('palette')), \
                    contextlib.redirect_stdout(io.StringIO()):
                F.main(['--native-hud-only'])
            self.assertEqual((output / 'native_hud.bin').read_bytes(), self.bank)
            for name, content in sentinels.items():
                self.assertEqual((output / name).read_bytes(), content)


if __name__ == '__main__':
    unittest.main()
