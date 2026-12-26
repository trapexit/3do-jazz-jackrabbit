#!/usr/bin/env python3
"""Original Bonus prior owners and mandatory terminal source OPT-bit metadata."""

from pathlib import Path
import re
import struct
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import jj1fmt as J
import jz_convert as C
from test_event_assets import event_sections, source_paths


def source_blocks(path):
    """Read the original LEVEL RLE order independently of retained attributes."""
    reader = J.Reader(path.read_bytes(), 39)
    grid = J.rle_decode(reader, J.LW * J.LH * 2)
    flags = J.rle_decode(reader, 256)
    J.rle_decode(reader, J.MASKBYTES)
    paths = J.rle_decode(reader, J.PATHS * J.PATHLEN)
    properties = J.rle_decode(reader, J.EVENTS * J.ELENGTH)
    return grid, flags, properties, paths


def source_tile_prefix(path):
    """Count original BLOCKS 'ok' groups by their compressed extents."""
    raw = path.read_bytes()
    offset = 0
    for _ in range(3):
        offset += 2 + struct.unpack_from('<H', raw, offset)[0]
    loaded = 0
    for _ in range(J.TSETS):
        if raw[offset:offset + 2] != b'ok':
            break
        offset += 2
        for _ in range(J.TNUM):
            offset += 2 + struct.unpack_from('<H', raw, offset)[0]
            loaded += 1
    return loaded


def source_world_record(properties, type_id, difficulty):
    """FILE0001.EXE1:189c..1944, including signed strength and u8 wrap."""
    record = list(properties[type_id * 32:(type_id + 1) * 32])
    if type_id == 0:
        return bytes(record)
    if record[10] == 8:
        record[9] = (record[9] + (0, 20, 30, 40)[difficulty]) % 256
    if record[10] != 32 and record[4] not in (37, 38) and record[8] == 0:
        record[8] = 255
    if difficulty == 3 and record[10] == 0 and 1 <= record[9] <= 127:
        record[9] = (record[9] + 1) % 256
    for offset in (7, 16, 18):
        record[offset] = 0
    record[20] = type_id
    if record[2] != 0:
        record[2] = 128
    if record[4] == 21:
        record[5:7] = [128, 128]
    return bytes(record)


def source_alias(properties, property_id, difficulty):
    if property_id < 16 or property_id >= 254:
        return bytes(16)
    record = source_world_record(properties, property_id // 2, difficulty)
    offset = (property_id % 2) * 16
    return record[offset:offset + 16]


def source_completion_totals(path):
    """Read the four signed words at original metadata L-8, not actor counts."""
    raw = path.read_bytes()
    markers = list(re.finditer(rb'\x03[0-9]{3}', raw[-40:]))
    offset = len(raw) - 40 + markers[-1].start()
    return struct.unpack_from('<4h', raw, offset - 8)


def metadata_offset(payload):
    """Walk existing records through NEN2; never search arbitrary binary bytes."""
    offset = 14 + struct.unpack_from('>I', payload, 10)[0]
    offset += 4 + struct.unpack_from('>I', payload, offset)[0]
    assert payload[offset:offset + 4] == b'JAN1'
    offset += 6 + 2 * struct.unpack_from('>H', payload, offset + 4)[0]
    count = struct.unpack_from('>H', payload, offset)[0]
    offset += 2
    for _ in range(count):
        offset += 1 + 4 * payload[offset]
    for magic, size in ((b'EVN1', 16), (b'EVM3', 8)):
        assert payload[offset:offset + 4] == magic
        offset += 6 + size * struct.unpack_from('>H', payload, offset + 4)[0]
    assert payload[offset:offset + 4] == b'PTHS'
    count = struct.unpack_from('>H', payload, offset + 4)[0]
    offset += 6
    for _ in range(count):
        offset += 2 + 2 * struct.unpack_from('>H', payload, offset)[0]
    for magic in (b'NXTL', b'WATR'):
        assert payload[offset:offset + 4] == magic
        if magic == b'NXTL':
            assert payload[offset + 6:offset + 8] == bytes(2)
        offset += 8
    assert payload[offset:offset + 4] == b'BULT'
    offset += 6 + 20 * struct.unpack_from('>H', payload, offset + 4)[0]
    assert payload[offset:offset + 4] == b'LANM'
    offset += 5 + payload[offset + 4]
    offset += 1 + payload[offset]
    assert payload[offset:offset + 4] == b'EVD2'
    offset += 6 + 8 * struct.unpack_from('>H', payload, offset + 4)[0]
    assert payload[offset:offset + 4] == b'LCLR'
    assert payload[offset + 7] == 0
    assert struct.unpack_from('>H', payload, offset + 10)[0] == 256
    offset += 12 + 2 * 256 * 2
    assert payload[offset:offset + 4] == b'NEN2'
    assert payload[offset + 29:offset + 32] == bytes(3)
    return offset + 40


class NativeBonusContextAssetTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.levels = C.discover_levels()
        cls.original = Path(C.ORIG)
        cls.panel = J.rle_decode(J.Reader((cls.original / 'PANEL.000').read_bytes()), 46272)

    def convert(self, entry, directory):
        with mock.patch.object(C, 'OUT', directory):
            C.convert_level(entry)
        return (Path(directory) / entry['jlv']).read_bytes()

    def test_all_79_actual_fields_match_source_for_all_four_difficulties(self):
        self.assertEqual(len(self.levels), 79)
        self.assertEqual(self.panel[0x403f], 31)
        with tempfile.TemporaryDirectory() as directory:
            for entry in self.levels:
                with self.subTest(level=entry['src']):
                    lv = entry['lv']
                    grid, flags, properties, raw_paths = source_blocks(self.original / entry['src'])
                    self.assertEqual(lv.grid_raw, grid)
                    self.assertEqual(lv.tile_flags_raw, flags)
                    self.assertEqual(lv.event_properties_raw, properties)
                    self.assertEqual(flags[76], 0)
                    _, tiles = C.load_native_tiles(entry['tiles_ext'], entry.get('tile_sources'))
                    tile = tiles[76]
                    prior = 255 if flags[76] == 0 and tile[63] == tile[60] else tile[63]
                    payload = self.convert(entry, directory)
                    offset = metadata_offset(payload)
                    context = payload[offset:offset + 40]
                    formats = payload[offset + 40:]
                    self.assertEqual(len(payload), offset + 80)
                    self.assertEqual(len(context), 40)
                    self.assertEqual(len(formats), 40)
                    loaded = source_tile_prefix(self.original / ('BLOCKS.' + entry['tiles_ext']))
                    self.assertEqual(struct.unpack_from('>4sHH', formats), (b'TFO1', loaded, 0))
                    for slot, flag in enumerate(flags):
                        self.assertEqual(bool(formats[8 + (slot >> 3)] & (1 << (slot & 7))),
                                         flag == 0)
                    self.assertLessEqual(len(payload), C.LEVEL_DATA_CAPACITY)
                    self.assertEqual(context[:8], b'BHT1' + bytes((1, 31, prior, 0)))
                    self.assertEqual(payload[offset - 36:offset - 11], lv.environment_raw)
                    self.assertEqual(struct.unpack_from('>4h', payload, offset - 8),
                                     source_completion_totals(self.original / entry['src']))
                    for difficulty in range(4):
                        self.assertEqual(context[8:24], source_alias(properties, prior, difficulty))
                        self.assertEqual(context[24:40], source_world_record(properties, 96, difficulty)[:16])
                    self.assertEqual(context[24:40], bytes.fromhex('0000000000000000ff00000000000000'))
                    events, multis, details, paths = event_sections(payload)
                    self.assertEqual(len(events), 127 * 16)
                    self.assertEqual(len(multis), 127 * 8)
                    self.assertEqual(len(details), 127 * 8)
                    self.assertEqual(paths, source_paths(raw_paths))
                    for type_id, event in enumerate(lv.events):
                        record = events[type_id * 16:(type_id + 1) * 16]
                        self.assertEqual(record[:4], struct.pack('>HH', event.anim_left, event.anim_right))
                        self.assertEqual(record[4:12], bytes((event.difficulty, event.movement,
                                         event.magnitude, event.strength, event.modifier,
                                         event.points, event.bullet, event.bullet_period)))
                        self.assertEqual(record[13:], bytes((event.allowance, 0, 0)))
                        bullet = lv.bullets[event.bullet] if event.bullet < len(lv.bullets) else None
                        shot_speed = 0
                        if event.bullet_period and bullet:
                            shot_speed = max(1, min(8, abs(bullet['xspeed'][1]) or
                                                   abs(bullet['yspeed'][0])))
                        self.assertEqual(record[12], shot_speed)
                        self.assertEqual(multis[type_id * 8:(type_id + 1) * 8],
                                         bytes((event.multi_a, event.multi_b, event.piece_size,
                                                event.pieces, event.angle, event.speed - 1,
                                                event.reflection, properties[type_id * 32 + 27])))
                        self.assertEqual(details[type_id * 8:(type_id + 1) * 8],
                                         struct.pack('>4BHBx', event.anim_lfinish, event.anim_rfinish,
                                                     event.anim_lshoot, event.anim_rshoot,
                                                     event.anim_speed, event.sound))

    def test_exact_actual_special_aliases_and_full_byte_prior(self):
        expected = {
            'LEVEL0.000': (127, '000000003f0000000000000000000000'),
            'LEVEL0.003': (255, '00000000000000000000000000000000'),
            'LEVEL0.004': (255, '00000000000000000000000000000000'),
            'LEVEL0.012': (18, '00000000001c1c00ff00090509000000'),
            'LEVEL1.012': (18, '00000000001c1c00ff00090509000000'),
            'LEVEL0.020': (30, '0000000015808000ff01070109000000'),
            'LEVEL3.020': (30, '00000000000e0e00ff00070000000000'),
        }
        for entry in self.levels:
            if entry['src'] not in expected:
                continue
            with self.subTest(level=entry['src']):
                _, tiles = C.load_native_tiles(entry['tiles_ext'], entry.get('tile_sources'))
                context = C.encode_native_bonus_context(entry['lv'], tiles)
                prior, alias = expected[entry['src']]
                self.assertEqual(context[6], prior)
                self.assertEqual(context[8:24], bytes.fromhex(alias))

    def test_actual_even_alias_admission_census_all_difficulties(self):
        admitted = {difficulty: [] for difficulty in range(4)}
        even = []
        zero_style = []
        for entry in self.levels:
            _, tiles = C.load_native_tiles(entry['tiles_ext'], entry.get('tile_sources'))
            context = C.encode_native_bonus_context(entry['lv'], tiles)
            if context[6] < 16 or context[6] >= 254 or context[6] % 2:
                continue
            even.append(entry['src'])
            if context[8:24] == bytes.fromhex('0000000000000000ff00000000000000'):
                zero_style.append(entry['src'])
            for difficulty in range(4):
                if context[12] <= difficulty:
                    admitted[difficulty].append(entry['src'])
        self.assertEqual(len(even), 18)
        self.assertEqual(len(zero_style), 14)
        for difficulty in range(4):
            self.assertEqual(len(admitted[difficulty]), 17)
            self.assertEqual(set(even) - set(admitted[difficulty]), {'LEVEL0.020'})

    def test_raw_rle_buffers_are_retained_without_copying(self):
        decoded = {}
        decode = J.rle_decode

        def retain(reader, length=None, sized=True):
            result = decode(reader, length, sized)
            if length in (256, J.EVENTS * J.ELENGTH):
                decoded[length] = result
            return result

        with mock.patch.object(J, 'rle_decode', side_effect=retain):
            level = J.load_level(self.original / 'LEVEL0.000')
        self.assertIs(level.tile_flags_raw, decoded[256])
        self.assertIs(level.event_properties_raw, decoded[J.EVENTS * J.ELENGTH])

    def test_tile_optimization_flag_and_corner_equality_branches(self):
        level = SimpleNamespace(tile_flags_raw=bytes(256), event_properties_raw=bytes(127 * 32))
        tile = bytearray(1024)
        tile[60] = tile[63] = 127
        tiles = [None] * 77
        tiles[76] = tile
        self.assertEqual(C.encode_native_bonus_context(level, tiles)[6], 255)
        tile[60] = 126
        self.assertEqual(C.encode_native_bonus_context(level, tiles)[6], 127)
        tile[60] = 127
        flags = bytearray(256)
        flags[76] = 1
        level.tile_flags_raw = flags
        self.assertEqual(C.encode_native_bonus_context(level, tiles)[6], 127)
        for prior in range(256):
            with self.subTest(prior=prior):
                tile[63] = prior
                context = C.encode_native_bonus_context(level, tiles)
                self.assertEqual(context[6], prior)
                self.assertEqual(context[8:24], source_alias(level.event_properties_raw, prior, 0))
                self.assertEqual(context[7], 0)

    def test_routed_tile76_owner_not_raw_blocks_owner(self):
        entry = self.levels[0]
        _, tiles = C.load_native_tiles(entry['tiles_ext'], entry.get('tile_sources'))
        routed = list(tiles)
        tile = bytearray(1024)
        tile[60], tile[63] = 1, 127
        routed[76] = bytes(tile)
        with tempfile.TemporaryDirectory() as directory:
            with mock.patch.object(C, 'load_native_tiles', return_value=(J.load_blocks(
                    self.original / ('BLOCKS.' + entry['tiles_ext'])), routed)) as loader:
                payload = self.convert(entry, directory)
            loader.assert_called_once_with(entry['tiles_ext'], entry.get('tile_sources'))
        self.assertEqual(payload[metadata_offset(payload) + 6], 127)

    def test_bht_adds_40_bytes_and_missing_tfo_requires_full_metadata_refresh(self):
        entry = self.levels[0]
        with tempfile.TemporaryDirectory() as directory:
            actual = self.convert(entry, directory)
            with mock.patch.object(C, 'encode_native_bonus_context', return_value=b''):
                without_bht = self.convert(entry, directory)
            offset = metadata_offset(actual)
            self.assertEqual(actual[:offset], without_bht[:offset])
            self.assertEqual(actual[offset + 40:], without_bht[offset:])
            self.assertEqual(len(actual), len(without_bht) + 40)
            self.assertEqual(actual[offset:offset + 4], b'BHT1')
            self.assertEqual(actual[offset + 40:offset + 44], b'TFO1')
            path = Path(directory) / entry['jlv']
            missing_tfo = actual[:-40]
            path.write_bytes(missing_tfo)
            with mock.patch.object(C, 'OUT', directory), \
                    mock.patch.object(C, 'discover_levels', return_value=[entry]):
                with self.assertRaisesRegex(ValueError, 'NEN2/BHT1/TFO1'):
                    C.regenerate_native_bonus_context()
            self.assertEqual(path.read_bytes(), missing_tfo)
            # Only the full per-level metadata producer can migrate this owner.
            self.assertEqual(self.convert(entry, directory), actual)

    def test_metadata_only_regeneration_changes_only_bht_preserving_tfo(self):
        entry = self.levels[0]
        _, tiles = C.load_native_tiles(entry['tiles_ext'], entry.get('tile_sources'))
        context = C.encode_native_bonus_context(entry['lv'], tiles)
        with tempfile.TemporaryDirectory() as directory:
            current = self.convert(entry, directory)
            offset = metadata_offset(current)
            self.assertEqual(current[offset:offset + 40], context)
            unrelated = Path(directory) / 'untouched.anm'
            unrelated.write_bytes(b'unchanged animation owner')
            with mock.patch.object(C, 'OUT', directory), \
                    mock.patch.object(C, 'discover_levels', return_value=[entry]), \
                    mock.patch.object(C, 'convert_level', side_effect=AssertionError('body rerender')):
                C.regenerate_native_bonus_context()
                path = Path(directory) / entry['jlv']
                self.assertEqual(path.read_bytes(), current)
                damaged = bytearray(context)
                damaged[6] ^= 255
                path.write_bytes(current[:offset] + damaged + current[offset + 40:])
                C.regenerate_native_bonus_context()
                self.assertEqual(path.read_bytes(), current)
            self.assertEqual(unrelated.read_bytes(), b'unchanged animation owner')
            self.assertEqual(sorted(path.name for path in Path(directory).iterdir()),
                             sorted((entry['jlv'], 'untouched.anm')))

    def test_metadata_only_rejects_nonterminal_or_wrong_environment(self):
        entry = self.levels[0]
        with tempfile.TemporaryDirectory() as directory:
            payload = self.convert(entry, directory)
            path = Path(directory) / entry['jlv']
            with mock.patch.object(C, 'OUT', directory), \
                    mock.patch.object(C, 'discover_levels', return_value=[entry]):
                offset = metadata_offset(payload)
                old_environment = (payload[:offset - 40] + b'NENV' +
                                   entry['lv'].environment_raw + bytes(3) + payload[offset:])
                wrong_totals = bytearray(payload)
                wrong_totals[offset - 1] ^= 1
                wrong_format = bytearray(payload)
                wrong_format[-1] ^= 1
                stale_format = payload[:offset + 40] + b'TFL1' + payload[offset + 44:]
                wrong_loaded = bytearray(payload)
                wrong_loaded[offset + 45] ^= 1
                wrong_reserved = bytearray(payload)
                wrong_reserved[offset + 46] = 1
                for invalid in (payload + b'x', payload[:-1], payload[:-40],
                                payload[:offset], payload[:offset] + payload[offset + 40:],
                                old_environment, bytes(wrong_totals), bytes(wrong_format),
                                stale_format,
                                bytes(wrong_loaded), bytes(wrong_reserved),
                                payload[:offset - 40] + b'NEN2' + bytes(36)):
                    path.write_bytes(invalid)
                    with self.assertRaisesRegex(ValueError, 'NEN2/BHT1/TFO1'):
                        C.regenerate_native_bonus_context()
                    self.assertEqual(path.read_bytes(), invalid)

    def test_all_79_paired_terrain_palette_water_clone_modal_owners_remain_bounded(self):
        payloads = C.encode_indexed_banks(self.levels)
        remaining = C.indexed_bank_residency(self.levels, payloads)
        self.assertEqual(len(remaining), 79)
        self.assertTrue(all(value >= 0 for value in remaining.values()))
        self.assertEqual(min(remaining.values()), 123920)
        self.assertEqual({remaining[entry['src']] for entry in self.levels
                          if entry['tiles'] == 'tiles007.bin'}, {192272})
        first = self.levels[0]['tiles']
        obsolete = dict(payloads)
        obsolete[first] = b'TBK2' + payloads[first][4:]
        with self.assertRaisesRegex(ValueError, 'current PTB1/SBK2'):
            C.indexed_bank_residency(self.levels, obsolete)
        modal_names = ('gameoptions', 'setup', 'controls', 'joystick', 'save', 'load')
        # Exercise the real MENU producer into a private owner, never the staged
        # Root tree. Only unrelated fullscreen3it emission is excluded here.
        import jz_menus as M
        reader = J.Reader((self.original / 'MENU.000').read_bytes())
        palette = J.load_palette(reader)
        background = J.rle_decode(reader, M.W * M.H)
        highlight = J.rle_decode(reader, M.W * M.H)
        font = J.load_font(str(self.original / 'FONTMN2.0FN'))
        with tempfile.TemporaryDirectory() as directory:
            with mock.patch.object(M, 'OUT', directory), mock.patch.object(M, 'emit'):
                M.dialog_screens(background, highlight, palette, font,
                                 M.packed_transparent_rgb(palette))
            self.assertEqual({path.name for path in Path(directory).iterdir()},
                             {name + '-overlay.bin' for name in modal_names})
            modal_raw = max((Path(directory) / (name + '-overlay.bin')).stat().st_size
                            for name in modal_names)
        modal_read = ((modal_raw + 2047) // 2048) * 2048
        self.assertLessEqual(modal_read, C.NATIVE_MODAL_BYTES)
        # Exact ARM32 existing-tail ownership: PTB1 has no terrain directories
        # or FIFO. No HIX, NIB sidecars or receipts are required.
        # Dirty records and the unconditional Boss draw snapshot use the shared
        # runtime-capacity constants, not a duplicated fixed guardian estimate.
        # HIGH4 retains physical bytes0..BB08 inclusive, padded to a word.
        history_bytes = (0xBB09 * 2 + 3) & ~3
        clone_bytes = 128 * 68
        palette_bytes = 2336
        self.assertEqual(C.NATIVE_DIRTY_OWNER_BYTES,
                         ((2 * C.NATIVE_DIRTY_CAPACITY * 4 + 12 + 15) & ~15))
        for entry in self.levels:
            tile = payloads[entry['tiles']]
            magic, slots, opaque, count, start, reserved = struct.unpack_from('>4s3HIH', tile)
            self.assertEqual((magic, slots, start, reserved), (b'PTB1', 256, 528, 0))
            tile_size = start + 1024 * count + 128 * (count - opaque)
            self.assertEqual(len(tile), tile_size)
            self.assertEqual(tile_size % 16, 0)
            sprite = len(payloads[entry['sprite_dir'][5:] + '/sprites.bin'])
            self.assertLessEqual(sprite, C.EVENT_BANK_CAPACITY)
            used = tile_size + palette_bytes + history_bytes + clone_bytes
            # Both global bounded owners are 16-aligned after the atlas prefix.
            used = (used + 15) & ~15
            used += C.NATIVE_DIRTY_OWNER_BYTES + C.NATIVE_BOSS_DRAW_BYTES
            free = C.TILE_BANK_CAPACITY - used - C.NATIVE_MODAL_BYTES
            self.assertGreaterEqual(free, 0, entry['src'])
            self.assertEqual(remaining[entry['src']], free)

    def test_postload_mutations_and_difficulty_dependent_schema_rejection(self):
        properties = bytearray(127 * 32)
        record = memoryview(properties)[9 * 32:10 * 32]
        record[2], record[4], record[7], record[9], record[10] = 1, 21, 77, 250, 8
        record[16], record[18], record[20] = 9, 9, 9
        level = SimpleNamespace(tile_flags_raw=bytes(256), event_properties_raw=properties)
        for difficulty, strength in enumerate((250, 14, 24, 34)):
            processed = C._native_world_event_record(level, 9, difficulty)
            self.assertEqual(processed, source_world_record(properties, 9, difficulty))
            self.assertEqual((processed[2], processed[5], processed[6], processed[7],
                              processed[8], processed[9], processed[16], processed[18],
                              processed[20]), (128, 128, 128, 0, 255, strength, 0, 0, 9))
        tiles = [None] * 77
        tile = bytearray(1024)
        tile[60], tile[63] = 1, 18
        tiles[76] = tile
        with self.assertRaisesRegex(ValueError, 'schema refinement'):
            C.encode_native_bonus_context(level, tiles)
        record[4], record[9], record[10] = 0, 127, 0
        self.assertEqual(C._native_world_event_record(level, 9, 3)[9], 128)
        record[9] = 128
        self.assertEqual(C._native_world_event_record(level, 9, 3)[9], 128)
        for movement, modifier in ((37, 0), (38, 0), (0, 32)):
            record[4], record[10] = movement, modifier
            self.assertEqual(C._native_world_event_record(level, 9, 0)[8], 0)
        self.assertEqual(C._native_world_event_record(level, 0, 3), bytes(properties[:32]))


if __name__ == '__main__':
    unittest.main()
