#!/usr/bin/env python3
"""Original MENU.000 triples, date rule, native palettes and collision wires."""
from datetime import date
from pathlib import Path
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
import jz_menus as M
import runtime_assets as A


ORIGINAL = Path(M.ORIG)
SOURCE = (ORIGINAL / 'MENU.000').read_bytes()
MAIN_RECTS = ((92, 35, 136, 22), (90, 58, 142, 22), (88, 83, 144, 22),
              (84, 109, 152, 23), (82, 137, 156, 26), (78, 166, 166, 29))


def main_selection(first, choice):
    body = bytearray(RECORDS[first + 1][1])
    x, y, w, h = MAIN_RECTS[choice]
    for yy in range(y, y + h):
        p = yy * 320 + x
        body[p:p + w] = RECORDS[first + 2][1][p:p + w]
    return body


def original_records(data):
    records = []
    pos = 0
    while pos < len(data):
        end = pos + 2 + int.from_bytes(data[pos:pos + 2], 'little')
        frame = data[pos:end]
        raw = bytearray()
        p = 2
        while p < len(frame):
            n = frame[p]
            p += 1
            if n & 128:
                raw.extend([frame[p]] * (n & 127))
                p += 1
            else:
                length = n or 1
                raw += frame[p:p + length]
                p += length
                if not n:
                    break
        if p != len(frame) or end > len(data):
            raise AssertionError('original record framing')
        pos = end
        records.append((frame, bytes(raw)))
    return records


RECORDS = original_records(SOURCE)


def unpack_snow(bank):
    count, = struct.unpack_from('>I', bank)
    offsets = struct.unpack_from('>%dI' % (count + 1), bank, 4)
    assert offsets[0] == 4 * (count + 2) and offsets[-1] == len(bank)
    result = []
    for start, end in zip(offsets, offsets[1:]):
        decoded = bytearray()
        p = start
        while p < end:
            n = bank[p]
            p += 1
            length = (n & 127) + 1
            if n & 128:
                decoded.extend([bank[p]] * length)
                p += 1
            else:
                decoded.extend(bank[p:p + length])
                p += length
        assert p == end and len(decoded) == 16000
        result.append(bytes((value >> shift) & 3 for value in decoded for shift in (6, 4, 2, 0)))
    return result


class MenuCalendarTests(unittest.TestCase):
    def test_calendar_and_whole_triples(self):
        self.assertEqual(len(RECORDS), 20)
        for value, first in ((None, 0), ('2024-01-01', 3), ('2024-01-14', 3),
                             ('2024-01-15', 0), ('2024-02-29', 0), ('2024-10-31', 0),
                             ('2024-11-01', 3), ('2024-12-31', 3)):
            menu = M.read_menu(SOURCE, M.menu_date(value) if value else None)
            self.assertEqual([menu[k] for k in ('mainmenu', 'background', 'highlight')],
                             [r[1] for r in RECORDS[first:first + 3]])
            self.assertEqual(menu['variant'], 'winter' if first else 'standard')
            for name, source in (('difficulty', 6), ('episode', 8)):
                # Two independent 48-byte moves from the selected main palette.
                raw = RECORDS[first][1][:48] + RECORDS[source][1][48:720] + RECORDS[first][1][720:]
                self.assertEqual(menu[name], raw)
        for value in ('2023-02-29', '1900-02-29', '2024-W01-1', '20240115',
                      '2024-1-15', '0000-01-01', '2024-11-31'):
            with self.assertRaises(ValueError, msg=value):
                M.menu_date(value)
        self.assertEqual(M.menu_date('2000-02-29'), date(2000, 2, 29))

    def test_structural_selection_not_file_size(self):
        # Literal-only encodings make genuine single-triple records >200 KB.
        single = bytearray()
        for _, raw in RECORDS[:3] + RECORDS[6:]:
            frame = b''.join(bytes([len(raw[i:i + 127])]) + raw[i:i + 127]
                             for i in range(0, len(raw), 127))
            single.extend(struct.pack('<H', len(frame)) + frame)
        self.assertGreater(len(single), 200000)
        menu = M.read_menu(bytes(single), date(2000, 12, 25))
        self.assertEqual((menu['triples'], menu['variant'], menu['mainmenu']),
                         (1, 'standard', RECORDS[0][1]))
        # A compact dual layout and a damaged *unselected* winter image.
        frames = [r[0] for r in RECORDS]
        for i in (1, 2, 4, 5):
            frame = bytes([255, i]) * (64000 // 127) + bytes([128 + 64000 % 127, i])
            frames[i] = struct.pack('<H', len(frame)) + frame
        compact = b''.join(frames)
        self.assertLess(len(compact), 200000)
        self.assertEqual(M.read_menu(compact, date(2025, 1, 14))['highlight'], bytes([5]) * 64000)
        frames[5] = frames[3]
        for bad in (b''.join(frames), SOURCE[:-1], SOURCE + b'\x01'):
            with self.assertRaises(ValueError):
                M.read_menu(bad)


class MenuArtifactTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        scratch = TOOLS.parent / 'tmp'
        scratch.mkdir(exist_ok=True)
        temp = tempfile.TemporaryDirectory(dir=scratch, prefix='menu-season-test-')
        cls.addClassCleanup(temp.cleanup)
        cls.root = Path(temp.name)
        env = dict(os.environ, PYTHONPATH=str(TOOLS))
        if not shutil.which('3it'):
            sdk = Path(env.get('TDO_DEVKIT_PATH') or (TOOLS.parent / '.devkit-path').read_text().strip())
            env['PATH'] = str(sdk / 'bin/tools/linux') + os.pathsep + env['PATH']
        for profile, argv in (('standard', []), ('winter', ['--menu-date', '2026-12-16'])):
            out = cls.root / profile
            subprocess.run([sys.executable, '-B', '-c',
                            'import sys,jz_menus as m; m.OUT=sys.argv.pop(1); '
                            'm.WORK=sys.argv.pop(1); m.main()', str(out), str(out / 'work'), *argv],
                           check=True, env=env, stdout=subprocess.DEVNULL)
        cls.check_out = cls.root / 'metadata'
        cls.check_out.mkdir()

    def validate(self, root):
        with patch.object(M, 'OUT', str(self.check_out)):
            return A.validate_menu_assets(root, M)

    def test_cohorts_and_original_plasma_font(self):
        for profile, first in (('standard', 0), ('winter', 3)):
            root = self.root / profile
            for name, source in (('difficulty', 6), ('episode', 8)):
                self.assertEqual((root / (name + '.rgb6')).read_bytes(),
                                 RECORDS[first][1][:48] + RECORDS[source][1][48:720] +
                                 RECORDS[first][1][720:])
            self.assertNotIn('Jazz/menus.json', self.validate(root))
            self.assertEqual(json.loads((root / 'menus.json').read_bytes())['menu_date'],
                             '2026-12-16' if first else None)
            palette = RECORDS[first][1]
            self.assertEqual((root / 'menufont.bin').read_bytes()[16:784], palette)
            words = [((r >> 1) << 10) | ((g >> 1) << 5) | (b >> 1)
                     for r, g, b in struct.iter_unpack('3B', palette[:48])]
            plasma = (root / 'menuplasma.bin').read_bytes()
            self.assertEqual(plasma[:32], struct.pack('>16H', *words))
            self.assertEqual(plasma[67616:], b'SNOW' if first else b'')
        standard, winter = self.root / 'standard', self.root / 'winter'
        self.assertFalse(list(standard.glob('*.snw')))
        self.assertEqual(len(list(winter.glob('*.snw'))), 11)
        for pat in ('*-overlay.bin', 'planet*.bin', 'difficulty.mcb*', 'episode.mcb*'):
            files = list(standard.glob(pat))
            self.assertTrue(files)
            for src in files:
                self.assertEqual(src.read_bytes(), (winter / src.name).read_bytes())

    def test_tagged_pictures_retain_original_indices_and_transparency(self):
        for page in ('episode', 'difficulty'):
            found = set()
            for bank_path in sorted((self.root / 'standard').glob(page + '.mcb*')):
                bank = bank_path.read_bytes()
                magic, version, total, count = struct.unpack_from('>4sIII', bank)
                self.assertEqual((magic, version, total), (b'MCP2', 2, len(bank)))
                for n in range(count):
                    kind, choice, x, y, pos, size, _, _ = struct.unpack_from('>8I', bank, 32 + n * 32)
                    if kind != 3:
                        continue
                    w, h, rows = M.decode_component_cel(bank[pos:pos + size])
                    if page == 'episode':
                        self.assertEqual((x, y, w, h), (164, 50, 134, 110))
                        expected = [0x100 | v for v in RECORDS[9 + choice][1]]
                    else:
                        self.assertEqual((x, y, w, h), (128, 70, 114, 100))
                        sx, sy = 20 + (choice % 2) * 160, (choice // 2) * 100
                        sheet = RECORDS[7][1]
                        expected = [0x100 | v if v else None for yy in range(sy, sy + 100)
                                    for v in sheet[yy * 320 + sx:yy * 320 + sx + 114]]
                    self.assertEqual([v for row in rows for v in row], expected)
                    found.add(choice)
            self.assertEqual(found, set(range(11 if page == 'episode' else 4)))

    def test_every_main_selection_matches_original_alpha_and_rgb555(self):
        for profile, first in (('standard', 0), ('winter', 3)):
            bank = (self.root / profile / 'mainmenu.mcb0').read_bytes()
            self.assertEqual(bank[:8], b'MCP2\0\0\0\2')
            self.assertEqual((self.root / profile / 'mainmenu.rgb6').read_bytes(), RECORDS[first][1])
            # Independent native directory walk, painter and direct RGB6→RGB555.
            members = []
            for n in range(13):
                kind, index, x, y, offset, size, _, _ = struct.unpack_from('>8I', bank, 32 + n * 32)
                _, _, rows = M.decode_component_cel(bank[offset:offset + size])
                members.append((kind, index, x, y, rows))
            colors = [((r >> 1) << 10) | ((g >> 1) << 5) | (b >> 1)
                      for r, g, b in struct.iter_unpack('3B', RECORDS[first][1])]
            colors[0] = None
            for choice in range(6):
                frame = [None] * 64000
                for kind, index, x, y, rows in members:
                    if (kind == 1 and choice == index) or (kind == 2 and choice != index):
                        continue
                    for dy, row in enumerate(rows):
                        p = (y + dy) * 320 + x
                        for dx, pixel in enumerate(row):
                            if pixel is not None:
                                frame[p + dx] = pixel
                original = main_selection(first, choice)
                self.assertEqual(frame, [0x100 | v if v else None for v in original])
                self.assertEqual([colors[v & 255] if v is not None else None for v in frame],
                                 [colors[v] for v in original])

    def test_snow_bins_and_native_word_fringe(self):
        root = self.root / 'winter'
        main = unpack_snow((root / 'mainmenu.snw').read_bytes())
        for n in range(6):
            body = main_selection(3, n)
            expected = bytes(v >= 16 for v in body)  # no 239 or 247 in these source sheets
            self.assertEqual(main[n], expected)
        ep = unpack_snow((root / 'episode.snw').read_bytes())
        for selection, count, sample in ((5, 95, (202, 57)), (7, 1, (182, 147)), (8, 22, (250, 95))):
            picture = RECORDS[9 + selection][1]
            fringes = [(164 + p % 134, 50 + p // 134) for p in range(0, len(picture), 2)
                       if picture[p] >= 16 and picture[p + 1] < 15]
            self.assertEqual((len(fringes), fringes[0]), (count, sample))
            for x, y in fringes:
                self.assertEqual(ep[selection][y * 320 + x:y * 320 + x + 2], b'\0\0')
        self.assertIn(3, ep[0])  # white index247; RGB-equal colors need not be class3
        image = M.Image.frombytes('L', (320, 200), bytes((239, 247, 239, 15, 247, 14, 14, 16)) * 8000)
        self.assertEqual(unpack_snow(M.snow_bank([image]))[0], bytes((2, 3, 2, 0, 0, 0, 0, 1)) * 8000)
        # Opaque-left / transparent-right pairs come from the actual CEL, not
        # from the snow encoder. DOS panels with an odd right edge have none.
        total = 0
        for name, *_ in M.dialog_screens_spec():
            _, _, rows = M.decode_component_cel((root / (name + '.cel')).read_bytes())
            fringe = [(x, y) for y, row in enumerate(rows) for x in range(0, 320, 2)
                      if row[x] is not None and row[x + 1] is None]
            total += len(fringe)
            [mask] = unpack_snow((root / (name + '.snw')).read_bytes()[:-64000])
            self.assertTrue(all(mask[y * 320 + x:y * 320 + x + 2] == b'\0\0' for x, y in fringe))
        self.assertGreater(total, 0)

    def test_dialog_raw_indices_before_plasma_and_quantization(self):
        font = M.J.load_font(str(ORIGINAL / 'FONTMN2.0FN'))
        colors = [tuple(c) for c in struct.iter_unpack('3B', (self.root / 'winter/mainmenu.rgb6').read_bytes())]

        def shaded(value):
            """DOS panel rule: plasma to34, art to its nearest half-bright color."""
            if value < 16:
                return 34
            red, green, blue = (channel // 2 for channel in colors[value])
            return min((abs(red - r) + abs(green - g) + abs(blue - b), i)
                       for i, (r, g, b) in enumerate(colors) if i >= 16)[1]

        for name, title, (left, top, right, bottom), (gx, gy) in M.dialog_screens_spec():
            expected = main_selection(3, 3 if name in ('setup', 'controls', 'joystick') else 1)
            l, t, r, b = left + 4, top + 22, right - 5, bottom - 4
            for y in range(top, bottom + 1):
                for x in range(left, right + 1):
                    if l < x < r and t < y < b:
                        value = 16
                    elif (x, y) in ((left, top), (r, b)):
                        value = 243
                    elif y == bottom or (x == right and y > top):
                        value = 241
                    elif x == left or y == top:
                        value = 242
                    elif l <= x <= r and t <= y <= b:
                        value = 242 if y == b or (x == r and y > t) else 241
                    else:
                        value = shaded(expected[y * 320 + x])
                    expected[y * 320 + x] = value
            labels = [(title, gx, gy, 0)]
            if name in ('hiscore', 'nameentry'):
                for x in (92, 198):
                    for y in range(36, 187):
                        expected[y * 320 + x] = 241
                for x in range(24, 294):
                    expected[57 * 320 + x] = 241
                labels = [('EPISODE', 28, 37, 8), ('NAME', 94, 37, 8),
                          ('SCORE', 245, 37, 8)] + labels
            for label, gx, gy, ramp in labels:
                for ch in label:
                    glyph = font['glyphs'][M.glyph_index(ch)]
                    if ch == ' ' or glyph is None:
                        gx += font['space_width']
                        continue
                    width = glyph['width']
                    for i, value in enumerate(glyph['pixels'][:width * glyph['height']]):
                        if value:
                            expected[(gy + i // width) * 320 + gx + i % width] = min(value + ramp, 255)
                    gx += width + 1
            wire = (self.root / 'winter' / (name + '.snw')).read_bytes()
            count, first, end = struct.unpack_from('>III', wire)
            self.assertEqual((count, first, end + 64000), (1, 12, len(wire)))
            self.assertEqual(wire[end:], expected, name)

    def test_mixed_stage_rejected_despite_forged_manifest_hash(self):
        # Hardlink untouched stage members; replace directory entries, never mutate sources.
        normal, winter = self.root / 'standard', self.root / 'winter'
        target = self.root / 'mixed'
        target.mkdir()
        for path in winter.iterdir():
            if path.is_file():
                os.link(path, target / path.name)
        for name in ('mainmenu.mcb0', 'controls.cel', 'menufont.bin', 'menuplasma.bin',
                     'menuplasma.cel', 'menus.json', 'episode.snw', 'episode.rgb6',
                     'difficulty.rgb6', 'mainmenu.rgb6', 'episode.mcb0', 'load.snw'):
            path = target / name
            path.unlink()
            if name == 'load.snw':
                # Same class bank and raw extent; change only one source index.
                data = (winter / name).read_bytes()
                wrong = data[:-1] + bytes([data[-1] ^ 1])
            elif name == 'episode.snw':
                wrong = (winter / 'difficulty.snw').read_bytes()
            else:
                wrong = (normal / name).read_bytes()
            if name == 'episode.mcb0':
                # Same original indices on both dates; stale RGB555 magic must fail.
                wrong = b'MCP1\0\0\0\1' + wrong[8:]
            path.write_bytes(wrong)
            (target / 'manifest.json').write_text(json.dumps({name: {
                'bytes': len(wrong), 'sha256': hashlib.sha256(wrong).hexdigest()}}))
            A.validate_manifest(target, 'manifest.json')
            with self.assertRaises(ValueError, msg=name):
                self.validate(target)
            path.unlink()
            os.link(winter / name, path)
        extra = normal / 'episode.snw'
        os.link(winter / 'episode.snw', extra)
        try:
            with self.assertRaisesRegex(ValueError, 'snow bank in standard'):
                self.validate(normal)
        finally:
            extra.unlink()


if __name__ == '__main__':
    unittest.main()
