#!/usr/bin/env python3
"""Release allowlists and publication preserve excluded and existing paths."""

import contextlib
import io
import json
import hashlib
import os
from pathlib import Path
import sys
import tarfile
import subprocess
import tempfile
import unittest
from unittest import mock
import shutil
import struct
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import musenc as M
import release as R
import runtime_assets as A


class ReleaseBoundaryTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.base = Path(self.temporary.name)
        self.root = self.base / 'project'
        self.root.mkdir()
        for name in ('src', 'docs', 'tools'):
            (self.root / name).mkdir()
        self.outside = self.base / 'outside'
        self.outside.mkdir()
        (self.outside / 'secret.py').write_text('private payload\n')
        self.output = self.base / 'sources.tar.gz'
        self.receipt = self.base / 'sources.tar.gz.json'
        patch = mock.patch.object(R, 'ROOT', self.root)
        patch.start()
        self.addCleanup(patch.stop)

    def package_sources(self, replace=False):
        with contextlib.redirect_stdout(io.StringIO()):
            R.package_sources(self.output, replace=replace)

    def test_allowlisted_root_files_reject_live_and_dangling_symlinks(self):
        for name in sorted(R.SOURCE_ROOT_FILES):
            for target in (self.outside / 'secret.py', self.outside / 'missing'):
                with self.subTest(name=name, target=target):
                    path = self.root / name
                    path.symlink_to(target)
                    try:
                        with self.assertRaises(ValueError):
                            self.package_sources()
                        self.assertFalse(self.output.exists())
                        self.assertFalse(self.receipt.exists())
                    finally:
                        path.unlink()

    def test_source_directory_roots_reject_live_and_dangling_symlinks(self):
        for name in ('src', 'docs', 'tools'):
            path = self.root / name
            path.rmdir()
            for target in (self.outside, self.outside / 'missing'):
                with self.subTest(name=name, target=target):
                    path.symlink_to(target, target_is_directory=True)
                    try:
                        with self.assertRaises(ValueError):
                            self.package_sources()
                        self.assertFalse(self.output.exists())
                    finally:
                        path.unlink()
            path.mkdir()

    def test_source_archive_excludes_rights_payloads_and_excluded_symlinks(self):
        (self.root / 'README.md').write_text('public documentation\n')
        notices = {'LICENSE': b'project permission notice\n',
                   'COPYING.txt': b'additional source terms\n',
                   'NOTICE.md': b'third-party attribution\n'}
        for name, content in notices.items():
            (self.root / name).write_bytes(content)
        (self.root / 'LICENSE.DOC').write_bytes(b'original game license, not project source')
        (self.root / 'src' / 'game.c').write_text('int game;\n')
        (self.root / 'tools' / 'host').symlink_to(self.outside, target_is_directory=True)
        (self.root / 'tools' / '__pycache__').symlink_to(self.outside / 'missing')
        for name in ('original', 'takeme', 'sdk'):
            directory = self.root / name
            directory.mkdir()
            (directory / 'secret.py').write_text('must not ship\n')
        (self.root / 'src' / 'game.jlv').write_bytes(b'converted game data')
        self.package_sources()
        with tarfile.open(self.output, 'r:gz') as archive:
            paths = {'README.md', 'src/game.c', *notices}
            self.assertEqual(set(archive.getnames()), {'jazz3do/' + path for path in paths})
            for name, content in notices.items():
                with archive.extractfile('jazz3do/' + name) as member:
                    self.assertEqual(member.read(), content)
            self.assertTrue(all(member.isfile() for member in archive.getmembers()))
        manifest = json.loads(self.receipt.read_text())
        self.assertEqual(manifest['archive'], R.identity(self.output))
        self.assertEqual(set(manifest['members']), paths)
        self.assertFalse(manifest['redistribution_authorized'])

    def test_selected_nested_symlink_is_not_silently_excluded(self):
        (self.root / 'src' / 'secret.py').symlink_to(self.outside / 'secret.py')
        with self.assertRaises(ValueError):
            self.package_sources()
        self.assertFalse(self.output.exists())

    def test_archive_rejects_symlink_swapped_in_after_source_inventory(self):
        target = self.root / 'src' / 'a.c'
        swapped = self.root / 'src' / 'b.c'
        target.write_text('int same;\n')
        swapped.write_bytes(target.read_bytes())
        add = R.tarfile.TarFile.add

        def swap(archive, name, *args, **kwargs):
            if Path(name) == swapped:
                swapped.unlink()
                swapped.symlink_to(target.name)
            return add(archive, name, *args, **kwargs)

        with mock.patch.object(R.tarfile.TarFile, 'add', swap):
            with self.assertRaisesRegex(RuntimeError, 'not a regular file'):
                self.package_sources()
        self.assertFalse(self.output.exists())
        self.assertFalse(self.receipt.exists())

    def test_every_existing_output_is_refused_including_dangling_symlinks(self):
        for kind in ('sources', 'image'):
            output = self.base / ('sources.tar.gz' if kind == 'sources' else 'game.iso')
            paths = ([output, output.with_suffix(output.suffix + '.json')]
                     if kind == 'sources' else
                     [output, output.with_suffix('.pack.log'), output.with_suffix('.manifest.json')])
            package = R.package_sources if kind == 'sources' else R.package_image
            for path in paths:
                for existing_kind in ('file', 'directory', 'dangling-symlink'):
                    with self.subTest(kind=kind, path=path, existing_kind=existing_kind):
                        if existing_kind == 'file':
                            path.write_bytes(b'user data')
                        elif existing_kind == 'directory':
                            path.mkdir()
                        else:
                            path.symlink_to(self.base / 'missing')
                        try:
                            with self.assertRaises(FileExistsError):
                                package(output)
                            if existing_kind == 'file':
                                self.assertEqual(path.read_bytes(), b'user data')
                            elif existing_kind == 'directory':
                                self.assertTrue(path.is_dir())
                            else:
                                self.assertTrue(path.is_symlink())
                                self.assertEqual(path.readlink(), self.base / 'missing')
                            for other in paths:
                                if other != path:
                                    self.assertFalse(other.exists() or other.is_symlink())
                        finally:
                            if existing_kind == 'directory':
                                path.rmdir()
                            else:
                                path.unlink()

    def test_cli_does_not_resolve_away_a_dangling_output_symlink(self):
        self.output.symlink_to(self.base / 'missing')
        with mock.patch.object(sys, 'argv', ['release.py', 'sources', '--output', str(self.output)]):
            with self.assertRaises(FileExistsError):
                R.main()
        self.assertTrue(self.output.is_symlink())
        self.assertFalse((self.base / 'missing').exists())
        self.assertFalse(self.receipt.exists())

    @unittest.skipUnless(shutil.which('make'), 'GNU Make is required')
    def test_make_admits_and_packages_the_selected_stage(self):
        source = Path(__file__).resolve().parents[2]
        shutil.copyfile(source / 'Makefile', self.root / 'Makefile')
        for path in (source / 'tools').glob('*.py'):
            shutil.copyfile(path, self.root / 'tools' / path.name)
        for name, retired in (('takeme', 'mc000.cel'), ('private', 'mc007.cel')):
            stage = self.root / name
            (stage / 'Jazz').mkdir(parents=True)
            (stage / 'Jazz' / retired).touch()
            (stage / 'LaunchMe').touch()
        for name in ('System/Audio/dsp/fixedmonosample.dsp', 'System/Kernel/boot_code'):
            sdk_input = self.root / 'sdk' / 'takeme' / name
            sdk_input.parent.mkdir(parents=True, exist_ok=True)
            sdk_input.touch()
        copy_stamp = self.root / 'build' / '.copy-data.stamp'
        copy_stamp.parent.mkdir()
        copy_stamp.touch()

        output = self.root / 'iso' / 'Jazz.iso'
        output.parent.mkdir()
        output.write_bytes(b'previous private image')
        now = output.stat().st_mtime_ns
        # An ISO newer than every file in the selected alternate stage must
        # still be rebuilt or explicitly refused, not reported as current.
        os.utime(output, ns=(now, now + 3600 * 10**9))

        command = ['make', '--no-print-directory', 'FILESYSTEM=private',
                   'TDO_DEVKIT_PATH=sdk', 'PYTHON="%s" -B' % sys.executable]
        for target in ('runtime-coherence', 'iso'):
            with self.subTest(target=target):
                result = subprocess.run(command + [target], cwd=self.root,
                                        capture_output=True, text=True, timeout=20)
                messages = result.stdout + result.stderr
                self.assertNotEqual(result.returncode, 0, messages)
                self.assertIn('Runtime cohort is not current: mc007.cel:', messages)
                self.assertEqual(output.read_bytes(), b'previous private image')
        failures = list(output.parent.glob('.jazz-private-release-*/failed-preserved.json'))
        self.assertEqual(len(failures), 1)
        self.assertEqual(json.loads(failures[0].read_bytes())['phase'], 'runtime-coherence')


    def test_source_publication_refuses_racing_artifact_or_receipt(self):
        link = R.os.link
        for destination in (self.receipt, self.output):
            for existing_kind in ('file', 'dangling-symlink'):
                with self.subTest(destination=destination, existing_kind=existing_kind):
                    def race(candidate, output):
                        if output == destination:
                            if existing_kind == 'file':
                                with output.open('xb') as stream:
                                    stream.write(b'racing user data')
                            else:
                                output.symlink_to(self.base / 'missing')
                        return link(candidate, output)

                    try:
                        with mock.patch.object(R.os, 'link', side_effect=race):
                            with self.assertRaises(FileExistsError):
                                self.package_sources()
                        if existing_kind == 'file':
                            self.assertEqual(destination.read_bytes(), b'racing user data')
                        else:
                            self.assertTrue(destination.is_symlink())
                        if destination == self.receipt:
                            self.assertFalse(self.output.exists())
                    finally:
                        for path in (self.output, self.receipt):
                            if path.exists() or path.is_symlink():
                                path.unlink()

    def test_replace_waits_for_candidate_verification(self):
        self.output.write_bytes(b'old archive')
        self.receipt.write_bytes(b'old receipt')
        open_archive = R.tarfile.open

        def reject_verification(path, mode):
            if mode == 'r:gz':
                raise RuntimeError('candidate verification failed')
            return open_archive(path, mode)

        with mock.patch.object(R.tarfile, 'open', side_effect=reject_verification):
            with self.assertRaises(RuntimeError):
                self.package_sources(replace=True)
        self.assertEqual(self.output.read_bytes(), b'old archive')
        self.assertEqual(self.receipt.read_bytes(), b'old receipt')
        self.package_sources(replace=True)
        self.assertEqual(json.loads(self.receipt.read_text())['archive'], R.identity(self.output))
        with tarfile.open(self.output, 'r:gz') as archive:
            self.assertEqual(archive.getnames(), [])

    def test_image_failure_preserves_owned_workspace_receipt_and_existing_output(self):
        output = self.base / 'private.iso'
        output.write_bytes(b'previous verified image')
        with mock.patch.dict(os.environ, {'PATH': '', 'TDO_DEVKIT_PATH': str(self.base / 'sdk')}):
            with contextlib.redirect_stderr(io.StringIO()), self.assertRaisesRegex(ValueError, 'LaunchMe'):
                R.package_image(output, replace=True)
        workspaces = list(self.base.glob('.jazz-private-release-*'))
        self.assertEqual(len(workspaces), 1)
        workspace = workspaces[0]
        failure = json.loads((workspace / 'failed-preserved.json').read_text())
        self.assertEqual(failure['status'], 'FAILED_PRESERVED_NOT_QUALIFIED')
        self.assertEqual(failure['phase'], 'staging')
        self.assertFalse(failure['redistribution_authorized'])
        self.assertEqual(failure['workspace'], str(workspace))
        self.assertEqual(failure['candidate'], str(workspace / 'image.iso'))
        self.assertFalse((workspace / 'stage').exists())
        self.assertEqual(output.read_bytes(), b'previous verified image')
        self.assertFalse(output.with_suffix('.manifest.json').exists())

    def test_alternate_runtime_stage_does_not_fall_back_to_default_launchme(self):
        reviewed = self.root / 'takeme'
        reviewed.mkdir()
        executable = reviewed / 'LaunchMe'
        original = b'reviewed executable'
        executable.write_bytes(original)
        alternate = self.root / 'canonical'
        alternate.mkdir()
        output = self.base / 'private.iso'
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaisesRegex(ValueError, 'missing LaunchMe'):
            R.package_image(output, source=alternate)
        self.assertFalse(output.exists())
        self.assertEqual(executable.read_bytes(), original)
        workspace, = self.base.glob('.jazz-private-release-*')
        self.assertEqual(json.loads((workspace / 'failed-preserved.json').read_text())['phase'], 'staging')

    def test_diagnostic_stage_can_supply_executable_without_mutating_assets(self):
        source = self.root / 'canonical'
        stage = self.base / 'staged'
        for name in ('AppStartup', 'BannerScreen', 'System/Scripts/startopera',
                     'System/Tasks/eventbroker', 'System/Programs/fscheck'):
            path = source / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(name.encode())
        executable = self.base / 'diagnostic.aif'
        executable.write_bytes(b'diagnostic executable')
        R.stage_private(source, stage, executable=executable)
        self.assertEqual((stage / 'LaunchMe').read_bytes(), executable.read_bytes())
        self.assertFalse((source / 'LaunchMe').exists())
        self.assertEqual((stage / 'AppStartup').read_bytes(), b'AppStartup')
        (stage / 'AppStartup').write_bytes(b'diagnostic mutation')
        self.assertEqual((source / 'AppStartup').read_bytes(), b'AppStartup')


class ImageFixture(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.base = Path(temporary.name)
        self.image = self.base / 'fixture.iso'
        self.image.write_bytes(bytes(8 * R.ISO_BLOCK))

    @staticmethod
    def row(name, count, offset, record=512, flags='-r-', kind='bin'):
        return f'{flags} {count:11} 0x00000002 {kind:4} {record:#010x} {offset:#010x} {name}'

    def listing(self, *rows):
        return R.LIST_HEADER + '\n' + '\n'.join(rows) + '\n'

    @staticmethod
    def tag(kind, version, revision, offset, size):
        row = bytearray(32)
        row[:4] = bytes((0x0f, kind, version, revision))
        row[8:12] = offset.to_bytes(4, 'big')
        row[12:16] = size.to_bytes(4, 'big')
        return bytes(row)


class DirectImageReadbackTests(ImageFixture):
    def test_streams_actual_bounded_extent_without_including_adjacent_bytes(self):
        payload = bytes(range(256)) * 13
        with self.image.open('r+b') as stream:
            stream.seek(2048)
            stream.write(payload + b'not part of member')
        files, extents, directories = R.direct_inventory(
            self.image, self.listing(self.row('Jazz/pixels.bin', len(payload), 2048)))
        self.assertEqual(files, {'Jazz/pixels.bin': {
            'bytes': len(payload), 'sha256': hashlib.sha256(payload).hexdigest()}})
        self.assertEqual(extents['Jazz/pixels.bin']['offset'], 2048)
        self.assertEqual(directories, set())

    def test_rejects_out_of_bounds_and_unaligned_extents(self):
        size = self.image.stat().st_size
        for count, offset in ((1, size), (1, size + 2048), (2049, size - 2048), (1, 2049)):
            with self.subTest(count=count, offset=offset), self.assertRaises(ValueError):
                R.direct_inventory(self.image, self.listing(self.row('payload', count, offset)))

    def test_rejects_invalid_and_duplicate_directory_records(self):
        size = self.image.stat().st_size
        for record in (size, size - 71):
            with self.subTest(record=record), self.assertRaises(ValueError):
                R.direct_inventory(self.image, self.listing(self.row('payload', 1, 2048, record)))
        with self.assertRaisesRegex(ValueError, 'directory record'):
            R.direct_inventory(self.image, self.listing(
                self.row('one', 1, 2048), self.row('two', 1, 4096)))

    def test_rejects_duplicate_case_colliding_and_unsafe_paths(self):
        for name in ('one', 'ONE'):
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, 'Duplicate'):
                R.direct_inventory(self.image, self.listing(
                    self.row('one', 1, 2048), self.row(name, 1, 4096, 584)))
        for name in ('../one', '/one', 'Jazz//one', 'Jazz/./one', 'C:/one', 'Jazz\\one'):
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, 'Unsafe'):
                R.direct_inventory(self.image, self.listing(self.row(name, 1, 2048)))

    def test_rejects_overlap_including_directory_and_generated_metadata(self):
        for flags, name in (('-r-', 'two'), ('drf', 'Jazz'), ('-r-', 'rom_tags')):
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, 'Overlapping'):
                R.direct_inventory(self.image, self.listing(
                    self.row('one', 2049, 2048),
                    self.row(name, 1, 4096, 584, flags)))

    def test_rejects_unknown_listing_shape_instead_of_skipping_a_member(self):
        for listing in ('', 'Flags invalid\n', self.listing('unparsed member'), self.listing('')):
            with self.subTest(listing=listing), self.assertRaises(ValueError):
                R.direct_inventory(self.image, listing)

    def test_reads_real_romtag_bytes_and_rejects_stale_or_unbound_bootstrap(self):
        with self.image.open('r+b') as stream:
            stream.truncate(90 * R.ISO_BLOCK)
        extents = {'rom_tags': {'offset': 2048, 'bytes': 64},
                   R.BOOT_MEMBER: {'offset': 4096, 'bytes': 5996},
                   'BannerScreen': {'offset': 10240, 'bytes': 153688}}
        banner = self.tag(0x14, 0, 0, 4, 153688)
        def install(boot, terminator=bytes(32)):
            with self.image.open('r+b') as stream:
                stream.seek(2048)
                stream.write(boot + banner + terminator)
        install(self.tag(0x0d, 2, 5, 1, 5996))
        self.assertEqual(R.packed_romtags(self.image, extents)[0]['revision'], 5)
        for boot in (self.tag(0x0d, 1, 0, 1, 5996),
                     self.tag(0x0d, 2, 5, 2, 5996),
                     self.tag(0x0d, 2, 5, 1, 8192),
                     self.tag(0x0b, 2, 5, 1, 5996)):
            install(boot)
            with self.subTest(boot=boot.hex()), self.assertRaises(ValueError):
                R.packed_romtags(self.image, extents)
        install(self.tag(0x0d, 2, 5, 1, 5996), b'x' + bytes(31))
        with self.assertRaisesRegex(ValueError, 'terminating'):
            R.packed_romtags(self.image, extents)

    def test_actual_failed_tool_diagnostics_are_retained(self):
        candidate = self.base / 'candidate.iso'
        code = ('import pathlib,sys; pathlib.Path(sys.argv[1]).write_bytes(b"partial image"); '
                'print("pack stdout"); print("sign failure",file=sys.stderr); sys.exit(9)')
        with self.assertRaises(subprocess.CalledProcessError) as raised:
            R.image_command([sys.executable, '-c', code, str(candidate)], self.base, 'pack.log')
        self.assertEqual(raised.exception.returncode, 9)
        self.assertEqual(candidate.read_bytes(), b'partial image')
        self.assertEqual((self.base / 'pack.log').read_text(), 'pack stdout\n')
        self.assertEqual((self.base / 'pack.log.stderr').read_text(), 'sign failure\n')
        self.assertEqual(json.loads((self.base / 'pack.log.command.json').read_text())['returncode'], 9)


class CanonicalSDKImageTests(ImageFixture):
    def setUp(self):
        super().setUp()
        devkit = os.environ.get('TDO_DEVKIT_PATH')
        if not devkit and (R.ROOT / '.devkit-path').is_file():
            devkit = (R.ROOT / '.devkit-path').read_text().strip()
        if not devkit:
            self.skipTest('canonical SDK raw bootstrap required for private image fixtures')
        sdk = Path(devkit) / 'takeme' / R.BOOT_MEMBER
        if not sdk.is_file():
            self.skipTest('canonical SDK raw bootstrap unavailable')
        self.assertEqual(R.identity(sdk), {
            'bytes': 5996,
            'sha256': '05bb6b85186482538fc18ad15dbdad70ef8b451d3e66922ad7790287e77cc2f3'})
        self.sdk = self.base / 'sdk-boot'
        self.sdk.write_bytes(sdk.read_bytes())
        self.stage = self.base / 'stage'
        self.stage.mkdir()

    def test_actual_old_signed_root_boot_is_not_reused(self):
        old_boot = R.ROOT / 'takeme' / R.BOOT_MEMBER
        if not old_boot.is_file() or old_boot.stat().st_size != 8192:
            self.skipTest('reviewed old signed 8192-byte Root bootstrap unavailable')
        old_identity = R.identity(old_boot)
        target = self.stage / R.BOOT_MEMBER
        target.parent.mkdir(parents=True)
        target.write_bytes(old_boot.read_bytes())
        R.stage_sdk_boot(self.stage, self.sdk)
        self.assertEqual(R.identity(target), R.SDK_BOOT_PIN)
        self.assertNotEqual(R.identity(target), old_identity)
        self.assertEqual(R.identity(old_boot), old_identity)

    def test_staging_replaces_stale_boot_privately_and_rejects_wrong_or_missing_sdk(self):
        source = self.base / 'user-runtime'
        for name in ('LaunchMe', 'AppStartup', 'BannerScreen', R.BOOT_MEMBER,
                     'System/Scripts/startopera', 'System/Tasks/eventbroker',
                     'System/Programs/fscheck'):
            target = source / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(b'stale runtime file')
        original = {path.relative_to(source).as_posix(): R.identity(path)
                    for path in source.rglob('*') if path.is_file()}
        stage = self.base / 'private'
        R.stage_private(source, stage)
        proof = R.stage_sdk_boot(stage, self.sdk)
        self.assertEqual(R.identity(stage / R.BOOT_MEMBER), R.SDK_BOOT_PIN)
        self.assertEqual(proof['identity'], R.identity(self.sdk))
        self.assertEqual(original, {path.relative_to(source).as_posix(): R.identity(path)
                                   for path in source.rglob('*') if path.is_file()})
        canonical = self.sdk.read_bytes()
        self.sdk.write_bytes(canonical[:-1] + bytes((canonical[-1] ^ 1,)))
        with self.assertRaisesRegex(ValueError, 'SDK 2.5'):
            R.stage_sdk_boot(stage, self.sdk)
        self.assertEqual(R.identity(stage / R.BOOT_MEMBER), R.SDK_BOOT_PIN)
        with self.assertRaises(FileNotFoundError):
            R.stage_sdk_boot(stage, self.base / 'absent-sdk-boot')

    def make_image(self):
        boot = self.sdk.read_bytes()
        banner = b'\x01APPSCRN' + bytes(153624 - 8)
        payloads = {'BannerScreen': banner, R.BOOT_MEMBER: boot, 'LaunchMe': b'actual AIF fixture bytes'}
        for name, data in payloads.items():
            path = self.stage / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        expected = {name: R.identity(self.stage / name) for name in payloads}
        packed_boot = boot[:-128] + b'i' * 64 + b'o' * 64
        packed = {'Disc label': bytes(132),
                  'rom_tags': self.tag(0x0d, 2, 5, 1, 5996) + self.tag(0x14, 0, 0, 4, len(banner) + 64),
                  R.BOOT_MEMBER: packed_boot, 'BannerScreen': banner + b's' * 64,
                  'LaunchMe': payloads['LaunchMe'], 'signatures': b''}
        self.image.write_bytes(bytes(90 * R.ISO_BLOCK))
        offsets = {'Disc label': 0, 'rom_tags': 2048, R.BOOT_MEMBER: 4096,
                   'BannerScreen': 10240, 'LaunchMe': 165888, 'signatures': 167936}
        rows = []
        with self.image.open('r+b') as stream:
            for index, (name, data) in enumerate(packed.items()):
                stream.seek(offsets[name])
                stream.write(data)
                rows.append(self.row(name, len(data), offsets[name], 172032 + 72 * index,
                                     '-rf' if name == 'Disc label' else '-r-',
                                     '*lbl' if name == 'Disc label' else ''))
        rows.extend((self.row('System', 2048, 169984, 172464, 'drf', '*dir'),
                     self.row('System/Kernel', 2048, 167936, 172536, 'drf', '*dir')))
        return expected, self.listing(*rows), offsets

    def test_all_members_and_only_precise_signer_slots_are_accepted(self):
        expected, listing, offsets = self.make_image()
        members, extents, tags, metadata = R.verify_image_members(
            self.image, self.stage, listing, expected)
        self.assertEqual(set(members), set(expected))
        self.assertEqual(members['LaunchMe'], expected['LaunchMe'])
        self.assertNotEqual(members[R.BOOT_MEMBER], expected[R.BOOT_MEMBER])
        self.assertEqual(tags[0]['revision'], 5)
        self.assertEqual(set(metadata), R.IMAGE_METADATA)

    def test_corrupt_member_boot_payload_or_banner_is_rejected(self):
        for name in ('LaunchMe', R.BOOT_MEMBER, 'BannerScreen'):
            expected, listing, offsets = self.make_image()
            with self.image.open('r+b') as stream:
                stream.seek(offsets[name] + 8)
                value = stream.read(1)
                stream.seek(offsets[name] + 8)
                stream.write(bytes((value[0] ^ 1,)))
            with self.subTest(name=name), self.assertRaisesRegex(RuntimeError, 'changed'):
                R.verify_image_members(self.image, self.stage, listing, expected)

    def test_missing_added_and_out_of_bounds_packed_members_are_rejected(self):
        expected, listing, offsets = self.make_image()
        missing = '\n'.join(line for line in listing.splitlines() if not line.endswith(' LaunchMe')) + '\n'
        added = listing + self.row('arbitrary', 1, 178176, 172608) + '\n'
        outside = listing.replace(f'{offsets["LaunchMe"]:#010x} LaunchMe', '0xffffff00 LaunchMe')
        for corrupt in (missing, added, outside):
            with self.subTest(listing=corrupt), self.assertRaises((RuntimeError, ValueError)):
                R.verify_image_members(self.image, self.stage, corrupt, expected)


class RuntimeCoherenceTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)

    def test_historical_tbk2_codec_checks_original_pixels_ids_and_offsets(self):
        from jz_palette import encode_indexed_bank, encode_indexed_member
        source = bytes((1, 32, 127, 255))
        expected = {7: (4, 1, source, 127, False)}
        bank = encode_indexed_bank({7: encode_indexed_member(source, 4, 1, 127)})
        A.validate_indexed(bank, b'TBK2', expected)
        with self.assertRaisesRegex(ValueError, 'PTB1 header'):
            A.validate_terrain(bank)
        corruptions = [b'TBK1' + bank[4:], bank[:-1], bank + b'\0\0\0\0']
        offset = bytearray(bank)
        struct.pack_into('>I', offset, 8 + 7 * 8, len(bank) + 4)
        corruptions.append(bytes(offset))
        for corrupted in corruptions:
            with self.subTest(corrupted=corrupted[:8]), self.assertRaises((ValueError, struct.error, IndexError)):
                A.validate_indexed(corrupted, b'TBK2', expected)
        changed = encode_indexed_bank({7: encode_indexed_member(bytes((2, 32, 127, 255)), 4, 1, 127)})
        with self.assertRaisesRegex(ValueError, 'original'):
            A.validate_indexed(changed, b'TBK2', expected)
        with self.assertRaisesRegex(ValueError, 'missing'):
            A.validate_indexed(encode_indexed_bank({}), b'TBK2', expected)

    @staticmethod
    def terrain_fixture():
        """Hand-written wire, independent of the PTB1 producer."""
        owners = [0xffff] * 256
        owners[0], owners[2], owners[4], owners[7], owners[8], owners[239] = (
            0, 1, 2, 2, 0xfffe, 1)
        header = bytes.fromhex('50544231 0100 0002 0003 00000210 0000')
        opaque = bytes(1024) + b'\x44\x44\x11\x11' * 256
        mixed = bytes.fromhex('f020f000 a000b000 0001000e') + bytes(1012)
        coverage = b'\x8b\x01' + bytes(126)
        bank = header + struct.pack('>256H', *owners) + opaque + mixed + coverage
        expected = [None] * 240
        expected[0] = bytes(1024)
        expected[2] = expected[239] = b'\x41' * 1024
        expected[4] = expected[7] = bytes([0, 32, 127, 255, 127, 127, 127, 171, 30]) + b'\x7f' * 1015
        expected[8] = b'\x7f' * 1024
        return bank, expected

    def test_paired_terrain_rejects_invalid_extents_owners_and_dictionary(self):
        bank, expected = self.terrain_fixture()
        A.validate_terrain(bank, expected)

        def replace(offset, values):
            values = bytes.fromhex(values)
            return bank[:offset] + values + bank[offset + len(values):]

        corruptions = (
            ('truncated header', bank[:527], 'truncated'),
            ('old magic', replace(0, '54424b32'), 'header identity'),
            ('inverted counts', replace(6, '0004'), 'counts'),
            ('nonzero reserved word', replace(14, '0001'), 'reserved padding'),
            ('misaligned data offset', replace(10, '00000214'), 'offset'),
            ('wrong slot count', replace(4, '00ff'), 'header'),
            ('truncated mixed mask', bank[:-1], 'extent'),
            ('trailing zero padding', bank + bytes(16), 'extent'),
            ('owner outside dictionary', replace(16 + 2, 'fffd'), 'outside dictionary'),
            ('reserved alias', replace(16 + 2 * 240, '0000'), 'reserved slots'),
            ('reserved all-key slot', replace(16 + 2 * 255, 'fffe'), 'reserved slots'),
            ('unreferenced entry', replace(16 + 2 * 4, '0000 ffff ffff 0000'), 'unreferenced'),
            ('duplicate entry', bank[:1552] + bytes(1024) + bank[2576:], 'unique and ordered'),
            ('out-of-order entries', bank[:528] + bank[1552:2576] + bank[528:1552] + bank[2576:],
             'unique and ordered'),
        )
        for description, changed, message in corruptions:
            with self.subTest(description=description), self.assertRaisesRegex(ValueError, message):
                A.validate_terrain(changed)

    def test_paired_terrain_rejects_key_lane_and_original_meaning_changes(self):
        bank, expected = self.terrain_fixture()
        A.validate_terrain(bank, expected)

        def replace(offset, values):
            return bank[:offset] + values + bank[offset + len(values):]

        mixed = 2576
        for changed, message in (
            (replace(mixed, bytes(1152)), 'both covered and keyed'),
            (replace(mixed, bytes(1024) + b'\xff' * 128), 'both covered and keyed'),
            (replace(mixed, bytes.fromhex('f027f00f')), 'covered index 127'),
            (replace(mixed, bytes.fromhex('f020f100')), 'nonzero padding'),
            (replace(528, bytes.fromhex('0007000f')), 'covered index 127'),
        ):
            with self.subTest(message=message), self.assertRaisesRegex(ValueError, message):
                A.validate_terrain(changed)

        cases = (
            ('changed covered source index', replace(mixed, bytes.fromhex('f030f000')), 'differs from original'),
            ('covered zero becomes keyed', replace(mixed + 1024, b'\x8a'), 'differs from original'),
            ('alias points to another valid entry', replace(16 + 2 * 7, b'\x00\x00'), 'differs from original'),
            ('all-key becomes absent', replace(16 + 2 * 8, b'\xff\xff'), 'missing'),
            ('absent becomes all-key', replace(16 + 2, b'\xff\xfe'), 'unexpected'),
        )
        for description, changed, message in cases:
            with self.subTest(description=description):
                A.validate_terrain(changed)
                with self.assertRaisesRegex(ValueError, message):
                    A.validate_terrain(changed, expected)

    def test_real_manifest_dictionary_hashes_and_required_orphan_owner(self):
        music = self.root / 'MUS'
        music.mkdir()
        payload = music / 'BOSS.MUS'
        payload.write_bytes(b'current orphan dependency')
        manifest = self.root / 'manifest.json'
        manifest.write_text(json.dumps({'MUS/BOSS.MUS': {'required': True, **A.identity(payload)}}))
        A.validate_manifest(self.root, 'manifest.json')
        payload.write_bytes(b'tampered orphan dependency')
        with self.assertRaisesRegex(ValueError, 'manifest'):
            A.validate_manifest(self.root, 'manifest.json')
        payload.unlink()
        with self.assertRaisesRegex(ValueError, 'BOSS.MUS'):
            A.validate_manifest(self.root, 'manifest.json')

    def test_known_retired_companions_fail_without_deleting_user_files(self):
        for name in ('mc001.cel', 'tiles000.bin.nib', 'events000/sprites.bin.pal',
                     'controls-overlay.cel', 'Bonus/BONUSY/tiles.bin'):
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b'reviewed old payload')
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, 'retired'):
                A.reject_retired(self.root)
            self.assertEqual(path.read_bytes(), b'reviewed old payload')
            path.unlink()
        (self.root / 'user-notes.txt').write_text('preserved')
        A.reject_retired(self.root)

    def test_palette_old_version_and_same_extent_payload_tampering_fail(self):
        from jz_palette import encode_rgb6_palette
        current = encode_rgb6_palette([(0, 0, 0)] * 256, [(0, 0, 0)] * 512)
        target = self.root / 'tiles000.bin.pal'
        target.write_bytes(current)
        A.exact(self.root, target.name, current)
        for payload in (b'PAL3' + current[4:], current[:-1] + b'\1'):
            target.write_bytes(payload)
            with self.assertRaisesRegex(ValueError, 'current original'):
                A.exact(self.root, target.name, current)

    def test_admission_rejects_stale_stage_before_original_asset_decoding(self):
        stage = self.root / 'stage'
        (stage / 'Jazz').mkdir(parents=True)
        retired = stage / 'Jazz/mc001.cel'
        retired.write_bytes(b'reviewed obsolete generated member')
        with self.assertRaisesRegex(ValueError, 'retired'):
            A.validate_assets(R.ROOT, stage, self.root / 'private')
        self.assertEqual(retired.read_bytes(), b'reviewed obsolete generated member')

    def catalog(self):
        import jz_convert
        (self.root / 'tools').mkdir()
        shutil.copyfile(Path(jz_convert.__file__), self.root / 'tools/jz_convert.py')
        converter = A.private_producer(self.root, self.root / 'private', 'jz_convert')
        levels = []
        worlds = [world for _, world, _ in converter.EPISODES]
        for index in range(79):
            levels.append(dict(index=index, src='LEVEL3.020' if index == 78 else 'LEVEL0.%03d' % index,
                               jlv='level%04d.jlv' % index, tiles='tiles000.bin', scene='',
                               music='Jazz/MUS/BOSS.MUS', end_scene='', event_anims='Jazz/events/level%04d.bin' % index,
                               sprite_dir='Jazz/events000', sprite_present=bytes(32), absent_sprites=[],
                               next_index=-1, secret_index=-1, level=0,
                               world=worlds[index] if index < 10 else 100 + index,
                               lv=SimpleNamespace(next_level=99, next_world=99)))
        with contextlib.redirect_stdout(io.StringIO()):
            converter.write_level_manifest(levels, converter.episode_starts(levels))
            converter.write_leveltable(levels, converter.episode_starts(levels))
        stage = self.root / 'stage'
        stage.mkdir()
        (stage / 'levels.json').write_bytes((Path(converter.OUT) / 'levels.json').read_bytes())
        (self.root / 'src').mkdir()
        for name in ('levels_gen.h', 'levels_meta_gen.h'):
            shutil.copyfile(Path(converter.SRC_DIR) / name, self.root / 'src' / name)
        return converter, levels, stage

    def test_all79_catalog_header_and_orphan_metadata_are_bound(self):
        converter, levels, stage = self.catalog()
        A.validate_catalog(stage, self.root, converter, levels)
        for name in ('levels_gen.h', 'levels_meta_gen.h'):
            with self.subTest(name=name):
                header = self.root / 'src' / name
                original = header.read_bytes()
                header.write_bytes(original + b'\n')
                with self.assertRaisesRegex(ValueError, name):
                    A.validate_catalog(stage, self.root, converter, levels)
                header.write_bytes(original)
        doc = json.loads((stage / 'levels.json').read_text())
        doc['levels'][-1]['music'] = 'Jazz/MUS/LEV0.MUS'
        (stage / 'levels.json').write_text(json.dumps(doc))
        with self.assertRaisesRegex(ValueError, 'metadata'):
            A.validate_catalog(stage, self.root, converter, levels)


class RuntimeMusicAdmissionTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        sources = self.root / 'orig/Jazz'
        sources.mkdir(parents=True)
        tools = self.root / 'tools'
        tools.mkdir()
        shutil.copyfile(Path(M.__file__), tools / 'musenc.py')
        (tools / 'psm2wav').write_bytes(b'pinned test renderer')
        self.stage = self.root / 'takeme'
        music = self.stage / 'Jazz/MUS'
        music.mkdir(parents=True)
        self.tracks = ('ONE', 'TWO')
        pcm = struct.pack('>128h', *([1000, -1000] * 64))
        for track in self.tracks:
            (sources / (track + '.PSM')).write_bytes(('source:' + track).encode())
            M.encode_pcm_be(pcm, music / (track + '.MUS'))
        self.manifest = music / 'manifest.json'
        self.records = {track: self.record(track) for track in self.tracks}
        self.write_manifest(self.records)

    def record(self, track):
        source = A.identity(self.root / 'orig/Jazz' / (track + '.PSM'))
        producer = A.identity(self.root / 'tools/psm2wav')
        converter = A.identity(self.root / 'tools/musenc.py')
        target = self.stage / 'Jazz/MUS' / (track + '.MUS')
        actual = A.identity(target)
        _, _, pcm_bytes = M.read_mus_header(target)
        return {
            'source_file_bytes': source['bytes'], 'source_sha256': source['sha256'],
            'renderer': M.RENDERER, 'renderer_revision': M.RENDER_REVISION,
            'renderer_format_flags': M.RENDER_FORMAT_FLAGS,
            'channels': M.CHANNELS, 'rate_hz': M.RATE_HZ,
            'producer_file_bytes': producer['bytes'], 'producer_sha256': producer['sha256'],
            'converter_file_bytes': converter['bytes'], 'converter_sha256': converter['sha256'],
            'canonical_pcm_bytes': pcm_bytes,
            'container': M.CONTAINER,
            'mus_payload_bytes': M.mus_payload_bytes(pcm_bytes),
            'mus_file_bytes': actual['bytes'], 'mus_sha256': actual['sha256'],
        }

    def write_manifest(self, records):
        self.manifest.write_text(json.dumps(records, sort_keys=True, indent=2) + '\n')

    def validate(self):
        return A.validate_music_assets(self.root, self.stage, self.root / 'private')

    def test_complete_exact_music_cohort_is_admitted_with_manifest_as_required_member(self):
        self.assertEqual(self.validate(), {'Jazz/MUS/ONE.MUS', 'Jazz/MUS/TWO.MUS'})

    def test_stale_validly_framed_mus_is_rejected_by_exact_identity(self):
        changed = struct.pack('>128h', *([1001, -1001] * 64))
        M.encode_pcm_be(changed, self.stage / 'Jazz/MUS/ONE.MUS')
        self.assertEqual(M.read_mus_header(self.stage / 'Jazz/MUS/ONE.MUS')[2], 256)
        with self.assertRaisesRegex(ValueError, 'exact staged MUS identity'):
            self.validate()

    def test_missing_extra_entries_missing_manifest_and_changed_source_are_rejected(self):
        valid = self.manifest.read_bytes()
        self.manifest.unlink()
        with self.assertRaisesRegex(ValueError, 'manifest.json'):
            self.validate()
        self.manifest.write_bytes(valid)
        missing = dict(self.records)
        missing.pop('TWO')
        self.write_manifest(missing)
        with self.assertRaisesRegex(ValueError, 'cohort mismatch'):
            self.validate()
        extra = dict(self.records)
        extra['EXTRA'] = dict(self.records['ONE'])
        self.write_manifest(extra)
        with self.assertRaisesRegex(ValueError, 'cohort mismatch'):
            self.validate()
        self.write_manifest(self.records)
        source = self.root / 'orig/Jazz/ONE.PSM'
        original = source.read_bytes()
        source.write_bytes(original + b'changed')
        with self.assertRaisesRegex(ValueError, 'source_sha256|source_file_bytes'):
            self.validate()

    def test_renderer_configuration_and_current_producer_identity_are_enforced(self):
        fields = (
            ('renderer_revision', 'obsolete-revision'),
            ('renderer', 'libxmp-other'),
            ('renderer_format_flags', 1),
            ('channels', 1),
            ('rate_hz', 22050),
            ('producer_sha256', '0' * 64),
            ('converter_sha256', '0' * 64),
        )
        for field, value in fields:
            with self.subTest(field=field):
                changed = {track: dict(record) for track, record in self.records.items()}
                changed['ONE'][field] = value
                self.write_manifest(changed)
                with self.assertRaisesRegex(ValueError, field):
                    self.validate()


class NormalBuildReceiptTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        for directory in ('src', 'tools', 'build', 'takeme', 'sdk/include', 'sdk/lib'):
            (self.root / directory).mkdir(parents=True)
        for name in ('Makefile', 'tools/release.py', 'tools/runtime_assets.py', 'src/game.h',
                     'src/main.c', 'sdk/include/kernel.h', 'sdk/lib/runtime.lib', 'compiler'):
            (self.root / name).write_bytes(name.encode())
        self.cwd = contextlib.chdir(self.root)
        self.cwd.__enter__()
        self.addCleanup(self.cwd.__exit__, None, None, None)
        patch = mock.patch.object(A.shutil, 'which', return_value=str(self.root / 'compiler'))
        patch.start()
        self.addCleanup(patch.stop)

    def build(self):
        A.object_begin(self.root, 'build/main.c.o', 'src/main.c',
                       ['armcc', '-O2', '-DNDEBUG=1', '-c', 'src/main.c', '-o', 'build/main.c.o'],
                       self.root / 'sdk')
        Path('build/main.c.o').write_bytes(b'actual object fixture')
        A.object_finish('build/main.c.o')
        A.link_begin(self.root, 'takeme/LaunchMe',
                     ['armlink', '-o', 'takeme/LaunchMe', 'sdk/lib/runtime.lib', 'build/main.c.o'],
                     ['modbin', '--stack=8192', 'takeme/LaunchMe', 'takeme/LaunchMe'])
        Path('takeme/LaunchMe').write_bytes(b'actual postmodbin fixture')
        A.link_finish(self.root, 'takeme/LaunchMe')
        A.validate_launchme(self.root, self.root / 'takeme')

    def test_current_normal_receipt_rejects_changed_inputs_objects_tools_and_executable(self):
        self.build()
        for name in ('src/main.c', 'src/game.h', 'sdk/include/kernel.h', 'sdk/lib/runtime.lib',
                     'Makefile', 'compiler', 'build/main.c.o', 'takeme/LaunchMe'):
            path = Path(name)
            original = path.read_bytes()
            path.write_bytes(original + b' changed')
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, 'Runtime cohort'):
                A.validate_launchme(self.root, self.root / 'takeme')
            path.write_bytes(original)

    def test_midcompile_change_and_failed_recompile_cannot_keep_old_receipt(self):
        self.build()
        A.object_begin(self.root, 'build/main.c.o', 'src/main.c',
                       ['armcc', '-O2', '-DNDEBUG=1', '-c', 'src/main.c', '-o', 'build/main.c.o'],
                       self.root / 'sdk')
        self.assertFalse(Path('build/main.c.o.receipt.json').exists())
        Path('src/game.h').write_bytes(b'changed during compilation')
        with self.assertRaisesRegex(ValueError, 'compiled input'):
            A.object_finish('build/main.c.o')
        self.assertFalse(Path('build/main.c.o.receipt.json').exists())

    def test_custom_make_link_is_bound_but_cannot_pass_shipping_normal_census(self):
        Path('src/player.c').write_bytes(b'player implementation included by private main TU')
        A.object_begin(self.root, 'build/main.c.o', 'src/main.c',
                       ['armcc', '-O2', '-DNDEBUG=1', '-DTARGET_SMOKE=1',
                        '-c', 'src/main.c', '-o', 'build/main.c.o'], self.root / 'sdk')
        Path('build/main.c.o').write_bytes(b'actual private combined TU object fixture')
        A.object_finish('build/main.c.o')
        link = ['armlink', '-o', 'takeme/LaunchMe', 'sdk/lib/runtime.lib', 'build/main.c.o']
        modbin = ['modbin', '--stack=8192', 'takeme/LaunchMe', 'takeme/LaunchMe']
        A.link_begin(self.root, 'takeme/LaunchMe', link, modbin)
        Path('takeme/LaunchMe').write_bytes(b'actual private postmodbin fixture')
        A.link_finish(self.root, 'takeme/LaunchMe')
        actual = json.loads(Path('build/LaunchMe.build.json').read_text())
        self.assertEqual(set(actual['objects']), {'build/main.c.o'})
        self.assertEqual(actual['executable'], A.identity('takeme/LaunchMe'))
        with self.assertRaisesRegex(ValueError, 'normal flat source census'):
            A.validate_launchme(self.root, self.root / 'takeme')
        with self.assertRaisesRegex(ValueError, 'duplicate'):
            A.link_begin(self.root, 'takeme/LaunchMe', link + ['build/main.c.o'], modbin)

    def test_full_source_census_with_diagnostic_defines_cannot_ship(self):
        A.object_begin(self.root, 'build/main.c.o', 'src/main.c',
                       ['armcc', '-O2', '-DNDEBUG=1', '-DTARGET_SMOKE=1',
                        '-c', 'src/main.c', '-o', 'build/main.c.o'], self.root / 'sdk')
        Path('build/main.c.o').write_bytes(b'actual diagnostic object fixture')
        A.object_finish('build/main.c.o')
        A.link_begin(self.root, 'takeme/LaunchMe',
                     ['armlink', '-o', 'takeme/LaunchMe', 'sdk/lib/runtime.lib', 'build/main.c.o'],
                     ['modbin', '--stack=8192', 'takeme/LaunchMe', 'takeme/LaunchMe'])
        Path('takeme/LaunchMe').write_bytes(b'actual diagnostic postmodbin fixture')
        A.link_finish(self.root, 'takeme/LaunchMe')
        with self.assertRaisesRegex(ValueError, 'normal release compilation'):
            A.validate_launchme(self.root, self.root / 'takeme')

    def test_uncompiled_new_translation_unit_rejects_old_link(self):
        self.build()
        Path('src/new.c').write_bytes(b'new translation unit')
        with self.assertRaisesRegex(ValueError, 'census'):
            A.validate_launchme(self.root, self.root / 'takeme')


if __name__ == '__main__':
    unittest.main()
