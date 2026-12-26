#!/usr/bin/env python3
"""M3B1 encoder and host-side verifier for the Jazz Jackrabbit 3DO port.

Pipeline:  orig/Jazz/*.PSM --(tools/psm2wav)--> WAV 44100 Hz stereo s16le
           WAV --(this script)--> takeme/Jazz/MUS/<NAME>.MUS

M3B1 container layout (all integers big-endian, for the ARM60 target):
    offset 0   char[4]  magic "M3B1"
    offset 4   u32be    sample rate in Hz (44100)
    offset 8   u32be    channels (2)
    offset 12  u32be    canonical PCM byte count (frame count * 4)
    offset 16  ...      zero bytes through offset 2047
    offset 2048 ...     blocked-planar signed16 PCM packets
    after payload       zero bytes through the next sector boundary

DMA owners store all left packets followed by all right packets, each lane
four-byte aligned and each owner at most16384 bytes. A packet is u16be count n
(1..4094), n signed16 BE samples, then one zero word iff n is even.
Owners contain one packet except a short final tail: split its preceding4094
into4030 and64; the final owner holds [64,tail]. Thus the original tiny/odd
tail packet survives without a tiny DMA attachment. Canonical tracks shorter
than64 frames repeat whole cycles in one packet until at least64 frames.
Header length remains the original canonical length. No filtering, resampling,
audible padding, target copying, or shipping older-format support is added.

Usage:
    musenc.py encode <in.wav> <out.mus>
    musenc.py verify <dir>              print duration/RMS table for *.mus
    musenc.py batch [--all]             render+encode the default track set
    musenc.py migrate-mus3              reframe the verified staged album in place

Default track set: MENUSNG plus SONGCD0..8 for development. Shipping regeneration
must pass --all so scene, bonus and ending requests are also present.
"""

import argparse
import array
import hashlib
import json
import math
import os
import struct
import subprocess
import sys
import shutil
import tempfile
import wave
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
PSM_DIR = REPO / "orig" / "Jazz"
WORK_TMP_DIR = REPO / "build" / "tmp"
MUS_OUT_DIR = REPO / "takeme" / "Jazz" / "MUS"
PSM2WAV = Path(__file__).resolve().parent / "psm2wav"

RENDER_REVISION = "a13276d27feabcf9ee4f982913f718ee05a65cb7"
RENDERER = "libxmp-4.7.2"
RENDER_FORMAT_FLAGS = 0
RATE_HZ = 44100
CHANNELS = 2
SAMPLE_BYTES = 2
FRAME_BYTES = CHANNELS * SAMPLE_BYTES
CONTAINER = "M3B1"
SECTOR_BYTES = 2048
HEADER_FIELDS_BYTES = 16
HEADER_BYTES = SECTOR_BYTES
MUS3_MANIFEST_SHA256 = "0395082d7899ec94372ef10a7a666a2b4ba753489c1885de2609a98f32032dfb"
ALBUM_TRACKS = 35
BLOCK_FRAMES = 4094
BLOCK_BYTES = (BLOCK_FRAMES + 2) * FRAME_BYTES
MIN_OWNER_FRAMES = 64


def _chunks(blob, start, end):
    while start < end:
        if start + 8 > end:
            raise ValueError("truncated PSM chunk header")
        tag, size = struct.unpack_from("<4sI", blob, start)
        start += 8
        if size > end - start:
            raise ValueError("PSM chunk exceeds its owner")
        yield tag, blob[start:start + size]
        start += size


def audit_psm_loop(psm_path):
    """Recover raw MASI command indices, not libxmp's flattened order indices.

    MDRV000D 07f8..082e indexes every OPLH command using size table 07e9.
    Its 08ff handler jumps to that raw index; 0835 dispatches onward until
    a play-order command. Thus SONG3's jump4 still reaches its FIRST order
    (command7), not order1. FILE0001 segment09:27b2 copies OPLH unchanged.
    """
    blob = Path(psm_path).read_bytes()
    if (len(blob) < 12 or blob[:4] != b"PSM " or blob[8:12] != b"FILE" or
            struct.unpack_from("<I", blob, 4)[0] != len(blob) - 12):
        raise ValueError("invalid shipped PSM FILE extent")
    playlists = []
    for tag, chunk in _chunks(blob, 12, len(blob)):
        if tag != b"SONG":
            continue
        for subtag, playlist in _chunks(chunk, 11, len(chunk)):
            if subtag == b"OPLH":
                playlists.append(playlist)
    if len(playlists) != 1:
        raise ValueError("music requires exactly one PSM playlist")
    playlist = playlists[0]
    if len(playlist) < 2:
        raise ValueError("truncated OPLH command count")
    sizes = {0: 0, 1: 4, 4: 2, 7: 1, 8: 1, 12: 6, 13: 3, 14: 2}
    commands = []
    position = 2
    while position < len(playlist):
        opcode = playlist[position]
        position += 1
        size = sizes.get(opcode)
        if size is None or size > len(playlist) - position:
            raise ValueError("unsupported or truncated OPLH opcode")
        commands.append((opcode, playlist[position:position + size]))
        position += size
        if opcode == 0:
            break
    if (position != len(playlist) or not commands or commands[-1][0] != 0 or
            struct.unpack_from("<H", playlist)[0] not in (len(commands), len(commands) - 1)):
        raise ValueError("invalid OPLH command extent")
    jumps = [i for i, (opcode, _) in enumerate(commands) if opcode == 4]
    orders = [i for i, (opcode, _) in enumerate(commands) if opcode == 1]
    if not orders or jumps != [len(commands) - 2]:
        raise ValueError("music requires a terminal OPLH jump")
    target = struct.unpack("<H", commands[jumps[0]][1])[0]
    # Bound dispatch exactly once through the command table. Reject unknown
    # control flow rather than invent a PCM loop marker for an unreviewed song.
    following = next((i for i in orders if i >= target), None)
    if target >= jumps[0] or following != orders[0]:
        raise ValueError("nonzero audible restart needs an explicit-loop format")
    return {"source_sha256": hashlib.sha256(blob).hexdigest(),
            "orders": [commands[i][1].decode("ascii") for i in orders],
            "restart_command": target, "first_order_command": orders[0],
            "restart_order": 0}

MIN_RMS = 100.0        # below this a track is considered silent -> error
MAX_DURATION_S = 400.0


def _lane_packet_bytes(frame_count):
    return ((frame_count + 2) // 2) * 4


def owner_packets(frame_count):
    """The canonical-count-derived owner plan, shared by writer and inspector."""
    if frame_count <= 0:
        raise ValueError("empty canonical PCM")
    if frame_count < MIN_OWNER_FRAMES:
        yield (frame_count * ((MIN_OWNER_FRAMES + frame_count - 1) // frame_count),)
        return
    full, tail = divmod(frame_count, BLOCK_FRAMES)
    split = full > 0 and 0 < tail < MIN_OWNER_FRAMES
    for _ in range(full - int(split)):
        yield (BLOCK_FRAMES,)
    if split:
        yield (BLOCK_FRAMES - MIN_OWNER_FRAMES,)
        yield (MIN_OWNER_FRAMES, tail)
    elif tail:
        yield (tail,)


def mus_payload_bytes(data_bytes):
    frames = data_bytes // FRAME_BYTES
    if frames < MIN_OWNER_FRAMES:
        if frames == 0:
            return 0
        repeated = frames * ((MIN_OWNER_FRAMES + frames - 1) // frames)
        return CHANNELS * _lane_packet_bytes(repeated)
    blocks, tail = divmod(frames, BLOCK_FRAMES)
    extra = 2 * FRAME_BYTES if blocks and 0 < tail < MIN_OWNER_FRAMES else 0
    return (blocks * BLOCK_BYTES + extra +
            (CHANNELS * _lane_packet_bytes(tail) if tail else 0))


def _sector_pad(logical_end):
    return -logical_end % SECTOR_BYTES


def _layout(data_bytes, legacy=False):
    payload_bytes = mus_payload_bytes(data_bytes)
    logical_end = (HEADER_FIELDS_BYTES if legacy else HEADER_BYTES) + payload_bytes
    file_bytes = logical_end if legacy else logical_end + _sector_pad(logical_end)
    if file_bytes > 0x7fffffff:
        raise ValueError("PCM extent exceeds target signed file offsets")
    return payload_bytes, file_bytes


def encode_pcm_be(pcm, mus_path):
    """Package canonical interleaved BE signed16 bytes; never render PCM."""
    if not pcm or len(pcm) % FRAME_BYTES:
        raise ValueError("expected nonempty complete stereo PCM frames")
    payload_bytes, file_bytes = _layout(len(pcm))
    canonical_frames = len(pcm) // FRAME_BYTES
    payload = array.array("h")
    payload.frombytes(pcm)
    if canonical_frames < MIN_OWNER_FRAMES:
        payload *= ((MIN_OWNER_FRAMES + canonical_frames - 1) // canonical_frames)
    mus_path = Path(mus_path)
    mus_path.parent.mkdir(parents=True, exist_ok=True)
    with mus_path.open("wb") as output:
        output.write(CONTAINER.encode("ascii") +
                     struct.pack(">III", RATE_HZ, CHANNELS, len(pcm)) +
                     bytes(HEADER_BYTES - HEADER_FIELDS_BYTES))
        position = 0
        for packets in owner_packets(canonical_frames):
            for channel in range(CHANNELS):
                packet_position = position
                for count in packets:
                    output.write(struct.pack(">H", count))
                    first = packet_position * CHANNELS + channel
                    last = (packet_position + count) * CHANNELS + channel
                    output.write(payload[first:last:CHANNELS].tobytes())
                    if count % 2 == 0:
                        output.write(b"\0\0")
                    packet_position += count
            position += sum(packets)
        output.write(bytes(file_bytes - HEADER_BYTES - payload_bytes))
    return RATE_HZ, CHANNELS, len(pcm)


def repack_mus2(source_path, mus_path):
    """Offline migration from immutable frozen canonical MUS2, not a runtime shim."""
    source_path, mus_path = Path(source_path), Path(mus_path)
    if (source_path.resolve() == mus_path.resolve() or
            (mus_path.exists() and source_path.samefile(mus_path))):
        raise ValueError("canonical source must not be overwritten")
    blob = source_path.read_bytes()
    if len(blob) < HEADER_FIELDS_BYTES or blob[:4] != b"MUS2":
        raise ValueError("expected frozen MUS2 canonical source")
    rate, channels, count = struct.unpack_from(">III", blob, 4)
    if (rate != RATE_HZ or channels != CHANNELS or count == 0 or
            count % FRAME_BYTES or len(blob) != HEADER_FIELDS_BYTES + count):
        raise ValueError("invalid frozen MUS2 canonical extent/rate/channels")
    pcm = blob[HEADER_FIELDS_BYTES:]
    encode_pcm_be(pcm, mus_path)
    return {"source_sha256": hashlib.sha256(blob).hexdigest(),
            "canonical_pcm_sha256": hashlib.sha256(pcm).hexdigest(),
            "canonical_pcm_bytes": count, "mus_sha256": _file_identity(mus_path)["sha256"]}


def encode_wav_to_mus(wav_path, mus_path):
    """Losslessly pack the stereo s16le master into M3B1 channel blocks."""
    with wave.open(str(wav_path), "rb") as w:
        channels = w.getnchannels()
        if channels != CHANNELS or w.getsampwidth() != SAMPLE_BYTES:
            raise ValueError("%s: expected stereo 16-bit WAV" % wav_path)
        rate = w.getframerate()
        if rate != RATE_HZ or w.getcomptype() != "NONE" or w.getnframes() == 0:
            raise ValueError("%s: expected nonempty uncompressed 44100 Hz WAV" % wav_path)
        # One extra requested frame exposes a partial final stereo pair that
        # wave.getnframes() otherwise rounds down from the data chunk size.
        frames = w.readframes(w.getnframes() + 1)
        if len(frames) != w.getnframes() * FRAME_BYTES:
            raise ValueError("%s: truncated WAV frames" % wav_path)

    payload = array.array("h")
    payload.frombytes(frames)
    payload.byteswap()
    return encode_pcm_be(payload.tobytes(), mus_path)


def _inspect_mus(mus_path, legacy=False, converted=None):
    """Inspect one stream; migration copies authenticated packet bytes unchanged."""
    digest = hashlib.sha256()
    magic = "MUS3" if legacy else CONTAINER
    with open(mus_path, "rb") as f:
        head = f.read(HEADER_FIELDS_BYTES)
        digest.update(head)
        if len(head) != HEADER_FIELDS_BYTES or head[:4] != magic.encode("ascii"):
            raise ValueError("%s: bad %s header" % (mus_path, magic))
        rate, channels, num_bytes = struct.unpack(">III", head[4:])
        payload_bytes, file_bytes = _layout(num_bytes, legacy)
        if (rate != RATE_HZ or channels != CHANNELS or
                num_bytes == 0 or num_bytes % FRAME_BYTES or
                os.fstat(f.fileno()).st_size != file_bytes):
            raise ValueError("%s: invalid %s rate/channels/payload/extent" % (mus_path, magic))
        if not legacy:
            header_pad = f.read(HEADER_BYTES - HEADER_FIELDS_BYTES)
            if header_pad != bytes(HEADER_BYTES - HEADER_FIELDS_BYTES):
                raise ValueError("%s: invalid M3B1 header padding" % mus_path)
            digest.update(header_pad)
        if converted is not None:
            converted.write(CONTAINER.encode("ascii") + head[4:] +
                            bytes(HEADER_BYTES - HEADER_FIELDS_BYTES))
        frames = num_bytes // FRAME_BYTES
        for packets in owner_packets(frames):
            for _ in range(CHANNELS):
                for count in packets:
                    packet = f.read(_lane_packet_bytes(count))
                    if (len(packet) != _lane_packet_bytes(count) or
                            struct.unpack_from(">H", packet)[0] != count or
                            (count % 2 == 0 and packet[-2:] != b"\0\0")):
                        raise ValueError("%s: invalid %s packet count/pad/extent" %
                                         (mus_path, magic))
                    if frames < MIN_OWNER_FRAMES:
                        cycle = packet[2:2 + frames * SAMPLE_BYTES]
                        if packet[2:2 + count * SAMPLE_BYTES] != cycle * (count // frames):
                            raise ValueError("%s: invalid repeated short-track PCM" % mus_path)
                    digest.update(packet)
                    if converted is not None:
                        converted.write(packet)
        pad_bytes = _sector_pad(HEADER_BYTES + payload_bytes)
        if not legacy:
            end_pad = f.read(pad_bytes)
            if end_pad != bytes(pad_bytes):
                raise ValueError("%s: invalid M3B1 end padding" % mus_path)
            digest.update(end_pad)
        if f.read(1):
            raise ValueError("%s: trailing bytes after exact %s extent" % (mus_path, magic))
        if converted is not None:
            converted.write(bytes(pad_bytes))
    return rate, channels, num_bytes, {"bytes": file_bytes, "sha256": digest.hexdigest()}


def read_mus_header(mus_path, with_identity=False):
    """Validate only the shipping wire and optionally return exact file identity."""
    result = _inspect_mus(mus_path)
    if with_identity:
        return result
    return result[:3]


def verify_dir(dir_path):
    """Validate every M3B1 file and check its canonical duration."""
    rows, failures = [], 0
    for mus_path in sorted(Path(dir_path).glob("*.MUS")) + \
            sorted(Path(dir_path).glob("*.mus")):
        rate, channels, num_bytes = read_mus_header(mus_path)
        duration = num_bytes / float(SAMPLE_BYTES * channels) / rate
        rows.append((mus_path.name, rate, channels, mus_path.stat().st_size, duration))

    print("%-16s %8s %3s %12s %9s" % ("track", "rate", "chn", "file bytes", "seconds"))
    print("-" * 50)
    total = 0
    for name, rate, channels, file_bytes, duration in rows:
        total += file_bytes
        flag = ""
        if not (1.0 <= duration <= MAX_DURATION_S):
            flag, failures = " BAD-DURATION", failures + 1
        print("%-16s %8d %3d %12d %8.2fs%s" % (name, rate, channels, file_bytes,
                                               duration, flag))
    print("-" * 50)
    print("%d tracks, %.1f MB total" % (len(rows), total / 1e6))

    # Loudness check needs sample data: spot-check via the source WAVs.
    return failures


def rms_of_wav(wav_path):
    with wave.open(str(wav_path), "rb") as w:
        step = max(1, w.getnframes() // 1000000)
        w.setpos(0)
        acc = 0.0
        n = 0
        while True:
            chunk = w.readframes(step)
            if not chunk:
                break
            samples = struct.unpack("<%dh" % (len(chunk) // 2), chunk)
            acc += sum(s * s for s in samples)
            n += len(samples)
    return math.sqrt(acc / n) if n else 0.0


def _file_identity(path):
    data = Path(path).read_bytes()
    return {"bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()}


def _renderer_settings(stdout):
    lines = [line for line in stdout.splitlines() if line.startswith("renderer=")]
    if len(lines) != 1:
        raise ValueError("renderer did not provide exactly one provenance record")
    settings = dict(field.split("=", 1) for field in lines[0].split())
    if settings.get("renderer") != RENDERER:
        raise ValueError("renderer version differs from pinned libxmp")
    if (int(settings["format_flags"]) != RENDER_FORMAT_FLAGS or
            int(settings["channels"]) != CHANNELS):
        raise ValueError("renderer format/channels differ from the pinned configuration")
    return int(settings["format_flags"])


def _manifest_bytes(records):
    return (json.dumps(records, sort_keys=True, indent=2) + "\n").encode("utf-8")


def _current_provenance(name):
    source = PSM_DIR / (name + ".PSM")
    producer = _file_identity(PSM2WAV)
    converter = _file_identity(Path(__file__))
    return {
        "source_file_bytes": source.stat().st_size,
        "source_sha256": hashlib.sha256(source.read_bytes()).hexdigest(),
        "renderer": RENDERER,
        "renderer_revision": RENDER_REVISION,
        "renderer_format_flags": RENDER_FORMAT_FLAGS,
        "channels": CHANNELS,
        "rate_hz": RATE_HZ,
        "producer_file_bytes": producer["bytes"],
        "producer_sha256": producer["sha256"],
        "converter_file_bytes": converter["bytes"],
        "converter_sha256": converter["sha256"],
    }


def _retained_record(name, record):
    if (not name or name != name.upper() or Path(name).name != name or
            "\\" in name or not isinstance(record, dict)):
        return None
    path = MUS_OUT_DIR / (name + ".MUS")
    try:
        _, _, pcm_bytes, actual = read_mus_header(path, with_identity=True)
        if any(record.get(key) != value for key, value in
               _wire_record(CONTAINER, pcm_bytes, actual).items()):
            return None
    except (OSError, ValueError, struct.error):
        return None

    try:
        expected = _current_provenance(name)
    except OSError:
        return None
    for key, value in expected.items():
        if record.get(key) != value:
            return None
    record = dict(record)
    # Older manifests carried a renderer log with temporary paths.
    record.pop("render_log", None)
    return record


def _copy_staged(existing, publication, name):
    target = publication / name
    try:
        os.link(existing, target)
    except OSError:
        shutil.copy2(existing, target)


def _publish_cohort(workspace, accepted, preserve_unselected=False):
    parent = MUS_OUT_DIR.parent
    parent.mkdir(parents=True, exist_ok=True)
    publication = Path(tempfile.mkdtemp(prefix="musenc-publish-",
                                        dir=parent))
    backup = parent / publication.name.replace("publish", "backup", 1)
    old_moved = 0
    try:
        if preserve_unselected and MUS_OUT_DIR.exists():
            for entry in sorted(MUS_OUT_DIR.iterdir()):
                if entry.name == "manifest.json":
                    continue
                if not entry.is_file():
                    raise ValueError("staged music directory contains a non-file: " +
                                     entry.name)
                _copy_staged(entry, publication, entry.name)
        for name in sorted(accepted):
            candidate = workspace / (name + ".MUS")
            if candidate.is_file():
                os.replace(candidate, publication / (name + ".MUS"))
        (publication / "manifest.json").write_bytes(_manifest_bytes(accepted))

        if MUS_OUT_DIR.exists():
            os.replace(MUS_OUT_DIR, backup)
            old_moved = 1
        try:
            os.replace(publication, MUS_OUT_DIR)
        except OSError as publish_error:
            if old_moved:
                os.replace(backup, MUS_OUT_DIR)
            raise publish_error
        if old_moved:
            shutil.rmtree(backup)
            old_moved = 0
    finally:
        if publication.exists():
            shutil.rmtree(publication)
        if old_moved and backup.exists():
            raise RuntimeError("music publication failed; previous cohort retained at " +
                               str(backup))
    return sum((MUS_OUT_DIR / (name + ".MUS")).is_file() for name in accepted)


def _wire_record(container, pcm_bytes, identity):
    return {"container": container,
            "canonical_pcm_bytes": pcm_bytes,
            "mus_payload_bytes": mus_payload_bytes(pcm_bytes),
            "mus_file_bytes": identity["bytes"],
            "mus_sha256": identity["sha256"]}


def cmd_migrate_mus3():
    """Replace the exact previously admitted album; never render or mutate in place."""
    try:
        source_manifest = (MUS_OUT_DIR / "manifest.json").read_bytes()
        if hashlib.sha256(source_manifest).hexdigest() != MUS3_MANIFEST_SHA256:
            raise ValueError("staged MUS3 manifest is not the verified migration source")
        records = json.loads(source_manifest)
        sources = {path.stem: path for path in PSM_DIR.glob("*.PSM")}
        if len(sources) != ALBUM_TRACKS or set(sources) != set(records):
            raise ValueError("MUS3 manifest does not cover the complete shipped PSM album")
        entries = list(MUS_OUT_DIR.iterdir())
        if (set(path.name for path in entries) !=
                {"manifest.json"} | {name + ".MUS" for name in sources} or
                any(path.is_symlink() or not path.is_file() for path in entries)):
            raise ValueError("staged MUS3 directory is not the exact regular-file cohort")

        WORK_TMP_DIR.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="musenc-migrate-", dir=WORK_TMP_DIR) as temporary:
            workspace = Path(temporary)
            accepted = {}
            for name, psm in sorted(sources.items()):
                record = records[name]
                provenance = _current_provenance(name)
                provenance.update(audit_psm_loop(psm))
                converter = {key: provenance.pop(key)
                             for key in ("converter_file_bytes", "converter_sha256")}
                if any(record.get(key) != value for key, value in provenance.items()):
                    raise ValueError("%s: MUS3 source or renderer provenance differs" % name)
                candidate = workspace / (name + ".MUS")
                with candidate.open("wb") as output:
                    _, _, pcm_bytes, old_identity = _inspect_mus(
                        MUS_OUT_DIR / candidate.name, legacy=True, converted=output)
                if any(record.get(key) != value for key, value in
                       _wire_record("MUS3", pcm_bytes, old_identity).items()):
                    raise ValueError("%s: staged MUS3 identity differs" % name)
                _, _, new_pcm_bytes, identity = read_mus_header(candidate, with_identity=True)
                if new_pcm_bytes != pcm_bytes:
                    raise ValueError("%s: migrated canonical extent differs" % name)
                accepted[name] = {**record, **converter,
                                  **_wire_record(CONTAINER, pcm_bytes, identity)}
            published = _publish_cohort(workspace, accepted)
    except (OSError, RuntimeError, ValueError, struct.error) as error:
        print("MUS3 migration failed: %s" % error, file=sys.stderr)
        return 1
    print("Published %d migrated M3B1 tracks and manifest.json" % published)
    return 0


def cmd_batch(all_tracks):
    tracks = None if all_tracks else ["MENUSNG"] + ["SONGCD%d" % i for i in range(9)]
    psms = sorted(PSM_DIR.glob("*.PSM"))
    if not psms:
        raise SystemExit("no PSM files under %s" % PSM_DIR)

    sources = {}
    failures = 0
    for psm in psms:
        name = psm.stem.upper()
        if name in sources:
            print("%-16s REJECTED: duplicate uppercase PSM track name" % name)
            failures += 1
        else:
            sources[name] = psm
    if tracks is None:
        selected = [(name, sources[name]) for name in sorted(sources)]
    else:
        selected = []
        for name in tracks:
            if name not in sources:
                print("%-16s REJECTED: selected source PSM is missing" % name)
                failures += 1
            else:
                selected.append((name, sources[name]))

    WORK_TMP_DIR.mkdir(parents=True, exist_ok=True)
    accepted = {}
    with tempfile.TemporaryDirectory(prefix="musenc-", dir=WORK_TMP_DIR) as temporary:
        workspace = Path(temporary)
        print("%-16s %9s %12s" % ("track", "seconds", "mus bytes"))
        print("-" * 42)
        for name, psm in selected:
            wav_path = workspace / (name + ".wav")
            mus_path = workspace / (name + ".MUS")
            try:
                provenance = audit_psm_loop(psm)
                result = subprocess.run([str(PSM2WAV), str(psm), str(wav_path)],
                                        capture_output=True, text=True)
                if result.returncode != 0:
                    print("%-16s REJECTED RENDER: %s" % (name, result.stderr.strip()))
                    failures += 1
                    continue
                format_flags = _renderer_settings(result.stdout)
                rate, channels, num_bytes = encode_wav_to_mus(wav_path, mus_path)
                actual_rate, actual_channels, actual_bytes, mus_identity = \
                    read_mus_header(mus_path, with_identity=True)
                if (actual_rate, actual_channels, actual_bytes) != (rate, channels, num_bytes):
                    raise ValueError("encoded MUS canonical identity disagrees with WAV")
                duration = num_bytes / float(SAMPLE_BYTES * channels) / rate
                if not (1.0 <= duration <= MAX_DURATION_S):
                    raise ValueError("duration %.3fs is outside 1..%gs" %
                                     (duration, MAX_DURATION_S))
                rms = rms_of_wav(wav_path)
                if rms < MIN_RMS:
                    raise ValueError("silent master (rms=%.0f)" % rms)
                producer = _file_identity(PSM2WAV)
                converter = _file_identity(Path(__file__))
                provenance.update({
                    "source_file_bytes": psm.stat().st_size,
                    "renderer": RENDERER,
                    "renderer_revision": RENDER_REVISION,
                    "renderer_format_flags": format_flags,
                    "channels": channels,
                    "rate_hz": rate,
                    "producer_file_bytes": producer["bytes"],
                    "producer_sha256": producer["sha256"],
                    "converter_file_bytes": converter["bytes"],
                    "converter_sha256": converter["sha256"],
                    **_wire_record(CONTAINER, num_bytes, mus_identity),
                    "policy": "44100Hz stereo signed16 first-pass; not DOS-driver-exact",
                    "wav_sha256": hashlib.sha256(wav_path.read_bytes()).hexdigest()})
                accepted[name] = provenance
                print("%-16s %8.2fs %12d  ok" %
                      (name, duration, mus_identity["bytes"]))
            except (OSError, ValueError, KeyError, StopIteration, struct.error, wave.Error) as error:
                print("%-16s REJECTED: %s" % (name, error))
                failures += 1
        print("-" * 42)
        if not failures:
            failures += verify_dir(workspace)
        if failures:
            print("Music admission failed; staged MUS files and manifest were not changed.")
            return 1

        if not all_tracks:
            try:
                previous = json.loads((MUS_OUT_DIR / "manifest.json").read_text())
            except (OSError, UnicodeError, json.JSONDecodeError):
                previous = {}
            if isinstance(previous, dict):
                for name, record in previous.items():
                    if name not in accepted:
                        retained = _retained_record(name, record)
                        if retained is not None:
                            accepted[name] = retained
        try:
            published = _publish_cohort(workspace, accepted, preserve_unselected=not all_tracks)
        except (OSError, RuntimeError, ValueError) as error:
            print("Music publication failed; staged MUS files and manifest were not changed: %s" %
                  error)
            return 1
        print("Published %d admitted tracks and manifest.json" % published)
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)

    e = sub.add_parser("encode", help="encode one WAV into M3B1")
    e.add_argument("wav")
    e.add_argument("mus")

    sub.add_parser("migrate-mus3", help="atomically reframe the verified staged MUS3 album")
    migrate = sub.add_parser("repack-mus2", help="package frozen canonical MUS2 without rendering")
    migrate.add_argument("source")
    migrate.add_argument("mus")
    v = sub.add_parser("verify", help="print per-track table for a MUS dir")
    v.add_argument("dir")

    b = sub.add_parser("batch", help="render+encode the development track set")
    b.add_argument("--all", action="store_true",
                   help="encode every shipped PSM; required for shipping regeneration")

    args = ap.parse_args()
    if args.cmd == "encode":
        rate, channels, num_bytes = encode_wav_to_mus(Path(args.wav), Path(args.mus))
        print("%s: rate=%d channels=%d pcm_bytes=%d file_bytes=%d" %
              (args.mus, rate, channels, num_bytes, Path(args.mus).stat().st_size))
    elif args.cmd == "verify":
        sys.exit(verify_dir(args.dir))
    elif args.cmd == "batch":
        sys.exit(cmd_batch(args.all))
    elif args.cmd == "migrate-mus3":
        sys.exit(cmd_migrate_mus3())
    elif args.cmd == "repack-mus2":
        print(json.dumps(repack_mus2(args.source, args.mus), sort_keys=True))


if __name__ == "__main__":
    main()
