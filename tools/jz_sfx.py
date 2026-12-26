#!/usr/bin/env python3
"""Convert original DOS signed8 PCM for native varmono8.dsp, without resampling.

JSFX v3: all integers big-endian u32, file padded to 2048 bytes.
Header (32 bytes): magic, version, file_bytes, clip_count, clip_offset,
 binding_count, binding_offset, alignment.
Clip (32 bytes): name[12], payload_offset, payload_bytes, source_frames,
 alignment (4), encoding (8 = signed8 mono).
Binding (416 bytes): kind (0=LEVEL,1=BONUSMAP), original level/map number,
 original world (0 for bonus), reserved (0), generic_slots[4] (zero-based),
 clip_indices[32], rates_hz[32], sampler_rates_q15[32]. Generic slots are
 SFX_JUMP/PICKUP/SHOOT/HURT. FFFFFFFF means explicitly silent; FFFFFF00+n
 refers to MISSING_NAMES[n], an original name with no shipped sample payload.
Bindings are strictly increasing by (kind, number, world); identities are unique.
Original payloads are preserved byte-for-byte. Zero to three silent frames
pad each clip for quad-byte DMA alignment; source_frames marks the boundary.
The same offline conversion emits src/sfx_gen.h with the sector-rounded arena
capacity of the emitted bundle. Rebuild the executable when regenerating assets.
"""

import argparse
import hashlib
import json
import re
import struct
from pathlib import Path

import jj1fmt as J
import retail

BASE = Path(__file__).resolve().parent.parent
SECTOR_BYTES = 2048
MAX_CLIPS = 25
MAX_BINDINGS = 128
LEVEL_SLOTS = (8, 7, 1, 6)
BONUS_SLOTS = (0, 2, None, 3)
SILENT = 0xFFFFFFFF
MISSING_BASE = 0xFFFFFF00
MISSING_NAMES = ('BEGIN2', 'HARP', 'JUMP3', 'EXPLO5', 'MISSILE', 'BOMB')


def read_sounds(path, inherited=None):
    """Validate local bounds; supplemental negative offsets name inherited data."""
    data = path.read_bytes()
    if len(data) < 8 or data[:4] != b'sfx\x1a':
        raise ValueError(f'{path}: invalid sfx header')
    directory = struct.unpack_from('<I', data, len(data) - 4)[0]
    if not 4 <= directory <= len(data) - 4:
        raise ValueError(f'{path}: directory outside container')
    directory_bytes = len(data) - 4 - directory
    if not directory_bytes or directory_bytes % 18:
        raise ValueError(f'{path}: truncated sound directory')
    clips = {}
    names = set()
    ranges = []
    for pos in range(directory, len(data) - 4, 18):
        name_bytes, offset, size = struct.unpack_from('<12siH', data, pos)
        name_bytes = name_bytes.split(b'\0', 1)[0]
        if not name_bytes or not re.fullmatch(rb'[A-Z0-9_]+', name_bytes):
            raise ValueError(f'{path}: invalid sound name at {pos}')
        name = name_bytes.decode('ascii')
        if name in names or not size:
            raise ValueError(f'{path}: invalid clip {name}')
        names.add(name)
        if offset < 0:
            if inherited is None or name not in inherited:
                raise ValueError(f'{path}: unresolved inherited sound {name}')
            continue
        if not 4 <= offset <= directory or size > directory - offset:
            raise ValueError(f'{path}: {name} outside local payload')
        ranges.append((offset, offset + size))
        clips[name] = (data[offset:offset + size], offset, path.name)
    ranges.sort()
    if any(a[1] > b[0] for a, b in zip(ranges, ranges[1:])):
        raise ValueError(f'{path}: overlapping clip payloads')
    return clips


def read_bonus_sounds(path):
    # All shipped BONUSMAP files end with this fixed parameter/trailer record.
    data = path.read_bytes()
    marker = len(data) - 22
    start = marker - (16 * 9) - (16 * 2)
    if start < 0 or data[marker:marker + 2] != b'\xff\xff':
        raise ValueError(f'{path}: invalid bonus parameter boundary')
    if data[marker + 10:] != bytes(12):
        raise ValueError(f'{path}: unexpected bonus trailer')
    rates = list(struct.unpack_from('<16H', data, start))
    names = []
    for pos in range(start + 32, marker, 9):
        length = data[pos]
        if length > 8:
            raise ValueError(f'{path}: invalid Pascal sound name')
        names.append(data[pos + 1:pos + 1 + length].decode('ascii'))
    return names + [''] * 16, rates + [0] * 16


def make_binding(kind, number, world, names, rates, slots, source, manifest, clip_names):
    if len(names) != 32 or len(rates) != 32:
        raise ValueError(f'{source}: invalid sound slot count')
    indices = []
    hz = []
    q15 = []
    selected = []
    for slot, (name, rate) in enumerate(zip(names, rates)):
        if len(name) > 8:
            raise ValueError(f'{source}: invalid sound-name length')
        if not name:
            index = SILENT
            rate = 0
        elif name in clip_names:
            index = clip_names.index(name)
        elif name in MISSING_NAMES:
            index = MISSING_BASE + MISSING_NAMES.index(name)
        else:
            raise ValueError(f'{source}: unknown required sound {name}')
        if name and not 1 <= rate < 65536:
            raise ValueError(f'{source}: invalid sound rate for {name}: {rate}')
        playback = (rate * 32768 + 22050) // 44100 if rate else 0
        if playback > 65535:
            raise ValueError(f'{source}: sampler playback rate exceeds DSP range')
        indices.append(index)
        hz.append(rate)
        q15.append(playback)
        selected.append({'slot': slot, 'name': name, 'rate_hz': rate,
                         'clip_index': index, 'sampler_rate_q15': playback,
                         'optional_unavailable': MISSING_BASE <= index < SILENT})
    generic = [slot if slot is not None else SILENT for slot in slots]
    manifest.append({'source': source.name,
                     'sha256': hashlib.sha256(source.read_bytes()).hexdigest(),
                     'kind': kind, 'number': number, 'world': world,
                     'generic_slots': generic, 'original_slots': selected})
    return struct.pack('>104I', kind, number, world, 0, *generic, *indices, *hz, *q15)


def convert(original, output, manifest_path, header_path=BASE / 'src' / 'sfx_gen.h'):
    clips = read_sounds(original / 'SOUNDS.000')
    sources = []
    for source in sorted(original.glob('SOUNDS.*')):
        if source.name != 'SOUNDS.000':
            local = read_sounds(source, clips)
            if set(local) & set(clips):
                raise ValueError(f'{source}: duplicate local clip payload')
            clips.update(local)
        sources.append({'source': source.name,
                        'sha256': hashlib.sha256(source.read_bytes()).hexdigest()})
    clip_names = list(clips)
    if len(clip_names) != MAX_CLIPS:
        raise ValueError(f'expected {MAX_CLIPS} original payloads, found {len(clip_names)}')
    records = []
    bindings = []
    for path in sorted(original.glob('LEVEL*')):
        match = re.fullmatch(r'LEVEL(\d+)\.(\d{3})', path.name)
        if match is None:
            continue
        level = J.load_level(str(path))
        bindings.append(make_binding(0, int(match[1]), int(match[2]),
                                     level.sound_names, level.sound_rates,
                                     LEVEL_SLOTS, path, records, clip_names))
    for path in sorted(original.glob('BONUSMAP.*')):
        match = re.fullmatch(r'BONUSMAP\.(\d{3})', path.name)
        if match is None:
            continue
        names, rates = read_bonus_sounds(path)
        bindings.append(make_binding(1, int(match[1]), 0, names, rates,
                                     BONUS_SLOTS, path, records, clip_names))
    if not bindings or len(bindings) > MAX_BINDINGS:
        raise ValueError('empty or over-budget binding directory')
    bindings.sort(key=lambda binding: struct.unpack_from('>3I', binding))
    records.sort(key=lambda record: (record['kind'], record['number'], record['world']))
    identities = [struct.unpack_from('>3I', binding) for binding in bindings]
    if any(left == right for left, right in zip(identities, identities[1:])):
        raise ValueError('duplicate binding identity')
    clip_offset = 32
    binding_offset = clip_offset + len(clip_names) * 32
    payload_offset = binding_offset + len(bindings) * 416
    payload = bytearray()
    clip_records = bytearray()
    clip_manifest = []
    for name in clip_names:
        raw, source_offset, source_name = clips[name]
        pcm = raw + bytes((-len(raw)) % 4)
        offset = payload_offset + len(payload)
        clip_records.extend(struct.pack('>12s5I', name.encode('ascii'), offset,
                                        len(pcm), len(raw), 4, 8))
        payload.extend(pcm)
        clip_manifest.append({'name': name, 'source': source_name,
                              'source_offset': source_offset,
                              'source_frames': len(raw), 'payload_offset': offset,
                              'payload_bytes': len(pcm),
                              'signed8_sha256': hashlib.sha256(raw).hexdigest()})
    total = payload_offset + len(payload)
    total += (-total) % SECTOR_BYTES
    header = struct.pack('>8I', 0x4A534658, 3, total, len(clip_names), clip_offset,
                         len(bindings), binding_offset, 4)
    bundle = header + clip_records + b''.join(bindings) + payload
    bundle += bytes(total - len(bundle))
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(bundle)
    arena_bytes = len(bundle)
    header_path.parent.mkdir(parents=True, exist_ok=True)
    header_path.write_text(
        '// Generated by tools/jz_sfx.py -- do not edit.\n\n'
        '#pragma once\n\n'
        '// Exact sector-rounded extent of the emitted JSFX bundle.\n'
        f'#define SFX_ARENA_BYTES {arena_bytes}\n', encoding='ascii')
    manifest_path.write_text(json.dumps({
        'format': 'JSFX v3 signed8 mono; source bytes preserved, no resampling',
        'sources': sources, 'missing_names': MISSING_NAMES,
        'bundle_sha256': hashlib.sha256(bundle).hexdigest(),
        'bundle_bytes': len(bundle), 'arena_bytes': arena_bytes,
        'max_concurrent_voices': 4, 'attachment_count': 4 * MAX_CLIPS,
        'clip_records': clip_manifest, 'bindings': records}, indent=2) + '\n')
    print(f'{output}: {len(bundle)} bytes, {len(clip_names)} original clips, '
          f'{len(bindings)} original scene bindings')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--original', type=Path, default=BASE / 'orig' / 'Jazz')
    parser.add_argument('--output', type=Path, default=BASE / 'takeme' / 'Jazz' / 'sfx.bin')
    parser.add_argument('--manifest', type=Path, default=BASE / 'tools' / 'sfx_manifest.json')
    parser.add_argument('--header', type=Path, default=BASE / 'src' / 'sfx_gen.h',
                        help='generated C arena capacity (always emitted with the bundle)')
    args = parser.parse_args()
    retail.require(args.original)
    convert(args.original, args.output, args.manifest, args.header)


if __name__ == '__main__':
    main()
