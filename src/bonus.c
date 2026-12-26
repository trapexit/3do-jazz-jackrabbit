/*
 * Copyright (c) 2026. 3DO port of Jazz Jackrabbit (DOS).
 *
 * Pseudo-3D bonus stages: a Mode-7-style corridor renderer over the
 * original per-map tilesets plus BONUS.000 sprites and BONUSMAP data.
 * Simulation and source-index geometry follow FILE0001.EXE segment 3.
 * RGB and retained physical history are native 3DO presentation paths.
 */

#include "bonus.h"
#include "bonus_dac.h"
#include "bonus_native_history.h"
#include "bonus_ground_pair.h"
#include "indexed_cel.h"
#include "lrform_fill.h"
#include "bonus_native_state.h"
#include "game.h"
#include "level.h"
#include "celutils.h"
#include "controlpad.h"
#include "event.h"
#include "debug.h"
#include "graphics.h"
#include "hardware.h"
#include "item.h"
#include "audio.h"
#include "mem.h"
#include "menu.h"
#include "music.h"
#include "pickup.h"
#include "player.h"
#include "sim_clock.h"
#include "blockfile.h"

#include "assert.h"
#include "stdio.h"
#include "string.h"

#define BLW             256
#define BLH             256
#define BANIMS          32
#define BEVENTS         16
#define BONUS_STEP_MSEC (SIM_CLOCK_STEP_USEC / 1000U)
// DOSBox Pure retail SET_SYSTEM_AV_INFO: 59.712997 Hz, rounded to millihertz.
#define BONUS_PALETTE_MILLIHZ 59713U
#define BONUS_PALETTE_SUBTICKS_PER_SECOND 1000000U
#define BONUS_FONT_BASE 51
#define BONUS_FONT_COUNT 40
#define BONUS_TEXT_CELS 32
#define BONUS_EVENT_BATCH_CELS 16
#define BONUS_HUD_DEMO (1U << 16)
#define BONUS_HUD_QUIT (1U << 17)
#define BONUS_HUD_GOAL (1U << 18)
// DOS holds the goal text for 181 native frames, then shatters it. The port
// removes it at that frame without the shatter effect.
#define BONUS_GOAL_FRAMES 181U
#define BONUS_GOAL_X 80
// DOS draws the demo label opaquely, leaving a black cell behind it.
#define BONUS_DEMO_X 130
#define BONUS_DEMO_Y 180
#define BONUS_DEMO_WIDTH 66
#define BONUS_DEMO_ROWS 14
#define BONUS_SHADOW_FIRST_ROW 164U
#define BONUS_SHADOW_ROWS 7U
#define BONUS_HUD_NONE (~0U)
#define BONUS_MASKED_BANK_BYTES (160 * 1024)
// Small sprite and horizon CELs, packed after the masked bank: at most
// 24.7 KiB of CEL files plus one 2 KiB block-read overrun.
#define BONUS_CEL_ARENA_BYTES (32 * 1024)
// Lib3DO block reads fill whole CD blocks.
#define BONUS_FILE_BLOCK_BYTES 2048U
#define BONUS_SKY_ROWS 96
#define BONUS_ACTIVE_ROWS GAME_SCREEN_H
/* The original reader consumes one authored tape byte every fourth native
 * frame after the introduction, including terminal finish spins. */
#define BONUS_DEMO_MACRO_BYTES 1024U
#define BONUS_DEMO_SLOTS 4
#define BONUS_MAP_COUNT 30


// BTB1 is emitted in target byte order; exact layout validation rejects overlap,
// unaligned members and out-of-owner ranges without payload fixups.
enum
  {
    BONUS_TILE_BYTES = (60 * 1024),
    BONUS_MASK_BYTES = (60 * 64),
    BONUS_TILE_HEADER_BYTES = 64,
    BONUS_MASK_OFFSET = (BONUS_TILE_HEADER_BYTES + BONUS_TILE_BYTES),
    BONUS_TILE_BUNDLE_BYTES = (BONUS_MASK_OFFSET + BONUS_MASK_BYTES),
    BONUS_TILE_OWNER_BYTES = (64 * 1024)
  };

static const u32 g_BONUS_TILE_HEADER[] =
  {
    0x42544231U,
    1U,
    BONUS_TILE_BUNDLE_BYTES,
    2U,
    0x54494c45U,
    BONUS_TILE_HEADER_BYTES,
    BONUS_TILE_BYTES,
    4U,
    0x4d41534bU,
    BONUS_MASK_OFFSET,
    BONUS_MASK_BYTES,
    4U,
    0U,
    0U,
    0U,
    0U
  };
// C stdio origin, not Portfolio's StreamSeekOrigin.
enum
  {
    BONUS_STDIO_BEGIN = 0
  };

/* Event types (DOS values). */
#define BEV_GEM         2

static int sMap;

// RGB and retained physical history consume the same native geometry/state.
// Presentation never advances simulation or substitutes another camera model.
#define B_HORIZON (GAME_SCREEN_H / 2)

static u8 sGrid[BLW * BLH];
static u8 sEventMap[BLW * BLH];
static u8 sEvents[BEVENTS * 16];
static u8 sAnims[BANIMS * 64];

static BonusDac g_BONUS_DAC;
static union { u32 alignment; u16 colors[256]; } g_BONUS_DAC_OUTPUT;
#define sPal g_BONUS_DAC_OUTPUT.colors
// ARM60 has no halfword loads/stores; prepare paired pixels once per color change.
static u32 g_BONUS_FLOOR_COLORS[256];
// The aperture leaf ORs A:B pair words from upper-halfword-only colors.
static u32 g_BONUS_FLOOR_HIGH[256];
static u32 g_BONUS_PENDING_COLORS;
// One LRFORM word per sky row pair: upper row color in the high halfword.
static u32 g_BONUS_SKY_PAIRS[BONUS_SKY_ROWS / 2];
static int g_BONUS_QUIT_PENDING;
static u8 g_BONUS_SKY_INDICES[BONUS_SKY_ROWS];
static CCB g_BONUS_TEXT_CELS[BONUS_TEXT_CELS];
static int g_BONUS_TEXT_GLYPHS[BONUS_TEXT_CELS];
static u32 g_BONUS_TEXT_COUNT;
static u32 g_BONUS_HUD_TIMER_KEY;
static u32 g_BONUS_HUD_GEM_KEY;
static u32 g_BONUS_HUD_COUNT;
/* Most CELs borrow 32 consecutive DAC entries. Only five planar actors,
 * the gem glyph and at most two horizon layers can need remapped slots. */
typedef struct BonusPlut {
  const u16 *indices;
  u32 words[16];
  int rotating;
} BonusPlut;
static BonusPlut g_BONUS_PLUTS[8];
static u32 g_BONUS_PLUT_COUNT;
static const char *g_BONUS_TILESET;
static const char *const g_BONUS_TILESETS[10] =
  {
    "BONUSY",
    "BONUS2",
    "BONUS3",
    "BONUS4",
    "BONUS5",
    "BONUS6",
    "CDBONUS1",
    "CDBONUS2",
    "CDBONUS3",
    "CDBONUS1"
  };
static const char *const g_BONUS_DEMO_PATHS[BONUS_DEMO_SLOTS] =
  {
    "Jazz/demo_macro1.bin",
    "Jazz/demo_macro2.bin",
    "Jazz/demo_macro3.bin",
    "Jazz/demo_macro4.bin"
  };
static u8 *sTiles;
static CCB *sBgCel[2];
// Second horizon placement borrows the same immutable art and live PLUT.
static CCB g_BONUS_HORIZON_WRAP[2];
static CCB *sSpriteCels[256];
static u8 sSpriteLoaded[256];
/* Masked records as disjoint coded6 layers in the borrowed event VRAM bank. */
static IndexedCelBank g_BONUS_MASKED;


static int sOver;               /* 1 won, -1 lost, 0 running */
static int sQueuedDemo;
static int sQueuedDemoSlot;
static int sQueuedCampaign;
static int sDemoPlayback;       /* DS4274: sentinel stops playback, not demo ownership. */
static u8 *sDemoMacro;
static u32 sDemoMacroBytes;
static u32 g_BONUS_DEMO_INDEX;
static NativeBonusState g_BONUS_NATIVE_STATE;
static BonusNativeHistory g_BONUS_NATIVE_HISTORY;
static BonusNativeFloorBatch *g_BONUS_FLOOR_WORK;
enum {
  BONUS_FLOOR_CEL_ROWS = BONUS_NATIVE_GROUND_LAST_ROW - BONUS_NATIVE_GROUND_FIRST_ROW + 1,
  BONUS_FLOOR_CEL_SAMPLES = BONUS_NATIVE_GROUND_QUARTETS * 2,
  // Stock narrow 320-pixel cel-engine mode, for both read and write.
  BONUS_FLOOR_CEL_PITCH_MODE = 0x1414
};
#if defined(__CC_NORCROFT)
// The origin is valid only after all 81 slots were checked for this scene.
typedef struct BonusFloorAperture
{
  u32 _complete_origin;
  u8  tags[256];
  u8  pixels[512 * 512];
} BonusFloorAperture;

#define BONUS_FLOOR_APERTURE_NO_ORIGIN (~0U)
#endif
typedef struct BonusFloorCel {
  u32 pixels[BONUS_FLOOR_CEL_ROWS * BONUS_NATIVE_GROUND_QUARTETS];
  CCB ccb;
#if defined(__CC_NORCROFT)
  /* CPU-only scratch in the exclusive Bonus atlas tail, never a CEL source.
   * The tags are valid only for the current scene's immutable tile bank. */
  BonusFloorAperture aperture;
#endif
} BonusFloorCel;
enum { BONUS_NATIVE_ATLAS_BYTES = BONUS_NATIVE_SCENE_BYTES + sizeof(BonusFloorCel) };
static BonusFloorCel *g_BONUS_FLOOR_CEL;
static u32 g_BONUS_NATIVE_PHASE;
static int g_BONUS_REWARDED;
static u16 g_BONUS_NATIVE_QUALITY;
static u16 g_BONUS_QUALITY_EDGES;

static int CelWidth(const CCB *ccb)
{
    return (ccb->ccb_PRE1 & PRE1_TLHPCNT_MASK) + 1;
}

static int CelHeight(const CCB *ccb)
{
    return ((ccb->ccb_PRE0 & PRE0_VCNT_MASK) >> PRE0_VCNT_SHIFT) + 1;
}


static
void
_bonus_panic(const char *stage_)
{
  kprintf("bonus: required map data failed (%s)\n", stage_);
  for(;;)
    ;
}


static
void
_bonus_read(FILE *file_, void *out_, u32 bytes_)
{
  if(fread(out_, 1, bytes_, file_) != bytes_)
    _bonus_panic("short read");
}

static
void
_relocate_bonus_map(u8 *map_, u8 retained_)
{
  u32 start;
  u32 index;
  u32 next;
  u8 carry;
  u8 displaced;

  // Native 3:01aa/01d2 decodes at DI4040 with 16-bit wrap, not a row-wise shift.
  // All thirty streams emit65535 bytes; physical403f is never written.
  for(start = 0; start < 64; start++)
    {
      index = start;
      carry = map_[index];
      do
        {
          next = ((index + 0x4040U) & 65535U);
          displaced = map_[next];
          map_[next] = carry;
          carry = displaced;
          index = next;
        }
      while(index != start);
    }

  map_[0x403f] = retained_;
}



static
void
_load_bonus_map(int map_, const NativeBonusContextView *context_)
{
  enum
    {
      BONUS_HEADER_BYTES = 8,
      BONUS_PARAMS_BYTES = 8,
      BONUS_RECORD_BYTES = (BONUS_PARAMS_BYTES + (BLW * BLH * 2) +
                            (BEVENTS * 16) + (BANIMS * 64))
    };
  FILE *file;
  u8 header[BONUS_HEADER_BYTES];
  u8 params[BONUS_PARAMS_BYTES];
  u32 count;

  u8 retained_grid;
  u8 retained_event;

  assert(context_ != NULL);
  retained_grid = context_->grid;
  retained_event = context_->event;
  file = fopen("Jazz/bonusdata.bin", "rb");
  if(file == NULL)
    _bonus_panic("open");
  _bonus_read(file, header, sizeof(header));
  count = (((u32)header[4] << 8) | header[5]);
  if((memcmp(header, "BND2", 4) != 0) || (count == 0) ||
     (header[6] != 0) || (header[7] != 0))
    _bonus_panic("BND2 header");
  if((map_ < 0) || ((u32)map_ >= count))
    _bonus_panic("map index");
  sMap = map_;
  if(fseek(file, (BONUS_HEADER_BYTES + ((u32)map_ * BONUS_RECORD_BYTES)),
           BONUS_STDIO_BEGIN) != 0)
    _bonus_panic("seek");
  _bonus_read(file, params, sizeof(params));
  // Native parameters remain lossless in BNH1; BND2's copy is only a format member.
  _bonus_read(file, sGrid, sizeof(sGrid));
  _bonus_read(file, sEventMap, sizeof(sEventMap));
  _relocate_bonus_map(sGrid, retained_grid);
  _relocate_bonus_map(sEventMap, retained_event);
  _bonus_read(file, sEvents, sizeof(sEvents));
  _bonus_read(file, sAnims, sizeof(sAnims));
  if(fclose(file) != 0)
    _bonus_panic("close");
}

// The level event bank is released before Bonus. Its head holds the masked
// bank and the following arena packs the CEL files: LoadCel would round each
// sub-KiB file to its own 2 KiB VRAM block.
static u8 *g_BONUS_EVENT_OWNER;
static u32 g_BONUS_CEL_USED;


static
CCB *
_load_bonus_cel(const char *path_)
{
  u8 *buffer = (g_BONUS_EVENT_OWNER + BONUS_MASKED_BANK_BYTES + g_BONUS_CEL_USED);
  u32 room = ((BONUS_CEL_ARENA_BYTES - g_BONUS_CEL_USED) & ~(BONUS_FILE_BLOCK_BYTES - 1U));
  s32 size;
  CCB *cel;

  assert(g_BONUS_EVENT_OWNER != NULL);
  if((room == 0U) || (LoadFileHere(path_, &size, buffer, (s32)room) == NULL) || (size <= 0))
    game_asset_panic(path_, "bonus CEL read");
  cel = ParseCel(buffer, size);
  if(cel == NULL)
    game_asset_panic(path_, "bonus CEL parse");
  g_BONUS_CEL_USED += (((u32)size + 7U) & ~7U);
  return cel;
}


static void _bind_bonus_plut(CCB *cel)
{
    const u16 *slots = (const u16 *)CEL_PLUTPTR(cel);
    u32 i, first;
    int direct, rotating = 0;
    BonusPlut *plut;
    /* ParseCel points at PLUTChunk.PLUT, after its size and entry count. */
    if (!slots || ((const u32 *)slots)[-2] != 76 || ((const u32 *)slots)[-1] != 32 ||
        (cel->ccb_PRE0 & (PRE0_LINEAR | PRE0_BPP_MASK)) != PRE0_BPP_6 ||
        !(cel->ccb_Flags & CCB_LDPLUT))
        _bonus_panic("indexed CEL preamble");
    first = slots[0];
    direct = !(first & 31U);
    for (i = 0; i < 32; ++i) {
        u32 index = slots[i];
        if (index >= 256) _bonus_panic("indexed CEL DAC slot");
        if (index != first + i) direct = 0;
        if ((index >= 112 && index < 128) || index >= 192) rotating = 1;
    }
    if (direct) cel->ccb_PLUTPtr = sPal + first;
    else {
        if (g_BONUS_PLUT_COUNT >= sizeof(g_BONUS_PLUTS) / sizeof(g_BONUS_PLUTS[0]))
            _bonus_panic("indexed CEL remap count");
        plut = &g_BONUS_PLUTS[g_BONUS_PLUT_COUNT++];
        plut->indices = slots;
        plut->rotating = rotating;
        cel->ccb_PLUTPtr = plut->words;
    }
    cel->ccb_Flags |= CCB_PPABS;
}


static
CCB *
LoadSpriteCel(int idx_)
{
  if((idx_ < 0) || (idx_ >= 256) || (sSpriteCels[idx_] == NULL))
    _bonus_panic("unloaded required sprite");
  return sSpriteCels[idx_];
}


static
void
_load_bonus_sprite(int idx_)
{
  char path[64];

  assert((idx_ >= 0) && (idx_ < 256));
  if(sSpriteLoaded[idx_])
    return;
  sprintf(path, "Jazz/Bonus/s%03d.cel", idx_);
  sSpriteCels[idx_] = _load_bonus_cel(path);
  _bind_bonus_plut(sSpriteCels[idx_]);

  sSpriteCels[idx_]->ccb_Flags &= ~(CCB_LAST | CCB_SKIP);
  sSpriteLoaded[idx_] = 1;
}


static
void
_load_bonus_sprites(void)
{
  u32 anim;
  u32 frame;
  const u8 *record;

  for(anim = 0; anim < BANIMS; anim++)
    {
      record = &sAnims[(anim * 64)];
      if(record[6] > 57)
        _bonus_panic("animation frame count");
      for(frame = 0; frame < record[6]; frame++)
        {
          u32 id = record[7 + frame];
          if(id >= BONUS_NATIVE_SPRITE_COUNT) _bonus_panic("animation sprite");
          if(g_BONUS_NATIVE_HISTORY.records[id * 8 + 7] == 2)
            _load_bonus_sprite(id);
        }
    }
  // Player frames come directly from the retained native mask/planes, including
  // original poses which the older visible-CEL subset never encoded.


  // Native 3:0436 reads e176 from BONUS.000's second u16: font base 51.
  for(frame = BONUS_FONT_BASE; frame < (BONUS_FONT_BASE + BONUS_FONT_COUNT); frame++)
    _load_bonus_sprite(frame);
}


static
void
_read_bonus_palette_owner(void *owner_, const char *filename_, u32 bytes_)
{
  FILE *file;
  char path[64];
  int extra;

  sprintf(path, "Jazz/Bonus/%s/%s", g_BONUS_TILESET, filename_);
  file = fopen(path, "rb");
  if(file == NULL)
    {
      kprintf("bonus: required palette asset %s unavailable\n", path);
      _bonus_panic("palette open");
    }

  _bonus_read(file, owner_, bytes_);
  extra = getc(file);
  if((fclose(file) != 0) || (extra != EOF))
    _bonus_panic("palette asset size/close");
}


static void _publish_bonus_derived_colors(u32 extent)
{
    u32 i, j;
    for (i = extent == BonusDac_ALL ? 0 : 112; i < 256; ++i) {
        if (extent == BonusDac_RAMPS && i == 128) i = 192;
        g_BONUS_FLOOR_COLORS[i] = ((u32)sPal[i] << 16) | sPal[i];
        g_BONUS_FLOOR_HIGH[i] = (u32)sPal[i] << 16;
    }
    for (i = 0; i < g_BONUS_PLUT_COUNT; ++i) {
        BonusPlut *plut = &g_BONUS_PLUTS[i];
        u16 *output = (u16 *)plut->words;
        if (extent == BonusDac_ALL || plut->rotating)
            for (j = 0; j < 32; ++j) output[j] = sPal[plut->indices[j]];
    }
}

static void _publish_bonus_colors(u32 extent)
{
    u32 i;

    if (extent == BonusDac_UNCHANGED) return;
    // Sky observes the last full write even if ramps change later in this batch.
    if (extent == BonusDac_ALL)
        for (i = 0; i < BONUS_SKY_ROWS; i += 2)
            g_BONUS_SKY_PAIRS[i / 2] = ((u32)sPal[g_BONUS_SKY_INDICES[i]] << 16) |
                                       sPal[g_BONUS_SKY_INDICES[i + 1]];
    if (g_BONUS_NATIVE_HISTORY.floor_batch != NULL) {
        // Unchanged < ramps < all. The native DAC itself still ticks eagerly.
        if (extent > g_BONUS_PENDING_COLORS) g_BONUS_PENDING_COLORS = extent;
    } else {
        _publish_bonus_derived_colors(extent);
    }
}


static
void
_load_bonus_background(void)
{
  char path[64];
  u32 i;
  for(i = 0; i < g_BONUS_DAC.asset.background_layers; ++i)
    {
      sprintf(path, "Jazz/Bonus/%s/bg%lu.cel", g_BONUS_TILESET, (unsigned long)i);
      sBgCel[i] = _load_bonus_cel(path);
      _bind_bonus_plut(sBgCel[i]);
      sBgCel[i]->ccb_YPos = ((B_HORIZON - 4) << 16);
      sBgCel[i]->ccb_Flags |= CCB_LAST;
      if (i) {
          sBgCel[i-1]->ccb_NextPtr = sBgCel[i];
          sBgCel[i-1]->ccb_Flags = (sBgCel[i-1]->ccb_Flags | CCB_NPABS) & ~CCB_LAST;
      }
    }
  for(i = 0; i < g_BONUS_DAC.asset.background_layers; i++)
    {
      CCB *copy = &g_BONUS_HORIZON_WRAP[i];
      CCB *source = sBgCel[i];

      *copy = *source;
      copy->ccb_SourcePtr = CEL_DATAPTR(source);
      copy->ccb_PLUTPtr = CEL_PLUTPTR(source);
      copy->ccb_Flags |= (CCB_NPABS | CCB_SPABS | CCB_PPABS);
      copy->ccb_NextPtr = ((i + 1U) < g_BONUS_DAC.asset.background_layers) ?
                          (copy + 1) : NULL;
    }
}


static
void
_load_bonus_tiles(void)
{
  u8 *owner;
  s32 size;
  char path[64];

  assert(sizeof(g_BONUS_TILE_HEADER) == BONUS_TILE_HEADER_BYTES);
  assert(BONUS_TILE_BUNDLE_BYTES <= BONUS_TILE_OWNER_BYTES);
  sprintf(path, "Jazz/Bonus/%s/tiles.btb", g_BONUS_TILESET);
  // The exclusive screen owner also covers the loader's final sector padding.
  // No fullscreen CEL is live until bonus teardown expires these borrowed views.
  owner = (u8 *)GameBorrowScreenStorage(BONUS_TILE_OWNER_BYTES);
  if((owner == NULL) || (((u32)owner & 3U) != 0))
    game_asset_panic(path, "bonus tile owner alignment");
  if(LoadFileHere(path, &size, owner, BONUS_TILE_OWNER_BYTES) == NULL)
    game_asset_panic(path, "bonus tile bundle read");
  if(size != BONUS_TILE_BUNDLE_BYTES)
    game_asset_panic(path, "bonus tile bundle length");
  if(memcmp(owner, g_BONUS_TILE_HEADER, BONUS_TILE_HEADER_BYTES) != 0)
    game_asset_panic(path, "bonus tile bundle header/layout");

  sTiles = (owner + BONUS_TILE_HEADER_BYTES);
}


static void UnloadSprites(void)
{
    // The CELs live in the borrowed event-bank arena; there is nothing to free.
    memset(sSpriteCels, 0, sizeof(sSpriteCels));
    memset(sSpriteLoaded, 0, sizeof(sSpriteLoaded));
}

static int sQueuedMap = -1;

/* Queue a specific corridor for the next BonusEnter (the Diamond
 * secret-exit routing queues the episode's bonus map). */
void BonusQueueMap(int map)
{
    sQueuedMap = map;
    sQueuedDemo = 0;
    sQueuedDemoSlot = 0;
    sQueuedCampaign = (map >= 0);
}

int BonusPendingLoadingMap(int fallback)
{
    return sQueuedDemo ? -1 : ((sQueuedMap >= 0) ? sQueuedMap : fallback);
}

int BonusTakeMap(int fallback)
{
    int m = sQueuedMap;

    sQueuedMap = -1;
    return (m >= 0) ? m : fallback;
}

/* Queue only the header-authenticated e44a=0 Bonus route; normal-level
 * recordings are owned by LevelQueueDemo, never forced onto a Bonus map. */
void BonusQueueDemo(int map, int slot)
{
    // MACRO.1 is the sole e44a=0 recording: map0, episode0, difficulty1.
    assert(map == BONUS_DEMO_MAP);
    assert(slot == 1);
    sQueuedMap = map;
    sQueuedDemo = 1;
    sQueuedDemoSlot = slot;
    sQueuedCampaign = 0;
    MenuSelectAttract(0, 1);
}

static
void
_load_bonus_native_history(u16 *words_)
{
  typedef char BonusFloorFitsAtlasRange[(sizeof(BonusNativeFloorBatch) <=
                                        BONUS_NATIVE_FLOOR_WORK_BYTES) ? 1 : -1];
  const char *path = "Jazz/Bonus/history.bnh";
  BonusNativeHistoryInit history_init;
  u8 *owner;
  BonusFloorCel *floor;
  s32 size;

  (void)sizeof(BonusFloorFitsAtlasRange);
  owner = (u8 *)LevelBorrowAtlasStorage(BONUS_NATIVE_ATLAS_BYTES);
  if(LoadFileHere(path, &size, owner, BONUS_NATIVE_METADATA_CAPACITY) == NULL)
    game_asset_panic(path, "native Bonus metadata read");
  history_init.words = words_;
  history_init.high = LevelNativeHistoryBonusHigh();
  history_init.metadata = owner;
  history_init.metadata_bytes = (u32)size;
  history_init.grid = sGrid;
  history_init.tiles = sTiles;
  if(bonus_native_history_init(&g_BONUS_NATIVE_HISTORY, &history_init) != 0)
    game_asset_panic(path, "native Bonus metadata layout");
  g_BONUS_FLOOR_WORK = (BonusNativeFloorBatch *)(owner + BONUS_NATIVE_FLOOR_WORK_OFFSET);
  bonus_native_history_index_masks(&g_BONUS_NATIVE_HISTORY,
                                  (u16 *)(owner + BONUS_NATIVE_MASK_ROWS_OFFSET),
                                  BONUS_NATIVE_MASK_ROWS_WORDS);
  // Aligned uncoded RGB555 pixels start after the existing Bonus atlas owners.
  floor = (BonusFloorCel *)(owner + BONUS_NATIVE_SCENE_BYTES);
  g_BONUS_FLOOR_CEL = NULL;
  if((((u32)floor & 3U) == 0U) &&
     (InitCel(&floor->ccb, BONUS_FLOOR_CEL_SAMPLES, BONUS_FLOOR_CEL_ROWS,
              16, CREATECEL_UNCODED) == sizeof(floor->pixels)))
    {
      floor->ccb.ccb_SourcePtr = (CelData *)floor->pixels;
      floor->ccb.ccb_YPos = (BONUS_NATIVE_GROUND_FIRST_ROW << 16);
      floor->ccb.ccb_HDX = (2 << 20);
      floor->ccb.ccb_Flags |= (CCB_BGND | CCB_NOBLK | CCB_LAST);
#if defined(__CC_NORCROFT)
      memset(floor->aperture.tags, 0xff, sizeof(floor->aperture.tags));
      floor->aperture._complete_origin = BONUS_FLOOR_APERTURE_NO_ORIGIN;
#endif
      g_BONUS_FLOOR_CEL = floor;
    }
}

static
void
_load_bonus_masked(void)
{
  const char *path = "Jazz/Bonus/masked.bin";
  s32 size;

  if(LoadFileHere(path, &size, g_BONUS_EVENT_OWNER, BONUS_MASKED_BANK_BYTES) == NULL)
    game_asset_panic(path, "masked sprite bank read");
  if(indexed_cel_bind(&g_BONUS_MASKED, g_BONUS_EVENT_OWNER, (u32)size, "SBK2", 256U) !=
     IndexedCelStatus_OK)
    game_asset_panic(path, "masked sprite bank layout");
}

static void _init_bonus_native_state(int map_, const NativeBonusContextView *context_)
{
  NativeBonusStateInit state_init;
  const u16 *params;
  params = (g_BONUS_NATIVE_HISTORY.params + (map_ * 4));
  memset(&state_init, 0, sizeof(state_init));
  state_init.sine = g_BONUS_NATIVE_HISTORY.sine;
  state_init.grid = sGrid;
  state_init.tiles = sTiles;
  state_init.anims = sAnims;
  state_init.poses = g_BONUS_NATIVE_HISTORY.poses;
  state_init.event_map = sEventMap;
  state_init.events = sEvents;
  state_init.hole_event = context_->hole_event;
  state_init.play_sound = sfx_play_original;
  state_init.time_seconds = (s16)params[0];
  state_init.target_gems = params[1];
  state_init.start_x = params[2];
  state_init.start_y = params[3];
  state_init.difficulty = (u8)MenuChosenDifficulty();
  GameNativePitPhase(&state_init.pit_phase, &state_init.pit_fraction);
  state_init.pose_frame = g_BONUS_NATIVE_STATE.pose_frame;
  bonus_native_state_init(&g_BONUS_NATIVE_STATE, &state_init);
  g_BONUS_NATIVE_PHASE = 0;
  sOver = 0;
  bonus_native_history_initial(&g_BONUS_NATIVE_HISTORY, &g_BONUS_NATIVE_STATE);
  // Native preload is quality1. Our default selects the original1650!=2 branch;
  // global2D detail is unrelated. L adapts the original temporary F1 cycle.
  g_BONUS_NATIVE_QUALITY = 1;
  g_BONUS_QUALITY_EDGES = 0;
}


int BonusIsDemo(void)
{
    // The recording owner survives its sentinel until the attract mode exits.
    return (sDemoMacro != NULL);
}

Err BonusEnter(int map)
{
    Err err;
    s32 y;
    int demo = sQueuedDemo;
    int demo_slot = sQueuedDemoSlot;
    int campaign = sQueuedCampaign;
    u16 *native_words;
    NativeBonusContextView native_context;

    sQueuedDemo = 0;
    sQueuedDemoSlot = 0;
    sQueuedCampaign = 0;
    // A standalone or attract entry must not inherit an abandoned Diamond
    // advance from a prior trip through the menu.
    if(!campaign)
        level_cancel_bonus();

    memset(sSpriteCels, 0, sizeof(sSpriteCels));
    memset(sSpriteLoaded, 0, sizeof(sSpriteLoaded));

    LevelNativeBonusContextGet(&native_context);
    _load_bonus_map(map, &native_context);

    if(demo)
        {
            const char *path;

            assert((demo_slot >= 1) && (demo_slot <= BONUS_DEMO_SLOTS));
            path = g_BONUS_DEMO_PATHS[demo_slot - 1];
            sDemoMacro = GameLoadFile(path, &sDemoMacroBytes, MEMTYPE_DRAM);
            if(sDemoMacroBytes != BONUS_DEMO_MACRO_BYTES)
                game_asset_panic(path, "attract input recording length");
        }
    else
        sDemoMacro = NULL;
    sDemoPlayback = demo;
    g_BONUS_DEMO_INDEX = 0;

    assert((sMap >= 0) && (sMap < BONUS_MAP_COUNT));
    g_BONUS_TILESET = g_BONUS_TILESETS[(sMap / 3)];
    native_words = LevelNativeHistoryBeginBonus();
    // Original3:46dc sets shared e200, not a Bonus-local restored page flag.
    EventSetNativeAccelerationGate(1);
    _load_bonus_tiles();
    _read_bonus_palette_owner(&g_BONUS_DAC.asset, "dac.bin", 1 + sizeof(g_BONUS_DAC.asset.rgb6));
    if (g_BONUS_DAC.asset.background_layers < 1 || g_BONUS_DAC.asset.background_layers > 2)
        _bonus_panic("DAC horizon layers");
    for(y = 0; y < 256; ++y)
        if ((g_BONUS_DAC.asset.rgb6[y][0] | g_BONUS_DAC.asset.rgb6[y][1] |
             g_BONUS_DAC.asset.rgb6[y][2]) > 63) _bonus_panic("DAC component");
    {
      FILE *file = fopen("Jazz/Bonus/sky.bin", "rb");

      if(file == NULL)
        _bonus_panic("Jazz/Bonus/sky.bin");
      _bonus_read(file, g_BONUS_SKY_INDICES, sizeof(g_BONUS_SKY_INDICES));
      fclose(file);
    }

    g_BONUS_PLUT_COUNT = 0;
    bonus_dac_enter(&g_BONUS_DAC, sPal);
    g_BONUS_EVENT_OWNER = (u8 *)EventBorrowSpriteStorage(BONUS_MASKED_BANK_BYTES +
                                                         BONUS_CEL_ARENA_BYTES);
    g_BONUS_CEL_USED = 0;
    _load_bonus_background();
    _load_bonus_native_history(native_words);
    _load_bonus_sprites();
    _load_bonus_masked();
    _publish_bonus_colors(BonusDac_ALL);
    err = SfxSetBonus(map);
    if(err < 0)
        return err;
    // Every shipped BONUSMAP.000-.029 names bonus.psm at offset121.
    err = MusicPlay("Jazz/MUS/BONUS.MUS");
    if(err < 0)
        return err;
    _init_bonus_native_state(map, &native_context);
    if (g_BONUS_NATIVE_STATE.finish_counter)
        bonus_dac_arm(&g_BONUS_DAC, g_BONUS_NATIVE_STATE.result == 0 ? BonusDac_WHITE : BonusDac_BLACK, 63);

    g_BONUS_REWARDED = 0;
    g_BONUS_QUIT_PENDING = 0;
    g_BONUS_HUD_TIMER_KEY = BONUS_HUD_NONE;
    g_BONUS_HUD_COUNT = 0;
    for(y = 0; y < BONUS_TEXT_CELS; y++)
        g_BONUS_TEXT_GLYPHS[y] = -1;


    return 0;
}

void BonusExit(void)
{
    assert(g_BONUS_NATIVE_HISTORY.floor_batch == NULL);
    // Retained bands outlive Bonus; write any deferred floor before release.
    bonus_native_history_settle(&g_BONUS_NATIVE_HISTORY);
    g_BONUS_FLOOR_WORK = NULL;
    g_BONUS_FLOOR_CEL = NULL;
    LevelNativeBonusContextRetain(sGrid[NativeBonusContext_HOLE_OFFSET],
                                  sEventMap[NativeBonusContext_HOLE_OFFSET]);
    LevelNativeHistoryEndBonus();
    memset(&g_BONUS_NATIVE_HISTORY, 0, sizeof(g_BONUS_NATIVE_HISTORY));
    g_BONUS_NATIVE_STATE.sine = NULL;
    g_BONUS_NATIVE_STATE.poses = NULL;
    g_BONUS_NATIVE_STATE.tiles = NULL;
    g_BONUS_NATIVE_STATE.hole_event = NULL;
    if(sDemoMacro != NULL)
      {
        UnloadFile(sDemoMacro);
        sDemoMacro = NULL;
        sDemoMacroBytes = 0;
      }
    sDemoPlayback = 0;
    UnloadSprites();
    memset(&g_BONUS_MASKED, 0, sizeof(g_BONUS_MASKED));
    while (g_BONUS_DAC.asset.background_layers) {
        u32 i = --g_BONUS_DAC.asset.background_layers;
        sBgCel[i] = NULL;
    }
    g_BONUS_EVENT_OWNER = NULL;
    g_BONUS_CEL_USED = 0;
    g_BONUS_PLUT_COUNT = 0;
    sTiles = NULL;
}




static
void
BonusStep(void)
{
  u32 held = gGame.padButtons;
  u32 pressed = gGame.padPressed;
  u8 macro;
  int demo = BonusIsDemo();

  if(!demo && ((pressed & ControlLeftShift) != 0U))
    {
      g_BONUS_QUALITY_EDGES++;
      if(g_BONUS_QUALITY_EDGES >= 3U)
        g_BONUS_QUALITY_EDGES = 0;
    }

  /* The DAC has no independent clock: both writers follow admitted retraces. */
  bonus_native_state_clock(&g_BONUS_NATIVE_STATE, SIM_CLOCK_STEP_USEC);
  g_BONUS_NATIVE_PHASE += (BONUS_STEP_MSEC * BONUS_PALETTE_MILLIHZ);
  if(g_BONUS_NATIVE_PHASE < BONUS_PALETTE_SUBTICKS_PER_SECOND)
    return;
  g_BONUS_NATIVE_PHASE -= BONUS_PALETTE_SUBTICKS_PER_SECOND;
  if (g_BONUS_NATIVE_STATE.finish_counter > 60) {
      _publish_bonus_colors(bonus_dac_tick(&g_BONUS_DAC, sPal, 0, 1));
      if (!g_BONUS_DAC.duration)
          sOver = g_BONUS_NATIVE_STATE.result == 0 ? 1 : -1;
      return;
  }
  g_BONUS_NATIVE_QUALITY = (u16)(g_BONUS_NATIVE_QUALITY + g_BONUS_QUALITY_EDGES);
  if(g_BONUS_NATIVE_QUALITY >= 3U)
    g_BONUS_NATIVE_QUALITY -= 3U;
  g_BONUS_QUALITY_EDGES = 0;
  if(demo)
    {
      // 3:48bb..4941 keeps reading through success/timeout spins until the sentinel.
      if(sDemoPlayback && (g_BONUS_NATIVE_STATE.intro_ticks == 0) &&
         ((g_BONUS_NATIVE_STATE.frame & 3U) == 0))
        {
          macro = sDemoMacro[g_BONUS_DEMO_INDEX];
          bonus_native_state_set_macro(&g_BONUS_NATIVE_STATE, macro);
          g_BONUS_DEMO_INDEX = ((g_BONUS_DEMO_INDEX + 1U) & 1023U);
          if((macro & 0x80U) != 0U)
            {
              sDemoPlayback = 0;
              bonus_dac_arm(&g_BONUS_DAC, BonusDac_BLACK, 63);
            }
        }

      held = 0;
      pressed = 0;
    }

  // Source47db/47e5 and541d/5427 advance e200 once per admitted native frame,
  // including finish spins. No-frame, paused and presentation paths never reach it.
  EventSetNativeAccelerationGate(EventNativeAccelerationGate() ^ 1);
  /* 3:51a3 observes incremented spin 30 before the actor pass. A time
   * pickup or a competing actor-triggered fade later in that tick wins. */
  if (g_BONUS_NATIVE_STATE.time_seconds <= 0 && g_BONUS_NATIVE_STATE.finish_counter == 29)
      bonus_dac_arm(&g_BONUS_DAC, BonusDac_BLACK, 31);
  bonus_native_state_tick(&g_BONUS_NATIVE_STATE, held, pressed);
  if (g_BONUS_NATIVE_STATE.finish_counter == 1 && g_BONUS_NATIVE_STATE.result != 3)
      bonus_dac_arm(&g_BONUS_DAC, g_BONUS_NATIVE_STATE.result == 0 ? BonusDac_WHITE : BonusDac_BLACK, 63);
  _publish_bonus_colors(bonus_dac_tick(&g_BONUS_DAC, sPal, GameGetColorAnimation() != 2, 0));
  bonus_native_history_frame(&g_BONUS_NATIVE_HISTORY, &g_BONUS_NATIVE_STATE, g_BONUS_NATIVE_QUALITY);
  if((g_BONUS_NATIVE_STATE.finish_counter != 0) && !g_BONUS_REWARDED)
    {
      g_BONUS_REWARDED = 1;
      if((g_BONUS_NATIVE_STATE.result == 0) && !demo)
        {
          PlayerAddLife();
          level_bonus_won();
        }
    }

  if(g_BONUS_NATIVE_STATE.finish_counter > 60 && !g_BONUS_DAC.duration)
    sOver = ((g_BONUS_NATIVE_STATE.result == 0) ? 1 : -1);
  bonus_native_state_end_frame(&g_BONUS_NATIVE_STATE);
}

// A native quartet is four horizontal pixels. Every source row is distinct;
// quality only changes horizontal sample replication, never vertical coverage.
static
void
DrawFloorRow(u32 *row_, const BonusNativeGround *ground_, u32 y_, u16 quality_)
{
  BonusNativeGroundRow scan;
  u32 q;
  u32 plane;
  u32 keep = (((y_ & 1U) == 0U) ? 0x0000ffffU : 0xffff0000U);
  u32 color = 0;
  u16 cx;
  u16 dx;
  u8 index;

  bonus_native_ground_row(ground_, &scan, y_);
  for(q = 0; q < BONUS_NATIVE_GROUND_QUARTETS; q++)
    {
      cx = scan.cx;
      dx = scan.dx;
      for(plane = 0; plane < 4; plane++)
        {
          if((plane == 0U) || (quality_ >= 2U) || ((quality_ == 1U) && (plane == 2U)))
            {
              index = bonus_native_ground_index(ground_, cx, dx);
              color = (g_BONUS_FLOOR_COLORS[index] & ~keep);
              cx = (u16)(cx + scan.sample_cx);
              dx = (u16)(dx + scan.sample_dx);
            }

          *row_ = ((*row_ & keep) | color);
          row_++;
        }

      scan.cx = (u16)(scan.cx + scan.step_cx);
      scan.dx = (u16)(scan.dx + scan.step_dx);
    }
}

// Original 3:0db5 runs after the floor and before the actors. It ANDs each
// floor index with 3 in a fixed ellipse, including while Jazz is airborne.
static
void
_draw_bonus_shadow(u32 *bits_, u32 pitch_, const BonusNativeGround *ground_, u16 quality_)
{
  static const u8 left[BONUS_SHADOW_ROWS] = { 146, 140, 136, 135, 136, 140, 145 };
  BonusNativeGroundRow scan;
  u32 row;
  u32 y;
  u32 x;
  u32 end;
  u32 quartet;
  u32 sample;
  u32 keep;
  u32 color;
  u32 *dst;
  u8 index;

  for(row = 0; row < BONUS_SHADOW_ROWS; row++)
    {
      y = (BONUS_SHADOW_FIRST_ROW + row);
      keep = (((y & 1U) == 0U) ? 0x0000ffffU : 0xffff0000U);
      dst = (bits_ + ((y / 2U) * pitch_));
      end = (GAME_SCREEN_W - left[row]);
      bonus_native_ground_row(ground_, &scan, y);
      for(x = left[row]; x < end; x++)
        {
          quartet = (x / 4U);
          sample = ((x & 3U) >> (2U - quality_));
          index = bonus_native_ground_index(ground_,
                                            (u16)(scan.cx + (quartet * scan.step_cx) +
                                                  (sample * scan.sample_cx)),
                                            (u16)(scan.dx + (quartet * scan.step_dx) +
                                                  (sample * scan.sample_dx)));
          color = g_BONUS_FLOOR_COLORS[index & 3U];
          dst[x] = ((dst[x] & keep) | (color & ~keep));
        }
    }
}

/* Both rows cover all 320 pixels. Each LRFORM word is complete before
 * the actor overlay, so the old read/modify/write of each half is unnecessary. */
static void
DrawFloorRowPair(u32 *out, const BonusNativeGround *ground, u32 y)
{
  BonusGroundPairRow upper, lower;
  u32 q, a, b, left, right;
  _bonus_pair_row(ground, &upper, y);
  _bonus_pair_row(ground, &lower, y + 1U);
  for(q = 0; q < BONUS_NATIVE_GROUND_QUARTETS; q++)
    {
      a = _bonus_next_pair(ground, &upper);
      b = _bonus_next_pair(ground, &lower);
      left = (g_BONUS_FLOOR_COLORS[a & 255U] & 0xffff0000U) |
             (g_BONUS_FLOOR_COLORS[b & 255U] & 0xffffU);
      right = (g_BONUS_FLOOR_COLORS[a >> 8] & 0xffff0000U) |
              (g_BONUS_FLOOR_COLORS[b >> 8] & 0xffffU);
      out[0] = left;
      out[1] = left;
      out[2] = right;
      out[3] = right;
      out += 4;
    }
}


static
void
_bonus_draw_cels(Item bitmap_, CCB *cels_, const char *phase_)
{
  Err result = DrawCels(bitmap_, cels_);

  if(result >= 0)
    return;
  kprintf("bonus DrawCels phase=%s error=%d\n", phase_, result);
  game_asset_panic("Jazz/Bonus", phase_);
}

#if defined(__CC_NORCROFT)
static
const
u8 *
_bonus_floor_aperture(BonusFloorAperture *window_, const BonusNativeGround *ground_)
{
  u32 x0 = (ground_->anchor_x >> 5);
  u32 y0 = (ground_->anchor_y >> 5);
  u32 origin = ((y0 << 8) | x0);
  u32 x;
  u32 y;
  int aligned;

  if(window_->_complete_origin == origin)
    return window_->pixels;

  // An incomplete walk may overwrite slots needed by the prior origin.
  window_->_complete_origin = BONUS_FLOOR_APERTURE_NO_ORIGIN;
  // sTiles begins at the aligned screen owner + the 64-byte BTB1 header.
  // The atlas reservation covers all pixels; each slot and row offset is
  // a multiple of 32, so checking the two bases also covers every copy.
  aligned = (((((u32)ground_->tiles) | ((u32)window_->pixels)) & 3U) == 0U);

  /* Each phase byte selects anchor+[0,255]. That interval fits in nine
   * consecutive cells on each axis, even across the 8192-texel world seam.
   * The 16-cell aperture is indexed by absolute coordinates modulo 512. */
  for(y = y0; y < (y0 + 9U); y++)
    {
      const u8 *grid = (ground_->grid + ((y & 255U) << 8));
      u8 *tags = (window_->tags + ((y & 15U) << 4));
      u8 *pixels = (window_->pixels + ((y & 15U) << 14));

      for(x = x0; x < (x0 + 9U); x++)
        {
          u32 slot = (x & 15U);
          u32 tile = (grid[x & 255U] & 63U);

          /* Decline without reading past the bank. The old sampler owns
           * the first invalid sample and the exact output prefix. */
          if(tile >= 60U)
            return NULL;
          if(tags[slot] != tile)
            {
              const u8 *src = (ground_->tiles + (tile << 10));
              u8 *dst = (pixels + (slot << 5));
              u32 row;

              if(aligned)
                bonus_floor_copy_tile_armv3(dst, src);
              else
                for(row = 0; row < 32U; row++)
                  memcpy((dst + (row << 9)), (src + (row << 5)), 32);

              tags[slot] = (u8)tile;
            }
        }
    }

  window_->_complete_origin = origin;
  return window_->pixels;
}
#endif

static int
DrawFloorCel(const Bitmap *bm, Item bitmap, const BonusNativeGround *ground)
{
  BonusFloorCel *floor = g_BONUS_FLOOR_CEL;
  BonusGroundPairRow row;
  u32 *out;
  u32 y;
#if defined(__CC_NORCROFT)
  const u8 *aperture;
#else
  u32 q;
  u32 pair;
#endif

  if(floor == NULL || bm->bm_Buffer == NULL || ((u32)bm->bm_Buffer & 3U) != 0U ||
     ((u32)floor->pixels & 3U) != 0U ||
     bm->bm_Width != GAME_SCREEN_W || bm->bm_Height != GAME_SCREEN_H ||
     bm->bm_VerticalOffset != 0 || bm->bm_ClipX != 0 || bm->bm_ClipY != 0 ||
     bm->bm_ClipWidth != GAME_SCREEN_W || bm->bm_ClipHeight != GAME_SCREEN_H ||
     bm->bm_CEControl != (s32)CECONTROL_DEFAULT ||
     bm->bm_REGCTL0 != BONUS_FLOOR_CEL_PITCH_MODE ||
     (u32)bm->bm_REGCTL2 != (u32)bm->bm_Buffer ||
     (u32)bm->bm_REGCTL3 != (u32)bm->bm_Buffer)
    return 0;

#if defined(__CC_NORCROFT)
  // Only the Q1 projector calls this path; its half steps and seed satisfy
  // the ARM ABI on every row, regardless of whether the aperture is usable.
  assert(ground->sample_shift == 1U);
  assert((ground->anchor_x <= 8191U) && (ground->anchor_y <= 8191U));
  aperture = _bonus_floor_aperture(&floor->aperture, ground);
#endif
  out = floor->pixels;
  for(y = BONUS_NATIVE_GROUND_FIRST_ROW; y <= BONUS_NATIVE_GROUND_LAST_ROW; y++)
    {
#if defined(__CC_NORCROFT)
      u32 result;
#endif

      _bonus_pair_row(ground, &row, y);
#if defined(__CC_NORCROFT)
      assert(_bonus_arm_floor_admitted(ground, &row));
      result = (aperture != NULL)
        ? bonus_floor_aperture_row_armv3(out, ground, &row, g_BONUS_FLOOR_HIGH, aperture)
        : bonus_floor_row_armv3(out, ground, &row, g_BONUS_FLOOR_COLORS);
      if(result == BONUS_ARM_FLOOR_BAD_TILE)
        {
          game_asset_panic("Jazz/Bonus", "visible floor tile index");
          return 1; // Never submit a partially generated source.
        }

      out += BONUS_NATIVE_GROUND_QUARTETS;
#else
      for(q = 0; q < BONUS_NATIVE_GROUND_QUARTETS; q++)
        {
          pair = _bonus_next_pair(ground, &row);
          *out++ = (g_BONUS_FLOOR_COLORS[pair & 255U] << 16) |
                   (g_BONUS_FLOOR_COLORS[pair >> 8] & 0xffffU);
        }
#endif
    }
  // DrawCels completes before actor overlays touch either LRFORM lane.
  _bonus_draw_cels(bitmap, &floor->ccb, "floor CEL draw");
  return 1;
}


// PLUT DMA consumes the stage-entry owner; rendering never advances its colors.
static
void
_draw_bonus_background(Item bitmap_)
{
  enum { Horizon_WIDTH = 512 };
  u32 layers = g_BONUS_DAC.asset.background_layers;
  s32 scroll = ((g_BONUS_NATIVE_STATE.angle & 255U) << 1);
  s32 wrap_x = (Horizon_WIDTH - scroll);
  CCB *tail;
  u32 i;

  if(layers == 0U)
    return;
  assert(layers <= (sizeof(sBgCel) / sizeof(*sBgCel)));
  tail = sBgCel[layers - 1U];
  for(i = 0; i < layers; i++)
    sBgCel[i]->ccb_XPos = (-scroll * (1 << 16));
  if(wrap_x < GAME_SCREEN_W)
    {
      for(i = 0; i < layers; i++)
        g_BONUS_HORIZON_WRAP[i].ccb_XPos = (wrap_x * (1 << 16));
      tail->ccb_NextPtr = &g_BONUS_HORIZON_WRAP[0];
      tail->ccb_Flags = ((tail->ccb_Flags | CCB_NPABS) & ~CCB_LAST);
    }
  else
    {
      tail->ccb_Flags |= CCB_LAST;
    }

  _bonus_draw_cels(bitmap_, sBgCel[0], "background CEL draw");
}


u16
BonusNativePaletteColor(u32 index_)
{
  assert(index_ < 256U);
  return sPal[index_];
}


// Native 3:0c64..0d09 selects the final 40 planar font records.
static
int
_bonus_font_glyph(char character_)
{
  if((character_ >= 'A') && (character_ <= 'Z'))
    return (character_ - 'A');
  if((character_ >= '0') && (character_ <= '9'))
    return ((character_ - '0') + 26);
  if(character_ == ':')
    return 36;
  if(character_ == '!')
    return 37;
  if(character_ == '/')
    return 38;
  if(character_ == '.')
    return 39;
  return -1;
}


static
void
_append_bonus_text(s32 x_, s32 y_, const char *text_)
{
  int glyph;
  CCB *cel;

  while(*text_ != '\0')
    {
      glyph = _bonus_font_glyph(*text_);
      if(glyph < 0)
        {
          x_ += 12;
          text_++;
          continue;
        }

      assert(g_BONUS_TEXT_COUNT < BONUS_TEXT_CELS);
      cel = &g_BONUS_TEXT_CELS[g_BONUS_TEXT_COUNT];
      if(g_BONUS_TEXT_GLYPHS[g_BONUS_TEXT_COUNT] != glyph)
        {
          // Only changed glyphs need a CCB clone; pixel/PLUT owners remain borrowed.
          *cel = *LoadSpriteCel((BONUS_FONT_BASE + glyph));
          cel->ccb_HDX = (1 << 20);
          cel->ccb_HDY = 0;
          cel->ccb_VDX = 0;
          cel->ccb_VDY = (1 << 16);
          cel->ccb_Flags |= (CCB_NPABS | CCB_SPABS | CCB_PPABS);
          cel->ccb_Flags &= ~CCB_SKIP;
          g_BONUS_TEXT_GLYPHS[g_BONUS_TEXT_COUNT] = glyph;
        }

      cel->ccb_XPos = (x_ << 16);
      cel->ccb_YPos = (y_ * (1 << 16));
      cel->ccb_Flags &= ~CCB_LAST;
      if(g_BONUS_TEXT_COUNT != 0)
        g_BONUS_TEXT_CELS[(g_BONUS_TEXT_COUNT - 1)].ccb_NextPtr = cel;
      g_BONUS_TEXT_COUNT++;
      x_ += CelWidth(cel);
      text_++;
    }
}


static
void
_submit_bonus_text(Item bitmap_, u32 first_)
{
  CCB *tail;

  if(g_BONUS_TEXT_COUNT == first_)
    return;
  tail = &g_BONUS_TEXT_CELS[(g_BONUS_TEXT_COUNT - 1)];
  tail->ccb_Flags |= CCB_LAST;
  tail->ccb_NextPtr = NULL;
  _bonus_draw_cels(bitmap_, &g_BONUS_TEXT_CELS[first_], "text CEL draw");
}


static
void
_draw_bonus_hud(Item bitmap_)
{
  char gems[24];
  char timer[24];
  char goal[24];
  u32 seconds = ((g_BONUS_NATIVE_HISTORY.last_hud_seconds > 0) ?
                  (u32)g_BONUS_NATIVE_HISTORY.last_hud_seconds : 0);
  int demo = BonusIsDemo();
  int show_goal = (!g_BONUS_QUIT_PENDING &&
                   (g_BONUS_NATIVE_STATE.frame < BONUS_GOAL_FRAMES));
  u32 timer_key = ((seconds | (demo ? BONUS_HUD_DEMO : 0U)) |
                   ((g_BONUS_QUIT_PENDING ? BONUS_HUD_QUIT : 0U) |
                    (show_goal ? BONUS_HUD_GOAL : 0U)));
  u32 gem_key = (((u32)g_BONUS_NATIVE_STATE.displayed_gems << 16) |
                 (u32)g_BONUS_NATIVE_STATE.target_gems);

  if((timer_key == g_BONUS_HUD_TIMER_KEY) && (gem_key == g_BONUS_HUD_GEM_KEY))
    {
      // The descriptors still borrow the live DAC; submit on every frame.
      _bonus_draw_cels(bitmap_, g_BONUS_TEXT_CELS, "text CEL draw");
      return;
    }

  sprintf(gems, "!%02u/%02u", (unsigned int)g_BONUS_NATIVE_STATE.displayed_gems,
          (unsigned int)g_BONUS_NATIVE_STATE.target_gems);
  sprintf(timer,
          "%lu:%02lu",
          (unsigned long)(seconds / 60U),
          (unsigned long)(seconds % 60U));
  g_BONUS_TEXT_COUNT = 0;
  _append_bonus_text(0, 0, gems);
  _append_bonus_text(230, 0, timer);
  if(show_goal)
    {
      sprintf(goal, "GET %02u GEMS", (unsigned int)g_BONUS_NATIVE_STATE.target_gems);
      _append_bonus_text(BONUS_GOAL_X, 20, goal);
    }
  if(demo)
    _append_bonus_text(BONUS_DEMO_X, BONUS_DEMO_Y, "DEMO");
  if(g_BONUS_QUIT_PENDING)
    _append_bonus_text(104, 20, "QUIT Y/N");
  _submit_bonus_text(bitmap_, 0);
  g_BONUS_HUD_TIMER_KEY = timer_key;
  g_BONUS_HUD_GEM_KEY = gem_key;
  g_BONUS_HUD_COUNT = g_BONUS_TEXT_COUNT;
}


void
BonusRequestQuit(void)
{
  if (!g_BONUS_NATIVE_STATE.finish_counter)
      g_BONUS_QUIT_PENDING = 1;
}


int
BonusIsQuitPending(void)
{
  return g_BONUS_QUIT_PENDING;
}


void
BonusNativeClockResume(void)
{
  GameNativePitPhase(&g_BONUS_NATIVE_STATE.pit_phase, &g_BONUS_NATIVE_STATE.pit_fraction);
}


void
BonusCancelQuit(void)
{
  g_BONUS_QUIT_PENDING = 0;
  BonusNativeClockResume();
}


void
BonusAcceptQuit(void)
{
  assert(g_BONUS_QUIT_PENDING);
  g_BONUS_QUIT_PENDING = 0;
  BonusNativeClockResume();
  g_BONUS_NATIVE_STATE.finish_counter = 1;
  g_BONUS_NATIVE_STATE.result = 8;
  bonus_dac_arm(&g_BONUS_DAC, BonusDac_BLACK, 63);
}


void
BonusDrawPause(s32 y_)
{
  Item bitmap = gGame.sc.sc_BitmapItems[gGame.sc.sc_curScreen];

  assert((y_ >= 0) && (y_ < BONUS_ACTIVE_ROWS));
  // Separate slots retain HUD descriptors while the parent animates PAUSE.
  if(g_BONUS_HUD_COUNT > (BONUS_TEXT_CELS - 5))
    g_BONUS_HUD_TIMER_KEY = BONUS_HUD_NONE;
  g_BONUS_TEXT_COUNT = (BONUS_TEXT_CELS - 5);
  _append_bonus_text(124, y_, "PAUSE");
  _submit_bonus_text(bitmap, (BONUS_TEXT_CELS - 5));
}

// Software player pixels must follow completion of the preceding CEL batch.
static
void
_draw_bonus_native_masked(u32 *bits_, u32 pitch_, u16 sprite_, s16 x_, s16 y_);


static
void
_flush_bonus_actor_batch(Item bitmap_, CCB *cels_, u32 *count_)
{
  if(*count_ == 0U)
    return;
  if(DrawCels(bitmap_, cels_) < 0)
    game_asset_panic("Jazz/Bonus", "native actor CEL draw");
  *count_ = 0;
}


// Unwrapped masked placements queue live DAC-group layers in actor order. The
// software path keeps the original physical-row wrap for other placements.
static
void
_draw_bonus_masked_actor(Item bitmap_, u32 *bits_, u32 pitch_, CCB *cels_, u32 *count_,
                         u16 sprite_, s16 x_, s16 y_)
{
  const u32 *record = (g_BONUS_NATIVE_HISTORY.records + (sprite_ * 8));
  IndexedCelMember member;
  IndexedCelLayer layer;
  CCB *cel;
  u32 index;

  assert(sprite_ < BONUS_NATIVE_SPRITE_COUNT);
  if(record[7] != 1U)
    return;
  if((g_BONUS_MASKED.bytes != NULL) && (x_ >= 0) && (x_ < (GAME_SCREEN_W / 4)) &&
     (record[0] <= (u32)((GAME_SCREEN_W / 4) - x_)) &&
     (indexed_cel_member(&g_BONUS_MASKED, &member, sprite_) == IndexedCelStatus_OK))
    {
      if((*count_ + member.layer_count) > BONUS_EVENT_BATCH_CELS)
        _flush_bonus_actor_batch(bitmap_, cels_, count_);
      for(index = 0; index < member.layer_count; index++)
        {
          cel = &cels_[*count_];
          if((indexed_cel_layer(&member, &layer, index) != IndexedCelStatus_OK) ||
             (indexed_cel_clone(cel, &layer,
                                (sPal + (layer.group * IndexedCel_COLORS_PER_GROUP)),
                                ((s32)x_ * 4), (s32)y_) != IndexedCelStatus_OK))
            game_asset_panic("Jazz/Bonus/masked.bin", "masked actor CEL layer");
          cel->ccb_Flags |= CCB_LAST;
          if(*count_ != 0U)
            {
              cels_[(*count_ - 1U)].ccb_Flags &= ~CCB_LAST;
              cels_[(*count_ - 1U)].ccb_NextPtr = cel;
            }
          (*count_)++;
        }
      return;
    }
  _flush_bonus_actor_batch(bitmap_, cels_, count_);
  _draw_bonus_native_masked(bits_, pitch_, sprite_, x_, y_);
}


static
void
_draw_bonus_native_actors(Item bitmap_, u32 *bits_, u32 pitch_)
{
  CCB cels[BONUS_EVENT_BATCH_CELS];
  CCB *source;
  CCB *cel;
  const NativeBonusActor *actor;
  const u32 *record;
  u16 order[BONUS_NATIVE_ACTOR_LIMIT + 1];
  u16 i;
  u16 entries;
  u32 count = 0;
  s32 variant;
  s32 width;
  s32 height;
  s32 bottom;
  s32 repeat;

  entries = bonus_native_actor_order(&g_BONUS_NATIVE_STATE,
                                      order,
                                      (BONUS_NATIVE_ACTOR_LIMIT + 1U));
  for(i = 0; i < entries; i++)
    {
      if(order[i] == g_BONUS_NATIVE_STATE.actor_count)
        {
          _draw_bonus_masked_actor(bitmap_, bits_, pitch_, cels, &count,
                                   g_BONUS_NATIVE_STATE.player_sprite, 31,
                                   (s16)(94 + g_BONUS_NATIVE_STATE.y_offset));
          continue;
        }

      actor = &g_BONUS_NATIVE_STATE.actors[order[i]];
      record = (g_BONUS_NATIVE_HISTORY.records + (actor->sprite * 8));
      if(record[7] != 2)
        {
          // Original3:1323 requires repeatFF; X remains a VGA-byte offset.
          if(actor->repeat == 255U)
            _draw_bonus_masked_actor(bitmap_, bits_, pitch_, cels, &count,
                                     actor->sprite, actor->projection.x,
                                     actor->projection.y);

          continue;
        }

      variant = 0;
      if(actor->projection.depth >= 100)
        variant = ((actor->projection.depth + ((600 - g_BONUS_NATIVE_STATE.zoom) / 2)) / 16);
      if(variant > 31)
        variant = 31;
      if(variant < 0)
        variant = 0;
      variant = (32 - variant);
      width = (((variant * record[0]) / 10) + 1);
      height = (((variant * record[1]) / 10) + 1);
      if((actor->projection.x + width) > 336)
        continue;
      source = LoadSpriteCel(actor->sprite);
      bottom = actor->projection.y;
      if(bottom > 60)
        {
          CCB placement = *source;

          placement.ccb_SourcePtr = CEL_DATAPTR(source);
          placement.ccb_PLUTPtr = CEL_PLUTPTR(source);
          placement.ccb_XPos = ((actor->projection.x - (((width - 1) >> 4) * 4)) *
                                (1 << 16));
          placement.ccb_HDX = ((width << 20) / CelWidth(source));
          placement.ccb_HDY = 0;
          placement.ccb_VDX = 0;
          placement.ccb_VDY = ((height << 16) / CelHeight(source));
          placement.ccb_Flags |= (CCB_NPABS | CCB_SPABS | CCB_PPABS | CCB_LAST);
          placement.ccb_NextPtr = NULL;
          for(repeat = 0; (repeat <= actor->repeat) && (bottom > 60); repeat++)
            {
              cel = &cels[count];
              *cel = placement;
              cel->ccb_YPos = ((bottom - height) * (1 << 16));
              if(count != 0)
                {
                  cels[(count - 1)].ccb_Flags &= ~CCB_LAST;
                  cels[(count - 1)].ccb_NextPtr = cel;
                }

              count++;
              if(count == BONUS_EVENT_BATCH_CELS)
                _flush_bonus_actor_batch(bitmap_, cels, &count);
              bottom -= height;
            }
        }
    }

  _flush_bonus_actor_batch(bitmap_, cels, &count);
}


static
void
_draw_bonus_native_masked(u32 *bits_, u32 pitch_, u16 sprite_, s16 x_, s16 y_)
{
  const u32 *record = (g_BONUS_NATIVE_HISTORY.records + (sprite_ * 8));
  const u8 *mask = (g_BONUS_NATIVE_HISTORY.bank + record[4]);
  u32 cursor = 0;
  u32 quartet;
  u32 plane;
  s32 x;
  s32 y;
  s32 byte_x;
  u32 offset;
  u32 color;
  u8 index;

  assert(sprite_ < BONUS_NATIVE_SPRITE_COUNT);
  if(record[7] != 1U)
    return;
  if((g_BONUS_NATIVE_HISTORY.mask_rows != NULL) &&
     (x_ >= 0) && (x_ < (GAME_SCREEN_W / 4)) &&
     (record[0] <= (u32)((GAME_SCREEN_W / 4) - x_)))
    {
      const u16 *rows = g_BONUS_NATIVE_HISTORY.mask_rows;
      const u8 *pixels;
      const u8 *end;
      u32 width = record[0];
      u32 plane1 = record[2];
      u32 plane2 = (plane1 * 2U);
      u32 plane3 = (plane1 * 3U);
      u32 left = ((u32)x_ * 4U);
      u32 *dst;
      u32 shift;
      u32 keep;
      u8 coverage;
      s32 first = ((y_ < 0) ? -(s32)y_ : 0);
      s32 last = (BONUS_ACTIVE_ROWS - (s32)y_);

      if(last > (s32)record[1])
        last = (s32)record[1];
      if(first >= last)
        return;

      // The validated prefix counts nonempty quartets before the first visible row.
      pixels = g_BONUS_NATIVE_HISTORY.bank + record[5] + rows[rows[sprite_] + first];
      mask += (u32)first * width;
      for(y = ((s32)y_ + first); first < last; first++, y++)
        {
          dst = bits_ + ((u32)y / 2U) * pitch_ + left;
          shift = ((y & 1) == 0) ? 16U : 0U;
          keep = ~(0xffffU << shift);
          end = mask + width;
          for(; mask != end; dst += 4)
            {
              coverage = *mask++;
              if(coverage == 0U)
                continue;
              if(coverage & 1U)
                dst[0] = (dst[0] & keep) | ((u32)sPal[pixels[0]] << shift);
              if(coverage & 2U)
                dst[1] = (dst[1] & keep) | ((u32)sPal[pixels[plane1]] << shift);
              if(coverage & 4U)
                dst[2] = (dst[2] & keep) | ((u32)sPal[pixels[plane2]] << shift);
              if(coverage & 8U)
                dst[3] = (dst[3] & keep) | ((u32)sPal[pixels[plane3]] << shift);
              pixels++;
            }
        }
      return;
    }

  for(quartet = 0; quartet < record[3]; quartet++)
    {
      if(mask[quartet] == 0)
        continue;
      y = ((s32)y_ + (s32)(quartet / record[0]));
      byte_x = ((s32)x_ + (s32)(quartet % record[0]));
      // Original masked dispatch adds X directly to its84-byte physical row.
      if(byte_x < 0)
        {
          byte_x += 84;
          y--;
        }

      while(byte_x >= 84)
        {
          byte_x -= 84;
          y++;
        }

      for(plane = 0; plane < 4; plane++)
        {
          if((mask[quartet] & (1U << plane)) == 0)
            continue;
          x = ((byte_x * 4) + plane);
          if((x < 0) || (x >= GAME_SCREEN_W) || (y < 0) || (y >= BONUS_ACTIVE_ROWS))
            continue;
          index = g_BONUS_NATIVE_HISTORY.bank[(record[5] + (plane * record[2]) + cursor)];
          color = sPal[index];
          offset = (((y / 2) * pitch_) + x);
          if((y & 1) == 0)
            bits_[offset] = ((bits_[offset] & 0x0000ffffU) | (color << 16));
          else
            bits_[offset] = ((bits_[offset] & 0xffff0000U) | color);
        }

      cursor++;
    }
}


void BonusDraw(void)
{
    Bitmap *bm = gGame.sc.sc_Bitmaps[gGame.sc.sc_curScreen];
    Item bmp = gGame.sc.sc_BitmapItems[gGame.sc.sc_curScreen];
    u32 *bits = (u32 *)bm->bm_Buffer;
    int y;
    BonusNativeGround ground;

    // Solid sky rows fill whole LRFORM row pairs; the CPU is cheaper than
    // the CEL engine for 30720 stretched pixels.
    assert(((u32)bits & 3U) == 0U && bm->bm_Width == GAME_SCREEN_W);
#if defined(__CC_NORCROFT)
    lrform_fill_pairs_armv3(bits, g_BONUS_SKY_PAIRS, BONUS_SKY_ROWS / 2);
#else
    for (y = 0; y < (BONUS_SKY_ROWS / 2) * GAME_SCREEN_W; ++y)
        bits[y] = g_BONUS_SKY_PAIRS[y / GAME_SCREEN_W];
#endif

    // Two adjacent horizon placements can share one synchronous CEL list.
    _draw_bonus_background(bmp);

    bonus_native_ground_init(&ground,
                             &g_BONUS_NATIVE_HISTORY,
                             &g_BONUS_NATIVE_STATE,
                             g_BONUS_NATIVE_QUALITY);
    if(g_BONUS_NATIVE_QUALITY == 1U)
      {
        if(!DrawFloorCel(bm, bmp, &ground))
          for(y = BONUS_NATIVE_GROUND_FIRST_ROW; y <= BONUS_NATIVE_GROUND_LAST_ROW; y += 2)
            DrawFloorRowPair(bits + ((y / 2) * bm->bm_Width), &ground, (u32)y);
      }
    else
      for(y = BONUS_NATIVE_GROUND_FIRST_ROW; y <= BONUS_NATIVE_GROUND_LAST_ROW; y++)
        DrawFloorRow(bits + ((y / 2) * bm->bm_Width), &ground, (u32)y, g_BONUS_NATIVE_QUALITY);

    _draw_bonus_shadow(bits, bm->bm_Width, &ground, g_BONUS_NATIVE_QUALITY);

    _draw_bonus_native_actors(bmp, bits, bm->bm_Width);

    if(BonusIsDemo())
      for(y = (BONUS_DEMO_Y / 2); y < ((BONUS_DEMO_Y + BONUS_DEMO_ROWS) / 2); y++)
        memset((bits + (y * bm->bm_Width) + BONUS_DEMO_X), 0,
               (BONUS_DEMO_WIDTH * sizeof(*bits)));

    _draw_bonus_hud(bmp);
}

void BonusAdvanceBegin(void)
{
    if(g_BONUS_FLOOR_WORK != NULL)
      bonus_native_history_begin(&g_BONUS_NATIVE_HISTORY, g_BONUS_FLOOR_WORK);
}


void BonusAdvanceEnd(void)
{
    bonus_native_history_end(&g_BONUS_NATIVE_HISTORY);
    if (g_BONUS_PENDING_COLORS != BonusDac_UNCHANGED) {
        _publish_bonus_derived_colors(g_BONUS_PENDING_COLORS);
        g_BONUS_PENDING_COLORS = BonusDac_UNCHANGED;
    }
}


void BonusSim(void)
{
    if(g_BONUS_QUIT_PENDING)
      return;
    BonusStep();

    if (sOver)
        {
            // The route may observe retained bands or retire their owners.
            BonusAdvanceEnd();
            bonus_native_history_settle(&g_BONUS_NATIVE_HISTORY);
            kprintf("bonus: %s after %d gems\n",
                    (sOver > 0) ? "won" : "lost", (int)g_BONUS_NATIVE_STATE.gems);
            if(BonusIsDemo())
                {
                    /* The attract loop always returns to the title menu;
                     * it never takes the campaign or high-score route. */
                    gGame.state = GS_MENU;
                    return;
                }
            /* The Diamond route resumes the interrupted level
             * advance; a straight bonus visit returns to the menu. */
            gGame.state = level_finish_bonus();
        }
}
