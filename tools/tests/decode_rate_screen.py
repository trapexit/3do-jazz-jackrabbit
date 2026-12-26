#!/usr/bin/env python3
"""Decode Jazz rate-screen records from a Dazzle video or a single PNG to CSV."""
import argparse
from collections import Counter
import csv
from pathlib import Path
import re
import struct
import subprocess
import sys

from PIL import Image

from run_target_smoke import ROOT, _reachable_worlds


# 18 white pulses, each followed by a black cell. Locate the track afresh
# for each picture: neither the active width nor the blanking is fixed.
WHITE = re.compile(rb'[\x80-\xff]{5,}')
RECORD = struct.Struct('>IIIBBBB')


def timing_track(pixels, width, height):
    for y in range(height // 16, height // 3, 3):
        start = y * width
        pulses = list(WHITE.finditer(pixels, start, start + width))
        if len(pulses) != 18:
            continue
        centers = [(p.start() + p.end()) / 2 - start for p in pulses]
        step = (centers[-1] - centers[0]) / 34
        if not width / 52 <= step <= width / 37:
            continue
        xs = [int(centers[0] + step * n) for n in range(36)]
        if xs[-1] + 2 >= width:
            continue
        if any(abs(x - c) > step / 3 for x, c in zip(xs[::2], centers)):
            continue
        white = min(pixels[start + x] for x in xs[::2])
        black = max(pixels[start + x] for x in xs[1::2])
        if white - black >= 80:
            return y, xs, (white + black) // 2
    return None


def record_bands(pixels, width, height, track_y, xs, threshold):
    # The first and last cells are white on all four subrows. Bridge the
    # narrow gaps between them, but not the 15-line gaps between cases.
    top = bottom = None
    for y in range(track_y + 1, height):
        start = y * width
        if (pixels[start + xs[0]] > threshold and pixels[start + xs[-1]] > threshold
                and pixels[start + xs[1]] < threshold and pixels[start + xs[-2]] < threshold):
            if top is None:
                top = y
            bottom = y + 1
        elif top is not None and y - bottom >= height // 40:
            if height // 13 <= bottom - top <= height // 8:
                yield top, bottom - top
            top = None


def crc8(data):
    crc = 0
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = ((crc << 1) ^ (0x07 if crc & 0x80 else 0)) & 0xff
    return crc


def decode_frame(pixels, width, height):
    track = timing_track(pixels, width, height)
    if track is None:
        return
    track_y, xs, threshold = track
    for top, span in record_bands(pixels, width, height, track_y, xs, threshold):
        data = bytearray()
        for j in range(4):
            # Sample the centers of the six-line cells, averaging both
            # fields. A page change between fields is not a clean sample.
            y = top + (3 + 7 * j) * span // 27
            word = 0
            for x in xs:
                pos = y * width + x
                level = (sum(pixels[pos - width - 2:pos - width + 3]) +
                         sum(pixels[pos - 2:pos + 3])) // 10
                if abs(level - threshold) < 20:
                    break
                word = (word << 1) | (level > threshold)
            if word >> 34 != 2 or word & 3 != 1:
                break
            data.extend(((word >> 2) & 0xffffffff).to_bytes(4, 'big'))
        if len(data) == RECORD.size and crc8(data[:-1]) == data[-1]:
            fields, longest, timer, late, same, scene, _ = RECORD.unpack(data)
            yield scene, fields, longest, late, same, timer


def video_frames(path):
    # Select distinct source frames near 5 Hz. An fps conversion could
    # duplicate a single observation across a gap in capture timestamps.
    command = ['ffmpeg', '-nostdin', '-v', 'error', '-xerror', '-i', str(path),
               '-map', '0:v:0', '-vf',
               r'select=isnan(prev_selected_t)+gte(t-prev_selected_t\,0.19),scale=720:480',
               '-fps_mode', 'passthrough', '-pix_fmt', 'gray', '-f', 'rawvideo', '-']
    with subprocess.Popen(command, stdout=subprocess.PIPE) as proc, proc.stdout as stream:
        while pixels := stream.read(720 * 480):
            if len(pixels) != 720 * 480:
                raise ValueError('Truncated video frame')
            yield pixels, 720, 480
        if proc.wait():
            raise ValueError('ffmpeg failed to decode the video')


def scene_name(scene):
    return f'BONUS{scene & 127}' if scene & 128 else f'WORLD{scene}'


def read_scores(path, stage, partial):
    expected = _reachable_worlds(stage) | {128 + n for n in range(30)}
    observations = Counter()
    if path.suffix.lower() == '.png':
        with Image.open(path) as image:
            observations.update(set(decode_frame(image.convert('L').tobytes(), *image.size)))
        minimum = 1
    else:
        for frame in video_frames(path):
            # Count each complete record at most once per source frame.
            observations.update(set(decode_frame(*frame)))
        minimum = 2

    scores = {}
    for (scene, *values), count in observations.items():
        if scene not in expected:
            raise ValueError(f'Unexpected scene: {scene_name(scene)}')
        if scene in scores:
            raise ValueError(f'Conflicting valid observations for {scene_name(scene)}')
        if scene & 128 and values[-1]:
            raise ValueError(f'Nonzero timer for {scene_name(scene)}')
        scores[scene] = (*values, count)
    confirmed = {scene for scene, row in scores.items() if row[-1] >= minimum}
    if not confirmed:
        raise ValueError(f'No valid records with at least {minimum} observation(s)')
    if not partial and expected != confirmed:
        missing = ', '.join(map(scene_name, sorted(expected - confirmed)))
        raise ValueError(f'Missing or unconfirmed rate records: {missing}')
    return [(scene_name(scene), *scores[scene]) for scene in sorted(confirmed)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path, help='offline video (requires ffmpeg) or PNG')
    parser.add_argument('--stage', type=Path, default=ROOT / 'takeme',
                        help='stage containing Jazz/levels.json (default: takeme)')
    parser.add_argument('--partial', action='store_true',
                        help='allow a subset of the reachable worlds and 30 bonus maps')
    args = parser.parse_args()
    try:
        rows = read_scores(args.capture, args.stage, args.partial)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
    writer = csv.writer(sys.stdout, lineterminator='\n')
    writer.writerow(('scene', 'fields', 'max_fields', 'late', 'same_field', 'timer_us',
                     'observations'))
    writer.writerows(rows)


if __name__ == '__main__':
    main()
