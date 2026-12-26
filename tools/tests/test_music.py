#!/usr/bin/env python3
"""Host audio contracts, using shipped hash-bound PSMs and production converters.

Run after `make -C tools libxmp all`: python3 tools/tests/test_music.py.
This does not claim libxmp PCM equals MASI/Sound Blaster output.
"""
import contextlib
import hashlib
import importlib.util
import io
import json
import struct
import subprocess
import sys
import tempfile
import unittest
import wave
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("musenc", ROOT / "tools/musenc.py")
MUS = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MUS)
ORIGINAL = ROOT / "orig/Jazz"


def independent_owner_counts(frames):
    """Independent finite format contract, not the encoder's owner planner."""
    if frames < 64:
        repeats = 1
        while frames * repeats < 64:
            repeats += 1
        return [(frames * repeats,)]
    owners = []
    remaining = frames
    while remaining > 4094:
        if 4094 < remaining < 4158:
            owners.extend(((4030,), (64, remaining - 4094)))
            return owners
        owners.append((4094,))
        remaining -= 4094
    owners.append((remaining,))
    return owners


def decode_m3b1_expanded(mus_path):
    """Independently traverse every owner and every packet, including short repeats."""
    blob = mus_path.read_bytes()
    if len(blob) < 2048 or blob[:4] != b"M3B1" or any(blob[16:2048]):
        raise ValueError("bad M3B1 header")
    rate, channels, count = struct.unpack_from(">III", blob, 4)
    if rate != 44100 or channels != 2 or count == 0 or count % 4:
        raise ValueError("bad canonical extent")
    result = bytearray()
    offset = 2048
    for packets in independent_owner_counts(count // 4):
        lanes = []
        owner_start = offset
        for _ in range(2):
            lane = []
            for frames in packets:
                if struct.unpack_from(">H", blob, offset)[0] != frames:
                    raise ValueError("unexpected lane packet count")
                offset += 2
                lane.extend(struct.unpack_from(">%dh" % frames, blob, offset))
                offset += frames * 2
                if frames % 2 == 0:
                    if blob[offset:offset + 2] != b"\0\0":
                        raise ValueError("nonzero lane alignment pad")
                    offset += 2
            lanes.append(lane)
        if not (256 <= offset - owner_start <= 16384) or sum(packets) < 64:
            raise ValueError("unsafe DMA owner extent")
        samples = [sample for pair in zip(*lanes) for sample in pair]
        result.extend(struct.pack("<%dh" % len(samples), *samples))
    if len(blob) != (offset + 2047) // 2048 * 2048 or any(blob[offset:]):
        raise ValueError("wrong sector extent or nonzero end pad")
    return bytes(result), count


def decode_m3b1_interleaved(mus_path):
    expanded, count = decode_m3b1_expanded(mus_path)
    canonical = expanded[:count]
    if len(expanded) % count or expanded != canonical * (len(expanded) // count):
        raise ValueError("expanded short track is not whole identical canonical cycles")
    return canonical


class MusicSourceTests(unittest.TestCase):
    def test_every_shipped_restart_reaches_first_audible_order(self):
        paths = sorted(ORIGINAL.glob("*.PSM"))
        self.assertEqual(len(paths), 35)
        hashes = {}
        for line in (ROOT / "docs/evidence/oracle-jazz-files.sha256").read_text().splitlines():
            digest, name = line.split(maxsplit=1)
            hashes[Path(name).name] = digest
        for path in paths:
            with self.subTest(track=path.name):
                audit = MUS.audit_psm_loop(path)
                self.assertEqual(audit["source_sha256"], hashes[path.name])
                self.assertEqual(audit["restart_order"], 0)
                self.assertLess(audit["restart_command"], audit["first_order_command"])
                self.assertEqual(audit["restart_command"], 4 if path.stem == "SONG3" else 3)
        song3 = MUS.audit_psm_loop(ORIGINAL / "SONG3.PSM")
        self.assertEqual(song3["first_order_command"], 7)
        self.assertEqual(song3["orders"][0], "P1  ")

    def test_unreviewed_nonzero_audible_restart_is_rejected(self):
        blob = bytearray((ORIGINAL / "SONG3.PSM").read_bytes())
        position = blob.index(b"OPLH")
        size = struct.unpack_from("<I", blob, position + 4)[0]
        # Move the original command04 target from channel-pan command4 to
        # the SECOND play-order command8. MUS3 still loops the whole audible song.
        struct.pack_into("<H", blob, position + 8 + size - 3, 8)
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "nonzero.PSM"
            path.write_bytes(blob)
            with self.assertRaisesRegex(ValueError, "explicit-loop format"):
                MUS.audit_psm_loop(path)


class MusicContainerTests(unittest.TestCase):
    def test_lossless_big_endian_planar_signed_extremes(self):
        samples = (-32768, 32767, -32767, 32766, -1, 1, 0, -8192)
        with tempfile.TemporaryDirectory() as directory:
            wav = Path(directory) / "input.wav"
            mus = Path(directory) / "output.MUS"
            with wave.open(str(wav), "wb") as output:
                output.setparams((2, 2, 44100, 0, "NONE", "not compressed"))
                output.writeframes(struct.pack("<8h", *samples))
            self.assertEqual(MUS.encode_wav_to_mus(wav, mus), (44100, 2, 16))
            self.assertEqual(MUS.read_mus_header(mus), (44100, 2, 16))
            expected = (b"M3B1" + struct.pack(">III", 44100, 2, 16) + bytes(2032) +
                        struct.pack(">H64hH", 64, *(samples[0::2] * 16), 0) +
                        struct.pack(">H64hH", 64, *(samples[1::2] * 16), 0))
            self.assertEqual(mus.read_bytes(), expected + bytes(4096 - len(expected)))
            canonical = struct.pack("<8h", *samples)
            self.assertEqual(decode_m3b1_interleaved(mus), canonical)

    def test_full_block_and_compact_partial_block_preserve_channel_boundary(self):
        self.assertEqual(MUS.BLOCK_FRAMES, 4094)
        self.assertEqual(MUS.BLOCK_BYTES, 16384)
        with tempfile.TemporaryDirectory() as directory:
            wav = Path(directory) / "boundary.wav"
            mus = Path(directory) / "boundary.MUS"
            for frame_count, physical_bytes in ((1, 264), (2, 264), (63, 512), (64, 264),
                                                 (4093, 16376), (4094, 16384),
                                                 (4095, 16400), (4096, 16408),
                                                 (8189, 32784), (8190, 32792)):
                with self.subTest(frame_count=frame_count):
                    left = tuple(((i * 257) % 65536) - 32768 for i in range(frame_count))
                    right = tuple(32767 - ((i * 911) % 65536) for i in range(frame_count))
                    samples = [sample for pair in zip(left, right) for sample in pair]
                    canonical = struct.pack("<%dh" % len(samples), *samples)
                    with wave.open(str(wav), "wb") as output:
                        output.setparams((2, 2, 44100, 0, "NONE", "not compressed"))
                        output.writeframes(canonical)
                    self.assertEqual(MUS.encode_wav_to_mus(wav, mus),
                                     (44100, 2, frame_count * 4))
                    self.assertEqual(MUS.read_mus_header(mus),
                                     (44100, 2, frame_count * 4))
                    expected = bytearray(b"M3B1" +
                                         struct.pack(">III", 44100, 2, len(canonical)) +
                                         bytes(2032))
                    position = 0
                    for packets in independent_owner_counts(frame_count):
                        for channel in (left, right):
                            packet_position = position
                            for count in packets:
                                values = [channel[i % frame_count]
                                          for i in range(packet_position, packet_position + count)]
                                expected.extend(struct.pack(">H", count))
                                expected.extend(struct.pack(">%dh" % count, *values))
                                if count % 2 == 0:
                                    expected.extend(b"\0\0")
                                packet_position += count
                        position += sum(packets)
                    self.assertEqual(len(expected), 2048 + physical_bytes)
                    expected.extend(bytes(-len(expected) % 2048))
                    self.assertEqual(mus.read_bytes(), bytes(expected))
                    self.assertEqual(decode_m3b1_interleaved(mus), canonical)

    def test_every_short_track_expands_only_complete_identical_loops(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "short.MUS"
            for frames in range(1, 64):
                samples = [value for i in range(frames) for value in (i * 97 - 3100, 1700 - i * 53)]
                be = struct.pack(">%dh" % len(samples), *samples)
                le = struct.pack("<%dh" % len(samples), *samples)
                MUS.encode_pcm_be(be, path)
                expanded, count = decode_m3b1_expanded(path)
                repeats = (64 + frames - 1) // frames
                self.assertEqual(count, frames * 4)
                self.assertEqual(expanded, le * repeats)
                self.assertEqual(decode_m3b1_interleaved(path), le)
                self.assertEqual(list(MUS.owner_packets(frames)), independent_owner_counts(frames))
                self.assertEqual(MUS.read_mus_header(path), (44100, 2, len(le)))
                # A later cycle must be checked, not silently truncated to the first.
                corrupt = bytearray(path.read_bytes())
                corrupt[2050 + frames * 2] ^= 1
                path.write_bytes(corrupt)
                with self.assertRaisesRegex(ValueError, "identical canonical cycles"):
                    decode_m3b1_interleaved(path)
                with self.assertRaisesRegex(ValueError, "repeated short-track PCM"):
                    MUS.read_mus_header(path)

    def test_tiny_final_packets_remain_inside_safe_multiheader_owner(self):
        for frames, tail in ((4095, 1), (4096, 2), (8189, 1), (8190, 2)):
            plan = list(MUS.owner_packets(frames))
            self.assertEqual(plan, independent_owner_counts(frames))
            self.assertEqual(plan[-2:], [(4030,), (64, tail)])
            self.assertEqual(sum(sum(owner) for owner in plan), frames)

    def test_frozen_mus2_repack_preserves_pcm_without_rendering(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "frozen.MUS"
            target = Path(directory) / "grouped.MUS"
            pcm = struct.pack(">4h", -32768, 32767, -1, 1)
            blob = b"MUS2" + struct.pack(">III", 44100, 2, len(pcm)) + pcm
            source.write_bytes(blob)
            receipt = MUS.repack_mus2(source, target)
            self.assertEqual(source.read_bytes(), blob)
            self.assertEqual(receipt["canonical_pcm_bytes"], len(pcm))
            self.assertEqual(decode_m3b1_interleaved(target),
                             struct.pack("<4h", -32768, 32767, -1, 1))
            with self.assertRaisesRegex(ValueError, "overwritten"):
                MUS.repack_mus2(source, source)

    def test_frozen_mus2_repack_refuses_hardlinked_output_without_touching_source(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "frozen.MUS"
            alias = Path(directory) / "hardlink.MUS"
            pcm = struct.pack(">4h", -32768, 32767, -1, 1)
            original = b"MUS2" + struct.pack(">III", 44100, 2, len(pcm)) + pcm
            source.write_bytes(original)
            alias.hardlink_to(source)
            with self.assertRaisesRegex(ValueError, "overwritten"):
                MUS.repack_mus2(source, alias)
            self.assertEqual(source.read_bytes(), original)
            self.assertEqual(alias.read_bytes(), original)

    def test_bad_container_extents_and_rates(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "bad.MUS"
            for rate, channels, count, payload in (
                    (22050, 2, 4, b"\0" * 4),
                    (44100, 1, 4, b"\0" * 4),
                    (44100, 0, 4, b"\0" * 4),
                    (44100, 3, 4, b"\0" * 4),
                    (44100, 2, 0, b""),
                    (44100, 2, 2, b"\0" * 2),
                    (44100, 2, 6, b"\0" * 6),
                    (44100, 2, 4, b"\0" * 3),
                    (44100, 2, 4, b"\0" * 8),
                    (44100, 2, 16396, b"\0" * 16394),
                    (44100, 2, 0x7ffffff0, b"\0" * 4)):
                with self.subTest(rate=rate, channels=channels, count=count, payload=payload):
                    blob = b"M3B1" + struct.pack(">III", rate, channels, count) + bytes(2032) + payload
                    path.write_bytes(blob + bytes(-len(blob) % 2048))
                    with self.assertRaises(ValueError):
                        MUS.read_mus_header(path)
            for blob in (b"", b"M3B1" + b"\0" * 11,
                         b"MUS3" + struct.pack(">III", 44100, 2, 4) + b"\0" * 264,
                         b"MUS1" + struct.pack(">II", 44100, 4) + b"\0" * 4,
                         b"MUS2" + struct.pack(">III", 44100, 2, 4) + b"\0" * 4):
                with self.subTest(header=blob):
                    path.write_bytes(blob)
                    with self.assertRaises(ValueError):
                        MUS.read_mus_header(path)

    def test_packet_counts_pads_and_truncation_are_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "packet.MUS"
            MUS.encode_pcm_be(struct.pack(">hh", -2, 1) * 64, path)
            valid = path.read_bytes()
            self.assertEqual(len(valid), 4096)
            for offset, reason in ((16, "header padding"), (2047, "header padding"),
                                   (2048, "packet count"), (2178, "packet count/pad"),
                                   (2180, "packet count"), (2310, "packet count/pad"),
                                   (2312, "end padding"), (4095, "end padding")):
                with self.subTest(offset=offset):
                    changed = bytearray(valid)
                    changed[offset] ^= 1
                    path.write_bytes(changed)
                    with self.assertRaisesRegex(ValueError, reason):
                        MUS.read_mus_header(path)
            for malformed in (valid[:2312], valid[:-1], valid + b"\0", valid + bytes(2048)):
                path.write_bytes(malformed)
                with self.assertRaisesRegex(ValueError, "extent"):
                    MUS.read_mus_header(path)

    def test_target_runner_fixtures_match_canonical_pcm_and_exact_sector_wire(self):
        with mock.patch.object(sys, "path", [str(Path(__file__).parent), *sys.path]):
            from run_target_smoke import write_audio_fixtures

        with tempfile.TemporaryDirectory() as directory:
            stage = Path(directory)
            music = stage / "Jazz/MUS"
            music.mkdir(parents=True)
            write_audio_fixtures(stage)
            for name, frames, phase in (("STEREO", 8190, False), ("STEREOODD", 8189, False),
                                        ("PHASE", 8190, True), ("PHASEODD", 8189, True)):
                with self.subTest(name=name):
                    target = music / (name + ".MUS")
                    left = [(index * 97 + 1234) % 24000 - 12000 if phase else 12000
                            for index in range(frames)]
                    right = [(index * 173 + 6543) % 16000 - 8000 if phase else -8000
                             for index in range(frames)]
                    canonical = [sample for pair in zip(left, right) for sample in pair]
                    self.assertEqual(decode_m3b1_interleaved(target),
                                     struct.pack("<%dh" % len(canonical), *canonical))
                    oracle = stage / "expected.MUS"
                    MUS.encode_pcm_be(struct.pack(">%dh" % len(canonical), *canonical), oracle)
                    self.assertEqual(target.read_bytes(), oracle.read_bytes())

    def test_migration_requires_exact_complete_album_and_preserves_every_payload(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            stage = root / "MUS"
            stage.mkdir()
            manifest = stage / "manifest.json"
            records, old_tracks = {}, {}
            with mock.patch.object(MUS, "MUS_OUT_DIR", stage), \
                    mock.patch.object(MUS, "WORK_TMP_DIR", root / "work"):
                for source in sorted(ORIGINAL.glob("*.PSM")):
                    name = source.stem
                    count = 64 * 4
                    payload = (struct.pack(">H64hH", 64, *([len(records) + 100] * 64), 0) +
                               struct.pack(">H64hH", 64, *([-200] * 64), 0))
                    legacy = b"MUS3" + struct.pack(">III", 44100, 2, count) + payload
                    old_tracks[name] = legacy
                    (stage / (name + ".MUS")).write_bytes(legacy)
                    records[name] = {
                        **MUS._current_provenance(name), **MUS.audit_psm_loop(source),
                        "converter_sha256": "1" * 64, "converter_file_bytes": 123,
                        "container": "MUS3", "canonical_pcm_bytes": count,
                        "mus_payload_bytes": len(payload), "mus_file_bytes": len(legacy),
                        "mus_sha256": hashlib.sha256(legacy).hexdigest(),
                        "wav_sha256": "2" * 64,
                    }
                self.assertEqual(len(records), 35)
                frozen = MUS._manifest_bytes(records)
                manifest.write_bytes(frozen)
                last = sorted(records)[-1]
                path = stage / (last + ".MUS")
                with mock.patch.object(MUS, "MUS3_MANIFEST_SHA256",
                                       hashlib.sha256(frozen).hexdigest()), \
                        contextlib.redirect_stderr(io.StringIO()), \
                        contextlib.redirect_stdout(io.StringIO()):
                    altered = bytearray(old_tracks[last])
                    altered[18] ^= 1
                    for bad in (None, bytes(altered), old_tracks[last][:-1]):
                        if bad is None:
                            path.unlink()
                        else:
                            path.write_bytes(bad)
                        before = {p.name: p.read_bytes() for p in stage.iterdir()}
                        self.assertEqual(MUS.cmd_migrate_mus3(), 1)
                        self.assertEqual({p.name: p.read_bytes() for p in stage.iterdir()}, before)
                    path.write_bytes(old_tracks[last])
                    manifest.write_bytes(frozen + b"\n")
                    self.assertEqual(MUS.cmd_migrate_mus3(), 1)
                    self.assertEqual(manifest.read_bytes(), frozen + b"\n")
                    manifest.write_bytes(frozen)
                    self.assertEqual(MUS.cmd_migrate_mus3(), 0)
                migrated = json.loads(manifest.read_bytes())
                self.assertEqual(set(migrated), set(old_tracks))
                for name, old in old_tracks.items():
                    new = (stage / (name + ".MUS")).read_bytes()
                    self.assertEqual(new, b"M3B1" + old[4:16] + bytes(2032) +
                                     old[16:] + bytes(2048 - len(old[16:])))
                    self.assertEqual(migrated[name]["wav_sha256"], records[name]["wav_sha256"])
                    self.assertEqual(migrated[name]["mus_payload_bytes"], len(old) - 16)
                    self.assertEqual(migrated[name]["mus_sha256"], hashlib.sha256(new).hexdigest())
                self.assertEqual(list((root / "work").iterdir()), [])

    def test_wrong_rate_master_is_not_staged(self):
        with tempfile.TemporaryDirectory() as directory:
            wav = Path(directory) / "wrong.wav"
            mus = Path(directory) / "wrong.MUS"
            with wave.open(str(wav), "wb") as output:
                output.setparams((2, 2, 22050, 0, "NONE", "not compressed"))
                output.writeframes(b"\0" * 4)
            with self.assertRaises(ValueError):
                MUS.encode_wav_to_mus(wav, mus)
            self.assertFalse(mus.exists())

    def test_wrong_channels_or_width_master_is_not_staged(self):
        with tempfile.TemporaryDirectory() as directory:
            wav = Path(directory) / "wrong.wav"
            mus = Path(directory) / "wrong.MUS"
            for channels, width in ((1, 2), (3, 2), (2, 1)):
                with self.subTest(channels=channels, width=width):
                    with wave.open(str(wav), "wb") as output:
                        output.setparams((channels, width, 44100, 0, "NONE", "not compressed"))
                        output.writeframes(b"\0" * channels * width)
                    with self.assertRaises(ValueError):
                        MUS.encode_wav_to_mus(wav, mus)
                    self.assertFalse(mus.exists())

    def test_truncated_stereo_master_is_not_staged(self):
        with tempfile.TemporaryDirectory() as directory:
            wav = Path(directory) / "short.wav"
            mus = Path(directory) / "short.MUS"
            with wave.open(str(wav), "wb") as output:
                output.setparams((2, 2, 44100, 0, "NONE", "not compressed"))
                output.writeframes(struct.pack("<4h", -32768, 32767, -1, 1))
            complete = wav.read_bytes()
            for declared_partial in (False, True):
                with self.subTest(declared_partial=declared_partial):
                    blob = bytearray(complete[:-2] if declared_partial else complete[:-1])
                    if declared_partial:
                        struct.pack_into("<I", blob, 4, len(blob) - 8)
                        struct.pack_into("<I", blob, 40, 6)
                    wav.write_bytes(blob)
                    with self.assertRaisesRegex(ValueError, "truncated WAV frames"):
                        MUS.encode_wav_to_mus(wav, mus)
                    self.assertFalse(mus.exists())


class MusicBatchAdmissionTests(unittest.TestCase):
    default_tracks = ["MENUSNG"] + ["SONGCD%d" % i for i in range(9)]

    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.sources = self.root / "orig/Jazz"
        self.sources.mkdir(parents=True)
        self.stage = self.root / "takeme/Jazz/MUS"
        self.renderer = self.root / "tools/psm2wav"
        self.renderer.parent.mkdir()
        self.renderer.write_bytes(b"pinned test renderer identity")
        self.rate = 1000
        self.max_duration = MUS.MAX_DURATION_S
        self.failures = {}
        self.amplitudes = {}
        for name in self.default_tracks:
            (self.sources / (name + ".PSM")).write_bytes(("source:" + name).encode())

    def render(self, argv, capture_output, text):
        name = Path(argv[1]).stem.upper()
        mode = self.failures.get(name, "good")
        if mode == "renderer":
            return subprocess.CompletedProcess(argv, 1, "", "injected renderer failure")
        if mode == "overlong":
            frames = self.rate * 2
        elif mode == "short":
            frames = self.rate // 2
        else:
            frames = self.rate
        amplitude = 0 if mode == "silent" else self.amplitudes.get(name, 1000)
        pcm = struct.pack("<%dh" % (frames * 2), *([amplitude, -amplitude] * frames))
        with wave.open(argv[2], "wb") as output:
            output.setparams((2, 2, self.rate, 0, "NONE", "not compressed"))
            output.writeframes(pcm)
        stdout = ("%s: deterministic temporary path %s\n"
                  "renderer=%s channels=2 format_flags=0 "
                  "policy=44100Hz-stereo-signed16-first-pass\n"
                  % (argv[2], argv[2], MUS.RENDERER))
        return subprocess.CompletedProcess(argv, 0, stdout, "")

    def audit(self, path):
        return {"source_sha256": hashlib.sha256(Path(path).read_bytes()).hexdigest(),
                "orders": ["P1  "], "restart_command": 3,
                "first_order_command": 4, "restart_order": 0}

    def run_batch(self, all_tracks=False):
        output = io.StringIO()
        with mock.patch.object(MUS, "REPO", self.root), \
                mock.patch.object(MUS, "WORK_TMP_DIR", self.root / "build/tmp"), \
                mock.patch.object(MUS, "PSM_DIR", self.sources), \
                mock.patch.object(MUS, "MUS_OUT_DIR", self.stage), \
                mock.patch.object(MUS, "PSM2WAV", self.renderer), \
                mock.patch.object(MUS, "RATE_HZ", self.rate), \
                mock.patch.object(MUS, "MAX_DURATION_S", self.max_duration), \
                mock.patch.object(MUS.subprocess, "run", side_effect=self.render), \
                mock.patch.object(MUS, "audit_psm_loop", side_effect=self.audit), \
                contextlib.redirect_stdout(output):
            result = MUS.cmd_batch(all_tracks)
        self.assertEqual(list((self.root / "build/tmp").iterdir()), [])
        return result, output.getvalue()

    def staged_bytes(self):
        return {path.relative_to(self.stage).as_posix(): path.read_bytes()
                for path in sorted(self.stage.rglob("*")) if path.is_file()}

    def test_rejected_quality_or_later_track_preserves_complete_previous_cohort(self):
        self.assertEqual(self.run_batch()[0], 0)
        original = self.staged_bytes()
        self.assertTrue(original["manifest.json"])
        for mode in ("silent", "short", "overlong"):
            with self.subTest(mode=mode):
                self.failures = {"SONGCD3": mode}
                self.max_duration = 1.5 if mode == "overlong" else MUS.MAX_DURATION_S
                result, output = self.run_batch()
                self.assertEqual(result, 1)
                self.assertIn("REJECTED", output)
                self.assertNotIn("Published", output)
                self.assertEqual(self.staged_bytes(), original)
        self.failures = {"SONGCD8": "silent"}
        self.amplitudes["MENUSNG"] = 1200
        result, _ = self.run_batch()
        self.assertEqual(result, 1)
        self.assertEqual(self.staged_bytes(), original,
                         "an earlier good candidate published before a later rejection")
        self.amplitudes["MENUSNG"] = 1400
        result, _ = self.run_batch(all_tracks=True)
        self.assertEqual(result, 1)
        self.assertEqual(self.staged_bytes(), original,
                         "--all published a subset after an admission failure")

    def test_manifest_is_complete_deterministic_and_merges_only_matching_unselected_records(self):
        self.assertEqual(self.run_batch()[0], 0)
        manifest_path = self.stage / "manifest.json"
        first = manifest_path.read_bytes()
        document = json.loads(first)
        self.assertEqual(set(document), set(self.default_tracks))
        converter = hashlib.sha256(Path(MUS.__file__).read_bytes()).hexdigest()
        producer = hashlib.sha256(self.renderer.read_bytes()).hexdigest()
        for name, record in document.items():
            with self.subTest(track=name):
                self.assertEqual(record["source_sha256"],
                                 hashlib.sha256((self.sources / (name + ".PSM")).read_bytes()).hexdigest())
                self.assertEqual(record["renderer_revision"], MUS.RENDER_REVISION)
                self.assertEqual(record["producer_sha256"], producer)
                self.assertEqual(record["converter_sha256"], converter)
                self.assertEqual(record["mus_sha256"],
                                 hashlib.sha256((self.stage / (name + ".MUS")).read_bytes()).hexdigest())
                self.assertEqual(record["mus_file_bytes"], (self.stage / (name + ".MUS")).stat().st_size)
        self.assertEqual(self.run_batch()[0], 0)
        self.assertEqual(manifest_path.read_bytes(), first)

        (self.sources / "OTHER.PSM").write_bytes(b"unselected original")
        (self.stage / "OTHER.MUS").write_bytes((self.stage / "MENUSNG.MUS").read_bytes())
        retained = dict(document["MENUSNG"])
        retained["source_sha256"] = hashlib.sha256(b"unselected original").hexdigest()
        retained["source_file_bytes"] = len(b"unselected original")
        retained["render_log"] = "stale temporary render log"
        document["OTHER"] = retained
        manifest_path.write_bytes(MUS._manifest_bytes(document))
        self.assertEqual(self.run_batch()[0], 0)
        published = json.loads(manifest_path.read_bytes())
        self.assertEqual(published["OTHER"]["source_sha256"],
                         hashlib.sha256(b"unselected original").hexdigest())
        self.assertNotIn("render_log", published["OTHER"],
                         "obsolete renderer logs are not retained in manifests")

        changed = bytearray((self.stage / "OTHER.MUS").read_bytes())
        changed[2050] ^= 1
        (self.stage / "OTHER.MUS").write_bytes(changed)
        unrelated_bytes = (self.stage / "OTHER.MUS").read_bytes()
        self.assertEqual(self.run_batch()[0], 0)
        self.assertNotIn("OTHER", json.loads(manifest_path.read_bytes()))
        self.assertEqual((self.stage / "OTHER.MUS").read_bytes(), unrelated_bytes,
                         "subset publication removed an unrelated staged output")

        document = json.loads(manifest_path.read_text())
        document["OTHER"] = dict(retained)
        document["OTHER"]["render_log"] = "stale temporary render log"
        manifest_path.write_bytes(MUS._manifest_bytes(document))
        original_source = (self.sources / "OTHER.PSM").read_bytes()
        (self.sources / "OTHER.PSM").write_bytes(b"unselected original changed")
        self.assertEqual(self.run_batch()[0], 0)
        self.assertNotIn("OTHER", json.loads(manifest_path.read_text()),
                         "an unselected record from a changed source is dropped")
        actual = MUS._file_identity(self.stage / "OTHER.MUS")
        record = dict(retained)
        record["mus_file_bytes"] = actual["bytes"]
        record["mus_payload_bytes"] = MUS.mus_payload_bytes(record["canonical_pcm_bytes"])
        record["mus_sha256"] = actual["sha256"]
        document = json.loads(manifest_path.read_text())
        document["OTHER"] = record
        document["OTHER"]["render_log"] = "stale temporary render log"
        manifest_path.write_bytes(MUS._manifest_bytes(document))
        (self.sources / "OTHER.PSM").write_bytes(original_source)
        self.assertEqual(self.run_batch()[0], 0)
        self.assertIn("OTHER", json.loads(manifest_path.read_text()))

        original_renderer = self.renderer.read_bytes()
        self.renderer.write_bytes(b"newer test renderer identity")
        self.assertEqual(self.run_batch()[0], 0)
        self.assertNotIn("OTHER", json.loads(manifest_path.read_text()),
                         "an unselected record from another producer is dropped")
        self.renderer.write_bytes(original_renderer)
        document = json.loads(manifest_path.read_text())
        document["OTHER"] = dict(record)
        manifest_path.write_bytes(MUS._manifest_bytes(document))
        self.assertEqual(self.run_batch()[0], 0)
        self.assertIn("OTHER", json.loads(manifest_path.read_text()))

    def test_publication_failure_rolls_back_the_complete_previous_cohort(self):
        self.assertEqual(self.run_batch()[0], 0)
        original = self.staged_bytes()
        replace = MUS.os.replace
        failed = {"done": False}

        def replace_once(source, destination):
            if (not failed["done"] and Path(destination) == self.stage):
                failed["done"] = True
                raise OSError("injected final publication failure")
            return replace(source, destination)

        with mock.patch.object(MUS.os, "replace", side_effect=replace_once):
            result, output = self.run_batch()
        self.assertEqual(result, 1)
        self.assertIn("Music publication failed", output)
        self.assertEqual(self.staged_bytes(), original)
        self.assertEqual(list(self.stage.parent.glob("musenc-*")), [])


class MusicRendererTests(unittest.TestCase):
    def test_actual_renderer_is_repeatable_and_rejects_partial_loop(self):
        renderer = ROOT / "tools/psm2wav"
        self.assertTrue(renderer.is_file(), "build pinned host renderer first")
        with tempfile.TemporaryDirectory() as directory:
            paths = [Path(directory) / name for name in ("one.wav", "two.wav")]
            for path in paths:
                result = subprocess.run([str(renderer), str(ORIGINAL / "ENDLEVEL.PSM"), str(path)],
                                        capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn("renderer=libxmp-4.7.2", result.stdout)
                renderer_line = next(line for line in result.stdout.splitlines()
                                     if line.startswith("renderer="))
                settings = dict(field.split("=", 1) for field in renderer_line.split())
                self.assertEqual(int(settings["channels"]), 2)
                self.assertEqual(int(settings["format_flags"]), 0)
                with wave.open(str(path), "rb") as master:
                    self.assertEqual(master.getparams()[:3], (2, 2, 44100))
                    self.assertGreater(master.getnframes(), 0)
                    pcm = master.readframes(master.getnframes())
                    self.assertEqual(len(pcm), master.getnframes() * 4)
                    samples = struct.unpack("<%dh" % (len(pcm) // 2), pcm)
                    self.assertNotEqual(samples[0::2], samples[1::2],
                                        "original channel pan must not collapse to mono")
                target = path.with_suffix(".MUS")
                rate, channels, count = MUS.encode_wav_to_mus(path, target)
                self.assertEqual(MUS.read_mus_header(target), (rate, channels, count))
                target_pcm = decode_m3b1_interleaved(target)
                self.assertEqual(target_pcm, pcm)
                self.assertEqual(struct.unpack("<%dh" % (count // 2), target_pcm), samples)
            self.assertEqual(paths[0].read_bytes(), paths[1].read_bytes())
            self.assertEqual(paths[0].with_suffix(".MUS").read_bytes(),
                             paths[1].with_suffix(".MUS").read_bytes())
            short = Path(directory) / "truncated.wav"
            result = subprocess.run([str(renderer), str(ORIGINAL / "MENUSNG.PSM"), str(short), "1"],
                                    capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertFalse(short.exists())


if __name__ == "__main__":
    unittest.main()
