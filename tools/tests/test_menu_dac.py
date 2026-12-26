"""Retail DOS VGA retrace writes, reversible CEL tags and original panel rasters."""
import ctypes as C
from datetime import date
from hashlib import sha256
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools'))
import jz_menus as M


def projected(raw, factor):
    rgb = [v * factor >> 9 for v in raw]
    return [(r << 10) | (g << 5) | b for r, g, b in zip(rgb[0::3], rgb[1::3], rgb[2::3])]


def projected_payload(payload, height, palette):
    """Keep packet controls, skips, EOL and padding byte-identical."""
    rgb = bytearray(payload)
    row = 0
    for _ in range(height):
        end = row + (int.from_bytes(payload[row:row+2], 'big') + 2) * 4
        pos = row + 2
        while pos < end and (kind := payload[pos] >> 6):
            words = (payload[pos] & 63) + 1 if kind == 1 else int(kind == 3)
            pos += 1
            for _ in range(words):
                rgb[pos:pos+2] = palette[payload[pos+1]].to_bytes(2, 'big')
                pos += 2
        row = end
    return bytes(rgb)



class MenuDacTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        root = ROOT / 'tmp'
        root.mkdir(exist_ok=True)
        scratch = tempfile.TemporaryDirectory(dir=root)
        cls.addClassCleanup(scratch.cleanup)
        p = Path(scratch.name)
        (p / 'types.h').write_text('#include <stdint.h>\ntypedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;\n')
        (p / 'size.c').write_text(
            '#include "menu_dac.h"\nunsigned state_bytes(void) { return sizeof(MenuDac); }\n'
            'void visibility(MenuDac *dac, unsigned i, int show) { dac->cels[i].visible = show; }\n')
        lib = p / 'menu.so'
        subprocess.run(['cc','-std=c89','-pedantic-errors','-Wall','-Wextra','-Werror','-O2','-shared','-fPIC',
                        '-I',str(p),'-I',str(ROOT/'src'),str(ROOT/'src/menu_dac.c'),str(p/'size.c'),'-o',str(lib)],check=True)
        cls.lib = C.CDLL(str(lib))
        ptr, uint = C.c_void_p, C.c_uint32
        cls.lib.MenuDac_init.argtypes = [ptr,ptr,ptr,uint]
        cls.lib.MenuDac_bind.argtypes = [ptr,ptr,uint,uint,C.c_int]
        cls.lib.MenuDac_paint.argtypes = [ptr,ptr,ptr,uint]
        cls.lib.MenuDac_color.argtypes = [ptr,uint]
        cls.lib.MenuDac_color.restype = C.c_uint16
        cls.lib.MenuDac_start.argtypes = cls.lib.MenuDac_update.argtypes = [ptr,uint]
        cls.lib.MenuDac_fade_out.argtypes = [ptr,uint,uint]
        cls.lib.MenuDac_clear_selection.argtypes = cls.lib.MenuDac_full.argtypes = [ptr]
        cls.lib.visibility.argtypes = [ptr,uint,C.c_int]
        cls.lib.visibility.restype = None
        data = (ROOT/'orig/Jazz/MENU.000').read_bytes()
        cls.menus = [M.read_menu(data, d) for d in (date(2026,8,16),date(2026,12,16))]

    def test_all_writes_both_dates_with_rollover_and_skips(self):
        start = 0xfffff000
        for menu in self.menus:
            for name in ('mainmenu', 'difficulty', 'episode'):
                raw = menu[name]
                state = C.create_string_buffer(self.lib.state_bytes())
                cache = C.create_string_buffer(2)
                self.assertTrue(self.lib.MenuDac_init(state,raw,cache,2))
                self.lib.MenuDac_full(state)
                def actual():return [self.lib.MenuDac_color(state,i) for i in range(256)]
                self.assertEqual(actual(), projected(raw,256))
                for n,descending in ((31,False),(15,True),(31,True)):
                    if descending:self.lib.MenuDac_fade_out(state,start,n)
                    else:self.lib.MenuDac_start(state,start)
                    for step in range(n+1):
                        now = start + (step * 14368000 + 1006) // 1007
                        self.assertEqual(self.lib.MenuDac_update(state,now), step < n)
                        factor = (n-step if descending else step) * (256//n)
                        self.assertEqual(actual(), projected(raw,factor))
                self.lib.MenuDac_start(state,start)
                self.assertFalse(self.lib.MenuDac_update(state,start+2_000_000_000))
                self.assertEqual(actual(),projected(raw,248))

    def test_packed_tag_selection_rebind_and_rejection(self):
        # Two rows, odd-address literal words, repeat, skip, early EOL and padding.
        packed = bytes.fromhex('0002 41 0100 01ff 81 c1 0150 00 00000000 0000 40 0121 00 cafe')
        self.assertEqual(len(packed),24)
        raw = self.menus[0]['episode']; state = C.create_string_buffer(self.lib.state_bytes())
        cache = C.create_string_buffer(4); cel = C.create_string_buffer(packed)
        self.assertTrue(self.lib.MenuDac_init(state,raw,cache,4)); self.lib.MenuDac_full(state)
        self.assertTrue(self.lib.MenuDac_bind(state,cel,6,2,0)); self.assertEqual(cel.raw[:24],packed)
        self.assertTrue(self.lib.MenuDac_bind(state,cel,6,2,1)); self.assertEqual(cache.raw,bytes([0,255,80,33]))
        for n in (31,15):
            self.lib.MenuDac_fade_out(state,0,n);self.lib.MenuDac_update(state,150000)
            f=(n-(150000*1007//14368000))*(256//n); c=projected(raw,f);expected=bytearray(packed)
            for offset,index in [(3,0),(5,255),(9,80),(19,33)]:expected[offset:offset+2]=c[index].to_bytes(2,'big')
            self.assertEqual(cel.raw[:24],expected)
        self.lib.MenuDac_clear_selection(state);self.assertEqual(cel.raw[:24],packed)
        self.assertTrue(self.lib.MenuDac_bind(state,cel,6,2,1));self.lib.MenuDac_clear_selection(state)
        cel[3]=2;self.assertFalse(self.lib.MenuDac_bind(state,cel,6,2,0))
        self.assertFalse(self.lib.MenuDac_init(state,bytes([64])+raw[1:],cache,4))
        self.assertTrue(self.lib.MenuDac_init(state,raw,cache,3));cel[3]=1
        self.assertFalse(self.lib.MenuDac_bind(state,cel,6,2,1))

    def test_index_paint_packet_boundaries_and_layer_order(self):
        state = C.create_string_buffer(self.lib.state_bytes())
        cache = C.create_string_buffer(8)
        self.assertTrue(self.lib.MenuDac_init(state,self.menus[1]['episode'],cache,len(cache)))
        # Rightmost six columns of the final two rows. A foreground literal
        # zero is opaque, while skips, short rows and EOL keep earlier layers.
        base = C.create_string_buffer(bytes.fromhex('0000 c5 0107 00 0000 0000 c5 0108 00 0000'))
        fore = C.create_string_buffer(bytes.fromhex('0002 41 0100 01ff 81 c1 0101 00 00000000 0000 40 0121 00 cafe'))
        hidden = C.create_string_buffer(bytes.fromhex('0000 c5 01ef 00 0000'))
        for layer,h,visible in ((base,2,1),(hidden,1,0),(fore,2,1)):
            self.assertTrue(self.lib.MenuDac_bind(state,layer,6,h,visible))
        pos = (C.c_uint16 * 4)(314,198,314,198)
        raster = (C.c_ubyte * 64000)(*([111]*64000))
        pristine = bytes(raster)
        pos[2] += 1
        self.assertFalse(self.lib.MenuDac_paint(state,raster,pos,2))
        pos[2] -= 1
        self.assertFalse(self.lib.MenuDac_paint(state,raster,pos,1))
        self.assertEqual(bytes(raster),pristine)
        self.assertTrue(self.lib.MenuDac_paint(state,raster,pos,2))
        expected = bytearray(pristine)
        expected[-326:-320] = bytes([0,255,7,7,1,1])
        expected[-6:] = bytes([33,8,8,8,8,8])
        self.assertEqual(bytes(raster),expected)

    def component_payloads(self, menu, name, members):
        env = os.environ['PATH']
        if not shutil.which('3it'):
            sdk = Path(os.environ.get('TDO_DEVKIT_PATH') or (ROOT/'.devkit-path').read_text().strip())
            env = str(sdk/'bin/tools/linux') + os.pathsep + env
        key = M.packed_transparent_rgb(M.J.scale_palette(struct.iter_unpack('3B',menu['mainmenu'])) + M.TAG_PALETTE)
        payloads = []
        with tempfile.TemporaryDirectory(dir=ROOT/'tmp') as tmp, patch.object(M,'OUT',tmp), \
                patch.object(M,'WORK',tmp), patch.dict(os.environ,PATH=env):
            (Path(tmp)/'menus').mkdir()
            for member in members:
                cel = M.emit_component(name,member,key)['cel']
                self.assertEqual(cel[80:84],b'PDAT')
                self.assertEqual(int.from_bytes(cel[84:88],'big'),len(cel)-80)
                payloads.append(cel[88:])
        return payloads

    def test_cold_episode_index_paint_all_eleven_selections(self):
        menu = self.menus[1]
        font = M.J.load_font(str(ROOT/'orig/Jazz/FONTMN2.0FN'))
        _,count,members = next(p for p in M.component_indices(menu,font) if p[0]=='episode')
        payloads = [C.create_string_buffer(p) for p in self.component_payloads(menu,'episode',members)]
        state = C.create_string_buffer(self.lib.state_bytes())
        cache = C.create_string_buffer(32768)
        self.assertTrue(self.lib.MenuDac_init(state,menu['episode'],cache,len(cache)))
        for choice,expected in enumerate(M.selection_indices(members,count)):
            with self.subTest(choice=choice):
                coords = []
                for member,cel in zip(members,payloads):
                    visible = M.component_visible(member,choice)
                    self.assertTrue(self.lib.MenuDac_bind(state,cel,*member['image'].size,visible))
                    if visible:coords.extend((member['x'],member['y']))
                raster = C.create_string_buffer(64000)
                positions = (C.c_uint16 * len(coords))(*coords)
                self.assertTrue(self.lib.MenuDac_paint(state,raster,positions,len(coords)//2))
                self.assertEqual(raster.raw,expected.tobytes())
                # Even index 1 beside odd >=16 survives DOS's paired plasma
                # comparator; neither transparency nor palette inversion works.
                if choice==5:self.assertEqual(raster.raw[57*320+264:57*320+266],b'\x01\x19')
                if choice==8:self.assertEqual(raster.raw[95*320+254:95*320+256],b'\x01\xaa')
                self.lib.MenuDac_clear_selection(state)

    def test_retained_navigation_reveals_exact_authored_art(self):
        menu = self.menus[0]
        font = M.J.load_font(str(ROOT/'orig/Jazz/FONTMN2.0FN'))
        start = 0xfffff000
        for name, count, members in M.component_indices(menu, font):
            raw = menu[name]
            main = name == 'mainmenu'
            stable_factor = 256 if main else 248
            pristine = self.component_payloads(menu, name, members)
            payloads = [C.create_string_buffer(p, len(p)) for p in pristine]
            heights = [m['image'].height for m in members]
            stable = [projected_payload(p, h, projected(raw, stable_factor))
                      for p, h in zip(pristine, heights)]
            state = C.create_string_buffer(self.lib.state_bytes())
            cache = C.create_string_buffer(sum(map(len, pristine)) // 2)
            self.assertTrue(self.lib.MenuDac_init(state, raw, cache, len(cache)))
            if main:
                self.lib.MenuDac_full(state)
            for member, payload in zip(members, payloads):
                self.assertTrue(self.lib.MenuDac_bind(state, payload, *member['image'].size, 1))

            def select(choice):
                visible = [M.component_visible(member, choice) for member in members]
                for i, show in enumerate(visible):
                    self.lib.visibility(state, i, show)
                return visible

            def check_fade(visible, steps, descending):
                for step in (0, 1, steps // 2, steps - 1, steps):
                    now = start + (step * 14368000 + 1006) // 1007
                    self.assertEqual(self.lib.MenuDac_update(state, now), step < steps)
                    palette = projected(raw, (steps-step if descending else step) * (256//steps))
                    for i, show in enumerate(visible):
                        expected = projected_payload(pristine[i], heights[i], palette) if show else stable[i]
                        self.assertEqual(payloads[i].raw, expected)

            visible = select(count - 1)
            if not main:
                self.lib.MenuDac_start(state, start)
                check_fade(visible, 31, False)
            pictures = list(M.selection_indices(members, count))
            for choice in (*range(count), *reversed(range(count))):
                with self.subTest(page=name, choice=choice):
                    visible = select(choice)
                    self.assertEqual([p.raw for p in payloads], stable)
                    coords = [v for m, show in zip(members, visible) if show for v in (m['x'], m['y'])]
                    positions = (C.c_uint16 * len(coords))(*coords)
                    raster = C.create_string_buffer(64000)
                    self.assertTrue(self.lib.MenuDac_paint(state, raster, positions, len(coords) // 2))
                    self.assertEqual(raster.raw, pictures[choice].tobytes())

            # A direction and confirm in the same sample can start an exit
            # fade on a newly revealed selection without a steady frame.
            visible = select(count - 1)
            steps = 31 if name == 'episode' else 15
            self.lib.MenuDac_fade_out(state, start, steps)
            check_fade(visible, steps, True)
            self.lib.MenuDac_clear_selection(state)
            self.assertEqual([p.raw for p in payloads], pristine)

    def test_dated_original_standard_panels(self):
        # RGB555 channel bytes of actual 08-16-2026 DOS 320x200: medium f2180,
        # 1 TURTLE TERROR f2380. No plasma, crop fitting, or native baseline.
        menu=self.menus[0];font=M.J.load_font(str(ROOT/'orig/Jazz/FONTMN2.0FN'))
        fixtures={'difficulty':(1,(80,59,244,181),'9b6889946f6892edc682d6df3f817a3f51186822b8dad44e30c25ad0ccc9dc63'),
                  'episode':(0,(8,15,314,197),'a88b0ecc8c154e96a14b3b9d35b9f0308a21d2c6ee2857dda6ae35e6efad4d33')}
        for name,n,layers in M.component_indices(menu,font):
            if name not in fixtures:continue
            index,rect,pin=fixtures[name];picture=list(M.selection_indices(layers,n))[index].crop(rect)
            picture=Image.frombytes('P',picture.size,picture.tobytes());picture.putpalette([c*248>>9 for c in menu[name]])
            self.assertEqual(sha256(picture.convert('RGB').tobytes()).hexdigest(),pin)
