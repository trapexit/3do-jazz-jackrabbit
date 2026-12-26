"""Finite source-byte gates for BNH1; no CEL conversion or native execution.

Run: python3 -m unittest discover -s tools/tests -p test_bonus_native_history.py
The target counterpart is bonus_native_history_smoke.inc, included after bonus.c.
"""
import hashlib
import importlib.util
from pathlib import Path
import struct
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location('bonus_native_assets', ROOT / 'tools/jz_bonus.py')
BONUS = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(BONUS)


class BonusNativeMetadataTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.payload, cls.manifest = BONUS.encode_native_history()
        cls.header = struct.unpack_from('>16I', cls.payload)
        cls.bank = (ROOT / 'orig/Jazz/BONUS.000').read_bytes()

    def test_raw_bank_is_byte_exact_including_uncovered_planes(self):
        h = self.header
        self.assertEqual(h[:4], (0x424e4831, 1, len(self.payload), 91))
        self.assertEqual(self.payload[h[5]:h[5] + h[6]], self.bank)
        self.assertEqual(self.manifest['bank_sha256'], hashlib.sha256(self.bank).hexdigest())
        cursor = 4
        cache = 0xa900
        for slot in range(91):
            width, height, count, mask_bytes = struct.unpack_from('<4H', self.bank, cursor)
            record = struct.unpack_from('>8I', self.payload, h[4] + slot * 32)
            self.assertEqual(record[:4], (width, height, count, mask_bytes))
            self.assertEqual(record[4], cursor + 8)
            cursor += 8
            if not width:
                self.assertEqual(record[7], 0)
                continue
            if count == 0xffff:
                self.assertEqual(record[7], 2)
                self.assertEqual(record[5], cursor)
                cursor += mask_bytes
            elif slot >= 51:
                self.assertEqual(record[7], 3)
                self.assertEqual(record[5], cursor)
                self.assertEqual(count % height, 0)
                # Physical plane padding is part of the compiler input, not logical width.
                self.assertGreaterEqual((count // height) * 4, width)
                cursor += count * 4
            else:
                self.assertEqual(record[6:], (cache, 1))
                self.assertEqual(record[5], cursor + mask_bytes)
                mask = self.bank[cursor:cursor + mask_bytes]
                self.assertEqual(sum(bits != 0 for bits in mask), count)
                cursor += mask_bytes + count * 4
                cache += count
        self.assertEqual(cursor, 161022)
        self.assertEqual(cursor, len(self.bank))
        self.assertEqual(cache, 0xfe40)

    def test_full_index_wire_extent_and_residency_are_unchanged(self):
        self.assertEqual(len(self.payload), 166912)
        self.assertEqual(self.manifest['source_index_bits'], 8)
        self.assertEqual(self.manifest['cd_bytes'], 167936)
        self.assertEqual(self.manifest['metadata_capacity_bytes'], 180224)
        self.assertEqual(self.manifest['protected_high_bytes'], 6048)
        self.assertLessEqual(self.manifest['cd_bytes'], 180224)
        sources = bytearray()
        kinds = set()
        for slot in range(91):
            record = struct.unpack_from('>8I', self.payload, self.header[4] + slot * 32)
            if record[7] == 0:
                continue
            kinds.add(record[7])
            size = record[3] if record[7] == 2 else record[2] * 4
            original = self.bank[record[5]:record[5] + size]
            retained = self.payload[self.header[5] + record[5]:
                                    self.header[5] + record[5] + size]
            self.assertEqual(retained, original)
            sources.extend(original)
        self.assertEqual(kinds, {1, 2, 3})
        # An independent original-byte pair proves LOW4 alone is insufficient:
        # equality of RGB555 is deliberately irrelevant to this source contract.
        values = set(sources)
        pairs = [(a, b) for a in values for b in values
                 if a != b and (a & 15) == (b & 15)]
        self.assertTrue(pairs)
        a, b = pairs[0]
        self.assertNotEqual(a >> 4, b >> 4)

    def test_exact_original_sine_and_perspective(self):
        exe = (ROOT / 'orig/Jazz/FILE0001.EXE').read_bytes()
        self.assertEqual(hashlib.sha256(exe).hexdigest(), BONUS.NATIVE_EXE_SHA256)
        ne = int.from_bytes(exe[0x3c:0x40], 'little')
        table = ne + int.from_bytes(exe[ne + 0x22:ne + 0x24], 'little')
        shift = int.from_bytes(exe[ne + 0x32:ne + 0x34], 'little')
        ds = int.from_bytes(exe[table + 80:table + 82], 'little') << shift
        expected = struct.unpack_from('<1024h', exe, ds + 0xaf0)
        actual = struct.unpack_from('>1024h', self.payload, self.header[7])
        self.assertEqual(actual, expected)
        self.assertEqual(tuple(actual[i] for i in (0, 256, 512, 768)), (0, 32767, 0, -32767))
        self.assertEqual(self.payload[self.header[9]:self.header[9] + 8], exe[ds + 0x198:ds + 0x1a0])
        perspective = struct.unpack_from('>84H', self.payload, self.header[8])
        self.assertEqual(perspective, tuple(66736 // (446 - 5 * r) for r in range(84)))
        cs = int.from_bytes(exe[table + 16:table + 18], 'little') << shift
        self.assertEqual(self.header[13:15], (16, 448))
        self.assertEqual(self.payload[self.header[12]:], exe[cs + 0x372d:cs + 0x38ed])
        # Theta512 observes the relocated next FAR-pointer offset, not rawFFFF
        # and not a wrapped sine entry.
        segment_size = int.from_bytes(exe[table + 82:table + 84], 'little') or 65536
        reloc = ds + segment_size
        count = int.from_bytes(exe[reloc:reloc + 2], 'little')
        candidates = [struct.unpack_from('<BB3H', exe, reloc + 2 + i * 8)
                      for i in range(count)]
        self.assertIn((3, 0, 0x12f0, 11, 0x0af0), candidates)

    def test_all_thirty_map_bindings_and_nine_tile_sources(self):
        seen = set()
        for binding in self.manifest['maps']:
            number = binding['map']
            source = ROOT / 'orig/Jazz' / f'BONUSMAP.{number:03d}'
            raw = source.read_bytes()
            self.assertEqual(binding['source_sha256'], hashlib.sha256(raw).hexdigest())
            self.assertEqual(binding['tileset'], raw[91:91 + raw[90]].decode('ascii'))
            parsed = BONUS.parse_map_raw(str(source))
            self.assertEqual(struct.unpack_from('>4H', self.payload, self.header[10] + number * 8), parsed['params'])
            name = binding['tileset']
            if name in seen:
                continue
            seen.add(name)
            tileset_raw = (ROOT / 'orig/Jazz' / (name + '.000')).read_bytes()
            self.assertEqual(self.manifest['tileset_sources'][name]['sha256'],
                             hashlib.sha256(tileset_raw).hexdigest())
            self.assertEqual(self.manifest['tileset_sources'][name]['bytes'], len(tileset_raw))
            _, _, original = BONUS.parse_tileset(name)
            bundle = (Path(BONUS.OUT) / 'Bonus' / name / 'tiles.btb').read_bytes()
            retained, _ = BONUS.decode_tile_bundle(bundle)
            self.assertEqual(retained, original)
            self.assertEqual(len(retained), 61440)
        self.assertEqual(len(self.manifest['maps']), 30)
        self.assertEqual(len(seen), 9)

    def test_bnd_map_members_match_all_original_source_bytes(self):
        bundled = (Path(BONUS.OUT) / 'bonusdata.bin').read_bytes()
        self.assertEqual(bundled[:8], b'BND2' + struct.pack('>HH', 30, 0))
        record_bytes = 8 + (2 * 65536) + 256 + 2048
        self.assertEqual(len(bundled), 8 + (30 * record_bytes))
        for number in range(30):
            parsed = BONUS.parse_map_raw(str(ROOT / 'orig/Jazz' / f'BONUSMAP.{number:03d}'))
            start = 8 + number * record_bytes
            expected = (struct.pack('>4H', *parsed['params']) + parsed['grid'] +
                        parsed['emap'] + parsed['events'] + parsed['anims'])
            self.assertEqual(bundled[start:start + record_bytes], expected)
            raw = (ROOT / 'orig/Jazz' / f'BONUSMAP.{number:03d}').read_bytes()
            position = 134 + (32 * 80) + 2
            decoded = bytearray()
            while True:
                code = raw[position]
                position += 1
                count = code & 127
                if code & 128:
                    decoded.extend(bytes([raw[position]]) * count)
                    position += 1
                elif count:
                    decoded.extend(raw[position:position + count])
                    position += count
                else:
                    decoded.append(raw[position])
                    break
            self.assertEqual(len(decoded), 65535, 'native terminator copies its literal, then stops')
            self.assertEqual(decoded, parsed['grid'][:65535])

    def test_metadata_only_emits_no_existing_asset_members(self):
        previous = BONUS.OUT
        try:
            with tempfile.TemporaryDirectory() as directory:
                BONUS.OUT = directory
                BONUS.write_native_history()
                paths = sorted(str(p.relative_to(directory)) for p in Path(directory).rglob('*') if p.is_file())
                self.assertEqual(paths, ['Bonus/history-manifest.json', 'Bonus/history.bnh'])
                self.assertEqual((Path(directory) / 'Bonus/history.bnh').read_bytes(), self.payload)
                # Current producer fits one existing owner, with the modal8328 tail untouched.
                self.assertLessEqual(len(self.payload), 176 * 1024)
                self.assertLess((176 * 1024) + 2048 + 8328, 512 * 1024)
        finally:
            BONUS.OUT = previous


if __name__ == '__main__':
    unittest.main()
