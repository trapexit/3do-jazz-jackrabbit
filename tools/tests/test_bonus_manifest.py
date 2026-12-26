"""A full Bonus reconversion must leave an existing release manifest admissible."""
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools'))
import jz_bonus as bonus
from runtime_assets import validate_manifest


class BonusManifestTests(unittest.TestCase):
    def test_full_reconversion_migrates_existing_stage_manifest(self):
        (ROOT / 'tmp').mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=ROOT / 'tmp') as directory:
            root = Path(directory)
            old = 'Bonus/BONUS2/bg.cel'
            (root / old).parent.mkdir(parents=True)
            (root / old).write_bytes(b'old static horizon')
            (root / 'other.bin').write_bytes(b'retained')
            other = {'source': 'unrelated producer', 'bytes': 8}
            (root / 'manifest.json').write_text(json.dumps(
                {old: 'original horizon', 'other.bin': other,
                 'Bonus/sky.bin': {'sha256': '0' * 64}}))
            with patch.object(bonus, 'OUT', directory):
                bonus.main()
            records = validate_manifest(root, 'manifest.json')
            self.assertFalse((root / old).exists())
            self.assertNotIn(old, records)
            self.assertEqual(records['other.bin'], other)
            self.assertEqual(records['Bonus/sky.bin']['sha256'],
                             hashlib.sha256(bonus.read_native_sky()).hexdigest())
            self.assertIn('Bonus/BONUS2/bg0.cel', records)

            # At heading 128 the original window displays columns 256..511
            # followed by 0..63. The former 320-pixel repeat loses that skyline.
            from struct import unpack
            theme = root / 'Bonus/BONUSY'
            pixels = [-1] * (20 * 512)
            for cel in sorted(theme.glob('bg*.cel')):
                data = cel.read_bytes()
                slots = unpack('>32H', data[-64:])
                rows = bonus.decode_packed(data[88:-76], 512, 20, 6)
                for y, row in enumerate(rows):
                    for x, value in enumerate(row):
                        if value is not None:
                            self.assertEqual(pixels[y * 512 + x], -1)
                            pixels[y * 512 + x] = slots[value]
            raw = bonus.J.rle_decode(bonus.R(
                (Path(bonus.ORIG) / 'BONUSY.000').read_bytes()), 0x4100)
            for y in range(20):
                actual = pixels[512 * y:512 * (y + 1)]
                source = raw[832 * y:832 * y + 512]
                self.assertEqual(bytes(actual[256:] + actual[:64]),
                                 source[256:] + source[:64])


if __name__ == '__main__':
    unittest.main()
