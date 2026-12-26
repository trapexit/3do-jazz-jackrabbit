"""Exercise production Main/Hiscore attract flow without source-text assertions."""
import ctypes as C
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import textwrap
import unittest

ROOT = Path(__file__).resolve().parents[2]


class AttractProbe(C.Structure):
    _fields_ = [(name, C.c_uint32) for name in (
        'idle', 'draws', 'state', 'step', 'active', 'bonus_map', 'bonus_slot',
        'level_slot', 'selection', 'score_return')]


class MenuAttractTests(unittest.TestCase):
    GS_MENU = 1
    GS_LEVEL = 4
    GS_HISCORES = 5
    GS_BONUS = 9
    CONTROL_DOWN = 0x10
    @classmethod
    def setUpClass(cls):
        cc = shutil.which('cc') or shutil.which('gcc')
        if cc is None:
            raise unittest.SkipTest('a host C compiler is required')
        scratch_root = ROOT / 'tmp'
        scratch_root.mkdir(exist_ok=True)
        scratch = tempfile.TemporaryDirectory(prefix='menu-attract-', dir=scratch_root)
        cls.addClassCleanup(scratch.cleanup)
        work = Path(scratch.name)
        sdk = Path(os.environ.get('TDO_DEVKIT_PATH') or
                   (ROOT / '.devkit-path').read_text().strip()).resolve()
        headers = work / 'sdk3do'
        shutil.copytree(sdk / 'include/3do', headers)
        # Match target 32-bit long fields to the host fixture ABI only.
        (headers / 'types_ints.h').write_text(
            (headers / 'types_ints.h').read_text()
            .replace('signed long', 'signed int')
            .replace('unsigned long', 'unsigned int'))
        (work / 'fixture.c').write_text(textwrap.dedent(f'''\
            #include "stddef.h"
            #include "stdlib.h"
            #include "string.h"

            #include {json.dumps(str(ROOT / 'src/menu.c'))}

            typedef struct AttractProbe
              {{
                u32 idle;
                u32 draws;
                u32 state;
                u32 step;
                u32 active;
                u32 bonus_map;
                u32 bonus_slot;
                u32 level_slot;
                u32 selection;
                u32 score_return;
              }} AttractProbe;

            Game gGame;
            SaveData gSave;
            static u32 fixture_now;
            static u32 fixture_countdown;
            static u32 fixture_draws;
            static int fixture_bonus_map;
            static int fixture_bonus_slot;
            static int fixture_level_slot;

            u32 GameTimeUsec(void) {{ return fixture_now; }}
            u32 GameNativeCountdown(void) {{ return fixture_countdown; }}
            int GameHasResidentGameplay(void) {{ return 0; }}
            int GameGameplayState(void) {{ return GS_MENU; }}
            void GameSuppressPadUntilRelease(void) {{ }}
            const u16 *LevelNativePaletteGroup(u32 group_) {{ (void)group_; return NULL; }}
            u16 LevelNativePaletteColor(u32 index_) {{ (void)index_; return 0; }}
            u16 BonusNativePaletteColor(u32 index_) {{ (void)index_; return 0; }}

            Err DrawCels(Item bitmap_, CCB *cels_)
            {{
              (void)bitmap_;
              (void)cels_;
              fixture_draws++;
              return 0;
            }}

            void kprintf(const char *format_, ...) {{ (void)format_; }}
            void game_asset_panic(const char *path_, const char *phase_)
            {{
              (void)path_;
              (void)phase_;
              abort();
            }}

            void BonusQueueDemo(int map_, int slot_)
            {{
              fixture_bonus_map = map_;
              fixture_bonus_slot = slot_;
            }}
            void LevelQueueDemo(int slot_) {{ fixture_level_slot = slot_; }}

            int MenuDac_init(MenuDac *dac_, const u8 *rgb6_, u8 *indices_, u32 capacity_)
            {{ (void)dac_; (void)rgb6_; (void)indices_; (void)capacity_; return 0; }}
            int MenuDac_bind(MenuDac *dac_, u8 *pdat_, u32 width_, u32 height_, int visible_)
            {{ (void)dac_; (void)pdat_; (void)width_; (void)height_; (void)visible_;
               return 0; }}
            void MenuDac_clear_selection(MenuDac *dac_) {{ (void)dac_; }}
            int MenuDac_paint(const MenuDac *dac_, u8 *raster_,
                              const MenuDacPosition *positions_, u32 count_)
            {{ (void)dac_; (void)raster_; (void)positions_; (void)count_; return 0; }}
            void MenuDac_full(MenuDac *dac_) {{ (void)dac_; }}
            void MenuDac_start(MenuDac *dac_, u32 usec_) {{ (void)dac_; (void)usec_; }}
            void MenuDac_fade_out(MenuDac *dac_, u32 usec_, u32 duration_)
            {{
              (void)dac_; (void)usec_; (void)duration_;
            }}
            int MenuDac_update(MenuDac *dac_, u32 usec_)
            {{
              (void)dac_; (void)usec_; return 0;
            }}
            u16 MenuDac_color(const MenuDac *dac_, u32 index_)
            {{
              (void)dac_; (void)index_; return 0;
            }}

            int menu_snow_decode(unsigned char *classes_, const unsigned char *bank_,
                                 unsigned int bytes_, unsigned int choices_, unsigned int choice_)
            {{ (void)classes_; (void)bank_; (void)bytes_; (void)choices_; (void)choice_;
               return 0; }}
            void menu_snow_init(MenuSnow *snow_, const short *sine_, unsigned int seed_)
            {{ (void)snow_; (void)sine_; (void)seed_; }}
            void menu_snow_reset(MenuSnow *snow_) {{ (void)snow_; }}
            void menu_snow_picture(MenuSnow *snow_, const unsigned char *art_,
                                   const unsigned char *plasma_)
            {{ (void)snow_; (void)art_; (void)plasma_; }}
            void menu_snow_change(MenuSnow *snow_, unsigned int index_, unsigned char pixel_)
            {{ (void)snow_; (void)index_; (void)pixel_; }}
            void menu_snow_project(MenuSnow *snow_) {{ (void)snow_; }}
            void menu_snow_step(MenuSnow *snow_, const unsigned char *plasma_, unsigned int parity_)
            {{ (void)snow_; (void)plasma_; (void)parity_; }}
            void menu_plasma_row_armv3(u32 *row_, const u32 *left_, const u32 *right_)
            {{ (void)row_; (void)left_; (void)right_; }}
            void menu_plasma_winter_row_armv3(u32 *row_, const u8 *left_, const u8 *right_)
            {{ (void)row_; (void)left_; (void)right_; }}

            IndexedCelStatus indexed_cel_member(const IndexedCelBank *bank_,
                                                IndexedCelMember *member_, u32 index_)
            {{ (void)bank_; (void)member_; (void)index_; return IndexedCelStatus_OK; }}
            IndexedCelStatus indexed_cel_layer(const IndexedCelMember *member_,
                                               IndexedCelLayer *layer_, u32 index_)
            {{ (void)member_; (void)layer_; (void)index_; return IndexedCelStatus_OK; }}
            IndexedCelStatus indexed_cel_clone(CCB *out_, const IndexedCelLayer *layer_,
                                               const u16 *plut_, s32 x_, s32 y_)
            {{ (void)out_; (void)layer_; (void)plut_; (void)x_; (void)y_;
               return IndexedCelStatus_OK; }}

            __attribute__((visibility("default")))
            void fixture_reset(int step_)
            {{
              memset(&gGame, 0, sizeof(gGame));
              memset(&gSave, 0, sizeof(gSave));
              memset(&g_MENU_DAC, 0, sizeof(g_MENU_DAC));
              memset(&g_MENU_OVERLAY, 0, sizeof(g_MENU_OVERLAY));
              g_MENU_SCREEN = NULL;
              g_MENU_PLASMA = NULL;
              g_SNOW = NULL;
              g_SNOW_DYNAMIC = NULL;
              g_MENU_DAC_EXIT = -1;
              g_MENU_SELECTION_COUNT = 6;
              g_MENU_INPUT_VALID = 0;
              g_MENU_MAIN_SELECTION = 0;
              g_MENU_ATTRACT_STEP = step_;
              g_MENU_ATTRACT_ACTIVE = 0;
              g_MENU_IDLE_PRESENTATIONS = 0;
              g_MENU_HISCORE_RETURN = GS_MENU;
              g_MENU_HISCORE_HOLD = MENU_HISCORE_HOLD_UNITS;
              g_MENU_HISCORE_ENTRY = 0;
              g_MENU_HISCORE_CLOCK_VALID = 1;
              gGame.state = GS_MENU;
              fixture_now = 0;
              fixture_countdown = 0;
              fixture_draws = 0;
              fixture_bonus_map = -1;
              fixture_bonus_slot = -1;
              fixture_level_slot = -1;
            }}

            __attribute__((visibility("default")))
            void fixture_present(u32 held_, u32 pressed_)
            {{
              fixture_now += 33000;
              gGame.padButtons = held_;
              gGame.padPressed = pressed_;
              MainMenuUpdate();
            }}

            __attribute__((visibility("default")))
            void fixture_begin_dac(void)
            {{
              static CCB cel;
              static u16 plut[16];

              memset(&cel, 0, sizeof(cel));
              memset(plut, 0, sizeof(plut));
              cel.ccb_PLUTPtr = plut;
              g_MENU_PLASMA = &cel;
              g_MENU_DAC.running = 1;
            }}

            __attribute__((visibility("default")))
            void fixture_score_timeout(void)
            {{
              gGame.padButtons = 0;
              gGame.padPressed = 0;
              fixture_countdown = g_MENU_HISCORE_ENTRY + g_MENU_HISCORE_HOLD + 1U;
              HiscoreMenuUpdate();
            }}

            __attribute__((visibility("default")))
            void fixture_probe(AttractProbe *out_)
            {{
              out_->idle = g_MENU_IDLE_PRESENTATIONS;
              out_->draws = fixture_draws;
              out_->state = gGame.state;
              out_->step = g_MENU_ATTRACT_STEP;
              out_->active = g_MENU_ATTRACT_ACTIVE;
              out_->bonus_map = fixture_bonus_map;
              out_->bonus_slot = fixture_bonus_slot;
              out_->level_slot = fixture_level_slot;
              out_->selection = g_MENU_MAIN_SELECTION;
              out_->score_return = g_MENU_HISCORE_RETURN;
            }}
        '''))
        library = work / 'fixture.so'
        result = subprocess.run(
            [cc, '-D__swi(x)=', '-std=gnu89', '-O0', '-fPIC', '-shared',
             '-ffunction-sections', '-fdata-sections', '-fvisibility=hidden',
             '-Wl,--gc-sections', '-Wno-pointer-to-int-cast',
             '-Wno-int-to-pointer-cast', '-Wno-implicit-function-declaration',
             '-I', str(work), '-I', str(ROOT / 'src'), '-I', str(headers),
             '-I', str(sdk / 'include/community'), '-I', str(sdk / 'include/ttl'),
             str(work / 'fixture.c'), '-o', str(library)],
            capture_output=True, text=True, env=dict(os.environ, TMPDIR=str(work)))
        if result.returncode:
            raise RuntimeError(result.stderr)
        cls.library = C.CDLL(str(library))
        cls.library.fixture_reset.argtypes = [C.c_int]
        cls.library.fixture_present.argtypes = [C.c_uint32, C.c_uint32]
        cls.library.fixture_begin_dac.argtypes = []
        cls.library.fixture_score_timeout.argtypes = []
        cls.library.fixture_probe.argtypes = [C.POINTER(AttractProbe)]

    def probe(self):
        result = AttractProbe()
        self.library.fixture_probe(C.byref(result))
        return result

    def present_neutral(self, count):
        for _ in range(count):
            self.library.fixture_present(0, 0)

    def test_699th_neutral_presentation_stays_and_700th_routes_bonus(self):
        self.library.fixture_reset(1)
        self.present_neutral(699)
        before = self.probe()
        self.assertEqual((before.idle, before.draws, before.state), (699, 699, self.GS_MENU))
        self.present_neutral(1)
        after = self.probe()
        self.assertEqual((after.idle, after.draws, after.state),
                         (700, 700, self.GS_BONUS))
        self.assertEqual((after.active, after.step, after.bonus_map, after.bonus_slot),
                         (1, 1, 0, 1))
        self.assertEqual(after.level_slot, 0xffffffff)

    def test_700th_routes_normal_level_and_score_interleave_preserves_slot(self):
        for slot in (2, 3, 4):
            with self.subTest(slot=slot):
                self.library.fixture_reset(slot)
                self.present_neutral(700)
                attract = self.probe()
                if slot & 1:
                    self.assertEqual(attract.state, self.GS_LEVEL)
                    self.assertEqual((attract.active, attract.level_slot), (1, slot))
                    continue
                self.assertEqual((attract.state, attract.active, attract.step),
                                 (self.GS_HISCORES, 0, slot))
                self.assertEqual(attract.score_return, self.GS_BONUS)
                self.library.fixture_score_timeout()
                after = self.probe()
                self.assertEqual((after.state, after.active, after.step, after.level_slot),
                                 (self.GS_LEVEL, 1, slot, slot))
                self.assertEqual(after.bonus_slot, 0xffffffff)

    def test_real_input_resets_idle_but_not_attract_slot(self):
        self.library.fixture_reset(4)
        self.present_neutral(23)
        self.library.fixture_present(self.CONTROL_DOWN, self.CONTROL_DOWN)
        pressed = self.probe()
        self.assertEqual((pressed.idle, pressed.draws, pressed.step),
                         (0, 24, 4))
        self.assertEqual(pressed.state, self.GS_MENU)
        self.present_neutral(1)
        next_idle = self.probe()
        self.assertEqual((next_idle.idle, next_idle.draws, next_idle.step), (1, 25, 4))
        self.library.fixture_present(0, self.CONTROL_DOWN)
        released_with_edge = self.probe()
        self.assertEqual(released_with_edge.idle, 0)
        self.assertEqual(released_with_edge.draws, 26)

    def test_fade_input_resets_idle_without_counting_main_presentation(self):
        self.library.fixture_reset(1)
        self.present_neutral(5)
        self.library.fixture_begin_dac()
        self.library.fixture_present(self.CONTROL_DOWN, 0)
        result = self.probe()
        self.assertEqual((result.idle, result.draws, result.state),
                         (0, 7, self.GS_MENU))

    def test_slot_five_startup_reset_remains_owner_qualified(self):
        self.library.fixture_reset(5)
        self.present_neutral(699)
        self.assertEqual(self.probe().state, self.GS_MENU)
        self.present_neutral(1)
        result = self.probe()
        self.assertEqual((result.state, result.active, result.step), (0, 1, 0))
        self.assertEqual(result.selection, 0)


if __name__ == '__main__':
    unittest.main()
