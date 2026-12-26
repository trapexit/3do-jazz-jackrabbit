#!/usr/bin/env python3
"""Full source-index terrain/coded-layer, RGB6 and native VGA regressions."""

import hashlib
import os
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.dirname(__file__)))

from celpack import decode_packed
import jj1fmt as J
import jz_convert as C
from jz_convert import ORIG
from jz_palette import encode_indexed_bank, encode_indexed_member, encode_rgb6_palette, rgb15
from runtime_assets import validate_terrain


def decode_member(member):
    """Independent full-index compositor; malformed/overlapping layers fail."""
    width, height, layers, flags = struct.unpack_from('>4H', member)
    if not width or not height or layers > 8 or flags > 1:
        raise AssertionError('invalid indexed logical member')
    result = [[None] * width for _ in range(height)]
    previous = 8 + layers * 12
    previous_group = -1
    for layer in range(layers):
        group, reserved, offset, size = struct.unpack_from('>HHII', member, 8 + layer * 12)
        if (not previous_group < group < 8 or reserved or offset != previous
                or offset & 3 or size < 96 or offset + size > len(member)):
            raise AssertionError('invalid indexed layer directory')
        cel = member[offset:offset + size]
        if (cel[:4] != b'CCB ' or struct.unpack_from('>II', cel, 4) != (80, 0)
                or cel[80:84] != b'PDAT'
                or struct.unpack_from('>I', cel, 84)[0] != size - 80
                or struct.unpack_from('>II', cel, 72) != (width, height)):
            raise AssertionError('invalid indexed CCB/PDAT extent')
        pre0 = struct.unpack_from('>I', cel, 64)[0]
        if pre0 != (height - 1) << 6 | 4:
            raise AssertionError('not coded6 CCB preamble')
        pixels = decode_packed(cel[88:], width, height, 6)
        for y, row in enumerate(pixels):
            for x, value in enumerate(row):
                if value is not None:
                    if value >= 32 or result[y][x] is not None:
                        raise AssertionError('P-mode value or overlapping layers')
                    result[y][x] = group * 32 + value
        previous = offset + size
        previous_group = group
    if previous != len(member):
        raise AssertionError('member trailing bytes')
    return result


def bank_member(bank, slot):
    offset, size = struct.unpack_from('>II', bank, 8 + slot * 8)
    if not offset or not size:
        return None
    return bank[offset:offset + size]


def source_tile_states(levels):
    """Independent BLOCKS-prefix graph from original filename/route metadata."""
    identities = {(int(entry['src'][5]), int(entry['src'][7:])): entry['index']
                  for entry in levels}
    by_index = {entry['index']: entry for entry in levels}
    blocks, extensions = {}, {}
    for entry in levels:
        level = entry['lv']
        ext = level.blocks_ext if level.blocks_ext != '999' else '%03d' % level.world_num
        extensions[entry['index']] = ext
        if ext not in blocks:
            blocks[ext] = J.load_blocks(os.path.join(ORIG, 'BLOCKS.' + ext))
    pending = [(identities[(0, world)], ((None, 0),) * 240)
               for _, world, _ in C.EPISODES]
    visited, states = set(), {}
    while pending:
        index, previous = pending.pop()
        if (index, previous) in visited:
            continue
        visited.add((index, previous))
        entry = by_index[index]
        ext = extensions[index]
        count = len(blocks[ext]['tiles'])
        current = tuple((ext, slot) if slot < count else previous[slot]
                        for slot in range(240))
        states.setdefault(index, set()).add(current)
        level = entry['lv']
        destinations = {(level.next_level, level.next_world)}
        destinations.update((event.multi_a, event.multi_b)
                            for type_id, event in enumerate(level.events)
                            if type_id in level.grid_event and event.modifier == 41)
        for pair in destinations:
            if pair != (99, 99):
                pending.append((identities[pair], current))
    return states, blocks, extensions


def _vga_mode_zero(cpu, latch, plane, gc0, gc1, gc3, gc8):
    """Independent VGA write-mode0 ALU, before the sequencer plane write mask."""
    rotate = gc3 & 7
    rotated = ((cpu >> rotate) | (cpu << ((8 - rotate) & 7))) & 255
    source = (255 if gc0 & (1 << plane) else 0) if gc1 & (1 << plane) else rotated
    operation = (gc3 >> 3) & 3
    if operation == 1:
        source &= latch
    elif operation == 2:
        source |= latch
    elif operation == 3:
        source ^= latch
    return (source & gc8) | (latch & (255 ^ gc8))


class OriginalMaterialTests(unittest.TestCase):
    def test_fixed_latch35_truth_table_all_sources_and_planes(self):
        #1:3ab2..3ab9 seeds20 in all four planes;5:1ae4..1af7 primes52.
        # BIOS13 leaves EnableSetReset GC1=0; GC0=3f is therefore inactive.
        for plane in range(4):
            for source in range(256):
                self.assertEqual(_vga_mode_zero(source, 0x20, plane, 0x3f, 0, 0x18, 15),
                                 0x20 | (source & 15))
        self.assertEqual(_vga_mode_zero(0xa6, 0x20, 2, 0x3f, 0, 0x18, 15), 0x26)
        self.assertEqual(_vga_mode_zero(0xa6, 0x31, 2, 0x3f, 0, 0x18, 15), 0x37)
        self.assertEqual(_vga_mode_zero(0xa6, 0x20, 2, 0x3f, 15, 0x18, 15), 0x2f)

    def test_original_source_headers_define_plain_and_masked_storage_classes(self):
        names = {'MAINCHAR.000'}
        names.update('SPRITES.%03d' % entry['sprite_world'] for entry in C.discover_levels())
        for name in sorted(names):
            with open(os.path.join(ORIG, name), 'rb') as source:
                raw = source.read()
            reader = J.Reader(raw)
            count = reader.u16()
            if name != 'MAINCHAR.000':
                reader.skip(count * 2)
            for slot in range(count):
                if reader.eof():
                    break
                start = reader.tell()
                if reader.u8() == 255:
                    reader.skip(1)
                    continue
                reader.seek(start)
                header = struct.unpack_from('<5H', raw, start)
                record = J.read_sprite_record(reader)
                if record.get('blank'):
                    continue
                with self.subTest(source=name, slot=slot):
                    if record['masked']:
                        self.assertNotEqual(header[3], 0)
                        self.assertNotIn(header[4], (0, 65535))
                    else:
                        self.assertEqual(header[3], 0)
                        self.assertEqual(header[4], 65535)
                    # Native1:055c/0b19 writes plain class1; physical masked
                    # cache offsets at1:0770/0cd4 take the separate flat35 path.

    def test_actual_blocks_rgb6_collisions_require_provenance(self):
        def native(ext, index):
            return tuple(v >> 2 for v in J.load_blocks(
                os.path.join(ORIG, 'BLOCKS.' + ext))['palette'][index])

        def flash(color):
            return (min((color[0] + 15) * 2, 63), color[1] >> 1, color[2] >> 1)

        def rgb555(color):
            return ((color[0] >> 1) << 10) | ((color[1] >> 1) << 5) | (color[2] >> 1)

        def interpolate(source, destination, factor):
            # Nonblocking6:2b4e..2b7d; no forced exact final endpoint.
            return tuple(a + ((b - a) * factor // 256) if b >= a else
                         a - ((a - b) * factor // 256) for a, b in zip(destination, source))

        red_even, red_odd = native('016', 47), native('016', 223)
        self.assertEqual((red_even, red_odd), ((8, 0, 0), (9, 0, 0)))
        self.assertEqual((rgb555(red_even), rgb555(red_odd)), (0x1000, 0x1000))
        self.assertEqual((rgb555(flash(red_even)), rgb555(flash(red_odd))),
                         (0x5c00, 0x6000))
        self.assertEqual(47 & 15, 223 & 15)
        green_odd, green_even = native('001', 20), native('001', 57)
        self.assertEqual((green_odd, green_even), ((0, 27, 0), (0, 26, 0)))
        self.assertEqual(rgb555(green_odd), rgb555(green_even))
        self.assertEqual(flash(green_odd), flash(green_even))
        self.assertEqual((rgb555(interpolate(green_odd, flash(green_odd), 8 * 17)),
                          rgb555(interpolate(green_even, flash(green_even), 8 * 17))),
                         (0x1d40, 0x1d20))  # Reverse31 phase17.
        self.assertEqual((rgb555(interpolate(flash(green_odd), green_odd, 17 * 2)),
                          rgb555(interpolate(flash(green_even), green_even, 17 * 2))),
                         (0x05a0, 0x0580))  # Initial15 phase2, before the14-tick reversal.


    def test_original_cache_owner_is_raw_needed_main_then_world_not_available(self):
        main = J.load_sprites(os.path.join(ORIG, 'MAINCHAR.000'))
        groups = C.event_sprite_groups(C.discover_levels())
        self.assertEqual(len(groups), 39)
        for group in groups.values():
            world = group['entry']['sprite_world']
            with open(os.path.join(ORIG, 'SPRITES.%03d' % world), 'rb') as source:
                raw = source.read()
            count = struct.unpack_from('<H', raw)[0]
            xs, ys = raw[2:2 + count], raw[2 + count:2 + count * 2]
            admitted_main = [slot for slot, source in enumerate(main['sprites'])
                             if source['rec'] and not source['rec'].get('blank')
                             and source['rec']['masked'] and slot < count
                             and (xs[slot] != 255 or ys[slot] != 255)]
            self.assertTrue(admitted_main)
            expected = admitted_main[0]
            self.assertEqual(group['cache_owner'], expected)
            self.assertEqual(group['bank']['sprites'][expected]['rec'],
                             main['sprites'][expected]['rec'])


class IndexedPaletteTests(unittest.TestCase):
    def assert_source_pixels(self, member, pixels, width, height, key):
        expected = [[None if value == key else value for value in
                     pixels[y * width:(y + 1) * width]] for y in range(height)]
        self.assertEqual(decode_member(member), expected)

    def test_all256_indices_all8_groups_and_opaque_zero(self):
        pixels = bytes(range(256))
        member = encode_indexed_member(pixels, 256, 1, None)
        self.assertEqual(struct.unpack_from('>4H', member), (256, 1, 8, 0))
        self.assert_source_pixels(member, pixels, 256, 1, None)
        self.assertEqual([struct.unpack_from('>H', member, 8 + layer * 12)[0]
                          for layer in range(8)], list(range(8)))

    def test_aliased_colors_do_not_merge_index_identity(self):
        palette = [(0, 0, 0)] * 256
        palette[112], palette[113] = (64, 80, 96), (65, 80, 96)
        self.assertEqual(rgb15(palette[112]), rgb15(palette[113]))
        pixels = bytes((112, 112, 113, 113, 0, 127, 192, 192))
        member = encode_indexed_member(pixels, 8, 1, 127)
        self.assert_source_pixels(member, pixels, 8, 1, 127)
        self.assertEqual(decode_member(member)[0][2:4], [113, 113])

    def test_short_row_prefix_unaligned_values_and_cross_byte_headers(self):
        fixtures = (
            (bytes((1, 127, 2, 3, 127, 4, 5, 6)), 8, 1, 127),
            (bytes((1, 254, 2, 254, 3, 254, 4, 254)), 4, 2, 254),
            (bytes((1, 2, 3, 4, 5, 6)), 3, 2, 254),
            ((bytes((9,)) * 65) + bytes((127,)) * 65, 65, 2, 127),
            (bytes((254,)) * 8, 4, 2, 254),
        )
        for pixels, width, height, key in fixtures:
            with self.subTest(width=width, height=height, key=key):
                self.assert_source_pixels(encode_indexed_member(pixels, width, height, key),
                                          pixels, width, height, key)
        one = encode_indexed_member(bytes((31,)), 1, 1, None)
        offset = struct.unpack_from('>I', one, 12)[0]
        self.assertEqual(one[offset + 88:offset + 96], bytes((0, 0x40, 0x7c, 0, 0, 0, 0, 0)))

    def test_absent_and_fully_transparent_members_keep_distinct_geometry(self):
        transparent = encode_indexed_member(bytes((254,)) * 8, 4, 2, 254)
        self.assertEqual(transparent, struct.pack('>4H', 4, 2, 0, 0))
        last = encode_indexed_member(bytes((0, 255, 254, 0)), 4, 1, 254, True)
        bank = encode_indexed_bank({12: transparent, 255: last}, b'SBK2')
        self.assertEqual(bank[:8], struct.pack('>4sHH', b'SBK2', 256, 0))
        self.assertIsNone(bank_member(bank, 0))
        self.assertEqual(bank_member(bank, 12), transparent)
        self.assertEqual(bank_member(bank, 255), last)
        self.assertEqual(struct.unpack_from('>H', last, 6)[0], 1)
        self.assert_source_pixels(last, bytes((0, 255, 254, 0)), 4, 1, 254)
        previous = 2056
        for slot in range(256):
            offset, size = struct.unpack_from('>II', bank, 8 + slot * 8)
            if size:
                self.assertEqual(offset, previous)
                self.assertEqual(offset & 3, 0)
                previous += size
            else:
                self.assertEqual(offset, 0)
        self.assertEqual(previous, len(bank))

    def test_masked_class_does_not_replace_or_quantize_source_values(self):
        pixels = bytes((32, 47, 53, 127, 128, 255))
        plain = encode_indexed_member(pixels, 6, 1, None)
        masked = encode_indexed_member(pixels, 6, 1, None, True)
        self.assertEqual(plain[:6] + plain[8:], masked[:6] + masked[8:])
        self.assertEqual(struct.unpack_from('>H', masked, 6)[0], 1)
        self.assert_source_pixels(masked, pixels, 6, 1, None)

    def test_all_rgb6_bits_and_all_palette_indices_have_explicit_storage(self):
        main = [(index & 63, (index * 3) & 63, (index * 7) & 63) for index in range(256)]
        sky = [(index & 63, (index * 5) & 63, (index * 11) & 63) for index in range(512)]
        palette = encode_rgb6_palette(main, sky)
        self.assertEqual(len(palette), 2336)
        self.assertEqual(struct.unpack_from('>4sI4H4I', palette),
                         (b'PAL4', 2336, 4, 256, 512, 0, 32, 800, 0, 0))
        self.assertEqual(palette[32:800], bytes(component for color in main for component in color))
        self.assertEqual(palette[800:], bytes(component for color in sky for component in color))
        for colors, skies in ((main[:-1], sky), (main, sky[:-1]),
                               ([(64, 0, 0)] + main[1:], sky)):
            with self.assertRaises(ValueError):
                encode_rgb6_palette(colors, skies)

    def test_actual_palette53_is_not_flat_white_and32_ramp_is_complete(self):
        blocks = J.load_blocks(os.path.join(ORIG, 'BLOCKS.000'))
        payload = C._encode_block_palette(blocks)
        for index in range(256):
            self.assertEqual(payload[32 + index * 3:35 + index * 3],
                             bytes(component >> 2 for component in blocks['palette'][index]))
        color = blocks['palette'][53]
        self.assertGreater(color[1], color[0])
        self.assertGreater(color[1], color[2])
        self.assertNotEqual(rgb15(color), 0x7fff)
        self.assertEqual(payload[32 + 32 * 3:32 + 48 * 3],
                         bytes(component >> 2 for color in blocks['palette'][32:48]
                               for component in color))

    def test_bank_identity_geometry_and_capacity_rejections(self):
        member = encode_indexed_member(bytes((0,)), 1, 1, None)
        for magic, count in ((b'TBK2', 256), (b'SBK2', 256), (b'MDB2', 1)):
            payload = encode_indexed_bank({0: member}, magic, count)
            self.assertEqual(bank_member(payload, 0), member)
        for magic, count in ((b'TBK1', 256), (b'SBK2', 120), (b'HDB2', 120),
                             (b'HDB3', 120), (b'GDB3', 120), (b'MDB2', 2)):
            with self.assertRaises(ValueError):
                encode_indexed_bank({0: member}, magic, count)
        with self.assertRaisesRegex(ValueError, '119 genuine glyph'):
            encode_indexed_bank({0: member}, b'GDB3', 119)
        with self.assertRaises(ValueError):
            encode_indexed_bank({0: member}, capacity=2056)
        with self.assertRaises(ValueError):
            encode_indexed_member(bytes((0,)), 2, 1, None)

    def test_explicit_cache_owner_header_is_source_member_not_reserved_padding(self):
        masked = encode_indexed_member(bytes((1,)), 1, 1, None, True)
        plain = encode_indexed_member(bytes((1,)), 1, 1, None)
        bank = encode_indexed_bank({3: masked}, b'SBK2', cache_owner=3)
        self.assertEqual(struct.unpack_from('>H', bank, 6)[0], 4)
        self.assertEqual(bank_member(bank, 3), masked)
        for magic, members, owner in ((b'TBK2', {3: masked}, 3),
                                       (b'SBK2', {3: plain}, 3),
                                       (b'SBK2', {3: masked}, 4)):
            with self.assertRaises(ValueError):
                encode_indexed_bank(members, magic, cache_owner=owner)

    def test_terrain_writer_matches_proven_stock_and_routed_banks(self):
        identities = {
            'tiles007.bin': (181392, 'a3ca8decd81c8b84bbe0a6f7dfe1d35a6e47677ba273d22f0d8592858dd37d47'),
            'tiles-level0044.bin': (196496, '671fe1144b7e635e22d4db0bde38f6f0a3b87bddf527c86ef352a5234e3674d2'),
            'tiles-level0047.bin': (198160, '672138d251d81bad07107ce2d8f54f70b12a0c928023cbc92cfb111fc8b3a4f4'),
        }
        entries = {entry['tiles']: entry for entry in C.discover_levels()}
        with tempfile.TemporaryDirectory() as directory, mock.patch.object(C, 'OUT', directory):
            for name, identity in identities.items():
                with self.subTest(bank=name):
                    entry = entries[name]
                    ext = entry['tiles_ext']
                    palette_name = name + '.pal'
                    made = C.convert_tiles(ext, entry.get('tile_sources'), name)
                    self.assertEqual(set(made), {name, palette_name})
                    bank = (Path(directory) / name).read_bytes()
                    self.assertEqual((len(bank), hashlib.sha256(bank).hexdigest()), identity)
                    blocks = J.load_blocks(os.path.join(ORIG, 'BLOCKS.' + ext))
                    self.assertEqual((Path(directory) / palette_name).read_bytes(),
                                     C._encode_block_palette(blocks))

    def test_paired_terrain_producer_keeps_authored_slots_and_full_indices(self):
        full_range = bytes(range(256)) * 4
        solid = b'\xc8' * 1024
        all_key = b'\x7f' * 1024
        tiles = [full_range, solid, full_range, all_key, None]
        bank = C.encode_terrain_bank(tiles)
        self.assertEqual(struct.unpack_from('>4s3HIH5H', bank),
                         (b'PTB1', 256, 1, 2, 528, 0, 1, 0, 1, 0xfffe, 0xffff))
        self.assertEqual(len(bank), 528 + 1024 + 1152)
        self.assertEqual(bank[528:532], b'\xcc\xcc\x88\x88')
        validate_terrain(bank, tiles)
        for invalid, message in (([None] * 241, 'slot count'), ([bytes(1023)], '32x32')):
            with self.assertRaisesRegex(ValueError, message):
                C.encode_terrain_bank(invalid)

    def test_all_current_banks_all79_routes_full256_value_source_parity(self):
        levels = C.discover_levels()
        payloads = C.encode_indexed_banks(levels)
        groups = C.event_sprite_groups(levels)
        states, source_blocks, extensions = source_tile_states(levels)
        normal = {entry['world']: entry['index'] for entry in levels
                  if entry['level'] == 0}
        expected_names = ({entry['tiles'] for entry in levels} |
                          {directory[5:] + '/sprites.bin' for directory in groups})
        self.assertEqual(len(levels), 79)
        self.assertEqual(set(payloads), expected_names)
        self.assertEqual({entry['src'] for entry in levels if 'tile_sources' in entry},
                         {'LEVEL0.018', 'LEVEL3.020'})
        remaining = C.indexed_bank_residency(levels, payloads)
        self.assertEqual(set(remaining), {entry['src'] for entry in levels})
        self.assertGreaterEqual(min(remaining.values()), 0)
        seen = set()
        for entry in levels:
            name = entry['tiles']
            bank = payloads[name]
            self.assertEqual(bank[:4], b'PTB1')
            owners = struct.unpack_from('>256H', bank, 16)
            ext = extensions[entry['index']]
            self.assertEqual(entry['tiles_ext'], ext)
            count = len(source_blocks[ext]['tiles'])
            candidates = states.get(entry['index'])
            if candidates is None:
                candidates = {tuple((ext, slot) if slot < count else previous[slot]
                                    for slot in range(240))
                              for previous in states[normal[entry['world']]]}
            required = {tile if tile < 240 else 0
                        for tile in C.native_tile_consumers(entry['lv'])}
            for slot in required:
                with self.subTest(scene=entry['src'], required_tile=slot):
                    self.assertNotEqual(owners[slot], 0xffff)
                    self.assertEqual(len({state[slot] for state in candidates}), 1)
                    self.assertNotIn((None, 0), {state[slot] for state in candidates})
            if 'tile_sources' in entry:
                sources = [{state[slot] for state in candidates} for slot in range(240)]
                expected = tuple(next(iter(owner)) if len(owner) == 1 else (None, 0)
                                 for owner in sources)
                self.assertEqual(entry['tile_sources'], expected)
                tiles = [source_blocks[owner]['tiles'][slot] if owner is not None else None
                         for owner, slot in expected]
            else:
                self.assertTrue(all(slot < count for slot in required))
                tiles = source_blocks[ext]['tiles']
            if name in seen:
                continue
            seen.add(name)
            with self.subTest(bank=name):
                validate_terrain(bank, tiles)
        self.assertEqual(len(groups), 39)
        for directory, group in groups.items():
            name = directory[5:] + '/sprites.bin'
            seen.add(name)
            bank = payloads[name]
            self.assertEqual(bank[:4], b'SBK2')
            world = group['entry']['sprite_world']
            with open(os.path.join(ORIG, 'SPRITES.%03d' % world), 'rb') as source:
                anchors = source.read()
            count = struct.unpack_from('<H', anchors)[0]
            main = J.load_sprites(os.path.join(ORIG, 'MAINCHAR.000'))
            expected_owner = next(slot for slot, item in enumerate(main['sprites'])
                                  if item['rec'] and not item['rec'].get('blank')
                                  and item['rec']['masked'] and slot < count
                                  and (anchors[2 + slot] != 255 or
                                       anchors[2 + count + slot] != 255))
            self.assertEqual(struct.unpack_from('>H', bank, 6)[0], expected_owner + 1)
            for slot in range(256):
                with self.subTest(bank=name, slot=slot):
                    member = bank_member(bank, slot)
                    if slot not in group['present']:
                        self.assertIsNone(member)
                        continue
                    rec = group['bank']['sprites'][slot]['rec']
                    self.assertEqual(struct.unpack_from('>4H', member),
                                     (rec['width'], rec['height'],
                                      len({value >> 5 for value in rec['pixels'] if value != J.SKEY}),
                                      int(bool(rec['masked']))))
                    self.assert_source_pixels(member, rec['pixels'], rec['width'],
                                              rec['height'], J.SKEY)
        self.assertEqual(seen, set(payloads))

    def test_tile_consumers_include_guardians_orbs_foreground_and_cache_mutations(self):
        levels = {entry['src']: entry for entry in C.discover_levels()}
        self.assertTrue({54, 110, 160, 161, 162, 170, 171, 172}.issubset(
            C.native_tile_consumers(levels['LEVEL0.040']['lv'])))
        self.assertIn(5, C.native_tile_consumers(levels['LEVEL0.018']['lv']))
        extra_members = 0
        for entry in levels.values():
            level = entry['lv']
            consumers = C.native_tile_consumers(level)
            if level.sky_orb_flag == 1:
                self.assertTrue(set(range(level.sky_orb_tile, level.sky_orb_tile + 4))
                                .issubset(consumers))
            if 123 in level.grid_event and level.events[123].movement not in (37, 38):
                self.assertTrue({level.events[123].multi_a & 255,
                                 level.events[123].multi_b & 255}.issubset(consumers))
            for type_id in set(level.grid_event):
                if not 0 < type_id < 122 or level.events[type_id].movement != 21:
                    continue
                event = level.events[type_id]
                self.assertIn(event.multi_a & 255, consumers)
                if event.multi_b & 255:
                    self.assertIn(event.multi_b & 255, consumers)
                self.assertTrue(set(range(240, 256)).issubset(consumers))
            canonical = {tile if tile < 240 else 0 for tile in consumers}
            grid = {tile if tile < 240 else 0 for tile in level.grid_tile}
            extra_members += len(canonical - (grid | {76}))
        self.assertEqual(extra_members, 121)

    def test_unrouted_variant_rule_is_not_a_filename_special_case(self):
        levels = C.discover_levels()
        variant = next(entry for entry in levels if entry['src'] == 'LEVEL3.020')
        variant['src'] = 'LEVEL9.020'
        variant['level'] = 9
        C.resolve_tile_inheritance(levels)
        self.assertEqual(variant['tile_sources'],
                         tuple(('020', slot) if slot < 180 else ('006', slot)
                               for slot in range(240)))
        blocks, tiles = C.load_native_tiles(variant['tiles_ext'], variant['tile_sources'])
        current = J.load_blocks(os.path.join(ORIG, 'BLOCKS.020'))
        self.assertEqual(blocks, current)
        self.assertEqual(tiles[:180], current['tiles'])
        inherited = J.load_blocks(os.path.join(ORIG, 'BLOCKS.006'))
        self.assertEqual(tiles[180:194], inherited['tiles'][180:194])

    def test_required_non_grid_tile_without_source_owner_is_rejected(self):
        levels = C.discover_levels()
        entry = next(entry for entry in levels if entry['src'] == 'LEVEL0.003')
        entry['lv'].sky_orb_flag = 1
        entry['lv'].sky_orb_tile = 200
        with self.assertRaisesRegex(ValueError, 'tile200 has no canonical source owner'):
            C.resolve_tile_inheritance(levels)

    def test_route_dependent_required_canonical_art_is_rejected(self):
        levels = C.discover_levels()
        target = next(entry for entry in levels if entry['src'] == 'LEVEL0.018')
        root = next(entry for entry in levels if entry['src'] == 'LEVEL0.006')
        root['secret_index'] = target['index']
        with self.assertRaisesRegex(ValueError, 'route-dependent canonical artwork'):
            C.resolve_tile_inheritance(levels)

    def test_shared_bank_name_cannot_hide_incompatible_canonical_sources(self):
        levels = C.discover_levels()
        first = next(entry for entry in levels if entry['src'] == 'LEVEL0.000')
        other = dict(next(entry for entry in levels if entry['src'] == 'LEVEL0.003'))
        other['tiles'] = first['tiles']
        with self.assertRaisesRegex(ValueError, 'incompatible canonical tile banks'):
            C.encode_indexed_banks([first, other])


if __name__ == '__main__':
    unittest.main()
