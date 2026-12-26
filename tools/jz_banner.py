#!/usr/bin/env python3
"""Compose the 3DO boot banner from the retail STARTUP.0SC title art.

Writes a 320x240 PNG with a "3DO" caption in the game's own lettering.
`make banner` runs this and converts the PNG to takeme/BannerScreen; the
equivalent commands are:

    python3 -B tools/jz_banner.py --output build/banner.png
    3it to-banner -o takeme/BannerScreen build/banner.png
"""

import argparse
from pathlib import Path

from PIL import Image

import jj1fmt as J
from jz_menus import glyph_index
import retail

BASE = Path(__file__).resolve().parent.parent
WIDTH = 320
HEIGHT = 240
CAPTION_FONT = 'FONTBIG.0FN'
CAPTION_SCALE = 2
CAPTION_TOP = HEIGHT - 26


def title_art(original):
    scene = J.load_scene_images(str(original / 'STARTUP.0SC'))
    art = scene['images'][0]
    image = Image.frombytes('P', (art['width'], art['height']), bytes(art['pixels']))
    image.putpalette([component for color in scene['palettes'][-1] for component in color])
    return image.convert('RGB')


def draw_caption(image, font, text):
    glyphs = [font['glyphs'][glyph_index(character)] for character in text]
    gap = CAPTION_SCALE
    x = (WIDTH - sum(g['width'] * CAPTION_SCALE + gap for g in glyphs) + gap) // 2
    for glyph in glyphs:
        size = (glyph['width'], glyph['height'])
        mask = Image.frombytes('L', size, bytes(255 if value else 0 for value in glyph['pixels']))
        size = tuple(side * CAPTION_SCALE for side in size)
        image.paste((255, 255, 255), (x, CAPTION_TOP), mask.resize(size, Image.NEAREST))
        x += size[0] + gap


def compose(original):
    title = title_art(original)
    # The art's own corner purple makes the banner one seamless screen.
    banner = Image.new('RGB', (WIDTH, HEIGHT), title.getpixel((0, 0)))
    banner.paste(title, ((WIDTH - title.width) // 2, (HEIGHT - 40 - title.height) // 2))
    draw_caption(banner, J.load_font(str(original / CAPTION_FONT)), '3DO')
    # The game shows a 320x200 screen group; the OS leaves this banner visible
    # in the 20 lines above and below it, so those lines must stay black.
    framed = Image.new('RGB', (WIDTH, HEIGHT), (0, 0, 0))
    framed.paste(banner.resize((WIDTH, HEIGHT - 40), Image.NEAREST), (0, 20))
    return framed


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--original', type=Path, default=BASE / 'orig' / 'Jazz')
    parser.add_argument('--output', type=Path, default=BASE / 'build' / 'banner.png')
    args = parser.parse_args()
    retail.require(args.original)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    compose(args.original).save(args.output)
    print('wrote', args.output)


if __name__ == '__main__':
    main()
