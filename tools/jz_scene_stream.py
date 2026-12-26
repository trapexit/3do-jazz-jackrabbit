#!/usr/bin/env python3
"""ANM5 source-canvas deltas in sector-aligned, independently seekable windows.

The palette stores the original 256 RGB6 DAC entries in source order. Pixels
use the first source index for each distinct RGB6 triple, not the first index
with the same RGB555 value. Each record has up to eight disjoint coded6 layers
with record-local PLUTs containing at most 32 of those canonical indices.
"""

import struct
import zlib

from jz_palette import encode_coded6_layer


WIDTH = 320
HEIGHT = 200
PIXELS = WIDTH * HEIGHT
PALETTE_COLORS = 256
SECTOR_BYTES = 2048
WINDOW_BYTES = 224 * 1024
MAX_HEADER_BYTES = 64 * 1024

_HEADER = struct.Struct('>4s4I')
_WINDOW = struct.Struct('>3I')
_GROUP = struct.Struct('>3I')
_WORD = struct.Struct('>I')
_DIRECTORY = _HEADER.size + PALETTE_COLORS * 3
_EMPTY_RECORD = bytes(_WORD.size)


def _palette_colors(palette):
    colors = tuple(tuple(color) for color in palette)
    if len(colors) != PALETTE_COLORS or any(
            len(color) != 3 or any(not isinstance(channel, int) or
                                   not 0 <= channel <= 255 for channel in color)
            for color in colors):
        raise ValueError('ANM5 requires exactly 256 RGB8 palette colors')
    return colors


def _frame_colors(frame):
    if frame.mode != 'RGB' or frame.size != (WIDTH, HEIGHT):
        raise ValueError('ANM5 requires final composited 320x200 RGB frames')
    return frame.getdata()


def frame_rgb555_crcs(frames, palette):
    """Reference pixels from the composited source, not from frame packets."""
    colors = frozenset(_palette_colors(palette))
    result = []
    for frame in frames:
        pixels = bytearray()
        for position, color in enumerate(_frame_colors(frame)):
            if color not in colors:
                raise ValueError('ANM5 nonpalette RGB %r at pixel %d' % (color, position))
            red, green, blue = (channel // 8 for channel in color)
            pixels.extend(struct.pack('>H', (red << 10) | (green << 5) | blue))
        result.append(zlib.crc32(pixels))
    return result


def _align(size, alignment):
    return (size + alignment - 1) & -alignment


def _first_indices(palette):
    indices = {}
    for index, value in enumerate(palette):
        indices.setdefault(value, index)
    return indices


def _encode_record(current, previous):
    if current == previous:
        return _EMPTY_RECORD

    points = [[] for _ in range(PALETTE_COLORS)]
    if previous is None:
        for position, index in enumerate(current):
            points[index].append(position)
    else:
        for position, (index, old) in enumerate(zip(current, previous)):
            if index != old:
                points[index].append(position)

    used = [index for index, positions in enumerate(points) if positions]
    record = bytearray(_WORD.pack((len(used) + 31) // 32))
    for start in range(0, len(used), 32):
        group = used[start:start + 32]
        left, top, right, bottom = WIDTH, HEIGHT, -1, -1
        for index in group:
            for position in points[index]:
                y, x = divmod(position, WIDTH)
                left, top = min(left, x), min(top, y)
                right, bottom = max(right, x), max(bottom, y)
        width, height = right - left + 1, bottom - top + 1

        layer = [256] * (width * height)
        for local, index in enumerate(group):
            for position in points[index]:
                y, x = divmod(position, WIDTH)
                layer[(y - top) * width + x - left] = local
        pdat = memoryview(encode_coded6_layer(layer, width, height))[88:]
        record.extend(_GROUP.pack((left << 16) | (top << 8) | len(group),
                                  (width << 16) | height, len(pdat)))
        record.extend(group)
        record.extend(bytes((-len(group)) % 4))
        record.extend(pdat)
    return record


def encode_stream(frames, palette):
    """Encode final 320x200 RGB frames with their 256-entry RGB8 source palette."""
    return _encode_stream(frames, palette, WINDOW_BYTES)


def _encode_stream(frames, palette, window_bytes):
    """Use the same wire format with a smaller used-byte limit for host fixtures."""
    if not 4 <= window_bytes <= WINDOW_BYTES:
        raise ValueError('ANM5 invalid window byte limit')
    colors = _palette_colors(palette)
    rgb6 = tuple(tuple(channel >> 2 for channel in color) for color in colors)
    first = _first_indices(rgb6)
    indices = {color: first[value] for color, value in zip(colors, rgb6)}
    body = bytearray()
    windows = []
    offsets = []
    window_first = window_start = 0
    previous = previous_full = None

    for ordinal, frame in enumerate(frames):
        if _DIRECTORY + (len(windows) + 1) * _WINDOW.size + (ordinal + 1) * 4 > MAX_HEADER_BYTES:
            raise ValueError('ANM5 directory exceeds resident header capacity')
        try:
            current = bytes(indices[color] for color in _frame_colors(frame))
        except KeyError as error:
            raise ValueError('ANM5 frame %d contains nonpalette RGB %r' %
                             (ordinal, error.args[0])) from error
        record = _encode_record(current, previous)
        used = len(body) - window_start
        if used + len(record) > window_bytes:
            if used == 0:
                raise ValueError('ANM5 frame 0 exceeds window capacity')
            windows.append((window_first, window_start, used))
            body.extend(bytes(_align(used, SECTOR_BYTES) - used))
            window_first, window_start = ordinal, len(body)
            checkpoint = previous_full
            if checkpoint is None:
                checkpoint = _encode_record(previous, None)
            used = len(checkpoint)
            if used + len(record) > window_bytes:
                raise ValueError('ANM5 checkpoint and frame %d exceed window capacity' % ordinal)
            body.extend(checkpoint)

        offsets.append(used)
        body.extend(record)
        if previous is None:
            previous_full = record
        elif len(record) != _WORD.size:
            previous_full = None
        previous = current

    if not offsets:
        raise ValueError('ANM5 requires at least one frame')
    used = len(body) - window_start
    windows.append((window_first, window_start, used))
    body.extend(bytes(_align(used, SECTOR_BYTES) - used))
    header_bytes = _align(_DIRECTORY + len(windows) * _WINDOW.size + len(offsets) * 4,
                          SECTOR_BYTES)
    if header_bytes > MAX_HEADER_BYTES:
        raise ValueError('ANM5 directory exceeds resident header capacity')
    total = header_bytes + len(body)
    if total > 0xffffffff:
        raise ValueError('ANM5 total file size exceeds wire capacity')
    header = bytearray(header_bytes)
    _HEADER.pack_into(header, 0, b'ANM5', len(offsets), total, len(windows), header_bytes)
    header[_HEADER.size:_DIRECTORY] = bytes(channel for color in rgb6 for channel in color)
    cursor = _DIRECTORY
    for first, start, used in windows:
        _WINDOW.pack_into(header, cursor, first, header_bytes + start, used)
        cursor += _WINDOW.size
    struct.pack_into('>%dI' % len(offsets), header, cursor, *offsets)
    return bytes(header) + body


def _read_header(data):
    if len(data) < SECTOR_BYTES:
        raise ValueError('ANM5 truncated header')
    magic, count, total, window_count, header_bytes = _HEADER.unpack_from(data)
    if magic != b'ANM5' or total != len(data):
        raise ValueError('ANM5 invalid magic or total_bytes')
    directory_end = _DIRECTORY + window_count * _WINDOW.size + count * _WORD.size
    if not (0 < window_count <= count and
            header_bytes == _align(directory_end, SECTOR_BYTES) and
            header_bytes <= min(total, MAX_HEADER_BYTES)):
        raise ValueError('ANM5 invalid directory counts or header extent')
    if any(data[directory_end:header_bytes]):
        raise ValueError('ANM5 nonzero header padding')
    components = data[_HEADER.size:_DIRECTORY]
    if any(value > 63 for value in components):
        raise ValueError('ANM5 invalid RGB6 palette component')
    palette = tuple(zip(components[::3], components[1::3], components[2::3]))
    return palette, count, window_count, header_bytes


def _packed_pixels(data, width, height, stride, origin):
    """Read hardware row offsets/MSB-first packets, yielding only opaque pixels."""
    cursor = 0
    for y in range(height):
        if cursor >= len(data):
            raise ValueError('ANM5 truncated PDAT row')
        row_bytes = (data[cursor] + 2) * 4
        stop = cursor + row_bytes
        if stop > len(data):
            raise ValueError('ANM5 PDAT row offset outside layer')
        bits = int.from_bytes(data[cursor + 1:stop], 'big')
        remaining = (row_bytes - 1) * 8
        position = origin + y * stride
        x = 0
        while x < width:
            if remaining < 8:
                raise ValueError('ANM5 truncated PDAT packet header')
            remaining -= 8
            packet = (bits >> remaining) & 255
            kind, count = packet >> 6, (packet & 63) + 1
            if kind == 0:
                if packet:
                    raise ValueError('ANM5 invalid PDAT end-of-line')
                break
            if x + count > width:
                raise ValueError('ANM5 PDAT packet exceeds layer width')
            need = 6 * count if kind == 1 else 6 if kind == 3 else 0
            if need > remaining:
                raise ValueError('ANM5 truncated PDAT packet values')
            if kind == 1:
                for px in range(x, x + count):
                    remaining -= 6
                    yield position + px, (bits >> remaining) & 63
            elif kind == 3:
                remaining -= 6
                local = (bits >> remaining) & 63
                for px in range(x, x + count):
                    yield position + px, local
            x += count
        used_bytes = row_bytes - remaining // 8
        if (row_bytes != max(8, _align(used_bytes, 4)) or
                bits & ((1 << remaining) - 1)):
            raise ValueError('ANM5 invalid PDAT row padding')
        cursor = stop
    if cursor != len(data):
        raise ValueError('ANM5 trailing PDAT bytes')


def _apply_record(data, canvas, canonical, full):
    if len(data) < _WORD.size:
        raise ValueError('ANM5 truncated record')
    groups, = _WORD.unpack_from(data)
    if groups > 8 or (full and not groups):
        raise ValueError('ANM5 invalid record group count')
    cursor = _WORD.size
    covered = bytearray(PIXELS) if groups else None
    assigned = set()
    written = 0
    for _ in range(groups):
        if cursor + _GROUP.size > len(data):
            raise ValueError('ANM5 truncated group metadata')
        geometry, dimensions, pdat_bytes = _GROUP.unpack_from(data, cursor)
        cursor += _GROUP.size
        x, y, count = geometry >> 16, geometry >> 8 & 255, geometry & 255
        width, height = dimensions >> 16, dimensions & 65535
        if not (0 < count <= 32 and width and height and x + width <= WIDTH and
                y + height <= HEIGHT):
            raise ValueError('ANM5 invalid group palette size or canvas geometry')
        pdat_start = cursor + _align(count, 4)
        stop = pdat_start + pdat_bytes
        if pdat_bytes % 4 or pdat_bytes < 8 * height or stop > len(data):
            raise ValueError('ANM5 invalid PDAT length')
        slots = data[cursor:cursor + count]
        if any(data[cursor + count:pdat_start]):
            raise ValueError('ANM5 nonzero group palette padding')
        for index in slots:
            if index not in canonical or index in assigned:
                raise ValueError('ANM5 noncanonical or overlapping group palette index')
            assigned.add(index)
        used = 0
        for position, local in _packed_pixels(data[pdat_start:stop], width, height,
                                             WIDTH, y * WIDTH + x):
            if local >= count:
                raise ValueError('ANM5 PDAT value outside group palette')
            if covered[position]:
                raise ValueError('ANM5 overlapping opaque patches')
            index = slots[local]
            if not full and canvas[position] == index:
                raise ValueError('ANM5 delta writes an unchanged pixel')
            covered[position] = 1
            canvas[position] = index
            used |= 1 << local
            written += 1
        if used != (1 << count) - 1:
            raise ValueError('ANM5 unused group palette index')
        cursor = stop
    if cursor != len(data):
        raise ValueError('ANM5 trailing record bytes')
    if full and written != PIXELS:
        raise ValueError('ANM5 incomplete full canvas')


def _replay(data, palette, count, window_count, header_bytes):
    canonical = frozenset(_first_indices(palette).values())
    table = _DIRECTORY + window_count * _WINDOW.size
    file_end = header_bytes
    canvas = bytearray(PIXELS)
    for window in range(window_count):
        entry = _DIRECTORY + window * _WINDOW.size
        first, start, used = _WINDOW.unpack_from(data, entry)
        after = _WORD.unpack_from(data, entry + _WINDOW.size)[0] if window + 1 < window_count else count
        if not (first < after <= count and (window != 0 or first == 0)):
            raise ValueError('ANM5 invalid first source ordinal')
        end = start + used
        disk_end = start + _align(used, SECTOR_BYTES)
        if (start != file_end or not 4 <= used <= WINDOW_BYTES or used % 4 or
                disk_end > len(data)):
            raise ValueError('ANM5 invalid window extent')
        if any(data[end:disk_end]):
            raise ValueError('ANM5 nonzero window padding')
        file_end = disk_end

        cursor = _WORD.unpack_from(data, table + first * _WORD.size)[0]
        if not window:
            if cursor:
                raise ValueError('ANM5 initial frame does not start the first window')
        else:
            if not 0 < cursor < used or cursor % 4:
                raise ValueError('ANM5 invalid checkpoint extent')
            checkpoint = bytearray(PIXELS)
            _apply_record(data[start:start + cursor], checkpoint, canonical, full=True)
            if checkpoint != canvas:
                raise ValueError('ANM5 seek checkpoint differs from the previous source frame')
            canvas = checkpoint

        for ordinal in range(first, after):
            stop = (_WORD.unpack_from(data, table + (ordinal + 1) * _WORD.size)[0]
                    if ordinal + 1 < after else used)
            if not cursor < stop <= used or stop % 4:
                raise ValueError('ANM5 invalid frame record extent')
            _apply_record(data[start + cursor:start + stop], canvas, canonical, full=ordinal == 0)
            yield canvas
            cursor = stop
    if file_end != len(data):
        raise ValueError('ANM5 trailing file bytes')


def _rgb555_tables(palette, gain):
    words = tuple(((r * gain >> 9) << 10) | ((g * gain >> 9) << 5) | (b * gain >> 9)
                  for r, g, b in palette)
    return bytes(word >> 8 for word in words), bytes(word & 255 for word in words)


def _render(canvas, pixels, high, low):
    pixels[::2] = canvas.translate(high)
    pixels[1::2] = canvas.translate(low)
    return bytes(pixels)


def decode_stream(data, gain=256):
    """Validate and return source-ordered BE RGB555 frames at integer gain 0..256."""
    if not isinstance(gain, int) or not 0 <= gain <= 256:
        raise ValueError('ANM5 invalid source gain')
    data = memoryview(data)
    palette, *layout = _read_header(data)
    tables = _rgb555_tables(palette, gain)
    pixels = bytearray(PIXELS * 2)
    return [_render(canvas, pixels, *tables) for canvas in _replay(data, palette, *layout)]


def validate_stream(data, expected_frames=None):
    """Validate the complete stream including seek canvases, returning its frame count.

    Optionally compare a frame count or an iterable of final RGB frames (exact
    RGB6 identity) or BE RGB555 frames (gain 256). RGB8 low bits are not stored.
    """
    data = memoryview(data)
    palette, count, window_count, header_bytes = _read_header(data)
    frames = _replay(data, palette, count, window_count, header_bytes)
    if isinstance(expected_frames, int):
        if count != expected_frames:
            raise ValueError('ANM5 frame count differs from expected count')
        expected_frames = None
    if expected_frames is None:
        for _ in frames:
            pass
        return count

    expected = iter(expected_frames)
    absent = object()
    indices = _first_indices(palette)
    tables = _rgb555_tables(palette, 256)
    pixels = None
    for ordinal, canvas in enumerate(frames):
        frame = next(expected, absent)
        if frame is absent:
            raise ValueError('ANM5 frame count exceeds expected sequence')
        if isinstance(frame, (bytes, bytearray, memoryview)):
            if pixels is None:
                pixels = bytearray(PIXELS * 2)
            matches = _render(canvas, pixels, *tables) == frame
        else:
            try:
                reference = bytes(indices[(r >> 2, g >> 2, b >> 2)]
                                  for r, g, b in _frame_colors(frame))
            except KeyError as error:
                raise ValueError('ANM5 expected frame %d contains absent RGB6 %r' %
                                 (ordinal, error.args[0])) from error
            matches = canvas == reference
        if not matches:
            raise ValueError('ANM5 frame %d differs from expected canvas' % ordinal)
    if next(expected, absent) is not absent:
        raise ValueError('ANM5 frame count is below expected sequence')
    return count
