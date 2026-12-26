"""Authenticate all retail attract tapes, route selectors, and staged identities."""
import hashlib
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools'))
import jz_convert as C
from runtime_assets import validate_manifest


class AttractAssetTests(unittest.TestCase):
    def test_four_authenticated_headers_routes_and_distinct_tapes(self):
        recordings = C.read_demo_macros()
        self.assertEqual([(route['slot'], route['header']) for route in recordings], [
            (1, (0, 0, 0, 1)),
            (2, (0xffff, 0, 0, 0)),
            (3, (0xffff, 0, 1, 1)),
            (4, (0xffff, 1, 0, 0)),
        ])
        self.assertEqual([(route['kind'], route['bonus_map'], route['world'],
                           route['level'], route['difficulty']) for route in recordings], [
            ('bonus', 0, None, None, 1),
            ('level', None, 0, 0, 0),
            ('level', None, 1, 0, 1),
            ('level', None, 0, 1, 0),
        ])
        tapes = []
        for route in recordings:
            original = (Path(C.ORIG) / f"MACRO.{route['slot']}").read_bytes()
            self.assertEqual(route['tape'], original[C.DEMO_HEADER_BYTES:])
            self.assertEqual(len(route['tape']), C.DEMO_TAPE_BYTES)
            tapes.append(route['tape'])
        self.assertEqual(len(set(tapes)), C.DEMO_MACRO_COUNT)

    def test_structural_bounds_reject_unowned_routes(self):
        tape = bytes(C.DEMO_TAPE_BYTES)
        cases = (
            ((0, 30, 0, 1), 'Bonus map'),
            ((1, 0, 0, 1), 'selector'),
            ((0xffff, 10, 0, 1), 'filename bounds'),
            ((0xffff, 0, 1000, 1), 'filename bounds'),
            ((0, 0, 0, 4), 'difficulty'),
        )
        for header, message in cases:
            with self.subTest(header=header), self.assertRaisesRegex(ValueError, message):
                C.decode_demo_macro(1, struct.pack('<4H', *header) + tape)
        with self.assertRaisesRegex(ValueError, '8-byte header plus 1024'):
            C.decode_demo_macro(1, bytes(C.DEMO_HEADER_BYTES + C.DEMO_TAPE_BYTES - 1))

    def test_atomic_attract_only_receipt_preserves_unrelated_stage(self):
        scratch_root = ROOT / 'tmp'
        scratch_root.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=scratch_root) as directory:
            stage = Path(directory)
            untouched = {'source': 'unrelated producer', 'required': True}
            (stage / 'untouched.bin').write_bytes(b'untouched staged owner')
            (stage / 'demo_macro.bin').write_bytes(b'obsolete single recording')
            (stage / 'manifest.json').write_text(json.dumps({
                'demo_macro.bin': 'obsolete single recording manifest',
                'untouched.bin': untouched,
            }))
            with mock.patch.object(C, 'OUT', directory), \
                    mock.patch.object(C, 'WORK', str(stage / 'must-not-use-work')), \
                    mock.patch.object(C, 'convert_startup', side_effect=AssertionError), \
                    mock.patch.object(C, 'convert_scenes', side_effect=AssertionError):
                made = C.regenerate_demo_macros()
            self.assertEqual(set(made), {f'demo_macro{slot}.bin' for slot in range(1, 5)})
            self.assertEqual((stage / 'untouched.bin').read_bytes(), b'untouched staged owner')
            self.assertFalse((stage / 'demo_macro.bin').exists())
            self.assertFalse((stage / 'must-not-use-work').exists())
            records = validate_manifest(stage, 'manifest.json')
            self.assertEqual(records['untouched.bin'], untouched)
            self.assertNotIn('demo_macro.bin', records)
            for route in C.read_demo_macros():
                slot = route['slot']
                name = f'demo_macro{slot}.bin'
                target = stage / name
                self.assertEqual(target.read_bytes(), route['tape'])
                record = records[name]
                self.assertEqual(record['source'], f'MACRO.{slot}')
                self.assertEqual(record['route'], route['kind'])
                self.assertEqual(record['selector'], route['selector'])
                self.assertEqual(record['difficulty'], route['difficulty'])
                self.assertEqual(record['bytes'], C.DEMO_TAPE_BYTES)
                self.assertEqual(record['sha256'],
                                 hashlib.sha256(route['tape']).hexdigest())
                if route['kind'] == 'bonus':
                    self.assertEqual(record['bonus_map'], route['bonus_map'])
                    self.assertNotIn('world', record)
                else:
                    self.assertEqual((record['world'], record['level']),
                                     (route['world'], route['level']))
                    self.assertNotIn('bonus_map', record)


if __name__ == '__main__':
    unittest.main()
