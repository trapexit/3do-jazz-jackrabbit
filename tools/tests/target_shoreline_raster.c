// Cold arms replay the same authored WORLD71 paints and hash LRFORM RGB555.
#define main jazz_application_main
#include "../../src/main.c"
#undef main
#include "../../src/level.c"

#include "string.h"

#if !defined(JAZZ_SHORELINE_INDEXED) || ((JAZZ_SHORELINE_INDEXED != 0) && (JAZZ_SHORELINE_INDEXED != 1))
#error Select the CEL or indexed arm with JAZZ_SHORELINE_INDEXED
#endif

enum ShoreRaster
  {
    ShoreRaster_WORLD = 71,
    ShoreRaster_CAMERA_X = 1,
    ShoreRaster_CAMERA_Y = 1452,
    ShoreRaster_HERO_X = 164,
    ShoreRaster_HERO_Y = 1562,
    ShoreRaster_LEFT_STEPS = 4,
    ShoreRaster_TIDE_BEGIN_STEP = 8,
    ShoreRaster_TIDE_END_STEP = 16,
    ShoreRaster_TIDE_PIXELS = 2,
    ShoreRaster_EDGE_PIXELS = 16,
    ShoreRaster_STRIPS = 3,
    ShoreRaster_CHECKPOINTS = 32,
    ShoreRaster_CHECKPOINT_STEPS = 1,
    ShoreRaster_ROWS_PER_LINE = 2,
    ShoreRaster_STRIP_SHIFT = 8,
    ShoreRaster_CHECKPOINT_SHIFT = 16,
    ShoreRaster_RGB555_MASK = 0x7fff,
    ShoreRaster_IDLE_FIELDS = 60
  };

#define SHORE_RASTER_FNV_BASIS 2166136261U
#define SHORE_RASTER_FNV_PRIME 16777619U

static
void
_shore_raster_require(int         condition_,
                      const char *label_)
{
  if(condition_)
    return;

  kprintf("JAZZ SMOKE FAIL: %s\n", label_);
  for(;;)
    {
    }
}


static
void
_shore_raster_init(void)
{
  memset(&gGame, 0, sizeof(gGame));
  _shore_raster_require((InitControlPad(1) >= 0), "controller init");
  _shore_raster_require((_create_game_display() >= 0), "display init");
  gGame.sc.sc_curScreen = 1;
  sVblIOReq = CreateVBLIOReq();
  _shore_raster_require((sVblIOReq >= 0), "VBL request init");
  _init_sim_time();
  GameReserveScreen();
  LevelReserveAssets();
  EventReserveSprites();
  FontInit();
  _shore_raster_require((MusicInit() >= 0), "music init");
  MenuRestoreSelection(0, 1);
  gGame.state = GS_LEVEL;
  g_RESIDENT_GAME = GS_LEVEL;
}


static
void
_shore_raster_load(int indexed_)
{
  u32 step;

  player_begin_run();
  LevelResetRunScore();
  _shore_raster_require((_level_prepare_assets(ShoreRaster_WORLD) >= 0),
                        "load authored WORLD71 shore with normal owners");
  _shore_raster_require((g_NATIVE_HW_READY && gLevel.hasWater && !g_PAINTER_LEASE),
                        "shoreline CEL and exact indexed routes available");
  _level_rebase_camera(ShoreRaster_CAMERA_X, ShoreRaster_CAMERA_Y);
  player_relocate(ShoreRaster_HERO_X, ShoreRaster_HERO_Y);
  LevelCommitWaterSurface();
  // Give the indexed route the same pre-first-paint terrain seed as CEL.
  _level_seed_native_terrain(0);
  g_NATIVE_WATER_BOUNDARY = FIXTOI(gLevel.waterY);
  g_NATIVE_HW_SOFTWARE = indexed_;
  for(step = 0; step <= g_TILE_PALETTE.duration; step++)
    NativePaletteStep(&g_TILE_PALETTE, 1);
}


static
u32
_shore_raster_row_hash(const u16 *pixels_,
                       s32        row_,
                       s32        first_,
                       s32        end_)
{
  // LRFORM interleaves pairs of scanlines. Mask off V, which is not RGB555.
  const u16 *lane = (pixels_ + (((row_ & ~1) * GAME_SCREEN_W) + (row_ & 1)));
  u32 hash = SHORE_RASTER_FNV_BASIS;
  s32 x;

  for(x = first_; x < end_; x++)
    hash = ((hash ^ (lane[(ShoreRaster_ROWS_PER_LINE * x)] & ShoreRaster_RGB555_MASK)) *
            SHORE_RASTER_FNV_PRIME);

  return hash;
}


static
void
_shore_raster_strip(const u16 *pixels_,
                    u32        key_,
                    s32        first_x_,
                    s32        end_x_)
{
  s32 row;

  for(row = 0; row < GAME_VIEW_H; row += ShoreRaster_ROWS_PER_LINE)
    {
      u32 first = _shore_raster_row_hash(pixels_, row, first_x_, end_x_);
      u32 next = 0;

      if((row + 1) < GAME_VIEW_H)
        next = _shore_raster_row_hash(pixels_, (row + 1), first_x_, end_x_);
      kprintf("RLINE %08lx %08lx %08lx\n", (unsigned long)(key_ | (u32)row),
              (unsigned long)first, (unsigned long)next);
    }
}


static
void
_shore_raster_checkpoint(const u16 *pixels_,
                         s32        checkpoint_)
{
  static const s32 edges[] =
    {
      0,
      ShoreRaster_EDGE_PIXELS,
      (GAME_SCREEN_W - ShoreRaster_EDGE_PIXELS),
      GAME_SCREEN_W
    };
  u32 sample_key = ((u32)checkpoint_ << ShoreRaster_CHECKPOINT_SHIFT);
  s32 strip;
  s32 surface = (FIXTOI(gLevel.waterY) - sCamY);
  const u16 *high;
  u32 pixel;
  u32 wet = 0;

  _shore_raster_require((surface >= 0) && (surface < GAME_VIEW_H),
                        "surface is in the captured view");
  high = (g_NATIVE_NIBBLE.high + g_NATIVE_NIBBLE.page_origin + ((u32)surface * 84U));
  for(pixel = g_NATIVE_NIBBLE.phase; pixel < (g_NATIVE_NIBBLE.phase + GAME_SCREEN_W); pixel++)
    wet += ((high[pixel >> 2] >> (((pixel & 3U) << 2) + 3U)) & 1U);
  kprintf("WETROW %d %u\n", checkpoint_, wet);


  // Portfolio kprintf supports three substitutions per record.
  kprintf("RSTATE0 %d %d %d\n", checkpoint_, sCamX, sCamY);
  kprintf("RSTATE1 %d %ld %ld\n", checkpoint_, (long)sPlayer.x, (long)sPlayer.y);
  kprintf("RSTATE2 %d %d %u\n", checkpoint_, FIXTOI(gLevel.waterY), EventNativeTick());
  kprintf("RSTATE3 %d %u %u\n", checkpoint_, (u32)EventNativePageOrigin(), g_TILE_PALETTE.progress);
  for(strip = 0; strip < ShoreRaster_STRIPS; strip++)
    _shore_raster_strip(pixels_, (sample_key | ((u32)strip << ShoreRaster_STRIP_SHIFT)),
                        edges[strip], edges[(strip + 1)]);
}


static
void
_shore_raster_step(s32 step_,
                   s32 water_base_,
                   int indexed_)
{
  const Bitmap *bitmap;
  int tide = ((step_ >= ShoreRaster_TIDE_BEGIN_STEP) && (step_ < ShoreRaster_TIDE_END_STEP));

  gLevel.water_base = (tide ? (water_base_ + ITOFIX(ShoreRaster_TIDE_PIXELS)) : water_base_);
  gLevel.waterTarget = gLevel.water_base;
  gGame.padButtons = ((step_ < ShoreRaster_LEFT_STEPS) ? ControlLeft : ControlRight);
  gGame.padPressed = 0;
  LevelStep();
  _shore_raster_require(((g_NATIVE_HW_FRAME == 0) == indexed_), "expected shoreline paint route");
  bitmap = gGame.sc.sc_Bitmaps[gGame.sc.sc_curScreen];
  _present_scene();
  if((step_ % ShoreRaster_CHECKPOINT_STEPS) == 0)
    _shore_raster_checkpoint((const u16 *)bitmap->bm_Buffer, (step_ / ShoreRaster_CHECKPOINT_STEPS));
  _shore_raster_require((_present_frame() >= 0), "shoreline frame presented");
}


int
main(void)
{
  s32 water_base;
  s32 step;

  _shore_raster_init();
  kprintf("SHORE indexed=%d\n", JAZZ_SHORELINE_INDEXED);
  _shore_raster_load(JAZZ_SHORELINE_INDEXED);
  water_base = gLevel.water_base;
  for(step = 0; step < (ShoreRaster_CHECKPOINTS * ShoreRaster_CHECKPOINT_STEPS); step++)
    _shore_raster_step(step, water_base, JAZZ_SHORELINE_INDEXED);

  LevelExit();
  MusicStop();
  kprintf("SHORE matched raster census complete\n");
  for(;;)
    WaitVBL(sVblIOReq, ShoreRaster_IDLE_FIELDS);
}
