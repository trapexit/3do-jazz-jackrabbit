#!/usr/bin/env python3
"""Independent original scene and SDK pixel comparisons for staged ANM5."""

import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from celpack import decode_packed
from jz_scene_stream import decode_stream, encode_stream, frame_rgb555_crcs

ROOT = Path(__file__).resolve().parents[2]
PALETTE = tuple((value, (value * 73) % 256, (value * 193) % 256)
                for value in range(256))


def _oracle(frame):
    """Pack the composited source directly, with no production index lookup."""
    result = bytearray()
    for red, green, blue in frame.getdata():
        color = ((red & 0xf8) << 7) | ((green & 0xf8) << 2) | ((blue & 0xf8) >> 3)
        result.extend(color.to_bytes(2, 'big'))
    return bytes(result)


class SceneAnimationTests(unittest.TestCase):
    def test_matches_current_3it_quantization_for_every_rgb8_component(self):
        converter = shutil.which('3it')
        if converter is None:
            devkit = Path(os.environ.get('TDO_DEVKIT_PATH') or
                          (ROOT / '.devkit-path').read_text().strip())
            converter = str(devkit / 'bin/tools/linux/3it')
        source = Image.frombytes('P', (320, 200), bytes(range(256)) * 250)
        source.putpalette([channel for color in PALETTE for channel in color])
        frame = source.convert('RGB')
        with tempfile.TemporaryDirectory() as temporary:
            png = Path(temporary) / 'source.png'
            cel = Path(temporary) / 'reference.cel'
            frame.save(png)
            subprocess.run([converter, 'to-cel', '--bpp', '16', '--packed', 'true',
                            '-o', str(cel), str(png)], check=True,
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            data = cel.read_bytes()
        offset = 0
        while offset < len(data):
            kind, size = struct.unpack_from('>4sI', data, offset)
            self.assertGreaterEqual(size, 8)
            self.assertLessEqual(offset + size, len(data))
            if kind == b'PDAT':
                pixels = decode_packed(data[offset + 8:offset + size], 320, 200, 16)
                break
            offset += size
        else:
            self.fail('SDK reference CEL is missing PDAT')
        self.assertTrue(all(color is not None for row in pixels for color in row))
        converted = b''.join(struct.pack('>H', color) for row in pixels for color in row)
        self.assertEqual(converted, _oracle(frame))
        self.assertEqual(decode_stream(encode_stream([frame], PALETTE)), [converted])

    def test_every_original_animated_scene_matches_the_staged_stream(self):
        from jz_convert import FRONTEND_SCENES, discover_levels, postrun_scenes
        from jz_menus import indexed
        from jz_scene import background_palette, draw_script_text, scene_resources, scripts

        original = ROOT / 'orig/Jazz'
        sources = (*FRONTEND_SCENES, *postrun_scenes(discover_levels()))
        staged = ROOT / 'takeme/Jazz'
        font_cache = {}
        checked = set()
        for prefix, source in sources:
            data = (original / source).read_bytes()
            starts, resources = scene_resources(data)
            for number, page in enumerate(scripts(data, starts)):
                if page['animation'] < 0:
                    continue
                # DOS installs the page palette; CONTINUE.0SC embeds a different one.
                palette = resources[page['palette']][1]
                source_frames = resources[page['animation']][2]
                if len(source_frames) <= 1:
                    continue
                name = f'{prefix}{number}.anm'
                checked.add(name)
                backgrounds = background_palette(palette, page['background_brightness'])
                frames = []
                for pixels in source_frames:
                    canvas = indexed(pixels, 320, 200, backgrounds)
                    for x, y, ident in page['backgrounds']:
                        _, width, height, background = resources[ident]
                        canvas.paste(indexed(background, width, height, backgrounds), (x, y))
                    draw_script_text(canvas, page, palette, str(original), font_cache)
                    frames.append(canvas)
                with self.subTest(source=source, page=number, frames=len(frames)):
                    decoded = decode_stream((staged / name).read_bytes())
                    self.assertEqual(len(decoded), len(frames))
                    for frame, actual in zip(frames, decoded):
                        self.assertEqual(actual, _oracle(frame))
                    self.assertEqual(frame_rgb555_crcs(frames, palette),
                                     [zlib.crc32(frame) for frame in decoded])
        self.assertEqual(checked, {path.name for path in staged.glob('*.anm')})


if __name__ == '__main__':
    unittest.main()
