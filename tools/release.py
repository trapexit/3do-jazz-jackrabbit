#!/usr/bin/env python3
"""Package project sources separately from private, asset-bearing 3DO images."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import re
import shlex
import subprocess
import sys
import tarfile
import tempfile
try:
    import fcntl
except ImportError:
    fcntl = None

ROOT = Path(__file__).resolve().parents[1]
EXCLUDED_RUNTIME = {
    'Jazz/test_alt.cel',
    'System/Devices/ns.privdevice',
    'System/Folios/debugger.privfolio',
    'System/Programs/what',
}
SOURCE_ROOT_FILES = {
    'Makefile', 'activate-env', '.gitignore', 'README.md',
    'LICENSE', 'LICENSE.md', 'LICENSE.txt',
    'COPYING', 'COPYING.md', 'COPYING.txt',
    'NOTICE', 'NOTICE.md', 'NOTICE.txt',
}
SOURCE_SUFFIXES = {'.c', '.h', '.s', '.py', '.inc', '.md', '.sha256', '.json'}
BOOT_MEMBER = 'System/Kernel/boot_code'
SDK_BOOT_PIN = {
    'bytes': 5996,
    'sha256': '05bb6b85186482538fc18ad15dbdad70ef8b451d3e66922ad7790287e77cc2f3',
}
ISO_BLOCK = 2048
READ_CHUNK = 1024 * 1024
LIST_HEADER = 'Flags      Size         ID Type  RecOffset     Avatar Filename'
LIST_ROW = re.compile(
    r'^([d-][r-][f-])\s+(\d+)\s+(0x[0-9a-fA-F]+)\s+(.*?)\s+'
    r'(0x[0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+)\s+(.+)$')
IMAGE_METADATA = {'Disc label', 'rom_tags', 'signatures'}


def _copy_stage_file(source, target):
    """Copy one regular file, using safe copy-on-write cloning when available."""
    with source.open('rb') as input_, target.open('wb') as output:
        cloned = False
        if fcntl is not None:
            try:
                # Linux FICLONE: independent inode, shared extents until written.
                fcntl.ioctl(output.fileno(), 0x40049409, input_.fileno())
                cloned = True
            except OSError:
                pass
        if not cloned:
            shutil.copyfileobj(input_, output)
    shutil.copystat(source, target)


def identity(path):
    with path.open('rb') as stream:
        digest = hashlib.file_digest(stream, 'sha256').hexdigest()
    return {'bytes': path.stat().st_size, 'sha256': digest}


def stage_private(source, destination, *, executable=None):
    """Copy local runtime material without modifying the user's staging tree."""
    destination.mkdir(parents=True, exist_ok=False)
    for path in sorted(source.rglob('*')):
        relative = path.relative_to(source)
        name = relative.as_posix()
        if path.is_symlink():
            raise ValueError('Runtime stage may not contain symlinks: ' + name)
        if (not path.is_file() or name in EXCLUDED_RUNTIME or path.suffix == '.json'
                or (executable is not None and name == 'LaunchMe')):
            continue
        target = destination / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        _copy_stage_file(path, target)
    if executable is not None:
        shutil.copyfile(executable, destination / 'LaunchMe')
    for required in ('LaunchMe', 'AppStartup', 'BannerScreen',
                     'System/Scripts/startopera', 'System/Tasks/eventbroker',
                     'System/Programs/fscheck'):
        if not (destination / required).is_file():
            raise ValueError('Missing required runtime member: ' + required)


def stage_authored_dsp(destination, emitter, sdk_fixedmono):
    """Build the owned sampler in a fresh stage, never in the user's SDK."""
    target = destination / 'System/Audio/dsp/fixeddualmono.dsp'
    result = subprocess.run(
        [sys.executable, str(emitter), 'emit', str(target),
         '--sdk-fixedmono', str(sdk_fixedmono)],
        check=True, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    proof = json.loads(result.stdout)
    if proof.get('sha256') != identity(target)['sha256']:
        raise RuntimeError('Authored DSP receipt does not identify the staged asset')
    return proof


def stage_sdk_boot(destination, sdk_boot):
    """Only the pinned raw SDK 2.5 bootstrap may enter a new private image."""
    source_pin = identity(sdk_boot)
    if source_pin != SDK_BOOT_PIN:
        raise ValueError('Canonical raw SDK 2.5 boot identity differs: ' + str(sdk_boot))
    target = destination / BOOT_MEMBER
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(sdk_boot, target)
    if identity(target) != source_pin:
        raise RuntimeError('Staged SDK bootstrap differs from its source pin')
    return {'source': str(sdk_boot.absolute()), 'identity': source_pin,
            'member': BOOT_MEMBER}


def stream_identity(stream, count):
    digest = hashlib.sha256()
    remaining = count
    while remaining:
        block = stream.read(min(READ_CHUNK, remaining))
        if not block:
            raise RuntimeError('Short ISO payload')
        digest.update(block)
        remaining -= len(block)
    return {'bytes': count, 'sha256': digest.hexdigest()}


def direct_inventory(image, listing):
    """Read first-avatar extents directly; never materialize another asset tree."""
    files, extents, directories = {}, {}, set()
    names, records = set(), set()
    size = image.stat().st_size
    lines = listing.splitlines()
    if not lines or lines[0] != LIST_HEADER:
        raise ValueError('Unexpected 3dt file-offsets header')
    with image.open('rb') as stream:
        for line in lines[1:]:
            match = LIST_ROW.fullmatch(line)
            if match is None:
                raise ValueError('Unexpected file-offsets row: ' + line)
            flags, count, item_id, kind, record, avatar, name = match.groups()
            parts = name.split('/')
            if (any(part in ('', '.', '..') for part in parts) or
                    any(ord(char) < 32 or ord(char) == 127 for char in name) or
                    '\\' in name or ':' in name):
                raise ValueError('Unsafe ISO member: ' + name)
            folded = name.lower()
            if folded in names:
                raise ValueError('Duplicate ISO member: ' + name)
            names.add(folded)
            count, record, offset = int(count), int(record, 16), int(avatar, 16)
            if record in records or record > size or 72 > size - record:
                raise ValueError('Invalid ISO directory record: ' + name)
            records.add(record)
            if offset % ISO_BLOCK or offset > size or count > size - offset:
                raise ValueError('ISO extent outside image or unaligned: ' + name)
            extents[name] = {'offset': offset, 'bytes': count,
                             'record_offset': record, 'id': int(item_id, 16),
                             'flags': flags, 'type': kind.strip()}
            if flags.startswith('d'):
                directories.add(name)
            else:
                stream.seek(offset)
                files[name] = stream_identity(stream, count)
    occupied = sorted((entry['offset'], entry['offset'] + entry['bytes'], name)
                      for name, entry in extents.items() if entry['bytes'])
    for previous, current in zip(occupied, occupied[1:]):
        if current[0] < previous[1]:
            raise ValueError('Overlapping ISO extents: ' + previous[2] + ', ' + current[2])
    return files, extents, directories


def packed_romtags(image, extents):
    """Bind the actual on-disc 32-byte ROMTags to the read-back file extents."""
    table = extents['rom_tags']
    count = table['bytes']
    if (table['offset'] != ISO_BLOCK or not count or count % 32 or
            count + 32 + 64 > ISO_BLOCK):
        raise ValueError('Unexpected packed ROMTag table extent')
    with image.open('rb') as stream:
        stream.seek(table['offset'])
        raw = stream.read(count + 32)
    if len(raw) != count + 32 or raw[count:] != bytes(32):
        raise ValueError('Packed ROMTags lack their terminating record')
    tags = []
    for offset in range(0, count, 32):
        row = raw[offset:offset + 32]
        if row[0] != 0x0f:
            raise ValueError('Unexpected packed ROMTag subsystem')
        tags.append({'type': row[1], 'version': row[2], 'revision': row[3],
                     'offset': int.from_bytes(row[8:12], 'big'),
                     'bytes': int.from_bytes(row[12:16], 'big')})
    boot = [tag for tag in tags if tag['type'] in (0x06, 0x09, 0x0a, 0x0b, 0x0d)]
    if (len(boot) != 1 or boot[0]['type'] != 0x0d or
            (boot[0]['version'], boot[0]['revision']) != (2, 5)):
        raise ValueError('Actual packed bootstrap ROMTag must be exactly SDK 2.5')
    for tag_type, name in ((0x0d, BOOT_MEMBER), (0x14, 'BannerScreen')):
        matching = [tag for tag in tags if tag['type'] == tag_type]
        entry = extents[name]
        if (len(matching) != 1 or matching[0]['bytes'] != entry['bytes'] or
                table['offset'] + matching[0]['offset'] * ISO_BLOCK != entry['offset']):
            raise ValueError('Packed ROMTag does not bind member extent: ' + name)
    return tags


def verify_image_members(image, stage, listing, expected):
    files, extents, directories = direct_inventory(image, listing)
    if {name.lower() for name in expected} & {name.lower() for name in IMAGE_METADATA}:
        raise ValueError('Runtime stage contains reserved image metadata')
    if set(files) != set(expected) | IMAGE_METADATA:
        raise RuntimeError('Packed image member inventory differs from reviewed stage')
    expected_directories = {parent.as_posix() for name in expected
                            for parent in Path(name).parents if parent != Path('.')}
    if directories != expected_directories:
        raise RuntimeError('Packed image directory inventory differs from reviewed stage')
    label = extents['Disc label']
    if (label['offset'], label['bytes'], label['type'], label['flags']) != (0, 132, '*lbl', '-rf'):
        raise ValueError('Unexpected disc label extent')
    if files['signatures']['bytes'] != 0:
        raise ValueError('Expected disabled zero-length signatures placeholder')
    tags = packed_romtags(image, extents)
    if expected[BOOT_MEMBER] != SDK_BOOT_PIN:
        raise ValueError('Reviewed stage does not contain the canonical raw SDK 2.5 boot')
    with image.open('rb') as stream:
        for name in sorted(expected):
            source = stage / name
            entry = extents[name]
            if name == BOOT_MEMBER:
                # The pinned 5996-byte SDK container has exactly two 64-byte
                # signer slots at 0x16ec..0x176b. No padding/extension is exempt.
                if entry['bytes'] != SDK_BOOT_PIN['bytes']:
                    raise RuntimeError('Packed bootstrap signed extent differs')
                stream.seek(entry['offset'])
                with source.open('rb') as raw:
                    if stream_identity(stream, entry['bytes'] - 128) != stream_identity(raw, entry['bytes'] - 128):
                        raise RuntimeError('Packed bootstrap changed outside its two signature slots')
            elif name == 'BannerScreen':
                source_size = expected[name]['bytes']
                payload_size = next((size for size in (153624, 202752)
                                     if source_size in (size, size + 64)), None)
                if payload_size is None or entry['bytes'] != payload_size + 64:
                    raise RuntimeError('Unexpected BannerScreen signed extent')
                stream.seek(entry['offset'])
                with source.open('rb') as raw:
                    if raw.read(8) != b'\x01APPSCRN':
                        raise RuntimeError('Invalid staged BannerScreen VideoImage header')
                    raw.seek(0)
                    if stream_identity(stream, payload_size) != stream_identity(raw, payload_size):
                        raise RuntimeError('Packed BannerScreen changed outside its signature trailer')
            elif files[name] != expected[name]:
                raise RuntimeError('Packed payload changed unexpectedly: ' + name)
    return ({name: files[name] for name in sorted(expected)}, extents, tags,
            {name: files[name] for name in sorted(IMAGE_METADATA)})


def image_command(command, workspace, label):
    """Retain exact stdout/stderr and return code even when the tool fails."""
    result = subprocess.run(command, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    (workspace / label).write_text(result.stdout)
    (workspace / (label + '.stderr')).write_text(result.stderr)
    (workspace / (label + '.command.json')).write_text(json.dumps(
        {'argv': command, 'returncode': result.returncode}, indent=2) + '\n')
    result.check_returncode()
    return result.stdout


def source_members():
    for name in sorted(SOURCE_ROOT_FILES):
        path = ROOT / name
        if path.is_symlink():
            raise ValueError('Public source member may not be a symlink: ' + name)
        if path.is_file():
            yield path
    for directory in ('src', 'docs', 'tools'):
        root = ROOT / directory
        if root.is_symlink():
            raise ValueError('Public source member may not be a symlink: ' + directory)
        for path in sorted(root.rglob('*')):
            relative = path.relative_to(ROOT)
            if any(part in ('host', '__pycache__') for part in relative.parts):
                continue
            if path.is_symlink():
                raise ValueError('Public source member may not be a symlink: ' + str(relative))
            if not path.is_file():
                continue
            if path.suffix in SOURCE_SUFFIXES or path.name == 'Makefile':
                yield path


def publish(candidate, output, replace):
    """Publish a complete verified file, without clobbering by default."""
    if replace:
        os.replace(candidate, output)
    else:
        os.link(candidate, output)
        candidate.unlink()


def package_sources(output, replace=False):
    """Only source/documentation roots are eligible, never game/SDK payloads."""
    receipt = output.with_suffix(output.suffix + '.json')
    if not replace:
        for target in (output, receipt):
            if target.exists() or target.is_symlink():
                raise FileExistsError(target)
    output.parent.mkdir(parents=True, exist_ok=True)
    members = list(source_members())
    manifest = {str(path.relative_to(ROOT)): identity(path) for path in members}
    with tempfile.TemporaryDirectory(prefix='.jazz-sources-', dir=output.parent) as temporary:
        temporary = Path(temporary)
        candidate = temporary / 'sources.tar.gz'
        with tarfile.open(candidate, 'x:gz') as archive:
            for path in members:
                archive.add(path, arcname='jazz3do/' + str(path.relative_to(ROOT)), recursive=False)
        with tarfile.open(candidate, 'r:gz') as archive:
            actual = archive.getnames()
            expected = ['jazz3do/' + str(path.relative_to(ROOT)) for path in members]
            if actual != expected:
                raise RuntimeError('Source archive inventory differs from its allowlist')
            for member, path in zip(archive.getmembers(), members):
                if not member.isfile():
                    raise RuntimeError('Source archive member is not a regular file: ' + member.name)
                file_pin = manifest[str(path.relative_to(ROOT))]
                with archive.extractfile(member) as stream:
                    if (member.size != file_pin['bytes'] or
                            hashlib.file_digest(stream, 'sha256').hexdigest() != file_pin['sha256']):
                        raise RuntimeError('Source archive payload mismatch: ' + member.name)
        metadata = temporary / 'manifest.json'
        metadata.write_text(json.dumps(
            {'kind': 'source-only', 'redistribution_authorized': False,
             'archive': identity(candidate), 'members': manifest,
             'excluded': ['original game data', 'converted assets', 'SDK payloads',
                          'BIOS files', 'disc images', 'captures', 'host dependencies']}, indent=2) + '\n')
        # Publish receipts first so a refused receipt cannot leave a new archive.
        publish(metadata, receipt, replace)
        publish(candidate, output, replace)
    print('Verified source-only archive:', output)


def disc_packer():
    """Use the selected SDK host tool, including native Windows installations."""
    selected = shutil.which('3dt')
    if selected:
        return Path(selected)
    devkit = os.environ.get('TDO_DEVKIT_PATH')
    if not devkit:
        devkit = (ROOT / '.devkit-path').read_text().strip()
    host, executable = ('win', '3dt.exe') if os.name == 'nt' else ('linux', '3dt')
    return Path(devkit) / 'bin' / 'tools' / host / executable


def package_image(output, replace=False, *, source=None):
    """A private local build is not a grant to redistribute any included material."""
    log_output = output.with_suffix('.pack.log')
    receipt = output.with_suffix('.manifest.json')
    if not replace:
        for target in (output, log_output, receipt):
            if target.exists() or target.is_symlink():
                raise FileExistsError(target)
    source = ROOT / 'takeme' if source is None else source
    output.parent.mkdir(parents=True, exist_ok=True)
    temporary = Path(tempfile.mkdtemp(prefix='.jazz-private-release-', dir=output.parent))
    stage = temporary / 'stage'
    candidate = temporary / 'image.iso'
    phase = 'staging'
    try:
        if not (source / 'LaunchMe').is_file():
            raise ValueError('Runtime cohort is not current: missing LaunchMe; rebuild normal LaunchMe before packaging')
        from runtime_assets import validate_assets, validate_launchme
        phase = 'runtime-coherence'
        runtime_coherence = validate_assets(ROOT, source, temporary / 'metadata')
        normal_build = validate_launchme(ROOT, source)
        disc_tool = disc_packer()
        stage_private(source, stage)
        for name, expected_identity in runtime_coherence['required_members'].items():
            if identity(stage / name) != expected_identity:
                raise ValueError('Runtime cohort changed while staging: ' + name)
        if identity(stage / 'LaunchMe') != normal_build['executable']:
            raise ValueError('Normal LaunchMe changed while staging')
        devkit = os.environ.get('TDO_DEVKIT_PATH')
        if not devkit:
            devkit = (ROOT / '.devkit-path').read_text().strip()
        sdk_boot = Path(devkit) / 'takeme' / BOOT_MEMBER
        bootstrap = stage_sdk_boot(stage, sdk_boot)
        authored_dsp = stage_authored_dsp(
            stage, ROOT / 'tools/stereo_dsp.py',
            Path(devkit) / 'takeme/System/Audio/dsp/fixedmonosample.dsp')
        # Check runtime program references, not only the copied inventory:
        # a complete copy can still omit a required animated scene owner.
        from jz_scene import validate_scene_assets
        from jz_convert import runtime_scene_prefixes
        routes = json.loads((source / 'Jazz/levels.json').read_text())
        scene_dependencies = validate_scene_assets(stage, runtime_scene_prefixes(routes['levels']))
        expected = {path.relative_to(stage).as_posix(): identity(path)
                    for path in sorted(stage.rglob('*')) if path.is_file()}
        packer_pin = identity(disc_tool)
        (temporary / 'staged-members.json').write_text(json.dumps(expected, indent=2) + '\n')
        (temporary / 'bootstrap.json').write_text(json.dumps(bootstrap, indent=2) + '\n')
        phase = 'pack-and-sign'
        packed = image_command(
            [str(disc_tool), 'pack', str(stage), '-o', str(candidate)], temporary, 'pack.log')
        pack_log = temporary / 'pack.log'
        if 'development signature' in (packed + (temporary / 'pack.log.stderr').read_text()).lower():
            raise RuntimeError('Private image contains a development-signed executable')
        phase = 'signature-verification'
        signatures = json.loads(image_command(
            [str(disc_tool), 'verify', '--format', 'json', str(candidate)], temporary, 'verify.json'))
        if len(signatures) != 1 or signatures[0]['status'] != 'valid':
            raise RuntimeError('Image signature verification failed')
        phase = 'streaming-member-readback'
        listing = image_command(
            [str(disc_tool), 'list', '--format', 'file-offsets', str(candidate)],
            temporary, 'file-offsets.log')
        if (temporary / 'file-offsets.log.stderr').read_text():
            raise RuntimeError('3dt reported a file-offsets inspection diagnostic')
        payload, extents, tags, image_metadata = verify_image_members(candidate, stage, listing, expected)
        if identity(sdk_boot) != bootstrap['identity'] or identity(disc_tool) != packer_pin:
            raise RuntimeError('SDK bootstrap or packer changed during packaging')
        if expected != {path.relative_to(stage).as_posix(): identity(path)
                        for path in stage.rglob('*') if path.is_file()}:
            raise RuntimeError('Reviewed stage changed during packaging')
        phase = 'publication'
        manifest = {'kind': 'private-local-image', 'redistribution_authorized': False,
                    'image': identity(candidate), 'packer': packer_pin,
                    'pack_log': identity(pack_log),
                    'pack_stderr': (temporary / 'pack.log.stderr').read_text(),
                    'signature': signatures[0], 'members': payload,
                    'staged_members': expected, 'extents': extents,
                    'image_metadata': image_metadata, 'romtags': tags,
                    'bootstrap': bootstrap,
                    'authored_dsp': authored_dsp,
                    'runtime_coherence': runtime_coherence,
                    'normal_build': normal_build,
                    'scene_dependencies': scene_dependencies}
        metadata = temporary / 'manifest.json'
        metadata.write_text(json.dumps(manifest, indent=2) + '\n')
        publish(pack_log, log_output, replace)
        publish(metadata, receipt, replace)
        publish(candidate, output, replace)
    except BaseException as error:
        failure = {'status': 'FAILED_PRESERVED_NOT_QUALIFIED', 'phase': phase,
                   'redistribution_authorized': False, 'error': str(error),
                   'error_type': type(error).__name__, 'workspace': str(temporary),
                   'requested_output': str(output), 'candidate': str(candidate)}
        if candidate.is_file():
            failure['candidate_identity'] = identity(candidate)
        if isinstance(error, subprocess.CalledProcessError):
            failure.update({'argv': error.cmd, 'returncode': error.returncode,
                            'stdout': error.stdout, 'stderr': error.stderr})
        (temporary / 'failed-preserved.json').write_text(json.dumps(failure, indent=2) + '\n')
        print('Private image failure preserved in: ' + str(temporary), file=sys.stderr)
        raise
    shutil.rmtree(temporary)
    print('Verified private local image, not cleared for redistribution:', output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('kind', choices=('sources', 'image', 'check-runtime',
                                       'object-begin', 'object-finish', 'link-begin', 'link-finish'))
    parser.add_argument('--output', type=Path)
    parser.add_argument('--source', type=Path)
    parser.add_argument('--stage', type=Path,
                        help='input runtime tree for image/check-runtime (default: takeme)')
    parser.add_argument('--sdk', type=Path)
    parser.add_argument('--command')
    parser.add_argument('--modbin-command')
    parser.add_argument('--replace', action='store_true',
                        help='atomically replace an existing output only after verification')
    args = parser.parse_args()
    if args.stage is not None and args.kind not in ('image', 'check-runtime'):
        parser.error('--stage is only supported for image and check-runtime')
    stage = args.stage.absolute() if args.stage is not None else ROOT / 'takeme'
    if args.kind == 'check-runtime':
        from runtime_assets import validate_assets, validate_launchme
        with tempfile.TemporaryDirectory(prefix='jazz-runtime-admission-') as workspace:
            validate_assets(ROOT, stage, Path(workspace))
            validate_launchme(ROOT, stage)
        return
    if args.output is None:
        parser.error('--output is required')
    if args.kind == 'object-begin':
        from runtime_assets import object_begin
        if args.source is None or args.sdk is None or args.command is None:
            parser.error('object-begin requires --source, --sdk and --command')
        object_begin(ROOT, args.output, args.source, shlex.split(args.command), args.sdk)
    elif args.kind == 'object-finish':
        from runtime_assets import object_finish
        object_finish(args.output)
    elif args.kind == 'link-begin':
        from runtime_assets import link_begin
        if args.command is None or args.modbin_command is None:
            parser.error('link-begin requires --command and --modbin-command')
        link_begin(ROOT, args.output, shlex.split(args.command), shlex.split(args.modbin_command))
    elif args.kind == 'link-finish':
        from runtime_assets import link_finish
        link_finish(ROOT, args.output)
    elif args.kind == 'sources':
        package_sources(args.output.absolute(), replace=args.replace)
    else:
        package_image(args.output.absolute(), replace=args.replace, source=stage)


if __name__ == '__main__':
    main()
