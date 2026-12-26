#!/usr/bin/env python3
"""Dump JJ1 assets to PNGs / previews for verification."""

import os
import sys
sys.path.insert(0, os.path.dirname(__file__))

from PIL import Image

import jj1fmt as J


def tiles_to_sheet(bl, out, scale=1):
    n = len(bl['tiles'])
    cols = 10
    rows = (n + cols - 1) // cols
    im = Image.new('P', (cols * 32, rows * 32), 0)
    im.putpalette([c for rgb in bl['palette'] for c in rgb])
    for i, t in enumerate(bl['tiles']):
        x = (i % cols) * 32
        y = (i // cols) * 32
        im.paste(Image.frombytes('P', (32, 32), bytes(t)), (x, y))
    if scale > 1:
        im = im.resize((im.width * scale, im.height * scale),
                       Image.NEAREST)
    im.save(out)
    return n


def sprites_to_sheet(bank, out):
    sp = [s['rec'] for s in bank['sprites'] if s['rec'] and not s['rec'].get('blank')]
    if not sp:
        print('  no sprites')
        return 0
    cols = min(len(sp), 16)
    rows = (len(sp) + cols - 1) // cols
    cw = max(s['width'] for s in sp) + 2
    ch = max(s['height'] for s in sp) + 2
    pal = [(i // 4 % 8 * 32, i // 16 % 4 * 64 + i % 4 * 20, i % 8 * 30)
           if i else (0, 0, 0) for i in range(256)]
    im = Image.new('RGB', (cols * cw, rows * ch), (40, 44, 52))
    for k, s in enumerate(sp):
        ox = (k % cols) * cw + 1
        oy = (k // cols) * ch + 1
        tile = Image.new('RGB', (s['width'], s['height']))
        px = tile.load()
        for yy in range(s['height']):
            for xx in range(s['width']):
                v = s['pixels'][yy * s['width'] + xx]
                px[xx, yy] = pal[v] if not (s['masked'] and v == 0) \
                    else (18, 20, 26)
        im.paste(tile, (ox, oy))
    im.save(out)
    return len(sp)


def level_preview(lv, bl, out, wcells=96, hcells=48):
    """Composite the first hcells rows of the level grid."""
    W = wcells * 32
    H = hcells * 32
    im = Image.new('P', (W, H), 0)
    im.putpalette([c for rgb in bl['palette'] for c in rgb])
    ntiles = len(bl['tiles'])
    for cx in range(wcells):
        for cy in range(hcells):
            i = cy + cx * J.LH
            t = lv.grid_tile[i]
            ev = lv.grid_event[i]
            src = None
            if t < ntiles:
                src = t
            elif ev:
                # events reference sprites; mark with magenta placeholder
                pass
            if src is not None:
                tile = Image.frombytes('P', (32, 32),
                                       bytes(bl['tiles'][src]))
                im.paste(tile, (cx * 32, cy * 32))
    im.save(out)


def font_sheet(fnt, out):
    glyphs = [g for g in fnt['glyphs'] if g]
    if not glyphs:
        print('  no glyphs')
        return
    W = sum(g['width'] + 1 for g in glyphs[:64])
    H = max(g['height'] for g in glyphs[:64]) + 2
    im = Image.new('L', (W, H), 255)
    x = 0
    for g in glyphs[:64]:
        tile = Image.frombytes('L', (g['width'], g['height']),
                               bytes(g['pixels']))
        im.paste(tile, (x, 1))
        x += g['width'] + 1
    im.save(out)
    return len(glyphs)


def scene_images(sc, base, pal_idx=None):
    paths = []
    pal = sc['palettes'][pal_idx or -1]
    for k, img in enumerate(sc['images'][:6]):
        im = Image.frombytes('P', (img['width'], img['height']),
                             bytes(img['pixels']))
        im.putpalette([c for rgb in pal for c in rgb])
        p = f'{base}-img{k}.png'
        im.save(p)
        paths.append(p)
    return paths


if __name__ == '__main__':
    base = sys.argv[1] if len(sys.argv) > 1 else 'orig/Jazz'
    outdir = sys.argv[2] if len(sys.argv) > 2 else 'build/preview'
    os.makedirs(outdir, exist_ok=True)

    print('== BLOCKS.000')
    bl = J.load_blocks(f'{base}/BLOCKS.000')
    n = tiles_to_sheet(bl, f'{outdir}/blocks000.png')
    print(f'  {n} tiles decoded')

    print('== SPRITES.038 + MAINCHAR.000 (interleaved banks)')
    bank = J.load_sprite_bank_pair(f'{base}/SPRITES.038',
                                   f'{base}/MAINCHAR.000')
    n = sprites_to_sheet(bank, f'{outdir}/sprites038.png')
    print(f'  {bank["count"]} slots, {n} decoded')

    print('== LEVEL0.000')
    lv = J.load_level(f'{base}/LEVEL0.000')
    print(f'  level={lv.level_num} world={lv.world_num} '
          f'blocks ext={lv.blocks_ext!r} start=({lv.start_x},{lv.start_y}) '
          f'music={lv.music_file!r} scenes=({lv.start_scene!r},{lv.end_scene!r})')
    bext = ('%03d' % lv.world_num) if lv.blocks_ext == '999' \
        else lv.blocks_ext
    blv = J.load_blocks(f'{base}/BLOCKS.{bext}')
    level_preview(lv, blv, f'{outdir}/level000-map.png')

    print('== FONT2.0FN')
    fnt = J.load_font(f'{base}/FONT2.0FN')
    nglyphs = font_sheet(fnt, f'{outdir}/font2.png')
    print(f'  {nglyphs} glyphs, space={fnt["space_width"]} '
          f'lineHeight={fnt["line_height"]}')

    print('== STARTUP.0SC')
    sc = J.load_scene_images(f'{base}/STARTUP.0SC')
    print(f'  scripts={sc["script_items"]} images={len(sc["images"])} '
          f'palettes={len(sc["palettes"])}')
    for p in scene_images(sc, f'{outdir}/startup'):
        print(f'  wrote {p}')
