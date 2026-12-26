"""Original indexed difficulty/episode panel and font operations (FILE0001 segs 2,7)."""
from PIL import Image


def _glyphs(font, label, glyph_index):
    glyphs = font['glyphs']
    for char in label:
        slot = glyph_index(char)
        yield glyphs[slot] if char != ' ' and slot < len(glyphs) else None


def page_text_width(font, label, glyph_index):
    # 7:1463 adds one even for the last real glyph; spaces use their own width.
    return sum(font['space_width'] if glyph is None else glyph['width'] + 1
               for glyph in _glyphs(font, label, glyph_index))


def page_text(image, font, label, x, y, glyph_index, *, selected=False, invert=False):
    # 7:0aa4/0aeb skip zero, write at the cursor, advance width + 1.
    # The selected episode strip is inverted *after* text, at 2:6b83.
    for glyph in _glyphs(font, label, glyph_index):
        if glyph is None:
            x += font['space_width']
            continue
        width, height = glyph['width'], glyph['height']
        raw = glyph['pixels'][:width * height]
        pixels = Image.frombytes('L', (width, height), raw)
        mask = pixels.point(lambda v: 255 if v else 0)
        if selected:
            pixels = pixels.point(lambda v: (v + 8) & 255)
        if invert:
            pixels = pixels.point(lambda v: 247 - (v & 7))
        image.paste(pixels, (x, y), mask)
        x += width + 1
    return x


def page_bevel(image, x, y, width, height, first, last):
    # 2:1bef has distinct light/dark edges and one adjusted corner.
    right, bottom = x + width, y + height
    image.paste(first, (x, y, right, y + 1))
    image.paste(first, (x, y + 1, x + 1, bottom - 1))
    image.paste(last, (right - 1, y + 1, right, bottom - 1))
    image.paste(last, (x, bottom - 1, right, bottom))
    if first >= last:
        image.putpixel((x, y), first + 1)
    else:
        image.putpixel((right - 1, bottom - 1), last + 1)


def page_box(image, left, top, right, bottom):
    # 2:52e5 fills indexed strips; they are not palette[16] under an RGB outline.
    image.paste(21, (left, top, right + 1, bottom + 1))
    image.paste(16, (left + 4, top + 21, right - 3, bottom - 3))
    page_bevel(image, left + 4, top + 21, right - left - 7,
               bottom - top - 24, 28, 36)
    page_bevel(image, left, top - 1, right - left + 2, bottom - top + 2, 36, 28)
    image.putpixel((left, top - 1), 56)
    image.putpixel((right - 4, bottom - 4), 56)
