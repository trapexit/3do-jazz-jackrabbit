"""The host must corrupt only the newest banks and detect damage to the spare."""
from pathlib import Path
import struct
import sys
import tempfile
import unittest
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parent))
from storage_journal import ColdStorageJournal


def make_bank(name, generation, payload):
    metadata = b'JJAB\x01\0\0\0' + struct.pack('>II', generation, len(payload))
    crc = struct.pack('>I', zlib.crc32(metadata + payload) ^ 0xffffffff)
    record = metadata + crc + payload
    header = struct.pack('>8I', 0xBE4F32A6, 0, 0, 64 + len(record), 64, len(record),
                         0, 0x20202020)
    return header + name.encode('ascii').ljust(32, b'\0') + record


class ColdStorageJournalTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.output = Path(temp.name)
        self.journal = ColdStorageJournal(self.output / 'work', Path('JazzSmokeStorage.iso'))
        self.nvram = self.journal.nvram
        self.nvram.parent.mkdir(parents=True)
        self.metrics = {'save_dir': str(self.journal.save_dir), 'core_options': [
            {'key': 'opera_nvram_storage', 'value': 'per game'},
            {'key': 'opera_nvram_version', 'value': '0'}]}
        self.settings_a = make_bank('Jazz Jackrabbit SettingsA', 1, b'a' * 160)
        self.settings_b = make_bank('Jazz Jackrabbit SettingsB', 2, b'b' * 160)
        self.campaign_a = make_bank('Jazz Jackrabbit Save 0A', 1, b'c' * 72)
        self.campaign_b = make_bank('Jazz Jackrabbit Save 0B', 2, b'd' * 72)

    def save_image(self, settings_a, settings_b, campaign_a, campaign_b):
        data = b'\x01ZZZZZ\x02'.ljust(152, b'\0') + settings_a + campaign_b + settings_b + campaign_a
        data = data.ljust(32768, b'\0')
        self.nvram.write_bytes(data)
        return data

    def check_boot(self, number, phase):
        self.journal.check_boot(number, f'SMOKE storage phase={phase}\n', self.metrics, self.output)

    def test_changes_only_b_crcs_and_preserves_repaired_banks_on_read_only_boot(self):
        seeded = self.save_image(self.settings_a, self.settings_b, self.campaign_a, self.campaign_b)
        self.check_boot(1, 'seeded')
        damaged = self.nvram.read_bytes()
        campaign_crc = 152 + len(self.settings_a) + 80
        settings_crc = campaign_crc + len(self.campaign_b)
        expected = bytearray(seeded)
        expected[campaign_crc] ^= 1
        expected[settings_crc] ^= 1
        self.assertEqual(damaged, expected)
        repaired = self.save_image(self.settings_a,
                                   make_bank('Jazz Jackrabbit SettingsB', 2, b'e' * 160),
                                   self.campaign_a,
                                   make_bank('Jazz Jackrabbit Save 0B', 2, b'f' * 72))
        self.check_boot(2, 'fallback-replaced')
        self.check_boot(3, 'replacement-retained')
        self.assertEqual(self.nvram.read_bytes(), repaired)

    def test_recovery_cannot_replace_the_valid_spare(self):
        self.save_image(self.settings_a, self.settings_b, self.campaign_a, self.campaign_b)
        self.check_boot(1, 'seeded')
        self.save_image(make_bank('Jazz Jackrabbit SettingsA', 1, b'x' * 160),
                        make_bank('Jazz Jackrabbit SettingsB', 2, b'e' * 160),
                        self.campaign_a,
                        make_bank('Jazz Jackrabbit Save 0B', 2, b'f' * 72))
        with self.assertRaisesRegex(RuntimeError, 'fallback-replaced: Jazz Jackrabbit SettingsA'):
            self.check_boot(2, 'fallback-replaced')

    def test_bad_seed_crc_is_rejected_before_touching_either_bank(self):
        bad_campaign_b = self.campaign_b[:-1] + b'x'
        seeded = self.save_image(self.settings_a, self.settings_b, self.campaign_a, bad_campaign_b)
        with self.assertRaisesRegex(RuntimeError, 'CRC: Jazz Jackrabbit Save 0B'):
            self.check_boot(1, 'seeded')
        self.assertEqual(self.nvram.read_bytes(), seeded)
