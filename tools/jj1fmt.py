#!/usr/bin/env python3
"""Jazz Jackrabbit (DOS, 1994) asset format decoder.

Clean-room decoder derived from analysis of the original data files in
orig/Jazz/. All multi-byte integers are little-endian. Palettes store
6-bit VGA components. See docs/evidence/format-notes.md.
"""

import struct

# Level grid dimensions (tiles)
LW = 256
LH = 64
TILE = 32
TNUM = 60        # tiles per tileset section
TSETS = 4        # tileset sections per BLOCKS file
EVENTS = 127     # event property records
ELENGTH = 32     # bytes per event record
ANIMS = 128      # animation records
ALENGTH = 64     # bytes per animation record
PATHS = 16       # special movement paths
PATHLEN = 512    # bytes per path record
MASKBYTES = ((TNUM * TSETS + 16) << 3)
BULLETS = 32
BLENGTH = 20
SOUNDS = 32
JJ1PANIMS = 44   # u16 slots in each original player animation variant
JJ1PVARIANTS = 4
JJ1MANIMS = 4    # misc animation slots
JJ1LSOUNDS = 11  # level sound slots
JJ1LANIMS = 11   # level animation slots
SKEY = 254      # sprite transparency key (index)


class Reader:
    """Sequential little-endian reader over a bytes buffer."""

    def __init__(self, data, pos=0):
        self.d = data
        self.p = pos

    def tell(self):
        return self.p

    def seek(self, pos):
        self.p = pos

    def skip(self, n):
        self.p += n

    def eof(self):
        return self.p >= len(self.d)

    def u8(self):
        v = self.d[self.p]
        self.p += 1
        return v

    def s8(self):
        v = self.u8()
        return v - 256 if v > 127 else v

    def u16(self):
        v = struct.unpack_from('<H', self.d, self.p)[0]
        self.p += 2
        return v

    def s16(self):
        v = struct.unpack_from('<h', self.d, self.p)[0]
        self.p += 2
        return v

    def u32(self):
        v = struct.unpack_from('<I', self.d, self.p)[0]
        self.p += 4
        return v

    def block(self, n):
        b = self.d[self.p:self.p + n]
        self.p += n
        return b

    def term_string(self, maxsize=12):
        """Length-prefixed string, padded to maxsize bytes on disc."""
        n = self.u8()
        s = self.block(n)
        if maxsize > n:
            self.skip(maxsize - n)
        return s.decode('latin-1')


def rle_decode(r, length=None, sized=True):
    """Decode one JJ1 RLE block, optionally limiting/padding output to `length`.

    Without a length, retain the actual decoded extent of a sized block.
    Sized blocks begin with a u16 encoded payload byte count; the reader ends
    immediately after that compressed payload, independently of decoded size.
    Control byte: bit7 set -> repeat following byte (code & 0x7f) times.
    bits6..0 nonzero -> copy that many literal bytes. zero -> copy one
    literal byte, then end of block.
    """
    if sized:
        size = r.u16()
        start = r.tell()
    elif length is None:
        raise ValueError('unbounded RLE decoding requires a sized block')
    out = bytearray() if length is None else bytearray(length)
    pos = 0
    while length is None or pos < length:
        if length is None and r.tell() >= start + size:
            break
        code = r.u8()
        amount = code & 0x7F
        if code & 0x80:
            value = r.u8()
            n = amount if length is None else min(amount, length - pos)
            out[pos:pos + n] = bytes([value]) * n
            pos += amount
        elif amount:
            n = amount if length is None else min(amount, length - pos)
            out[pos:pos + n] = r.block(amount)[:n]
            pos += amount
        else:
            out[pos:pos + 1] = bytes((r.u8(),))
            pos += 1
            break
    if sized:
        r.seek(start + size)
    return bytes(out)


def rle_skip(r):
    """Advance past one RLE block using its leading size word."""
    size = r.u16()
    r.seek(r.tell() + size)


def unscramble(data, length=None):
    """Undo the 4-plane pixel interleave used by sprite records."""
    if length is None:
        length = len(data)
    q = length >> 2
    out = bytearray(length)
    for count in range(length):
        out[count] = data[(count >> 2) + (count & 3) * q]
    return bytes(out)


def decode_masked_pixels(r, width, height, key):
    """Read a masked sprite pixel stream (mask + key-skipped pixels).

    The mask is stored linearly (1bpp, 4 pixels per byte, LSB first)
    but the pixel bytes follow the same 4-plane interleave as plain
    sprites, so the mask has to be scrambled the same way before it
    can be paired with the stored byte order (OpenJazz
    File::loadPixels(length, key)).
    """
    length = width * height
    q = length >> 2
    maskbits = []
    mask = 0
    for count in range(length):
        if not (count & 3):
            mask = r.u8()
        maskbits.append((mask >> (count & 3)) & 1)

    stored = bytearray(length)
    for count in range(length):
        stored[(count >> 2) + (count & 3) * q] = maskbits[count]

    pixels = bytearray([key]) * length
    for count in range(length):
        if stored[count] == 1:
            v = r.u8()
            while v == key:
                v = r.u8()
            pixels[count] = v

    return unscramble(bytes(pixels), length)


def decode_plain_pixels(r, width, height):
    return unscramble(r.block(width * height), width * height)


def load_palette(r):
    """RLE-wrapped 768-byte VGA palette as list of (r,g,b) 0-255 tuples."""
    raw = rle_decode(r, 256 * 3)
    pal = []
    for i in range(256):
        c = tuple(((v << 2) | (v >> 4)) for v in raw[i * 3:i * 3 + 3])
        pal.append(c)
    return pal


def scale_palette(pal):
    """Palettes stored raw (no RLE) need the same 6-bit expansion."""
    return [tuple(((v << 2) | (v >> 4)) for v in c) for c in pal]


# ---------------------------------------------------------------- tiles ---

def load_blocks(path):
    """Decode a BLOCKS.### file: palettes + up to 240 32x32 indexed tiles.

    Returns dict with palette, sky palette, list of tile byte strings
    (row-major 32x32 indices), and per-tile transparency masks.
    """
    with open(path, 'rb') as source:
        d = source.read()
    r = Reader(d)
    palette = load_palette(r)
    sky_palette = load_palette(r)
    sky_palette_alt = load_palette(r)

    tiles = []
    masks = []
    for _ in range(TSETS):
        marker = r.block(2)
        if marker != b'ok':
            break
        for _t in range(TNUM):
            tiles.append(rle_decode(r, TILE * TILE))
        r.seek(r.tell())

    # Mask data lives in its own trailing RLE block
    # (position within file found by re-reading from a level context;
    # here we scan for it after the final tile).
    return {
        'palette': palette,
        'sky_palette': sky_palette,
        'sky_palette_alt': sky_palette_alt,
        'tiles': tiles,
    }


# --------------------------------------------------------------- sprites ---

def read_sprite_record(r):
    """Parse one sprite record sequentially from the stream.

    Layout: u16 width/4, u16 height, u16 (unused here), u16 mask offset,
    u16 pixel-section byte count >> 2. Masked sprites store a 1bpp mask
    (4 pixels per byte) followed by a pixel stream that omits bytes equal
    to the transparency key; the reader jumps to mask start + mask size +
    (stored << 2) afterwards. Unmasked sprites carry plain scrambled
    pixels and continue inline.
    """
    start = r.tell()
    width = r.u16() << 2
    height = r.u16()
    r.skip(2)
    mask_off = r.u16()
    pos = r.u16() << 2
    header_end = start + 10

    if not width:
        return {'blank': True}

    if mask_off:
        height += 1
        r.seek(header_end + mask_off)
        mask_start = r.tell()
        px = decode_masked_pixels(r, width, height, key=SKEY)
        r.seek(mask_start + (width >> 2) * height + pos)
        return {'width': width, 'height': height, 'pixels': px,
                'masked': True}

    px = decode_plain_pixels(r, width, height)
    return {'width': width, 'height': height, 'pixels': px,
            'masked': False}


def load_sprite_bank_pair(spec_path, main_path):
    """Decode the interleaved SPRITES.### + MAINCHAR.000 banks.

    Both files list the same number of sprite slots; per slot each file
    either carries a two-byte 0xFF/filler absent-marker or a sprite record.
    Slots missing from both files are blank.
    """
    with open(spec_path, 'rb') as source:
        spec = Reader(source.read())
    count = min(spec.u16(), 256)
    xs = [spec.u8() << 2 for _ in range(count)]
    ys = [spec.u8() for _ in range(count)]

    # record stream continues directly after the offset tables
    with open(main_path, 'rb') as source:
        main = Reader(source.read())
    main.seek(2)

    sprites = []
    exhausted = False
    for i in range(count):
        rec = None
        if not main.eof():
            if main.u8() != 0xFF:
                main.seek(main.tell() - 1)
                rec = read_sprite_record(main)
            else:
                main.skip(1)
        else:
            rec = None

        if not spec.eof():
            if spec.u8() != 0xFF:
                spec.seek(spec.tell() - 1)
                rec = read_sprite_record(spec)
            else:
                spec.skip(1)
        else:
            exhausted = True

        if exhausted:
            sprites.append({'rec': {'blank': True}, 'x': 0, 'y': 0,
                            'present': False})
            continue

        sprites.append({'rec': rec if rec else {'blank': True},
                        'x': xs[i], 'y': ys[i],
                        'present': rec is not None})
    return {'count': count, 'sprites': sprites}


def load_sprites(path):
    """Decode a single-bank sprite file (SPRITES.### or MAINCHAR.000)."""
    with open(path, 'rb') as source:
        d = source.read()
    r = Reader(d)
    count = min(r.u16(), 256)

    if b'.000' in path.encode() or path.endswith('MAINCHAR.000'):
        r.seek(2)
        xs = [0] * count
        ys = [0] * count
    else:
        xs = [r.u8() << 2 for _ in range(count)]
        ys = [r.u8() for _ in range(count)]
        r.seek(2)

    sprites = []
    for i in range(count):
        rec = None
        if r.u8() != 0xFF:
            r.seek(r.tell() - 1)
            rec = read_sprite_record(r)
        else:
            r.skip(1)
        sprites.append({'rec': rec, 'x': xs[i], 'y': ys[i],
                        'present': rec is not None})
        if r.eof():
            break
    return {'count': count, 'sprites': sprites}


# ----------------------------------------------------------------- level ---

class EventDef:
    __slots__ = ('difficulty', 'allowance', 'reflection', 'movement', 'anim_left',
                 'anim_right', 'magnitude', 'strength', 'modifier',
                 'points', 'bullet', 'bullet_period', 'speed',
                 'anim_speed', 'sound', 'multi_a', 'multi_b',
                 'piece_size', 'pieces', 'angle', 'anim_lfinish',
                 'anim_rfinish', 'anim_lshoot', 'anim_rshoot')


class Level:
    pass


def _cstr(field):
    """String content of a NUL-padded fixed-size field."""
    return field.split(b'\x00', 1)[0].decode('latin-1')


def load_level(path):
    """Decode a LEVEL#.### file (CD-release fixed metadata layout).

    Section order after the 39-byte prologue (each an RLE block with a
    leading size word): grid 256x64x2, transparency 256, masks 2048,
    paths 16x512, event properties 127x32, event names 127x16,
    animations 128x64, animation names 128x16. After block names and
    sound map, six fixed13-byte string slots precede start coordinates
    and the two successor bytes at metadata offsets82/83.
    """
    lv = Level()
    with open(path, 'rb') as source:
        d = source.read()
    r = Reader(d)

    assert r.block(3) == b'DD\x1a', 'bad level magic'

    r.seek(39)
    lv.grid_raw = rle_decode(r, LW * LH * 2)
    lv.tile_flags_raw = rle_decode(r, 256)  # native tile optimization flags
    lv.mask_data = rle_decode(r, MASKBYTES)
    paths_raw = rle_decode(r, PATHS * PATHLEN)
    ev_raw = rle_decode(r, EVENTS * ELENGTH)
    lv.event_properties_raw = ev_raw  # same RLE buffer, before native world postload
    rle_decode(r, EVENTS * 16)            # event names
    anim_raw = rle_decode(r, ANIMS * ALENGTH)
    rle_decode(r, ANIMS * 16)             # animation names

    lv.grid_tile = bytearray(LW * LH)
    lv.grid_event = bytearray(LW * LH)
    lv.grid_bg = bytearray(LW * LH)
    for x in range(LW):
        for y in range(LH):
            i = y + x * LH
            lv.grid_tile[i] = lv.grid_raw[i * 2]
            cell = lv.grid_raw[i * 2 + 1]
            lv.grid_bg[i] = cell >> 7
            lv.grid_event[i] = cell & 0x7F

    lv.paths = []
    for t in range(PATHS):
        base = t * PATHLEN
        plen = paths_raw[base] | (paths_raw[base + 1] << 8)
        if plen < 1:
            plen = 1
        pts = []
        for i in range(plen):
            dy = struct.unpack_from('b', paths_raw, base + (i << 1) + 2)[0]
            dx = struct.unpack_from('b', paths_raw,
                                    base + (i << 1) + 3)[0] << 2
            pts.append((dx, dy))
        lv.paths.append(pts)

    lv.events = []
    for i in range(EVENTS):
        b = ev_raw[i * ELENGTH:(i + 1) * ELENGTH]
        e = EventDef()
        e.difficulty = b[0]
        e.allowance = b[1]
        e.reflection = b[2]
        e.movement = b[4]
        e.anim_left = b[5]
        e.anim_right = b[6]
        e.magnitude = b[8]
        e.strength = b[9]
        e.modifier = b[10]
        e.points = b[11]
        e.bullet = b[12]
        e.bullet_period = b[13]
        e.speed = b[15] + 1
        e.anim_speed = b[17] + 1
        e.sound = b[21]
        e.multi_a = b[22]
        e.multi_b = b[23]
        e.piece_size = b[24]
        e.pieces = b[25]
        e.angle = b[26]
        e.anim_lfinish = b[28]
        e.anim_rfinish = b[29]
        e.anim_lshoot = b[30]
        e.anim_rshoot = b[31]
        lv.events.append(e)

    lv.anims_raw = anim_raw

    # --- metadata tail ---
    p = r.tell()
    p += 153                              # block names + compression info
    lv.sound_rates = list(struct.unpack_from('<32H', d, p))
    p += 64
    lv.sound_names = []
    for _ in range(SOUNDS):
        n = d[p]
        lv.sound_names.append(d[p + 1:p + 1 + n].decode('latin-1'))
        p += 9
    # The CD data stores six fixed 13-byte Pascal-string slots, not
    # variable C strings. Bytes beyond each declared length are editor
    # leftovers (e.g. LEVEL0.052 has "endex.0scscc" with length nine).
    # After those slots: u16 startX, u16 startY, u8 nextLevel,
    # u8 nextWorld, i16 jumpHeight, then the remaining physics fields.
    slots = []
    for i in range(6):
        base = p + i * 13
        n = d[base]
        if n > 12:
            raise ValueError('invalid level metadata string length')
        slots.append(d[base + 1:base + 1 + n].decode('latin-1'))
    lv.music_file, lv.start_scene, lv.end_scene = slots[:3]
    lv.metadata_offset = p
    lv.start_x, lv.start_y = struct.unpack_from('<HH', d, p + 78)
    lv.next_level, lv.next_world = d[p + 82:p + 84]
    lv.start_y += 1
    jpos = p + 84
    lv.jump_height = (struct.unpack_from('<h', d, jpos)[0] - 0xFFFF) // 2
    lv.water_level_target = struct.unpack_from('<H', d, jpos + 4)[0] + 17
    lv.jazz_anim_speed = d[jpos + 6]

    # Four original44-u16 player animation variants. The compressed byte count
    # controls only the source cursor, never the decoded table's extent.
    pa = jpos + 9
    rr = Reader(d, pa)
    paraw = rle_decode(rr)
    count = JJ1PANIMS * JJ1PVARIANTS
    if len(paraw) != count * 2:
        raise ValueError('player animation backup must contain4*44 original u16 slots')
    lv.player_anims = list(struct.unpack('<%dH' % count, paraw))

    # bullet table: 4 misc anim bytes then a sized RLE block of
    # BULLETS x BLENGTH signed bytes (OpenJazz jj1levelload.cpp loads
    # miscAnims then bulletSet right after the player anim slots).
    # Fields per set (jj1bullet.h): sprite[4], xspeed[4], yspeed[4],
    # gravity[4], finishAnim, finishSound, behaviour, startSound.
    boff = rr.tell() + JJ1MANIMS
    lv.misc_anims = list(d[boff - JJ1MANIMS:boff])
    br = Reader(d, boff)
    lv.bullets_raw = rle_decode(br, BULLETS * BLENGTH)
    tail = Reader(d, br.tell())
    rle_skip(tail)  # attack names
    # FILE0001.EXE1:16b3 reads exactly25 bytes;16c1..173b distributes
    # these bytes to native globals. Retain the primary-reader block and the
    # complete following tail without assigning names to unproved fields.
    lv.environment_offset = tail.tell()
    lv.environment_raw = d[tail.tell():tail.tell() + 25]
    lv.metadata_tail_raw = d[tail.tell():]
    if len(lv.environment_raw) != 25:
        raise ValueError('truncated native level environment metadata')
    lv.palette_effect = tail.u8()
    lv.sky_orb_flag = tail.u8()
    lv.sky_orb_tile = tail.u8()
    lv.level_sounds = list(tail.block(JJ1LSOUNDS))
    lv.level_anims = list(tail.block(JJ1LANIMS))
    lv.bullets = []
    for i in range(BULLETS):
        vals = struct.unpack_from('<20b', lv.bullets_raw, i * BLENGTH)
        if not any(vals):
            lv.bullets.append(None)
            continue
        lv.bullets.append({
            'sprite': list(vals[0:4]),
            'xspeed': list(vals[4:8]),
            'yspeed': list(vals[8:12]),
            'gravity': list(vals[12:16]),
            'finish_anim': vals[16],
            'finish_sound': vals[17],
            'behaviour': vals[18],
            'start_sound': vals[19],
        })

    import re
    m = None
    for m in re.finditer(rb'\x03[0-9]{3}', d[-40:]):
        pass
    m_off = len(d) - 40 + m.start()
    lv.blocks_ext = m.group(0)[1:].decode()
    L = m_off
    lv.level_num = d[L - 10] ^ 210
    lv.world_num = d[L - 9] ^ 4
    (lv.n_enemies_easy, lv.n_enemies_hard,
     lv.n_enemies_turbo, lv.n_items) = struct.unpack_from('<4H', d, L - 8)
    return lv


def load_font(path):
    """Decode a FONT*.0FN bitmap font."""
    with open(path, 'rb') as source:
        d = source.read()
    r = Reader(d)
    ident = r.block(18)
    assert ident == b'Digital Dimensions' and r.u8() == 0x1A, 'bad font magic'
    space_width = r.u8()
    line_height = r.u8()
    glyphs = []
    while not r.eof():
        rawlen = r.u16()
        if rawlen <= 4:
            glyphs.append(None)
            continue
        raw = rle_decode(r, rawlen)
        w = raw[0] | (raw[1] << 8)
        h = raw[2] | (raw[3] << 8)
        if len(raw) - 4 < w * h:
            glyphs.append(None)
            continue
        glyphs.append({'width': w, 'height': h, 'pixels': raw[4:]})
    return {'space_width': space_width, 'line_height': line_height,
            'glyphs': glyphs}


SCENE_TAGS = {
    'AN': 'ani', '11': 'bg_full', '1L': 'bg_compact', 'FF': 'fullframe',
    'RN': 'rn', 'RB': 'rb', 'RC': 'rc', 'RL': 'rl', 'RR': 'reverse',
    '][': 'compacted', 'MX': 'mx', 'ST': 'soundtag', 'SL': 'soundlist',
    'PL': 'playlist', '_E': 'end',
}


def load_scene_images(path):
    """Decode static images + palettes from a *.0SC scene file."""
    with open(path, 'rb') as source:
        d = source.read()
    r = Reader(d)
    assert r.block(18) == b'Digital Dimensions' and r.u8() == 0x1A
    data_offset = r.u32()
    script_items = r.u16()
    script_starts = [r.u32() for _ in range(script_items)]
    r.seek(data_offset)
    n_data = r.u16() + 1
    data_offsets = [r.u32() for _ in range(n_data)]

    images = []
    palettes = []
    ani_tag = ord('A') | (ord('N') << 8)
    for off in data_offsets:
        r.seek(off)
        dlen = r.u16()
        if dlen == ani_tag:
            continue                      # script-driven animation block
        ttype = r.u8()
        if 3 <= ttype <= 7:
            w = r.u16()
            h = r.u8() if ttype == 3 else r.u16()
            raw = rle_decode(r, w * h, sized=False)
            images.append({'width': w, 'height': h, 'pixels': raw,
                           'type': ttype})
        else:
            r.seek(off)                   # size word doubles as dataLen
            palettes.append(load_palette(r))
    return {'script_items': script_items, 'script_starts': script_starts,
            'images': images, 'palettes': palettes}
