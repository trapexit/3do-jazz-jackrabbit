"""Compile the retail loader's FONTMN2 tall alphabet and Pascal captions.

The directory follows the same flat source-level order as levels_gen.h. Each
letter's artwork appears once; no menu font or precomposited page is stored.
"""
import struct
from pathlib import Path

import jj1fmt


NUMBERS = ('ONE', 'TWO', 'THREE', 'FOUR', 'FIVE', 'SIX', 'SEVEN')


def world_caption(name, world, part):
    # FILE0001.EXE 2:0df8..1145, including its 30-character Pascal buffer.
    if world == 50 and part != 0:
        return 'SECRET LEVEL'
    if world in (50, 51, 52):
        part = world - 50
    elif name.startswith('BOSS'):
        return 'LOADING BOSS LEVEL'
    number = NUMBERS[part] if 0 <= part < len(NUMBERS) else ''
    return ('LOADING ' + name + ' LEVEL ' + number)[:30]


def build_bank(original, levels):
    original = Path(original)
    font = jj1fmt.load_font(original / 'FONTMN2.0FN')
    labels = []
    for entry in levels:
        world, part = entry['world'], entry['level']
        planet = (original / ('PLANET.%03d' % world)).read_bytes()
        name = planet[3:3 + planet[2]].decode('ascii').upper()
        if not name or len(name) != planet[2]:
            raise ValueError('invalid PLANET loading name')
        labels.append(world_caption(name, world, part))
    # 2:1148..1268: reason 5, reason 6, and the three map modulo 3 variants.
    labels += ['LOADING SECRET LEVEL', 'SKIPPING LEVEL']
    labels += ['LOADING BONUS LEVEL ' + number for number in NUMBERS[:3]]
    labels.append('COLLECT ALL GEMS')
    directory = bytearray(struct.pack('>4sBBH', b'LDF1', font['space_width'],
                                      len(levels), 0))
    base = 8 + 26 * 4 + len(labels) * 2
    data = bytearray()
    for glyph in font['glyphs'][27:53]:
        width, height = glyph['width'], glyph['height']
        directory.extend(struct.pack('>HBB', base + len(data), width, height))
        for y in range(height):
            row = glyph['pixels'][y * width:(y + 1) * width]
            if any(v and not 240 <= v < 248 for v in row):
                raise ValueError('unexpected FONTMN2 loading ramp')
            row = [v - 239 if v else 0 for v in row] + [0]
            data.extend(row[x] << 4 | row[x + 1] for x in range(0, width, 2))
    offsets = {}
    for label in labels:
        if len(label) > 30 or any(c != ' ' and not 'A' <= c <= 'Z' for c in label):
            raise ValueError('unsupported retail loading caption: ' + label)
        if label not in offsets:
            offsets[label] = base + len(data)
            data.extend(bytes([len(label)]) + label.encode('ascii'))
        directory.extend(struct.pack('>H', offsets[label]))
    size = len(directory) + len(data)
    if size > 6144:
        raise ValueError('loading font exceeds three CD sectors')
    struct.pack_into('>H', directory, 6, size)
    return bytes(directory + data)
