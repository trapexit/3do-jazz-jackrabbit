#!/usr/bin/env python3
"""Convert retail MENU.000 and FONTMN*.0FN into native menu CEL assets.

All three MCP2 pages carry original index tags for live DAC publication.
--menu-date YYYY-MM-DD selects the DOS calendar explicitly; omitting it
always generates the standard menu.
Use --components-only to regenerate only the three menu component pages.
Use --controls-only for Custom Key Setup and Digital Pad Setup and overlays.
Use --font-dialogs-only for the font, dialogs and difficulty component page.
Use --component-oracle REFERENCES to compare banks with preserved full-screen
CEL references without converting any assets or invoking the SDK.
"""
import argparse
from datetime import date
from itertools import accumulate
from pathlib import Path
import hashlib
import json
import os
import struct
import subprocess

from PIL import Image, ImageDraw
import jj1fmt as J
import retail
from jz_menu_dac import page_bevel, page_box, page_text, page_text_width
from jz_convert import BASE, ORIG, OUT, WORK, packed_transparent_rgb
from jz_palette import encode_indexed_bank, encode_indexed_member
from celpack import decode_packed

FONT_GLYPHS = 96
FONT_PLUT_WORDS = 32
FONT_RGB6_OFFSET = 16
FONT_GROUP_PLUT_OFFSET = FONT_RGB6_OFFSET + 256 * 3
FONT_SELECTED_PLUT_OFFSET = FONT_GROUP_PLUT_OFFSET + 8 * FONT_PLUT_WORDS * 2
FONT_HEADER_BYTES = FONT_SELECTED_PLUT_OFFSET + FONT_PLUT_WORDS * 2
FONT_NORMAL_INDEX = 240
FONT_SELECTED_INDEX = 248
W, H = 320, 200
PLANET_HEADER_BYTES = 576
RECTS = ((92, 35, 136, 22), (90, 58, 142, 22),
         (88, 83, 144, 22), (84, 109, 152, 23),
         (82, 137, 156, 26), (78, 166, 166, 29))
EPISODES = ('TURTLE TERROR', 'BALLISTIC BUNNY', 'RABBITS REVENGE',
            'GENE MACHINE', 'THE CHASE IS ON', 'THE FINAL CLASH',
            'OUTTA DIS WORLD', 'TURTLE SOUP', 'WILD WABBIT',
            'HOLIDAY HARE', 'BONUS LEVELS')
TAGS = '123456ABCXZ'
COMPONENT_PAGES = (('mainmenu', 6, 13), ('difficulty', 4, 13),
                   ('episode', 11, 34))
COMPONENT_SECTOR_BYTES = 2048
COMPONENT_BANK_CAPACITIES = (258048, (152 * 1024) - 8064)
COMPONENT_HEADER_BYTES = 32
COMPONENT_ENTRY_BYTES = 32
BASE_COMPONENT, NORMAL_ENTRY, HIGHLIGHT_ENTRY, PICTURE = range(4)
COMPONENT_KINDS = ('base', 'normal', 'highlight', 'picture')
# Reversible RGB888 input to SDK 3it: emitted literal word = 0x0100 | DOS index.
TAG_WORDS = range(0x100, 0x200)
TAG_PALETTE = [(0, (word >> 5) << 3, (word & 31) << 3) for word in TAG_WORDS]


def menu_date(value):
    """Require Gregorian YYYY-MM-DD, not ISO week dates or compact dates."""
    parsed = date.fromisoformat(value)
    if parsed.isoformat() != value:
        raise ValueError('expected Gregorian YYYY-MM-DD')
    return parsed


def _menu_rle(record, expected):
    """A MENU record has an exact compressed and decoded extent; never pad."""
    out = bytearray()
    p = 0
    while p < len(record):
        code = record[p]
        p += 1
        count = (code & 127) if code else 1
        size = 1 if code & 128 else count
        if p + size > len(record) or len(out) + count > expected:
            raise ValueError('invalid MENU.000 RLE extent')
        if code & 128:
            out.extend(bytes([record[p]]) * count)
        else:
            out.extend(record[p:p + size])
        p += size
        if not code:
            break
    if p != len(record) or len(out) != expected:
        raise ValueError('invalid MENU.000 RLE terminator or decoded extent')
    return bytes(out)


def read_menu(data, requested=None):
    # Frame all records first. Both layouts share the same 14-record suffix.
    # A compressed byte count alone says nothing about the number of triples.
    records = []
    offset = 0
    while offset < len(data):
        if len(data) - offset < 2:
            raise ValueError('truncated MENU.000 record length')
        size = struct.unpack_from('<H', data, offset)[0]
        end = offset + 2 + size
        if end > len(data) or len(records) >= 20:
            raise ValueError('invalid MENU.000 record extent/count')
        records.append(memoryview(data)[offset + 2:end])
        offset = end
    if len(records) not in (17, 20):
        raise ValueError('expected one or two MENU.000 triples and page suffix')
    triples = (len(records) - 14) // 3
    sizes = ([768, W * H, W * H] * triples +
             [768, W * H, 768] + [134 * 110] * 11)
    decoded = []
    for record, expected in zip(records, sizes):
        pixels = _menu_rle(record, expected)
        if expected == 768 and max(pixels) > 63:
            raise ValueError('invalid MENU.000 RGB6 palette')
        decoded.append(pixels)
    seasonal = bool(triples == 2 and requested and
                    (requested.month >= 11 or (requested.month == 1 and requested.day < 15)))
    first = 3 if seasonal else 0
    palette6, body, highlight = decoded[first:first + 3]
    dp, difficulty, ep, *pictures = decoded[3 * triples:]
    # Two 48-byte MOVEs per page: 2:5d9b/5dac and 2:6dfd/6e0e.
    return {'variant': 'winter' if seasonal else 'standard', 'triples': triples,
            'mainmenu': palette6,
            'background': body, 'highlight': highlight, 'difficulty_pixels': difficulty,
            'difficulty': palette6[:48] + dp[48:720] + palette6[720:],
            'episode': palette6[:48] + ep[48:720] + palette6[720:], 'pictures': pictures}


def component_sector_bytes(length):
    return ((length + COMPONENT_SECTOR_BYTES - 1) //
            COMPONENT_SECTOR_BYTES) * COMPONENT_SECTOR_BYTES


def decode_component_cel(cel):
    """Decode native packed uncoded RGB555, retaining None for alpha zero."""
    if (len(cel) < 88 or len(cel) % 4 or cel[:4] != b'CCB ' or
            struct.unpack_from('>I', cel, 4)[0] != 80):
        raise ValueError('expected word-aligned native CEL')
    flags = struct.unpack_from('>I', cel, 12)[0]
    pre0, pre1, width, height = struct.unpack_from('>IIII', cel, 64)
    if (not flags & 0x200 or flags & 0x10 == 0 or
            flags & 0x20 == 0 or pre0 & 0x17 != 0x16 or
            not 1 <= width <= W or not 1 <= height <= H or
            ((pre0 >> 6) & 1023) + 1 != height or
            (pre1 & 2047) + 1 != width):
        raise ValueError('component CEL format or geometry mismatch')
    offset = 0
    pdat = None
    while offset < len(cel):
        chunk, size = struct.unpack_from('>4sI', cel, offset)
        if size < 8 or size % 4 or offset + size > len(cel):
            raise ValueError('component CEL chunk extent invalid')
        if chunk == b'PDAT':
            if pdat is not None:
                raise ValueError('component CEL has duplicate PDAT')
            pdat = cel[offset + 8:offset + size]
        elif chunk != b'CCB ':
            raise ValueError('component CEL contains unexpected chunk')
        offset += size
    if pdat is None:
        raise ValueError('component CEL missing PDAT')
    return width, height, decode_packed(pdat, width, height, 16)


def validate_component_bank(bank, first_ordinal, selections, total_members,
                            capacity):
    """Validate the page's native format, directory, geometry and packed words."""
    if len(bank) < COMPONENT_HEADER_BYTES:
        raise ValueError('component bank header truncated')
    magic, version, total, count, choices, first, members, reserved = (
        struct.unpack_from('>4s7I', bank))
    if (magic != b'MCP2' or version != 2 or total != len(bank) or reserved or
            choices != selections or first != first_ordinal or
            members != total_members or not count or first + count > members):
        raise ValueError('component bank identity or counts mismatch')
    if component_sector_bytes(total) > capacity:
        raise ValueError('component bank exceeds sector-rounded owner capacity')
    cursor = COMPONENT_HEADER_BYTES + count * COMPONENT_ENTRY_BYTES
    if cursor > total:
        raise ValueError('component bank directory truncated')
    result = []
    for local in range(count):
        entry = COMPONENT_HEADER_BYTES + local * COMPONENT_ENTRY_BYTES
        kind, index, x, y, offset, length, alignment, reserved = (
            struct.unpack_from('>8I', bank, entry))
        if (kind > PICTURE or index >= selections or
                (kind == BASE_COMPONENT and index != 0) or reserved or
                alignment != 4 or offset % 4 or offset != cursor or
                not length or length % 4 or offset + length > total):
            raise ValueError('component bank member directory invalid')
        cel = bank[offset:offset + length]
        width, height, pixels = decode_component_cel(cel)
        if any(v is not None and v not in TAG_WORDS for row in pixels for v in row):
            raise ValueError('invalid MCP2 DOS palette index tag')
        if (x + width > W or y + height > H or
                (kind != BASE_COMPONENT and (width, height) == (W, H))):
            raise ValueError('component bank member outside canvas or full-screen')
        end = offset + length
        cursor = (end + 3) & ~3
        if cursor > total or any(bank[end:cursor]):
            raise ValueError('component bank member padding invalid')
        result.append({'kind': kind, 'index': index, 'x': x, 'y': y,
                       'width': width, 'height': height, 'cel': cel,
                       'pixels': pixels})
    if cursor != total:
        raise ValueError('component bank has trailing bytes')
    return result


def component_roles(page, selections):
    rows = [(kind, index) for index in range(selections)
            for kind in (NORMAL_ENTRY, HIGHLIGHT_ENTRY)]
    pictures = [(PICTURE, index) for index in range(selections)]
    return ([(BASE_COMPONENT, 0)] +
            (pictures if page == 'episode' else []) + rows +
            (pictures if page == 'difficulty' else []))


def validate_component_page(page, selections, members):
    roles = [(member['kind'], member['index']) for member in members]
    if roles != component_roles(page, selections):
        raise ValueError('%s: incomplete, duplicate or misordered component roles' % page)


def encode_component_bank(members, first_ordinal, selections, total_members,
                          capacity):
    directory_bytes = COMPONENT_HEADER_BYTES + len(members) * COMPONENT_ENTRY_BYTES
    entries = bytearray()
    payload = bytearray()
    for member in members:
        cel = member['cel']
        entries.extend(struct.pack('>8I', member['kind'], member['index'],
                                   member['x'], member['y'],
                                   directory_bytes + len(payload), len(cel), 4, 0))
        payload.extend(cel)
        payload.extend(b'\0' * (-len(payload) % 4))
    total = directory_bytes + len(payload)
    bank = struct.pack('>4s7I', b'MCP2', 2, total, len(members), selections,
                       first_ordinal, total_members, 0) + entries + payload
    decoded = validate_component_bank(bank, first_ordinal, selections,
                                      total_members, capacity)
    for original, member in zip(members, decoded):
        if original['cel'] != member['cel']:
            raise ValueError('component bank member differs from native CEL')
    return bank


def component_visible(member, selected):
    kind = member['kind']
    return (kind == BASE_COMPONENT or
            (kind == NORMAL_ENTRY and member['index'] != selected) or
            (kind in (HIGHLIGHT_ENTRY, PICTURE) and member['index'] == selected))


def component_banks(pages):
    """Pack complete CELs greedily, preserving the global painter directory."""
    outputs = []
    report = {'format': 'MCP2', 'pages': []}
    for page, selections, members in pages:
        validate_component_page(page, selections, members)
        first = 0
        page_report = {'page': page, 'selections': selections, 'banks': [],
                       'members': [], 'painter_order': [],
                       'selection_opaque_writes': [], 'selection_source_pixels': []}
        for ordinal, member in enumerate(members):
            page_report['members'].append({
                'ordinal': ordinal, 'kind': COMPONENT_KINDS[member['kind']],
                'index': member['index'], 'x': member['x'], 'y': member['y'],
                'width': member['width'], 'height': member['height'],
                'bytes': len(member['cel']), 'opaque_pixels': member['opaque_pixels']})
        for selected in range(selections):
            page_report['painter_order'].append(
                [ordinal for ordinal, member in enumerate(members)
                 if component_visible(member, selected)])
            visible = [member for member in members if component_visible(member, selected)]
            page_report['selection_opaque_writes'].append(
                sum(member['opaque_pixels'] for member in visible))
            page_report['selection_source_pixels'].append(
                sum(member['width'] * member['height'] for member in visible))
        for bank_index, capacity in enumerate(COMPONENT_BANK_CAPACITIES):
            end = first
            payload_bytes = 0
            while end < len(members):
                candidate_payload = payload_bytes + ((len(members[end]['cel']) + 3) & ~3)
                candidate_total = (COMPONENT_HEADER_BYTES +
                                   (end - first + 1) * COMPONENT_ENTRY_BYTES +
                                   candidate_payload)
                if component_sector_bytes(candidate_total) > capacity:
                    break
                payload_bytes = candidate_payload
                end += 1
            if end == first:
                raise ValueError('%s: component %d cannot fit bank%d' %
                                 (page, first, bank_index))
            bank = encode_component_bank(members[first:end], first, selections,
                                         len(members), capacity)
            name = '%s.mcb%d' % (page, bank_index)
            outputs.append((name, bank, first, selections, len(members), capacity))
            page_report['banks'].append({
                'name': name, 'first_ordinal': first, 'member_count': end - first,
                'logical_bytes': len(bank), 'sector_bytes': component_sector_bytes(len(bank)),
                'capacity': capacity})
            first = end
            if first == len(members):
                break
        if first != len(members):
            raise ValueError('%s: components exceed both borrowed owners' % page)
        report['pages'].append(page_report)
    # Prove all pages before replacing any bank; then validate all readbacks.
    for name, bank, first, selections, total_members, capacity in outputs:
        with open(os.path.join(OUT, name), 'wb') as output:
            output.write(bank)
    readback = {}
    for name, bank, first, selections, total_members, capacity in outputs:
        with open(os.path.join(OUT, name), 'rb') as source:
            written = source.read()
        if written != bank:
            raise ValueError('%s: written component bank differs from proof' % name)
        page = name.rsplit('.mcb', 1)[0]
        readback.setdefault(page, []).extend(validate_component_bank(
            written, first, selections, total_members, capacity))
    for page, selections, members in pages:
        validate_component_page(page, selections, readback[page])
    for page, selections, members in pages:
        generated = {name for name, *_ in outputs}
        obsolete = [page + '.sel0', page + '.sel1']
        obsolete += ['%s%d.cel' % (page, index) for index in range(selections)]
        if page + '.mcb1' not in generated:
            obsolete.append(page + '.mcb1')
        obsolete += [member['temporary_name'] + '.cel' for member in members]
        for name in obsolete:
            path = os.path.join(OUT, name)
            if os.path.exists(path):
                os.unlink(path)
    path = os.path.join(WORK, 'menus', 'component-report.json')
    with open(path, 'w') as output:
        json.dump(report, output, indent=2)
        output.write('\n')
    print('Component report: ' + path)
    return report


def component_oracle(reference_directory):
    """Compare RGB555 and exact alpha over all 21 preserved selection CELs."""
    report = {'format': 'component pixel oracle', 'comparisons': []}
    for page, selections, total_members in COMPONENT_PAGES:
        members = []
        for bank_index, capacity in enumerate(COMPONENT_BANK_CAPACITIES):
            if len(members) == total_members:
                break
            with open(os.path.join(OUT, '%s.mcb%d' % (page, bank_index)), 'rb') as source:
                bank = source.read()
            members.extend(validate_component_bank(bank, len(members), selections,
                                                   total_members, capacity))
        validate_component_page(page, selections, members)
        palette6 = (Path(OUT) / (page + '.rgb6')).read_bytes()
        factor = 32 if page == 'mainmenu' else 31
        colors = [((r * factor // 64) << 10) | ((g * factor // 64) << 5) |
                  (b * factor // 64) for r, g, b in struct.iter_unpack('3B', palette6)]
        for selected in range(selections):
            canvas = [[None] * W for _ in range(H)]
            for member in members:
                if not component_visible(member, selected):
                    continue
                for yy, row in enumerate(member['pixels']):
                    for xx, color in enumerate(row):
                        if color is not None:
                            canvas[member['y'] + yy][member['x'] + xx] = colors[color & 255]
            name = '%s%d.cel' % (page, selected)
            with open(os.path.join(reference_directory, name), 'rb') as source:
                width, height, reference = decode_component_cel(source.read())
            if (width, height) != (W, H):
                raise ValueError(name + ': reference is not full-screen')
            alpha_mismatches = 0
            color_mismatches = 0
            first_mismatch = None
            for y in range(H):
                for x in range(W):
                    actual, expected = canvas[y][x], reference[y][x]
                    alpha_mismatches += ((actual is None) != (expected is None))
                    color_mismatches += (actual is not None and expected is not None and
                                         (actual & 0x7fff) != (expected & 0x7fff))
                    if actual != expected and first_mismatch is None:
                        first_mismatch = [x, y, actual, expected]
            report['comparisons'].append({
                'reference': name, 'alpha_mismatches': alpha_mismatches,
                'rgb555_mismatches': color_mismatches, 'first_mismatch': first_mismatch})
    print(json.dumps(report, indent=2))
    if any(item['alpha_mismatches'] or item['rgb555_mismatches']
           for item in report['comparisons']):
        raise ValueError('component pixel oracle differs from preserved references')
    return report


def glyph_index(ch):
    if 'a' <= ch <= 'z':
        return ord(ch) - 96
    if 'A' <= ch <= 'Z':
        return ord(ch) - 38
    if '0' <= ch <= '9':
        return ord(ch) + 5
    return {'!': 107, '"': 116, "'": 115, '(': 111, ')': 112,
            '+': 105, ',': 101, '-': 104, '.': 102, '/': 108,
            ':': 114, ';': 113, '=': 106, '?': 103,
            '[': 63, ']': 64}.get(ch, 0)


def indexed(pixels, width, height, palette):
    image = Image.frombytes('P', (width, height), pixels)
    image.putpalette([v for color in palette for v in color])
    return image.convert('RGB')


def text(image, font, label, x, y, palette, lut=None, gap=0, space_gap=0):
    for ch in label:
        index = glyph_index(ch)
        glyph = font['glyphs'][index] if index < len(font['glyphs']) else None
        if glyph is None or ch == ' ':
            x += font['space_width'] + space_gap
            continue
        pixels = bytearray(glyph['pixels'][:glyph['width'] * glyph['height']])
        if image.mode == 'L':
            glyph_image = Image.frombytes('L', (glyph['width'], glyph['height']),
                                          bytes(lut[v] for v in pixels) if lut else bytes(pixels))
        else:
            glyph_image = indexed(bytes(pixels), glyph['width'], glyph['height'], palette)
        mask = Image.frombytes('L', (glyph['width'], glyph['height']),
                               bytes(255 if v else 0 for v in pixels))
        image.paste(glyph_image, (x, y), mask)
        x += glyph['width'] + gap
    return x


def emit(name, image, key=None, packed=True, bpp=16, coded=False,
         external_palette=None, write_plut=True):
    png = os.path.join(WORK, 'menus', name + '.png')
    image.save(png)
    args = ['3it', 'to-cel', '--bpp', str(bpp)]
    if coded:
        args += ['--coded', 'true']
    if external_palette is not None:
        args += ['--external-palette', external_palette]
    if not write_plut:
        args += ['--write-plut', 'false']
    if packed:
        args += ['--packed', 'true']
    if key is not None:
        args += ['--transparent', '0x%02x%02x%02xff' % key]
    args += ['-o', os.path.join(OUT, name + '.cel'), png]
    subprocess.run(args, check=True, cwd=BASE)
    path = os.path.join(OUT, name + '.cel')
    data = bytearray(open(path, 'rb').read())
    flags = struct.unpack_from('>I', data, 12)[0]
    struct.pack_into('>I', data, 12, flags | 0x30)
    with open(path, 'wb') as output:
        output.write(data)


def shade_table(palette):
    """DOS panel shading: plasma becomes index34, menu art its half-bright match."""
    colors = [tuple(v >> 2 for v in color) for color in palette]
    table = [34] * 16
    for color in colors[16:]:
        half = [v // 2 for v in color]
        table.append(min(range(16, 256),
                         key=lambda i: sum(abs(a - b) for a, b in zip(half, colors[i]))))
    return tuple(table)


def box(image, rect, palette, background, shade):
    """Draw the DOS menu panel, measured from DOS captures dated July."""
    draw = ImageDraw.Draw(image)
    x0, y0, x1, y1 = rect
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            image.putpixel((x, y), palette[shade[background[y * W + x]]])
    draw.rectangle((x0 + 4, y0 + 22, x1 - 5, y1 - 4), fill=palette[16])
    # The outer frame is raised and the inner frame is sunken.
    for left, top, right, bottom, raised in (
            (x0, y0, x1, y1, True),
            (x0 + 4, y0 + 22, x1 - 5, y1 - 4, False)):
        lit, shade = palette[242], palette[241]
        if raised:
            draw.line((left, top, right, top), fill=lit)
            draw.line((left, top, left, bottom), fill=lit)
            draw.line((left, bottom, right, bottom), fill=shade)
            draw.line((right, top + 1, right, bottom), fill=shade)
            image.putpixel((left, top), palette[243])
        else:
            draw.line((left, bottom, right, bottom), fill=lit)
            draw.line((right, top, right, bottom), fill=lit)
            draw.line((left, top, right, top), fill=shade)
            draw.line((left, top, left, bottom - 1), fill=shade)
            image.putpixel((right, bottom), palette[243])


def highscore_table(image, rect, font, palette):
    """Bake the static red headings and column rules of the DOS score table."""
    draw = ImageDraw.Draw(image)
    x0, y0, x1, y1 = rect
    for x in (x0 + 72, x0 + 178):
        draw.line((x, y0 + 22, x, y1 - 4), fill=palette[241])
    draw.line((x0 + 4, y0 + 43, x1 - 8, y0 + 43), fill=palette[241])
    # The selected ramp sits eight indices above the normal one.
    red = bytes(min(v + 8, 255) if v else 0 for v in range(256))
    for label, x in (('EPISODE', 28), ('NAME', 94), ('SCORE', 245)):
        text(image, font, label, x, 37, palette, red, gap=1)


def font_bank(font, palette6):
    """MNF3: raw MENU RGB6, final live PLUT storage and original coded6 glyphs.

    Every glyph VALUE is original index&31 (group7), not an RGB-equality code.
    The selected draw PLUT maps local16+n to displayed index248+n. Runtime
    refreshes both menu ramps from the owning scene's actual OUTPUT per draw.
    """
    if len(palette6) != 768 or any(value > 63 for value in palette6):
        raise ValueError('MNF3 raw MENU RGB6 palette')
    opaque = {v for glyph in font['glyphs'] if glyph
              for v in glyph['pixels'][:glyph['width'] * glyph['height']] if v}
    if not opaque or not opaque <= set(range(FONT_NORMAL_INDEX, FONT_SELECTED_INDEX)):
        raise ValueError('FONTMN2 pixels outside native menu grayscale ramp')
    entries = []
    payload = bytearray()
    header_size = FONT_HEADER_BYTES + FONT_GLYPHS * 12
    for code in range(32, 128):
        index = glyph_index(chr(code).lower())
        glyph = font['glyphs'][index] if index < len(font['glyphs']) else None
        if glyph is None or code == 32:
            entries.append((0, 0, font['space_width']))
            continue
        member = encode_indexed_member(glyph['pixels'][:glyph['width'] * glyph['height']],
                                       glyph['width'], glyph['height'], 0)
        if struct.unpack_from('>HH', member, 4) == (0, 0):
            entries.append((0, 0, glyph['width']))
            continue
        if struct.unpack_from('>HH', member, 4) != (1, 0):
            raise ValueError('MNF3 glyph must retain one original group7')
        group, reserved, offset, size = struct.unpack_from('>HHII', member, 8)
        if (group, reserved) != (7, 0):
            raise ValueError('MNF3 original glyph group')
        cel = member[offset:offset + size]
        entries.append((header_size + len(payload), len(cel), glyph['width']))
        payload.extend(cel)
        payload.extend(b'\0' * (-len(payload) % 4))
    total_bytes = header_size + len(payload)
    bank = struct.pack('>4sIII', b'MNF3', FONT_GLYPHS, total_bytes, 0)
    bank += bytes(palette6)
    bank += bytes(FONT_HEADER_BYTES - len(bank))
    bank += b''.join(struct.pack('>III', *entry) for entry in entries)
    with open(os.path.join(OUT, 'menufont.bin'), 'wb') as output:
        output.write(bank + payload)


def plasma_data(executable, palette, seasonal):
    ne = struct.unpack_from('<I', executable, 0x3c)[0]
    table = ne + struct.unpack_from('<H', executable, ne + 0x22)[0]
    shift = struct.unpack_from('<H', executable, ne + 0x32)[0]
    segment = struct.unpack_from('<H', executable, table + 10 * 8)[0] << shift
    sine = struct.unpack_from('<1024h', executable, segment + 0xaf0)
    field = bytearray(65536)
    for x in range(-128, 128):
        for y in range(-128, 128):
            total = (sine[(x * 16 + 256) & 1023] +
                     sine[(y * 16) & 1023] +
                     sine[((abs(x) // 2) * (abs(y) // 2)) & 1023])
            total = ((total + 32768) & 65535) - 32768
            field[((y + 128) * 256 + x + 128) & 65535] = int(total / 4096) & 255
    rgb = [((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)
           for r, g, b in palette[:16]]
    return (struct.pack('>16H1024h', *rgb, *sine) + field +
            (b'SNOW' if seasonal else b''))


def plasma(executable, palette, seasonal):
    data = plasma_data(executable, palette, seasonal)
    rgb = list(struct.unpack_from('>16H', data))
    (Path(OUT) / 'menuplasma.bin').write_bytes(data)
    # Coded8 retains native indices0..15 and slot16 for untouched RGB15 black.
    # Pin the external PLUT exactly, including native RGB aliases.
    colors = Image.new('RGB', (16, 1))
    colors.putdata(palette[:16])
    emit('plasma-palette', colors, bpp=8, coded=True)
    reference = os.path.join(OUT, 'plasma-palette.cel')
    cel = bytearray(open(reference, 'rb').read())
    plut = 0
    while cel[plut:plut + 4] != b'PLUT':
        plut += struct.unpack_from('>I', cel, plut + 4)[0]
    if struct.unpack_from('>I', cel, plut + 8)[0] != 32:
        raise ValueError('8bpp plasma reference PLUT extent')
    struct.pack_into('>32H', cel, plut + 12, *(rgb + [0] * 16))
    with open(reference, 'wb') as output:
        output.write(cel)
    emit('menuplasma', Image.new('RGB', (160, 200), (0, 0, 0)),
         packed=False, bpp=8, coded=True, external_palette=reference)
    os.unlink(reference)


def planets():
    font = J.load_font(os.path.join(ORIG, 'FONTMN1.0FN'))
    for source in sorted(os.listdir(ORIG)):
        if not source.startswith('PLANET.'):
            continue
        reader = J.Reader(open(os.path.join(ORIG, source), 'rb').read())
        reader.u16()
        name = reader.block(reader.u8()).decode('ascii')
        palette = J.scale_palette([tuple(reader.block(3)) for _ in range(256)])
        pixels = reader.block(64 * 55)
        if not reader.eof():
            raise ValueError('unconsumed ' + source)
        key = packed_transparent_rgb(palette)
        globe = indexed(pixels[:64 * 51], 64, 51, palette)
        for y in range(51):
            for x in range(64):
                if not pixels[y * 64 + x]:
                    globe.putpixel((x, y), key)
        captions = []
        caption_palette = list(palette)
        for i in range(256):
            caption_palette[i] = palette[((i * 2) + 192) & 255]
        for label in ('now approaching', name.lower()):
            width = sum(font['glyphs'][glyph_index(c)]['width'] if c != ' '
                        else font['space_width'] for c in label)
            image = Image.new('RGB', (width, 22), key)
            text(image, font, label, 0, 0, caption_palette)
            captions.append(image)
        entries = []
        payload = bytearray()
        for index, image in enumerate((globe, *captions)):
            member = 'planetmember%d' % index
            emit(member, image, key)
            path = os.path.join(OUT, member + '.cel')
            data = open(path, 'rb').read()
            entries.append((PLANET_HEADER_BYTES + len(payload), len(data)))
            payload.extend(data)
            payload.extend(b'\0' * (-len(payload) % 4))
            os.unlink(path)
        header = struct.pack('>4sI', b'PLN2', 3)
        header += b''.join(struct.pack('>II', *entry) for entry in entries)
        header += struct.pack('>256H', *[
            ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)
            for r, g, b in palette])
        header += bytes(PLANET_HEADER_BYTES - len(header))
        with open(os.path.join(OUT, 'planet' + source[-3:] + '.bin'), 'wb') as output:
            output.write(header + payload)


def dialog_screens_spec():
    """One authored dialog layout shared by conversion and shipping admission."""
    return (
        ('setup', 'GAMEPLAY OPTIONS', (50, 69, 271, 194), (68, 71)),
        ('load', 'SELECT GAME TO LOAD', (60, 39, 281, 146), (78, 41)),
        ('save', 'SAVE GAME', (60, 39, 281, 146), (78, 41)),
        ('hiscore', 'HIGH SCORES', (20, 14, 301, 190), (38, 16)),
        ('nameentry', 'HIGH SCORES', (20, 14, 301, 190), (38, 16)),
        ('controls', 'CUSTOM KEY SETUP', (40, 41, 281, 195), (58, 43)),
        ('joystick', 'DIGITAL PAD SETUP', (40, 41, 281, 195), (58, 43)),
        ('gameoptions', 'ESC PRESSED', (20, 20, 168, 147), (28, 22)))


# Gameplay dialogs draw over the live level palette, not the menu palette.
# DOS1:11b0 translates font ramp indices 240..247 through this world gray ramp.
OVERLAY_KEY = 1
WORLD_GRAY = (15, 13, 11, 9, 6, 4, 2, 0)


# DOS gameplay layouts where they differ from the main-menu dialogs.
OVERLAY_LAYOUT = {
    'load': ('LOAD GAME', (40, 40, 280, 141), (50, 41)),
    'save': ('SAVE GAME', (40, 40, 280, 141), (50, 41)),
    'gameoptions': ('ESC PRESSED', (20, 20, 168, 147), (30, 21)),
}


def overlay_box(image, rect):
    """DOS in-game panel: flat index31 with two opposed bevels."""
    draw = ImageDraw.Draw(image)
    x0, y0, x1, y1 = rect
    draw.rectangle((x0, y0, x1, y1 - 1), fill=31)
    for left, top, right, bottom, lit, shade in (
            (x0, y0, x1, y1 - 1, 13, 15),
            (x0 + 4, y0 + 21, x1 - 4, y1 - 5, 15, 13)):
        draw.line((left, bottom, right, bottom), fill=shade)
        draw.line((right, top, right, bottom), fill=shade)
        draw.line((left, top, right - 1, top), fill=lit)
        draw.line((left, top, left, bottom - 1), fill=lit)


def indexed_dialog_overlays(small):
    """Yield original indexed overlay canvases without CEL conversion or writes."""
    ramp = bytearray(range(256))
    ramp[240:248] = bytes(WORLD_GRAY)
    for name, title, rect, origin in dialog_screens_spec():
        if name in ('setup', 'load', 'save', 'controls', 'joystick', 'gameoptions'):
            title, rect, origin = OVERLAY_LAYOUT.get(name, (title, rect, origin))
            overlay = Image.new('L', (W, H), OVERLAY_KEY)
            overlay_box(overlay, rect)
            text(overlay, small, title, *origin, tuple(range(256)), ramp, gap=1, space_gap=2)
            yield name, overlay.tobytes()


def dialog_indices(background, highlight, colors, small, controls_only=False):
    palette = range(256)
    shade = shade_table(colors)
    for name, title, rect, origin in dialog_screens_spec():
        if controls_only and name not in ('controls', 'joystick'):
            continue
        selection = 3 if name in ('setup', 'controls', 'joystick') else 1
        x, y, w, h = RECTS[selection]
        mask_pixels = bytearray(background)
        for yy in range(y, y + h):
            for xx in range(x, x + w):
                mask_pixels[yy * W + xx] = highlight[yy * W + xx]
        image = Image.frombytes('L', (W, H), bytes(mask_pixels))
        box(image, rect, palette, mask_pixels, shade)
        if name in ('hiscore', 'nameentry'):
            highscore_table(image, rect, small, palette)
        text(image, small, title, *origin, palette, gap=1)
        yield name, image


def dialog_screens(background, highlight, palette, small, key, controls_only=False,
                   seasonal=False):
    for name, image in dialog_indices(background, highlight, palette, small, controls_only):
        emit(name, menu_rgb(image, palette, key), key)
        if seasonal:
            (Path(OUT) / (name + '.snw')).write_bytes(dialog_snow_bank(image))
    for name, pixels in indexed_dialog_overlays(small):
        if not controls_only or name in ('controls', 'joystick'):
            emit_indexed_overlay(name, pixels)


def emit_indexed_overlay(name, pixels):
    """MDB2 count1 retains full source indices; outside coverage alone is keyed."""
    member = encode_indexed_member(pixels, W, H, OVERLAY_KEY)
    bank = encode_indexed_bank({0: member}, magic=b'MDB2', member_count=1)
    with open(os.path.join(OUT, name + '-overlay.bin'), 'wb') as output:
        output.write(bank)
    legacy = os.path.join(OUT, name + '-overlay.cel')
    if os.path.exists(legacy):
        os.unlink(legacy)


def menu_rgb(image, palette, key):
    colors = list(palette)
    if key is not None:
        colors[0] = key
    return indexed(image.tobytes(), *image.size, colors)


def verify_menu_pixels(name, actual, image, words, opaque=False):
    colors = words if opaque else [None, *words[1:]]
    source = image.tobytes()
    width, height = image.size
    if (len(actual) != height or any(len(row) != width for row in actual) or
            any(pixel != colors[source[y * width + x]]
                for y, row in enumerate(actual) for x, pixel in enumerate(row))):
        raise ValueError(name + ': original menu raster mismatch')


def emit_component(page, member, key):
    kind, index, x, y = (member[k] for k in ('kind', 'index', 'x', 'y'))
    image = member['image']
    name = '%s-component-%s%d' % (page, COMPONENT_KINDS[kind], index)
    emit(name, menu_rgb(image, TAG_PALETTE, None if member['opaque'] else key), key)
    with open(os.path.join(OUT, name + '.cel'), 'rb') as source:
        cel = source.read()
    width, height, pixels = decode_component_cel(cel)
    if (width, height) != image.size:
        raise ValueError(name + ': converter changed component dimensions')
    verify_menu_pixels(name, pixels, image, TAG_WORDS, member['opaque'])
    return {'kind': kind, 'index': index, 'x': x, 'y': y,
            'width': width, 'height': height, 'cel': cel,
            'opaque_pixels': sum(color is not None for row in pixels for color in row),
            'temporary_name': name}


def indexed_component(kind, index, image, x=0, y=0, opaque=False):
    if kind != PICTURE:
        bounds = image.getbbox()
        if bounds is None:
            raise ValueError('empty menu component')
        x += bounds[0]
        y += bounds[1]
        image = image.crop(bounds)
    return {'kind': kind, 'index': index, 'image': image,
            'x': x, 'y': y, 'opaque': opaque}


def component_indices(menu, small, difficulty_only=False):
    """Build indexed painter layers before RGB555 quantization or snow classification."""
    canvas = (W, H)
    if not difficulty_only:
        normal = Image.frombytes('L', canvas, menu['background'])
        highlight = Image.frombytes('L', canvas, menu['highlight'])
        base = normal.copy()
        rows = []
        for row, (x, y, width, height) in enumerate(RECTS):
            rect = x, y, x + width, y + height
            base.paste(0, rect)
            for kind, source in ((NORMAL_ENTRY, normal), (HIGHLIGHT_ENTRY, highlight)):
                rows.append(indexed_component(kind, row, source.crop(rect), x, y))
        yield 'mainmenu', 6, [indexed_component(BASE_COMPONENT, 0, base), *rows]

    image = Image.new('L', canvas)
    page_box(image, 80, 60, 242, 180)
    page_text(image, small, 'SELECT DIFFICULTY', 88, 60, glyph_index)
    page_bevel(image, 96, 102, 60, 59, 242, 241)
    members = [indexed_component(BASE_COMPONENT, 0, image)]
    for row, option in enumerate(('easy', 'medium', 'hard', 'turbo')):
        for kind in (NORMAL_ENTRY, HIGHLIGHT_ENTRY):
            image = Image.new('L', canvas)
            page_text(image, small, option, 100, 105 + row * 14,
                      glyph_index, selected=kind == HIGHLIGHT_ENTRY)
            members.append(indexed_component(kind, row, image))
    sheet = Image.frombytes('L', canvas, menu['difficulty_pixels'])
    for choice in range(4):
        x, y = 20 + (choice & 1) * 160, (choice >> 1) * 100
        image = sheet.crop((x, y, x + 114, y + 100))
        members.append(indexed_component(PICTURE, choice, image, 128, 70))
    yield 'difficulty', 4, members
    if difficulty_only:
        return

    image = Image.new('L', canvas)
    page_box(image, 8, 16, 312, 196)
    width = page_text_width(small, 'EPISODES', glyph_index)
    page_text(image, small, 'EPISODES', 160 - width // 2, 16, glyph_index)
    page_bevel(image, 163, 49, 136, 112, 242, 241)
    image.paste(0, (164, 50, 298, 160))
    members = [indexed_component(BASE_COMPONENT, 0, image)]
    for choice, pixels in enumerate(menu['pictures']):
        image = Image.frombytes('L', (134, 110), pixels)
        members.append(indexed_component(PICTURE, choice, image, 164, 50, opaque=True))
    for row, label in enumerate(EPISODES):
        x, y = (8, 47 + row * 14) if row < 10 else (156, 159)
        for kind in (NORMAL_ENTRY, HIGHLIGHT_ENTRY):
            selected = kind == HIGHLIGHT_ENTRY
            image = Image.new('L', canvas)
            if selected:
                image.paste(247, (x + 6, y + 2, x + 152, y + 17))
            page_text(image, small, TAGS[row].lower(), x + 6, y + 4, glyph_index, invert=selected)
            page_text(image, small, label.lower(), x + 24, y + 4, glyph_index, invert=selected)
            members.append(indexed_component(kind, row, image))
    yield 'episode', 11, members


def selection_indices(members, selections):
    for selected in range(selections):
        canvas = Image.new('L', (W, H))
        for member in members:
            if component_visible(member, selected):
                image = member['image']
                mask = None if member['opaque'] else image.point(lambda i: 255 if i else 0)
                canvas.paste(image, (member['x'], member['y']), mask)
        yield canvas


def snow_record(image):
    # DOS 2:07ca tests the *little-endian pair*, not the two bytes
    # independently. A high even pixel beside an odd byte <15 becomes plasma.
    pixels = image.tobytes()
    classes = bytearray(image.point(
        lambda i: 0 if i < 16 else 2 if i == 239 else 3 if i == 247 else 1).tobytes())
    for x in range(0, len(pixels), 2):
        if pixels[x + 1] < 15:
            classes[x] = 0
    it = iter(classes)
    packed = bytes(a << 6 | b << 4 | c << 2 | d for a, b, c, d in zip(it, it, it, it))
    output = bytearray()
    p = 0
    while p < len(packed):
        start = p
        p += 1
        while p < min(start + 128, len(packed)) and packed[p] == packed[start]:
            p += 1
        if p - start > 1:
            output.extend((0x80 | (p - start - 1), packed[start]))
        else:
            while (p < min(start + 128, len(packed)) and
                   (p + 1 == len(packed) or packed[p] != packed[p + 1])):
                p += 1
            output.append(p - start - 1)
            output.extend(packed[start:p])
    return output


def snow_bank(images):
    records = [snow_record(image) for image in images]
    count = len(records)
    offsets = accumulate(map(len, records), initial=4 * (count + 2))
    return struct.pack('>%dI' % (count + 2), count, *offsets) + b''.join(records)


def dialog_snow_bank(image):
    # The count1 directory covers only the collision record. Its final offset
    # is also the start of the unmodified indexed canvas for winter drawing.
    return snow_bank([image]) + image.tobytes()


def update_menu_manifest(names):
    path = Path(OUT) / 'manifest.json'
    if not path.exists():
        return
    records = json.loads(path.read_text())
    for name in sorted(names):
        asset = path.parent / name
        if not asset.exists():
            records.pop(name, None)
        else:
            data = asset.read_bytes()
            records[name] = {'source': 'Original menu artwork, palettes and font',
                             'required': True, 'bytes': len(data),
                             'sha256': hashlib.sha256(data).hexdigest()}
    path.write_text(json.dumps(records, indent=1) + '\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--menu-date', type=menu_date, metavar='YYYY-MM-DD',
                        help='bake the DOS menu for an explicit Gregorian date (default: standard)')
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument('--controls-only', action='store_true',
                       help='regenerate only key/pad dialogs and their overlays')
    modes.add_argument('--font-dialogs-only', action='store_true',
                       help='regenerate only font, dialogs and difficulty components')
    modes.add_argument('--components-only', action='store_true',
                       help='regenerate only main, difficulty and episode components')
    modes.add_argument('--component-oracle', metavar='REFERENCES',
                       help='compare existing banks with preserved full-screen CELs')
    args = parser.parse_args()
    if args.component_oracle:
        component_oracle(args.component_oracle)
        return
    retail.require(ORIG)
    os.makedirs(os.path.join(WORK, 'menus'), exist_ok=True)
    os.makedirs(OUT, exist_ok=True)
    orig, out = Path(ORIG), Path(OUT)
    menu = read_menu((orig / 'MENU.000').read_bytes(), args.menu_date)
    seasonal = menu['variant'] == 'winter'
    small = J.load_font(str(orig / 'FONTMN2.0FN'))
    palette = J.scale_palette(struct.iter_unpack('3B', menu['mainmenu']))
    key = packed_transparent_rgb(palette + TAG_PALETTE)
    partial = args.components_only or args.font_dialogs_only or args.controls_only
    if partial:
        previous = (json.loads((out / 'menus.json').read_text())
                    if (out / 'menus.json').exists() else {})
        if previous.get('variant', 'standard') != menu['variant']:
            parser.error('changing menu variant requires full menu generation')
    names = set()
    if not args.controls_only:
        pages = []
        for page, selections, members in component_indices(menu, small, args.font_dialogs_only):
            pages.append((page, selections, [emit_component(page, m, key) for m in members]))
            (out / (page + '.rgb6')).write_bytes(menu[page])
            names.update(page + ext for ext in ('.mcb0', '.mcb1', '.rgb6', '.snw'))
            if seasonal:
                (out / (page + '.snw')).write_bytes(snow_bank(selection_indices(members, selections)))
        component_banks(pages)
    if not args.components_only:
        dialog_screens(menu['background'], menu['highlight'], palette, small, key,
                       controls_only=args.controls_only, seasonal=seasonal)
        for name, *_ in dialog_screens_spec():
            if not args.controls_only or name in ('controls', 'joystick'):
                names.update((name + '.cel', name + '.snw'))
                if (out / (name + '-overlay.bin')).is_file():
                    names.add(name + '-overlay.bin')
        if not args.controls_only:
            font_bank(small, menu['mainmenu'])
            names.add('menufont.bin')
    if not seasonal:
        for name in names:
            if name.endswith('.snw'):
                (out / name).unlink(missing_ok=True)
    if partial:
        update_menu_manifest(names)
        return
    plasma((orig / 'FILE0001.EXE').read_bytes(), palette, seasonal)
    planets()
    manifest = {'source': 'MENU.000/FONTMN1.0FN/FONTMN2.0FN/FILE0001.EXE',
                'menu_date': args.menu_date.isoformat() if args.menu_date else None,
                'variant': menu['variant'], 'main_triples': menu['triples'],
                'canvas': [W, H], 'main_items': 6, 'difficulty_items': 4,
                'episode_items': 11, 'font_bank': 'menufont.bin',
                'plasma': 'native segment2:0549..08a7; sine segment11:0af0'}
    with open(os.path.join(OUT, 'menus.json'), 'w') as output:
        json.dump(manifest, output, indent=2)
        output.write('\n')
    update_menu_manifest(names | {'menus.json', 'menuplasma.bin', 'menuplasma.cel'})
    for obsolete in ('mainmenu.cel', 'difficulty.cel', 'cursor.cel'):
        path = os.path.join(OUT, obsolete)
        if os.path.exists(path):
            os.unlink(path)


if __name__ == '__main__':
    main()
