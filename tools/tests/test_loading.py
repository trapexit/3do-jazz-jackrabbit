"""Retail FILE0001.EXE DOSBox-Pure visible canvas, not a generated gold image."""
import hashlib
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import jz_convert
import jz_loading


class LoadingTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.levels = jz_convert.discover_levels()
        cls.bank = jz_loading.build_bank(jz_convert.ORIG, cls.levels)

    def label(self, i):
        offset, = struct.unpack_from('>H', self.bank, 112 + i * 2)
        return self.bank[offset + 1:offset + 1 + self.bank[offset]].decode('ascii')

    def picture(self, lines):
        gray = [0, 2, 6, 10, 14, 19, 23, 27, 31]
        image = bytearray(320 * 199 * 2)
        for slot, y in lines:
            glyphs = [None if c == ' ' else struct.unpack_from('>HBB', self.bank, 8 + (ord(c) - 65) * 4)
                      for c in self.label(slot)]
            width = sum(g[1] + 1 if g else self.bank[4] for g in glyphs)
            x = 160 - width // 2
            for glyph in glyphs:
                if glyph is None:
                    x += self.bank[4]
                    continue
                offset, w, h = glyph
                for row in range(h):
                    for col in range(w):
                        v = self.bank[offset + row * ((w + 1) // 2) + col // 2]
                        level = gray[v & 15 if col % 2 else v >> 4]
                        struct.pack_into('>H', image, 2 * (320 * (y + row) + x + col), 1057 * level)
                x += w + 1
        return hashlib.sha256(image).hexdigest()

    def test_retail_visible_rgb555(self):
        # Original field-2320 and field-2800, first 320x199, RGB8>>3; no scaling.
        n = len(self.levels)
        self.assertEqual(self.picture([(0, 87)]),
                         '3c31c78ca549601b0d12b08f9085cc1929bd3a58d6c724ed970782077dac4337')
        self.assertEqual(self.picture([(n + 2, 72), (n + 5, 94)]),
                         'd0379cf925792c28f7078cbd45adfcb024fddb8fb0655f483f70a8b231356eb2')

    def test_route_words(self):
        by_file = {v['src']: self.label(i) for i, v in enumerate(self.levels)}
        self.assertEqual(by_file['LEVEL1.050'], 'SECRET LEVEL')
        self.assertEqual(by_file['LEVEL0.051'], 'LOADING HOLIDAIUS LEVEL TWO')
        self.assertEqual(by_file['LEVEL0.052'], 'LOADING HOLIDAIUS LEVEL THREE')
        self.assertEqual(by_file['LEVEL7.030'], 'LOADING EXOTICUS LEVEL ')
        self.assertEqual(by_file['LEVEL0.018'], 'LOADING GUARDIAN LEVEL ONE')
        self.assertEqual(by_file['LEVEL2.000'], 'LOADING DIAMONDUS LEVEL THREE')
        self.assertEqual([self.label(len(self.levels) + i) for i in range(6)],
                         ['LOADING SECRET LEVEL', 'SKIPPING LEVEL', 'LOADING BONUS LEVEL ONE',
                          'LOADING BONUS LEVEL TWO', 'LOADING BONUS LEVEL THREE', 'COLLECT ALL GEMS'])
