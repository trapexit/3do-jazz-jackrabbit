#!/usr/bin/env python3
"""Real HUD publication/manifest coherence without Original assets or producers."""

import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import jz_fonts as F
import runtime_assets as R


def payload_pin(data):
    return {'bytes': len(data), 'sha256': hashlib.sha256(data).hexdigest()}


class HudPublicationTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.output = Path(self.temporary.name)
        self.previous_output = F.OUT
        self.addCleanup(setattr, F, 'OUT', self.previous_output)
        F.OUT = str(self.output)
        self.old = {'hud.bin': b'old opaque HUD publication bytes',
                    'hud.json': b'{"version": "old"}'}
        self.new = {'hud.bin': b'new opaque publication bytes\x00with different extent',
                    'hud.json': b'{"version": "new", "members": 120}'}
        for name, data in self.old.items():
            (self.output / name).write_bytes(data)

    def test_refreshes_hashed_hud_records_and_real_consumer_accepts(self):
        unrelated = b'unrelated asset must remain exact'
        (self.output / 'unrelated.bin').write_bytes(unrelated)
        manifest = {
            'hud.bin': {**payload_pin(self.old['hud.bin']),
                        'source': 'PANEL.000/FONTS.000/BLOCKS.000',
                        'required': True, 'other': {'preserve': [1, 2, 3]}},
            'hud.json': {**payload_pin(self.old['hud.json']),
                         'source': 'typed original HUD identities', 'required': False},
            'unrelated.bin': {**payload_pin(unrelated),
                              'source': 'independent owner', 'required': True,
                              'untouched': {'nested': 'metadata'}},
        }
        (self.output / 'manifest.json').write_text(json.dumps(manifest, indent=2))

        F._publish(self.new)

        actual = R.validate_manifest(self.output, 'manifest.json')
        for name, data in self.new.items():
            self.assertEqual((self.output / name).read_bytes(), data)
            self.assertEqual({key: actual[name][key] for key in ('bytes', 'sha256')},
                             payload_pin(data))
            self.assertEqual({key: value for key, value in actual[name].items()
                              if key not in ('bytes', 'sha256')},
                             {key: value for key, value in manifest[name].items()
                              if key not in ('bytes', 'sha256')})
        self.assertEqual(actual['unrelated.bin'], manifest['unrelated.bin'])
        self.assertEqual((self.output / 'unrelated.bin').read_bytes(), unrelated)
        self.assertEqual(set(actual), set(manifest))

    def test_standalone_output_does_not_invent_core_manifest(self):
        F._publish(self.new)

        self.assertFalse((self.output / 'manifest.json').exists())
        self.assertEqual({path.name for path in self.output.iterdir()}, set(self.new))
        for name, data in self.new.items():
            self.assertEqual((self.output / name).read_bytes(), data)

    def test_valid_string_rows_keep_existing_manifest_bytes(self):
        manifest = {'hud.bin': 'original HUD source description',
                    'hud.json': 'typed HUD metadata description'}
        before = json.dumps(manifest, indent=3).encode()
        (self.output / 'manifest.json').write_bytes(before)

        F._publish(self.new)

        self.assertEqual((self.output / 'manifest.json').read_bytes(), before)
        self.assertEqual(R.validate_manifest(self.output, 'manifest.json'), manifest)
        for name, data in self.new.items():
            self.assertEqual((self.output / name).read_bytes(), data)

    def test_invalid_manifest_or_owned_record_precedes_all_replacements(self):
        valid = {**payload_pin(self.old['hud.bin']), 'required': True}
        malformed = [
            b'{',
            b'[]',
            json.dumps({'hud.bin': valid, 'hud.json': 17}).encode(),
            json.dumps({'hud.bin': valid, 'hud.json': {'bytes': True}}).encode(),
            json.dumps({'hud.bin': valid, 'hud.json': {'bytes': -1}}).encode(),
            json.dumps({'hud.bin': valid, 'hud.json': {'sha256': 'not-a-hash'}}).encode(),
            json.dumps({'hud.bin': valid, 'hud.json': {'sha256': None}}).encode(),
        ]
        for before in malformed:
            with self.subTest(manifest=before):
                (self.output / 'manifest.json').write_bytes(before)
                with self.assertRaises(ValueError):
                    F._publish(self.new)
                self.assertEqual((self.output / 'manifest.json').read_bytes(), before)
                for name, data in self.old.items():
                    self.assertEqual((self.output / name).read_bytes(), data)
                self.assertEqual({path.name for path in self.output.iterdir()},
                                 set(self.old) | {'manifest.json'})


if __name__ == '__main__':
    unittest.main()
