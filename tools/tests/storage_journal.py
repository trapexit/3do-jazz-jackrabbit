"""Fault injection and A/B bank evidence for the cold-boot storage fixture."""
import hashlib
import json
import re
import struct
import zlib


STORAGE_PHASES = ('seeded', 'fallback-replaced', 'replacement-retained')
STORAGE_OPTIONS = {'opera_nvram_storage': 'per game', 'opera_nvram_version': '0'}

NVRAM_BYTES = 32 * 1024
NVRAM_LABEL = b'\x01' + b'\x5a' * 5 + b'\x02'
FILE_HEADER_BYTES = 64
FILE_FINGERPRINT = 0xBE4F32A6
FILE_NAME_BYTES = 32
ENVELOPE_HEADER_BYTES = 20
ENVELOPE_CRC_OFFSET = 16
JOURNALS = {'Jazz Jackrabbit Settings': 160, 'Jazz Jackrabbit Save 0': 72}


def _read_banks(image):
    """Locate just the four named fixture files in Opera's raw LinkedMemDisk."""
    if len(image) != NVRAM_BYTES or not image.startswith(NVRAM_LABEL):
        raise RuntimeError('Expected a raw 32 KiB Opera NVRAM image')
    banks = {}
    for base, payload_bytes in JOURNALS.items():
        for tag, generation in (('A', 1), ('B', 2)):
            name = base + tag
            envelope_bytes = ENVELOPE_HEADER_BYTES + payload_bytes
            filename = name.encode('ascii').ljust(FILE_NAME_BYTES, b'\0')
            marker = filename + struct.pack('>4sIII', b'JJAB', 0x01000000,
                                            generation, payload_bytes)
            start = image.find(marker)
            if start < FILE_HEADER_BYTES - FILE_NAME_BYTES or image.find(marker, start + 1) >= 0:
                raise RuntimeError(f'Missing or ambiguous {name} generation {generation}')
            offset = start + FILE_NAME_BYTES
            header = offset - FILE_HEADER_BYTES
            fingerprint, _, _, blocks, header_bytes, eof = struct.unpack_from('>6I', image, header)
            if (fingerprint != FILE_FINGERPRINT or header_bytes != FILE_HEADER_BYTES or
                    eof != envelope_bytes or blocks < header_bytes + eof or
                    header + blocks > len(image)):
                raise RuntimeError(f'Bad NVRAM file extent: {name}')
            record = image[offset:offset + envelope_bytes]
            crc = zlib.crc32(record[:ENVELOPE_CRC_OFFSET])
            crc = zlib.crc32(record[ENVELOPE_HEADER_BYTES:], crc) ^ 0xffffffff
            if crc != struct.unpack_from('>I', record, ENVELOPE_CRC_OFFSET)[0]:
                raise RuntimeError(f'Invalid seed or repaired bank CRC: {name}')
            banks[name] = (offset + ENVELOPE_CRC_OFFSET, record)
    return banks


class ColdStorageJournal:
    def __init__(self, work, image):
        self.save_dir = work / 'save'
        self.nvram = self.save_dir / 'opera/per_game' / (image.stem + '.0.srm')
        self.previous = None

    def check_boot(self, number, log, metrics, directory):
        expected = STORAGE_PHASES[number - 1]
        if re.findall(r'^SMOKE storage phase=([^\n]+)$', log, re.M) != [expected]:
            raise RuntimeError(f'Expected storage phase {expected}; inspect {directory}')
        options = {entry['key']: entry['value'] for entry in metrics['core_options']}
        if (any(options.get(key) != value for key, value in STORAGE_OPTIONS.items()) or
                metrics.get('save_dir') != str(self.save_dir) or
                self.nvram.resolve(strict=True) != self.nvram):
            raise RuntimeError('Refusing to access a save outside this diagnostic work directory')
        image = self.nvram.read_bytes()
        banks = _read_banks(image)
        proof = {'phase': expected, 'nvram_sha256': hashlib.sha256(image).hexdigest(),
                 'bank_sha256': {name: hashlib.sha256(record).hexdigest()
                                 for name, (_, record) in banks.items()}}
        if number == 1:
            damaged = bytearray(image)
            offsets = [offset for name, (offset, _) in banks.items() if name.endswith('B')]
            for offset in offsets:
                damaged[offset] ^= 1
            self.nvram.write_bytes(damaged)
            proof['corrupted_crc_offsets'] = offsets
            proof['corrupted_nvram_sha256'] = hashlib.sha256(damaged).hexdigest()
        else:
            for name, (_, record) in banks.items():
                _, previous = self.previous[name]
                # The recovery write must target only the invalid B bank. The
                # third launch is read-only and must preserve all four banks.
                should_change = number == 2 and name.endswith('B')
                if (record != previous) != should_change:
                    raise RuntimeError(f'Unexpected bank contents after {expected}: {name}')
        self.previous = banks
        (directory / 'storage-journal.json').write_text(json.dumps(proof, indent=2) + '\n')
