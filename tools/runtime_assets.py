"""Read-only shipping admission against current producer inputs and native wires."""
import importlib.util
import contextlib
import hashlib
import io
import json
from pathlib import Path, PurePosixPath
import re
import struct
import shutil


def identity(path):
    with Path(path).open('rb') as source:
        digest = hashlib.file_digest(source, 'sha256').hexdigest()
    return {'bytes': Path(path).stat().st_size, 'sha256': digest}


def fail(name, reason):
    raise ValueError('Runtime cohort is not current: %s: %s; regenerate the complete '
                     'asset cohort and rebuild normal LaunchMe before packaging' % (name, reason))


def member(root, name):
    path = PurePosixPath(name)
    if not name or path.is_absolute() or '..' in path.parts or '\\' in name:
        fail(name, 'invalid relative member')
    target = root / path
    if any(part.is_symlink() for part in (target, *target.parents)) or not target.is_file():
        fail(name, 'missing required regular member')
    return target


def exact(root, name, expected):
    if member(root, name).read_bytes() != expected:
        fail(name, 'payload differs from current original inputs/producer')


def private_producer(source_root, workspace, name):
    """Load an unmodified producer privately, with only private output paths."""
    tools = workspace / 'tools'
    tools.mkdir(parents=True, exist_ok=True)
    copy = tools / (name + '.py')
    shutil.copyfile(source_root / 'tools' / copy.name, copy)
    if identity(copy) != identity(source_root / 'tools' / copy.name):
        fail(copy.name, 'producer source changed while copying')
    spec = importlib.util.spec_from_file_location('_release_' + name, copy)
    module = importlib.util.module_from_spec(spec)
    import sys
    search_path = sys.path[:]
    try:
        spec.loader.exec_module(module)
    finally:
        sys.path[:] = search_path
    module.ORIG = str(source_root / 'orig/Jazz')
    module.OUT = str(workspace / 'takeme/Jazz')
    module.SRC_DIR = str(workspace / 'src')
    (workspace / 'src').mkdir(exist_ok=True)
    (workspace / 'takeme/Jazz').mkdir(parents=True, exist_ok=True)
    return module


def validate_packed_rows(data, width, height):
    """Bound the existing coded6 decoder's row offsets and packet reads."""
    from celpack import BitReader
    cursor = 0
    for _ in range(height):
        if cursor >= len(data):
            raise ValueError('truncated indexed CEL row')
        end = cursor + (data[cursor] + 2) * 4
        if end > len(data):
            raise ValueError('indexed CEL row offset outside PDAT')
        reader = BitReader(data, (cursor + 1) * 8)
        x = 0
        while reader.p < end * 8:
            if reader.p + 2 > end * 8:
                raise ValueError('indexed CEL packet header outside row')
            kind = reader.read(2)
            if not kind:
                break
            if reader.p + 6 > end * 8:
                raise ValueError('indexed CEL packet count outside row')
            count = reader.read(6) + 1
            x += count
            bits = count * 6 if kind == 1 else 6 if kind == 3 else 0
            if x > width or reader.p + bits > end * 8:
                raise ValueError('indexed CEL packet outside row/geometry')
            reader.p += bits
        cursor = end
    if cursor != len(data):
        raise ValueError('indexed CEL PDAT trailing row bytes')


def validate_indexed(data, magic, expected=None, cache_owner=None):
    """Decode the current wire and optionally compare original full-index pixels."""
    from celpack import decode_packed
    counts = {b'TBK2': 256, b'SBK2': 256, b'GDB3': 119, b'MDB2': 1}
    if magic not in counts or (magic != b'SBK2' and cache_owner is not None):
        raise ValueError('invalid indexed bank identity or cache owner')
    count = counts[magic]
    if len(data) < 8 + count * 8 or struct.unpack_from('>4sHH', data) != (
            magic, count, 0 if cache_owner is None else cache_owner + 1):
        raise ValueError('obsolete/invalid %s directory or cache owner' % magic.decode())
    capacities = {b'TBK2': 512 * 1024, b'SBK2': 336 * 1024,
                  b'GDB3': 49152, b'MDB2': 8192}
    if len(data) > capacities[magic]:
        raise ValueError('indexed bank exceeds native resident owner')
    previous = 8 + count * 8
    present = set()
    for slot in range(count):
        offset, size = struct.unpack_from('>II', data, 8 + slot * 8)
        if not size:
            if offset:
                raise ValueError('empty indexed member has an offset')
            continue
        present.add(slot)
        if offset != previous or size < 8 or size % 4 or offset + size > len(data):
            raise ValueError('indexed member bounds/order/alignment')
        payload = data[offset:offset + size]
        width, height, layers, masked = struct.unpack_from('>4H', payload)
        if not 0 < width <= 2048 or not 0 < height <= 1024 or layers > 8 or masked > 1:
            raise ValueError('indexed member geometry/flags')
        if magic == b'GDB3' and masked:
            raise ValueError('GDB3 glyph cannot own a masked cache')
        pixels = [None] * (width * height)
        end = 8 + layers * 12
        if end > size:
            raise ValueError('indexed layer directory bounds')
        group_before = -1
        for layer in range(layers):
            group, reserved, start, length = struct.unpack_from('>HHII', payload, 8 + layer * 12)
            if not group_before < group < 8 or reserved or start != end or start + length > size or length < 88:
                raise ValueError('indexed layer bounds/order')
            cel = payload[start:start + length]
            if (cel[:4] != b'CCB ' or struct.unpack_from('>I', cel, 4)[0] != 80
                    or cel[80:84] != b'PDAT' or struct.unpack_from('>I', cel, 84)[0] != length - 80
                    or struct.unpack_from('>II', cel, 72) != (width, height)
                    or struct.unpack_from('>I', cel, 12)[0] & 0x30 != 0x30
                    or struct.unpack_from('>I', cel, 64)[0] & 0x17 != 4):
                raise ValueError('indexed CEL wire/geometry')
            validate_packed_rows(cel[88:], width, height)
            decoded = decode_packed(cel[88:], width, height, 6)
            for position, code in enumerate(value for row in decoded for value in row):
                if code is not None:
                    if code > 31 or pixels[position] is not None:
                        raise ValueError('indexed layer overlap/P-mode')
                    pixels[position] = group * 32 + code
            group_before, end = group, start + length
        if end != size:
            raise ValueError('indexed member trailing bytes')
        if expected is not None:
            if slot not in expected:
                raise ValueError('unexpected indexed member ID %d' % slot)
            w, h, source, key, source_masked = expected[slot]
            wanted = [None if value == key else value for value in source]
            if (width, height, masked) != (w, h, int(source_masked)) or pixels != wanted:
                raise ValueError('indexed member %d differs from original full-index source' % slot)
        previous = offset + size
    if previous != len(data) or (expected is not None and present != set(expected)):
        raise ValueError('indexed bank extent/missing source member IDs')
    if magic == b'GDB3' and present != set(range(count)):
        raise ValueError('GDB3 requires119 genuine glyph members')


def validate_terrain(data, expected=None):
    """Decode PTB1 independently; expected is original 32x32 rasters or None by slot."""
    if len(data) < 528:
        raise ValueError('PTB1 truncated header or slot directory')
    magic, slots, opaque, count, payload, reserved = struct.unpack_from('>4s3HIH', data)
    if ((magic, slots, payload, reserved) != (b'PTB1', 256, 528, 0)
            or not 0 <= opaque <= count <= 240):
        raise ValueError('PTB1 header identity, counts, offset or reserved padding')
    if len(data) != payload + opaque * 1024 + (count - opaque) * 1152:
        raise ValueError('PTB1 exact extent; no trailing padding allowed')
    owners = struct.unpack_from('>256H', data, 16)
    if any(owner != 0xffff for owner in owners[240:]):
        raise ValueError('PTB1 reserved slots 240..255 must be absent')
    if any(count <= owner < 0xfffe for owner in owners):
        raise ValueError('PTB1 slot owner outside dictionary')
    if {owner for owner in owners if owner < count} != set(range(count)):
        raise ValueError('PTB1 unreferenced dictionary ID')

    decoded = []
    view = memoryview(data)
    cursor = payload
    for identifier in range(count):
        end = cursor + 1024
        coverage = None
        if identifier >= opaque:
            coverage = data[end:end + 128]
            if coverage in (bytes(128), b'\xff' * 128):
                raise ValueError('PTB1 mixed entry needs both covered and keyed pixels')
        pixels = bytearray()
        for high, low in struct.iter_unpack('>HH', view[cursor:end]):
            for shift in (0, 4, 8, 12):
                index = ((low >> shift) & 15) | (((high >> shift) & 15) << 4)
                position = len(pixels)
                if coverage is not None and not (coverage[position // 8] & (1 << (position % 8))):
                    if index:
                        raise ValueError('PTB1 nonzero padding in uncovered lane')
                    pixels.append(127)
                else:
                    if index == 127:
                        raise ValueError('PTB1 covered index 127')
                    pixels.append(index)
        raster = bytes(pixels)
        if identifier not in (0, opaque) and raster <= decoded[-1]:
            raise ValueError('PTB1 dictionary must be unique and ordered within each class')
        decoded.append(raster)
        cursor = end + (128 if coverage is not None else 0)

    if expected is not None:
        if len(expected) > 240:
            raise ValueError('PTB1 original source exceeds authored slot range')
        all_key = bytes([127]) * 1024
        for slot, owner in enumerate(owners):
            source = expected[slot] if slot < len(expected) else None
            if source is None:
                if owner != 0xffff:
                    raise ValueError('unexpected PTB1 source member ID %d' % slot)
            elif owner == 0xffff:
                raise ValueError('missing PTB1 source member ID %d' % slot)
            elif (all_key if owner == 0xfffe else decoded[owner]) != bytes(source):
                raise ValueError('PTB1 source member %d differs from original full-index source' % slot)


def _validate_qpn(data):
    """Independently walk every QPN3 ID and recover opaque original indices."""
    if len(data) < 16:
        raise ValueError('QPN3 truncated header')
    magic, width, height, count, rows, map_bytes = struct.unpack_from('>4sHHHHI', data)
    if (magic, width, height, rows) != (b'QPN3', 336, 32, 32) or not 1 <= count <= 2688:
        raise ValueError('QPN3 identity/geometry/dictionary count')
    offset_start = 16 + count * 4
    map_start = offset_start + rows * 2
    map_end = map_start + map_bytes
    if (len(data) != ((map_end + 3) & ~3) or map_end > len(data)
            or any(data[map_end:])):
        raise ValueError('QPN3 exact extent/zero alignment padding')
    if map_start > len(data):
        raise ValueError('QPN3 dictionary/offset bounds')
    dictionary = [struct.unpack_from('>I', data, 16 + index * 4)[0]
                  for index in range(count)]
    if len(set(dictionary)) != count:
        raise ValueError('QPN3 duplicate dictionary pair')
    offsets = [struct.unpack_from('>H', data, offset_start + row * 2)[0]
               for row in range(rows)]
    if (offsets[0] != 0 or offsets[-1] >= map_bytes
            or any(left >= right for left, right in zip(offsets, offsets[1:]))):
        raise ValueError('QPN3 row offsets must start0 and strictly increase')
    frequencies = [0] * count
    pixels = bytearray()
    for row, offset in enumerate(offsets):
        cursor = map_start + offset
        end = map_start + (offsets[row + 1] if row + 1 < rows else map_bytes)
        if end > map_end:
            raise ValueError('QPN3 row outside map')
        for _ in range(84):
            if cursor >= end:
                raise ValueError('QPN3 truncated row ID')
            first = data[cursor]
            cursor += 1
            if first & 128:
                if cursor >= end:
                    raise ValueError('QPN3 truncated two-byte ID')
                identifier = ((first & 127) << 8) | data[cursor]
                cursor += 1
                if identifier < 128:
                    raise ValueError('QPN3 nonminimal two-byte ID')
            else:
                identifier = first
            if identifier >= count:
                raise ValueError('QPN3 dictionary ID outside range')
            frequencies[identifier] += 1
            pair = dictionary[identifier]
            low, high = pair >> 16, pair & 65535
            for pixel in range(4):
                shift = pixel * 4
                pixels.append(((low >> shift) & 15) | (((high >> shift) & 15) << 4))
        if cursor != end:
            raise ValueError('QPN3 row must contain exactly84 quads')
    if (not all(frequencies)
            or list(range(count)) != sorted(range(count),
                                            key=lambda index: (-frequencies[index], dictionary[index]))):
        raise ValueError('QPN3 dictionary frequency/numeric order or unused pair')
    return bytes(pixels)


def validate_hud(data, expected=None):
    """Return None or raise ValueError; expected maps original IDs to source tuples.

    Each optional source tuple is (width, height, pixels, key, masked), matching
    validate_indexed. All120 original IDs are required, including opaque PANEL42.
    """
    if len(data) < 32 or len(data) > 49152:
        raise ValueError('HDB3 header/unchanged resident owner bounds')
    magic, count, panel_id, glyph_offset, glyph_bytes, panel_offset, panel_bytes, zero0, zero1 = (
        struct.unpack_from('>4sHH6I', data))
    glyph_end = glyph_offset + glyph_bytes
    if ((magic, count, panel_id, glyph_offset, zero0, zero1) != (b'HDB3', 120, 42, 32, 0, 0)
            or glyph_bytes < 8 + 119 * 8 or glyph_bytes % 4
            or glyph_end > len(data) or panel_offset != ((glyph_end + 3) & ~3)
            or any(data[glyph_end:panel_offset]) or panel_bytes < 16
            or panel_offset + panel_bytes != len(data)):
        raise ValueError('HDB3 identity/member ownership/section bounds')
    if expected is not None:
        if set(expected) != set(range(120)):
            raise ValueError('HDB3 source comparison requires all120 original IDs')
        glyphs = {index if index < 42 else index - 1: source
                  for index, source in expected.items() if index != 42}
    else:
        glyphs = None
    try:
        validate_indexed(data[glyph_offset:glyph_end], b'GDB3', glyphs)
        pixels = _validate_qpn(data[panel_offset:])
        if expected is not None:
            width, height, source, key, masked = expected[42]
            if (width, height, key, bool(masked)) != (336, 32, None, False) or pixels != bytes(source):
                raise ValueError('QPN3 differs from opaque original PANEL indices')
    except (struct.error, IndexError) as error:
        raise ValueError('HDB3 truncated embedded wire') from error


def validate_manifest(root, name):
    """Production manifests are dictionaries of entries, not version wrappers."""
    records = json.loads(member(root, name).read_text())
    if not isinstance(records, dict):
        fail(name, 'expected production entry dictionary')
    for path, record in records.items():
        target = member(root, path)
        if isinstance(record, dict):
            actual = identity(target)
            for key in ('bytes', 'sha256'):
                if key in record and actual[key] != record[key]:
                    fail(path, 'production manifest %s mismatch' % key)
        elif not isinstance(record, str):
            fail(name, 'invalid production entry for ' + path)
    return records


def reject_retired(root):
    fixed = {'evanims.bin', 'evmanifest.json', 'episode.cel', 'title.cel', 'panel.cel',
             'mainchar.json', 'mainmenu.cel', 'difficulty.cel', 'cursor.cel',
             'bonuspal.bin', 'bonustiles.bin', 'bonusmasks.bin', 'bonusbg.cel'}
    patterns = (r'tiles\d{3}\.(?:cel|json)', r'(?:events\d{3}(?:_\d{3})?/|boss/)?ev\d{3}\.cel',
                r'mc\d{3}\.cel', r'ende[1-9x]\.cel', r'bonuss\d{3}\.cel',
                r'(?:setup|load|save|controls|joystick|gameoptions)-overlay\.cel',
                r'Bonus/[^/]+/(?:(?:tiles|masks|pal|map)\.bin|(?:bga?|s\d{3})\.cel)')
    for path in root.rglob('*'):
        name = path.relative_to(root).as_posix()
        if (name in fixed or name.endswith('.bin.nib') or name.endswith('/sprites.bin.pal')
                or any(re.fullmatch(pattern, name) for pattern in patterns)):
            fail(name, 'retired generated runtime companion remains')


def validate_catalog(root, source_root, converter, levels):
    starts = converter.episode_starts(levels)
    if len(levels) != 79 or len(starts) != 10:
        fail('levels.json', 'current source catalog must contain all79 levels and10 episodes')
    with contextlib.redirect_stdout(io.StringIO()):
        converter.write_level_manifest(levels, starts)
        converter.write_leveltable(levels, starts)
    expected = json.loads((Path(converter.OUT) / 'levels.json').read_text())
    if json.loads(member(root, 'levels.json').read_text()) != expected:
        fail('levels.json', 'catalog/routes/music/absent-sprite metadata differ from current sources')
    for name in ('levels_gen.h', 'levels_meta_gen.h'):
        exact(source_root, 'src/' + name, (Path(converter.SRC_DIR) / name).read_bytes())
    return expected


def validate_cel_wire(data):
    """Validate bounded Portfolio chunks for artwork with no pure source encoder."""
    cursor = 0
    chunks = {}
    while cursor < len(data):
        if len(data) - cursor < 8:
            raise ValueError('truncated CEL chunk header')
        magic, size = struct.unpack_from('>4sI', data, cursor)
        if size < 8 or size % 4 or cursor + size > len(data) or magic in chunks:
            raise ValueError('CEL chunk bounds/alignment/duplicate')
        chunks[magic] = data[cursor:cursor + size]
        cursor += size
    ccb = chunks.get(b'CCB ', b'')
    if len(ccb) != 80 or len(chunks.get(b'PDAT', b'')) <= 8:
        raise ValueError('missing required CEL CCB/PDAT')
    width, height = struct.unpack_from('>II', ccb, 72)
    if not 0 < width <= 2048 or not 0 < height <= 1024:
        raise ValueError('CEL geometry outside native preamble')
    plut = chunks.get(b'PLUT')
    if plut is not None and (len(plut) < 12 or struct.unpack_from('>I', plut, 8)[0] > 256
                             or 12 + 2 * struct.unpack_from('>I', plut, 8)[0] != len(plut)):
        raise ValueError('CEL PLUT extent')


def validate_menu_assets(root, M):
    """Admit the selected artwork from original indexed rasters, without 3it."""
    import jj1fmt as J
    manifest = json.loads(member(root, 'menus.json').read_text())
    if not isinstance(manifest, dict) or 'menu_date' not in manifest:
        fail('menus.json', 'missing explicit menu date policy')
    requested = manifest['menu_date']
    try:
        when = None if requested is None else M.menu_date(requested)
    except (TypeError, ValueError) as error:
        fail('menus.json', str(error))
    orig = Path(M.ORIG)
    menu = M.read_menu((orig / 'MENU.000').read_bytes(), when)
    if (manifest.get('variant') != menu['variant'] or
            manifest.get('main_triples') != menu['triples']):
        fail('menus.json', 'date/variant does not match original menu layout')
    required = set()  # menus.json is admission metadata, not a disc member.
    seasonal = menu['variant'] == 'winter'
    small = J.load_font(str(orig / 'FONTMN2.0FN'))

    def read(name):
        required.add('Jazz/' + name)
        return member(root, name).read_bytes()

    def check(name, expected):
        if read(name) != expected:
            fail(name, 'payload differs from original menu source')

    for name, pixels in M.indexed_dialog_overlays(small):
        path = name + '-overlay.bin'
        try:
            validate_indexed(read(path), b'MDB2', {0: (M.W, M.H, pixels, M.OVERLAY_KEY, False)})
        except (ValueError, struct.error, IndexError) as error:
            fail(path, str(error))
    M.font_bank(small, menu['mainmenu'])
    check('menufont.bin', (Path(M.OUT) / 'menufont.bin').read_bytes())
    for page, selections, expected in M.component_indices(menu, small):
        count = len(expected)
        check(page + '.rgb6', menu[page])
        components = []
        for bank_index, capacity in enumerate(M.COMPONENT_BANK_CAPACITIES):
            name = '%s.mcb%d' % (page, bank_index)
            if len(components) == count:
                if (root / name).exists():
                    fail(name, 'surplus component bank')
                break
            try:
                components.extend(M.validate_component_bank(
                    read(name), len(components), selections, count, capacity))
            except (ValueError, struct.error, IndexError) as error:
                fail(name, str(error))
        M.validate_component_page(page, selections, components)
        for actual, layer in zip(components, expected, strict=True):
            if any(actual[k] != layer[k] for k in ('kind', 'index', 'x', 'y')):
                fail(page, 'component painter geometry differs from original')
            M.verify_menu_pixels(page, actual['pixels'], layer['image'], range(256, 512), layer['opaque'])
        if seasonal:
            check(page + '.snw', M.snow_bank(M.selection_indices(expected, selections)))
    palette = J.scale_palette(struct.iter_unpack('3B', menu['mainmenu']))
    words = [((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3) for r, g, b in palette]
    for name, image in M.dialog_indices(menu['background'], menu['highlight'], palette, small):
        _, _, pixels = M.decode_component_cel(read(name + '.cel'))
        M.verify_menu_pixels(name, pixels, image, words)
        if seasonal:
            check(name + '.snw', M.dialog_snow_bank(image))

    plasma = M.plasma_data((orig / 'FILE0001.EXE').read_bytes(), palette, seasonal)
    check('menuplasma.bin', plasma)
    cel = read('menuplasma.cel')
    validate_cel_wire(cel)
    if (cel[:4] != b'CCB ' or struct.unpack_from('>4I', cel, 64) !=
            (0x31c5, 0x26109f, 160, 200) or cel[80:] !=
            struct.pack('>4sI', b'PDAT', 32008) + bytes([16]) * 32000 +
            struct.pack('>4sII', b'PLUT', 76, 32) + plasma[:32] + bytes(32)):
        fail('menuplasma.cel', 'coded8 geometry, initial raster or original palette mismatch')
    for path in root.glob('*.snw'):
        if 'Jazz/' + path.name not in required:
            fail(path.name, 'unexpected menu snow bank' if seasonal else 'winter snow bank in standard cohort')
    return required


def validate_music_assets(source_root, stage, workspace):
    """Bind every source PSM to its current producer and exact staged MUS bytes."""
    source_root, stage = Path(source_root), Path(stage)
    M = private_producer(source_root, Path(workspace), 'musenc')
    root = stage / 'Jazz'
    name = 'MUS/manifest.json'
    try:
        records = json.loads(member(root, name).read_text())
    except (OSError, UnicodeError, json.JSONDecodeError) as error:
        fail(name, 'invalid music provenance manifest: %s' % error)
    if not isinstance(records, dict):
        fail(name, 'expected a track-to-provenance dictionary')

    sources = {}
    for source in sorted((source_root / 'orig/Jazz').glob('*.PSM')):
        track = source.stem.upper()
        if track in sources:
            fail(name, 'duplicate uppercase source PSM track ' + track)
        try:
            sources[track] = identity(source)
        except OSError as error:
            fail(source.name, str(error))
    # The manifest is build-time admission evidence and is never a disc member.
    required = set()
    if set(records) != set(sources):
        missing = sorted(set(sources) - set(records))
        extra = sorted(set(records) - set(sources))
        fail(name, 'manifest cohort mismatch (missing=%s extra=%s)' % (missing, extra))

    try:
        converter = identity(source_root / 'tools/musenc.py')
        producer = identity(source_root / 'tools/psm2wav')
    except OSError as error:
        fail('music producer identity', str(error))
    for track in sorted(sources):
        record = records[track]
        if not isinstance(record, dict):
            fail(name, 'invalid provenance record for ' + track)
        expected = {
            'source_file_bytes': sources[track]['bytes'],
            'source_sha256': sources[track]['sha256'],
            'renderer': M.RENDERER,
            'renderer_revision': M.RENDER_REVISION,
            'renderer_format_flags': M.RENDER_FORMAT_FLAGS,
            'channels': M.CHANNELS,
            'rate_hz': M.RATE_HZ,
            'producer_file_bytes': producer['bytes'],
            'producer_sha256': producer['sha256'],
            'converter_file_bytes': converter['bytes'],
            'converter_sha256': converter['sha256'],
        }
        for key, value in expected.items():
            if record.get(key) != value:
                fail('MUS/' + track + '.MUS', '%s differs from current source/renderer/producer' % key)
        member_name = 'MUS/' + track + '.MUS'
        target = member(root, member_name)
        try:
            rate, channels, pcm_bytes, actual = M.read_mus_header(target, with_identity=True)
        except (OSError, ValueError, struct.error) as error:
            fail(member_name, str(error))
        if (rate, channels) != (M.RATE_HZ, M.CHANNELS):
            fail(member_name, 'canonical renderer configuration mismatch')
        expected = {
            'container': M.CONTAINER,
            'canonical_pcm_bytes': pcm_bytes,
            'mus_payload_bytes': M.mus_payload_bytes(pcm_bytes),
            'mus_file_bytes': actual['bytes'],
            'mus_sha256': actual['sha256'],
        }
        for key, value in expected.items():
            if record.get(key) != value:
                fail(member_name, '%s differs from exact staged MUS identity' % key)
        required.add('Jazz/' + member_name)
    return required


def validate_assets(source_root, stage, workspace):
    """Write metadata only into an owned workspace; never convert artwork."""
    import jz_bonus as B
    import jj1fmt as J
    from jz_scene import validate_scene_assets
    source_root, stage = Path(source_root), Path(stage)
    for name in ('jz_bonus', 'jz_fonts', 'jz_convert', 'jj1fmt', 'jz_palette', 'jz_loading',
                 'jz_menus', 'jz_menu_dac', 'celpack', 'jz_scene', 'jz_scene_stream', 'musenc'):
        module = __import__(name)
        if Path(module.__file__).resolve().parent != (source_root / 'tools').resolve():
            fail(name, 'producer dependency was imported outside the selected source root')
    C = private_producer(source_root, Path(workspace), 'jz_convert')
    M = private_producer(source_root, Path(workspace), 'jz_menus')
    F = private_producer(source_root, Path(workspace), 'jz_fonts')
    root = stage / 'Jazz'
    reject_retired(root)
    core_manifest = validate_manifest(root, 'manifest.json')
    validate_manifest(root, 'Bonus/manifest.json')
    levels = C.discover_levels()
    groups = C.event_sprite_groups(levels)
    catalog = validate_catalog(root, source_root, C, levels)
    required = set()

    def check(name, expected):
        exact(root, name, expected)
        required.add('Jazz/' + name)

    tile_owners = {}
    for entry in levels:
        name = entry['tiles']
        sources = entry.get('tile_sources')
        owner = (entry['tiles_ext'], None if sources is None else tuple(sources))
        if name in tile_owners:
            if tile_owners[name] != owner:
                fail(name, 'shared PTB1 name has incompatible original tile routes')
        else:
            blocks, tiles = C.load_native_tiles(entry['tiles_ext'], sources)
            try:
                validate_terrain(member(root, name).read_bytes(), tiles)
            except ValueError as error:
                fail(name, str(error))
            required.add('Jazz/' + name)
            check(name + '.pal', C._encode_block_palette(blocks))
            tile_owners[name] = owner
        with contextlib.redirect_stdout(io.StringIO()):
            C.convert_level(entry)
        check(entry['jlv'], (Path(C.OUT) / entry['jlv']).read_bytes())
        check(entry['event_anims'][5:], C.encode_event_anims(entry, groups[entry['sprite_dir']]))
        required.add(entry['music'])
    for directory, group in groups.items():
        expected = {}
        for slot in group['present']:
            record = group['bank']['sprites'][slot]['rec']
            expected[slot] = (record['width'], record['height'], record['pixels'], J.SKEY, record['masked'])
        name = directory[5:] + '/sprites.bin'
        try:
            validate_indexed(member(root, name).read_bytes(), b'SBK2', expected, group['cache_owner'])
        except (ValueError, struct.error, IndexError) as error:
            fail(name, str(error))
        required.add('Jazz/' + name)
    with contextlib.redirect_stdout(io.StringIO()):
        C.convert_guardians()
        C.convert_demo_macros()
    for name in ('guardians.bin', 'demo_macro1.bin', 'demo_macro2.bin',
                 'demo_macro3.bin', 'demo_macro4.bin'):
        check(name, (Path(C.OUT) / name).read_bytes())
    check('loading.bin', C.build_loading_bank(C.ORIG, levels))
    check('native_hud.bin', F.build_native_hud())
    with contextlib.redirect_stdout(io.StringIO()):
        F.convert_hud()
    produced_hud = (Path(F.OUT) / 'hud.bin').read_bytes()
    actual_hud = member(root, 'hud.bin').read_bytes()
    try:
        expected_hud = {
            index: (width, height, pixels, key, False)
            for index, (_, width, height, pixels, _, key) in
            enumerate(F._native_hud_members())
        }
        validate_hud(produced_hud, expected_hud)
        validate_hud(actual_hud, expected_hud)
    except (ValueError, struct.error, IndexError) as error:
        fail('hud.bin', str(error))
    check('hud.bin', produced_hud)
    if json.loads(member(root, 'hud.json').read_text()) != json.loads((Path(F.OUT) / 'hud.json').read_text()):
        fail('hud.json', 'HDB3/HIX2 typed source-member metadata mismatch')
    history, history_manifest = B.encode_native_history()
    check('Bonus/history.bnh', history)
    if json.loads(member(root, 'Bonus/history-manifest.json').read_text()) != history_manifest:
        fail('Bonus/history-manifest.json', 'source metadata mismatch')
    maps = [B.parse_map_raw(str(Path(B.ORIG) / ('BONUSMAP.%03d' % number))) for number in range(B.NMAPS)]
    check('bonusdata.bin', B.encode_map_data(maps))
    check('Bonus/sky.bin', B.read_native_sky())
    import jz_sfx as S
    sound_output = Path(workspace) / 'sfx.bin'
    sound_header = Path(workspace) / 'sfx_gen.h'
    sound_manifest = Path(workspace) / 'sfx.json'
    with contextlib.redirect_stdout(io.StringIO()):
        S.convert(source_root / 'orig/Jazz', sound_output, sound_manifest, sound_header)
    check('sfx.bin', sound_output.read_bytes())
    exact(source_root, 'src/sfx_gen.h', sound_header.read_bytes())
    if json.loads(member(source_root, 'tools/sfx_manifest.json').read_text()) != json.loads(sound_manifest.read_text()):
        fail('tools/sfx_manifest.json', 'source/binding/clip metadata mismatch')
    sprites = B.parse_bank()
    used = set(range(B.FONT_BASE, B.FONT_BASE + B.FONT_COUNT))
    for record in maps:
        for slot in range(B.BANIMS):
            animation = record['anims'][slot * 64:(slot + 1) * 64]
            if animation[6] > 57:
                fail('bonusdata.bin', 'invalid original animation frame count')
            used.update(animation[7:7 + animation[6]])
    for slot in sorted(used):
        if slot >= len(sprites) or sprites[slot].get('blank'):
            fail('BONUS.000', 'missing required original Bonus sprite ID %d' % slot)
        rec = sprites[slot]
        if not rec.get('masked'):
            check('Bonus/s%03d.cel' % slot, B.indexed_cel(
                rec['pixels'], rec['coverage'], rec['width'], rec['height']))
    check('Bonus/masked.bin', B.encode_masked_bank(sprites))
    for tileset in sorted(set(B.TILESETS)):
        background, palette, tiles = B.parse_tileset(tileset)
        prefix = 'Bonus/' + tileset + '/'
        check(prefix + 'tiles.btb', B.encode_tile_bundle(tiles))
        layers = B.background_layers(background)
        check(prefix + 'dac.bin', bytes([len(layers)]) + palette)
        for number, colors in enumerate(layers):
            check(prefix + 'bg%d.cel' % number, B.indexed_cel(
                background, bytes(v in colors for v in background), 512, 20))
    required.update(validate_menu_assets(root, M))
    for source in sorted(Path(M.ORIG).glob('PLANET.*')):
        name = 'planet' + source.name[-3:] + '.bin'
        data = member(root, name).read_bytes()
        if len(data) < M.PLANET_HEADER_BYTES or struct.unpack_from('>4sI', data) != (b'PLN2', 3):
            fail(name, 'invalid PLN2 header')
        end = M.PLANET_HEADER_BYTES
        for slot in range(3):
            offset, length = struct.unpack_from('>II', data, 8 + slot * 8)
            if offset != end or not length or offset + length > len(data):
                fail(name, 'invalid PLN2 member offsets')
            validate_cel_wire(data[offset:offset + length])
            end = (offset + length + 3) & ~3
        if end != len(data):
            fail(name, 'invalid PLN2 total extent')
        required.add('Jazz/' + name)
    required.update(validate_scene_assets(stage, C.runtime_scene_prefixes(catalog['levels'])))
    required.update(validate_music_assets(source_root, stage, workspace))
    for name in sorted(required):
        target = member(stage, name)
        if name.endswith('.cel'):
            try:
                validate_cel_wire(target.read_bytes())
            except (ValueError, struct.error) as error:
                fail(name, str(error))
    if any(name[5:] not in core_manifest for name in required
           if name.startswith('Jazz/') and (name.endswith('.jlv') or name.endswith('/sprites.bin') or '/events/' in name)):
        fail('manifest.json', 'missing current level/sprite/animation producer entries')
    return {'level_count': len(levels), 'episode_count': len(catalog['episodes']),
            'required_members': {name: identity(stage / name) for name in sorted(required)},
            'levels_header': identity(source_root / 'src/levels_gen.h'),
            'levels_metadata_header': identity(source_root / 'src/levels_meta_gen.h'),
            'producers': {path.name: identity(path) for path in sorted((source_root / 'tools').glob('*.py'))},
            'comparison_scope': 'Original-exact indexed pixels, palettes, metadata, HUD, Bonus maps/history/tiles, SFX, menu font/overlays; manifest-hashed Bonus artwork; scene wire and dependency closure; source/renderer/producer-bound exact music'}


def build_inputs(root, source, sdk):
    """A conservative compile-input superset, not a postlink source seal."""
    paths = {root / 'Makefile', root / 'tools/release.py', root / 'tools/runtime_assets.py', source}
    for pattern in ('*.h', '*.hpp', '*.inc', '*.c', '*.cpp', '*.s'):
        paths.update((root / 'src').rglob(pattern))
    paths.update(path for path in (sdk / 'include').rglob('*') if path.is_file())
    return {str(path.absolute()): identity(path) for path in sorted(paths)}


def checked_inputs(records):
    for name, expected in records.items():
        path = Path(name)
        if not path.is_file() or identity(path) != expected:
            fail(name, 'compiled input/tool/object changed since its actual build command')


def receipt_path(obj):
    return Path(str(obj) + '.receipt.json')


def object_begin(root, obj, source, argv, sdk):
    obj, source, sdk = Path(obj), Path(source), Path(sdk)
    valid_tail = (['-c', str(source), '-o', str(obj)] if source.suffix != '.s'
                  else [str(source), '-o', str(obj)])
    if not argv or argv[-len(valid_tail):] != valid_tail:
        fail(str(obj), 'compile receipt does not describe the actual compile command')
    tool = shutil.which(argv[0])
    if tool is None:
        fail(argv[0], 'compiler tool is not available')
    receipt_path(obj).unlink(missing_ok=True)
    pending = {'kind': 'make-object-inputs-v1', 'source': str(source),
               'object_path': str(obj), 'argv': argv, 'sdk': str(sdk.absolute()),
               'inputs': build_inputs(Path(root), source, sdk),
               'tool': {str(Path(tool).absolute()): identity(tool)}}
    Path(str(obj) + '.pending.json').write_text(json.dumps(pending, indent=2) + '\n')


def object_finish(obj):
    obj = Path(obj)
    pending_path = Path(str(obj) + '.pending.json')
    record = json.loads(pending_path.read_text())
    checked_inputs(record['inputs'])
    checked_inputs(record['tool'])
    record['object'] = identity(obj)
    receipt_path(obj).write_text(json.dumps(record, indent=2) + '\n')
    pending_path.unlink()


def checked_objects(root, objects, normal=False):
    result = {}
    if not objects or len(objects) != len(set(objects)):
        fail('LaunchMe', 'empty or duplicate link object set')
    if normal:
        sources = sorted(path.relative_to(root).as_posix() for pattern in ('*.c', '*.cpp', '*.s')
                         for path in (root / 'src').glob(pattern))
        expected = {'build/' + name[4:] + '.o' for name in sources}
        if set(objects) != expected:
            fail('LaunchMe', 'link object census differs from the normal flat source census')
    for name in objects:
        obj = root / name
        record = json.loads(member(root, name + '.receipt.json').read_text())
        if record['object_path'] != name or record['source'] != 'src/' + name[6:-2]:
            fail(name, 'object receipt source identity differs')
        checked_inputs(record['inputs'])
        checked_inputs(record['tool'])
        if build_inputs(root, root / record['source'], Path(record['sdk'])) != record['inputs']:
            fail(name, 'compile input census changed since compilation')
        if identity(obj) != record['object']:
            fail(name, 'object changed after compilation')
        if normal and obj.suffixes[-2:] != ['.s', '.o']:
            forbidden = any((argument.startswith('-D') and argument != '-DNDEBUG=1')
                            or argument.startswith('-U') for argument in record['argv'])
            if '-O2' not in record['argv'] or '-DNDEBUG=1' not in record['argv'] or forbidden:
                fail(name, 'not a normal release compilation')
        result[name] = record
    return result


def link_begin(root, executable, argv, modbin_argv):
    root = Path(root)
    objects = [name for name in argv if name.startswith('build/') and name.endswith('.o')]
    records = checked_objects(root, objects)
    inputs = {}
    for name in argv[1:]:
        path = Path(name)
        if path.is_file() and name != str(executable):
            inputs[str(path.absolute())] = identity(path)
    tools = {}
    for command in (argv, modbin_argv):
        tool = shutil.which(command[0])
        if tool is None:
            fail(command[0], 'build tool is not available')
        tools[str(Path(tool).absolute())] = identity(tool)
    target = root / 'build/LaunchMe.build.json'
    target.unlink(missing_ok=True)
    pending = {'kind': 'make-launchme-v1', 'objects': records, 'inputs': inputs,
               'tools': tools, 'link_argv': argv, 'modbin_argv': modbin_argv}
    (root / 'build/LaunchMe.pending.json').write_text(json.dumps(pending, indent=2) + '\n')


def link_finish(root, executable):
    pending_path = Path(root) / 'build/LaunchMe.pending.json'
    record = json.loads(pending_path.read_text())
    if checked_objects(Path(root), list(record['objects'])) != record['objects']:
        fail(str(executable), 'compiled object receipts changed while linking')
    checked_inputs(record['inputs'])
    checked_inputs(record['tools'])
    record['executable'] = identity(executable)
    (Path(root) / 'build/LaunchMe.build.json').write_text(json.dumps(record, indent=2) + '\n')
    pending_path.unlink()


def validate_launchme(root, stage):
    record = json.loads(member(root, 'build/LaunchMe.build.json').read_text())
    if record.get('kind') != 'make-launchme-v1':
        fail('build/LaunchMe.build.json', 'missing normal build receipt')
    checked_inputs(record['inputs'])
    checked_inputs(record['tools'])
    if checked_objects(root, list(record['objects']), normal=True) != record['objects']:
        fail('LaunchMe', 'normal object receipts no longer match the linked build')
    if identity(member(stage, 'LaunchMe')) != record['executable']:
        fail('LaunchMe', 'executable changed after normal post-modbin receipt')
    return record
