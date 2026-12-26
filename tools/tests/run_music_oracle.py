#!/usr/bin/env python3
"""Compare staged MENUSNG samples with a no-input retail DOSBox Pure capture.

Requires NumPy, Pillow, a local DOSBox Pure core, the verified retail corpus,
and the pinned tools/psm2wav. Use a fresh disposable --output-dir. A capture
covers the opening music under the title sequence, not the DOS loop seam or
3DO playback. This reports measurements; it does not set a parity threshold.
"""
import argparse
import ctypes as c
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import wave

import numpy as np

from run_retail_event_oracle import ROOT, capture, retail_archive
from test_music import decode_m3b1_interleaved


RATE = 44100
FRAMES = 1680
BANDS = (0, 125, 500, 2000, 8000, RATE // 2 + 1)
OPTIONS = {
    'dosbox_pure_audiorate': str(RATE),
    'dosbox_pure_sblaster_conf': 'A220 I7 D1 H5',
    'dosbox_pure_sblaster_type': 'sb16',
    'dosbox_pure_gus': 'false',
}


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def capture_menu(core, original, output, dos_wave):
    if sys.byteorder != 'little':
        raise RuntimeError('The DOS audio callback requires a little-endian host')
    title = output / 'Retail.dosz'
    retail_archive(original, title)
    (output / 'frames').mkdir()
    with wave.open(str(dos_wave), 'wb') as wav:
        wav.setparams((2, 2, RATE, 0, 'NONE', 'not compressed'))

        def sample(left, right):
            wav.writeframesraw(struct.pack('<hh', left, right))

        def batch(data, count):
            wav.writeframesraw(c.string_at(data, count * 4))
            return count

        result = capture(core, title, output, FRAMES, {900, 1500}, {},
                         options=OPTIONS, audio_sample=sample, audio_batch=batch)
        if result['sample_rate'] != RATE:
            raise ValueError(f"Unexpected libretro sample rate {result['sample_rate']}")
    return dict(result, core_sha256=digest(core), archive_sha256=digest(title))


def read_stereo(path):
    with wave.open(str(path), 'rb') as wav:
        if (wav.getframerate(), wav.getnchannels(), wav.getsampwidth()) != (RATE, 2, 2):
            raise ValueError(f'{path} is not {RATE} Hz stereo signed16 PCM')
        return wav.readframes(wav.getnframes())


def band_power(mid, width, hop):
    frames = np.lib.stride_tricks.sliding_window_view(mid, width)[::hop]
    power = np.abs(np.fft.rfft(frames * np.hanning(width), axis=1)) ** 2
    hz = np.fft.rfftfreq(width, 1 / RATE)
    return np.column_stack([power[:, (hz >= lo) & (hz < hi)].sum(axis=1)
                            for lo, hi in zip(BANDS[:-1], BANDS[1:])])


def markers(pcm):
    stereo = pcm.astype(np.int32)
    onset = np.flatnonzero(np.max(np.abs(stereo), axis=1) >= 128)
    side = np.flatnonzero(np.abs(stereo[:, 0] - stereo[:, 1]) >= 128)
    if not onset.size or not side.size:
        raise ValueError('Missing audible onset or stereo entrance (128-unit threshold)')
    return int(onset[0]), int(side[0])


def mix_metrics(pcm):
    mid = pcm.mean(axis=1)
    side = (pcm[:, 0] - pcm[:, 1]) * 0.5
    energy = band_power(mid, 4096, 1024).sum(axis=0)
    rms = np.sqrt(np.mean(pcm * pcm, axis=0))
    return {'rms_dbfs': (20 * np.log10(rms / 32768)).tolist(),
            'peak': np.max(np.abs(pcm), axis=0).astype(int).tolist(),
            'clipped': ((pcm == -32768) | (pcm == 32767)).sum(axis=0).tolist(),
            'left_right_correlation': float(np.corrcoef(pcm.T)[0, 1]),
            'side_mid_db': float(10 * np.log10((side @ side) / (mid @ mid))),
            'mid_band_power_percent': (100 * energy / energy.sum()).tolist()}


def timing(ref, dos):
    hop = 220
    dt = hop / RATE

    def attacks(pcm):
        powers = band_power(pcm.mean(axis=1), 2048, hop)
        baseline = np.maximum(np.median(powers, axis=0), 1.0)
        return np.maximum(0, np.diff(np.log1p(powers / baseline), axis=0))

    a, b = attacks(ref), attacks(dos)
    width = round(1.8 / dt)
    results = []
    for start in (0.2, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20):
        frame = round(start / dt)
        window = a[frame:frame + width].ravel()
        window = window - window.mean()
        lo = max(0, frame + round(-0.1 / dt))
        hi = min(frame + round(2.0 / dt), len(b) - width)
        matches = []
        for candidate in range(lo, hi + 1):
            test = b[candidate:candidate + width].ravel()
            test = test - test.mean()
            norm = np.sqrt((window @ window) * (test @ test))
            if norm:
                matches.append((float((window @ test) / norm), candidate))
        if not matches:
            raise ValueError(f'No usable DOS spectral attack window near {start}s')
        score, best = max(matches)
        # Reject nearby alternatives when reporting the strongest different beat.
        other = max((s for s, i in matches if abs(i - best) * dt > 0.08), default=None)
        results.append({'ref_seconds': start, 'dos_lag_seconds': (best - frame) * dt,
                        'correlation': score, 'alternate_correlation': other})
    return results


def waveform(ref, dos, matches):
    times = [m['ref_seconds'] for m in matches]
    lags = [m['dos_lag_seconds'] for m in matches]
    slope, intercept = np.polyfit(times, lags, 1)
    a, b = ref.mean(axis=1), dos.mean(axis=1)
    width, radius = RATE // 10, RATE // 100
    rows = []
    for start in (1, 3, 5, 9, 11, 15, 19, 21):
        i = start * RATE
        j = round((start * (1 + slope) + intercept) * RATE) - radius
        window = a[i:i + width]
        window = window - window.mean()
        end = j + 2 * radius + width
        if j < 0 or end > len(b):
            raise ValueError(f'DOS audio ends outside the aligned waveform window at {start}s')
        search = b[j:end]
        choices = np.lib.stride_tricks.sliding_window_view(search, width)
        base = window @ window
        # Prefix sums give each candidate's DC-removed energy without copying windows.
        dc = np.r_[0, search.cumsum()]
        energy = np.r_[0, (search * search).cumsum()]
        variances = energy[width:] - energy[:-width] - (dc[width:] - dc[:-width]) ** 2 / width
        numer = choices @ window
        norms = np.sqrt(base * np.maximum(0, variances))
        scores = np.divide(numer, norms, out=np.full_like(numer, -np.inf), where=norms > 0)
        best = int(np.argmax(scores))
        if not np.isfinite(scores[best]):
            raise ValueError(f'Silent waveform window at {start}s')
        rows.append({'ref_seconds': start, 'dos_lag_seconds': (j + best - i) / RATE,
                     'correlation': float(scores[best]), 'dos_gain': float(numer[best] / base)})
    return {'attack_lag_drift_ms_per_second': float(1000 * slope), 'windows': rows}


def compare(pcm, dos):
    captures = [np.frombuffer(data, '<i2').reshape(-1, 2) for data in (pcm, dos)]
    signals, metrics, onsets = [], [], []
    for values in captures:
        onset, side = markers(values)
        if len(values) < max(onset + 23 * RATE, side + 10 * RATE):
            raise ValueError('Need 23 audible seconds and 10 seconds after stereo entry')
        signals.append(values[onset:onset + 23 * RATE].astype(float))
        result = mix_metrics(values[side:side + 10 * RATE].astype(float))
        result.update(frames=len(values), onset_frame=onset, stereo_frame=side,
                      stereo_seconds_after_onset=(side - onset) / RATE)
        metrics.append(result)
        onsets.append(onset)
    matches = timing(*signals)
    return {'sample_rate': RATE, 'bands_hz': list(BANDS), 'staged': metrics[0], 'dos': metrics[1],
            'dos_start_offset_seconds': (onsets[1] - onsets[0]) / RATE,
            'spectral_attacks': matches, 'local_waveform': waveform(*signals, matches)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--original', type=Path, default=ROOT / 'orig/Jazz')
    parser.add_argument('--mus', type=Path, default=ROOT / 'takeme/Jazz/MUS/MENUSNG.MUS')
    parser.add_argument('--output-dir', type=Path, required=True)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument('--core', type=Path, help='Capture with this DOSBox Pure core')
    source.add_argument('--dos-wave', type=Path, help='Analyze a prior 44100 Hz stereo capture')
    args = parser.parse_args()
    output = args.output_dir.resolve()
    output.mkdir()
    renderer, psm = ROOT / 'tools/psm2wav', args.original / 'MENUSNG.PSM'
    render_wave = output / 'MENUSNG-xmp.wav'
    record = json.loads(args.mus.with_name('manifest.json').read_text())['MENUSNG']
    subprocess.run([str(renderer), str(psm), str(render_wave), '120'], check=True, timeout=15)
    identities = {key + '_sha256': digest(path) for key, path in
                  (('source', psm), ('mus', args.mus), ('producer', renderer),
                   ('converter', ROOT / 'tools/musenc.py'), ('wav', render_wave))}
    for key, identity in identities.items():
        if identity != record[key]:
            raise ValueError(f'MENUSNG manifest mismatch: {key}')
    pcm = read_stereo(render_wave)
    if decode_m3b1_interleaved(args.mus) != pcm:
        raise ValueError('Staged MENUSNG samples differ from the pinned PSM render')
    receipt = dict(identities, decoded_pcm_sha256=hashlib.sha256(pcm).hexdigest())
    dos_wave = args.dos_wave
    if args.core:
        dos_wave = output / 'dos-menu.wav'
        receipt['capture'] = capture_menu(args.core.resolve(strict=True), args.original, output, dos_wave)
    receipt['dos_wav_sha256'] = digest(dos_wave)
    receipt.update(compare(pcm, read_stereo(dos_wave)))
    (output / 'receipt.json').write_text(json.dumps(receipt, indent=2, allow_nan=False) + '\n')
    print(output / 'receipt.json')


if __name__ == '__main__':
    main()
