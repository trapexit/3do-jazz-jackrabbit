#!/usr/bin/env python3
"""Shipped native producer/child definitions survive event metadata conversion."""

import contextlib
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
import jz_convert as C


def source_event_blocks(path):
    """Read original path/property/animation RLE blocks, not converted objects."""
    reader = J.Reader(path.read_bytes(), 39)
    J.rle_decode(reader, J.LW * J.LH * 2)
    J.rle_decode(reader, 256)
    J.rle_decode(reader, J.MASKBYTES)
    paths = J.rle_decode(reader, J.PATHS * J.PATHLEN)
    properties = J.rle_decode(reader, J.EVENTS * J.ELENGTH)
    J.rle_decode(reader, J.EVENTS * 16)
    animations = J.rle_decode(reader, J.ANIMS * J.ALENGTH)
    return paths, properties, animations


def source_music_slot(path):
    """Locate the Pascal slot using original compressed sizes, not parsed fields."""
    raw = path.read_bytes()
    cursor = 39
    for _ in range(8):
        cursor += 2 + struct.unpack_from('<H', raw, cursor)[0]
    cursor += 153 + 64 + 32 * 9
    return cursor, raw[cursor:cursor + 13]


def source_player_anims(path):
    """Decode the actual compressed extent independently of jj1fmt's RLE API."""
    raw = path.read_bytes()
    cursor = 39
    for _ in range(8):
        cursor += 2 + struct.unpack_from('<H', raw, cursor)[0]
    # Block names, sound rates,32 fixed9-byte names, then player block at L+93.
    cursor += 153 + 64 + 32 * 9 + 93
    compressed = struct.unpack_from('<H', raw, cursor)[0]
    cursor += 2
    end = cursor + compressed
    decoded = bytearray()
    while cursor < end:
        code = raw[cursor]
        cursor += 1
        count = code & 127
        if code & 128:
            decoded.extend(bytes((raw[cursor],)) * count)
            cursor += 1
        elif count:
            decoded.extend(raw[cursor:cursor + count])
            cursor += count
        else:
            decoded.append(raw[cursor])
            cursor += 1
            break
    if cursor != end or len(decoded) != 352:
        raise AssertionError('original player backup is not exactly352 decoded bytes')
    return struct.unpack('<176H', decoded), end, compressed


def source_paths(raw):
    """Keep both original signed bytes, including all eight X bits."""
    paths = []
    for base in range(0, len(raw), J.PATHLEN):
        steps = max(1, struct.unpack_from('<H', raw, base)[0])
        paths.append(tuple(struct.iter_unpack('>bb', raw[base + 2:base + 2 + 2 * steps])))
    return paths


def source_jlv_extent(slots, paths, animations):
    """Sum every wire section from independent original slots/paths/animations."""
    frames = [animations[animation * 64 + 6] for animation in slots]
    jan1 = 6 + 2 * len(slots) + 2 + sum(1 + 4 * (n if n <= 24 else 0) for n in frames)
    return sum((
        14 + J.LW * J.LH * 2 + 4 + J.MASKBYTES,
        jan1,
        6 + J.EVENTS * 16,  # EVN1
        6 + J.EVENTS * 8,  # EVM3
        6 + sum(2 + 2 * len(path) for path in paths),  # PTHS
        8, 8,  # NXTL, WATR
        6 + J.BULLETS * 20,
        5 + J.JJ1LANIMS + 1 + J.JJ1MANIMS,
        6 + J.EVENTS * 8,  # EVD2
        12 + 256 * 2 * 2,  # LCLR
        40, 40, 40,  # NEN2, BHT1, mandatory TFO1
    ))


def event_sections(payload):
    """Walk the actual JLV layout, never search binary data for magic bytes."""
    offset = 14 + struct.unpack_from('>I', payload, 10)[0]
    offset += 4 + struct.unpack_from('>I', payload, offset)[0]
    assert payload[offset:offset + 4] == b'JAN1'
    offset += 6 + (2 * struct.unpack_from('>H', payload, offset + 4)[0])
    count = struct.unpack_from('>H', payload, offset)[0]
    offset += 2
    for _ in range(count):
        offset += 1 + (4 * payload[offset])
    assert payload[offset:offset + 4] == b'EVN1'
    count = struct.unpack_from('>H', payload, offset + 4)[0]
    events = payload[offset + 6:offset + 6 + (count * 16)]
    offset += 6 + (count * 16)
    assert payload[offset:offset + 4] == b'EVM3'
    assert struct.unpack_from('>H', payload, offset + 4)[0] == count
    multis = payload[offset + 6:offset + 6 + (count * 8)]
    offset += 6 + (count * 8)
    assert payload[offset:offset + 4] == b'PTHS'
    path_count = struct.unpack_from('>H', payload, offset + 4)[0]
    paths = []
    offset += 6
    for _ in range(path_count):
        steps = struct.unpack_from('>H', payload, offset)[0]
        offset += 2
        paths.append(tuple(struct.iter_unpack('>bb', payload[offset:offset + 2 * steps])))
        offset += 2 * steps
    assert payload[offset:offset + 4] == b'NXTL'
    offset += 8
    assert payload[offset:offset + 4] == b'WATR'
    offset += 8
    assert payload[offset:offset + 4] == b'BULT'
    offset += 6 + (20 * struct.unpack_from('>H', payload, offset + 4)[0])
    assert payload[offset:offset + 4] == b'LANM'
    offset += 5 + payload[offset + 4]
    offset += 1 + payload[offset]
    assert payload[offset:offset + 4] == b'EVD2'
    assert struct.unpack_from('>H', payload, offset + 4)[0] == count
    details = payload[offset + 6:offset + 6 + (count * 8)]
    return events, multis, details, paths


class NativeLevelMusicMetadataTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.levels = C.discover_levels()

    def test_only_approved_original_orphan_uses_canonical_world_entry_music(self):
        self.assertEqual(len(self.levels), 79)
        by_source = {entry['src']: entry for entry in self.levels}
        orphan = by_source['LEVEL3.020']
        anchor = by_source['LEVEL0.020']
        offset, slot = source_music_slot(Path(C.ORIG) / orphan['src'])
        self.assertEqual(offset, 12912)
        self.assertEqual(slot, b'\x08lev0.psm' + b'm' * 4)
        self.assertEqual(orphan['lv'].music_file, 'lev0.psm')
        originals = {path.name.upper() for path in Path(C.ORIG).iterdir()}
        self.assertNotIn('LEV0.PSM', originals)
        _, anchor_slot = source_music_slot(Path(C.ORIG) / anchor['src'])
        anchor_music = anchor_slot[1:1 + anchor_slot[0]].decode('latin-1')
        self.assertEqual(anchor_music.upper(), 'BOSS.PSM')
        self.assertIn(anchor_music.upper(), originals)
        self.assertEqual(orphan['music'], anchor['music'])
        self.assertEqual(orphan['music'], 'Jazz/MUS/BOSS.MUS')
        self.assertEqual(orphan['music_repair'], {
            'policy': 'canonical_world_entry',
            'original_music_file': 'lev0.psm',
            'original_music': 'Jazz/MUS/LEV0.MUS',
            'canonical_level': 'LEVEL0.020',
            'corrected_music': 'Jazz/MUS/BOSS.MUS',
        })
        changed = []
        for entry in self.levels:
            with self.subTest(level=entry['src']):
                _, raw_slot = source_music_slot(Path(C.ORIG) / entry['src'])
                raw_name = raw_slot[1:1 + raw_slot[0]].decode('latin-1')
                self.assertEqual(entry['lv'].music_file, raw_name)
                raw_music = 'Jazz/MUS/' + Path(raw_name).stem.upper() + '.MUS'
                if entry['music'] != raw_music:
                    changed.append(entry['src'])
                if entry is not orphan:
                    self.assertEqual(entry['music'], raw_music)
                    self.assertNotIn('music_repair', entry)
        self.assertEqual(changed, ['LEVEL3.020'])

    def test_music_repair_is_bounded_to_absent_unrouted_approved_dependency(self):
        def original_bindings():
            levels = [dict(entry) for entry in self.levels]
            for entry in levels:
                entry.pop('music_repair', None)
                entry['music'] = 'Jazz/MUS/' + Path(entry['lv'].music_file).stem.upper() + '.MUS'
            return levels, next(e for e in levels if e['src'] == 'LEVEL3.020')

        levels, orphan = original_bindings()
        with mock.patch.object(orphan['lv'], 'music_file', 'missing-other.psm'):
            orphan['music'] = 'Jazz/MUS/MISSING-OTHER.MUS'
            C.resolve_music_metadata(levels)
        self.assertEqual(orphan['music'], 'Jazz/MUS/MISSING-OTHER.MUS')
        self.assertNotIn('music_repair', orphan)

        levels, orphan = original_bindings()
        orphan['src'] = 'LEVEL4.020'
        C.resolve_music_metadata(levels)
        self.assertEqual(orphan['music'], 'Jazz/MUS/LEV0.MUS')
        self.assertNotIn('music_repair', orphan)

        levels, orphan = original_bindings()
        levels[C.episode_starts(levels)[0]]['next_index'] = orphan['index']
        C.resolve_music_metadata(levels)
        self.assertEqual(orphan['music'], 'Jazz/MUS/LEV0.MUS')
        self.assertNotIn('music_repair', orphan)

        levels, orphan = original_bindings()
        names = list(Path(C.ORIG).iterdir())
        with mock.patch.object(C.os, 'listdir',
                               return_value=[path.name for path in names] + ['LEV0.PSM']):
            C.resolve_music_metadata(levels)
        self.assertEqual(orphan['music'], 'Jazz/MUS/LEV0.MUS')
        self.assertNotIn('music_repair', orphan)

        levels, orphan = original_bindings()
        anchor = next(e for e in levels if e['src'] == 'LEVEL0.020')
        anchor['music'] = 'Jazz/MUS/DIAMOND.MUS'
        C.resolve_music_metadata(levels)
        self.assertEqual(orphan['music'], anchor['music'])
        self.assertEqual(orphan['music_repair']['corrected_music'], anchor['music'])

    def test_header_and_json_publish_same_79_music_bindings_and_repair_provenance(self):
        levels = [dict(entry) for entry in self.levels]
        C.event_sprite_groups(levels)
        starts = C.episode_starts(levels)
        with tempfile.TemporaryDirectory() as directory:
            with mock.patch.object(C, 'OUT', directory), \
                    mock.patch.object(C, 'SRC_DIR', directory), \
                    contextlib.redirect_stdout(io.StringIO()):
                C.write_level_manifest(levels, starts)
                C.write_leveltable(levels, starts)
            root = Path(directory)
            doc = json.loads((root / 'levels.json').read_text())
            header = (root / 'levels_gen.h').read_text()
        rows = header.split('static const LevelEntry kLevelTable[LEVEL_COUNT] =', 1)[1]
        rows = rows.split('    // ')[1:]
        self.assertEqual(len(rows), 79)
        self.assertEqual(len(doc['levels']), 79)
        for entry, row, metadata in zip(levels, rows, doc['levels']):
            with self.subTest(level=entry['src']):
                self.assertTrue(row.startswith('%d: %s\n' % (entry['index'], entry['src'])))
                self.assertEqual(row.splitlines()[2].split('"')[1], entry['music'])
                self.assertEqual(metadata['music'], entry['music'])
                self.assertEqual(metadata.get('music_repair'), entry.get('music_repair'))
        self.assertEqual(doc['levels'][47]['music_repair']['original_music'],
                         'Jazz/MUS/LEV0.MUS')
        self.assertEqual(doc['levels'][47]['music'], 'Jazz/MUS/BOSS.MUS')




class NativeEventAssetTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.levels = C.discover_levels()

    def convert(self, entry, directory):
        with mock.patch.object(C, 'OUT', directory):
            C.convert_level(entry)
        return (Path(directory) / entry['jlv']).read_bytes()

    def test_all_79_maps_retain_every_template_and_native_fields(self):
        self.assertEqual(len(self.levels), 79)
        with tempfile.TemporaryDirectory() as directory:
            for entry in self.levels:
                raw_paths, properties, animations = source_event_blocks(Path(C.ORIG) / entry['src'])
                slots, player_end, _ = source_player_anims(Path(C.ORIG) / entry['src'])
                self.assertEqual(entry['lv'].player_anims, list(slots))
                self.assertEqual(len(slots), 4 * 44)
                raw = (Path(C.ORIG) / entry['src']).read_bytes()
                self.assertEqual(entry['lv'].misc_anims, list(raw[player_end:player_end + 4]))
                self.assertEqual(entry['lv'].bullets_raw,
                                 J.rle_decode(J.Reader(raw, player_end + 4), 32 * 20))
                payload = self.convert(entry, directory)
                offset = 14 + J.LW * J.LH * 2 + 4 + J.MASKBYTES
                self.assertEqual(payload[offset:offset + 6], b'JAN1' + struct.pack('>H', 176))
                offset += 6
                self.assertEqual(struct.unpack_from('>176H', payload, offset), slots)
                offset += 352
                self.assertEqual(struct.unpack_from('>H', payload, offset)[0], 176)
                offset += 2
                for variant in range(4):
                    for slot in range(44):
                        animation = slots[variant * 44 + slot]
                        rec = animations[animation * 64:(animation + 1) * 64]
                        count = rec[6] if rec[6] <= 24 else 0
                        expected = bytes((count,)) + b''.join(
                            struct.pack('>Hbb', rec[7 + frame],
                                        struct.unpack_from('b', rec, 26 + frame)[0],
                                        struct.unpack_from('b', rec, 45 + frame)[0])
                            for frame in range(count))
                        self.assertEqual(payload[offset:offset + len(expected)], expected)
                        offset += len(expected)
                self.assertEqual(payload[offset:offset + 4], b'EVN1')
                events, multis, details, paths = event_sections(payload)
                self.assertEqual(len(events), 127 * 16)
                self.assertEqual(len(multis), 127 * 8)
                self.assertEqual(len(details), 127 * 8)
                self.assertEqual(paths, source_paths(raw_paths))
                self.assertLessEqual(len(payload), C.LEVEL_DATA_CAPACITY)
                self.assertEqual(len(payload), source_jlv_extent(slots, paths, animations))
                flags = entry['lv'].tile_flags_raw
                expected_flags = bytes(sum((flags[byte * 8 + bit] == 0) << bit
                                           for bit in range(8)) for byte in range(32))
                blocks = J.load_blocks(Path(C.ORIG) / ('BLOCKS.' + entry['tiles_ext']))
                self.assertEqual(payload[-40:-36], b'TFO1')
                self.assertEqual(struct.unpack_from('>HH', payload, len(payload) - 36),
                                 (len(blocks['tiles']), 0))
                self.assertEqual(payload[-32:], expected_flags)
                for type_id, event in enumerate(entry['lv'].events):
                    with self.subTest(level=entry['src'], event_id=type_id):
                        record = events[type_id * 16:(type_id + 1) * 16]
                        self.assertEqual(struct.unpack_from('>HH', record),
                                         (event.anim_left, event.anim_right))
                        self.assertEqual(record[4:12], bytes((
                            event.difficulty, event.movement, event.magnitude,
                            event.strength, event.modifier, event.points,
                            event.bullet, event.bullet_period)))
                        self.assertEqual(record[13:], bytes((event.allowance, 0, 0)))
                        self.assertEqual(multis[type_id * 8:type_id * 8 + 8],
                                         bytes((event.multi_a, event.multi_b,
                                                event.piece_size, event.pieces,
                                                event.angle, event.speed - 1,
                                                event.reflection,
                                                properties[type_id * 32 + 27])))
                        self.assertEqual(details[type_id * 8:type_id * 8 + 8],
                                         struct.pack('>4BHBx', event.anim_lfinish,
                                                     event.anim_rfinish,
                                                     event.anim_lshoot,
                                                     event.anim_rshoot,
                                                     event.anim_speed, event.sound))

    def test_all_79_lossless_player_jlv_source_bounds(self):
        extents = []
        for entry in self.levels:
            path = Path(C.ORIG) / entry['src']
            slots, _, _ = source_player_anims(path)
            paths, _, animations = source_event_blocks(path)
            extents.append(source_jlv_extent(slots, source_paths(paths), animations))
        self.assertEqual(len(extents), 79)
        self.assertEqual(sum(extents), 3663689)
        self.assertEqual((min(extents), max(extents)), (42705, 51039))
        self.assertEqual(self.levels[extents.index(max(extents))]['src'], 'LEVEL7.030')
        self.assertEqual(((max(extents) + 2047) // 2048) * 2048, 51200)
        self.assertEqual((max(extents) + 15) & ~15, C.LEVEL_DATA_CAPACITY)

    def test_rle_actual_extent_is_not_compressed_size_or_fixed_padding(self):
        reader = J.Reader(struct.pack('<H', 6) + bytes((255, 1, 255, 2, 226, 3)) + b'misc')
        self.assertEqual(J.rle_decode(reader), bytes((1,)) * 127 + bytes((2,)) * 127 +
                         bytes((3,)) * 98)
        self.assertEqual(reader.tell(), 8)
        self.assertEqual(reader.block(4), b'misc')
        reader = J.Reader(b'\x02\x00\x00\x07tail')
        self.assertEqual(J.rle_decode(reader), b'\x07')
        self.assertEqual(reader.tell(), 4)

    def test_native_metadata_refresh_rebuilds_only_current_metadata_members(self):
        retained = {entry['tiles'] for entry in self.levels}
        retained.update(entry['sprite_dir'][5:] + '/sprites.bin' for entry in self.levels)
        # Seed genuine current art, independently of any previously emitted stage.
        retained_payloads = C.encode_indexed_banks(self.levels)
        self.assertEqual(set(retained_payloads), retained)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for name, payload in retained_payloads.items():
                target = root / name
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(payload)
            sentinels = {name: b'retained unrelated owner' for name in
                         ('untouched.cel', 'untouched.pal', 'untouched.MUS',
                          'untouched.PCM', 'hud.bin')}
            sentinels.update({name + '-overlay.bin': b'retained overlay owner'
                              for name in ('gameoptions', 'setup', 'controls',
                                           'joystick', 'save', 'load')})
            for name, value in sentinels.items():
                (root / name).write_bytes(value)
            (root / 'manifest.json').write_text(json.dumps({'untouched.cel': 'retained'}))
            with mock.patch.object(C, 'OUT', directory), \
                    mock.patch.object(C, 'run_3it', side_effect=AssertionError('art emission')), \
                    mock.patch.object(C, 'write_leveltable', side_effect=AssertionError('C emission')), \
                    contextlib.redirect_stdout(io.StringIO()):
                made = C.regenerate_native_metadata()
            expected = {entry['jlv'] for entry in self.levels}
            expected.update(entry['event_anims'][5:] for entry in self.levels)
            expected.add('guardians.bin')
            self.assertEqual(len(expected), 159)
            self.assertEqual(set(made), expected)
            self.assertEqual({str(path.relative_to(root)) for path in root.rglob('*')
                              if path.is_file()},
                             retained | set(sentinels) | expected |
                             {'manifest.json', 'levels.json'})
            for name in retained:
                self.assertEqual((root / name).read_bytes(), retained_payloads[name])
            for name, value in sentinels.items():
                self.assertEqual((root / name).read_bytes(), value)
            manifest = json.loads((root / 'manifest.json').read_text())
            self.assertEqual(manifest['untouched.cel'], 'retained')
            self.assertTrue(expected <= set(manifest))
            self.assertEqual(len(json.loads((root / 'levels.json').read_text())['levels']), 79)
            for entry in self.levels:
                payload = (root / entry['jlv']).read_bytes()
                slots, _, _ = source_player_anims(Path(C.ORIG) / entry['src'])
                paths, _, animations = source_event_blocks(Path(C.ORIG) / entry['src'])
                self.assertEqual(len(payload),
                                 source_jlv_extent(slots, source_paths(paths), animations))
                self.assertEqual((root / entry['event_anims'][5:]).read_bytes()[:4], b'EAN2')

    def test_all_79_ean2_records_and_sprite_metadata_match_original(self):
        self.assertEqual(len(self.levels), 79)
        banks = {}
        out_of_limit = 0
        for entry in self.levels:
            world = entry['sprite_world']
            self.assertEqual(world, entry['lv'].world_num)
            with (Path(C.ORIG) / ('SPRITES.%03d' % world)).open('rb') as source:
                sprite_limit = struct.unpack('<H', source.read(2))[0]
            if world not in banks:
                banks[world] = J.load_sprite_bank_pair(
                    str(Path(C.ORIG) / ('SPRITES.%03d' % world)),
                    str(Path(C.ORIG) / 'MAINCHAR.000'))
            bank = banks[world]
            _, _, original = source_event_blocks(Path(C.ORIG) / entry['src'])
            payload = C.encode_event_anims(entry, {'bank': bank})
            with self.subTest(level=entry['src']):
                self.assertEqual(len(original), 128 * 64)
                self.assertEqual(payload[:8], b'EAN2' + struct.pack('>HH', sprite_limit, 128))
                self.assertEqual(len(payload), 9494)
                self.assertEqual(((len(payload) + 2047) // 2048) * 2048, 10240)
                self.assertEqual(payload[8:8200], original)
                for animation in range(128):
                    source = original[animation * 64:(animation + 1) * 64]
                    record = payload[8 + animation * 64:8 + (animation + 1) * 64]
                    with self.subTest(animation=animation):
                        self.assertEqual(record, source)
                        self.assertEqual(record[:7], source[:7])
                        # All19 slots, not just the count at byte6: byte27
                        # and undeclared OX/OY remain original raw bytes.
                        self.assertEqual(record[7:26], source[7:26])
                        for frame, sprite in enumerate(source[7:26]):
                            if sprite != 255 and sprite > sprite_limit:
                                out_of_limit += 1
                                self.assertEqual(record[7 + frame], sprite)
                        self.assertEqual(record[26:45], source[26:45])
                        self.assertEqual(record[45:64], source[45:64])
                self.assertEqual(payload[8200:8206], b'SINF' + struct.pack('>H', 256))
                self.assertEqual(payload[9230:9238], b'SHGT' + struct.pack('>HH', 256, 0))
                for slot in range(256):
                    sprite = bank['sprites'][slot] if slot < len(bank['sprites']) else None
                    self.assertEqual(struct.unpack_from('>HH', payload, 8206 + 4 * slot),
                                     (sprite['x'], sprite['y']) if sprite else (0, 0))
                    rec = sprite['rec'] if sprite else None
                    height = (rec['height'] - int(rec['masked'])
                              if rec and not rec.get('blank') else 0)
                    self.assertEqual(payload[9238 + slot], height & 255)
        self.assertEqual(out_of_limit, 22)

    def test_allowance_uses_only_former_padding_and_preserves_shot_speed(self):
        entry = next(e for e in self.levels if e['src'] == 'LEVEL0.037')
        event = entry['lv'].events[13]
        with tempfile.TemporaryDirectory() as directory:
            before = self.convert(entry, directory)
            with mock.patch.object(event, 'allowance', 7):
                after = self.convert(entry, directory)
        changes = [i for i, pair in enumerate(zip(before, after)) if pair[0] != pair[1]]
        self.assertEqual(len(before), len(after))
        self.assertEqual(len(changes), 1)
        records = event_sections(after)[0]
        self.assertEqual(records[13 * 16 + 13], 7)
        self.assertEqual(records[13 * 16 + 12], event_sections(before)[0][13 * 16 + 12])

    def test_actual_raw4_bindings_and_unplaced_child_owners(self):
        expected = {
            ('LEVEL0.022', 1): (1, (2,)),
            ('LEVEL0.023', 2): (1, (12, 12)),
            ('LEVEL0.037', 13): (2, (2, 2)),
            ('LEVEL1.037', 13): (7, (2, 2)),
            ('LEVEL0.038', 39): (11, (18,)),
            ('LEVEL1.038', 16): (5, (18,)),
            ('LEVEL1.038', 39): (1, (18,)),
        }
        observed = {}
        for entry in self.levels:
            lv = entry['lv']
            for type_id, event in enumerate(lv.events):
                count = lv.grid_event.count(type_id)
                if not type_id or not count or not event.bullet_period:
                    continue
                bullet = lv.bullets_raw[event.bullet * 20:(event.bullet + 1) * 20]
                children = tuple(bullet[d] for d in range(4) if bullet[12 + d] == 4)
                if children:
                    observed[(entry['src'], type_id)] = (count, children)
        self.assertEqual(observed, expected)
        final = next(e for e in self.levels if e['src'] == 'LEVEL0.023')
        self.assertNotIn(12, final['lv'].grid_event)
        with tempfile.TemporaryDirectory() as directory:
            with mock.patch.object(C, 'OUT', directory), contextlib.redirect_stdout(io.StringIO()):
                C.convert_guardians()
            payload = (Path(directory) / 'guardians.bin').read_bytes()
        self.assertEqual(payload[:4], b'GDN3')
        self.assertEqual(len(payload), 5 + (28 * payload[4]))
        records = [payload[p:p + 28] for p in range(5, len(payload), 28)]
        child = next(record for record in records
                     if struct.unpack_from('>H', record, 20)[0] == final['index']
                     and record[22] == 12)
        self.assertEqual(child[:8], bytes((47, 4, 10, 0, 0, 0, 0, 0)))
        self.assertEqual(struct.unpack_from('>6H', child, 8), (39, 41, 0, 0, 38, 40))
        self.assertEqual(child[23:], bytes((0, 0, 1, 0, 0)))


if __name__ == '__main__':
    unittest.main()
