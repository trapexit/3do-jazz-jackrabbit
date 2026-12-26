"""Compare the native winter branches to instructions from the hash-bound DOS NE.

Unicorn runs just the unmodified particle procedures with real near/far returns,
RNG, original sine data, DS variables and separate VGA/backing segment storage.
The host advances the independently specified alternating plasma word publisher.
"""
import ctypes as C
import hashlib
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

try:
    import unicorn as U
    from unicorn import x86_const as X
except ImportError:
    U = None

ROOT = Path(__file__).resolve().parents[2]
B, W, I = C.c_ubyte, C.c_ushort, C.c_uint
SIZE = 64000
CLS = 16000


class Flake(C.Structure):
    _fields_ = [('phase', W), ('x', B), ('y', B), ('saved', B)]


class Snow(C.Structure):
    _fields_ = [('front', C.POINTER(B)), ('pixels', C.POINTER(W)), ('palette', C.POINTER(W)),
                ('back', B * SIZE), ('hold', B * 4000), ('sine', C.c_byte * 1024),
                ('flakes', Flake * 512), ('rng', I)]


def classes(data):
    return bytes(0 if c < 16 else 2 if c == 239 else 3 if c == 247 else 1 for c in data)


def packed(data):
    return bytes(data[i] << 6 | data[i+1] << 4 | data[i+2] << 2 | data[i+3]
                 for i in range(0, len(data), 4))


def original_segments():
    b = (ROOT / 'orig/Jazz/FILE0001.EXE').read_bytes()
    if hashlib.sha256(b).hexdigest() != '928d2623282f7ddecb61946600dcdcc9e128beecb734233e8d38940992298078':
        raise ValueError('unbound NE')
    ne = struct.unpack_from('<I', b, 60)[0]
    tab = ne + struct.unpack_from('<H', b, ne + 34)[0]
    shift = struct.unpack_from('<H', b, ne + 50)[0]
    segments = {}
    for n in (2, 6, 10, 11):
        start, size = struct.unpack_from('<HH', b, tab + (n-1)*8)
        start <<= shift
        code = bytearray(b[start:start+size]); reloc = start + size
        for j in range(struct.unpack_from('<H', b, reloc)[0]):
            typ, flags, at, toseg, offset = struct.unpack_from('<BBHHH', b, reloc+2+8*j)
            if flags == 0 and typ == 3 and toseg in (2, 6, 10, 11):
                while at != 0xffff:
                    link = struct.unpack_from('<H', code, at)[0]
                    struct.pack_into('<HH', code, at, offset, toseg * 0x1000)
                    at = link
        segments[n] = bytes(code)
    return segments


class Original:
    def __init__(self, segments, base, seed):
        self.cpu = U.Uc(U.UC_ARCH_X86, U.UC_MODE_16)
        self.cpu.mem_map(0, 0x100000)
        for n, b in segments.items():
            self.cpu.mem_write(n << 16, b)
        self.cpu.reg_write(X.UC_X86_REG_CS, 0x2000)
        self.cpu.reg_write(X.UC_X86_REG_DS, 0xb000)
        self.cpu.reg_write(X.UC_X86_REG_SS, 0x3000)
        self.cpu.mem_write(0xb1642, struct.pack('<I', seed))
        self.cpu.mem_write(0xb164a, struct.pack('<H', 0x4000))
        self.cpu.mem_write(0xb5ad6, struct.pack('<HHH', 0x5000, 0x7000, 0x8000))
        self.cpu.mem_write(0xb1d64, b'\x01')
        self.cpu.mem_write(0xbe668, b'\x01')
        for n in (4,5,7,8): self.cpu.mem_write(n << 16, base)

    def call(self, offset):
        self.cpu.reg_write(X.UC_X86_REG_SP, 0xfffc)
        self.cpu.mem_write(0x3fffc, b'\xfe\xff')
        self.cpu.emu_start(0x20000 + offset, 0x2fffe, count=1000000)
        if self.cpu.reg_read(X.UC_X86_REG_IP) != 0xfffe:
            raise AssertionError('original procedure did not reach return')


class SnowTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        lib = Path(cls.tmp.name) / 'snow.so'
        subprocess.run(['cc', '-std=c89', '-pedantic-errors', '-O2', '-Wall', '-Wextra',
                        '-Werror', '-shared', '-fPIC', ROOT/'src/menu_snow.c', '-o', lib], check=True)
        cls.lib = C.CDLL(str(lib))
        cls.segments = original_segments()

    def test_collision_decode_rejects_inexact_rows_and_extents(self):
        dest = (B * CLS)(); payload = bytes((255, 85))*125
        frame = struct.pack('>3I', 1, 12, 12+len(payload)) + payload
        self.assertEqual(self.lib.menu_snow_decode(dest, frame, len(frame), 1, 0), 1)
        self.assertEqual(bytes(dest), bytes([85])*CLS)
        for broken in (frame[:-1], frame+b'x', frame[:4]+struct.pack('>I', 11)+frame[8:],
                       frame[:-2] + bytes((126, 85))):
            self.assertFalse(self.lib.menu_snow_decode(dest, broken, len(broken), 1, 0))

    @unittest.skipUnless(U, 'optional Unicorn original-x86 differential')
    def test_original_board_rng_and_all_512_particles(self):
        seed = 0x4c729cab
        raw = bytearray(SIZE)
        for y in range(200):
            for x in range(0,320,2):
                # Slopes, constrictions, full page edges, genuine 239/247 art.
                pair = (13*x + 7*y) & 255
                if (28 < y < 43 and 70 < x < 238) or (y > 135 + abs(160-x)//6):
                    raw[320*y+x:320*y+x+2] = bytes((239 if pair < 5 else 247 if pair < 20 else 199, 143))
                else:
                    raw[320*y+x:320*y+x+2] = bytes([pair & 15])*2
        ref = Original(self.segments, bytes(raw), seed)
        state = Snow(); front = (B * SIZE)(); pixels = (W * SIZE)()
        palette = (W * 256)(*((v * 97) & 32767 for v in range(256)))
        state.front, state.pixels, state.palette = front, pixels, palette
        sine = (C.c_short * 1024)(*struct.unpack_from('<1024h', self.segments[11], 0xaf0))
        self.lib.menu_snow_init(C.byref(state), sine, I(seed))
        self.lib.menu_snow_picture(C.byref(state), bytes(raw), None)
        self.lib.menu_snow_reset(C.byref(state))
        ref.call(0x0040)
        # Both pre-copy snow calls use the cleared active VGA while plasma
        # publishes into a different segment. Copy art without resetting flakes.
        for _ in range(2):
            if _ == 0:
                ref.cpu.mem_write(0x40000, bytes(SIZE))
                C.memset(front, 0, SIZE)
            ref.call(0x022e)
            self.lib.menu_snow_step(C.byref(state), None, 0)
        ref.cpu.mem_write(0x40000, bytes(raw))
        ref.cpu.mem_write(0x50000, bytes(raw))
        self.lib.menu_snow_picture(C.byref(state), bytes(raw), None)
        for tick in range(72):
            parity = tick & 1
            board = bytearray(ref.cpu.mem_read(0x40000, SIZE))
            back = ref.cpu.mem_read(0x50000, SIZE)
            for y in range(parity, 200, 2):
                for k in range(y*320, (y+1)*320, 2):
                    if (back[k] | back[k+1] << 8) <= 0x0f0f:
                        board[k] = board[k+1] = (tick+k//2) & 15
            ref.cpu.mem_write(0x40000, bytes(board))
            ref.call(0x022e)
            sample = bytes((tick+i)&15 for i in range(SIZE//2))
            self.lib.menu_snow_step(C.byref(state), sample, parity)
            expected = bytes(ref.cpu.mem_read(0x40000, SIZE))
            self.assertEqual(bytes(front), expected, f'VGA tick {tick}')
            self.assertEqual(bytes(state.back), bytes(ref.cpu.mem_read(0x50000, SIZE)))
            self.assertEqual(bytes(pixels), bytes((W*SIZE)(*(palette[v] for v in expected))))
            self.assertEqual(state.rng, struct.unpack('<I', ref.cpu.mem_read(0xb1642, 4))[0])
            self.assertEqual(bytes(f.x for f in state.flakes), bytes(ref.cpu.mem_read(0xb1de8, 512)))
            self.assertEqual(bytes(f.y for f in state.flakes), bytes(ref.cpu.mem_read(0xb1fe8, 512)))
            self.assertEqual(tuple(f.phase for f in state.flakes), struct.unpack('<512H', ref.cpu.mem_read(0xb21e8, 1024)))
            self.assertEqual(bytes(f.saved for f in state.flakes), bytes(ref.cpu.mem_read(0xb25e8, 512)))
