#!/usr/bin/env python3
"""Compile retail 0SC scripts and validate SCN3 runtime asset closure."""
import json
import os
import struct
from pathlib import Path, PurePosixPath

import jj1fmt as J
from jz_palette import rgb15

SCENE_CONTROL_MAGIC = b'CTL4'
SCENE_CONTROL_BYTES = 52
SCENE_METADATA_FIELDS = (
    'time', 'rate', 'animation_active', 'music', 'animation_slot',
    'background_brightness', 'transition', 'stop_music', 'clear_palette0_rgb555')


def scene_resources(data):
    reader = J.Reader(data, 19)
    table = reader.u32()
    starts = [reader.u32() for _ in range(reader.u16())]
    reader.seek(table)
    offsets = [reader.u32() for _ in range(reader.u16() + 1)]
    resources = {}
    for index, offset in enumerate(offsets):
        reader.seek(offset)
        length = reader.u16()
        if length == 0x4e41:
            resources[index] = animation(reader)
            continue
        kind = reader.u8()
        if kind in range(3, 8):
            width = reader.u16()
            height = reader.u8() if kind == 3 else reader.u16()
            # Kind3 streams carry one leading value before the pixels. DOS
            # captures show the picture starting at the second value.
            lead = 1 if kind == 3 else 0
            pixels = J.rle_decode(reader, width * height + lead, sized=False)
            resources[index] = ('image', width, height, pixels[lead:])
        else:
            reader.seek(offset)
            resources[index] = ('palette', J.load_palette(reader))
    return starts, resources


def _write_frame_run(pixels, position, values):
    first = min(len(values), 65536 - position)
    pixels[position:position + first] = values[:first]
    pixels[:len(values) - first] = values[first:]
    return (position + len(values)) & 65535


def _copy_frame_row(pixels, position, length):
    # Native REP-like row copies observe preceding writes, including long spans.
    for _ in range(length):
        pixels[position] = pixels[(position - 320) & 65535]
        position = (position + 1) & 65535
    return position


def update_frame(data, pixels, compact=False):
    """Decode native 7:0002 (FF) or 7:0117 (1L/][) in its 64KiB VGA owner."""
    if len(pixels) != 65536:
        raise ValueError('native scene decoder requires a 64KiB VGA work buffer')
    reader = J.Reader(data)
    position = 0
    chained = False
    while not reader.eof() and position < 64000:
        if compact:
            code = reader.u8()
            if code & 128:
                length = reader.u16() if code == 255 else ((code & 127) + 1)
                position = _copy_frame_row(pixels, position, length)
            elif code & 64:
                length = reader.u16() if code == 127 else ((code & 63) + 1)
                color = reader.u8()
                position = _write_frame_run(pixels, position, bytes([color]) * length)
            else:
                for color in reader.block(code + 1):
                    if color == 255:
                        color = pixels[(position - 320) & 65535]
                    pixels[position] = color
                    position = ((position + 1) & 65535)
            continue
        if not chained:
            skip = reader.u8()
            if skip == 255:
                skip += reader.u16()
            position = ((position + skip) & 65535)
        code = reader.u8()
        chained = bool(code & 128)
        count = (code & 127)
        if count >= 64:
            length = reader.u16() if count == 127 else (count - 64)
            color = reader.u8()
            if length == 0:
                return
            position = _write_frame_run(pixels, position, bytes([color]) * length)
        elif count >= 32:
            length = (count - 32)
            if length == 0:
                return
            position = _copy_frame_row(pixels, position, length)
        else:
            if count == 0:
                return
            position = _write_frame_run(pixels, position, reader.block(count))


def animation(reader):
    reader.u16()
    declared = reader.u16()
    sounds = []
    while True:
        tag = reader.u16()
        if tag == 0x4c53:
            reader.u16()
            sounds = [reader.block(reader.u8()).decode('ascii') for _ in range(reader.u8())]
        elif tag == 0x4c50:
            reader.u16()
            raw = reader.block(768)
            palette = J.scale_palette([tuple(raw[i:i + 3]) for i in range(0, 768, 3)])
            break
        else:
            raise ValueError('unknown animation preamble %04x' % tag)
    pixels = bytearray(65536)
    frames = []
    events = []
    while True:
        tag = reader.block(2)
        length = reader.u16()
        chunk = reader.block(length)
        if tag == b'_E':
            break
        if tag == b'11':
            pixels[:64000] = J.rle_decode(J.Reader(chunk), 64000, sized=False)
            frames.append(bytes(pixels[:64000]))
        elif tag == b'1L':
            update_frame(chunk, pixels, True)
            frames.append(bytes(pixels[:64000]))
        elif tag in (b'FF', b']['):
            update_frame(chunk, pixels, tag == b'][')
            frames.append(bytes(pixels[:64000]))
        elif tag == b'ST':
            events.append((len(frames) - 1, list(chunk)))
        elif tag == b'RR':
            pass
        elif tag == b'RC':
            # Loop delta: rebuilds the first frame for repeating animations.
            update_frame(chunk, pixels, False)
            if bytes(pixels[:64000]) != frames[0]:
                raise ValueError('animation loop does not return to its first frame')
        elif tag == b'\0\0':
            frames.append(bytes(pixels[:64000]))
            while reader.d[reader.tell():reader.tell() + 4] == b'\0\0\0\0':
                reader.skip(4)
                frames.append(bytes(pixels[:64000]))
        else:
            raise ValueError('unimplemented source animation tag %r' % tag)
    return ('animation', palette, frames, sounds, events, declared)


def scripts(data, starts):
    fonts = {}
    font_index = 0
    color = 0
    shadow = -1
    align = 0
    # FILE0001 7:3080 initializes DS:3b00 once per scene; opcode3F changes it
    # until another explicit selector, rather than resetting at each page.
    transition = 0
    pages = []
    for number, start in enumerate(starts):
        reader = J.Reader(data, start)
        end = starts[number + 1] if number + 1 < len(starts) else struct.unpack_from('<I', data, 19)[0]
        if reader.u8() != 0x50:
            raise ValueError('bad page tag')
        reader.u16()
        # FILE0001 7:2299 starts each page with navigation1 and no timeout.
        page = {'palette': reader.u16(), 'backgrounds': [], 'texts': [],
                'time': 256, 'animation': -1, 'rate': 0, 'animation_slot': 0,
                'animation_active': False, 'animation_x': 0, 'animation_y': 0,
                'music': '', 'transition': transition, 'background_brightness': 255}
        position = None
        rectangle = None
        spacing = None
        while reader.tell() < end:
            opcode = reader.u8()
            if opcode in (0x50, 0x3e, 0x45):
                break
            if opcode == 0x58:
                ident = reader.u16()
                # ORDER.0SC redeclares font 1 on its first page; the DOS
                # game keeps the first declaration (FONT2, not FONTINY).
                fonts.setdefault(ident, reader.block(reader.u8()).decode('ascii'))
            elif opcode == 0x4c:
                page['backgrounds'].append([reader.u16(), reader.u16(), reader.u16()])
            elif opcode == 0x46:
                font_index = reader.u16()
            elif opcode == 0x41:
                color = reader.u16()
            elif opcode == 0x47:
                position = [reader.u16(), reader.u16()]
            elif opcode == 0x57:
                rectangle = [reader.u16() for _ in range(4)]
            elif opcode == 0x5f:
                spacing = reader.s16()
            elif opcode == 0x4a:
                align = reader.u8()
            elif opcode == 0xdb:
                enabled, value = reader.u8(), reader.u8()
                shadow = value if enabled else -1
            elif opcode in (0x40, 0x5e):
                label = []
                for value in reader.block(reader.u8()):
                    if value in (0x8a, 0x8b):
                        count = len(starts) if value == 0x8a else number + 1
                        label.extend(int(digit) + 53 for digit in str(count))
                    else:
                        label.append(value)
                page['texts'].append({'font': fonts[font_index], 'text': label,
                                      'color': color, 'shadow': shadow, 'align': align,
                                      'position': position, 'rect': rectangle, 'spacing': spacing})
                position = rectangle = spacing = None
            elif opcode == 0x5d:
                page['time'] = reader.u16()
            elif opcode == 0xa6:
                page['animation_slot'] = reader.u8()
                page['animation_x'] = reader.u16()
                page['animation_y'] = reader.u16()
                page['rate'] = reader.u8() << 8
                page['animation'] = reader.u16()
            elif opcode == 0xa7:
                slot = reader.u8()
                if slot != page['animation_slot']:
                    raise ValueError('unsupported simultaneous scene animation slots')
                page['animation_active'] = True
            elif opcode == 0x2a:
                page['music'] = reader.block(reader.u8()).decode('ascii')
            elif opcode in (0x3f, 0x51):
                value = reader.u8()
                if opcode == 0x3f:
                    transition = value
                    page['transition'] = transition
            elif opcode == 0xb1:
                page['background_brightness'] = reader.u16()
            elif opcode in (0x4b, 0xd9):
                reader.skip(3)
            elif opcode in (0x23, 0x2d):
                page['yesno' if opcode == 0x23 else 'stop_music'] = True
            else:
                raise ValueError('unknown script opcode %02x at %d' % (opcode, reader.tell() - 1))
        pages.append(page)
    return pages


def draw_script_text(canvas, page, palette, original, font_cache):
    # Placement rules below were fitted to DOS captures of every text page.
    x = y = spacing = 0
    rect = [0, 0, 319, 200]
    center = 160
    for entry in page['texts']:
        name = entry['font']
        if name not in font_cache:
            font_cache[name] = J.load_font(os.path.join(original, name + '.0FN'))
        font = font_cache[name]
        if entry['position'] is not None:
            x, y = entry['position']
        if entry['rect'] is not None:
            rect = entry['rect']
            # DOS centers on half the box width without adding its left edge.
            center = (rect[2] - rect[0]) // 2
            x = y = 0
        if entry['spacing'] is not None:
            spacing = entry['spacing']
        text = entry['text']
        width = sum((font['glyphs'][code]['width'] + 1)
                    if code < len(font['glyphs']) and font['glyphs'][code]
                    else font['space_width'] for code in text)
        xx = x + rect[0]
        if entry['align'] == 1:
            xx += rect[2] - rect[0] - width
        elif entry['align'] == 2:
            # DOS halves the line width first, so odd widths round right.
            xx = x + center - width // 2
        yy = y + rect[1]
        ink = []
        for code in text:
            glyph = font['glyphs'][code] if code < len(font['glyphs']) else None
            if glyph is None:
                xx += font['space_width']
                continue
            for gy in range(glyph['height']):
                for gx in range(glyph['width']):
                    value = glyph['pixels'][gy * glyph['width'] + gx]
                    if not value:
                        continue
                    ink.append((xx + gx, yy + gy, value))
            xx += glyph['width'] + 1
        if entry['shadow'] >= 0:
            for px, py, value in ink:
                if 0 <= px - 1 < 320 and 0 <= py + 2 < 200:
                    canvas.putpixel((px - 1, py + 2), palette[entry['shadow']])
        for px, py, value in ink:
            if 0 <= px < 320 and 0 <= py < 200:
                # The DOS game adds the script colour to each glyph index.
                canvas.putpixel((px, py), palette[(entry['color'] + value) & 255])
        y += font['line_height'] + spacing


def background_palette(palette, brightness):
    """Retail b1 remaps background indices; it never dims the text palette."""
    if brightness == 255:
        return palette
    if not 0 <= brightness <= 255:
        raise ValueError('unsupported native background brightness %d' % brightness)
    native = [tuple(channel >> 2 for channel in color) for color in palette]
    result = []
    for color in native:
        target = tuple((channel * brightness) >> 8 for channel in color)
        # Original ENDEX full-frame capture: Manhattan distance, lowest-index tie.
        index = min(range(len(native)),
                    key=lambda candidate: sum(abs(native[candidate][channel] - target[channel])
                                              for channel in range(3)))
        result.append(palette[index])
    return result


SCENE_TRANSITIONS = (0, 2, 4)


def validate_scene_transition(transition):
    """Admit only transitions implemented by the shared native scene player."""
    if transition not in SCENE_TRANSITIONS:
        raise ValueError('unsupported native scene transition %d' % transition)


def _source_scene(original, source):
    data = (Path(original) / source).read_bytes()
    starts, resources = scene_resources(data)
    pages = scripts(data, starts)
    for page in pages:
        # Selector2 clears to raw index0 under the newly installed page palette.
        # Neither B1 background remapping nor animation palette replacement owns it.
        page['clear_palette0_rgb555'] = rgb15(resources[page['palette']][1][0])
        page.setdefault('stop_music', False)
    return pages, resources


def _scene_directory(program):
    """Read SCN3 page records and exact existing timelines, excluding controls."""
    if len(program) < 8 or program[:4] != b'SCN3':
        raise ValueError('invalid SCN3 header')
    count = struct.unpack_from('>I', program, 4)[0]
    if not count or count > (len(program) - 8) // 24:
        raise ValueError('invalid page directory')
    end = 8 + count * 24
    records, timelines = [], []
    for number in range(count):
        record = struct.unpack_from('>6I', program, 8 + number * 24)
        frames, rate, _, _, unique, offset = record
        if (not frames or not unique or unique > frames or offset != end
                or frames > (len(program) - end) // 4):
            raise ValueError('invalid frame directory')
        if rate > 65535 or rate % 256 or (frames > 1 and not rate):
            raise ValueError('invalid source frame rate')
        timeline = struct.unpack_from('>%dI' % frames, program, end)
        if any(frame >= unique for frame in timeline):
            raise ValueError('invalid timeline frame index')
        records.append(record)
        timelines.append(timeline)
        end += frames * 4
    return records, timelines, end


def encode_scene_controls(pages):
    """CTL4: music32 plus slot, brightness, selector, stop and raw palette0."""
    result = bytearray(SCENE_CONTROL_MAGIC)
    for page in pages:
        validate_scene_transition(page['transition'])
        if (not 0 <= page['animation_slot'] <= 7
                or not 0 <= page['background_brightness'] <= 255
                or not 0 <= page['clear_palette0_rgb555'] <= 32767):
            raise ValueError('invalid native scene control range')
        music = page['music']
        if music:
            stem, extension = os.path.splitext(music)
            if extension.upper() != '.PSM':
                raise ValueError('unsupported scene music ' + music)
            music = 'Jazz/MUS/' + stem.upper() + '.MUS'
        encoded = music.encode('ascii')
        if len(encoded) >= 32 or b'\0' in encoded:
            raise ValueError('scene music path exceeds native control slot')
        result.extend(struct.pack('>32s5I', encoded, page['animation_slot'],
                                  page['background_brightness'], page['transition'],
                                  int(page.get('stop_music', False)),
                                  page['clear_palette0_rgb555']))
    return bytes(result)


def encode_scene_program(pages, timelines):
    """Authoritative SCN3/CTL4 writer for full conversion and control migration."""
    if not pages or len(pages) != len(timelines):
        raise ValueError('scene pages and timelines disagree')
    result = bytearray(struct.pack('>4sI', b'SCN3', len(pages)))
    offset = 8 + len(pages) * 24
    for page, timeline in zip(pages, timelines):
        if len(timeline) != page['frames']:
            raise ValueError('scene frame count and timeline disagree')
        result.extend(struct.pack('>6I', page['frames'], page['rate'],
                                  page['time'], (2 if page.get('yesno') else
                                                int(page['animation_active'])),
                                  page['unique_frames'], offset))
        offset += len(timeline) * 4
    for timeline in timelines:
        result.extend(struct.pack('>%dI' % len(timeline), *timeline))
    result.extend(encode_scene_controls(pages))
    return bytes(result)


def _write_scene_program(output, source, prefix, pages, timelines):
    program = encode_scene_program(pages, timelines)
    metadata = [{key: value for key, value in page.items() if key != 'texts'}
                for page in pages]
    (Path(output) / (prefix + '.bin')).write_bytes(program)
    with (Path(output) / (prefix + '.json')).open('w') as file:
        json.dump(metadata, file, indent=2)
        file.write('\n')
    return {prefix + '.json': source + ' decoded native script pages',
            prefix + '.bin': source + ' SCN3 pages, Q8 rate, timeline and CTL4 controls'}


def regenerate_scene_controls(original, output, source, prefix):
    """Explicit CTL3-to-CTL4 metadata migration; never render or touch CEL/ANM."""
    pages, resources = _source_scene(original, source)
    previous = (Path(output) / (prefix + '.bin')).read_bytes()
    records, timelines, end = _scene_directory(previous)
    # This is the offline migration input, not a runtime compatibility path.
    magic = previous[end:end + 4]
    stride = {b'CTL3': 48, SCENE_CONTROL_MAGIC: SCENE_CONTROL_BYTES}.get(magic)
    if stride is None or len(previous) - end != 4 + len(records) * stride:
        raise ValueError(prefix + ': invalid control migration input')
    with (Path(output) / (prefix + '.json')).open() as file:
        metadata = json.load(file)
    if len(pages) != len(records) or len(metadata) != len(pages):
        raise ValueError(prefix + ': original and retained page counts disagree')
    updated = []
    for page, record, retained in zip(pages, records, metadata):
        frames = len(resources[page['animation']][2]) if page['animation'] >= 0 else 1
        if frames != record[0]:
            raise ValueError(prefix + ': original and retained frame counts disagree')
        page['frames'], page['unique_frames'] = record[0], record[4]
        entry = dict(retained)
        for key in SCENE_METADATA_FIELDS:
            entry[key] = page[key]
        entry['frames'], entry['unique_frames'] = record[0], record[4]
        updated.append(entry)
    # Preserve every retained timeline index and frame count. Source-derived
    # timing/control fields are the only program changes besides the new schema.
    return _write_scene_program(output, source, prefix, updated, timelines)


def is_scene_page_asset(name, prefix):
    """Recognize only generated numeric page/frame CEL or ANM owners."""
    if not name.startswith(prefix) or not name.endswith(('.cel', '.anm')):
        return False
    return all(part.isdigit() for part in name[len(prefix):-4].split('_'))


def validate_scene_assets(root, prefixes):
    """Validate actual SCN3/CTL4 programs and their required runtime files.

    root is a disc staging root; prefixes are disc-relative names without .bin,
    for example ('Jazz/startup',). JSON manifests are deliberately not consulted.
    Return sorted required disc-relative paths, or fail before disc packaging.
    Animated owners must be ANM5 streams matching the program's frame count.
    CTL4 transition selectors must be supported by the shared native player:
    selector0 fades through black, selector2 uses the original circular reveal
    and selector4 cuts.
    """
    from jz_scene_stream import validate_stream

    root = Path(root)
    required = set()
    missing = set()
    animations = {}

    def member(name):
        path = PurePosixPath(name)
        if not name or path.is_absolute() or '..' in path.parts or '\\' in name:
            raise ValueError('Invalid scene runtime path: ' + name)
        required.add(name)
        target = root / path
        if not target.is_file():
            missing.add(name)
        return target

    for prefix in prefixes:
        prefix = str(prefix)
        name = prefix + '.bin'
        target = member(name)
        if name in missing:
            continue
        program = target.read_bytes()

        def invalid(reason):
            raise ValueError(name + ': ' + reason)

        try:
            records, _, end = _scene_directory(program)
        except ValueError as error:
            invalid(str(error))
        pages = len(records)
        for number, record in enumerate(records):
            frames = record[0]
            asset = prefix + str(number) + ('.anm' if frames > 1 else '.cel')
            member(asset)
            if frames > 1:
                animations[asset] = frames
        if (program[end:end + 4] != SCENE_CONTROL_MAGIC
                or len(program) - end != 4 + pages * SCENE_CONTROL_BYTES):
            invalid('invalid CTL4 control directory')
        for number in range(pages):
            start = end + 4 + number * SCENE_CONTROL_BYTES
            control = program[start:start + SCENE_CONTROL_BYTES]
            music, slot, brightness, transition, stop, clear = struct.unpack('>32s5I', control)
            if (b'\0' not in music or slot > 7 or brightness > 255
                    or transition not in SCENE_TRANSITIONS or stop > 1 or clear > 32767):
                invalid('invalid native page controls')
            try:
                music = music.split(b'\0', 1)[0].decode('ascii')
            except UnicodeDecodeError:
                invalid('non-ASCII music path')
            if music:
                member(music)
    if missing:
        raise FileNotFoundError('Missing required scene assets: ' + ', '.join(sorted(missing)))
    for name, frames in animations.items():
        data = (root / name).read_bytes()
        try:
            validate_stream(data, frames)
        except ValueError as error:
            raise ValueError(name + ': ' + str(error)) from error
    return tuple(sorted(required))


def convert_scene(original, output, source, prefix, emit):
    from PIL import Image
    from jz_menus import indexed
    from jz_scene_stream import encode_stream, frame_rgb555_crcs
    pages, resources = _source_scene(original, source)
    fonts = {}
    manifest = {}
    timelines = []
    for number, page in enumerate(pages):
        resource = resources[page['palette']]
        palette = resource[1]
        validate_scene_transition(page['transition'])
        frames = [None]
        if page['animation'] >= 0:
            animation_data = resources[page['animation']]
            # DOS installs the page palette, not the copy inside the animation.
            frames = animation_data[2]
            page['sounds'] = animation_data[3]
            page['sound_events'] = animation_data[4]
        if page['animation_x'] or page['animation_y']:
            raise ValueError('unsupported nonzero native scene animation origin')
        page['frames'] = len(frames)
        backgrounds = background_palette(palette, page['background_brightness'])
        unique = {}
        canvases = []
        for pixels in frames:
            if pixels in unique:
                canvases.append(canvases[unique[pixels]])
                continue
            frame_key = pixels
            canvas = Image.new('RGB', (320, 200), backgrounds[0])
            if pixels is not None:
                canvas = indexed(pixels, 320, 200, backgrounds)
            for x, y, ident in page['backgrounds']:
                _, width, height, background_pixels = resources[ident]
                canvas.paste(indexed(background_pixels, width, height, backgrounds), (x, y))
            draw_script_text(canvas, page, palette, original, fonts)
            unique[frame_key] = len(canvases)
            canvases.append(canvas)
        name = prefix + str(number)
        if len(frames) > 1:
            with open(os.path.join(output, name + '.anm'), 'wb') as file:
                file.write(encode_stream(canvases, palette))
            manifest[name + '.anm'] = source + ' native scene page%d complete frame timeline' % number
            page['rgb555_crcs'] = frame_rgb555_crcs(canvases, palette)
        else:
            emit(name, canvases[0])
            manifest[name + '.cel'] = source + ' script page%d' % number
        timelines.append(list(range(len(frames))))
        page['unique_frames'] = len(frames)
    manifest.update(_write_scene_program(output, source, prefix, pages, timelines))
    # Retire old per-frame CELs only after all replacement page/program writes
    # succeed. The same numeric ownership rule is used by narrow regeneration.
    for existing in os.listdir(output):
        if is_scene_page_asset(existing, prefix) and existing not in manifest:
            os.unlink(os.path.join(output, existing))
    return manifest
