#!/usr/bin/env python3
"""SCN3/CTL4 runtime closure and lossless control-only source migration."""
from functools import cache
import json
import os
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(__file__)))

from jz_convert import runtime_scene_prefixes
from jz_scene import (encode_scene_controls, regenerate_scene_controls, scripts,
                      validate_scene_assets, validate_scene_transition)
from jz_palette import encode_coded6_layer
from jz_scene_stream import decode_stream

PREFIX = 'Scenes/prologue'
MUSIC = 'Audio/example.MUS'


def _script_pages(*commands):
    # Minimal 0SC page envelopes; resource decoding is intentionally unnecessary.
    data = bytearray(23)
    starts = []
    for command in commands:
        starts.append(len(data))
        data.extend(b'P\0\0\0\0' + command + b'E')
    struct.pack_into('<I', data, 19, len(data))
    return scripts(bytes(data), starts)


class SceneScriptControlTests(unittest.TestCase):
    def test_transition_inherits_until_explicit_selector_change(self):
        pages = _script_pages(b'', b'\x3f\x02', b'', b'\x51\x01', b'\x3f\x00', b'')
        self.assertEqual([page['transition'] for page in pages], [0, 2, 2, 2, 0, 0])

    def test_transition_initializes_once_for_each_new_scene(self):
        self.assertEqual(_script_pages(b'\x3f\x02', b'')[-1]['transition'], 2)
        self.assertEqual(_script_pages(b'')[0]['transition'], 0)

    def test_page_navigation_defaults_and_explicit_timing_override(self):
        pages = _script_pages(b'', b'\x5d\0\0', b'\x5d\x03\x01', b'')
        self.assertEqual([page['time'] for page in pages], [256, 0, 259, 256])

    def test_nonblack_clear_color_is_encoded_without_narrowing_selector_two(self):
        page = _script_pages(b'\x3f\x02')[0]
        page['clear_palette0_rgb555'] = 0x1234
        encoded = encode_scene_controls([page])
        self.assertEqual(encoded[:4], b'CTL4')
        self.assertEqual(len(encoded), 56)
        self.assertEqual(struct.unpack_from('>I', encoded, 52)[0], 0x1234)
        for transition in (1, 3, 255):
            with self.subTest(transition=transition):
                with self.assertRaisesRegex(ValueError, 'unsupported native scene transition'):
                    validate_scene_transition(transition)


def _program():
    # Two handwritten native records: a static page and a two-frame animation.
    return (struct.pack('>4sI', b'SCN3', 2) +
            struct.pack('>6I', 1, 0, 70, 0, 1, 56) +
            struct.pack('>6I', 2, 2560, 140, 1, 2, 60) +
            struct.pack('>3I', 0, 0, 1) + b'CTL4' +
            struct.pack('>32s5I', MUSIC.encode('ascii'), 0, 255, 2, 0, 0x1234) +
            struct.pack('>32s5I', b'', 0, 255, 0, 1, 0))


def _source_fixture():
    """Two real 0SC resource/page envelopes, with distinct page/animation palettes."""
    music = b'EXAMPLE.PSM'
    first = (b'P\0\0\0\0\x3f\x02\xb1\x80\0\x2a' +
             bytes((len(music),)) + music + b'E')
    second = b'P\0\0\0\0\xa6' + struct.pack('<BHHBH', 3, 0, 0, 10, 1) + b'\xa7\x03E'
    raw = bytes((31, 17, 1)) + bytes(765)
    encoded = bytearray()
    for start in range(0, len(raw), 127):
        group = raw[start:start + 127]
        encoded.append(len(group))
        encoded.extend(group)
    palette = struct.pack('<H', len(encoded)) + encoded
    animation = (b'AN' + struct.pack('<HH', 0, 2) + b'PL\0\0' + bytes(768) +
                 b'\0\0\0\0' * 2 + b'_E\0\0')
    first_offset = 33
    second_offset = first_offset + len(first)
    table = second_offset + len(second)
    palette_offset = table + 10
    animation_offset = palette_offset + len(palette)
    return (bytes(19) + struct.pack('<IHII', table, 2, first_offset, second_offset) +
            first + second + struct.pack('<HII', 1, palette_offset, animation_offset) +
            palette + animation)


@cache
def _animation():
    # One sector-aligned window: full black frame followed by an empty delta.
    pdat = encode_coded6_layer(bytes(64000), 320, 200)[88:]
    first = (struct.pack('>4I', 1, 1, (320 << 16) | 200, len(pdat)) +
             bytes(4) + pdat)
    window = first + bytes(4)
    total = 2048 + ((len(window) + 2047) & ~2047)
    header = (struct.pack('>4s4I', b'ANM5', 2, total, 1, 2048) + bytes(768) +
              struct.pack('>5I', 0, 2048, len(window), 0, len(first)))
    return header.ljust(2048, b'\0') + window.ljust(total - 2048, b'\0')


class SceneAssetClosureTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        for name, data in ((PREFIX + '.bin', _program()),
                           (PREFIX + '0.cel', b'fixture static CEL'),
                           (PREFIX + '1.anm', _animation()),
                           (MUSIC, b'fixture music owner'),
                           (PREFIX + '.json', b'[]')):
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)

    def test_healthy_program_closes_static_animation_and_music(self):
        self.assertEqual(validate_scene_assets(self.root, (PREFIX,)),
                         tuple(sorted((PREFIX + '.bin', PREFIX + '0.cel',
                                       PREFIX + '1.anm', MUSIC))))
        self.assertEqual(decode_stream((self.root / (PREFIX + '1.anm')).read_bytes()),
                         [bytes(128000), bytes(128000)])

    def test_level_outro_is_required_even_if_every_menu_and_episode_is_present(self):
        prefixes = runtime_scene_prefixes([{'end_scene': 'outro.0sc'}])
        (self.root / 'Jazz').mkdir()
        for prefix in prefixes:
            if prefix != 'Jazz/outro':
                for suffix in ('.bin', '0.cel', '1.anm'):
                    os.link(self.root / (PREFIX + suffix), self.root / (prefix + suffix))
        with self.assertRaisesRegex(FileNotFoundError, r'Jazz/outro\.bin'):
            validate_scene_assets(self.root, prefixes)

    def test_each_required_reference_must_exist_despite_metadata(self):
        for name in (PREFIX + '.bin', PREFIX + '0.cel', PREFIX + '1.anm', MUSIC):
            with self.subTest(missing=name):
                path = self.root / name
                data = path.read_bytes()
                path.unlink()
                try:
                    with self.assertRaisesRegex(FileNotFoundError, name.replace('.', r'\.')):
                        validate_scene_assets(self.root, (PREFIX,))
                finally:
                    path.write_bytes(data)

    def test_control_ranges_reject_unsupported_native_selectors(self):
        path = self.root / (PREFIX + '.bin')
        valid = path.read_bytes()
        for offset, value in ((104, 8), (108, 256), (112, 1), (112, 3),
                              (112, 255), (112, 256), (116, 2), (120, 32768)):
            with self.subTest(control_offset=offset, value=value):
                program = bytearray(valid)
                struct.pack_into('>I', program, offset, value)
                path.write_bytes(program)
                with self.assertRaisesRegex(ValueError, 'native page controls'):
                    validate_scene_assets(self.root, (PREFIX,))

    def test_all_missing_page_and_music_owners_are_reported(self):
        missing = (PREFIX + '0.cel', PREFIX + '1.anm', MUSIC)
        for name in missing:
            (self.root / name).unlink()
        with self.assertRaises(FileNotFoundError) as caught:
            validate_scene_assets(self.root, (PREFIX,))
        for name in missing:
            self.assertIn(name, str(caught.exception))

    def test_animated_owner_requires_matching_anm5_not_legacy_frame_cels(self):
        path = self.root / (PREFIX + '1.anm')
        valid = path.read_bytes()
        for data in (b'legacy CEL payload', b'ANM1' + valid[4:],
                     valid[:4] + struct.pack('>I', 3) + valid[8:],
                     valid[:-1]):
            with self.subTest(header=data[:12]):
                path.write_bytes(data)
                with self.assertRaisesRegex(ValueError, 'ANM5'):
                    validate_scene_assets(self.root, (PREFIX,))


    def test_animated_owner_retains_and_validates_raw_rgb6_components(self):
        path = self.root / (PREFIX + '1.anm')
        valid = bytearray(path.read_bytes())
        valid[20:23] = bytes((32, 33, 63))
        path.write_bytes(valid)
        validate_scene_assets(self.root, (PREFIX,))
        valid[21] = 64
        path.write_bytes(valid)
        with self.assertRaisesRegex(ValueError, 'RGB6'):
            validate_scene_assets(self.root, (PREFIX,))

    def test_program_records_and_controls_are_parsed_not_guessed(self):
        path = self.root / (PREFIX + '.bin')
        valid = path.read_bytes()
        wrong_offset = bytearray(valid)
        struct.pack_into('>I', wrong_offset, 52, 56)
        wrong_index = bytearray(valid)
        struct.pack_into('>I', wrong_index, 64, 2)
        wrong_music = bytearray(valid)
        wrong_music[72:104] = b'x' * 32
        for data in (b'SCN2' + valid[4:], valid[:60], valid[:-1],
                     wrong_offset, wrong_index, wrong_music):
            with self.subTest(program=bytes(data[:12])):
                path.write_bytes(data)
                with self.assertRaises(ValueError):
                    validate_scene_assets(self.root, (PREFIX,))

    def test_legacy_ctl3_is_rejected_without_runtime_compatibility(self):
        program = _program()
        legacy = program[:68] + b'CTL3' + program[72:120] + program[124:172]
        (self.root / (PREFIX + '.bin')).write_bytes(legacy)
        with self.assertRaisesRegex(ValueError, 'CTL4'):
            validate_scene_assets(self.root, (PREFIX,))

    def test_control_only_migration_preserves_assets_and_exact_timelines(self):
        original = self.root / 'original'
        original.mkdir()
        (original / 'fixture.0SC').write_bytes(_source_fixture())
        retained = bytearray(_program())
        struct.pack_into('>2I', retained, 60, 1, 0)
        legacy = retained[:68] + b'CTL3' + retained[72:120] + retained[124:172]
        program_path = self.root / (PREFIX + '.bin')
        program_path.write_bytes(legacy)
        metadata_path = self.root / (PREFIX + '.json')
        metadata_path.write_text(json.dumps([
            {'frames': 1, 'unique_frames': 1, 'retained_marker': 'static'},
            {'frames': 2, 'unique_frames': 2, 'rgb555_crcs': [11, 22]}]))
        assets = {name: (self.root / name).read_bytes()
                  for name in (PREFIX + '0.cel', PREFIX + '1.anm')}
        made = regenerate_scene_controls(original, self.root, 'fixture.0SC', PREFIX)
        self.assertEqual(set(made), {PREFIX + '.bin', PREFIX + '.json'})
        migrated = program_path.read_bytes()
        self.assertEqual(migrated[56:68], legacy[56:68])
        self.assertEqual(migrated[68:72], b'CTL4')
        self.assertEqual(struct.unpack_from('>I', migrated, 16)[0], 256)
        self.assertEqual(struct.unpack_from('>I', migrated, 40)[0], 256)
        self.assertEqual(struct.unpack_from('>32s5I', migrated, 72),
                         (b'Jazz/MUS/EXAMPLE.MUS'.ljust(32, b'\0'), 0, 128, 2, 0, 0x3d00))
        self.assertEqual(struct.unpack_from('>32s5I', migrated, 124),
                         (bytes(32), 3, 255, 2, 0, 0x3d00))
        # Nonblack raw page palette0 survives both B1 and a black animation palette.
        metadata = json.loads(metadata_path.read_text())
        self.assertEqual(metadata[0]['clear_palette0_rgb555'], 0x3d00)
        self.assertEqual(metadata[0]['retained_marker'], 'static')
        self.assertEqual(metadata[1]['rgb555_crcs'], [11, 22])
        self.assertEqual(metadata[1]['frames'], 2)
        for name, data in assets.items():
            self.assertEqual((self.root / name).read_bytes(), data)

    def test_unsafe_music_reference_is_rejected(self):
        program = bytearray(_program())
        program[72:104] = struct.pack('>32s', b'../outside.MUS')
        (self.root / (PREFIX + '.bin')).write_bytes(program)
        with self.assertRaisesRegex(ValueError, 'Invalid scene runtime path'):
            validate_scene_assets(self.root, (PREFIX,))


if __name__ == '__main__':
    unittest.main()
