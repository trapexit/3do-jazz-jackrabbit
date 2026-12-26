#!/usr/bin/env python3
"""Convert JJ1 bonus-stage data into 3DO runtime assets.

Sources (orig/Jazz):
  BONUS.000     sprite bank (91 records, planar boundary at record 51)
  BONUSY.000 / BONUS2-6.000 / CDBONUS1-3.000: background, palette, tiles
  BONUSMAP.NNN  one pseudo-3D bonus level per file (30 on disc)

BONUSMAP layout (reverse-engineered):
  90    pascal tileset base name (9-byte field)
  98    10 bytes editor leftover
  108   pascal LBM reference (fixed 12)
  120   1 byte + pascal music name (fixed 12 -> 134)
  134   32 animation records x 64 bytes
  2182  32 animation names x 16 bytes
  2694  sized-RLE tile grid 256x256 (u16le size, may be short by the
        end-marker literal)
  ...   sized-RLE event properties 256
  ...   sized-RLE event map 256x256
  ...   16 u16le sound rates + 16 x 8-char sound names
  ...   u16 0xFFFF marker, u16 endTime (s), u16 gems, u16 startX,
        u16 startY

Emits (takeme/Jazz/Bonus/SET):
  dac.bin          background layer count and original 768 RGB6 components
  tiles.btb        BTB1 header, 60 x 1024 tile pixels, 60 x 64 solidity masks
  bgN.cel          disjoint coded6 horizon layers, PLUT slots name DOS indices
Shared Bonus/sNNN.cel files retain the planar actors and native font records.
Bonus/masked.bin is an SBK2 bank of every masked BONUS.000 record as disjoint
coded6 layers on aligned live DAC groups; native history keeps the BNH1 planes.
Also emits Bonus/sky.bin (retail NE segment 3:376d indices), Bonus/manifest.json,
and the unchanged BND2 bonusdata.bin map format.
"""

import hashlib
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from jz_palette import encode_coded6_layer, encode_indexed_bank, encode_indexed_member
import jj1fmt as J
import retail
from jz_convert import OUT
from celpack import decode_packed

BASE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ORIG = os.path.join(BASE, 'orig', 'Jazz')

BLW = BLH = 256
BANIMS = 32
BEVENTS = 16
NMAPS = 30
FONT_BASE = 51
FONT_COUNT = 40
SKY_ROWS = 96
TILESETS = ('BONUSY', 'BONUS2', 'BONUS3', 'BONUS4', 'BONUS5',
            'BONUS6', 'CDBONUS1', 'CDBONUS2', 'CDBONUS3', 'CDBONUS1')
TILE_BYTES = 60 * 1024
MASK_BYTES = 60 * 64
TILE_HEADER_BYTES = 64
MASK_OFFSET = TILE_HEADER_BYTES + TILE_BYTES
TILE_BUNDLE_BYTES = MASK_OFFSET + MASK_BYTES
TILE_OWNER_BYTES = 64 * 1024
# Magic/version/total/member count; each member is type/offset/size/alignment.
# The final four words are reserved zero; all metadata is native target endian.
TILE_HEADER = struct.pack('>16I', 0x42544231, 1, TILE_BUNDLE_BYTES, 2,
                          0x54494c45, TILE_HEADER_BYTES, TILE_BYTES, 4,
                          0x4d41534b, MASK_OFFSET, MASK_BYTES, 4, 0, 0, 0, 0)

NATIVE_EXE_SHA256 = '928d2623282f7ddecb61946600dcdcc9e128beecb734233e8d38940992298078'
NATIVE_HEADER_BYTES = 64
NATIVE_RECORD_BYTES = 32
NATIVE_SPRITES = 91


def native_executable_segments():
    """Extract immutable segment bytes; never regenerate the original Q15 table."""
    path = os.path.join(ORIG, 'FILE0001.EXE')
    with open(path, 'rb') as file:
        data = file.read()
    if hashlib.sha256(data).hexdigest() != NATIVE_EXE_SHA256:
        raise ValueError(path + ': native-history executable identity mismatch')
    ne = struct.unpack_from('<I', data, 0x3c)[0]
    table = ne + struct.unpack_from('<H', data, ne + 0x22)[0]
    shift = struct.unpack_from('<H', data, ne + 0x32)[0]
    segments = []
    for number in range(12):
        sector, size = struct.unpack_from('<HH', data, table + number * 8)
        start = sector << shift
        segments.append(data[start:start + (size or 65536)])
    return segments


def encode_native_history():
    """BNH1 keeps full8-bit raw sources; LOW4/HIGH4 are runtime views only.

    The 161022-byte bank already stores one byte per original plane sample.
    Retaining its upper nibble therefore changes neither the wire nor residency:
    64 header + 2912 records + 161022 bank + 2 alignment + 2048 sine +
    168 distance + 8 poses + 240 parameters + 448 sky = 166912 logical bytes,
    167936 CD bytes, within the existing 180224-byte metadata reservation.
    """
    with open(os.path.join(ORIG, 'BONUS.000'), 'rb') as file:
        bank = file.read()
    if struct.unpack_from('<HH', bank) != (NATIVE_SPRITES, FONT_BASE):
        raise ValueError('native history requires original 91/51 BONUS.000')
    records = []
    cursor = 4
    cache = 0xa900
    for slot in range(NATIVE_SPRITES):
        width, height, count, mask_bytes = struct.unpack_from('<4H', bank, cursor)
        mask = cursor + 8
        planes = mask
        address = 0
        kind = 0
        if width:
            if count == 0xffff:
                kind = 2
                cursor = mask + mask_bytes
            elif slot >= FONT_BASE:
                kind = 3
                cursor = mask + count * 4
            else:
                kind = 1
                address = cache
                cache += count
                planes += mask_bytes
                cursor = planes + count * 4
        else:
            cursor = mask
        records.append((width, height, count, mask_bytes, mask, planes, address, kind))
    if cursor != len(bank) or cache != 0xfe40:
        raise ValueError('native BONUS.000 raw extent/cache mismatch')
    segments = native_executable_segments()
    sine = struct.pack('>1024h', *struct.unpack_from('<1024h', segments[10], 0xaf0))
    distance = struct.pack('>84H', *(66736 // (446 - 5 * row) for row in range(84)))
    poses = segments[10][0x198:0x1a0]
    record_offset = NATIVE_HEADER_BYTES
    bank_offset = record_offset + NATIVE_SPRITES * NATIVE_RECORD_BYTES
    sine_offset = (bank_offset + len(bank) + 3) & ~3
    distance_offset = sine_offset + len(sine)
    pose_offset = distance_offset + len(distance)
    params_offset = (pose_offset + len(poses) + 3) & ~3
    params = bytearray()
    bindings = []
    for map_number in range(NMAPS):
        path = os.path.join(ORIG, f'BONUSMAP.{map_number:03d}')
        with open(path, 'rb') as file:
            raw = file.read()
        name = raw[91:91 + raw[90]].decode('ascii')
        if name != TILESETS[map_number // 3]:
            raise ValueError(path + ': native map binding mismatch')
        params += struct.pack('>4H', *parse_map_raw(path)['params'])
        bindings.append({'map': map_number, 'tileset': name,
                         'source_sha256': hashlib.sha256(raw).hexdigest()})
    sky_offset = params_offset + len(params)
    # Native3916 has no lower horizon clamp: repeated walls can expose code bytes
    # immediately before the sky table, wrapping page0 writes into protected FC10.
    sky = segments[2][0x372d:0x38ed]
    total = sky_offset + len(sky)
    header = struct.pack('>16I', 0x424e4831, 1, total, NATIVE_SPRITES,
                         record_offset, bank_offset, len(bank), sine_offset,
                         distance_offset, pose_offset, params_offset, NMAPS,
                         sky_offset, 16, len(sky), 0)
    payload = bytearray(total)
    payload[:len(header)] = header
    for slot, record in enumerate(records):
        struct.pack_into('>8I', payload, record_offset + slot * NATIVE_RECORD_BYTES,
                         *record)
    payload[bank_offset:bank_offset + len(bank)] = bank
    payload[sine_offset:sine_offset + len(sine)] = sine
    payload[distance_offset:distance_offset + len(distance)] = distance
    payload[pose_offset:pose_offset + len(poses)] = poses
    payload[params_offset:sky_offset] = params
    payload[sky_offset:] = sky
    tileset_sources = {}
    for name in sorted(set(binding['tileset'] for binding in bindings)):
        with open(os.path.join(ORIG, name + '.000'), 'rb') as file:
            source = file.read()
        tileset_sources[name] = {'bytes': len(source),
                                 'sha256': hashlib.sha256(source).hexdigest()}
    manifest = {'format': 'BNH1', 'bytes': total,
                'sha256': hashlib.sha256(payload).hexdigest(),
                'executable_sha256': NATIVE_EXE_SHA256,
                'bank_sha256': hashlib.sha256(bank).hexdigest(),
                'sine_source': 'FILE0001.EXE segment11:0af0..12f0',
                'cache_source': 'segment03:03a4..0a6e',
                'negative_sky_source': 'segment03:372d..38ed (sky rows -16..95)',
                'maps': bindings,
                'source_index_bits': 8,
                'source_index_layout': 'raw bank plane bytes; BTB1 TILE bytes; raw sky bytes',
                'cd_bytes': ((total + 2047) & ~2047),
                'metadata_capacity_bytes': 176 * 1024,
                'protected_high_bytes': 3 * 1008 * 2,
                'tileset_sources': tileset_sources}
    return bytes(payload), manifest


def write_native_history():
    """Metadata-only path: no CEL, palette, BTB or BND re-encoding."""
    payload, manifest = encode_native_history()
    directory = os.path.join(OUT, 'Bonus')
    os.makedirs(directory, exist_ok=True)
    with open(os.path.join(directory, 'history.bnh'), 'wb') as file:
        file.write(payload)
    with open(os.path.join(directory, 'history-manifest.json'), 'w') as file:
        json.dump(manifest, file, indent=2, sort_keys=True)
        file.write('\n')
    _refresh_core_manifest(('Bonus/history.bnh', 'Bonus/history-manifest.json'))


class R:
    def __init__(self, d, p=0):
        self.d, self.p = d, p

    def u8(self):
        v = self.d[self.p]
        self.p += 1
        return v

    def u16(self):
        v = struct.unpack_from('<H', self.d, self.p)[0]
        self.p += 2
        return v

    def tell(self):
        return self.p

    def seek(self, p):
        self.p = p

    def eof(self):
        return self.p >= len(self.d)

    def block(self, n):
        if n < 0 or self.p + n > len(self.d):
            raise ValueError('truncated required bonus data block')
        v = self.d[self.p:self.p + n]
        self.p += n
        return v


def rle_block(d, off, length):
    """Decode one sized-RLE block (u16le size, tolerant of the
    end-marker literal counting). Returns (data, end_offset)."""
    size = struct.unpack_from('<H', d, off)[0]
    pos = off + 2
    out = bytearray(length)
    o = 0
    while o < length:
        code = d[pos]
        pos += 1
        amount = code & 0x7F
        if code & 0x80:
            out[o:o + amount] = bytes([d[pos]]) * amount
            pos += 1
            o += amount
        elif amount:
            out[o:o + amount] = d[pos:pos + amount]
            pos += amount
            o += amount
        else:
            out[o] = d[pos]
            pos += 1
            o += 1
            break
    end = off + 2 + size
    if abs(end - pos) > 2:
        end = pos
    return bytes(out), end


def read_bonus_sprite(r, planar=False):
    """Native 3:045f reader: masked compact quartets or four raw planes."""
    w, h, pixel_words, mask_len = (r.u16() for _ in range(4))
    if not w:
        if pixel_words or mask_len:
            raise ValueError('nonempty blank bonus sprite')
        return {'blank': True}
    if pixel_words == 0xFFFF:
        if mask_len != w * h:
            raise ValueError('invalid plain bonus sprite length')
        pixels = r.block(mask_len)
        return {'width': w, 'height': h, 'pixels': pixels,
                'coverage': bytes(v != 0 for v in pixels)}
    if planar:
        planes = r.block(pixel_words * 4)
        stride = pixel_words // h
        if pixel_words % h or stride * 4 < w or mask_len:
            raise ValueError('invalid planar bonus sprite')
        pixels = bytes(planes[(x & 3) * pixel_words + y * stride + (x >> 2)]
                       for y in range(h) for x in range(w))
        return {'width': w, 'height': h, 'pixels': pixels,
                'coverage': bytes(v != 0 for v in pixels)}
    width = w * 4
    if mask_len != w * h:
        raise ValueError('invalid masked bonus sprite length')
    mask = r.block(mask_len)
    planes = r.block(pixel_words * 4)
    pixels = bytearray(width * h)
    coverage = bytearray(len(pixels))
    cursor = 0
    for quartet, bits in enumerate(mask):
        if bits:
            if cursor >= pixel_words or bits > 15:
                raise ValueError('invalid compact bonus sprite mask')
            for plane in range(4):
                i = quartet * 4 + plane
                pixels[i] = planes[plane * pixel_words + cursor]
                coverage[i] = bool(bits & (1 << plane))
            cursor += 1
    if cursor != pixel_words:
        raise ValueError('unused compact bonus sprite pixels')
    return {'masked': True, 'width': width, 'height': h, 'pixels': bytes(pixels),
            'coverage': bytes(coverage)}


def find_grid_candidates(d):
    """The shipped CD format fixes the grid after animation records and names."""
    off = 134 + BANIMS * (64 + 16)
    grid, end = rle_block(d, off, BLW * BLH)
    if max(grid) <= 59 and len(set(grid)) >= 4:
        yield off

def parse_map_raw(path):
    """Validate the fixed CD-release grid/events/event-map chain and parameters."""
    with open(path, 'rb') as file:
        d = file.read()
    last_err = 'no grid candidates'
    for goff in find_grid_candidates(d):
        grid, gend = rle_block(d, goff, BLW * BLH)
        try:
            events, eend = rle_block(d, gend, BEVENTS * 16)
            emap, mend = rle_block(d, eend, BLW * BLH)
        except (IndexError, struct.error):
            continue
        params = None
        for off in range(mend, min(mend + 400, len(d) - 10)):
            if d[off] == 0xFF and d[off + 1] == 0xFF:
                end_t, items, sx, sy = struct.unpack_from('<4H', d,
                                                          off + 2)
                if 10 <= end_t <= 300 and 0 < items <= 99 \
                        and sx < BLW and sy < BLH:
                    params = (end_t, items, sx, sy)
                    break
        if params is None:
            last_err = f'grid at {goff}: no parameter marker'
            continue
        astart = goff - BANIMS * 64 - BANIMS * 16
        anims = d[astart:astart + BANIMS * 64]
        return {
            'grid': grid, 'events': events, 'emap': emap,
            'anims': anims, 'params': params,
            'grid_raw': d[goff - 2:gend],
            'emap_raw': d[eend:mend],
        }
    raise SystemExit(f'{path}: {last_err}')


def parse_bank():
    """BONUS.000 contains only sprites; native count/boundary are 91/51."""
    with open(os.path.join(ORIG, 'BONUS.000'), 'rb') as file:
        r = R(file.read())
    count, planar_start = r.u16(), r.u16()
    if (count, planar_start) != (FONT_BASE + FONT_COUNT, FONT_BASE):
        raise ValueError('retail bonus font count/base must be 91/51')
    sprites = [read_bonus_sprite(r, i >= planar_start) for i in range(count)]
    if not r.eof():
        raise ValueError('unused bonus sprite bank bytes')
    return sprites


def read_native_sky():
    """Retail 3:3916 consumes 96 equal-byte quartets at CS:376d."""
    path = os.path.join(ORIG, 'FILE0001.EXE')
    with open(path, 'rb') as file:
        data = file.read()
    ne = struct.unpack_from('<I', data, 0x3c)[0]
    if data[ne:ne + 2] != b'NE':
        raise ValueError(path + ': missing native NE header')
    table = ne + struct.unpack_from('<H', data, ne + 0x22)[0]
    shift = struct.unpack_from('<H', data, ne + 0x32)[0]
    sector, size = struct.unpack_from('<HH', data, table + 2 * 8)
    segment = data[sector << shift:(sector << shift) + (size or 65536)]
    rows = segment[0x376d:0x376d + SKY_ROWS * 4]
    if len(rows) != SKY_ROWS * 4 or any(
            rows[i:i + 4] != rows[i:i + 1] * 4 for i in range(0, len(rows), 4)):
        raise ValueError(path + ': invalid native sky quartets')
    indices = rows[::4]
    if indices != bytes(53) + bytes(range(128, 171)):
        raise ValueError(path + ': unrecognized retail sky table')
    return indices


def _refresh_core_manifest(names, retired=()):
    """Keep a pre-existing aggregate stage ledger in sync with this producer."""
    from pathlib import Path
    import tempfile

    root = Path(OUT)
    path = root / 'manifest.json'
    if not path.exists() and not path.is_symlink():
        return
    if path.is_symlink() or not path.is_file():
        raise ValueError('Bonus aggregate manifest must be a regular file')
    records = json.loads(path.read_text())
    if not isinstance(records, dict):
        raise ValueError('Bonus aggregate manifest must be an entry dictionary')
    for name in retired:
        records.pop(name, None)
    for name in names:
        asset = root / name
        with asset.open('rb') as source:
            records[name] = {'source': 'jz_bonus.py', 'required': True,
                             'bytes': asset.stat().st_size,
                             'sha256': hashlib.file_digest(source, 'sha256').hexdigest()}
    with tempfile.TemporaryDirectory(dir=root) as scratch:
        updated = Path(scratch) / 'manifest.json'
        updated.write_text(json.dumps(records, indent=1, sort_keys=True) + '\n')
        os.replace(updated, path)


def write_bonus_manifest(paths, sprites):
    manifest = {}
    for path, source in sorted(paths.items()):
        with open(path, 'rb') as file:
            payload = file.read()
        entry = {'source': source, 'required': True, 'bytes': len(payload),
                 'sha256': hashlib.sha256(payload).hexdigest()}
        name = os.path.basename(path)
        if name.startswith('s') and name.endswith('.cel'):
            record = int(name[1:4])
            entry.update(width=sprites[record]['width'],
                         height=sprites[record]['height'], sprite_record=record)
            if FONT_BASE <= record < FONT_BASE + FONT_COUNT:
                entry['font_glyph'] = record - FONT_BASE
        manifest[os.path.relpath(path, OUT)] = entry
    with open(os.path.join(OUT, 'Bonus', 'manifest.json'), 'w') as file:
        json.dump(manifest, file, indent=2, sort_keys=True)
        file.write('\n')


def parse_tileset(name):
    """Native 3:030b..038d: three sized RLE blocks, no guessed offsets."""
    with open(os.path.join(ORIG, name + '.000'), 'rb') as file:
        r = R(file.read())
    background = J.rle_decode(r, 0x4100)
    palette = J.rle_decode(r, 768)
    if len(palette) != 768 or max(palette) > 63:
        raise ValueError(name + ': invalid VGA RGB6 palette')
    tiles = J.rle_decode(r, 0xFA00)
    if not r.eof() or len(tiles) != 64000:
        raise ValueError(name + ': invalid bonus tileset length')
    # Retail 3:0329 copies the first 320 bytes of each 832-byte row to
    # offsets 512..831 for wraparound; bytes 320..511 are original art.
    if len(background) != 20 * 832:
        raise ValueError(name + ': invalid horizon extent')
    background = b''.join(background[row:row + 512]
                          for row in range(0, len(background), 832))
    return background, palette, tiles[:60 * 1024]


def tile_masks(tiles):
    """Preserve the original indexed-pixel collision classification exactly."""
    if len(tiles) != TILE_BYTES:
        raise ValueError('invalid bonus tile payload length')
    masks = bytearray(MASK_BYTES)
    for t in range(60):
        for y in range(32):
            for x in range(32):
                if tiles[t * 1024 + y * 32 + x] & 0xF0 == 0xC0:
                    masks[t * 64 + (y >> 2) * 8 + (x >> 2)] = 1
    return bytes(masks)


def decode_tile_bundle(bundle):
    """Exact BTB1 layout is bounded, nonoverlapping and word aligned."""
    if len(bundle) != TILE_BUNDLE_BYTES or len(bundle) > TILE_OWNER_BYTES:
        raise ValueError('invalid bonus tile bundle length')
    if bundle[:TILE_HEADER_BYTES] != TILE_HEADER:
        raise ValueError('invalid bonus tile bundle header/layout')
    return bundle[TILE_HEADER_BYTES:MASK_OFFSET], bundle[MASK_OFFSET:]


def encode_tile_bundle(tiles):
    masks = tile_masks(tiles)
    bundle = TILE_HEADER + tiles + masks
    decoded_tiles, decoded_masks = decode_tile_bundle(bundle)
    if decoded_tiles != tiles or decoded_masks != masks:
        raise ValueError('bonus tile bundle round-trip mismatch')
    return bundle


def write_tile_bundle(directory, tiles):
    """Validate the final file before deleting superseded separate payloads."""
    bundle = encode_tile_bundle(tiles)
    path = os.path.join(directory, 'tiles.btb')
    with open(path, 'wb') as file:
        file.write(bundle)
    with open(path, 'rb') as file:
        if file.read() != bundle:
            raise ValueError(path + ': written bundle mismatch')
    for filename in ('tiles.bin', 'masks.bin'):
        obsolete = os.path.join(directory, filename)
        if os.path.exists(obsolete):
            os.unlink(obsolete)
    return path


def validate_tile_bundles():
    """Byte oracle for all ten episode slots and all thirty native map bindings."""
    report = []
    for slot, name in enumerate(TILESETS):
        background, palette, tiles = parse_tileset(name)
        directory = os.path.join(OUT, 'Bonus', name)
        with open(os.path.join(directory, 'tiles.btb'), 'rb') as file:
            bundled_tiles, masks = decode_tile_bundle(file.read())
        if bundled_tiles != tiles:
            raise ValueError(name + ': native tile bytes changed')
        # Independent cell-oriented oracle, not the producer's pixel scatter.
        expected = bytes(any(
            (tiles[t * 1024 + (cy * 4 + y) * 32 + cx * 4 + x] & 0xF0) == 0xC0
            for y in range(4) for x in range(4))
            for t in range(60) for cy in range(8) for cx in range(8))
        if masks != expected:
            raise ValueError(name + ': native collision bytes changed')
        with open(os.path.join(directory, 'dac.bin'), 'rb') as file:
            if file.read() != bytes([len(background_layers(background))]) + palette:
                raise ValueError(name + ': native palette bytes changed')
        for map_index in range(slot * 3, slot * 3 + 3):
            path = os.path.join(ORIG, f'BONUSMAP.{map_index:03d}')
            with open(path, 'rb') as file:
                raw = file.read()
            if raw[91:91 + raw[90]].decode('ascii') != name:
                raise ValueError(path + ': unexpected native tileset binding')
        report.append({'slot': slot, 'tileset': name,
                       'tiles_sha256': hashlib.sha256(tiles).hexdigest(),
                       'masks_sha256': hashlib.sha256(masks).hexdigest()})
    return report


def regenerate_tile_bundles():
    """Regenerate only tile bundles and their manifest entries, not other assets."""
    manifest_path = os.path.join(OUT, 'Bonus', 'manifest.json')
    with open(manifest_path) as file:
        manifest = json.load(file)
    for name in sorted(set(TILESETS)):
        _, _, tiles = parse_tileset(name)
        directory = os.path.join(OUT, 'Bonus', name)
        # Gate the first cutover against both former on-disc payloads as well.
        for filename, expected in (('tiles.bin', tiles), ('masks.bin', tile_masks(tiles))):
            old_path = os.path.join(directory, filename)
            if os.path.exists(old_path):
                with open(old_path, 'rb') as file:
                    if file.read() != expected:
                        raise ValueError(old_path + ': pre-cutover byte mismatch')
        path = write_tile_bundle(directory, tiles)
        with open(path, 'rb') as file:
            payload = file.read()
        manifest[os.path.relpath(path, OUT)] = {
            'source': name + '.000 tile pixels and collision indices',
            'required': True, 'bytes': len(payload),
            'sha256': hashlib.sha256(payload).hexdigest()}
        for filename in ('tiles.bin', 'masks.bin'):
            manifest.pop(os.path.relpath(os.path.join(directory, filename), OUT), None)
    report = validate_tile_bundles()
    with open(manifest_path, 'w') as file:
        json.dump(manifest, file, indent=2, sort_keys=True)
        file.write('\n')
    _refresh_core_manifest(['Bonus/manifest.json'] +
                           [f'Bonus/{name}/tiles.btb' for name in set(TILESETS)],
                           (f'Bonus/{name}/{old}' for name in set(TILESETS)
                            for old in ('tiles.bin', 'masks.bin')))
    return report


def background_layers(background):
    colors = sorted(set(background))
    layers = [set(colors[i:i + 32]) for i in range(0, len(colors), 32)]
    if not 1 <= len(layers) <= 2:
        raise ValueError('Bonus horizon exceeds two coded6 layers')
    return layers


def indexed_cel(pixels, coverage, width, height):
    """One coded6 CEL. Its 32 PLUT words are immutable source indices, not colors."""
    used = sorted({v for v, c in zip(pixels, coverage) if c})
    if len(pixels) != width * height or len(coverage) != len(pixels) or not 1 <= len(used) <= 32:
        raise ValueError('invalid Bonus indexed CEL shape/domain')
    if used[0] // 32 == used[-1] // 32:
        # Such CELs can borrow the corresponding aligned live DAC group directly.
        slots = list(range(used[0] & ~31, (used[0] & ~31) + 32))
    else:
        slots = used
    lookup = {value: i for i, value in enumerate(slots)}
    values = [lookup[v] if c else 256 for v, c in zip(pixels, coverage)]
    cel = encode_coded6_layer(values, width, height)
    mapping = slots + [0] * (32 - len(slots))
    decoded = [v for row in decode_packed(cel[88:], width, height, 6) for v in row]
    if any((v is not None) != bool(c) or (c and mapping[v] != p)
           for v, c, p in zip(decoded, coverage, pixels)):
        raise ValueError('Bonus coded6 coverage or source index changed')
    return cel + struct.pack('>4sII32H', b'PLUT', 76, 32, *mapping)


def encode_masked_bank(sprites):
    """SBK2 of every masked record; index0 never appears in covered pixels."""
    members = {}
    for idx, rec in enumerate(sprites):
        if not rec.get('masked'):
            continue
        pixels, coverage = rec['pixels'], rec['coverage']
        if any(c and not v for v, c in zip(pixels, coverage)):
            raise ValueError(f'masked bonus sprite {idx} covers source key index 0')
        values = [v if c else 0 for v, c in zip(pixels, coverage)]
        members[idx] = encode_indexed_member(values, rec['width'], rec['height'], 0, masked=True)
    return encode_indexed_bank(members, magic=b'SBK2')


def encode_map_data(maps):
    """BND2: BE header/count, then fixed records read directly into runtime owners."""
    out = bytearray(b'BND2' + struct.pack('>HH', len(maps), 0))
    for m in maps:
        assert len(m['grid']) == BLW * BLH
        assert len(m['emap']) == BLW * BLH
        assert len(m['events']) == BEVENTS * 16
        assert len(m['anims']) == BANIMS * 64
        out += struct.pack('>4H', *m['params'])
        out += m['grid']
        out += m['emap']
        out += m['events']
        out += m['anims']
    return bytes(out)


def main():
    retail.require(ORIG)
    write_native_history()
    os.makedirs(OUT, exist_ok=True)
    os.makedirs(os.path.join(OUT, 'Bonus'), exist_ok=True)
    paths = {}
    sky_path = os.path.join(OUT, 'Bonus', 'sky.bin')
    with open(sky_path, 'wb') as file:
        file.write(read_native_sky())
    paths[sky_path] = 'FILE0001.EXE NE segment3:376d, consumed at3:3916'
    sprites = parse_bank()
    maps = []
    used_sprites = set(range(FONT_BASE, FONT_BASE + FONT_COUNT))
    tilesets = set()
    for i in range(NMAPS):
        path = os.path.join(ORIG, f'BONUSMAP.{i:03d}')
        with open(path, 'rb') as file:
            raw = file.read()
        name = raw[91:91 + raw[90]].decode('ascii')
        expected = TILESETS[i // 3]
        if name != expected:
            raise ValueError(path + ': unexpected tileset reference ' + name)
        tilesets.add(name)
        m = parse_map_raw(path)
        maps.append(m)
        for a in range(BANIMS):
            rec = m['anims'][a * 64:(a + 1) * 64]
            if rec[6] > 57:
                raise ValueError(path + ': invalid animation frame count')
            used_sprites.update(rec[7:7 + rec[6]])
    for idx in sorted(used_sprites):
        if idx >= len(sprites) or sprites[idx].get('blank'):
            raise ValueError(f'required bonus sprite {idx} is absent')
        rec = sprites[idx]
        if rec.get('masked'):
            continue  # Bonus/masked.bin carries every masked record below.
        path = os.path.join(OUT, 'Bonus', f's{idx:03d}.cel')
        with open(path, 'wb') as file:
            file.write(indexed_cel(rec['pixels'], rec['coverage'], rec['width'], rec['height']))
        paths[path] = f'BONUS.000 indexed sprite {idx}'
    masked_path = os.path.join(OUT, 'Bonus', 'masked.bin')
    with open(masked_path, 'wb') as file:
        file.write(encode_masked_bank(sprites))
    paths[masked_path] = 'BONUS.000 masked records as coded6 DAC-group layers'
    for name in sorted(tilesets):
        background, palette, tiles = parse_tileset(name)
        directory = os.path.join(OUT, 'Bonus', name)
        os.makedirs(directory, exist_ok=True)
        layers = background_layers(background)
        palette_path = os.path.join(directory, 'dac.bin')
        with open(palette_path, 'wb') as file:
            file.write(bytes([len(layers)]) + palette)
        paths[palette_path] = name + '.000 layer count and original RGB6 DAC target'
        tile_path = write_tile_bundle(directory, tiles)
        paths[tile_path] = name + '.000 tile pixels and collision indices'
        for number, colors in enumerate(layers):
            path = os.path.join(directory, f'bg{number}.cel')
            with open(path, 'wb') as file:
                file.write(indexed_cel(background, bytes(v in colors for v in background), 512, 20))
            paths[path] = name + '.000 indexed horizon'
    out = encode_map_data(maps)
    with open(os.path.join(OUT, 'bonusdata.bin'), 'wb') as f:
        f.write(out)
    print(f'bonusdata.bin {len(out)} bytes')
    paths[os.path.join(OUT, 'bonusdata.bin')] = 'BONUSMAP.000-.029 native map records'
    write_bonus_manifest(paths, sprites)
    # Old static/incorrect bank-tail assets have no runtime consumers after cutover.
    obsolete = ['bonuspal.bin', 'bonustiles.bin', 'bonusmasks.bin', 'bonusbg.cel']
    obsolete += [f'bonuss{i:03d}.cel' for i in sorted(used_sprites)]
    for name in tilesets:
        old = ['bg.cel', 'bga.cel', 'pal.bin', 'map.bin', 'tiles.bin', 'masks.bin']
        old += [f's{i:03d}.cel' for i in range(NATIVE_SPRITES)]
        obsolete.extend(os.path.join('Bonus', name, filename) for filename in old)
    for filename in obsolete:
        path = os.path.join(OUT, filename)
        if os.path.exists(path):
            os.unlink(path)
    _refresh_core_manifest(
        [os.path.relpath(path, OUT) for path in paths] + ['Bonus/manifest.json'],
        obsolete)


if __name__ == '__main__':
    if sys.argv[1:] == ['--native-history-only']:
        write_native_history()
    elif sys.argv[1:]:
        raise SystemExit('usage: jz_bonus.py [--native-history-only]')
    else:
        main()
