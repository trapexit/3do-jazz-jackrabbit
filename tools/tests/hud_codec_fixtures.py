"""Independent QPN3 fixtures; never used by production encoders or decoders."""
import struct


def quad_panel(ids=None, dictionary=None):
    """Canonical all-opaque panel with deliberate nibble and ID boundary witnesses."""
    if dictionary is None:
        dictionary = [0x32107654]
    if ids is None:
        ids = [[0] * 84 for _ in range(32)]
    stream = bytearray()
    offsets = []
    for row in ids:
        offsets.append(len(stream))
        for code in row:
            stream.extend(bytes((code,)) if code < 128 else
                          bytes((128 | (code >> 8), code & 255)))
    result = bytearray(struct.pack('>4s4HI', b'QPN3', 336, 32, len(dictionary), 32, len(stream)))
    result.extend(struct.pack('>%dI' % len(dictionary), *dictionary))
    result.extend(struct.pack('>32H', *offsets))
    result.extend(stream)
    result.extend(bytes((-len(result)) & 3))
    return bytes(result)


def wrap_panel(bank, panel):
    """Keep all119 genuine C6 source members while replacing only the panel."""
    glyph_at, glyph_bytes = struct.unpack_from('>II', bank, 8)
    glyphs = bank[glyph_at:glyph_at + glyph_bytes]
    panel_at = (32 + len(glyphs) + 3) & ~3
    return (struct.pack('>4sHH6I', b'HDB3', 120, 42, 32, len(glyphs), panel_at,
                        len(panel), 0, 0) + glyphs + bytes(panel_at - 32 - len(glyphs)) + panel)


def malformed_hud_banks(bank):
    """Malformed external byte owners, not exceptions fabricated by test mocks."""
    def changed(data, at, fmt, value):
        result = bytearray(data)
        struct.pack_into(fmt, result, at, value)
        return bytes(result)

    for name, at, fmt, value in (
            ('obsolete HDB2', 0, '>4s', b'HDB2'),
            ('original count', 4, '>H', 119), ('panel ID', 6, '>H', 41),
            ('glyph alignment', 8, '>I', 33), ('glyph overflow', 12, '>I', 0xffffffff),
            ('panel overflow', 16, '>I', 0xfffffffc), ('panel bytes overflow', 20, '>I', 0xffffffff),
            ('reserved1', 24, '>I', 1), ('reserved2', 28, '>I', 1),
            ('glyph magic', 32, '>4s', b'HDB2'), ('glyph count', 36, '>H', 120)):
        yield name, changed(bank, at, fmt, value)
    for length in (0, 4, 31, 32, len(bank) - 1):
        yield 'wrapper truncated %d' % length, bank[:length]
    yield 'owner overflow', bank + bytes(49153 - len(bank))
    yield 'wrapper trailing bytes', bank + bytes(4)

    panel = quad_panel()
    for name, at, fmt, value in (
            ('panel magic', 0, '>4s', b'QPN2'), ('width', 4, '>H', 320),
            ('height', 6, '>H', 31), ('empty dictionary', 8, '>H', 0),
            ('dictionary too large', 8, '>H', 2689), ('row count', 10, '>H', 31),
            ('map overflow', 12, '>I', 0xffffffff), ('first offset', 20, '>H', 1),
            ('duplicate offset', 22, '>H', 0), ('descending offset', 24, '>H', 1),
            ('offset outside map', 82, '>H', 65535),
            ('too short row', 22, '>H', 83), ('too long row', 22, '>H', 85),
            ('dictionary out of range', 84, '>B', 1),
            ('noncanonical ID', 84, '>H', 0x8000),
            ('truncated two-byte ID', 167, '>B', 128)):
        yield name, wrap_panel(bank, changed(panel, at, fmt, value))
    for length in (0, 15, 19, 83, len(panel) - 1):
        yield 'panel truncated %d' % length, wrap_panel(bank, panel[:length])
    yield 'panel excess padding', wrap_panel(bank, panel + bytes(4))
    # One two-byte ID gives a genuine three-byte alignment tail; poison that tail.
    ids = [[0] * 84 for _ in range(32)]
    for code in range(1, 129):
        ids[code // 84][code % 84] = code
    padded = quad_panel(ids, list(range(129)))
    yield 'nonzero padding', wrap_panel(bank, padded[:-1] + b'\x01')
    duplicate = quad_panel([[0, 1] * 42 for _ in range(32)], [0, 0])
    yield 'duplicate dictionary pair', wrap_panel(bank, duplicate)
    reversed_tie = quad_panel([[0, 1] * 42 for _ in range(32)], [1, 0])
    yield 'numeric dictionary tie order', wrap_panel(bank, reversed_tie)
    yield 'unused dictionary pair', wrap_panel(bank, quad_panel(dictionary=[0, 1]))
    wrong_frequency = quad_panel([[0] + [1] * 83 for _ in range(32)], [0, 1])
    yield 'dictionary frequency order', wrap_panel(bank, wrong_frequency)
