#!/usr/bin/env python3
"""Capture retail Jazz in DOSBox Pure with frame-indexed physical keyboard input.

Use only a local legally supplied corpus and core. The executable and every
other DOS payload are verified against the retail manifest before booting.
A capture is not a parity result; evaluate named gameplay witnesses across
this run and an independent shipping ISO replay.
"""
import argparse
import ctypes as c
import hashlib
import json
import os
from pathlib import Path
import re
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
# libretro.h environment commands, callback signatures, and RETROK values.
KEYS = {'ENTER': 13, 'ESC': 27, 'SPACE': 32, 'P': 112, 'UP': 273,
        'DOWN': 274, 'RIGHT': 275, 'LEFT': 276, 'CTRL': 306, 'ALT': 308}
ENVIRONMENT = c.CFUNCTYPE(c.c_bool, c.c_uint, c.c_void_p)
VIDEO = c.CFUNCTYPE(None, c.c_void_p, c.c_uint, c.c_uint, c.c_size_t)
AUDIO = c.CFUNCTYPE(None, c.c_int16, c.c_int16)
AUDIO_BATCH = c.CFUNCTYPE(c.c_size_t, c.c_void_p, c.c_size_t)
INPUT_POLL = c.CFUNCTYPE(None)
INPUT_STATE = c.CFUNCTYPE(c.c_int16, c.c_uint, c.c_uint, c.c_uint, c.c_uint)
KEYBOARD = c.CFUNCTYPE(None, c.c_bool, c.c_uint, c.c_uint32, c.c_uint16)


class Variable(c.Structure):
    _fields_ = [('key', c.c_char_p), ('value', c.c_char_p)]


class SystemInfo(c.Structure):
    _fields_ = [('name', c.c_char_p), ('version', c.c_char_p),
                ('extensions', c.c_char_p), ('need_fullpath', c.c_bool),
                ('block_extract', c.c_bool)]


class GameInfo(c.Structure):
    _fields_ = [('path', c.c_char_p), ('data', c.c_void_p),
                ('size', c.c_size_t), ('meta', c.c_char_p)]



class AVInfo(c.Structure):
    _fields_ = [('base_width', c.c_uint), ('base_height', c.c_uint),
                ('max_width', c.c_uint), ('max_height', c.c_uint),
                ('aspect_ratio', c.c_float), ('fps', c.c_double),
                ('sample_rate', c.c_double)]

def retail_archive(original, title):
    manifest = ROOT / 'docs/evidence/oracle-jazz-files.sha256'
    with ZipFile(title, 'x', compression=ZIP_DEFLATED) as archive:
        for line in manifest.read_text().splitlines():
            expected, name = line.split(maxsplit=1)
            member = name.removeprefix('./')
            data = (original / member).read_bytes()
            if hashlib.sha256(data).hexdigest() != expected:
                raise ValueError(f'Retail input digest mismatch: {member}')
            archive.writestr(ZipInfo(member), data, compress_type=ZIP_DEFLATED)
        archive.writestr(ZipInfo('DOSBOX.BAT'), b'@echo off\r\nFILE0001.EXE\r\n',
                         compress_type=ZIP_DEFLATED)


def key_events(specs, frames):
    events = {}
    ends = {}
    for spec in sorted(specs, key=lambda value: int(value.split('+')[0])):
        match = re.fullmatch(r'(\d+)\+(\d+)=([A-Z]+)', spec)
        if match is None or match[3] not in KEYS:
            raise ValueError(f'Use <frame>+<hold>=<key>: {spec}')
        start, hold = map(int, match.groups()[:2])
        key = KEYS[match[3]]
        if start <= ends.get(key, 0) or not hold or start + hold > frames:
            raise ValueError(f'Key holds must not touch, overlap, or exceed the run: {spec}')
        ends[key] = start + hold
        events.setdefault(start, []).append((True, key))
        events.setdefault(start + hold, []).append((False, key))
    return events


def bind(core, name, return_type, *arguments):
    function = getattr(core, f'retro_{name}')
    function.restype = return_type
    function.argtypes = arguments
    return function


def capture(core_path, title, output, frames, screenshots, events, *,
            options=None, audio_batch=None, audio_sample=None):
    core = c.CDLL(str(core_path))
    if bind(core, 'api_version', c.c_uint)() != 1:
        raise RuntimeError('Unsupported libretro API')
    info = SystemInfo()
    bind(core, 'get_system_info', None, c.POINTER(SystemInfo))(c.byref(info))
    if info.name.lower() not in (b'dosbox-pure', b'dosbox pure'):
        raise ValueError(f'Expected DOSBox Pure, found {info.name!r}')

    directories = {9: os.fsencode(output / 'system'), 31: os.fsencode(output / 'save')}
    for path in directories.values():
        os.mkdir(path)
    overrides = {k.encode(): v.encode() for k, v in (options or {}).items()}
    variables = {}
    keyboard = None
    held = set()
    pixel_format = None
    raster = None
    callback_errors = []
    emitted = 0
    rendered = {}

    def assign(data, typ, value):
        c.cast(data, c.POINTER(typ))[0] = value
        return True

    @ENVIRONMENT
    def environment(command, data):
        nonlocal keyboard, pixel_format
        if command in directories:
            return assign(data, c.c_char_p, directories[command])
        if command == 3:  # GET_CAN_DUPE
            return assign(data, c.c_bool, True)
        if command == 10:  # SET_PIXEL_FORMAT: require XRGB8888
            pixel_format = c.cast(data, c.POINTER(c.c_int))[0]
            return pixel_format == 1
        if command == 12:  # SET_KEYBOARD_CALLBACK
            keyboard = KEYBOARD(c.cast(data, c.POINTER(c.c_void_p))[0])
            return True
        if command == 15:  # GET_VARIABLE
            variable = c.cast(data, c.POINTER(Variable))[0]
            variable.value = variables.get(variable.key)
            return variable.value is not None
        if command == 16:  # SET_VARIABLES: first listed value is the v0 default
            definitions = c.cast(data, c.POINTER(Variable))
            for definition in definitions:
                if definition.key is None:
                    break
                values = definition.value.split(b'; ', 1)[1].split(b'|')
                value = overrides.get(definition.key, values[0])
                if value not in values:
                    callback_errors.append(f'Unsupported core option {definition.key!r}={value!r}')
                variables[definition.key] = value
            return True
        if command == 17:  # GET_VARIABLE_UPDATE
            return assign(data, c.c_bool, False)
        if command == 52:  # GET_CORE_OPTIONS_VERSION
            return assign(data, c.c_uint, 0)
        return command in (11, 18, 32, 35, 37, 44)

    @VIDEO
    def video(data, width, height, pitch):
        nonlocal raster, emitted
        if data:
            if pixel_format != 1 or pitch < width * 4:
                callback_errors.append('Unexpected DOSBox Pure raster format')
                return
            raster = (width, height, pitch, c.string_at(data, pitch * height))
            emitted += 1

    @INPUT_STATE
    def input_state(port, device, index, key):
        # Pure releases a physical key if it is not also reported as held.
        return int(port == 0 and device == 3 and index == 0 and key in held)

    callbacks = {
        'environment': environment,
        'video_refresh': video,
        'audio_sample': AUDIO(audio_sample or (lambda *_: None)),
        'audio_sample_batch': AUDIO_BATCH(audio_batch or (lambda _, count: count)),
        'input_poll': INPUT_POLL(lambda: None),
        'input_state': input_state,
    }
    for name, callback in callbacks.items():
        bind(core, f'set_{name}', None, type(callback))(callback)
    init = bind(core, 'init', None)
    deinit = bind(core, 'deinit', None)
    load = bind(core, 'load_game', c.c_bool, c.POINTER(GameInfo))
    unload = bind(core, 'unload_game', None)
    run = bind(core, 'run', None)
    init()
    try:
        bind(core, 'set_controller_port_device', None, c.c_uint, c.c_uint)(0, 1)
        if not load(c.byref(GameInfo(os.fsencode(title), None, 0, None))):
            raise RuntimeError('DOSBox Pure failed to boot the verified DOSZ')
        try:
            av = AVInfo()
            bind(core, 'get_system_av_info', None, c.POINTER(AVInfo))(c.byref(av))
            if overrides.keys() - variables.keys():
                raise ValueError(f'Undefined core options: {overrides.keys() - variables.keys()}')
            for frame in range(1, frames + 1):
                if frame in events:
                    if not keyboard:
                        raise RuntimeError('Core did not register a keyboard callback')
                    for down, key in events[frame]:
                        if down:
                            held.add(key)
                        else:
                            held.remove(key)
                        keyboard(down, key, 0, 0)
                run()
                if callback_errors:
                    raise RuntimeError(callback_errors[0])
                if frame in screenshots:
                    if raster is None:
                        raise RuntimeError(f'No video by requested frame {frame}')
                    width, height, pitch, pixels = raster
                    rendered[frame] = [width, height, emitted]
                    Image.frombytes('RGB', (width, height), pixels, 'raw', 'BGRX', pitch).save(
                        output / 'frames' / f'{frame}.png')
        finally:
            unload()
    finally:
        deinit()
    return {'core': info.name.decode(), 'version': info.version.decode(),
            'frames_run': frames, 'rasters': rendered,
            'initial_fps': av.fps, 'sample_rate': av.sample_rate,
            'options': {k.decode(): v.decode() for k, v in variables.items()}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--original', type=Path, default=ROOT / 'orig/Jazz')
    parser.add_argument('--core', type=Path, required=True)
    parser.add_argument('--output-dir', type=Path, required=True)
    parser.add_argument('--frames', type=int, required=True)
    parser.add_argument('--key', action='append', default=[], help='1-based frame+hold=KEY')
    parser.add_argument('--samples', type=Path, required=True,
                        help='Whitespace-separated 1-based screenshot frame numbers')
    args = parser.parse_args()
    screenshots = {int(value) for value in args.samples.read_text().split()}
    if not screenshots or min(screenshots) < 1 or max(screenshots) > args.frames:
        parser.error('Sample frames must be inside the run')
    events = key_events(args.key, args.frames)
    core = args.core.resolve(strict=True)
    with core.open('rb') as stream:
        core_digest = hashlib.file_digest(stream, 'sha256').hexdigest()
    output = args.output_dir.resolve()
    output.mkdir()
    (output / 'frames').mkdir()
    title = output / 'Retail.dosz'
    retail_archive(args.original, title)
    result = capture(core, title, output, args.frames, screenshots, events)
    result.update(core_sha256=core_digest, keys=args.key)
    (output / 'capture.json').write_text(json.dumps(result, indent=2) + '\n')
    print(f"{result['core']} {result['version']}: {args.frames} frames, "
          f'{len(screenshots)} captures')


if __name__ == '__main__':
    main()
