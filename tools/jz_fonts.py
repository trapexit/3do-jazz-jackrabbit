#!/usr/bin/env python3
"""Convert original PANEL.000 HUD and FONTS.000 messages to resident assets.

HDB3 retains all120 original source identities:119 genuine coded6 glyphs and
the opaque QPN3 PANEL quad stream. HIX2 remains the full-index source oracle.
Menus and Bonus retain their own palette owners.
"""

import argparse
from collections import Counter
import hashlib
import json
import os
import struct
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, os.path.dirname(__file__))


import jj1fmt as J
import retail
from jz_palette import encode_indexed_bank, encode_indexed_member

BASE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ORIG = os.path.join(BASE, 'orig', 'Jazz')
OUT = os.path.join(BASE, 'takeme', 'Jazz')
HUD_ENERGY_INDICES = (31, 24, 17, 80) + tuple(range(32, 48))
HUD_NATIVE_PANEL_INDEX = 42
HUD_NATIVE_CACHE_TEXT_FIRST = HUD_NATIVE_PANEL_INDEX + 1
HUD_NATIVE_CACHE_TEXT_COUNT = 40
HUD_NATIVE_TALLY_FIRST = HUD_NATIVE_CACHE_TEXT_FIRST + HUD_NATIVE_CACHE_TEXT_COUNT
HUD_TALLY_COUNT = 37
HUD_NATIVE_MEMBER_COUNT = HUD_NATIVE_TALLY_FIRST + HUD_TALLY_COUNT
HUD_NATIVE_HEADER_BYTES = 16
HUD_NATIVE_DIRECTORY_BYTES = 12
# Exact immutable original source extent, not a guest allocation or RAM grant.
# HIX is an immutable oracle source; runtime rendering consumes HDB3 only.
HUD_NATIVE_SOURCE_BYTES = 47256
# The existing single startup VRAM owner is not enlarged or supplemented.
HUD_BANK_CAPACITY = 49152

def load_tally_glyphs():
    """Decode the original proportional glyphs, retaining each full source header.

    Width is in four-pixel units in the file and is also the advance; there
    is no separate pitch field. The remaining four header bytes are preserved,
    not treated as spare serialized metadata.
    """
    with open(os.path.join(ORIG, 'FONTS.000'), 'rb') as source:
        reader = J.Reader(source.read())
    if reader.u16() != HUD_TALLY_COUNT:
        raise ValueError('FONTS.000 completion glyph count')
    glyphs = []
    for _ in range(HUD_TALLY_COUNT):
        header = reader.block(8)
        native_width, height = struct.unpack_from('<HH', header)
        width = native_width * 4
        if not width or not height:
            raise ValueError('FONTS.000 completion glyph geometry')
        pixels = reader.block(width * height)
        if len(pixels) != width * height:
            raise ValueError('FONTS.000 completion glyph extent')
        glyphs.append((width, height, J.unscramble(pixels), header))
    if not reader.eof():
        raise ValueError('FONTS.000 trailing completion glyph data')
    return glyphs


def _native_hud_members():
    """Return the authoritative120-member HDB3/HIX2 original identity order."""
    with open(os.path.join(ORIG, 'PANEL.000'), 'rb') as source:
        raw = J.rle_decode(J.Reader(source.read()), 46272)
    members = []

    def append(name, width, height, pixels, source, key=None):
        pixels = bytes(pixels)
        if len(pixels) != width * height:
            raise ValueError(f'{name}: native HUD source extent')
        members.append((name, width, height, pixels, source, key))

    for symbol in range(13):
        append('hud_digit' + str(symbol), 8, 7,
               (raw[((48 + y) * 320) + (symbol * 8) + x]
                for y in range(7) for x in range(8)),
               f'PANEL.000 rows48..54 symbol{symbol}')

    for weapon in range(6):
        append('hud_weapon' + str(weapon), 64, 26,
               (raw[(55 * 320) + (weapon * 2048) +
                    (y * 64) + (x >> 2) + ((x & 3) << 4)]
                for y in range(26) for x in range(64)),
               f'PANEL.000 weapon{weapon} four-plane 64x26')

    glyphs = load_tally_glyphs()
    for name, text in (('pause', 'PAUSE'), ('ready', 'GET READY'),
                       ('time_up', 'TIME UP')):
        width = sum(16 if character == ' ' else
                    glyphs[ord(character) - ord('A')][0] for character in text)
        height = max(glyphs[ord(character) - ord('A')][1]
                     for character in text if character != ' ')
        pixels = bytearray([254]) * (width * height)
        x = 0
        for character in text:
            if character == ' ':
                x += 16
                continue
            glyph_width, glyph_height, glyph, _ = glyphs[ord(character) - ord('A')]
            for y in range(glyph_height):
                start = (y * width) + x
                pixels[start:start + glyph_width] = glyph[y * glyph_width:(y + 1) * glyph_width]
            x += glyph_width
        append('hud_' + name, width, height, pixels, 'FONTS.000 ' + text, key=254)

    for color in HUD_ENERGY_INDICES:
        append('hud_energy' + str(color), 1, 7, [color] * 7,
               f'BLOCKS.000 common palette index{color}')
    # Retail writes 84 bytes/row/plane from a source with pitch320; the last
    # sixteen pixels intentionally read the beginning of the following row.
    append('panel', 336, 32,
           (raw[(y * 320) + x] for y in range(32) for x in range(336)),
           'PANEL.000 rows0..31 pitch320 physical336')
    for symbol in range(HUD_NATIVE_CACHE_TEXT_COUNT):
        append('hud_cache_text' + str(symbol), 8, 8,
               (raw[((40 + y) * 320) + (symbol * 8) + x]
                for y in range(8) for x in range(8)),
               f'PANEL.000 rows40..47 cache symbol{symbol}')
    for symbol, (width, height, pixels, _) in enumerate(glyphs):
        append('hud_tally' + str(symbol), width, height, pixels,
               f'FONTS.000 glyph{symbol}', key=254)
    if len(members) != HUD_NATIVE_MEMBER_COUNT:
        raise ValueError('native HUD directory count')
    return members


def _encode_panel(pixels, width, height):
    """Encode opaque native-numeric LOW/HIGH quads; pixel0 is bits0..3."""
    if (width, height, len(pixels)) != (336, 32, 10752):
        raise ValueError('QPN3 PANEL source geometry')
    rows = []
    for y in range(height):
        row = []
        for x in range(0, width, 4):
            quad = pixels[y * width + x:y * width + x + 4]
            low = sum((value & 15) << (j * 4) for j, value in enumerate(quad))
            high = sum((value >> 4) << (j * 4) for j, value in enumerate(quad))
            row.append((low << 16) | high)
        rows.append(row)
    counts = Counter(pair for row in rows for pair in row)
    dictionary = sorted(counts, key=lambda pair: (-counts[pair], pair))
    identifiers = {pair: index for index, pair in enumerate(dictionary)}
    offsets = []
    mapping = bytearray()
    for row in rows:
        offsets.append(len(mapping))
        for pair in row:
            index = identifiers[pair]
            if index < 128:
                mapping.append(index)
            else:
                mapping.extend((128 | (index >> 8), index & 255))
    panel = bytearray(struct.pack('>4sHHHHI', b'QPN3', width, height,
                                 len(dictionary), len(rows), len(mapping)))
    panel.extend(struct.pack('>%dI' % len(dictionary), *dictionary))
    panel.extend(struct.pack('>32H', *offsets))
    panel.extend(mapping)
    panel.extend(bytes((-len(panel)) & 3))
    return bytes(panel)


def _build_hud_bank(members):
    glyphs = {
        index if index < HUD_NATIVE_PANEL_INDEX else index - 1:
        encode_indexed_member(pixels, width, height, key)
        for index, (_, width, height, pixels, _, key) in enumerate(members)
        if index != HUD_NATIVE_PANEL_INDEX
    }
    glyph_bank = encode_indexed_bank(glyphs, magic=b'GDB3',
                                    member_count=HUD_NATIVE_MEMBER_COUNT - 1,
                                    capacity=HUD_BANK_CAPACITY)
    _, width, height, pixels, _, key = members[HUD_NATIVE_PANEL_INDEX]
    if key is not None:
        raise ValueError('QPN3 PANEL must be opaque')
    panel = _encode_panel(pixels, width, height)
    panel_offset = (32 + len(glyph_bank) + 3) & ~3
    header = struct.pack('>4sHH6I', b'HDB3', HUD_NATIVE_MEMBER_COUNT,
                         HUD_NATIVE_PANEL_INDEX, 32, len(glyph_bank),
                         panel_offset, len(panel), 0, 0)
    bank = header + glyph_bank + bytes(panel_offset - 32 - len(glyph_bank)) + panel
    if len(bank) > HUD_BANK_CAPACITY:
        raise ValueError('HDB3 exceeds its unchanged resident owner')
    return bank


def build_hud_bank():
    """Encode119 genuine C6 glyphs and the sole opaque QPN3 PANEL."""
    return _build_hud_bank(_native_hud_members())


def _hud_outputs():
    """Preflight both runtime payload and complete typed original-ID metadata."""
    from runtime_assets import validate_hud
    members = _native_hud_members()
    bank = _build_hud_bank(members)
    validate_hud(bank)
    mapping = []
    for index, (name, width, height, _, source, _) in enumerate(members):
        entry = {'id': index, 'name': name, 'source': source,
                 'width': width, 'height': height,
                 'kind': 'panel' if index == HUD_NATIVE_PANEL_INDEX else 'glyph'}
        if index != HUD_NATIVE_PANEL_INDEX:
            entry['ordinal'] = index if index < HUD_NATIVE_PANEL_INDEX else index - 1
        mapping.append(entry)
    metadata = {'format': 'HDB3', 'required': True, 'bytes': len(bank),
                'owner_bytes': HUD_BANK_CAPACITY,
                'owner_growth_bytes': 0,
                'glyph_format': 'GDB3', 'glyph_count': HUD_NATIVE_MEMBER_COUNT - 1,
                'panel_format': 'QPN3', 'panel_id': HUD_NATIVE_PANEL_INDEX,
                'hix_format': 'HIX2', 'hix_bytes': HUD_NATIVE_SOURCE_BYTES,
                'members': mapping}
    return {'hud.bin': bank, 'hud.json': json.dumps(metadata, indent=1).encode('utf-8')}


def _publish(outputs):
    """Preflight payloads and refresh any existing hashed production records."""
    output = Path(OUT)
    output.mkdir(parents=True, exist_ok=True)
    manifest_path = output / 'manifest.json'
    manifest_payload = None
    if manifest_path.exists() or manifest_path.is_symlink():
        if manifest_path.is_symlink() or not manifest_path.is_file():
            raise ValueError('HUD production manifest must be a regular file')
        manifest = json.loads(manifest_path.read_text())
        if not isinstance(manifest, dict):
            raise ValueError('HUD production manifest must be an entry dictionary')
        changed = False
        for name, payload in outputs.items():
            if name not in manifest or isinstance(manifest[name], str):
                continue
            record = manifest[name]
            if not isinstance(record, dict):
                raise ValueError('Invalid HUD production manifest record: ' + name)
            if 'bytes' in record and (type(record['bytes']) is not int or record['bytes'] < 0):
                raise ValueError('Invalid HUD production byte count: ' + name)
            if 'sha256' in record and (not isinstance(record['sha256'], str) or
                                       len(record['sha256']) != 64 or
                                       any(char not in '0123456789abcdef' for char in record['sha256'])):
                raise ValueError('Invalid HUD production SHA256: ' + name)
            if 'bytes' in record or 'sha256' in record:
                record['bytes'] = len(payload)
                record['sha256'] = hashlib.sha256(payload).hexdigest()
                changed = True
        if changed:
            manifest_payload = json.dumps(manifest, indent=1).encode('utf-8')
    with tempfile.TemporaryDirectory(prefix='.jazz-hud-', dir=output) as temporary:
        temporary = Path(temporary)
        for name, payload in outputs.items():
            (temporary / name).write_bytes(payload)
        if manifest_payload is not None:
            (temporary / 'manifest.json').write_bytes(manifest_payload)
        for name in outputs:
            os.replace(temporary / name, output / name)
        if manifest_payload is not None:
            os.replace(temporary / 'manifest.json', manifest_path)


def convert_hud():
    """Publish HDB3, typed metadata and any existing hashed manifest records."""
    outputs = _hud_outputs()
    _publish(outputs)
    print(f'{HUD_NATIVE_MEMBER_COUNT} full-index HUD identities '
          f'in hud.bin ({len(outputs["hud.bin"])} bytes)')


def build_native_hud():
    """Encode full original index bytes; only original FONTS key254 becomes128."""
    members = _native_hud_members()
    stream_offset = HUD_NATIVE_HEADER_BYTES + (len(members) * HUD_NATIVE_DIRECTORY_BYTES)
    bank = bytearray(stream_offset)
    struct.pack_into('>4sIHHI', bank, 0, b'HIX2', 0, len(members), 0, stream_offset)
    for index, (_, width, height, pixels, _, key) in enumerate(members):
        bank.extend(b'\0' * ((-len(bank)) & 3))
        offset = len(bank)
        bank.extend(0x80 if value == key else value for value in pixels)
        struct.pack_into('>IHHI', bank,
                         HUD_NATIVE_HEADER_BYTES + (index * HUD_NATIVE_DIRECTORY_BYTES),
                         offset, width, height, len(pixels))
    if len(bank) != HUD_NATIVE_SOURCE_BYTES:
        raise ValueError('native HUD original source extent')
    struct.pack_into('>I', bank, 4, len(bank))
    return bytes(bank)


def convert_native_hud():
    """Publish HIX2 and refresh its existing hashed production record."""
    bank = build_native_hud()
    _publish({'native_hud.bin': bank})
    print(f'{HUD_NATIVE_MEMBER_COUNT} native HUD index planes '
          f'in native_hud.bin ({len(bank)} bytes)')


def main(argv=None):
    global ORIG, OUT
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument('--native-hud-only', action='store_true',
                       help='write HIX2 native_hud.bin and refresh its existing manifest record')
    modes.add_argument('--hud-only', action='store_true',
                       help='write HDB3 hud.bin/typed hud.json and refresh existing manifest records')
    parser.add_argument('--original', help='original Jazz source directory')
    parser.add_argument('--output', help='destination directory (created if absent)')
    arguments = parser.parse_args(argv)
    if arguments.original is not None:
        ORIG = arguments.original
    if arguments.output is not None:
        OUT = arguments.output
    retail.require(ORIG)
    if arguments.native_hud_only:
        convert_native_hud()
    elif arguments.hud_only:
        convert_hud()
    else:
        outputs = _hud_outputs()
        outputs['native_hud.bin'] = build_native_hud()
        _publish(outputs)
        print(f'{HUD_NATIVE_MEMBER_COUNT} full-index HUD identities and HIX2 published')


if __name__ == '__main__':
    main()
