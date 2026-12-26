#!/usr/bin/env python3
"""Convert decoded JJ1 assets into indexed CEL banks and authored scene assets.

Outputs land in takeme/Jazz/ (packed onto the disc by make). A manifest
records every produced artifact and its oracle source.
Use --startup-only to regenerate only STARTUP.0SC through the shared SCN3/ANM5
scene producer, retaining unrelated assets and manifest entries.
Use --frontends-only for startup, instructions, ordering and quit scenes without
regenerating ending, level, sprite, bonus or music assets.
Use --scene-controls-only to migrate all retained scene BIN/JSON controls
to CTL4 without rendering, reading or rewriting any CEL/ANM asset.
Use --native-metadata-only to rebuild all79 JLV/EAN2 tables and guardians from
original sources, retaining indexed artwork, PAL4, MUS/PCM and font owners.
Use --attract-only to regenerate only the four reviewed MACRO tapes and their
manifest entries, preserving every unrelated staged asset.
"""

import hashlib
import json
import os
import re
import struct
import subprocess
import tempfile
import sys

sys.path.insert(0, os.path.dirname(__file__))

from PIL import Image

import jj1fmt as J
import retail
from jz_loading import build_bank as build_loading_bank
from jz_palette import (encode_indexed_bank, encode_indexed_member,
                        encode_rgb6_palette)

BASE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ORIG = os.path.join(BASE, 'orig', 'Jazz')
OUT = os.path.join(BASE, 'takeme', 'Jazz')
WORK = os.path.join(os.environ.get('TMPDIR', '/tmp'), 'opencode', 'jz', 'png')

TRANSPARENT = (255, 0, 255)   # magenta key understood by 3it --transparent
FRONTEND_SCENES = (
    ('startup', 'STARTUP.0SC'), ('instr', 'INSTRUCT.0SC'),
    ('order', 'ORDER.0SC'), ('quit', 'END.0SC'))


def postrun_scenes(levels):
    """Unique authored exits plus the scenes requested directly by the game."""
    sources = {'BONUS.0SC', 'CHEAT.0SC', 'CONTINUE.0SC'}
    sources.update(source for _, _, source in EPISODES)
    sources.update(level['end_scene'].upper() for level in levels if level['end_scene'])
    for source in sorted(sources):
        if not re.fullmatch(r'[A-Z0-9_]{1,8}\.0SC', source):
            raise ValueError('Invalid original postrun scene: ' + source)
        yield source[:-4].lower(), source


def runtime_scene_prefixes(levels):
    return tuple('Jazz/' + name for name, _ in (*FRONTEND_SCENES, *postrun_scenes(levels)))


EVENT_BANK_CAPACITY = 336 * 1024  # Matches the startup owner in src/pickup.c.
TILE_BANK_CAPACITY = 512 * 1024  # Matches the startup owner in src/level.c.
LEVEL_DATA_CAPACITY = (51039 + 15) & ~15  # All79 full JAN1 levels plus required40-byte TFO1.
NATIVE_MODAL_BYTES = 4 * 2048  # MDB2 max7576 raw bytes, exact largest CD owner8192.
NATIVE_DIRTY_CAPACITY = 1857  # Guard-free all79 publication/foreign47 proof v2.
NATIVE_DIRTY_OWNER_BYTES = (2 * NATIVE_DIRTY_CAPACITY * 4 + 12 + 15) & ~15
NATIVE_BOSS_DRAW_BYTES = 1728 * 12  # Unconditional designated16-aligned atlas view.


def run_3it(png, cel, extra):
    cmd = ['3it', 'to-cel', '-o', cel] + extra + [png]
    subprocess.run(cmd, check=True, cwd=BASE)



def save_indexed(img, path):
    img.save(path)


def expand_palette(pal):
    """VGA 6-bit components -> 8-bit."""
    return [tuple(((v << 2) | (v >> 4)) for v in c) for c in pal]


def to_p_image(pixels, w, h, pal8):
    im = Image.new('P', (w, h), 0)
    flat = []
    for c in pal8[:256]:
        flat.extend(c)
    im.putpalette(flat)
    im.frombytes(bytes(pixels))
    return im


def rgba_from_indexed(pixels, w, h, pal8, key_index=None,
                      key_rgb=TRANSPARENT):
    im = Image.new('RGBA', (w, h))
    px = im.load()
    for y in range(h):
        row = y * w
        for x in range(w):
            idx = pixels[row + x]
            if idx == key_index:
                px[x, y] = key_rgb + (255,)
            else:
                r, g, b = pal8[idx]
                px[x, y] = (r, g, b, 255)
    return im

def packed_transparent_rgb(palette):
    """Choose a key absent after RGB15 quantization, including opaque magenta."""
    used = {((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)
            for r, g, b in palette}
    value = next(value for value in range(32768) if value not in used)
    return ((value >> 10) << 3, ((value >> 5) & 31) << 3,
            (value & 31) << 3)



def convert_startup():
    """Compile STARTUP.0SC through the same streaming producer as endings."""
    from jz_menus import emit
    from jz_scene import convert_scene
    os.makedirs(os.path.join(WORK, 'menus'), exist_ok=True)
    result = convert_scene(ORIG, OUT, 'STARTUP.0SC', 'startup', emit)
    obsolete = os.path.join(OUT, 'title.cel')
    if os.path.exists(obsolete):
        os.unlink(obsolete)
    return result


def regenerate_frontends(startup_only=False):
    """Replace only selected frontend scene assets and their manifest entries."""
    from jz_scene import is_scene_page_asset
    path = os.path.join(OUT, 'manifest.json')
    if os.path.exists(path):
        with open(path) as file:
            manifest = json.load(file)
    else:
        manifest = {}
    made = convert_startup()
    if not startup_only:
        made.update(convert_scenes())
    prefixes = tuple(name[:-4] for name in made if name.endswith('.bin'))
    manifest = {name: source for name, source in manifest.items()
                if name != 'title.cel'
                and not any(is_scene_page_asset(name, prefix) for prefix in prefixes)}
    manifest.update(made)
    with open(path, 'w') as file:
        json.dump(manifest, file, indent=1)
    print('regenerated %s scenes only: %d assets' %
          (', '.join(prefixes), len(made)))


def regenerate_all_scene_controls():
    """Migrate all retained scene programs using original control authorities."""
    from jz_scene import regenerate_scene_controls
    path = os.path.join(OUT, 'manifest.json')
    if os.path.exists(path):
        with open(path) as file:
            manifest = json.load(file)
    else:
        manifest = {}
    scenes = (*FRONTEND_SCENES, *postrun_scenes(discover_levels()))
    made = {}
    for prefix, source in scenes:
        made.update(regenerate_scene_controls(ORIG, OUT, source, prefix))
    manifest.update(made)
    with open(path, 'w') as file:
        json.dump(manifest, file, indent=1)
    print('regenerated controls only for %d scenes; no ANM/CEL rendering or writes' %
          len(scenes))


DEMO_MACRO_COUNT = 4
DEMO_HEADER_BYTES = 8
DEMO_TAPE_BYTES = 1024
DEMO_DIFFICULTY_COUNT = 4
DEMO_BONUS_MAPS = 30
DEMO_SOURCE_SHA256 = (
    '8d532a2c6d593beb913dc20ac3d525253ac0707044b68faf42e5d8c2d3980e31',
    'e5988ce4b6ea71fb9735b643ef111be363031710cb55502e9d34cc2a1b8a2ab7',
    'a5689c14dd78ab3fc18e63050b417497ff29a89f91fc0c7a0577dee674636181',
    'abebb5ccbe05b3fe1c9e18a3bda921e23fdac59441452d3e46577d3bc3176a72')


def decode_demo_macro(slot, payload):
    """Decode e44a/e1d6/e1d4/e41c without inventing a Bonus fallback."""
    if not 1 <= slot <= DEMO_MACRO_COUNT:
        raise ValueError('attract slot outside authored recordings')
    if len(payload) != DEMO_HEADER_BYTES + DEMO_TAPE_BYTES:
        raise ValueError(f'MACRO.{slot} must be an 8-byte header plus 1024 bytes')
    # Bonus tapes store the map second; level tapes store level, then world.
    selector, map_or_level, world, difficulty = struct.unpack_from('<4H', payload)
    if selector not in (0, 0xffff):
        raise ValueError(f'MACRO.{slot} has an unsupported attract selector')
    if not 0 <= difficulty < DEMO_DIFFICULTY_COUNT:
        raise ValueError(f'MACRO.{slot} difficulty outside native selector bounds')
    route = {'slot': slot, 'selector': selector, 'difficulty': difficulty,
             'header': (selector, map_or_level, world, difficulty),
             'tape': payload[DEMO_HEADER_BYTES:]}
    if selector == 0:
        if map_or_level >= DEMO_BONUS_MAPS:
            raise ValueError(f'MACRO.{slot} Bonus map outside native bounds')
        route.update(kind='bonus', bonus_map=map_or_level, world=None, level=None)
    else:
        if world >= 1000 or map_or_level >= 10:
            raise ValueError(f'MACRO.{slot} normal-level coordinates outside filename bounds')
        route.update(kind='level', bonus_map=None, world=world, level=map_or_level)
    return route


def read_demo_macros():
    """Authenticate every immutable retail recording and its authored route."""
    recordings = []
    for slot, expected in enumerate(DEMO_SOURCE_SHA256, 1):
        source = os.path.join(ORIG, f'MACRO.{slot}')
        with open(source, 'rb') as file:
            payload = file.read()
        if hashlib.sha256(payload).hexdigest() != expected:
            raise ValueError(source + ': attract recording identity mismatch')
        route = decode_demo_macro(slot, payload)
        if route['kind'] == 'level':
            level_source = os.path.join(
                ORIG, f"LEVEL{route['level']}.{route['world']:03d}")
            if not os.path.isfile(level_source):
                raise ValueError(source + ': authored normal-level recording source is absent')
        route['source'] = f'MACRO.{slot}'
        recordings.append(route)
    return tuple(recordings)


def convert_demo_macros():
    """Stage the four exact tapes, retaining Bonus versus normal-level routing."""
    made = {}
    os.makedirs(OUT, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=OUT) as scratch:
        for route in read_demo_macros():
            slot = route['slot']
            name = f'demo_macro{slot}.bin'
            target = os.path.join(OUT, name)
            temporary = os.path.join(scratch, name)
            with open(temporary, 'wb') as file:
                file.write(route['tape'])
            os.replace(temporary, target)
            entry = {'source': route['source'], 'required': True,
                     'bytes': DEMO_TAPE_BYTES,
                     'sha256': hashlib.sha256(route['tape']).hexdigest(),
                     'slot': slot, 'route': route['kind'],
                     'selector': route['selector'], 'difficulty': route['difficulty']}
            if route['kind'] == 'bonus':
                entry['bonus_map'] = route['bonus_map']
            else:
                entry.update(world=route['world'], level=route['level'])
            made[name] = entry
    obsolete = os.path.join(OUT, 'demo_macro.bin')
    if os.path.isfile(obsolete):
        os.unlink(obsolete)
    return made


def regenerate_demo_macros():
    """Replace only attract tapes and their aggregate manifest identities."""
    made = convert_demo_macros()
    path = os.path.join(OUT, 'manifest.json')
    if os.path.islink(path) or (os.path.exists(path) and not os.path.isfile(path)):
        raise ValueError('attract aggregate manifest must be a regular file')
    if os.path.exists(path):
        with open(path) as file:
            manifest = json.load(file)
        if not isinstance(manifest, dict):
            raise ValueError('attract aggregate manifest must be an entry dictionary')
    else:
        manifest = {}
    manifest.pop('demo_macro.bin', None)
    manifest.update(made)
    with tempfile.TemporaryDirectory(dir=OUT) as scratch:
        updated = os.path.join(scratch, 'manifest.json')
        with open(updated, 'w') as file:
            json.dump(manifest, file, indent=1, sort_keys=True)
            file.write('\n')
        os.replace(updated, path)
    print(f'regenerated {len(made)} authored attract recordings; no other assets converted')
    return made


def convert_scenes():
    """Compile every retail script page, using its declared palette and text."""
    from jz_menus import emit
    from jz_scene import convert_scene
    os.makedirs(os.path.join(WORK, 'menus'), exist_ok=True)
    output = {}
    for tag, source in FRONTEND_SCENES[1:]:
        output.update(convert_scene(ORIG, OUT, source, tag, emit))
    return output





def load_native_tiles(ext, tile_sources=None):
    """Resolve the same original and routed retained tile owners for every producer."""
    bl = J.load_blocks(os.path.join(ORIG, f'BLOCKS.{ext}'))
    if tile_sources is None:
        tiles = bl['tiles']
    else:
        owners = {ext: bl}
        tiles = []
        for source_ext, slot in tile_sources:
            if source_ext is None:
                tiles.append(None)
            else:
                if source_ext not in owners:
                    owners[source_ext] = J.load_blocks(os.path.join(ORIG, f'BLOCKS.{source_ext}'))
                tiles.append(owners[source_ext]['tiles'][slot])
    return bl, tiles


def encode_terrain_bank(tiles):
    """PTB1 pairs physical LOW4/HIGH4 lanes, preserving original tile slots."""
    if len(tiles) > 240:
        raise ValueError('PTB1 authored slot count exceeds 240')
    slots = [None if pixels is None else bytes(pixels) for pixels in tiles]
    all_key = bytes([127]) * 1024
    opaque, mixed = [], []
    for pixels in sorted(set(slots) - {None, all_key}):
        if len(pixels) != 1024:
            raise ValueError('PTB1 requires 32x32 source indices')
        (mixed if 127 in pixels else opaque).append(pixels)
    members = opaque + mixed
    owner = {pixels: identifier for identifier, pixels in enumerate(members)}
    owner.update({None: 0xffff, all_key: 0xfffe})
    directory = [owner[pixels] for pixels in slots] + [0xffff] * (256 - len(slots))
    data = bytearray(struct.pack('>4s3HIH256H', b'PTB1', 256, len(opaque),
                                 len(members), 528, 0, *directory))
    for identifier, pixels in enumerate(members):
        mask = bytearray(128) if identifier >= len(opaque) else None
        words = []
        for start in range(0, 1024, 4):
            word = 0
            for lane, index in enumerate(pixels[start:start + 4]):
                if index != 127:
                    word |= (((index >> 4) << 16) | (index & 15)) << (4 * lane)
                    if mask is not None:
                        position = start + lane
                        mask[position // 8] |= 1 << (position % 8)
            words.append(word)
        data += struct.pack('>256I', *words)
        if mask is not None:
            data += mask
    return bytes(data)


def _encode_block_palette(blocks):
    """BLOCKS loader expands6 to8 bits bijectively; >>2 recovers raw VGA data."""
    raw = lambda palette: [tuple(component >> 2 for component in color)
                           for color in palette]
    return encode_rgb6_palette(raw(blocks['palette']),
                               raw(blocks['sky_palette']) + raw(blocks['sky_palette_alt']))


def convert_tiles(ext='000', tile_sources=None, name=None):
    """PTB1 lossless paired terrain with one explicit PAL4 RGB6 source owner."""
    blocks, tiles = load_native_tiles(ext, tile_sources)
    if name is None:
        name = f'tiles{ext}.bin'
    payload = encode_terrain_bank(tiles)
    palette = _encode_block_palette(blocks)
    if len(payload) + len(palette) > TILE_BANK_CAPACITY:
        raise ValueError('tile bank and PAL4 exceed unchanged resident atlas owner')
    for path, data in ((name, payload), (name + '.pal', palette)):
        with open(os.path.join(OUT, path), 'wb') as target:
            target.write(data)
    source = f'BLOCKS.{ext} full source-index native tiles, TKEY127'
    return {name: source + ' PTB1', name + '.pal': source + ' PAL4 immutable RGB6 palettes'}




SRC_DIR = os.path.join(BASE, 'src')
# MENU.000 ships ten episode pictures plus the standalone bonus picture.
# FILE0001.EXE offset234096 has eleven21-byte Pascal title slots in this
# order. Original six are also named in MANUAL.DOC; guardians use18..23/39..41.
EPISODES = (
    ('TURTLE TERROR', 0, 'ENDE1.0SC'),
    ('BALLISTIC BUNNY', 3, 'ENDE2.0SC'),
    ('RABBITS REVENGE', 6, 'ENDE3.0SC'),
    ('GENE MACHINE', 9, 'ENDE4.0SC'),
    ('THE CHASE IS ON', 12, 'ENDE5.0SC'),
    ('THE FINAL CLASH', 15, 'ENDE6.0SC'),
    ('OUTTA DIS WORLD', 30, 'ENDE7.0SC'),
    ('TURTLE SOUP', 33, 'ENDE8.0SC'),
    ('WILD WABBIT', 36, 'ENDE9.0SC'),
    ('HOLIDAY HARE', 50, 'ENDEX.0SC'),
)
EPISODE_COUNT = len(EPISODES)


def discover_levels():
    """Decode shipped levels, retaining the established flat asset IDs.

    Existing CELs/JLVs sorted by embedded identity, including the editor
    remnant LEVEL7.030 whose embedded identity says LEVEL0.000. Preserve
    that order, but resolve routes ONLY by actual filename identity.
    """
    entries = []
    for fname in os.listdir(ORIG):
        if not re.fullmatch(r'LEVEL\d\.\d{3}', fname):
            continue
        lv = J.load_level(os.path.join(ORIG, fname))
        tiles_ext = lv.blocks_ext
        if tiles_ext == '999':
            tiles_ext = '%03d' % lv.world_num
        entries.append({
            'src': fname,
            'lv': lv,
            'world': lv.world_num,
            'level': lv.level_num,
            'tiles_ext': tiles_ext,
            'scene': lv.start_scene,
        })
    entries.sort(key=lambda e: (e['world'], e['level'], e['src']))
    for i, e in enumerate(entries):
        e['index'] = i
        e['jlv'] = 'level%04d.jlv' % i
        e['tiles'] = 'tiles%s.bin' % e['tiles_ext']
    identities = {(int(e['src'][5]), int(e['src'][7:])): e
                  for e in entries}
    for e in entries:
        lv = e['lv']
        e['world'] = int(e['src'][7:])
        e['level'] = int(e['src'][5])
        pair = (lv.next_level, lv.next_world)
        terminal = 99 in pair or 255 in pair
        if not terminal and pair not in identities:
            raise ValueError('%s routes to missing LEVEL%d.%03d' %
                             (e['src'], pair[0], pair[1]))
        e['next_index'] = -1 if terminal else identities[pair]['index']
        secret_pairs = {(v.multi_a, v.multi_b)
                        for t, v in enumerate(lv.events)
                        if t in lv.grid_event and v.modifier == 41}
        if len(secret_pairs) > 1:
            raise ValueError('%s has multiple distinct secret exits' % e['src'])
        secret = next(iter(secret_pairs), None)
        if secret is not None and secret not in identities:
            raise ValueError('%s has missing secret destination %r' %
                             (e['src'], secret))
        e['secret_index'] = -1 if secret is None else identities[secret]['index']
        e['music'] = 'Jazz/MUS/%s.MUS' % os.path.splitext(lv.music_file)[0].upper()
        e['end_scene'] = lv.end_scene
        # Routing identities are filenames; sprite banks use the embedded
        # world, just like the original loader (LEVEL7.030 embeds world0).
        e['sprite_world'] = lv.world_num
        world_ext = '%03d' % e['sprite_world']
        suffix = '' if e['tiles_ext'] == world_ext else '_' + e['tiles_ext']
        e['sprite_dir'] = 'Jazz/events' + world_ext + suffix
        e['event_anims'] = 'Jazz/events/level%04d.bin' % e['index']
    resolve_music_metadata(entries)
    resolve_tile_inheritance(entries)
    return entries


def episode_starts(levels):
    """Filename LEVEL0.<world> is each selectable episode's start."""
    identities = {(e['level'], e['world']): e['index'] for e in levels}
    return [identities[(0, world)] for _, world, _ in EPISODES]


def resolve_music_metadata(levels):
    """Apply the approved broken-data repair, not recovered DOS behavior.

    Original LEVEL3.020 names absent lev0.psm and fails to load it. Only that
    unrouted dependency inherits its filename world's normal entry music.
    Other missing tracks remain required; this is not a playback fallback.
    """
    entry = next((e for e in levels if e['src'] == 'LEVEL3.020'), None)
    if entry is None or entry['lv'].music_file.lower() != 'lev0.psm':
        return
    if entry['lv'].music_file.upper() in {name.upper() for name in os.listdir(ORIG)}:
        return
    routed = set()
    pending = list(episode_starts(levels))
    while pending:
        index = pending.pop()
        if index in routed:
            continue
        routed.add(index)
        pending.extend(destination for destination in
                       (levels[index]['next_index'], levels[index]['secret_index'])
                       if destination >= 0)
    if entry['index'] in routed:
        return
    normal = {e['world']: e for e in levels if e['level'] == 0}
    anchor = normal.get(entry['world'])
    if anchor is None or anchor['index'] not in routed:
        raise ValueError('%s has no routed normal-world music owner' % entry['src'])
    entry['music_repair'] = {
        'policy': 'canonical_world_entry',
        'original_music_file': entry['lv'].music_file,
        'original_music': entry['music'],
        'canonical_level': anchor['src'],
        'corrected_music': anchor['music'],
    }
    entry['music'] = anchor['music']



def native_tile_consumers(level):
    """Close logical tile reads over authored mutations and copied cache owners."""
    used = set(level.grid_tile) | {0, 76}
    templates = {int(t) for t in level.grid_event if 0 < t < 122}
    # All raw4 definitions are a conservative superset of firing reachability.
    for offset in range(0, len(level.bullets_raw), J.BLENGTH):
        record = level.bullets_raw[offset:offset + J.BLENGTH]
        templates.update(record[direction] for direction in range(4)
                         if record[12 + direction] == 4
                         and 0 < record[direction] < 122)
    for type_id in templates:
        event = level.events[type_id]
        if event.movement == 21:
            used.add(event.multi_a & 255)
            if event.multi_b & 255:
                used.add(event.multi_b & 255)
            # These selectors copy existing owners; they are not new images.
            used.update(range(240, 256))
        if event.modifier == 8:
            if event.movement == 41:
                used.add(5)
            elif event.movement == 60:
                used.update((54, 110, 160, 161, 162, 170, 171, 172))
    if 123 in level.grid_event:
        event = level.events[123]
        if event.movement not in (37, 38):
            used.update((event.multi_a & 255, event.multi_b & 255))
    if level.sky_orb_flag == 1:
        used.update(range(level.sky_orb_tile, level.sky_orb_tile + 4))
    if any(tile < 0 or tile >= 256 for tile in used):
        raise ValueError('native tile consumer exceeds original8-bit index')
    return used


def resolve_tile_inheritance(levels):
    """Choose deterministic canonical art, not Original workspace-history parity.

    Routed owners follow the source graph. Unrouted variants inherit their
    filename world's normal entry, then overlay their actual BLOCKS prefix.
    Every required inherited source must be defined and unambiguous.
    """
    blocks = {ext: J.load_blocks(os.path.join(ORIG, 'BLOCKS.' + ext))
              for ext in {entry['tiles_ext'] for entry in levels}}
    pending = [(root, ((None, 0),) * 240) for root in episode_starts(levels)]
    visited = set()
    routed = {}
    while pending:
        index, previous = pending.pop()
        key = (index, previous)
        if key in visited:
            continue
        visited.add(key)
        entry = levels[index]
        ext = entry['tiles_ext']
        count = len(blocks[ext]['tiles'])
        state = tuple((ext, slot) if slot < count else previous[slot]
                      for slot in range(240))
        routed.setdefault(index, set()).add(state)
        for destination in (entry['next_index'], entry['secret_index']):
            if destination >= 0:
                pending.append((destination, state))

    normal = {entry['world']: entry['index'] for entry in levels
              if entry['level'] == 0}
    for entry in levels:
        ext = entry['tiles_ext']
        count = len(blocks[ext]['tiles'])
        states = routed.get(entry['index'])
        if states is None:
            anchor = normal.get(entry['world'])
            if anchor not in routed:
                raise ValueError('%s has no routed normal-world canonical owner' %
                                 entry['src'])
            states = {tuple((ext, slot) if slot < count else previous[slot]
                            for slot in range(240))
                      for previous in routed[anchor]}
        used = native_tile_consumers(entry['lv'])
        needed = sorted(slot for slot in used if count <= slot < 240)
        entry.pop('tile_sources', None)
        entry['tiles'] = 'tiles%s.bin' % ext
        if not needed:
            continue
        owners = [{state[slot] for state in states} for slot in range(240)]
        for slot in needed:
            if any(source_ext is None for source_ext, _ in owners[slot]):
                raise ValueError('%s tile%d has no canonical source owner' %
                                 (entry['src'], slot))
            if len(owners[slot]) != 1:
                raise ValueError('%s tile%d has route-dependent canonical artwork' %
                                 (entry['src'], slot))
        # Unused ambiguous slots stay absent rather than acquiring arbitrary art.
        entry['tile_sources'] = tuple(next(iter(source)) if len(source) == 1
                                      else (None, 0) for source in owners)
        entry['tiles'] = 'tiles-level%04d.bin' % entry['index']



def _native_world_event_record(level, type_id, difficulty):
    """Apply FILE0001.EXE1:189c..1944 to one original 32-byte world record."""
    if len(level.event_properties_raw) != J.EVENTS * J.ELENGTH:
        raise ValueError('native world event properties must contain127*32 bytes')
    record = bytearray(memoryview(level.event_properties_raw)[
        type_id * J.ELENGTH:(type_id + 1) * J.ELENGTH])
    # Native postload skips record0; all other records are processed, placed or not.
    if type_id:
        if record[10] == 8 and difficulty:
            record[9] = (record[9] + (0, 20, 30, 40)[difficulty]) & 255
        if record[10] != 32 and record[4] not in (37, 38) and not record[8]:
            record[8] = 255
        if difficulty == 3 and not record[10] and 0 < record[9] < 128:
            record[9] = (record[9] + 1) & 255
        record[7] = record[16] = record[18] = 0
        record[20] = type_id
        if record[2]:
            record[2] = 128
        if record[4] == 21:
            record[5] = record[6] = 128
    return bytes(record)


def _native_bonus_alias(level, property_id, difficulty):
    """Bonus indexes the retained world owner in 16-byte, not 32-byte units."""
    if property_id < 16:
        return bytes(16)  # overwritten by Bonus; this schema slot is reserved
    if property_id >= 254:
        # World loader1:392d clears48 bytes atD52C after the127 world records.
        return bytes(16)
    record = _native_world_event_record(level, property_id // 2, difficulty)
    half = (property_id & 1) * 16
    return record[half:half + 16]


def encode_native_bonus_context(level, tiles):
    """BHT1 v1: exactly40 bytes of actual ordinary/menu Bonus prior owners.

    No RGB conversion or low-nibble masking: tile76 raw byte63 owns bank4:403f.
    FILE0001.EXE1's tile optimization replaces matching corner pixels withFF
    only when the second LEVEL RLE's tile flag is zero.
    """
    if len(level.tile_flags_raw) != 256:
        raise ValueError('native tile flags must contain256 bytes')
    if len(tiles) <= 76 or tiles[76] is None or len(tiles[76]) != 1024:
        raise ValueError('native Bonus context requires the routed tile76 owner')
    tile = tiles[76]
    prior = 255 if not level.tile_flags_raw[76] and tile[63] == tile[60] else tile[63]
    # PANEL loads at offset0 in the same owner as the later Bonus grid.
    with open(os.path.join(ORIG, 'PANEL.000'), 'rb') as source:
        panel = J.rle_decode(J.Reader(source.read()), 46272)
    aliases = [(_native_bonus_alias(level, prior, difficulty),
                _native_world_event_record(level, 96, difficulty)[:16])
               for difficulty in range(4)]
    if any(pair != aliases[0] for pair in aliases[1:]):
        raise ValueError('BHT1 v1 needs schema refinement for difficulty-dependent owners')
    ordinary, menu = aliases[0]  # all four difficulties proved identical above
    # byte4 version1; byte7 reserved0. Both16-byte records remain native byte order.
    return b'BHT1' + bytes((1, panel[0x403f], prior, 0)) + ordinary + menu


def encode_native_tile_formats(level, loaded_count):
    """TFO1: current logical OPT flags and the actual rewritten physical prefix."""
    if not 0 < loaded_count <= 240 or len(level.tile_flags_raw) != 256:
        raise ValueError('TFO1 requires the actual loaded tile prefix and256 source flags')
    optimized = bytearray(32)
    for slot, flag in enumerate(level.tile_flags_raw):
        if not flag:
            optimized[slot >> 3] |= 1 << (slot & 7)
    return b'TFO1' + struct.pack('>HH', loaded_count, 0) + optimized


def encode_native_environment(level):
    """NEN2:25 raw environment bytes,3 zero bytes,4 original signed16 totals."""
    if len(level.environment_raw) != 25:
        raise ValueError('original level environment metadata must contain25 bytes')
    # jj1fmt retains these words unsigned; preserve their original16-bit patterns.
    totals = struct.pack('>4H', level.n_enemies_easy, level.n_enemies_hard,
                         level.n_enemies_turbo, level.n_items)
    return b'NEN2' + level.environment_raw + bytes(3) + totals


def convert_level(entry):
    """Emit one discovered level grid + spawn info as a binary blob.

    `entry` comes from discover_levels(); the blob name is the flat
    level%04d.jlv index so runtime lookup is a table read.
      JLV2 header: magic 'JLV2', u16 lw, u16 lh, u8 start_x, u8 start_y,
        u32 gridLen
      grid: gridLen bytes (per column-major cell: u8 tile, u8 event)
      mask: u32 maskLen + maskLen bytes
      JAN1: all176 original u16 player slots (four44-slot variants), followed by
        one frame definition per slot. EAN2 retains the original raw frame authority.
      EVN1: event-type table:
        magic 'EVN1'
        u16 eventCount (capped at 128)
        eventCount * 16-byte big-endian records:
          offset 0:  u16 anim_l   (jj1fmt EventDef.anim_left)
          offset 2:  u16 anim_r   (EventDef.anim_right)
          offset 4:  u8  difficulty
          offset 5:  u8  movement
          offset 6:  s8  magnitude
          offset 7:  u8  strength
          offset 8:  u8  modifier
          offset 9:  u8  points (0 when unavailable)
          offset 10: u8  bullet id (jj1fmt EventDef.bullet)
          offset 11: u8  bullet period, frames between shots
                     (EventDef.bullet_period; 0 = never fires)
          offset 12: s8  shot speed px/frame from bulletSet xspeed,
                     clamped 1-8 (0 when the type never fires)
          offset 13: u8 original firing allowance (0 = unlimited)
          offsets 14-15: 2 pad bytes (zero)
        Record i describes native event template ID i, including unplaced children.
      EVM3: per-type native multi fields, appended after EVN1:
        magic 'EVM3'
        u16 typeCount (same as EVN1 count)
        typeCount * 8-byte big-endian records:
          offset 0: s8 multiA (signed in use: spring launch height)
          offset 1: s8 multiB (signed in use: path index, tube dir)
          offset 2: u8 pieceSize (break-up pieces, OpenJazz eventSet)
          offset 3: u8 pieces
          offset 4: u8 angle
          offset 5: u8 raw DOS speed byte (jj1fmt e.speed - 1);
                    runtime divides steps by max(1, speed)
          offset 6: u8 original reflection byte (native deferred-render flag)
          offset 7: u8 native template byte27, movement-specific initial state
      PTHS: movement paths from the JJ1 PATHS block, appended after
        EVM3:
        magic 'PTHS', u16 pathCount (16)
        per path: u16 stepCount + stepCount * 2 bytes, each step a
          (i8 dy, i8 dx) pair.  The file dx is stored already divided
          by 4 -- jj1fmt decodes dx as dx<<2; dx//4 restores the full signed byte.
          Runtime multiplies by 4 again.
      NXTL: next-level routing, appended after PTHS:
        magic 'NXTL', u8 next_level, u8 next_world, 2 pad bytes.
        Exact raw JJ1 routing bytes; 99 means episode terminal.
        No sorted-adjacency fallback. Compiled next_index resolves this
        filename identity, including guardian and secret-level returns.
      WATR: water line, appended after NXTL:
        magic 'WATR', u16 initial px, u16 target px (big-endian).
        jj1fmt's water_level_target is already in level pixels
        (OpenJazz jj1levelload.cpp: waterLevelTarget = ITOF(short + 17));
        levels without water store a row far below the floor, which
        runtime drops.  The line starts 8 px above its target, per
        OpenJazz waterLevel = waterLevelTarget - F8.
      BULT: magic4, u16BE count32, then32*20 original bullet bytes.
      LANM: magic4, u8 count11,11 level animation IDs, u8 count4,4 misc IDs.
      EVD2: magic4, u16BE count127,then8 bytes/type:
        finishL/R,shootL/R u8;animSpeed u16BE(raw+1),sound u8,pad u8.
      NEN2: magic4,25 original environment bytes,3 reserved zero bytes,then
        4 original signed16BE completion denominators: enemies easy/hard/turbo,
        items (40 total). No producer-side count normalization.
      BHT1: appended after NEN2, exactly40 bytes:
        0..3 magic;4 version1;5 PANEL grid prior403f;6 full8-bit tile76
        eventmap prior403f;7 reserved0;8..23 retained ordinary Bonus alias16;
        24..39 MAIN type96 first16. For prior<16 ordinary alias is reserved zero.
        Consumers must reject unknown versions/nonzero reserved bytes.
      TFO1: mandatory terminal40-byte chunk:magic4, actual BLOCKS loaded
        prefix u16BE, reserved u16BE zero,32-byte OPT bitset. Byte i>>3
        bit i&7 is set iff original tile_flags_raw[i] is zero. All256
        logical flags are retained; only loadedPrefix physical owners acquire
        the new format. Unloaded physical images/formats retain their owner.
    """

    lv = entry['lv']
    out = bytearray()
    out += b'JLV2'
    out += struct.pack('>HH', J.LW, J.LH)
    out += struct.pack('>BB', lv.start_x, lv.start_y)
    out += struct.pack('>I', J.LW * J.LH * 2)
    for y in range(J.LH):
        for x in range(J.LW):
            i = y + x * J.LH
            out += bytes((lv.grid_tile[i], lv.grid_event[i] | (lv.grid_bg[i] << 7)))
    out += struct.pack('>I', len(lv.mask_data))
    out += bytes(lv.mask_data)

    # Preserve all four44-word variants and the existing per-slot definitions.
    out += b'JAN1'
    slots = lv.player_anims
    out += struct.pack('>H', len(slots))
    for a in slots:
        out += struct.pack('>H', a)
    # one definition per slot so runtime can index animDef[slotId]
    out += struct.pack('>H', len(slots))
    for ai in slots:
        base = ai * J.ALENGTH
        if base + J.ALENGTH > len(lv.anims_raw):
            out += struct.pack('>B', 0)
            continue
        rec = lv.anims_raw[base:base + J.ALENGTH]
        nf = rec[6] if rec[6] <= 24 else 0
        out += struct.pack('>B', nf)
        for f in range(nf):
            spr = rec[7 + f]
            ox = struct.unpack_from('b', rec, 26 + f)[0]
            oy = struct.unpack_from('b', rec, 45 + f)[0]
            out += struct.pack('>Hbb', spr, ox, oy)

    # event-type table for runtime spawn handling
    events = lv.events[:128]
    out += b'EVN1'
    out += struct.pack('>H', len(events))
    for e in events:
        mag = e.magnitude - 256 if e.magnitude > 127 else e.magnitude
        # Native actor/projectile template fields consumed by src/pickup.c
        # and src/native_actor.c: bullet id, fire period, and legacy
        # shot-speed magnitude derived from the level bulletSet.
        # The EVN1 speed field clamps to 1-8.
        speed = 0
        bl = lv.bullets[e.bullet] if e.bullet < len(lv.bullets) else None
        if e.bullet_period and bl:
            sp = abs(bl['xspeed'][1]) or abs(bl['yspeed'][0])
            speed = max(1, min(8, sp))
        out += struct.pack('>HHBBbBBBBBBB2x', e.anim_left, e.anim_right,
                           e.difficulty, e.movement, mag, e.strength,
                           e.modifier, e.points, e.bullet & 0xFF,
                           e.bullet_period, speed, e.allowance)
    # per-type multi fields (OpenJazz eventSet multiA/multiB/
    # pieceSize/pieces/angle); multiA/multiB are SIGNED in use
    # (spring launch height, path index, tube direction).  Pad[0]
    # carries the RAW DOS speed byte (jj1fmt's e.speed minus its
    # +1); runtime divides movement steps by max(1, speed).
    out += b'EVM3'
    out += struct.pack('>H', len(events))
    for type_id, e in enumerate(events):
        ma = e.multi_a - 256 if e.multi_a > 127 else e.multi_a
        mb = e.multi_b - 256 if e.multi_b > 127 else e.multi_b
        out += struct.pack('>bbBBBBBB', ma, mb, e.piece_size,
                           e.pieces, e.angle, (e.speed - 1) & 0xFF, e.reflection,
                           lv.event_properties_raw[(type_id * J.ELENGTH) + 27])

    # movement paths from the JJ1 PATHS block.  jj1fmt decodes the
    # raw file dx as dx<<2, so dx//4 restores the full signed
    # source byte. Native movement6/7 consumes all eight bits.
    out += b'PTHS'
    out += struct.pack('>H', len(lv.paths))
    for pts in lv.paths:
        out += struct.pack('>H', len(pts))
        for dx, dy in pts:
            sx = dx // 4
            sy = dy
            out += struct.pack('>bb', sy, sx)

    # Fixed metadata slots always carry both original route bytes.
    out += b'NXTL'
    out += struct.pack('>BBBB', lv.next_level, lv.next_world, 0, 0)

    # Water line for the swimming/drowning mechanic: pixel rows,
    # big-endian; see the WATR notes in the docstring.
    target_px = lv.water_level_target & 0xFFFF
    out += b'WATR'
    out += struct.pack('>HH', max(target_px - 8, 0), target_px)
    out += b'BULT' + struct.pack('>H', J.BULLETS) + lv.bullets_raw
    out += b'LANM' + bytes((J.JJ1LANIMS,)) + bytes(lv.level_anims)
    out += bytes((J.JJ1MANIMS,)) + bytes(lv.misc_anims)
    out += b'EVD2' + struct.pack('>H', len(events))
    for event in events:
        out += struct.pack('>4BHBx', event.anim_lfinish, event.anim_rfinish,
                           event.anim_lshoot, event.anim_rshoot,
                           event.anim_speed, event.sound)
    blocks, tiles = load_native_tiles(entry['tiles_ext'], entry.get('tile_sources'))
    r, g, b = blocks['palette'][127]
    background = ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)
    out += b'LCLR' + struct.pack('>BBBBHH', lv.palette_effect,
                                 lv.sky_orb_flag, lv.sky_orb_tile, 0,
                                 background, 256)
    for palette in (blocks['sky_palette'], blocks['sky_palette_alt']):
        for r, g, b in palette:
            out += struct.pack('>H', ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3))
    out += encode_native_environment(lv)
    out += encode_native_bonus_context(lv, tiles)
    out += encode_native_tile_formats(lv, len(blocks['tiles']))
    name = entry['jlv']
    if len(out) > LEVEL_DATA_CAPACITY:
        raise ValueError('%s JLV2 exceeds resident owner: %d' % (name, len(out)))
    with open(os.path.join(OUT, name), 'wb') as f:
        f.write(out)
    return {name: f"{entry['src']} grid"}


def animation_frames(lv):
    """All original animation IDs, in original sprite-bank slot space."""
    result = {}
    for a in range(J.ANIMS):
        rec = lv.anims_raw[a * J.ALENGTH:(a + 1) * J.ALENGTH]
        nf = rec[6]
        if nf > 19:
            raise ValueError('animation has overlapping frame/offset arrays')
        result[a] = [(rec[7 + f],
                      struct.unpack_from('b', rec, 26 + f)[0],
                      struct.unpack_from('b', rec, 45 + f)[0])
                     for f in range(nf)]
    return result


def _source_sprite_records(raw, offset):
    """Original file order, retaining raw record headers and physical stream offsets."""
    count = struct.unpack_from('<H', raw)[0]
    reader = J.Reader(raw, offset)
    result = {}
    for slot in range(count):
        start = reader.tell()
        width = reader.u16()
        if width == 65535:
            continue
        reader.seek(start)
        header = struct.unpack_from('<5H', raw, start)
        rec = J.read_sprite_record(reader)
        if not rec.get('blank'):
            result[slot] = (header, rec, start)
    return result


def native_cache_owner(world, final_bank):
    """Original first physical masked allocation, never first available CEL.

    MAINCHAR precedes SPRITES. Only MAINCHAR is gated by the ORIGINAL raw
    SPRITES XS/YS pair; bothFF skips its cached masked payload. The later
    SPRITES pass admits positive cache sizes without that gate. The present
    wire names a final logical member, so an overwritten first allocation is
    rejected rather than silently retargeted to an unrelated final sprite.
    """
    with open(os.path.join(ORIG, 'SPRITES.%03d' % world), 'rb') as source:
        spec = source.read()
    count = struct.unpack_from('<H', spec)[0]
    if not 0 < count <= 256:
        raise ValueError('native SPRITES anchor count exceeds logical slots')
    xs, ys = spec[2:2 + count], spec[2 + count:2 + count * 2]
    with open(os.path.join(ORIG, 'MAINCHAR.000'), 'rb') as source:
        main = source.read()
    main_records = _source_sprite_records(main, 2)
    spec_records = _source_sprite_records(spec, 2 + count * 2)
    selected = None
    for slot, (header, rec, offset) in main_records.items():
        if header[4] in (0, 65535):
            continue
        if slot >= count:
            raise ValueError('MAINCHAR need gate has no retained raw XS/YS owner')
        if xs[slot] == 255 and ys[slot] == 255:
            continue
        if slot in spec_records:
            raise ValueError('first physical masked allocation is later logically overwritten')
        selected = (slot, header, rec, offset, main)
        break
    if selected is None:
        for slot, (header, rec, offset) in spec_records.items():
            if header[4] not in (0, 65535):
                selected = (slot, header, rec, offset, spec)
                break
    if selected is None:
        raise ValueError('genuine native SPRITES owner has no masked allocation')
    slot, header, rec, offset, raw = selected
    final = final_bank['sprites'][slot]['rec']
    if (not rec['masked'] or not final['masked']
            or (final['width'], final['height'], final['pixels']) !=
               (rec['width'], rec['height'], rec['pixels'])):
        raise ValueError('physical masked source is not its published logical owner')
    quarters = rec['width'] * rec['height'] // 4
    mask_start = offset + 10 + header[3]
    masks = raw[mask_start:mask_start + quarters]
    nonempty = [index for index, mask in enumerate(masks) if mask & 15]
    if not nonempty or header[4] != len(nonempty):
        raise ValueError('physical masked plane extent does not match cache coverage')
    first = nonempty[0]
    gpu = mask_start + quarters
    for plane in range(4):
        actual = raw[gpu + plane * header[4]]
        expected = (rec['pixels'][first * 4 + plane] if masks[first] & (1 << plane)
                    else J.SKEY)
        if actual != expected:
            raise ValueError('first cache quartet cannot be reconstructed losslessly')
    return slot


def event_sprite_groups(levels):
    """Group palette-correct banks; availability is explicit, never a fallback."""
    groups = {}
    for e in levels:
        frames = animation_frames(e['lv'])
        needed = {spr for fr in frames.values() for spr, _, _ in fr}
        needed.update(s & 255 for b in e['lv'].bullets if b
                      for s in b['sprite'] if s >= 0)
        group = groups.setdefault(e['sprite_dir'], {'entry': e, 'needed': set()})
        group['needed'].update(needed)
    for group in groups.values():
        e = group['entry']
        bank = J.load_sprite_bank_pair(
            os.path.join(ORIG, 'SPRITES.%03d' % e['sprite_world']),
            os.path.join(ORIG, 'MAINCHAR.000'))
        group['bank'] = bank
        group['cache_owner'] = native_cache_owner(e['sprite_world'], bank)
        present = {i for i in range(min(256, len(bank['sprites'])))
                   if bank['sprites'][i]['rec']
                   and not bank['sprites'][i]['rec'].get('blank')}
        group['present'] = present
        group['mask'] = bytes(sum(1 << (i % 8) for i in present if i // 8 == n)
                              for n in range(32))
    for e in levels:
        group = groups[e['sprite_dir']]
        e['sprite_present'] = group['mask']
        e['absent_sprites'] = sorted(group['needed'] - group['present'])
    return groups


def encode_event_anims(entry, group):
    """EAN2: 128 unchanged64-byte records, SINF anchors, SHGT native heights.

    All19 sprite/OX/OY slots survive, including undeclared frame slots.
    AINF is already the first6 bytes of each raw record, never a duplicate.
    Header words retain the original SPRITES u16 inclusive comparison limit
    and count128. Native normalization maps raw sprite>limit to255 at load.
    Extent: 8 + 128*64 + (6 + 256*4) + (8 + 256) = 9494 bytes.
    """
    lv = entry['lv']
    with open(os.path.join(ORIG, 'SPRITES.%03d' % entry['sprite_world']), 'rb') as source:
        sprite_limit = struct.unpack('<H', source.read(2))[0]
    out = bytearray(b'EAN2' + struct.pack('>HH', sprite_limit, J.ANIMS))
    out += lv.anims_raw
    out += b'SINF' + struct.pack('>H', 256)
    sprites = group['bank']['sprites']
    for i in range(256):
        sprite = sprites[i] if i < len(sprites) else {'x': 0, 'y': 0}
        out += struct.pack('>HH', sprite['x'], sprite['y'])
    # FILE0001.EXE1:03cf/08e7 retains the low original header-height byte
    # in a1c4. Masked artwork adds a decoded row, but bridge8:01b1 must
    # still read that original byte rather than the CEL's decoded height.
    out += b'SHGT' + struct.pack('>HH', 256, 0)
    for i in range(256):
        sprite = sprites[i] if i < len(sprites) else None
        rec = sprite['rec'] if sprite is not None else None
        height = (rec['height'] - int(rec['masked'])) if rec and not rec.get('blank') else 0
        out.append(height & 255)
    return out


def _encode_event_members(group, cache):
    members = {}
    for slot in sorted(group['present']):
        rec = group['bank']['sprites'][slot]['rec']
        key = (rec['width'], rec['height'], bytes(rec['pixels']), bool(rec['masked']))
        if key not in cache:
            cache[key] = encode_indexed_member(rec['pixels'], rec['width'],
                                               rec['height'], J.SKEY, rec['masked'])
        members[slot] = cache[key]
    return members


def convert_event_sheets(levels, include_anims=True):
    """Emit lossless SBK2 layers and optional EAN2 in original slot space."""
    made = {}
    cache = {}
    groups = event_sprite_groups(levels)
    os.makedirs(os.path.join(OUT, 'events'), exist_ok=True)
    if include_anims:
        for e in levels:
            out = encode_event_anims(e, groups[e['sprite_dir']])
            name = e['event_anims'][5:]
            with open(os.path.join(OUT, name), 'wb') as f:
                f.write(out)
            made[name] = e['src'] + ' full animation definitions'
    for directory, group in groups.items():
        e = group['entry']
        target = os.path.join(OUT, directory[5:])
        os.makedirs(target, exist_ok=True)
        members = _encode_event_members(group, cache)
        name = '%s/sprites.bin' % directory[5:]
        payload = encode_indexed_bank(members, b'SBK2', capacity=EVENT_BANK_CAPACITY,
                                      cache_owner=group['cache_owner'])
        with open(os.path.join(OUT, name), 'wb') as target_file:
            target_file.write(payload)
        # Remove only individual staging CELs superseded by this resident bank.
        for old in os.listdir(target):
            if re.fullmatch(r'ev\d{3}\.cel', old):
                os.unlink(os.path.join(target, old))
        made[name] = 'SPRITES.%03d + MAINCHAR.000 lossless indexed layers, original slots' % (
            e['sprite_world'])
        absent = sorted(group['needed'] - group['present'])
        print('%s: %d original indexed members; explicitly blank slots %s' %
              (directory, len(group['present']), absent))
    return made


def encode_indexed_banks(levels):
    """Encode every current canonical source bank without reading emitted art."""
    payloads, cache, tile_owners = {}, {}, {}
    for entry in levels:
        name = entry['tiles']
        sources = entry.get('tile_sources')
        owner = (entry['tiles_ext'], None if sources is None else tuple(sources))
        if name in tile_owners:
            if tile_owners[name] != owner:
                raise ValueError('%s shares incompatible canonical tile banks' % name)
            continue
        tile_owners[name] = owner
        _, tiles = load_native_tiles(entry['tiles_ext'], sources)
        payloads[name] = encode_terrain_bank(tiles)
    for directory, group in event_sprite_groups(levels).items():
        payloads[directory[5:] + '/sprites.bin'] = encode_indexed_bank(
            _encode_event_members(group, cache), b'SBK2', capacity=EVENT_BANK_CAPACITY,
            cache_owner=group['cache_owner'])
    return payloads


def indexed_bank_residency(levels, payloads):
    """Source-only owner arithmetic, not native allocation/rate qualification.

    HDB3 retains its independent startup owner. Retired NIB/HIX/receipt owners
    are not counted or borrowed. BB08 is the inclusive water word maximum.
    PTB1 needs neither a decoded terrain row directory nor a prepared-tile FIFO.
    The128 ARM32 CCBs are68 bytes each; serialized CCB chunk size80 is unrelated.
    """
    palette_bytes = 2336
    water_history_bytes = (0xBB09 * 2 + 3) & ~3
    clone_bytes = 128 * 68
    reserved = NATIVE_DIRTY_OWNER_BYTES + NATIVE_BOSS_DRAW_BYTES + NATIVE_MODAL_BYTES
    remaining = {}
    for entry in levels:
        tile = payloads[entry['tiles']]
        sprite = payloads[entry['sprite_dir'][5:] + '/sprites.bin']
        if tile[:4] != b'PTB1' or sprite[:4] != b'SBK2':
            raise ValueError('indexed owner census requires current PTB1/SBK2 wires')
        if len(sprite) > EVENT_BANK_CAPACITY:
            raise ValueError('%s SBK2 exceeds unchanged sprite owner' % entry['src'])
        prefix = (len(tile) + palette_bytes + water_history_bytes + clone_bytes + 15) & ~15
        free = TILE_BANK_CAPACITY - prefix - reserved
        if free < 0:
            raise ValueError('%s indexed atlas owners exceed unchanged capacity' % entry['src'])
        remaining[entry['src']] = free
    return remaining


def regenerate_native_metadata():
    """Rebuild JLV/EAN2/GDN3 metadata; never emit indexed artwork or audio."""
    levels = discover_levels()
    groups = event_sprite_groups(levels)
    made = {}
    os.makedirs(os.path.join(OUT, 'events'), exist_ok=True)
    for entry in levels:
        made.update(convert_level(entry))
        name = entry['event_anims'][5:]
        with open(os.path.join(OUT, name), 'wb') as target:
            target.write(encode_event_anims(entry, groups[entry['sprite_dir']]))
        made[name] = entry['src'] + ' full animation definitions'
    made.update(convert_guardians())
    write_level_manifest(levels, episode_starts(levels))
    path = os.path.join(OUT, 'manifest.json')
    with open(path) as source:
        manifest = json.load(source)
    manifest.update(made)
    with open(path, 'w') as target:
        json.dump(manifest, target, indent=1)
    print('regenerated %d source-current native metadata members; no CEL/PAL/audio/fonts' %
          len(made))
    return made


def regenerate_native_bonus_context():
    """Replace BHT1 only in the required current NEN2/BHT1/TFO1 tail."""
    levels = discover_levels()
    for entry in levels:
        path = os.path.join(OUT, entry['jlv'])
        with open(path, 'rb') as source:
            payload = source.read()
        environment = encode_native_environment(entry['lv'])
        blocks, tiles = load_native_tiles(entry['tiles_ext'], entry.get('tile_sources'))
        formats = encode_native_tile_formats(entry['lv'], len(blocks['tiles']))
        if (payload[-120:-80] != environment or payload[-80:-76] != b'BHT1' or
                payload[-40:] != formats):
            raise ValueError('%s lacks the exact terminal NEN2/BHT1/TFO1 owner' %
                             entry['jlv'])
        if payload[:4] != b'JLV2':
            raise ValueError('%s is not a JLV2 level' % entry['jlv'])
        context = encode_native_bonus_context(entry['lv'], tiles)
        replacement = payload[:-80] + context + formats
        if len(replacement) > LEVEL_DATA_CAPACITY:
            raise ValueError('%s JLV2 exceeds resident owner: %d' %
                             (entry['jlv'], len(replacement)))
        with open(path, 'wb') as target:
            target.write(replacement)
    print('regenerated BHT1 only for %d levels; no ANM/CEL conversion' % len(levels))


def convert_endscene(levels):
    """Compile original episode endings, level-specific outros and bonus/cheat pages."""
    from jz_menus import emit
    from jz_scene import convert_scene
    os.makedirs(os.path.join(WORK, 'menus'), exist_ok=True)
    made = {}
    for prefix, source in postrun_scenes(levels):
        made.update(convert_scene(ORIG, OUT, source, prefix, emit))
    return made


def write_level_manifest(levels, starts):
    """Emit takeme/Jazz/levels.json describing the flat level table."""
    doc = {
        'episodes': starts,
        'episode_metadata': [
            {'name': name, 'start': start, 'end_scene': ending,
             'end_prefix': 'Jazz/' + os.path.splitext(ending)[0].lower(),
             'music': levels[start]['music']}
            for (name, _, ending), start in zip(EPISODES, starts)
        ],
        'levels': [
            {
                'file': e['jlv'],
                'tiles': e['tiles'],
                'scene': e['scene'],
                'world': e['world'],
                'level': e['level'],
                'src': e['src'],
                'next_index': e['next_index'],
                'secret_index': e['secret_index'],
                'next_level': e['lv'].next_level,
                'next_world': e['lv'].next_world,
                'music': e['music'],
                'end_scene': e['end_scene'],
                'event_anims': e['event_anims'],
                'sprite_dir': e['sprite_dir'],
                'absent_sprites': e['absent_sprites'],
                **({'music_repair': e['music_repair']} if 'music_repair' in e else {}),
            }
            for e in levels
        ],
    }
    with open(os.path.join(OUT, 'levels.json'), 'w') as f:
        json.dump(doc, f, indent=1)


def write_leveltable(levels, starts):
    """Generate the runtime level metadata and compiled-in level table."""
    metadata = [
        '// Generated by tools/jz_convert.py from orig/Jazz -- do not edit.',
        '', '#pragma once', '',
        '#define LEVEL_COUNT   %d' % len(levels),
        '#define EPISODE_COUNT %d' % EPISODE_COUNT,
        '#define LEVEL_GENERATED_DATA_CAPACITY_BYTES %d' % LEVEL_DATA_CAPACITY,
        '#define LEVEL_TERMINAL (-1)', '',
    ]
    h = [
        metadata[0], '', '#pragma once', '',
        '#include "levels_meta_gen.h"', '',
        '// Routes resolve original filename identities, never sorted adjacency.',
        '// next_index=-1 is explicit episode end; secret_index=-1 means no secret exit.',
        'typedef struct LevelEntry', '{',
        '  const char *jlv;',
        '  const char *tiles;',
        '  const char *scene;',
        '  const char *music;',
        '  const char *end_scene;',
        '  const char *event_anims;',
        '  const char *sprite_dir;',
        '  const unsigned char *sprite_present;',
        '  short next_index;',
        '  short secret_index;',
        '  unsigned char level;',
        '  unsigned char world;',
        '  unsigned char next_level;',
        '  unsigned char next_world;',
        '} LevelEntry;', '',
        'typedef struct EpisodeEntry', '{',
        '  const char *name;',
        '  const char *end_scene;',
        '  const char *end_prefix;',
        '  const char *music;',
        '  short start;',
        '} EpisodeEntry;', '',
        '// Stable flat start IDs for MenuChosenEpisode()/LevelEpisodeStart().',
        'static const short kEpisodeStart[EPISODE_COUNT] =', '  {',
    ]
    h.extend('    %d,' % start for start in starts)
    h.extend(['  };', '', 'static const EpisodeEntry kEpisodeTable[EPISODE_COUNT] =', '  {'])
    for (name, _, ending), start in zip(EPISODES, starts):
        end_prefix = 'Jazz/' + os.path.splitext(ending)[0].lower()
        h.append('    { "%s", "%s", "%s", "%s", %d },' %
                 (name, ending, end_prefix, levels[start]['music'], start))
    h.extend(['  };', ''])
    masks = {e['sprite_dir']: e['sprite_present'] for e in levels}
    for directory, mask in masks.items():
        h.extend(['static const unsigned char kSpritePresent_%s[32] =' %
                  directory[5:], '  {'])
        for i in range(0, 32, 8):
            h.append('    ' + ', '.join('0x%02X' % b for b in mask[i:i + 8]) + ',')
        h.extend(['  };', ''])
    h.extend(['static const LevelEntry kLevelTable[LEVEL_COUNT] =', '  {'])
    for e in levels:
        h.append('    // %d: %s' % (e['index'], e['src']))
        h.append('    { "Jazz/%s", "Jazz/%s", "%s",' %
                 (e['jlv'], e['tiles'], e['scene']))
        h.append('      "%s", "%s", "%s", "%s", kSpritePresent_%s,' %
                 (e['music'], e['end_scene'], e['event_anims'], e['sprite_dir'],
                  e['sprite_dir'][5:]))
        h.append('      %d, %d, %d, %d, %d, %d },' %
                 (e['next_index'], e['secret_index'], e['level'], e['world'],
                  e['lv'].next_level, e['lv'].next_world))
    h.append('  };')
    for name, lines in (('levels_meta_gen.h', metadata), ('levels_gen.h', h)):
        with open(os.path.join(SRC_DIR, name), 'w') as f:
            f.write('\n'.join(lines) + '\n')
    print(f'wrote src/levels_gen.h ({len(levels)} levels)')


def prune_superseded_assets(manifest):
    """Remove only generated paths replaced by the original-slot cutover."""
    old = {'evanims.bin', 'evmanifest.json', 'episode.cel', 'title.cel',
           'panel.cel', 'mainchar.json'}
    old.update(os.path.splitext(ending)[0].lower() + '.cel' for _, _, ending in EPISODES)
    old.update(name for name in manifest
               if re.fullmatch(r'tiles\d{3}\.(?:cel|json)', name))
    old.update(name for name in manifest
               if re.fullmatch(r'events\d{3}(?:_\d{3})?/ev\d{3}\.cel', name))
    old.update(name for name in manifest
               if name.endswith('.bin.nib') or name.endswith('/sprites.bin.pal'))
    expected_dirs = {e['sprite_dir'][5:] for e in discover_levels()}
    for directory in os.listdir(OUT):
        if not re.fullmatch(r'events\d{3}(?:_\d{3})?', directory):
            continue
        path = os.path.join(OUT, directory)
        if directory not in expected_dirs and os.path.isdir(path):
            old.update(directory + '/' + name for name in os.listdir(path)
                       if re.fullmatch(r'ev\d{3}\.cel', name))
    for name in os.listdir(OUT):
        if re.fullmatch(r'ev\d{3}\.cel', name):
            old.add(name)
        match = re.fullmatch(r'mc(\d{3})\.cel', name)
        if match:
            old.add(name)
    boss_dir = os.path.join(OUT, 'boss')
    if os.path.isdir(boss_dir):
        old.update('boss/' + name for name in os.listdir(boss_dir)
                   if re.fullmatch(r'ev\d{3}\.cel', name))
    for name in old:
        path = os.path.join(OUT, name)
        if os.path.isfile(path):
            os.unlink(path)
        manifest.pop(name, None)
    if os.path.isdir(boss_dir) and not os.listdir(boss_dir):
        os.rmdir(boss_dir)
    for directory in os.listdir(OUT):
        path = os.path.join(OUT, directory)
        if (re.fullmatch(r'events\d{3}(?:_\d{3})?', directory)
                and directory not in expected_dirs and os.path.isdir(path)
                and not os.listdir(path)):
            os.rmdir(path)


def _convert_loading(levels):
    with open(os.path.join(OUT, 'loading.bin'), 'wb') as target:
        target.write(build_loading_bank(ORIG, levels))
    return {'loading.bin': 'FONTMN2 tall alphabet, PLANET names and retail 2:0df8 captions'}


def regenerate_routing():
    """Regenerate native tile/sprite owners and level routing, retaining scene CELs."""
    levels = discover_levels()
    starts = episode_starts(levels)
    made = _convert_loading(levels)
    made.update(convert_event_sheets(levels))
    for ext in sorted({entry['tiles_ext'] for entry in levels}):
        made.update(convert_tiles(ext))
    for e in levels:
        if 'tile_sources' in e:
            made.update(convert_tiles(e['tiles_ext'], e['tile_sources'], e['tiles']))
    for e in levels:
        made.update(convert_level(e))
    made.update(convert_guardians())
    made.update(convert_endscene(levels))
    write_leveltable(levels, starts)
    write_level_manifest(levels, starts)
    with open(os.path.join(OUT, 'manifest.json')) as f:
        manifest = json.load(f)
    manifest.update(made)
    prune_superseded_assets(manifest)
    with open(os.path.join(OUT, 'manifest.json'), 'w') as f:
        json.dump(manifest, f, indent=1)
    print('regenerated %d JLVs and %d changed sprite/data outputs' %
          (len(levels), len(made)))




def convert_guardians():
    """GDN3: placed guardians and original spawned templates, fixed28-byte records.

    magic4, count1; movement,strength,points,bullet,bullet_period,
    difficulty,magnitude,sound (8 bytes), six original anim IDs u16BE,
    flat_level u16BE,event_type u8,raw animation-speed u8,speed-divisor u16BE,
    original firing allowance u8, reserved zero u8.
    Geometry/frames come from that level's complete EAN2 raw records and SINF.
    """
    records = []
    for e in discover_levels():
        lv = e['lv']
        templates = {116} if (e['world'] in (40, 41) and e['level'] == 0) else set()
        if e['world'] == 22 and e['level'] == 0:
            templates.add(4)
        if e['world'] == 23 and e['level'] == 0:
            templates.add(12)  # Final guardian BULT4 raw4 child, movement47.
        for t in sorted(set(lv.grid_event) | templates):
            if t >= len(lv.events):
                continue
            event = lv.events[t]
            if event.modifier != 8 and t not in templates:
                continue
            record = struct.pack('>8B6HHBBHBB', event.movement, event.strength,
                                 event.points, event.bullet, event.bullet_period,
                                 event.difficulty, event.magnitude, event.sound,
                                 event.anim_left, event.anim_right,
                                 event.anim_lfinish, event.anim_rfinish,
                                 event.anim_lshoot, event.anim_rshoot,
                                 e['index'], t, event.anim_speed - 1, event.speed,
                                 event.allowance, 0)
            records.append(record)
    with open(os.path.join(OUT, 'guardians.bin'), 'wb') as f:
        f.write(b'GDN3' + bytes((len(records),)) + b''.join(records))
    print('guardians: %d original placed/spawned definitions' % len(records))
    return {'guardians.bin': 'original placed and spawned guardian event definitions'}


def main():
    if sys.argv[1:] != ['--scene-controls-only']:
        retail.require(ORIG)
    if sys.argv[1:] == ['--attract-only']:
        regenerate_demo_macros()
        return
    if sys.argv[1:] == ['--native-metadata-only']:
        regenerate_native_metadata()
        return
    if sys.argv[1:] == ['--bonus-context-only']:
        regenerate_native_bonus_context()
        return
    if sys.argv[1:] in (['--startup-only'], ['--frontends-only']):
        os.makedirs(OUT, exist_ok=True)
        regenerate_frontends(startup_only=(sys.argv[1] == '--startup-only'))
        return
    if sys.argv[1:] == ['--scene-controls-only']:
        regenerate_all_scene_controls()
        return
    if '--routing' in sys.argv:
        os.makedirs(WORK, exist_ok=True)
        regenerate_routing()
        return
    if '--guardians' in sys.argv:
        convert_guardians()
        return
    os.makedirs(OUT, exist_ok=True)
    os.makedirs(WORK, exist_ok=True)
    manifest = {}
    manifest.update(convert_startup())
    manifest.update(convert_demo_macros())
    levels = discover_levels()
    manifest.update(_convert_loading(levels))
    print(f'{len(levels)} levels on disc, worlds '
          f'{sorted({e["world"] for e in levels})}')
    tile_exts = sorted({e['tiles_ext'] for e in levels})
    n = len(manifest)
    for ext in tile_exts:
        manifest.update(convert_tiles(ext))
    for e in levels:
        if 'tile_sources' in e:
            manifest.update(convert_tiles(e['tiles_ext'], e['tile_sources'], e['tiles']))
    print(f'converted {len(manifest) - n} tile atlases from BLOCKS sets '
          f'{tile_exts}')
    manifest.update(convert_event_sheets(levels))
    manifest.update(convert_guardians())
    for e in levels:
        manifest.update(convert_level(e))
    manifest.update(convert_endscene(levels))
    starts = episode_starts(levels)
    manifest.update(convert_scenes())
    write_leveltable(levels, starts)
    prune_superseded_assets(manifest)
    write_level_manifest(levels, starts)
    with open(os.path.join(OUT, 'manifest.json'), 'w') as f:
        json.dump(manifest, f, indent=1)
    print(f'{len(manifest)} assets written to takeme/Jazz')

if __name__ == '__main__':
    main()
