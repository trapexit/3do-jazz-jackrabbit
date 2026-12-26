#!/usr/bin/env python3
"""Original bridge templates retain raw native heights, not masked CEL heights."""

import os
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import jj1fmt as J
import jz_convert as C


class NativeBridgeAssetTests(unittest.TestCase):
    def test_all_shipped_bridge_templates_and_height_metadata(self):
        expected = {
            0: (27, 20, 10, 2, 38, 10, 3),
            1: (27, 20, 10, 2, 38, 10, 3),
            2: (27, 20, 10, 2, 38, 10, 5),
            39: (1, 24, 30, 2, 26, 11, 3),
            40: (1, 24, 30, 2, 26, 11, 4),
            41: (41, 12, 7, 4, 25, 16, 3),
            42: (41, 12, 7, 4, 25, 16, 3),
            47: (120, 12, 8, 2, 157, 34, 1),
            56: (6, 20, 10, 2, 34, 10, 6),
            57: (6, 20, 10, 2, 34, 10, 4),
        }
        observed = {}
        for entry in C.discover_levels():
            lv = entry['lv']
            for type_id, event in enumerate(lv.events):
                places = lv.grid_event.count(type_id)
                if event.movement != 28 or not places:
                    continue
                bank = J.load_sprite_bank_pair(
                    os.path.join(C.ORIG, 'SPRITES.%03d' % entry['sprite_world']),
                    os.path.join(C.ORIG, 'MAINCHAR.000'))
                sprite = lv.anims_raw[event.anim_left * J.ALENGTH + 7]
                payload = C.encode_event_anims(entry, {'bank': bank})
                header = len(payload) - 264
                self.assertEqual(payload[header:header + 8],
                                 b'SHGT' + struct.pack('>HH', 256, 0))
                height = payload[header + 8 + sprite]
                observed[entry['index']] = (type_id, event.multi_a, event.multi_b,
                                             event.piece_size, sprite, height, places)
                for slot, art in enumerate(bank['sprites'][:256]):
                    rec = art['rec']
                    native_height = ((rec['height'] - int(rec['masked'])) & 255
                                     if rec and not rec.get('blank') else 0)
                    self.assertEqual(payload[header + 8 + slot], native_height)
                # Fixed raw records retain every native animation slot and anchor.
                self.assertEqual(len(payload), 9494)
                self.assertEqual(header, 9230)
                with open(os.path.join(C.ORIG, 'SPRITES.%03d' % entry['sprite_world']), 'rb') as source:
                    sprite_limit = struct.unpack('<H', source.read(2))[0]
                prefix = bytearray(b'EAN2' + struct.pack('>HH', sprite_limit, J.ANIMS))
                prefix += lv.anims_raw
                prefix += b'SINF' + struct.pack('>H', 256)
                for slot in range(256):
                    art = (bank['sprites'][slot] if slot < len(bank['sprites'])
                           else {'x': 0, 'y': 0})
                    prefix += struct.pack('>HH', art['x'], art['y'])
                self.assertEqual(payload[:header], prefix)
        self.assertEqual(observed, expected)
        self.assertEqual(sum(record[-1] for record in observed.values()), 35)


if __name__ == '__main__':
    unittest.main()
