"""Execute both SDK ARMv3 leaves on guarded big-endian memory, not a C model."""
from collections import Counter
import os
from pathlib import Path
import random
import subprocess
import tempfile
import unittest

import unicorn as U
from unicorn import arm_const as R

ROOT = Path(__file__).resolve().parents[2]
CODE, FIELD, DEST, STACK, COPIES = 0x10000, 0x20000, 0x40000, 0x50000, 0x60000
RETURN = CODE + 4092
ROW, EXTENT = 160, 65536


class WinterPlasmaRowTests(unittest.TestCase):
    def test_all_alignments_edges_and_overlapping_windows(self):
        sdk = Path(os.environ.get('TDO_DEVKIT_PATH') or (ROOT / '.devkit-path').read_text().strip())
        tools = sdk / 'bin/compiler/linux'
        scratch = ROOT / 'tmp'
        scratch.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=scratch, prefix='plasma-row-test-') as tmp:
            work = Path(tmp)
            objects = []
            for name in ('menu_plasma_winter', 'menu_plasma_row'):
                obj = work / (name + '.o')
                subprocess.run([tools / 'armasm', '-bigend', '-fpu', 'none', '-arch', '3',
                                '-apcs', '3/32/nofp/swst', ROOT / 'src' / (name + '.s'), '-o', obj],
                               check=True)
                objects.append(obj)
            subprocess.run([tools / 'armlink', '-bin', '-ro-base', hex(CODE), '-entry', hex(CODE),
                            '-symbols', work / 'symbols', '-o', work / 'code', *objects], check=True)
            symbols = {line.split()[0]: int(line.split()[1], 16)
                       for line in (work / 'symbols').read_text().splitlines() if line.startswith('menu_')}
            code = (work / 'code').read_bytes()
        cpu = U.Uc(U.UC_ARCH_ARM, U.UC_MODE_ARM | U.UC_MODE_BIG_ENDIAN)
        for base in (CODE, DEST, STACK, COPIES):
            cpu.mem_map(base, 4096)
        rng = random.Random(0x60)
        field = bytes(rng.randrange(16) for _ in range(EXTENT))
        cpu.mem_map(FIELD, EXTENT)
        cpu.mem_write(FIELD, field)
        cpu.mem_protect(FIELD, EXTENT, U.UC_PROT_READ)
        cpu.mem_write(CODE, code)
        cpu.mem_protect(CODE, 4096, U.UC_PROT_READ | U.UC_PROT_EXEC)
        canary = bytes([0xa5]) * 4096
        cpu.mem_write(DEST, canary)
        preserved = tuple(getattr(R, 'UC_ARM_REG_R%d' % i) for i in range(4, 12))
        reads = Counter()

        def source_read(cpu, access, address, size, value, user):
            reads[(address - FIELD, size)] += 1
        cpu.hook_add(U.UC_HOOK_MEM_READ, source_read, begin=FIELD, end=FIELD + EXTENT - 1)

        def execute(symbol, a, b, dest):
            cpu.reg_write(R.UC_ARM_REG_SP, STACK + 4096)
            cpu.reg_write(R.UC_ARM_REG_LR, RETURN)
            cpu.reg_write(R.UC_ARM_REG_R0, dest)
            cpu.reg_write(R.UC_ARM_REG_R1, a)
            cpu.reg_write(R.UC_ARM_REG_R2, b)
            for i, reg in enumerate(preserved):
                cpu.reg_write(reg, 0xcafe0000 + i)
            cpu.emu_start(symbols[symbol], RETURN, count=2000)
            self.assertEqual(cpu.reg_read(R.UC_ARM_REG_PC), RETURN)
            self.assertEqual(cpu.reg_read(R.UC_ARM_REG_SP), STACK + 4096)
            for i, reg in enumerate(preserved):
                self.assertEqual(cpu.reg_read(reg), 0xcafe0000 + i)

        for a in range(4):
            for b in range(4):
                # Both ends are against unmapped guards. Each residue gets its
                # earliest and latest possible window, plus overlapping cases.
                last_a = EXTENT - ROW - ((-a) % 4)
                last_b = EXTENT - ROW - ((-b) % 4)
                for x, y in ((a, last_b), (last_a, b), (last_a, last_b), (a, b),
                             (0x82fc + a, 0x8300 + b)):
                    with self.subTest(x=x, y=y):
                        reads.clear()
                        execute('menu_plasma_winter_row_armv3', FIELD + x, FIELD + y, DEST + 4)
                        expected_reads = Counter((word, 4) for p in (x, y)
                                                 for word in range(p & ~3, p + ROW, 4))
                        self.assertEqual(reads, expected_reads)
                        aa, bb = field[x:x + ROW], field[y:y + ROW]
                        expected = bytes((i + j) & 15 for i, j in zip(aa, bb))
                        cpu.mem_write(COPIES, aa + bb)
                        execute('menu_plasma_row_armv3', COPIES, COPIES + ROW, DEST + 256)
                        image = cpu.mem_read(DEST, 4096)
                        self.assertEqual(image, canary[:4] + expected + canary[4 + ROW:256] +
                                         expected + canary[256 + ROW:])
        self.assertEqual(cpu.mem_read(FIELD, EXTENT), field)


if __name__ == '__main__':
    unittest.main()
