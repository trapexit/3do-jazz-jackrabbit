#!/usr/bin/env python3
"""Lossless disjoint coded6 CEL layers and explicit RGB6 palette owners.

Each original index is group*32+VALUE, with every local VALUE below32.
The eight live shared PLUT32 groups retain full original palette identity.
Only source keys become transparent; quantization never affects coverage.
"""

import struct

_CCB_FLAGS = 0x47E64630


def rgb15(color):
    """Installed 3it RGB555 conversion: truncate components, high bit clear."""
    r, g, b = (component >> 3 for component in color)
    return (r << 10) | (g << 5) | b


def _row_choices(pixels, begin, width, key_index):
    """Minimum-bit coded6 partition; original index equality alone repeats."""
    end = width
    while end and pixels[begin + end - 1] == key_index:
        end -= 1
    costs = [0] * (end + 1)
    choices = [None] * end
    for x in range(end - 1, -1, -1):
        index = pixels[begin + x]
        limit = min(end, x + 64)
        best = None
        if index == key_index:
            for stop in range(x + 1, limit + 1):
                if pixels[begin + stop - 1] != key_index:
                    break
                candidate = (8 + costs[stop], -(stop - x), 2, stop)
                if best is None or candidate < best:
                    best = candidate
        else:
            repeated = True
            for stop in range(x + 1, limit + 1):
                value = pixels[begin + stop - 1]
                if value == key_index:
                    break
                repeated = repeated and value == index
                count = stop - x
                kind = 3 if repeated and count > 1 else 1
                size = 14 if kind == 3 else 8 + count * 6
                candidate = (size + costs[stop], -count, kind, stop)
                if best is None or candidate < best:
                    best = candidate
        costs[x] = best[0]
        choices[x] = (best[2], best[3])
    return end, choices


def _write_bits(out, bit, value, count):
    """Append count MSB-first bits, including unaligned packet headers."""
    for shift in range(count - 1, -1, -1):
        if bit // 8 == len(out):
            out.append(0)
        out[bit // 8] |= ((value >> shift) & 1) << (7 - bit % 8)
        bit += 1
    return bit


def encode_coded6_layer(pixels, width, height):
    """Encode one source group;256 is transparent and never a VALUE."""
    pdat = bytearray()
    for y in range(height):
        begin = y * width
        end, choices = _row_choices(pixels, begin, width, 256)
        row = bytearray((0,))
        bit = 8
        x = 0
        while x < end:
            kind, stop = choices[x]
            bit = _write_bits(row, bit, (kind << 6) | (stop - x - 1), 8)
            if kind != 2:
                for pos in range(x, x + 1 if kind == 3 else stop):
                    bit = _write_bits(row, bit, pixels[begin + pos] & 31, 6)
            x = stop
        if end < width:
            bit = _write_bits(row, bit, 0, 8)
        row_bytes = max(8, (len(row) + 3) & ~3)
        if row_bytes > 1028:
            raise ValueError('coded6 packed row exceeds hardware8-bit word offset')
        row.extend(bytes(row_bytes - len(row)))
        row[0] = row_bytes // 4 - 2
        pdat.extend(row)
    pre0 = ((height - 1) << 6) | 4
    pre1 = (max(0, (width * 6 + 31) // 32 - 2) << 16) | 0x1000 | (width - 1)
    header = struct.pack('>4s19I', b'CCB ', 80, 0, _CCB_FLAGS,
                         0, 0, 0, 0, 0, 1 << 20, 0, 0, 1 << 16, 0, 0,
                         0x1F001F00, pre0, pre1, width, height)
    return header + b'PDAT' + struct.pack('>I', len(pdat) + 8) + pdat


def encode_indexed_member(pixels, width, height, key_index, masked=False):
    """Encode full-index art as0..8 disjoint shared-PLUT coded6 layers."""
    if not (1 <= width <= 2048 and 1 <= height <= 1024):
        raise ValueError('indexed member geometry exceeds CEL preamble fields')
    if len(pixels) != width * height or any(not 0 <= value < 256 for value in pixels):
        raise ValueError('indexed member pixels do not match geometry or source domain')
    if key_index is not None and not 0 <= key_index < 256:
        raise ValueError('indexed member source key is not a palette index')
    groups = sorted({value >> 5 for value in pixels if value != key_index})
    layers = []
    for group in groups:
        values = [value if value != key_index and value >> 5 == group else 256
                  for value in pixels]
        layers.append((group, encode_coded6_layer(values, width, height)))
    out = bytearray(struct.pack('>4H', width, height, len(layers), int(bool(masked))))
    out.extend(bytes(12 * len(layers)))
    for layer, (group, payload) in enumerate(layers):
        struct.pack_into('>HHII', out, 8 + layer * 12, group, 0, len(out), len(payload))
        out.extend(payload)
    return bytes(out)


def encode_indexed_bank(members, magic=b'TBK2', member_count=256, capacity=None, cache_owner=None):
    """Bind full-index members; SBK2 alone names the first original masked cache owner."""
    counts = {b'TBK2': 256, b'SBK2': 256, b'GDB3': 119, b'MDB2': 1}
    if (magic not in counts or member_count != counts[magic]
            or any(not 0 <= slot < member_count for slot in members)):
        raise ValueError('invalid indexed bank identity or member slot')
    if magic == b'GDB3' and set(members) != set(range(member_count)):
        raise ValueError('GDB3 requires119 genuine glyph members')
    if cache_owner is not None:
        if (magic != b'SBK2' or cache_owner not in members
                or not 0 <= cache_owner < member_count
                or len(members[cache_owner]) < 8
                or not struct.unpack_from('>H', members[cache_owner], 4)[0]
                or struct.unpack_from('>H', members[cache_owner], 6)[0] != 1):
            raise ValueError('cache owner is not a present masked SBK2 member')
    owner = 0 if cache_owner is None else cache_owner + 1
    out = bytearray(struct.pack('>4sHH', magic, member_count, owner))
    out.extend(bytes(8 * member_count))
    for slot in range(member_count):
        payload = members.get(slot)
        if payload is None:
            continue
        if not payload or len(payload) & 3:
            raise ValueError('indexed bank member is empty or unaligned')
        struct.pack_into('>II', out, 8 + slot * 8, len(out), len(payload))
        out.extend(payload)
    if capacity is not None and len(out) > capacity:
        raise ValueError('indexed bank exceeds its unchanged resident owner')
    return bytes(out)


def encode_rgb6_palette(main, sky):
    """PAL4: immutable explicit RGB6 main256 and two complete sky256 palettes."""
    if len(main) != 256 or len(sky) != 512:
        raise ValueError('PAL4 requires main256 and sky512 raw RGB6 colors')
    values = [component for color in list(main) + list(sky) for component in color]
    if any(len(color) != 3 for color in list(main) + list(sky)) or any(
            not 0 <= component <= 63 for component in values):
        raise ValueError('PAL4 component exceeds original VGA6-bit range')
    return struct.pack('>4sI4H4I', b'PAL4', 2336, 4, 256, 512, 0,
                       32, 800, 0, 0) + bytes(values)
