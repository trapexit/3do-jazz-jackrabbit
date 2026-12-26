/*
 * Copyright (c) 2026. 3DO port of Jazz Jackrabbit (DOS).
 *
 * Native level phase, camera, world reset, tally and campaign scene ownership.
 */

#include "audio.h"
#include "game.h"
#include "level.h"
#include "player.h"
#include "palette.h"
#include "font.h"
#include "levels_gen.h"
#include "loading.h"
#include "celutils.h"
#include "controlpad.h"
#include "pickup.h"
#include "boss.h"
#include "bonus.h"
#include "bullets.h"
#include "save.h"
#include "menu.h"
#include "music.h"
#include "debug.h"
#include "native_nibble_internal.h"
#include "native_terrain.h"
#include "world_glyph.h"
#include "native_present.h"
#include "native_hw.h"
#include "graphics.h"
#include "mem.h"
#include "operror.h"
#include "stdio.h"
#include "stdlib.h"
#include "string.h"
#include "time.h"
#include "assert.h"



enum
  {
    WATER_MOVE_PIXELS = 2,
    WATER_SURFACE_OFFSET_PIXELS = 16,
    WATER_WAVE_AMPLITUDE_PIXELS = 15,
    WATER_WAVE_ANGLE_PER_TICK = 8,
    WATER_ENCODED_TARGET_OFFSET_PIXELS = 17,
    WATER_NATIVE_MAX_PIXELS = 2047,
    WATER_NATIVE_ABSENT_PIXELS = 2214
  };

enum
  {
    LEVEL_RECORD_FIRST = 0x0ad4,
    LEVEL_RECORD_LAST = 0x804c,
    LEVEL_RECORD_STRIDE = 84,
    LEVEL_QUAD_PIXELS = 4,
    LEVEL_PHASE_MASK = (LEVEL_QUAD_PIXELS - 1),
    LEVEL_MATERIAL_LAST = 15
  };


enum { LEVEL_PREPARED_WORLD_FIRST = 2, LEVEL_WORLD_GLYPH_BYTES = (24 * 1024) };
enum { LEVEL_FONT_QUEUE_GLYPHS = 1, LEVEL_FONT_QUEUE_PACKED_MESSAGE = 2 };
enum
  {
    LEVEL_DEMO_TAPE_BYTES = 1024,
    LEVEL_DEMO_FIRST_SLOT = 2,
    LEVEL_DEMO_LAST_SLOT = 4,
    LEVEL_DEMO_TERMINAL_BEGIN = 50,
    LEVEL_DEMO_TERMINAL_END = 64
  };


enum
  {
    /* Physical 336x167 view, including partial tiles on both edges. */
    LEVEL_FC_SEED_CELL_LIMIT = ((((336 / TILE_SIZE) + 1) * ((GAME_VIEW_H / TILE_SIZE) + 1)))
  };

enum
  {
    LEVEL_ATLAS_CAPACITY_BYTES = (512 * 1024),
    // Generated from all79 source levels, including mandatory TFO1 metadata.
    LEVEL_DATA_CAPACITY_BYTES = LEVEL_GENERATED_DATA_CAPACITY_BYTES,
    LEVEL_STDIO_BEGIN = 0,
    LEVEL_STDIO_END = 2,
    // All six MDB2 overlays fit four actual 2048-byte CD transfer blocks.
    LEVEL_NATIVE_MODAL_BYTES = (4 * 2048),
    LEVEL_INDEXED_CCBS = 128,
    LEVEL_INDEXED_PALETTE_BYTES = 2336
  };

typedef struct LevelHudOverlay
  {
    FontHudWords words;
    const u8 *cache_owner;
    u32 tile_generation;
    u32 sprite_generation;
  } LevelHudOverlay;

typedef struct LevelDemoRoute
  {
    u8 slot;
    u8 episode;
    u8 world;
    u8 level;
    u8 difficulty;
  } LevelDemoRoute;

enum
  {
    LEVEL_BACKGROUND_KEY = 127,
    LEVEL_BACKGROUND_SKY_FIRST = 156,
    LEVEL_BACKGROUND_SKY_COLORS = 100,
    LEVEL_BACKGROUND_LAST_Y = 2047,
    LEVEL_HW_BACKGROUND_ROWS = GAME_VIEW_H
  };
// The MACRO headers store level before world. DOS captures show all three
// demos starting with the Medium clock whatever their header says.
static const LevelDemoRoute sDemoRoutes[] =
  {
    {2, 0, 0, 0, 1},
    {3, 0, 1, 0, 1},
    {4, 0, 0, 1, 1}
  };
static const char *const sDemoPaths[] =
  {
    "Jazz/demo_macro2.bin",
    "Jazz/demo_macro3.bin",
    "Jazz/demo_macro4.bin"
  };

// One period plus the longest view crossing its end. Only indices are fixed;
// the hardware renderer resolves them through the live (possibly faded) PLUT.
static u8 g_SKY_ROWS[((2 * LEVEL_BACKGROUND_SKY_COLORS) + LEVEL_HW_BACKGROUND_ROWS) - 1];


Level gLevel;
static NativeTerrainBank g_TILE_BANK;
static u8 g_TILE_PRESENT[256];
// Coverage is independent of the displayed palette, including opaque index0.
static u8 g_TILE_OPAQUE[256];
// Original mutable art-pointer identities select immutable atlas tiles, without art copies.
static u8 g_TILE_SOURCE[256];
// TFO1 retains the original loaded extent; canonical pixels never synthesize FF.
static u16 g_TILE_LOADED_PREFIX;
static const u8 *g_NATIVE_EVENT_RECORDS;
static u16 g_NATIVE_EVENT_COUNT;
static u8 g_BLOCK_SAVED_SOURCE[16];
static u8 *g_LEVEL_ATLAS_OWNER;
static u8 *g_LEVEL_DATA_OWNER;
static u32 *g_PAIR_SURFACE;
static u16 *g_NATIVE_HIGH_OWNER;
static u16 *g_NATIVE_REUSE_OWNER;
#ifdef JAZZ_PROFILE
u32 g_PROFILE_LD_HARDWARE_US;
u32 g_PROFILE_LD_SOFTWARE_US;
u32 g_SPAN_ROW;
u32 g_SPAN_COLUMN;
u32 g_SPAN_OTHER;
u32 g_REPLAY_CALLS;
u32 g_SEED_CALLS;
u32 g_PROFILE_LD_HARDWARE_FRAMES;
u32 g_PROFILE_LD_SOFTWARE_FRAMES;
u32 g_PROFILE_LD_HARDWARE_VBL;
u32 g_PROFILE_LD_SOFTWARE_VBL;
u32 g_PROFILE_SIM_US;
u32 g_PROFILE_PAINT_US;
u32 g_PROFILE_PALETTE_US;
u32 g_PROFILE_SIM_FRAMES;

static u32
_level_profile_now(void)
{
  TimeVal time;

  SampleSystemTimeTV(&time);
  return ((u32)time.tv_sec * 1000000U + (u32)time.tv_usec);
}
#endif
static NativePalette g_TILE_PALETTE;
static NativeNibble g_NATIVE_NIBBLE;
static u32 g_NATIVE_SPRITE_GENERATION;
static NativeNibbleSpriteCache g_NATIVE_SPRITE_CACHE;
static const NativeNibbleSpriteEntry *g_NATIVE_WORLD_GLYPHS;
static CCB *g_INDEXED_CCBS;
static IndexedCelList *g_INDEXED_LIST;
static NativeNibbleRecordPage *g_NATIVE_RECORD_PAGES;
static void *g_NATIVE_BOSS_DRAW_OWNER;
static int g_NATIVE_PHYSICAL_PRESENTATION_DIRTY;
static int g_NATIVE_FRAME_PAINTING;
static int g_NATIVE_RECORDING;
static int g_NATIVE_FONT_QUEUE;
static s32 g_NATIVE_QUEUE_PASS = -1;
static u32 g_NATIVE_RECORD_PAGE;
static u32 g_NATIVE_LAST_PAINT_TICK;
static s32 g_NATIVE_LAST_CAMERA_X;
static s32 g_NATIVE_LAST_CAMERA_Y;
static u16 g_NATIVE_LAST_BACKGROUND;
static s32 g_NATIVE_CAMERA_WATER_Y;
static s32 g_NATIVE_WATER_BOUNDARY;
static s32 g_NATIVE_WATER_BAND_TOP;
static s32 g_NATIVE_WATER_BAND_END;
static s32 g_NATIVE_WATER_BAND_CURRENT;
static s32 g_NATIVE_WATER_DRY_LEFT;
static s32 g_NATIVE_WATER_DRY_RIGHT;
static u8 g_NATIVE_ICON_PHASE;
// The Original07ff-byte row-table clears leave element2047 process-persistent.
static u8 g_NATIVE_BACKGROUND_LAST;
static u32 g_MATERIAL_PLUT_WORDS[16];
static u16 g_NATIVE_PROTECTED_HIGH[(NativeHistory_BAND_WORDS * 3)];
static u32 g_TNT_REVERSE_TICKS;
static u32 g_NATIVE_ATLAS_USED;
static LevelHudOverlay g_HUD_OVERLAY;
static const u16 *g_HUD_PANEL_WORDS;
static int g_NATIVE_HISTORY_LIVE;
static int g_NATIVE_HISTORY_BOUND;
static int g_NATIVE_EFFECT_ACTIVE;
// Any cell whose record carries a foreground pass; scan at level admission.
static int g_LEVEL_HAS_FOREGROUND;
static int g_LEVEL_DESTINATION_FOREGROUND;
// Authored inclusive cell bounds of DEST_AND8F/HIGHBIT sources. Event bytes
// only clear to template0 and the life reset restores the authored grid, so
// unless template0 is itself a source the live set stays inside these bounds
// and a clear window stays clear until that reset.
static s32 g_LEVEL_DESTINATION_LEFT;
static s32 g_LEVEL_DESTINATION_TOP;
static s32 g_LEVEL_DESTINATION_RIGHT;
static s32 g_LEVEL_DESTINATION_BOTTOM;
static int g_LEVEL_DESTINATION_GROWS;
static int g_LEVEL_DESTINATION_CLEAR_VALID;
static s32 g_LEVEL_DESTINATION_CLEAR[4];
// World bounds of live indexed terrain that no longer equals the grid image
// hardware would draw (FC replacements and in-view grid art changes). Empty
// when left >= right. Words leaving the view are redrawn on re-entry.
static s32 g_LEVEL_STALE_LEFT;
static s32 g_LEVEL_STALE_TOP;
static s32 g_LEVEL_STALE_RIGHT;
static s32 g_LEVEL_STALE_BOTTOM;
/* A lazy FC seed follows simulation, unlike the incremental software frame.
 * Retain pre-mutation sources so the shifted FC rectangle keeps the same seam. */
static u32 g_LEVEL_FC_SEED_CELLS[LEVEL_FC_SEED_CELL_LIMIT];
static u8 g_LEVEL_FC_SEED_SOURCES[LEVEL_FC_SEED_CELL_LIMIT];
static u32 g_LEVEL_FC_SEED_COUNT;
static u8 g_LEVEL_FC_SEED_CACHE_SOURCES[16];
static u16 g_LEVEL_FC_SEED_CACHE_MASK;
static int g_LEVEL_FC_SEED_ACTIVE;
static NativeHw g_NATIVE_HW;
static int g_NATIVE_HW_READY;
static int g_NATIVE_HW_RECORD;
static int g_NATIVE_HW_RECORD_HUD;
static int g_NATIVE_HW_FRAME;
static int g_NATIVE_HW_LAST;
// Destination-index foreground permanently selects software.
static int g_NATIVE_HW_SOFTWARE;
static u16 *g_NATIVE_PROTECTED_WORDS;
static int _level_is_opaque_view(s32 left_, s32 top_, s32 right_, s32 bottom_);
static int _level_view_meets(s32 camera_x_, s32 camera_y_, s32 left_, s32 top_,
                             s32 right_, s32 bottom_);
static
void
_level_paint_native_frame(void);
static int g_NATIVE_GRAPHICS_MODE;
static int g_NATIVE_PLANET_PENDING;
static int g_NATIVE_BONUS_ACTIVE;
static NativeBonusContext g_NATIVE_BONUS_CONTEXT;
static void LevelClampCamera(void);
static void _level_reset_camera(void);
static void _level_step_camera(void);
static void _level_reset_hud_campaign(void);
static void _level_restore_hud_campaign(u32 world_number_, u32 world_id_);
static u32 _level_hud_world_number(void);
static void _level_reset_hud(void);
static void _level_step_hud(void);
static void _painter_demote(void);
static void _level_stale_add(s32 left_, s32 top_, s32 right_, s32 bottom_);
static void _level_stale_add_tile(u32 tile_);
static int g_PAINTER_ACTIVE;
// The level admitted the painter; it may be demoted and later re-admitted.
static int g_PAINTER_LEASE;
static u32 g_PAINTER_CACHE_REFS[16];
static s32 sCamX;
static s32 sCamY;
static s32 g_CAMERA_Y_HISTORY[2];
static u32 g_CAMERA_HISTORY_HEAD;
static Player sPlayer;
static s32 g_CAMERA_IMPULSE_X;
static s32 g_CAMERA_IMPULSE_Y;
static s32 g_CAMERA_REQUEST_Y;
static int g_NATIVE_SKY_UPDATE; /* Original DS:c538, before camera clamping. */
static s32 g_TNT_SHAKE_COUNTER;
static u8 sFlashColor[3];
static u32 sLevelFrames;
static u32 sLevelDeadline;
static int sTimerFired;
static int sLevelIndex;        /* flat kLevelTable index being played */
static u32 g_LEVEL_GENERATION;
static u32 g_NATIVE_PAUSE_COUNTDOWN;
static u32 g_NATIVE_PAUSE_DIVIDER;
static u32 g_NATIVE_PAUSE_GENERATION;
static int g_NATIVE_PAUSE_CLOCK_LIVE;
#define LEVEL_NO_BONUS (-2)
static int sRunScore;          /* level scores accumulated this run */
static int sAfterBonus = LEVEL_NO_BONUS;
static int g_ENDING_SCORE;
static s32 g_WATER_INITIAL_BASE;
static SaveGameSnapshot g_LOAD_SNAPSHOT;
static int g_LOAD_PENDING;
static u32 g_CHEATED;
static u32 g_BONUS_MAP;
static int g_MESSAGE;
static s32 g_MESSAGE_Y;
static s32 g_MESSAGE_DELAY;
static int g_COMPLETION_PHASE;
static s32 g_COMPLETION_CAMERA_X;
static s32 g_COMPLETION_CAMERA_Y;
static s32 g_CHECKPOINT_CAMERA_X;
static s32 g_CHECKPOINT_CAMERA_Y;
static u32 g_RESTORE_TICKS;
static int g_RESTORE_ACTIVE;
static u32 g_COMPLETION_AGE;
static u32 g_COMPLETION_CADENCE;
static s32 g_COMPLETION_TIME;
static s32 g_COMPLETION_PERFECT;
static s32 g_COMPLETION_ENEMIES;
static s32 g_COMPLETION_ITEMS;
static s32 g_COMPLETION_ENEMY_PROGRESS;
static s32 g_COMPLETION_ITEM_PROGRESS;
static u32 g_COMPLETION_FADE;
static int g_COMPLETION_REASON;
static u8 g_COMPLETION_NEXT_LEVEL;
static u8 g_COMPLETION_NEXT_WORLD;
static int g_POSTRUN_NEXT;
static int g_POSTRUN_REASON;
static int g_POSTRUN_PREVIOUS_WORLD;
static int g_BONUS_WON;
#define LEVEL_STAGE_CONTINUE 6
static char g_ENDING_PREFIX[32];
static int g_ENTRY_PENDING;
static int sQueuedDemo;
static int sQueuedDemoIndex;
static u8 *sDemoMacro;
static u32 sDemoMacroBytes;
static u32 sDemoIndex;
static u32 sDemoPreviousButtons;
static int sDemoPlayback;
static u32 sDemoFinish;
static int g_ENDING_STAGE;
static const char *g_POSTRUN_AUTHORED_SCENE;
static u32 g_COMPLETION_ACTION_PENDING;
static s32 g_CAMERA_LOOK_TICKS;
static s32 g_CAMERA_LOOK_Y;
static void _level_snapshot_tally(void);
static GameState _level_play_postrun_scene(const char *name_, int stage_);
static GameState _level_adopt_route(void);
static int _level_route_index(u8 level_, u8 world_);
static s32 _level_time_left(void);
static int g_TELEPORT_PENDING;
static s32 g_TELEPORT_X;
static s32 g_TELEPORT_Y;
static u32 g_NATIVE_FLASH_TICKS;
static u32 g_HUD_COUNTDOWN_DISPLAY;
static u32 g_HUD_COUNTDOWN_DIGIT;
static u32 g_EXIT_PALETTE_STEP;
static u32 g_EXIT_PALETTE_DISPLAY_STEP;
static u32 g_EXIT_PALETTE_DURATION;
static int g_EXIT_WORLD_STOPPED;
static int g_NATIVE_PALETTE_ACTIVE;
static void _level_start_palette(u32 duration_, int from_constant_);
static void _level_begin_exit_fade(u32 counter_, u32 duration_);


int
LevelNativeCompletionPhase(void)
{
  return g_COMPLETION_PHASE;
}


s32
LevelNativeQueuePass(void)
{
  return g_NATIVE_QUEUE_PASS;
}




int
level_is_fading(void)
{
  return (g_COMPLETION_FADE != 0);
}


void
LevelClearNativeCameraOffsets(void)
{
  g_CAMERA_LOOK_TICKS = 0;
  g_CAMERA_LOOK_Y = 0;
}


void
LevelBeginNativeCompletion(s32 actor_x_pixels_, s32 actor_y_pixels_)
{
  s32 target_x = (s16)(actor_x_pixels_ - 148);
  s32 target_y = (s16)(actor_y_pixels_ - 100);

  if(g_COMPLETION_PHASE != 0)
    return;
  g_COMPLETION_CAMERA_X = ((target_x < 0) ? 0 : target_x);
  g_COMPLETION_CAMERA_Y = ((target_y < 0) ? 0 : target_y);
  g_COMPLETION_PHASE = 1;
  g_COMPLETION_AGE = 0;
  g_COMPLETION_ENEMY_PROGRESS = 0;
  g_COMPLETION_ITEM_PROGRESS = 0;
  g_COMPLETION_ENEMIES = 0;
  g_COMPLETION_ITEMS = 0;
  g_COMPLETION_PERFECT = 0;
  _level_snapshot_tally();
}


void
LevelBeginNativeSecret(u8 level_, u8 world_)
{
  g_COMPLETION_NEXT_LEVEL = level_;
  g_COMPLETION_NEXT_WORLD = world_;
  g_COMPLETION_REASON = 5;
  _level_begin_exit_fade(60, 7);
}


void
LevelCollectNativeTime(void)
{
  s32 remaining = _level_time_left();

  remaining = ((remaining < 539) ? (remaining + 60) : 599);
  sLevelDeadline = (GameNativeCountdown() + (u32)remaining);
  g_MESSAGE_Y = -20;
}


void
LevelBeginNativeTeleport(s32 native_left_pixels_, s32 native_top_pixels_)
{
  g_TELEPORT_X = native_left_pixels_;
  g_TELEPORT_Y = native_top_pixels_;
  g_TELEPORT_PENDING = 1;
  LevelFlashNative(255, 255, 0, 15);
}


void
LevelSetNativeCheckpointCamera(s32 x_, s32 y_)
{
  g_CHECKPOINT_CAMERA_X = x_;
  g_CHECKPOINT_CAMERA_Y = y_;
}

/* Queue the interrupted advance; -1 means episode completion. */
void LevelQueueAdvance(int nextIndex)
{
    sQueuedDemo = 0;
    sAfterBonus = nextIndex;
}


void LevelQueueDemo(int slot_)
{
    const LevelDemoRoute *route = NULL;
    u32 index;

    assert((slot_ >= LEVEL_DEMO_FIRST_SLOT) && (slot_ <= LEVEL_DEMO_LAST_SLOT));
    for(index = 0; index < (sizeof(sDemoRoutes) / sizeof(sDemoRoutes[0])); index++)
      {
        if(sDemoRoutes[index].slot == slot_)
          route = &sDemoRoutes[index];
      }

    assert(route != NULL);
    sQueuedDemo = slot_;
    sQueuedDemoIndex = _level_route_index(route->level, route->world);
    g_ENTRY_PENDING = 0;
    g_LOAD_PENDING = 0;
    level_cancel_bonus();
    MenuSelectAttract(route->episode, route->difficulty);
}


int LevelIsDemo(void)
{
    return ((sQueuedDemo != 0) || (sDemoMacro != NULL));
}

int
level_bonus_map(void)
{
  return (int)g_BONUS_MAP;
}


void
level_bonus_won(void)
{
  // Native DS:e44a advances on a won campaign bonus, not on planet changes.
  if(sAfterBonus != LEVEL_NO_BONUS)
    {
      g_BONUS_MAP = ((g_BONUS_MAP + 1U) & 65535U);
      g_BONUS_WON = 1;
    }
}


void
level_cancel_bonus(void)
{
  sAfterBonus = LEVEL_NO_BONUS;
}

static int pending_entry_index(void)
{
    if(sQueuedDemo != 0) return sQueuedDemoIndex;
    if(g_LOAD_PENDING) return (int)g_LOAD_SNAPSHOT.level_index;
    if(sAfterBonus >= 0) return sAfterBonus;
    return LevelEpisodeStart(MenuChosenEpisode());
}

void LevelDrawPendingLoading(void)
{
    int reason = (sAfterBonus >= 0 && !g_LOAD_PENDING) ? g_POSTRUN_REASON : 0;
    LoadingDrawWorld(pending_entry_index(), reason);
}

/* Consume a queued world/bonus advance or saved checkpoint; otherwise start
 * the selected episode with a fresh native campaign. */
int LevelTakeEntryIndex(void)
{
    int idx = pending_entry_index();
    int fresh = ((sQueuedDemo != 0) || g_LOAD_PENDING || (sAfterBonus < 0));

    g_ENTRY_PENDING = 0;
    sAfterBonus = LEVEL_NO_BONUS;
    if(g_LOAD_PENDING)
      MenuRestoreSelection((int)g_LOAD_SNAPSHOT.episode, (int)g_LOAD_SNAPSHOT.difficulty);
    if(fresh)
      {
        player_begin_run();
        LevelResetRunScore();
      }
    return idx;
}


static
GameState
_level_finish_episode(int score_)
{
  assert(score_ >= 0);
  MenuBeginScore(MenuChosenEpisode(), score_, !g_CHEATED);
  return gGame.state;
}

GameState
level_finish_bonus(void)
{
  if(sAfterBonus == LEVEL_NO_BONUS)
    return GS_MENU;
  g_POSTRUN_NEXT = sAfterBonus;
  if(g_BONUS_WON)
    return _level_play_postrun_scene("BONUS.0SC", 4);
  return _level_adopt_route();
}

/* Run-total score: each level's haul banks at LevelExit; the
 * hiscore submission uses the run total, DOS-style. */
void LevelResetRunScore(void)
{
    sRunScore = 0;
    g_CHEATED = 0;
    g_BONUS_WON = 0;
    g_BONUS_MAP = ((u32)MenuChosenEpisode() * 3);
    _level_reset_hud_campaign();
}

int LevelRunScore(void)
{
    return sRunScore + EventScore();
}


int
LevelCurrentIndex(void)
{
  return sLevelIndex;
}


u32
LevelGeneration(void)
{
  return g_LEVEL_GENERATION;
}


u16
LevelNativePaletteColor(u32 native_index_)
{
  return NativePaletteColor(&g_TILE_PALETTE, native_index_);
}


const u16 *
LevelNativePaletteGroup(u32 group_)
{
  return NativePaletteGroup(&g_TILE_PALETTE, group_);
}


int
LevelLoadPending(void)
{
  return (g_LOAD_PENDING || g_ENTRY_PENDING);
}


SaveGameStatus
GameSaveSlot(int slot_, const char *name_)
{
  SaveGameSnapshot snapshot;
  s32 checkpoint_x;
  s32 checkpoint_y;

  if(GameGameplayState() != GS_LEVEL)
    return SaveGameStatus_INVALID;
  player_checkpoint(&checkpoint_x, &checkpoint_y);
  snapshot.level_index = (u32)sLevelIndex;
  snapshot.level_part = (u32)kLevelTable[sLevelIndex].level;
  snapshot.world_id = (u32)kLevelTable[sLevelIndex].world;
  snapshot.difficulty = (u32)MenuChosenDifficulty();
  snapshot.checkpoint_x = (u32)checkpoint_x;
  snapshot.checkpoint_y = (u32)checkpoint_y;
  snapshot.episode = (u32)MenuChosenEpisode();
  snapshot.world_number = _level_hud_world_number();
  snapshot.bonus_map = g_BONUS_MAP;
  snapshot.cheated = g_CHEATED;
  return SaveGameWrite(slot_, name_, &snapshot);
}


SaveGameStatus
GameLoadSlot(int slot_)
{
  SaveGameSnapshot snapshot;
  SaveGameStatus status;

  status = SaveGameRead(slot_, &snapshot);
  if(status != SaveGameStatus_OK)
    return status;
  if((snapshot.level_index >= LEVEL_COUNT) ||
     (snapshot.level_part != (u32)kLevelTable[snapshot.level_index].level) ||
     (snapshot.world_id != (u32)kLevelTable[snapshot.level_index].world) ||
     (snapshot.checkpoint_x > (LEVEL_LW * TILE_SIZE - PLAYER_BODY_HALF_WIDTH)) ||
     (snapshot.checkpoint_y > (LEVEL_LH * TILE_SIZE)))
    return SaveGameStatus_CORRUPT;
  g_LOAD_SNAPSHOT = snapshot;
  g_LOAD_PENDING = 1;
  return SaveGameStatus_OK;
}


int
LevelDifficultyAllows(u32 required_)
{
  u32 difficulty = (u32)MenuChosenDifficulty();

  return (required_ <= difficulty) ||
         ((required_ == 3U) && (difficulty == 0U)) ||
         ((required_ == 4U) && (difficulty == 1U)) ||
         ((required_ == 5U) && (difficulty >= 2U));
}


void
LevelCameraPosition(s32 *x_, s32 *y_)
{
  assert((x_ != NULL) && (y_ != NULL));
  *x_ = sCamX;
  *y_ = sCamY;
}


s32
LevelNativePlayerLook(void)
{
  return g_CAMERA_LOOK_Y;
}


void
level_set_shake(s32 x, s32 y)
{
  g_CAMERA_IMPULSE_X = (s16)x;
  g_CAMERA_IMPULSE_Y = (s16)y;
}

// Impact countdowns are independent: a quiet axis keeps its existing impulse.
void
LevelRollImpactShake(u8 horizontal_, u8 vertical_)
{
  if(horizontal_)
    g_CAMERA_IMPULSE_X = (s32)native_actor_random(17U) - 8;
  if(vertical_)
    g_CAMERA_IMPULSE_Y = (s32)native_actor_random(17U) - 8;
}

// Original5:2d93 starts ten samples; PREtick&3 gates both ordered RNG calls.
void
LevelBeginNativeTnt(void)
{
  g_TNT_SHAKE_COUNTER = 10;
  NativePaletteBeginTnt(&g_TILE_PALETTE);
  g_TNT_REVERSE_TICKS = 14;
}


void
LevelFlashNative(u8 red_, u8 green_, u8 blue_, u32 ticks_)
{
  assert(ticks_ > 0);
  sFlashColor[0] = red_;
  sFlashColor[1] = green_;
  sFlashColor[2] = blue_;
  g_NATIVE_FLASH_TICKS = ticks_;
  _level_start_palette(ticks_, 0);
}


static void
_level_reset_flash(void)
{
  u32 screen;

  for(screen = 0; screen < (u32)gGame.sc.sc_NumScreens; screen++)
    {
      if(ResetScreenColors(gGame.sc.sc_Screens[screen]) < 0)
        game_asset_panic("Jazz/palette", "identity hardware CLUT");
    }

  g_NATIVE_FLASH_TICKS = 0;
}


int
LevelAnimFrame(u16 anim, u32 phase, AnimFrameRec *out)
{
  EventFrameRef frame;
  int length;

  length = EventAnimLength(anim);
  if((length == 0)
     || !EventAnimFrame(anim, (u8)(phase % length), &frame))
    return 0;
  out->sprite = frame.sprite;
  out->ox = frame.ox;
  out->oy = frame.oy;
  return 1;
}


u16
LevelAbilityAnim(u32 index)
{
  return ((index < 11) ? gLevel.abilityAnim[index] : 0);
}



static u16
_level_u16(const u8 *p)
{
  return (((u16)p[0] << 8) | p[1]);
}


static const u8 *
_level_section(const u8 *p, const u8 *end, const char *name, u32 bytes)
{
  if((p == NULL) || ((u32)(end - p) < bytes)
     || (memcmp(p, name, 4) != 0))
    return NULL;
  return (p + bytes);
}


static const u8 *
_level_player_frames(const u8 *p_, const u8 *end_, u16 slots_)
{
  u16 index;
  u8 count;
  u32 bytes;

  for(index = 0; index < slots_; index++)
    {
      if(p_ == end_)
        return NULL;
      count = *p_++;
      bytes = ((u32)count * 4U);
      if((count > 19) || ((u32)(end_ - p_) < bytes))
        return NULL;
      p_ += bytes;
    }

  return p_;
}


static const u8 *
_level_event_tail(const u8 *p, const u8 *end)
{
  u16 count;
  u16 paths;

  if(_level_section(p, end, "EVN1", 6) == NULL)
    return NULL;
  count = _level_u16(p + 4);
  if(count > 128)
    return NULL;
  p = _level_section(p, end, "EVN1", (6 + ((u32)count * 16)));
  if((_level_section(p, end, "EVM3", 6) == NULL)
     || (_level_u16(p + 4) != count))
    return NULL;
  p = _level_section(p, end, "EVM3", (6 + ((u32)count * 8)));
  if(_level_section(p, end, "PTHS", 6) == NULL)
    return NULL;
  paths = _level_u16(p + 4);
  p += 6;
  while(paths--)
    {
      if((end - p) < 2)
        return NULL;
      count = _level_u16(p);
      p += 2;
      if((u32)(end - p) < ((u32)count * 2))
        return NULL;
      p += ((u32)count * 2);
    }
  return p;
}


static const u8 *
_level_water_and_bullets(const u8 *p, const u8 *end)
{
  u32 target;
  u16 count;
  const u8 *records;

  if(_level_section(p, end, "NXTL", 8) == NULL)
    return NULL;
  gLevel.nextLevel = p[4];
  gLevel.nextWorld = p[5];
  p += 8;
  if(_level_section(p, end, "WATR", 8) == NULL)
    return NULL;
  // Existing WATR carries the OpenJazz raw-word +17 target. Recover the
  // source word modulo 16 bits; its temporary initial -8 line is not native.
  target = ((_level_u16(p + 6) - WATER_ENCODED_TARGET_OFFSET_PIXELS) & 65535U);
  // DOS 1:2f91 normalizes absent source rows before initializing e182.
  if((s16)target > WATER_NATIVE_MAX_PIXELS)
    target = WATER_NATIVE_ABSENT_PIXELS;
  g_WATER_INITIAL_BASE = ITOFIX((s16)target);
  gLevel.water_base = g_WATER_INITIAL_BASE;
  gLevel.waterTarget = g_WATER_INITIAL_BASE;
  gLevel.waterY = g_WATER_INITIAL_BASE;
  gLevel.hasWater = (target < ((u32)gLevel.lh * TILE_SIZE));
  p += 8;
  if(_level_section(p, end, "BULT", 6) == NULL)
    return NULL;
  count = _level_u16(p + 4);
  records = (p + 6);
  p = _level_section(p, end, "BULT", (6 + ((u32)count * 20)));
  if((p == NULL) || (count != 32))
    return NULL;
  BulletsSetDefinitions(records, ((u32)count * 20));
  return p;
}


static const u8 *
_level_abilities_and_details(const u8 *p, const u8 *end)
{
  u16 count;
  const u8 *next;

  next = _level_section(p, end, "LANM", 21);
  if((next == NULL) || (p[4] != 11) || (p[16] != 4))
    return NULL;
  memcpy(gLevel.abilityAnim, p + 5, 11);
  memcpy(gLevel.miscAnim, p + 17, 4);
  p = next;
  if(_level_section(p, end, "EVD2", 6) == NULL)
    return NULL;
  count = _level_u16(p + 4);
  next = _level_section(p, end, "EVD2", (6 + ((u32)count * 8)));
  if((next == NULL) || (count > 128))
    return NULL;
  gLevel.eventDetails = (p + 6);
  gLevel.eventDetailCount = count;
  return next;
}


static const u8 *
_level_colors(const u8 *p, const u8 *end)
{
  const u8 *next;

  next = _level_section(p, end, "LCLR", 1036);
  if((next == NULL) || (p[7] != 0) || (_level_u16(p + 10) != 256))
    return NULL;
  gLevel.paletteEffect = p[4];
  gLevel.skyOrbFlag = p[5];
  gLevel.skyOrbTile = p[6];
  gLevel.backgroundRGB = _level_u16(p + 8);
  gLevel.skyPalette = p + 12;
  return next;
}


static const u8 *
_level_native_environment(const u8 *p, const u8 *end)
{
  const u8 *next = _level_section(p, end, "NEN2", 40);

  if((next == NULL) || ((p[29] | p[30] | p[31]) != 0))
    return NULL;
  gLevel.nativeEnvironment = (p + 4);
  gLevel.nativeEnemies[0] = (s16)((p[32] << 8) | p[33]);
  gLevel.nativeEnemies[1] = (s16)((p[34] << 8) | p[35]);
  gLevel.nativeEnemies[2] = (s16)((p[36] << 8) | p[37]);
  gLevel.nativeItems = (s16)((p[38] << 8) | p[39]);
  return next;
}


static const u8 *
_level_native_tile_formats(const u8 *p, const u8 *end)
{
  const u8 *next = _level_section(p, end, "TFO1", 40);

  if((next == NULL) || (_level_u16(p + 4) == 0) ||
     (_level_u16(p + 4) > 240) || (_level_u16(p + 6) != 0))
    return NULL;
  g_TILE_LOADED_PREFIX = _level_u16(p + 4);
  return next;
}


static int
LevelParseAnims(void)
{
  const u8 *p;
  const u8 *end;
  const u8 *events;
  u32 bytes;
  u16 i;
  u16 source_slots;

  end = (gLevel.blob + gLevel.blobSize);
  p = (gLevel.grid + ((u32)gLevel.lw * gLevel.lh * 2));
  if((p > end) || ((end - p) < 4))
    return -1;
  bytes = (((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]);
  p += 4;
  if((u32)(end - p) < bytes)
    return -1;
  gLevel.mask = (u8 *)p;
  p += bytes;
  if(_level_section(p, end, "JAN1", 6) == NULL)
    return -1;
  source_slots = _level_u16(p + 4);
  p += 6;
  if((source_slots != PANIM_SOURCE_SLOTS) ||
     ((u32)(end - p) < (2U + ((u32)source_slots * 2U))))
    return -1;
  gLevel.playerAnimBanks = p;
  gLevel.nSlots = MAX_PANIM_SLOTS;
  for(i = 0; i < MAX_PANIM_SLOTS; i++)
    gLevel.slotAnim[i] = _level_u16(p + ((u32)i * 2U));
  p += ((u32)source_slots * 2U);
  if(_level_u16(p) != source_slots)
    return -1;
  events = _level_player_frames(p + 2, end, source_slots);
  p = _level_event_tail(events, end);
  p = _level_water_and_bullets(p, end);
  p = _level_abilities_and_details(p, end);
  p = _level_colors(p, end);
  p = _level_native_environment(p, end);
  if((p == NULL) || ((u32)(end - p) < 80U) ||
     (native_bonus_context_world(&g_NATIVE_BONUS_CONTEXT,
                                 p,
                                 NativeBonusContext_SECTION_BYTES) != 0))
    return -1;
  p += NativeBonusContext_SECTION_BYTES;
  p = _level_native_tile_formats(p, end);
  if((p != end) || (EventInit(events, end) < 0))
    return -1;
  g_NATIVE_EVENT_COUNT = _level_u16(events + 4);
  g_NATIVE_EVENT_RECORDS = (events + 6);
  gLevel.hasWater = (((gLevel.paletteEffect >= 3U) && (gLevel.paletteEffect <= 7U)) ||
                      (gLevel.paletteEffect == 11U));
  return 0;
}

/* First flat level index of a menu episode; falls back to the first
 * level when the episode is out of range or has no levels. */
int LevelEpisodeStart(int episode)
{
    int start;

    if((episode < 0) || (episode >= EPISODE_COUNT))
        episode = 0;
    start = kEpisodeStart[episode];
    if(start < 0)
        start = 0;
    return start;
}

void
LevelReserveAssets(void)
{
  u32 row;

  assert(g_LEVEL_ATLAS_OWNER == NULL);
  for(row = 0U; row < sizeof(g_SKY_ROWS); ++row)
    g_SKY_ROWS[row] = (u8)(LEVEL_BACKGROUND_SKY_FIRST + ((row / 2U) % LEVEL_BACKGROUND_SKY_COLORS));
  native_bonus_context_init(&g_NATIVE_BONUS_CONTEXT);
  g_LEVEL_ATLAS_OWNER = (u8 *)AllocMem(LEVEL_ATLAS_CAPACITY_BYTES, MEMTYPE_DRAM);
  if(g_LEVEL_ATLAS_OWNER == NULL)
    game_asset_panic("(startup atlas)", "resident DRAM reservation");
  g_LEVEL_DATA_OWNER = (u8 *)AllocMem(LEVEL_DATA_CAPACITY_BYTES, MEMTYPE_VRAM);
  if(g_LEVEL_DATA_OWNER == NULL)
    game_asset_panic("(startup JLV2)", "resident VRAM reservation");
  g_PAIR_SURFACE = (u32 *)AllocMem(NativeHw_SCRATCH_BYTES, MEMTYPE_VRAM);
  if(g_PAIR_SURFACE != NULL)
    memset(g_PAIR_SURFACE, 0, NativeHw_SCRATCH_BYTES);
}


void *
LevelBorrowAtlasStorage(u32 bytes_)
{
  assert(bytes_ > 0);
  if((g_LEVEL_ATLAS_OWNER == NULL) ||
     (g_TILE_BANK.bytes != NULL) ||
     (bytes_ > LEVEL_ATLAS_CAPACITY_BYTES))
    game_asset_panic("(scene atlas)", "exclusive resident owner extent");
  return g_LEVEL_ATLAS_OWNER;
}


void *
LevelBorrowAtlasTailStorage(u32 bytes_)
{
  assert(bytes_ > 0);
  if((g_LEVEL_ATLAS_OWNER == NULL) ||
     (g_TILE_BANK.bytes != NULL) ||
     (bytes_ > LEVEL_ATLAS_CAPACITY_BYTES))
    game_asset_panic("(scene atlas)", "exclusive resident tail extent");
  return (g_LEVEL_ATLAS_OWNER + (LEVEL_ATLAS_CAPACITY_BYTES - bytes_));
}


static
u32
_level_read_owner(const char *path_, u8 *owner_, u32 capacity_)
{
  FILE *file;
  s32 bytes;

  assert(owner_ != NULL);
  file = fopen(path_, "rb");
  if(file == NULL)
    game_asset_panic(path_, "owner open");
  if(fseek(file, 0, LEVEL_STDIO_END) != 0)
    game_asset_panic(path_, "owner extent seek");
  bytes = ftell(file);
  if((bytes <= 0) || ((u32)bytes > capacity_))
    game_asset_panic(path_, "owner extent");
  if((fseek(file, 0, LEVEL_STDIO_BEGIN) != 0) ||
     (fread(owner_, 1, bytes, file) != bytes))
    game_asset_panic(path_, "owner read");
  if(fclose(file) != 0)
    game_asset_panic(path_, "owner close");
  return (u32)bytes;
}


static
void
_level_indexed_require(IndexedCelStatus status_, const char *operation_)
{
  if(status_ != IndexedCelStatus_OK)
    game_asset_panic("Jazz/indexed-cel", operation_);
}


static
void
_level_tile_member(u32 slot_, NativeTerrainTile *member_)
{
  if(!native_terrain_get(&g_TILE_BANK, slot_, member_))
    game_asset_panic("Jazz/terrain", "required tile member");
}


static
void
_level_load_tiles(const char *path_)
{
  u32 bytes;
  u32 slot;
  u32 palette_bytes;
  u8 *palette;
  NativeTerrainTile member;
  int present;
  char palette_path[128];

  g_HUD_OVERLAY.words.glyphs = NULL;
  g_HUD_PANEL_WORDS = NULL;
  native_present_detach_hud();
  native_present_detach_group_table();
  bytes = _level_read_owner(path_, g_LEVEL_ATLAS_OWNER, LEVEL_ATLAS_CAPACITY_BYTES);
  if(!native_terrain_bind(&g_TILE_BANK, g_LEVEL_ATLAS_OWNER, bytes))
    game_asset_panic(path_, "PTB1 tile bank admission");
  for(slot = 0; slot < 256U; slot++)
    {
      g_TILE_SOURCE[slot] = (u8)((slot < 240U) ? slot : 0U);
      present = (native_terrain_get(&g_TILE_BANK, slot, &member) != 0);
      g_TILE_PRESENT[slot] = (u8)present;
      g_TILE_OPAQUE[slot] = (u8)(present && (member.words != NULL) &&
                                (member.coverage == NULL));
      if(!present && (slot < g_TILE_LOADED_PREFIX))
        game_asset_panic(path_, "missing loaded-prefix source tile");
    }

  g_NATIVE_ATLAS_USED = ((bytes + 3U) & ~3U);
  palette = (g_LEVEL_ATLAS_OWNER + g_NATIVE_ATLAS_USED);
  sprintf(palette_path, "%s.pal", path_);
  palette_bytes = _level_read_owner(palette_path, palette,
                                    (LEVEL_ATLAS_CAPACITY_BYTES - g_NATIVE_ATLAS_USED));
  if((palette_bytes != LEVEL_INDEXED_PALETTE_BYTES) ||
     (NativePaletteBind(&g_TILE_PALETTE, palette, palette_bytes) != NativePaletteStatus_OK))
    game_asset_panic(palette_path, "PAL4 source palette admission");
  g_NATIVE_ATLAS_USED += palette_bytes;
}




static
void
_level_fc_seed_cell(u32 cell_, u8 source_)
{
  u32 left;
  u32 top;
  u32 index;

  if(!g_NATIVE_HW_LAST || (cell_ >= ((u32)gLevel.lw * gLevel.lh)))
    return;
  left = ((cell_ % (u32)gLevel.lw) * TILE_SIZE);
  top = ((cell_ / (u32)gLevel.lw) * TILE_SIZE);
  if(!_level_view_meets(g_NATIVE_LAST_CAMERA_X, g_NATIVE_LAST_CAMERA_Y,
                        (s32)left, (s32)top, (s32)(left + TILE_SIZE),
                        (s32)(top + TILE_SIZE)))
    return;
  for(index = 0; index < g_LEVEL_FC_SEED_COUNT; index++)
    if(g_LEVEL_FC_SEED_CELLS[index] == cell_)
      return;
  if(g_LEVEL_FC_SEED_COUNT >= LEVEL_FC_SEED_CELL_LIMIT)
    return;
  g_LEVEL_FC_SEED_CELLS[g_LEVEL_FC_SEED_COUNT] = cell_;
  g_LEVEL_FC_SEED_SOURCES[g_LEVEL_FC_SEED_COUNT] = source_;
  ++g_LEVEL_FC_SEED_COUNT;
}


static
void
_level_fc_seed_cache(u32 cache_, u8 source_)
{
  u16 bit = (u16)(1U << cache_);

  if(!g_NATIVE_HW_LAST || (g_LEVEL_FC_SEED_CACHE_MASK & bit))
    return;
  g_LEVEL_FC_SEED_CACHE_MASK |= bit;
  g_LEVEL_FC_SEED_CACHE_SOURCES[cache_] = source_;
}


static
int
_level_fc_seed_source(s32 world_x_, s32 world_y_, u8 *source_)
{
  u32 column = ((u32)world_x_ / TILE_SIZE);
  u32 row = ((u32)world_y_ / TILE_SIZE);
  u32 cell;
  u32 index;
  u8 tile;

  if((world_x_ < 0) || (world_y_ < 0) || (column >= gLevel.lw) || (row >= gLevel.lh))
    return 0;
  cell = ((row * gLevel.lw) + column);
  for(index = 0; index < g_LEVEL_FC_SEED_COUNT; index++)
    if(g_LEVEL_FC_SEED_CELLS[index] == cell)
      {
        *source_ = g_LEVEL_FC_SEED_SOURCES[index];
        return 1;
      }
  tile = gLevel.grid[cell * 2U];
  if((tile >= 240U) && (g_LEVEL_FC_SEED_CACHE_MASK & (1U << (tile - 240U))))
    {
      *source_ = g_LEVEL_FC_SEED_CACHE_SOURCES[tile - 240U];
      return 1;
    }

  return 0;
}


static
void
_level_fc_seed_finish(void)
{
  g_LEVEL_FC_SEED_COUNT = 0;
  g_LEVEL_FC_SEED_CACHE_MASK = 0;
  g_LEVEL_FC_SEED_ACTIVE = 0;
}


static
void
_level_set_block_art(u32 cache_, u32 damaged_tile_)
{
  u32 tile = (240U + cache_);

  assert((cache_ < 16U) && (damaged_tile_ < 256U));
  if(!g_TILE_PRESENT[g_TILE_SOURCE[damaged_tile_]])
    game_asset_panic(kLevelTable[sLevelIndex].tiles, "native block cache art");
  if(g_TILE_SOURCE[tile] != g_TILE_SOURCE[damaged_tile_])
    {
      _level_fc_seed_cache(cache_, g_TILE_SOURCE[tile]);
      if(g_PAINTER_ACTIVE && (g_PAINTER_CACHE_REFS[cache_] != 0U))
        _painter_demote();
      _level_stale_add_tile(tile);
    }
  g_TILE_SOURCE[tile] = g_TILE_SOURCE[damaged_tile_];
  if(tile != damaged_tile_)
    memcpy((gLevel.mask + (tile * 8U)), (gLevel.mask + (damaged_tile_ * 8U)), 8);
}

void
LevelNativeDamageBlock(u32 cache_, u32 damaged_tile_)
{
  _level_set_block_art(cache_, damaged_tile_);
}



void
LevelNativeCacheBlock(u32 cache_, u32 source_)
{
  assert((cache_ < 16U) && (source_ < 256U));
  g_BLOCK_SAVED_SOURCE[cache_] = g_TILE_SOURCE[source_];
  _level_set_block_art(cache_, source_);
}


void
LevelNativeReleaseBlock(u32 cache_, u32 source_)
{
  assert((cache_ < 16U) && (source_ < 256U));
  assert(g_TILE_PRESENT[g_BLOCK_SAVED_SOURCE[cache_]] != 0);
  // Saved identities survive release: the original overflow can leave an old claim.
  if(g_TILE_SOURCE[source_] != g_BLOCK_SAVED_SOURCE[cache_])
    {
      _painter_demote();
      _level_stale_add_tile(source_);
    }
  g_TILE_SOURCE[source_] = g_BLOCK_SAVED_SOURCE[cache_];
}


void
LevelNativeReplaceBlockTile(u32 cell_, u8 tile_)
{
  u8 *cell = &gLevel.grid[cell_ * 2U];

  if(g_TILE_SOURCE[*cell] != g_TILE_SOURCE[tile_])
    {
      _level_fc_seed_cell(cell_, g_TILE_SOURCE[*cell]);
      _painter_demote();
      _level_stale_add((s32)((cell_ % gLevel.lw) * TILE_SIZE),
                       (s32)((cell_ / gLevel.lw) * TILE_SIZE),
                       (s32)(((cell_ % gLevel.lw) + 1U) * TILE_SIZE),
                       (s32)(((cell_ / gLevel.lw) + 1U) * TILE_SIZE));
    }
  // Kept for the whole lease so a later re-admission needs no grid census.
  if(g_PAINTER_LEASE && (*cell != tile_))
    {
      if(*cell >= 240U)
        g_PAINTER_CACHE_REFS[*cell - 240U]--;
      if(tile_ >= 240U)
        g_PAINTER_CACHE_REFS[tile_ - 240U]++;
    }
  *cell = tile_;
}


static
u32
_level_u32(const u8 *bytes_)
{
  return (((u32)_level_u16(bytes_) << 16) | _level_u16(bytes_ + 2));
}


static
void
_level_nibble_require(NativeNibbleStatus status_, const char *operation_)
{
  if(status_ != NativeNibbleStatus_OK)
    game_asset_panic("Jazz/native-index", operation_);
}
static
u16 *
_level_native_history_words(void)
{
  if(g_NATIVE_PROTECTED_WORDS == NULL)
    g_NATIVE_PROTECTED_WORDS = GameNativeHistoryStorage();
  return g_NATIVE_PROTECTED_WORDS;
}


static
void
_level_park_native_history(void)
{
  _painter_demote();
  native_present_detach_hud();
  native_present_detach_group_table();
  g_HUD_OVERLAY.words.glyphs = NULL;
  g_HUD_PANEL_WORDS = NULL;
  g_NATIVE_SPRITE_GENERATION = 0;
  native_nibble_detach_sprite_cache(&g_NATIVE_SPRITE_CACHE);
  g_NATIVE_WORLD_GLYPHS = NULL;
  if(g_NATIVE_HISTORY_LIVE)
    {
      u32 band;

      native_history_capture(_level_native_history_words(), g_NATIVE_NIBBLE.shadow);
      if(g_NATIVE_NIBBLE.high != NULL)
        {
          for(band = 0; band < 3U; band++)
            memcpy((g_NATIVE_PROTECTED_HIGH + (band * NativeHistory_BAND_WORDS)),
                     (g_NATIVE_NIBBLE.high + 0x41a0U + (band * 0x3abcU)),
                     (NativeHistory_BAND_WORDS * sizeof(u16)));
        }
      native_nibble_deinit(&g_NATIVE_NIBBLE);
      g_NATIVE_HISTORY_LIVE = 0;
    }
}


static
void
_level_native_mode2(void)
{
  if(g_NATIVE_GRAPHICS_MODE != 2)
    {
      // Original7:3a2b clears all planes only on entry from another mode.
      native_history_clear(_level_native_history_words());
      memset(g_NATIVE_PROTECTED_HIGH, 0, sizeof(g_NATIVE_PROTECTED_HIGH));
      native_present_detach_hud();
      native_present_detach_group_table();
      g_HUD_OVERLAY.words.glyphs = NULL;
      g_HUD_PANEL_WORDS = NULL;
      g_NATIVE_SPRITE_GENERATION = 0;
      native_nibble_detach_sprite_cache(&g_NATIVE_SPRITE_CACHE);
      g_NATIVE_WORLD_GLYPHS = NULL;
      if(g_NATIVE_HISTORY_LIVE)
        native_nibble_deinit(&g_NATIVE_NIBBLE);
      g_NATIVE_HISTORY_LIVE = 0;
      g_NATIVE_GRAPHICS_MODE = 2;
    }
}


void
LevelNativeHistorySceneEnter(int state_)
{
  switch(state_)
    {
    case GS_PLANET:
      // The game dispatcher enters mode2 before loading the Planet. Its BIOS13
      // drawing is chained below physical4000; protected bands are untouched.
      _level_native_mode2();
      g_NATIVE_GRAPHICS_MODE = 1;
      g_NATIVE_PLANET_PENDING = 1;
      break;

    case GS_LEVEL:
      if(g_NATIVE_PLANET_PENDING)
        {
          // Original1:39fa calls7:3978 directly: configure, do not clear.
          g_NATIVE_GRAPHICS_MODE = 2;
        }
      else
        _level_native_mode2();
      break;

    case GS_BONUS:
      _level_native_mode2();
      g_NATIVE_PLANET_PENDING = 0;
      break;

    case GS_TITLE:
    case GS_MENU:
    case GS_EPISODE:
    case GS_DIFFICULTY:
    case GS_HISCORES:
    case GS_INSTRUCT:
    case GS_ORDER:
    case GS_NAMEENTRY:
    case GS_ENDSCREEN:
      // Actual full-menu entry after gameplay sets dirty1d50/1d51 and calls
      //7:3919; story/title entry also establishes mode1. Modals do neither.
      g_NATIVE_GRAPHICS_MODE = 1;
      g_NATIVE_PLANET_PENDING = 0;
      break;

    default:
      break;
    }
}


u16 *
LevelNativeHistoryBeginBonus(void)
{
  if(g_NATIVE_HISTORY_BOUND || g_NATIVE_BONUS_ACTIVE)
    game_asset_panic("Jazz/Bonus", "native history owner overlap");
  _level_native_mode2();
  _level_park_native_history();
  g_NATIVE_BONUS_ACTIVE = 1;
  return _level_native_history_words();
}


void
LevelNativeHistoryEndBonus(void)
{
  g_NATIVE_BONUS_ACTIVE = 0;
}


u16 *
LevelNativeHistoryBonusHigh(void)
{
  assert(g_NATIVE_BONUS_ACTIVE);
  return g_NATIVE_PROTECTED_HIGH;
}


void
LevelNativeBonusContextGet(NativeBonusContextView *view_)
{
  native_bonus_context_get(&g_NATIVE_BONUS_CONTEXT, view_);
}


void
LevelNativeBonusContextRetain(u8 grid_, u8 event_)
{
  native_bonus_context_retain(&g_NATIVE_BONUS_CONTEXT, grid_, event_);
}


void
LevelNativeBonusEpisodeCache(void)
{
  native_bonus_context_episode(&g_NATIVE_BONUS_CONTEXT);
}




int
LevelNativeNibbleActive(void)
{
  return g_NATIVE_HISTORY_BOUND;
}


u32
LevelModalScreenStorageCapacity(void)
{
  return (g_NATIVE_HISTORY_BOUND ? (LEVEL_ATLAS_CAPACITY_BYTES - g_NATIVE_ATLAS_USED) : 0);
}


void *
LevelBorrowModalScreenStorage(u32 bytes_)
{
  if(!g_NATIVE_HISTORY_BOUND)
    {
      _level_park_native_history();
      return NULL;
    }

  if(bytes_ > LevelModalScreenStorageCapacity())
    game_asset_panic("Jazz/modal", "native history atlas tail extent");
  return (g_LEVEL_ATLAS_OWNER + g_NATIVE_ATLAS_USED);
}


static
void
_level_flush_indexed(IndexedCelList *list_)
{
  if(list_->head != NULL)
    {
      native_present_forget_hud();
      list_->tail->ccb_Flags |= CCB_LAST;
      list_->tail->ccb_NextPtr = NULL;
      if(DrawCels(list_->bitmap, list_->head) < 0)
        game_asset_panic("Jazz/indexed-cel", "synchronous list draw");
    }
  list_->head = NULL;
  list_->tail = NULL;
  list_->count = 0;
}


void
LevelBeginIndexedList(IndexedCelList *list_, Item bitmap_)
{
  assert((list_ != NULL) && (g_INDEXED_LIST == NULL));
  assert(g_NATIVE_HISTORY_BOUND && (g_INDEXED_CCBS != NULL));
  memset(list_, 0, sizeof(*list_));
  list_->bitmap = bitmap_;
  g_INDEXED_LIST = list_;
}


void
LevelSetIndexedQueueFlags(IndexedCelList *list_, u32 flags_)
{
  assert((list_ != NULL) && (list_ == g_INDEXED_LIST));
  list_->queue_flags = (flags_ & 0x80U);
}


static
void
_level_publish_geometry(s32 world_x_, s32 world_y_, u32 width_, u32 height_,
                          u32 source_class_, u32 mode_, u32 flags_)
{
  NativeNibbleSubmission submission;

  if(!g_NATIVE_RECORDING)
    return;
  // Hardware foreground uses the current paint's geometry records.
  if(g_NATIVE_HW_RECORD && !g_LEVEL_HAS_FOREGROUND && !g_NATIVE_EFFECT_ACTIVE)
    return;
  submission.world_x_quads = (s16)((world_x_ - (s32)((u32)world_x_ & 3U)) / 4);
  submission.world_y = (s16)world_y_;
  submission.width_quads = (u8)(width_ / 4U);
  submission.height = (u8)height_;
  submission.queue_flags = (u8)flags_;
  submission.mode = (u8)mode_;
  submission.source_class = (u8)source_class_;
  _level_nibble_require(native_nibble_publish_record(&g_NATIVE_NIBBLE,
                                                     &g_NATIVE_RECORD_PAGES[g_NATIVE_RECORD_PAGE],
                                                     &submission),
                        "logical native piece record");
}


static
int
_level_is_sprite_member(const IndexedCelMember *member_)
{
  const IndexedCelBank *bank = EventSpriteBank();
  u32 address = (u32)member_->bytes;
  u32 base = (u32)bank->bytes;

  return ((bank->bytes != NULL) && (address >= base) &&
           ((address - base) < bank->size));
}


static
void
_level_publish_member(const IndexedCelMember *member_, s32 x_, s32 y_,
                       u32 mode_, u32 flags_)
{
  u32 source_class;
  u32 height;

  if(!g_NATIVE_RECORDING)
    return;
  if(g_NATIVE_FONT_QUEUE)
    {
      source_class = 3U;
      height = member_->height;
      mode_ = g_NATIVE_NIBBLE.phase;
    }
  else if(_level_is_sprite_member(member_))
    {
      source_class = ((member_->flags & IndexedCel_MEMBER_MASKED) ? 2U : 1U);
      height = ((member_->height - (source_class == 2U)) & 255U);
      mode_ = ((u32)(x_ + g_NATIVE_NIBBLE.camera_x) & 3U);
    }
  else
    return;
  _level_publish_geometry((x_ + g_NATIVE_NIBBLE.camera_x),
                            (y_ + g_NATIVE_NIBBLE.camera_y),
                            member_->width, height, source_class, mode_, flags_);
}

static
int
_level_try_stamp_sprite(const IndexedCelMember *member_, const NativeNibbleBlit *blit_)
{
  const IndexedCelBank *sprites;

  if((g_NATIVE_SPRITE_GENERATION == 0U) || !g_NATIVE_FRAME_PAINTING ||
     !g_NATIVE_HISTORY_BOUND || !g_NATIVE_HISTORY_LIVE || g_NATIVE_BONUS_ACTIVE ||
     (g_NATIVE_GRAPHICS_MODE != 2) || !g_NATIVE_RECORDING ||
     g_NATIVE_FONT_QUEUE || (g_NATIVE_QUEUE_PASS < 0))
    return 0;
  sprites = EventSpriteBank();
  return ((sprites->bytes != NULL) && (sprites->generation == g_NATIVE_SPRITE_GENERATION) &&
          (g_NATIVE_NIBBLE.page_origin == EventNativePageOrigin()) &&
          native_nibble_try_stamp_sprite(&g_NATIVE_NIBBLE, member_, blit_, &g_NATIVE_SPRITE_CACHE));
}


static
int
_level_try_stamp_world_glyph(const IndexedCelMember *member_, s32 x_, s32 y_,
                             u32 source_y_, u32 rows_, u32 repeat_x_, u32 material_,
                             u32 slot_)
{
  NativeNibbleBlit blit;

  if((g_NATIVE_WORLD_GLYPHS == NULL) || (slot_ >= HUD_TALLY_COUNT) ||
     !g_NATIVE_FRAME_PAINTING || !g_NATIVE_HISTORY_BOUND || !g_NATIVE_HISTORY_LIVE ||
     g_NATIVE_BONUS_ACTIVE || (g_NATIVE_GRAPHICS_MODE != 2) ||
     (g_NATIVE_NIBBLE.page_origin != EventNativePageOrigin()))
    return 0;
  // Record publication and water order are still owned by the painter.
  blit.x = x_;
  blit.y = y_;
  blit.source_x = 0;
  blit.source_y = source_y_;
  blit.width = member_->width;
  blit.rows = rows_;
  blit.repeat_x = repeat_x_;
  blit.material = material_;
  return native_nibble_try_stamp_world_glyph(&g_NATIVE_NIBBLE, member_, &blit,
                                              g_NATIVE_WORLD_GLYPHS + slot_);
}


static
void
_level_stamp_indexed(const IndexedCelMember *member_, s32 x_, s32 y_,
                      u32 source_y_, u32 rows_, u32 repeat_x_, u32 material_,
                      int prepared_source_)
{
  NativeNibbleBlit blit;
  s32 source_left;
  s32 first;
  s32 last;
  u32 mode;
  u32 old_width = g_NATIVE_NIBBLE.clip_width;
  u16 page = g_NATIVE_NIBBLE.page_origin;
  s32 camera_x = g_NATIVE_NIBBLE.camera_x;
  s32 camera_y = g_NATIVE_NIBBLE.camera_y;
  int sprite = _level_is_sprite_member(member_);
  int panel = ((y_ >= GAME_VIEW_H) && !g_NATIVE_FONT_QUEUE && !sprite);

  if(panel)
    {
      _level_nibble_require(native_nibble_begin(&g_NATIVE_NIBBLE, 0, 0, 0),
                             "physical HUD source origin");
      _level_nibble_require(native_nibble_set_width(&g_NATIVE_NIBBLE, 320),
                             "physical HUD visible columns");
    }
  if(sprite)
    {
      mode = ((u32)(x_ + camera_x) & 3U);
      source_left = (x_ + (s32)g_NATIVE_NIBBLE.phase - (s32)mode);
      first = ((source_left < 0) ? -source_left : 0);
      last = ((g_NATIVE_NIBBLE.phase == 0U) ? 320 : 324) - source_left;
      if(last > member_->width)
        last = member_->width;
      if((first < last) && (first < member_->width))
        {
          blit.x = (x_ + first);
          if((member_->flags & IndexedCel_MEMBER_MASKED) != 0U)
            blit.x -= (s32)mode;
          blit.y = y_;
          blit.source_x = (u32)first;
          blit.source_y = source_y_;
          blit.width = (u32)(last - first);
          blit.rows = rows_;
          blit.repeat_x = repeat_x_;
          blit.material = material_;
          // Source clipping precedes plain-plane phase spill into the next quad.
          _level_nibble_require(native_nibble_set_width(&g_NATIVE_NIBBLE, 336),
                                 "source-clipped sprite phase spill");
          if((prepared_source_ != 1) || !_level_try_stamp_sprite(member_, &blit))
            _level_nibble_require(native_nibble_stamp_member_crop(&g_NATIVE_NIBBLE,
                                                                  member_, &blit),
                                  "source-clipped full-index sprite");
        }
    }
  else if(panel || (prepared_source_ < LEVEL_PREPARED_WORLD_FIRST) ||
          !_level_try_stamp_world_glyph(member_, x_, y_, source_y_, rows_, repeat_x_, material_,
                                        (u32)(prepared_source_ - LEVEL_PREPARED_WORLD_FIRST)))
    _level_nibble_require(native_nibble_stamp_member(&g_NATIVE_NIBBLE, member_,
                                                     x_, (panel ? y_ - GAME_VIEW_H : y_),
                                                     source_y_, rows_, repeat_x_, material_),
                           "full-index member history");
  if(panel)
    _level_nibble_require(native_nibble_begin(&g_NATIVE_NIBBLE,
                                               page, camera_x, camera_y),
                           "restore native world source origin");
  _level_nibble_require(native_nibble_set_width(&g_NATIVE_NIBBLE, old_width),
                         "restore native raster extent");
}


// This owner alone admits typed output into the AllocMem-backed patch extent.
// Validate before reading the public live PLUT; invalid history retains the
// presenter's original HISTORY/error ordering without dereferencing a palette.
static
NativePresentStatus
_level_present_full_history(Err *graphics_error_, Item bitmap_, int try_owned_)
{
  u32 colors32[256];
  const u16 *palette;
  u32 index;

  if(graphics_error_ == NULL)
    return NativePresentStatus_ARG;
  *graphics_error_ = 0;
  if((g_NATIVE_NIBBLE.shadow == NULL) || (g_NATIVE_NIBBLE.high == NULL) ||
     (g_NATIVE_NIBBLE.scratch == NULL) || (g_NATIVE_NIBBLE.patch == NULL) ||
     (g_NATIVE_NIBBLE.palette == NULL) || (g_NATIVE_NIBBLE.seeded == 0) ||
     (g_NATIVE_NIBBLE.begun == 0) || (g_NATIVE_NIBBLE.history_only != 0) ||
     (g_NATIVE_NIBBLE.phase > 3U) || (g_NATIVE_HISTORY_BOUND == 0))
    return native_present_frame(&g_NATIVE_NIBBLE, graphics_error_, bitmap_, NULL);
  palette = LevelNativePaletteGroup(0);
  if(g_NATIVE_NIBBLE.palette != palette)
    return native_present_frame(&g_NATIVE_NIBBLE, graphics_error_, bitmap_, NULL);
  for(index = 0; index < 256U; index++)
    colors32[index] = palette[index];
  if(try_owned_ && native_present_owned_frame(&g_NATIVE_NIBBLE, bitmap_, colors32))
    return NativePresentStatus_OK;
  return native_present_frame(&g_NATIVE_NIBBLE, graphics_error_, bitmap_, colors32);
}



// Direct member callers use the same physical source authority as whole frames.
// In particular, cache aliases and discarded native quads cannot use baked CEL colors.
static
void
_level_present_history_rect(Item bitmap_, s32 x_, s32 y_, u32 width_, u32 rows_)
{
  s32 right = (x_ + (s32)width_);
  s32 bottom = (y_ + (s32)rows_);
  u32 stride;
  u32 chunk;
  CCB *cel;
  Err error;

  if(x_ < 0)
    x_ = 0;
  if(y_ < 0)
    y_ = 0;
  if(right > GAME_SCREEN_W)
    right = GAME_SCREEN_W;
  if(bottom > GAME_VIEW_H)
    bottom = GAME_VIEW_H;
  if((x_ >= right) || (y_ >= bottom))
    return;
  width_ = (u32)(right - x_);
  stride = ((width_ + 1U) & ~1U);
  if(stride < 4U)
    stride = 4;
  native_present_forget_hud();
  while(y_ < bottom)
    {
      chunk = (NativeNibble_PATCH_BYTES / (stride * 2U));
      if(chunk > (u32)(bottom - y_))
        chunk = (u32)(bottom - y_);
      _level_nibble_require(native_nibble_patch(&g_NATIVE_NIBBLE, &cel,
                                                x_, y_, width_, chunk),
                             "direct source-index member output");
      error = DrawCels(bitmap_, cel);
      if(error < 0)
        {
          kprintf("native direct source output SDK=%d\n", error);
          game_asset_panic("Jazz/native-index", "direct member CEL output");
        }
      y_ += (s32)chunk;
    }
}


#include "level_painter.inc"


static
void
_level_append_indexed(IndexedCelList *list_, const IndexedCelMember *member_,
                       s32 x_, s32 y_, u32 source_y_, u32 rows_,
                       u32 repeat_x_, u32 material_, int prepared_source_)
{
  IndexedCelLayer layer;
  CCB *cel;
  u32 n;
  u32 color;
  u16 *material = (u16 *)g_MATERIAL_PLUT_WORDS;
  const u16 *plut;
  u32 queue_flags;
  s32 band_first = ((g_NATIVE_WATER_BAND_TOP > y_) ? g_NATIVE_WATER_BAND_TOP : y_);
  s32 band_end = ((g_NATIVE_WATER_BAND_END < (y_ + (s32)rows_)) ?
                  g_NATIVE_WATER_BAND_END : (y_ + (s32)rows_));

  assert((list_ == g_INDEXED_LIST) && (member_ != NULL));
  assert((source_y_ <= member_->height) && (rows_ <= (member_->height - source_y_)));
  assert((repeat_x_ > 0U) && (repeat_x_ <= 336U));
  assert((material_ <= 15U) || (material_ == NativeNibbleMaterial_HURT));
  queue_flags = (list_->queue_flags & 0x80U);
  if((g_NATIVE_QUEUE_PASS >= 0) && (queue_flags != (u32)g_NATIVE_QUEUE_PASS))
    return;
  // Only the panel itself is retained HUD; queued messages draw in the view.
  if(g_NATIVE_HW_RECORD_HUD && font_hud_active() && !g_NATIVE_FONT_QUEUE)
    {
      if(native_hw_record_hud(&g_NATIVE_HW, member_, x_, y_, source_y_, rows_,
                              repeat_x_, material_))
        return;
      if(!g_PAINTER_ACTIVE)
        game_asset_panic("Jazz/hw-hud", "HUD CEL ordering or capacity");
      _painter_demote();
    }
  if(!g_NATIVE_FRAME_PAINTING)
    _painter_demote();
  if(g_PAINTER_ACTIVE && g_NATIVE_HW_RECORD)
    {
      u32 slot = g_NATIVE_RECORD_PAGES[g_NATIVE_RECORD_PAGE].count;

      _level_publish_member(member_, x_, y_, material_, queue_flags);
      // Painter-active members keep their complete original deferred write.
      // Non-painter paints stamp only the shoreline band below.
      if(!_painter_defer_sprite(member_, x_, y_, source_y_, rows_, repeat_x_, material_, slot))
        _painter_demote();
    }
  else
    _level_publish_member(member_, x_, y_, material_, queue_flags);
  // Ordinary hardware CELs already cover the previous surface row. Only the
  // committed row feeds the native water-mark repair below.
  if(g_NATIVE_HW_RECORD && !g_PAINTER_ACTIVE && !g_PAINTER_LEASE)
    {
      band_first = ((g_NATIVE_WATER_BAND_CURRENT > y_) ? g_NATIVE_WATER_BAND_CURRENT : y_);
      band_end = (((g_NATIVE_WATER_BAND_CURRENT + 1) < (y_ + (s32)rows_)) ?
                  (g_NATIVE_WATER_BAND_CURRENT + 1) : (y_ + (s32)rows_));
    }

  if(g_NATIVE_HW_RECORD && !g_PAINTER_ACTIVE && (band_first < band_end))
    _level_stamp_indexed(member_, x_, band_first,
                         (source_y_ + (u32)(band_first - y_)),
                         (u32)(band_end - band_first), repeat_x_, material_, 1);
  if(g_NATIVE_HW_RECORD)
    {
      if(g_NATIVE_FONT_QUEUE == LEVEL_FONT_QUEUE_PACKED_MESSAGE)
        return;
      if(!g_NATIVE_FONT_QUEUE && _level_is_sprite_member(member_))
        {
          if((member_->flags & IndexedCel_MEMBER_MASKED) != 0U)
            x_ -= (s32)((u32)(x_ + g_NATIVE_NIBBLE.camera_x) & 3U);
          if(!native_hw_record(&g_NATIVE_HW, member_, x_, y_, source_y_, rows_,
                               repeat_x_, material_, queue_flags))
            {
              if(!g_PAINTER_ACTIVE)
                game_asset_panic("Jazz/hw-world", "record capacity or sprite admission");
              _painter_demote();
            }
        }
      // Messages, pause text and tally glyphs keep their software position.
      else if(!native_hw_record_glyph(&g_NATIVE_HW, member_, x_, y_, source_y_, rows_,
                                      repeat_x_, material_))
        {
          if(!g_PAINTER_ACTIVE)
            game_asset_panic("Jazz/hw-world", "glyph command capacity or admission");
          _painter_demote();
        }
      return;
    }
  _level_stamp_indexed(member_, x_, y_, source_y_, rows_, repeat_x_, material_,
                        prepared_source_);
  if(g_NATIVE_FRAME_PAINTING || (rows_ == 0U))
    return;
  if(_level_is_sprite_member(member_))
    {
      if((member_->flags & IndexedCel_MEMBER_MASKED) != 0U)
        x_ -= (s32)((u32)(x_ + g_NATIVE_NIBBLE.camera_x) & 3U);
      _level_flush_indexed(list_);
      _level_present_history_rect(list_->bitmap, x_, y_,
                                    (member_->width * repeat_x_), rows_);
      return;
    }
  if(material_ != 0U)
    {
      _level_flush_indexed(list_);
      for(n = 0; n < 32U; n++)
        {
          color = material_;
          if((material_ == NativeNibbleMaterial_HURT) &&
             ((member_->flags & IndexedCel_MEMBER_MASKED) == 0U))
            color = (32U | (n & 15U));
          material[n] = LevelNativePaletteColor(color);
        }
    }
  for(n = 0; n < member_->layer_count; n++)
    {
      if(list_->count == LEVEL_INDEXED_CCBS)
        _level_flush_indexed(list_);
      _level_indexed_require(indexed_cel_layer(member_, &layer, n), "indexed layer view");
      plut = ((material_ == 0U) ? LevelNativePaletteGroup(layer.group) : material);
      cel = (g_INDEXED_CCBS + list_->count);
      _level_indexed_require(indexed_cel_clone(cel, &layer, plut, x_, y_),
                             "indexed source clone");
      if((source_y_ != 0U) || (rows_ != member_->height))
        _level_indexed_require(indexed_cel_crop(cel, &layer, source_y_, rows_),
                               "indexed source row crop");
      cel->ccb_HDX = ((s32)repeat_x_ * (1 << 20));
      if(list_->tail != NULL)
        list_->tail->ccb_NextPtr = cel;
      else
        list_->head = cel;
      list_->tail = cel;
      list_->count++;
    }
  if(material_ != 0U)
    _level_flush_indexed(list_);
}


void
LevelAppendIndexedMember(IndexedCelList *list_, const IndexedCelMember *member_,
                          s32 x_, s32 y_, u32 material_)
{
  _level_append_indexed(list_, member_, x_, y_, 0, member_->height, 1, material_, 0);
}


// Only the unleased world pass has a single committed water row. Even the
// nominal dry sentinel can intersect a queued sprite below the visible view.
static
int
_level_is_plain_sprite(const IndexedCelMember *member_, s32 y_, u32 material_)
{
  const IndexedCelBank *bank;
  u32 offset;

  if(!g_NATIVE_HW_RECORD || !g_NATIVE_FRAME_PAINTING || g_NATIVE_FONT_QUEUE ||
     g_PAINTER_ACTIVE || g_PAINTER_LEASE)
    return 0;
  if(g_NATIVE_HW.command_count >= g_NATIVE_HW.command_capacity)
    return 0;
  if(((u32)g_NATIVE_WATER_BAND_CURRENT - (u32)y_) < member_->height)
    return 0;
  if(g_NATIVE_HW_RECORD_HUD && font_hud_active())
    return 0;
  if(!g_NATIVE_HW.active || g_NATIVE_HW.unsupported ||
     (member_->layer_count == 0U) || (member_->layer_count > IndexedCel_GROUPS))
    return 0;
  if((material_ > LEVEL_MATERIAL_LAST) && (material_ != NativeNibbleMaterial_HURT))
    return 0;
  // Both logical classification and HW admission must use this same live bank.
  bank = EventSpriteBank();
  if((g_NATIVE_HW.sprite_bank != bank) || (bank->bytes == NULL) ||
     ((u32)member_->bytes < (u32)bank->bytes))
    return 0;
  offset = ((u32)member_->bytes - (u32)bank->bytes);
  return ((offset < bank->size) && (member_->size <= (bank->size - offset)));
}


static
int
_level_is_current_record_page(const NativeNibbleRecordPage *page_)
{
  const NativeNibble *state = &g_NATIVE_NIBBLE;

  if((state->shadow == NULL) || (state->scratch == NULL) || !state->seeded || !state->begun)
    return 0;
  if((state->page_origin < LEVEL_RECORD_FIRST) || (state->page_origin > LEVEL_RECORD_LAST) ||
     (page_ == NULL) || (page_->count >= NativeNibble_RECORD_CAPACITY))
    return 0;
  return ((page_->count == 0U) ||
          ((page_->origin == state->page_origin) && (page_->camera_y == state->camera_y)));
}


// With camera_x = 4q + phase the world quad loses q again after signed word
// narrowing. A logical right shift preserves the same low 16 bits even for
// negative pixels. The equivalent Y subtraction leaves just the low word of Y.
// Handle only empty and interior rectangles; clipping and errors stay generic.
static
int
_level_try_sprite_record(const IndexedCelMember *member_, s32 x_, s32 y_, u32 flags_)
{
  NativeNibbleRecordPage *page = &g_NATIVE_RECORD_PAGES[g_NATIVE_RECORD_PAGE];
  NativeNibbleRecord *record;
  u32 phase = g_NATIVE_NIBBLE.phase;
  u32 pixel = ((u32)x_ + phase);
  int masked = ((member_->flags & IndexedCel_MEMBER_MASKED) != 0U);
  s32 x = (s16)(pixel / LEVEL_QUAD_PIXELS);
  s32 y = (s16)y_;
  s32 width = (u8)(member_->width / LEVEL_QUAD_PIXELS);
  s32 height = (u8)(member_->height - masked);
  s32 right = (((GAME_SCREEN_W / LEVEL_QUAD_PIXELS) - 1) + (phase != 0U));
  int empty;

  if((phase != ((u32)g_NATIVE_NIBBLE.camera_x & LEVEL_PHASE_MASK)) ||
     !_level_is_current_record_page(page))
    return 0;
  if(!masked && ((pixel & LEVEL_PHASE_MASK) != 0U))
    width++;
  empty = ((y >= GAME_VIEW_H) || (x > right) || ((x + width) <= 0) ||
           ((y + height) <= 0) || (width == 0) || (height == 0));
  if(!empty && ((x < 0) || (y < 0) || ((x + width) > right) ||
                ((y + height) > GAME_VIEW_H) || (height > NativeNibble_RECORD_HEIGHT_MASK)))
    return 0;
  assert(page->count < NativeNibble_RECORD_CAPACITY);
  if(page->count == 0U)
    {
      page->origin = g_NATIVE_NIBBLE.page_origin;
      page->camera_y = (s16)g_NATIVE_NIBBLE.camera_y;
    }

  record = &page->records[page->count];
  record->destination = (empty ? 0U : (u16)((page->origin + (y * LEVEL_RECORD_STRIDE)) + x));
  record->width = (empty ? 0U : (u8)(width | NativeNibble_RECORD_VALID));
  record->height = (empty ? 0U : (u8)((u32)height | flags_));
  page->count++;
  return 1;
}


// Admission already proved a free command and a complete bank member. Fill
// every field, including the unused overlay fields, without a prior clear.
static
void
_level_record_plain_sprite(const IndexedCelMember *member_,
                           s32                     x_,
                           s32                     y_,
                           u32                     material_,
                           u32                     flags_)
{
  NativeHwCommand *command;

  assert(g_NATIVE_HW.command_count < g_NATIVE_HW.command_capacity);
  command = &g_NATIVE_HW.commands[g_NATIVE_HW.command_count++];
  memcpy(&command->member, member_, sizeof(*member_));
  command->x = x_;
  command->y = y_;
  command->source_y = 0U;
  command->rows = member_->height;
  command->repeat_x = 1U;
  command->material = material_;
  command->queue_flags = flags_;
  command->group = 0U;
  command->kind = NativeHw_COMMAND_SPRITE;
  command->op = 0U;
  command->reserved = 0U;
  command->words = NULL;
  command->coverage = NULL;
}


void
LevelAppendQueuedSprite(IndexedCelList *list_, u16 sprite_, s32 x_, s32 y_,
                         u32 flags_, u32 material_, int cull_to_view_)
{
  u32 mode;
  IndexedCelMember member;

  if(EventSpriteMember(sprite_, &member) != IndexedCelStatus_OK)
    return;
  if(cull_to_view_ && ((x_ < -(s32)member.width) || (x_ >= GAME_SCREEN_W) ||
                       (y_ < -(s32)member.height) || (y_ >= GAME_VIEW_H)))
    return;
  LevelSetIndexedQueueFlags(list_, flags_);
  assert((material_ <= LEVEL_MATERIAL_LAST) || (material_ == NativeNibbleMaterial_HURT));
  if((g_NATIVE_QUEUE_PASS >= 0) && (list_->queue_flags != (u32)g_NATIVE_QUEUE_PASS))
    return;
  if(_level_is_plain_sprite(&member, y_, material_))
    {
      if(g_NATIVE_RECORDING && (g_LEVEL_HAS_FOREGROUND || g_NATIVE_EFFECT_ACTIVE))
        {
          if(!_level_try_sprite_record(&member, x_, y_, list_->queue_flags))
            _level_publish_member(&member, x_, y_, material_, list_->queue_flags);
        }

      // The hardware rectangle uses the full source height and aligned masked
      // origin, independently of the logical record's validity and quad extent.
      if((member.flags & IndexedCel_MEMBER_MASKED) != 0U)
        {
          mode = (((u32)x_ + (u32)g_NATIVE_NIBBLE.camera_x) & LEVEL_PHASE_MASK);
          x_ = (s32)((u32)x_ - mode);
        }

      if((member.height == 0U) || (x_ >= GAME_SCREEN_W) || (x_ <= -(s32)member.width) ||
         (y_ >= GAME_VIEW_H) || (y_ <= -(s32)member.height))
        return;
      _level_record_plain_sprite(&member, x_, y_, material_, list_->queue_flags);
      return;
    }

  _level_append_indexed(list_, &member, x_, y_, 0, member.height, 1, material_, 1);
}


void
LevelAppendIndexedView(IndexedCelList *list_, const IndexedCelMember *member_,
                        s32 x_, s32 y_, u32 source_y_, u32 rows_, u32 width_)
{
  assert((member_ != NULL) && (member_->width != 0U) && (width_ != 0U));
  assert((width_ % member_->width) == 0U);
  _level_append_indexed(list_, member_, x_, y_, source_y_, rows_,
                         (width_ / member_->width), 0, 0);
}


void
LevelAppendWorldGlyph(IndexedCelList *list_, const IndexedCelMember *member_,
                      s32 x_, s32 y_, u32 glyph_)
{
  assert(glyph_ < HUD_TALLY_COUNT);
  _level_append_indexed(list_, member_, x_, y_, 0, member_->height, 1, 0,
                         ((int)glyph_ + LEVEL_PREPARED_WORLD_FIRST));
}


void
LevelEndIndexedList(IndexedCelList *list_)
{
  assert((list_ != NULL) && (list_ == g_INDEXED_LIST));
  _level_flush_indexed(list_);
  g_INDEXED_LIST = NULL;
}


void
LevelDrawIndexedMember(Item bitmap_, const IndexedCelMember *member_,
                        s32 x_, s32 y_, u32 material_)
{
  IndexedCelList list;

  LevelBeginIndexedList(&list, bitmap_);
  LevelAppendIndexedMember(&list, member_, x_, y_, material_);
  LevelEndIndexedList(&list);
}


// The optional decoded HUD words never borrow the modal CD blocks.
static
void
_level_index_hud_words(const IndexedCelBank *sprites_)
{
  u32 start = ((g_NATIVE_ATLAS_USED + 3U) & ~3U);
  u32 limit = (LEVEL_ATLAS_CAPACITY_BYTES - LEVEL_NATIVE_MODAL_BYTES);

  g_HUD_OVERLAY.words.glyphs = NULL;
  if((start > limit) || (HUD_OVERLAY_BYTES > (limit - start)) ||
     !font_decode_hud_overlays(&g_HUD_OVERLAY.words, (u16 *)(g_LEVEL_ATLAS_OWNER + start),
                                &g_NATIVE_NIBBLE, sprites_))
    return;
  g_HUD_OVERLAY.cache_owner = g_NATIVE_NIBBLE.cache_owner;
  g_HUD_OVERLAY.tile_generation = g_TILE_BANK.generation;
  g_HUD_OVERLAY.sprite_generation = sprites_->generation;
  g_NATIVE_ATLAS_USED = (start + HUD_OVERLAY_BYTES);
}


#define LEVEL_HUD_PANEL_VISIBLE_WORDS (GAME_SCREEN_W / 4U)
#define LEVEL_HUD_PANEL_PLANE_WORDS (HUD_PANEL_ROWS * LEVEL_HUD_PANEL_VISIBLE_WORDS)
#define LEVEL_HUD_PANEL_COPY_BYTES (2U * LEVEL_HUD_PANEL_PLANE_WORDS * sizeof(u16))

// The authored opaque panel is immutable. Reserve only its live prefix
// after the other atlas users, never taking the modal buffer's extent.
static
void
_level_index_hud_panel(void)
{
  u32 start = ((g_NATIVE_ATLAS_USED + 3U) & ~3U);
  u32 limit = (LEVEL_ATLAS_CAPACITY_BYTES - LEVEL_NATIVE_MODAL_BYTES);
  u16 *words;

  if((start > limit) || (LEVEL_HUD_PANEL_COPY_BYTES > (limit - start)))
    return;
  words = (u16 *)(g_LEVEL_ATLAS_OWNER + start);
  _level_indexed_require(font_panel_copy(words, (words + LEVEL_HUD_PANEL_PLANE_WORDS),
                                        LEVEL_HUD_PANEL_PLANE_WORDS,
                                        LEVEL_HUD_PANEL_VISIBLE_WORDS,
                                        LEVEL_HUD_PANEL_VISIBLE_WORDS),
                         "native PANEL decode into owned atlas tail");
  g_HUD_PANEL_WORDS = words;
  g_NATIVE_ATLAS_USED = (start + LEVEL_HUD_PANEL_COPY_BYTES);
}


// Optional atlas borrower; never takes the four modal CD blocks. Painter
// levels retain a larger exact raster working set; other routes keep 24 KiB.
static
void
_level_reserve_sprite_cache(const IndexedCelBank *sprites_)
{
  u32 start = ((g_NATIVE_ATLAS_USED + 15U) & ~15U);
  u32 limit = (LEVEL_ATLAS_CAPACITY_BYTES - LEVEL_NATIVE_MODAL_BYTES);
  u32 bytes;
  u32 cache_bytes = (g_NATIVE_EFFECT_ACTIVE ? NativeNibble_SPRITE_CACHE_BYTES : (24U * 1024U));

  if((g_NATIVE_SPRITE_GENERATION != sprites_->generation) || (start >= limit))
    return;
  bytes = (limit - start);
  if(bytes > cache_bytes)
    bytes = cache_bytes;
  native_nibble_bind_sprite_cache(&g_NATIVE_SPRITE_CACHE, sprites_,
                                  (g_LEVEL_ATLAS_OWNER + start), bytes);
  if(g_NATIVE_SPRITE_CACHE.bank != NULL)
    g_NATIVE_ATLAS_USED = (start + bytes);
}


// The optional Level-lifetime owner comes after the sprite raster cache and never
// consumes the modal minimum. GDB3 itself stays in the startup Font owner.
static
void
_level_reserve_world_glyphs(void)
{
  const IndexedCelBank *bank = font_world_glyph_bank();
  u32 start = ((g_NATIVE_ATLAS_USED + 3U) & ~3U);
  u32 limit = (LEVEL_ATLAS_CAPACITY_BYTES - LEVEL_NATIVE_MODAL_BYTES);
  u32 directory_bytes = (HUD_TALLY_COUNT * sizeof(NativeNibbleSpriteEntry));
  NativeNibbleSpriteEntry *entries;
  IndexedCelMember member;
  u8 *pool;
  u32 capacity;
  u32 used = 0;
  u32 slot;

  g_NATIVE_WORLD_GLYPHS = NULL;
  if(!native_nibble_admit_sprite_planes(&g_NATIVE_NIBBLE, bank) ||
     (start >= limit) || ((limit - start) <= directory_bytes))
    return;
  capacity = (limit - start);
  if(capacity > LEVEL_WORLD_GLYPH_BYTES)
    capacity = LEVEL_WORLD_GLYPH_BYTES;
  entries = (NativeNibbleSpriteEntry *)(g_LEVEL_ATLAS_OWNER + start);
  pool = ((u8 *)entries + directory_bytes);
  if(!native_nibble_terrain_strip_source_disjoint(&g_NATIVE_NIBBLE, entries, capacity))
    return;
  capacity -= directory_bytes;
  for(slot = 0; slot < HUD_TALLY_COUNT; slot++)
    {
      if((font_hud_member(&member, (HUD_NATIVE_TALLY_FIRST + slot)) != IndexedCelStatus_OK) ||
         !native_nibble_pack_member(entries + slot, &member, pool, capacity, &used))
        return;
    }
  g_NATIVE_ATLAS_USED = (start + directory_bytes + used);
  g_NATIVE_WORLD_GLYPHS = entries;
}

static void
_level_reserve_present_hud(void)
{
  u32 start = (g_NATIVE_ATLAS_USED + 3U) & ~3U;
  u32 limit = LEVEL_ATLAS_CAPACITY_BYTES - LEVEL_NATIVE_MODAL_BYTES;
  u32 used;
  if(start < limit)
    {
      used = native_present_bind_hud(&g_NATIVE_NIBBLE, g_HUD_PANEL_WORDS,
                                     g_LEVEL_ATLAS_OWNER + start, limit - start);
      if(used)
        g_NATIVE_ATLAS_USED = start + used;
    }
}


static void
_level_reserve_present_groups(void)
{
  u32 start = (g_NATIVE_ATLAS_USED + 3U) & ~3U;
  u32 limit = LEVEL_ATLAS_CAPACITY_BYTES - LEVEL_NATIVE_MODAL_BYTES;
  u32 used;
  if(start < limit)
    {
      used = native_present_bind_group_table(&g_NATIVE_NIBBLE,
                                             g_LEVEL_ATLAS_OWNER + start, limit - start);
      if(used)
        g_NATIVE_ATLAS_USED = start + used;
    }
}


static
void
_level_count_key_foreground(u32 *counts_, u32 cell_, u32 event_, u32 movement_)
{
  u32 first;
  u32 second = g_TILE_BANK.entry_count;

  if((event_ == 125U) || (movement_ == 37U))
    first = native_terrain_mixed_id(&g_TILE_BANK, g_TILE_SOURCE[gLevel.grid[cell_ * 2U]]);
  else if((event_ == 123U) && (movement_ != 38U))
    {
      first = native_terrain_mixed_id(&g_TILE_BANK, g_TILE_SOURCE[(u8)EventMultiA(123)]);
      second = native_terrain_mixed_id(&g_TILE_BANK, g_TILE_SOURCE[(u8)EventMultiB(123)]);
    }
  else
    return;

  if(first < g_TILE_BANK.entry_count)
    counts_[first]++;
  if((second != first) && (second < g_TILE_BANK.entry_count))
    counts_[second]++;
}


// DEST_AND8F (movement 40) and HIGHBIT_GATE (movement 45) foreground reads the
// destination index, which hardware frames never hold.
static
int
_level_has_destination_foreground(NativeHwForeground **foreground_)
{
  u32 cell;
  u32 cells = ((u32)gLevel.lw * (u32)gLevel.lh);
  int destination = 0;
  u32 counts[NativeTerrain_AUTHORED_SLOTS];

  assert(foreground_ != NULL);
  if(*foreground_ != NULL)
    memset(counts, 0, sizeof(counts));

  g_LEVEL_HAS_FOREGROUND = 0;
  g_LEVEL_DESTINATION_LEFT = (s32)gLevel.lw;
  g_LEVEL_DESTINATION_TOP = (s32)gLevel.lh;
  g_LEVEL_DESTINATION_RIGHT = -1;
  g_LEVEL_DESTINATION_BOTTOM = -1;
  g_LEVEL_DESTINATION_CLEAR_VALID = 0;
  g_LEVEL_DESTINATION_GROWS = ((g_NATIVE_EVENT_COUNT != 0U) &&
                               ((g_NATIVE_EVENT_RECORDS[5] == 40U) ||
                                (g_NATIVE_EVENT_RECORDS[5] == 45U)));
  for(cell = 0U; cell < cells; cell++)
    {
      u32 event = (gLevel.grid[(cell * 2U) + 1U] & 127U);
      u32 movement;

      if(event >= g_NATIVE_EVENT_COUNT)
        continue;
      movement = g_NATIVE_EVENT_RECORDS[(event * 16U) + 5U];
      if((event >= 123U) || (movement == 37U) || (movement == 38U) ||
         (movement == 40U) || (movement == 45U))
        g_LEVEL_HAS_FOREGROUND = 1;
      if((*foreground_ != NULL) &&
         ((event == 125U) || (movement == 37U) || ((event == 123U) && (movement != 38U))))
        _level_count_key_foreground(counts, cell, event, movement);
      if((movement == 40U) || (movement == 45U))
        {
          s32 x = (s32)(cell % gLevel.lw);
          s32 y = (s32)(cell / gLevel.lw);

          destination = 1;
          if(x < g_LEVEL_DESTINATION_LEFT)
            g_LEVEL_DESTINATION_LEFT = x;
          if(x > g_LEVEL_DESTINATION_RIGHT)
            g_LEVEL_DESTINATION_RIGHT = x;
          if(y < g_LEVEL_DESTINATION_TOP)
            g_LEVEL_DESTINATION_TOP = y;
          if(y > g_LEVEL_DESTINATION_BOTTOM)
            g_LEVEL_DESTINATION_BOTTOM = y;
        }
    }

  if((*foreground_ != NULL) &&
     !native_hw_prepare_foreground(*foreground_, &g_TILE_BANK, counts, EventSpriteBank()->generation))
    *foreground_ = NULL;
  return destination;
}


// Hardware RGB cannot evaluate destination-index foreground. Admit it only
// when the visible tile span, widened by two tiles, contains no such source.
static
int
_level_view_has_destination_foreground(s32 camera_x_, s32 camera_y_)
{
  s32 left = ((camera_x_ / NativeTile8_WIDTH) - 2);
  s32 top = ((camera_y_ / NativeTile8_HEIGHT) - 2);
  s32 right = (((camera_x_ + (GAME_SCREEN_W - 1)) / NativeTile8_WIDTH) + 2);
  s32 bottom = (((camera_y_ + (GAME_VIEW_H - 1)) / NativeTile8_HEIGHT) + 2);
  s32 x;
  s32 y;

  if(left < 0)
    left = 0;
  if(top < 0)
    top = 0;
  if((right < 0) || (bottom < 0) ||
     (left >= (s32)gLevel.lw) || (top >= (s32)gLevel.lh))
    return 0;
  if(right >= (s32)gLevel.lw)
    right = ((s32)gLevel.lw - 1);
  if(bottom >= (s32)gLevel.lh)
    bottom = ((s32)gLevel.lh - 1);
  // Live sources only shrink from the authored set between life resets.
  if(!g_LEVEL_DESTINATION_GROWS)
    {
      if((right < g_LEVEL_DESTINATION_LEFT) || (left > g_LEVEL_DESTINATION_RIGHT) ||
         (bottom < g_LEVEL_DESTINATION_TOP) || (top > g_LEVEL_DESTINATION_BOTTOM))
        return 0;
      if(g_LEVEL_DESTINATION_CLEAR_VALID &&
         (g_LEVEL_DESTINATION_CLEAR[0] == left) && (g_LEVEL_DESTINATION_CLEAR[1] == top) &&
         (g_LEVEL_DESTINATION_CLEAR[2] == right) && (g_LEVEL_DESTINATION_CLEAR[3] == bottom))
        return 0;
    }

  for(y = top; y <= bottom; y++)
    for(x = left; x <= right; x++)
      {
        u32 cell = (((u32)y * (u32)gLevel.lw) + (u32)x);
        u32 event = (gLevel.grid[(cell * 2U) + 1U] & 127U);
        u32 movement;

        if(event >= g_NATIVE_EVENT_COUNT)
          continue;
        movement = g_NATIVE_EVENT_RECORDS[(event * 16U) + 5U];
        if((movement == 40U) || (movement == 45U))
          return 1;
      }
  g_LEVEL_DESTINATION_CLEAR[0] = left;
  g_LEVEL_DESTINATION_CLEAR[1] = top;
  g_LEVEL_DESTINATION_CLEAR[2] = right;
  g_LEVEL_DESTINATION_CLEAR[3] = bottom;
  g_LEVEL_DESTINATION_CLEAR_VALID = 1;
  return 0;
}


enum
  {
    LEVEL_TILE_ORDINARY = 1,
    LEVEL_TILE_HAZARD = 2
  };


// Return -1 when the reachable set cannot stay resident. The caller can
// then retain the rolling cache without changing hardware admission.
static
int
_level_preflight_tiles(int selective_)
{
  NativeTile8 *cache = &g_NATIVE_HW.tiles;
  u8 variants[256];
  u32 slot;

  if(selective_)
    {
      const u8 *cell = gLevel.grid;
      const u8 *end = (cell + ((gLevel.lw * gLevel.lh) * 2U));

      memset(variants, 0, sizeof(variants));
      for(; cell != end; cell += 2)
        variants[g_TILE_SOURCE[cell[0]]] |= ((cell[1] & 128U) ?
                                             LEVEL_TILE_HAZARD : LEVEL_TILE_ORDINARY);
    }

  // Every authored tile still has to fit one cache slot. In a large arena
  // keep the variants this map actually draws, not unused atlas art.
  for(slot = 0U; slot < 256U; slot++)
    {
      NativeTerrainTile raster;
      NativeTile8Status status;

      if(!g_TILE_PRESENT[slot] ||
         !native_terrain_get(&g_TILE_BANK, slot, &raster) ||
         (raster.words == NULL))
        continue;
      if(selective_)
        {
          int ordinary = ((variants[slot] & LEVEL_TILE_ORDINARY) ||
                          ((variants[slot] & LEVEL_TILE_HAZARD) &&
                           (raster.coverage == NULL)));

          status = native_tile8_preflight(cache, &raster, g_TILE_BANK.generation, 0, ordinary);
        }
      else
        status = native_tile8_preflight(cache, &raster, g_TILE_BANK.generation, 0, 0);
      if(status == NativeTile8Status_ABSENT)
        return -1;
      if(status != NativeTile8Status_OK)
        return 0;
    }

  if(selective_)
    for(slot = 0U; slot < 256U; slot++)
      if((variants[slot] & LEVEL_TILE_HAZARD) != 0U)
        {
          NativeTerrainTile raster;

          if(native_terrain_get(&g_TILE_BANK, slot, &raster) &&
             (raster.coverage != NULL) &&
             (native_tile8_preflight(cache, &raster, g_TILE_BANK.generation, 1, 1) !=
              NativeTile8Status_OK))
            return -1;
        }
  return 1;
}


static
int
_level_warm_tile(NativeTile8 *cache_, u8 *seen_, const u8 *cell_)
{
  u32 slot = g_TILE_SOURCE[cell_[0]];
  u32 variant = ((cell_[1] & 128U) ? LEVEL_TILE_HAZARD : LEVEL_TILE_ORDINARY);
  NativeTerrainTile raster;

  if((seen_[slot] & variant) != 0U)
    return 1;
  seen_[slot] |= variant;
  if(!native_terrain_get(&g_TILE_BANK, slot, &raster) || (raster.words == NULL))
    return 1;
  // Opaque art has the same encoding on either side of a hazard.
  return (native_tile8_preflight(cache_,
                                 &raster,
                                 g_TILE_BANK.generation,
                                 ((variant == LEVEL_TILE_HAZARD) && (raster.coverage != NULL)),
                                 1) != NativeTile8Status_ABSENT);
}


// When the whole level does not fit, prepare the current view and nearby
// camera approaches first. Target half the arena, leaving room for new art.
static
void
_level_warm_terrain(void)
{
  NativeTile8 *cache = &g_NATIVE_HW.tiles;
  u32 budget = ((cache->bytes - NativeTile8_SLOT_BYTES) / 2U);
  u8 seen[256];
  s32 left = (sCamX / TILE_SIZE);
  s32 top = (sCamY / TILE_SIZE);
  s32 right = ((sCamX + (GAME_SCREEN_W - 1)) / TILE_SIZE);
  s32 bottom = ((sCamY + (GAME_VIEW_H - 1)) / TILE_SIZE);
  s32 last_radius = (left > top) ? left : top;
  s32 x_remaining = ((gLevel.lw - 1) - right);
  s32 y_remaining = ((gLevel.lh - 1) - bottom);
  s32 radius;

  if(x_remaining > last_radius)
    last_radius = x_remaining;
  if(y_remaining > last_radius)
    last_radius = y_remaining;

  memset(seen, 0, sizeof(seen));
  for(radius = 0; radius <= last_radius; radius++)
    {
      s32 x0 = (left - radius);
      s32 x1 = (right + radius);
      s32 y0 = (top - radius);
      s32 y1 = (bottom + radius);
      s32 x_limit = (x1 < gLevel.lw) ? x1 : (gLevel.lw - 1);
      s32 y_limit = (y1 < gLevel.lh) ? y1 : (gLevel.lh - 1);
      s32 y;

      for(y = ((y0 < 0) ? 0 : y0); y <= y_limit; y++)
        {
          // Interior rows add only their two new edge cells.
          int span = ((radius == 0) || (y == y0) || (y == y1));
          s32 stride = span ? 1 : (x1 - x0);
          s32 x = (x0 < 0) ? (span ? 0 : x1) : x0;

          for(; x <= x_limit; x += stride)
            {
              const u8 *cell;

              cell = gLevel.grid + (((y * gLevel.lw) + x) * 2);
              if((cache->arena_used >= budget) || !_level_warm_tile(cache, seen, cell))
                return;
            }
        }
    }
}


// Borrow the atlas below limit_. A complete_ request succeeds only when all of
// the level's art stays resident, and otherwise leaves the atlas unchanged.
static void
_level_reserve_hardware(u32 limit_, int complete_)
{
  const IndexedCelBank *sprites = EventSpriteBank();
  u32 start = (g_NATIVE_ATLAS_USED + 15U) & ~15U;
  u32 limit = limit_;
  u32 tile_bytes;
  u32 command_count = (g_LEVEL_DESTINATION_FOREGROUND ?
                       NativeHw_COMPACT_COMMANDS : NativeHw_MAX_COMMANDS);
  u32 command_bytes = (sizeof(NativeHwCommand) * command_count);
  u32 overhead;
  u32 commands_at;
  u32 actor_cels_at;
  u32 actor_cel_bytes = (LEVEL_INDEXED_CCBS * sizeof(CCB));
  u32 need;
  u32 used;

  g_NATIVE_HW_READY = 0;
  if((sprites->bytes == NULL) ||
     (g_TILE_BANK.bytes == NULL) || (g_INDEXED_CCBS == NULL) || (start >= limit))
    {
      return;
    }
  overhead = command_bytes + actor_cel_bytes + 8U;
  if((limit - start) <= overhead)
    {
      return;
    }
  tile_bytes = ((limit - start) - overhead) & ~15U;
  if(tile_bytes > (u32)NativeTile8_MAX_STORAGE_BYTES)
    tile_bytes = (u32)NativeTile8_MAX_STORAGE_BYTES;
  if(tile_bytes < (u32)NativeTile8_STORAGE_BYTES)
    {
      return;
    }
  commands_at = (start + tile_bytes + 3U) & ~3U;
  actor_cels_at = (commands_at + command_bytes + 3U) & ~3U;
  need = (actor_cels_at - start) + actor_cel_bytes;
  if(need > (limit - start))
    return;
  used = native_hw_bind(&g_NATIVE_HW,
                        g_LEVEL_ATLAS_OWNER + start, tile_bytes,
                        sprites,
                        (NativeHwCommand *)(g_LEVEL_ATLAS_OWNER + commands_at),
                        command_count,
                        g_INDEXED_CCBS, LEVEL_INDEXED_CCBS,
                        (CCB *)(g_LEVEL_ATLAS_OWNER + actor_cels_at),
                        LEVEL_INDEXED_CCBS);
  if((used != 0U) && (g_PAIR_SURFACE != NULL))
    {
      int ready;

      native_hw_scratch(&g_NATIVE_HW, g_PAIR_SURFACE);
      ready = _level_preflight_tiles(1);
      if(complete_ && (ready <= 0))
        return;
      g_NATIVE_ATLAS_USED = actor_cels_at + actor_cel_bytes;
      if(ready < 0)
        {
          native_tile8_invalidate(&g_NATIVE_HW.tiles);
          ready = _level_preflight_tiles(0);
          if(ready > 0)
            _level_warm_terrain();
        }
      g_NATIVE_HW_READY = (ready > 0);
    }
}


// The interior-reuse cache is only a speedup. It borrows what every other
// atlas user left free, so nothing can share its bytes.
static
void
_level_reserve_reuse(void)
{
  u32 start = ((g_NATIVE_ATLAS_USED + 3U) & ~3U);
  u32 limit = (LEVEL_ATLAS_CAPACITY_BYTES - LEVEL_NATIVE_MODAL_BYTES);

  g_NATIVE_REUSE_OWNER = NULL;
  if((start > limit) || ((u32)NativeNibble_REUSE_BYTES > (limit - start)))
    return;
  g_NATIVE_REUSE_OWNER = (u16 *)(g_LEVEL_ATLAS_OWNER + start);
  _level_nibble_require(native_nibble_bind_reuse(&g_NATIVE_NIBBLE, g_NATIVE_REUSE_OWNER),
                        "interior-reuse cache owner admission");
  g_NATIVE_ATLAS_USED = (start + (u32)NativeNibble_REUSE_BYTES);
}


// Retired NIB/HIX/receipts are replaced by atlas-tail HIGH4 and clone CCBs.
// LOW4 and scratch retain the existing140288-byte inactive screen front.
static
void
_level_load_native_history(void)
{
  void *storage;
  u16 *high;
  unsigned long atlas = (unsigned long)g_LEVEL_ATLAS_OWNER;
  unsigned long low;
  u32 required;
  u32 records_offset;
  u32 boss_offset;
  u32 band;
  const IndexedCelBank *sprites;
  IndexedCelMember cache_owner;
  int painter;
  NativeHwForeground *foreground;

  LevelNativeHistorySceneEnter(GS_LEVEL);
  if(g_PAIR_SURFACE == NULL)
    {
      // Reacquire the presentation-released block before HIGH4 can split it.
      g_PAIR_SURFACE = (u32 *)AllocMem(NativeHw_SCRATCH_BYTES, MEMTYPE_VRAM);
      if(g_PAIR_SURFACE != NULL)
        memset(g_PAIR_SURFACE, 0, NativeHw_SCRATCH_BYTES);
    }
  if(g_NATIVE_HIGH_OWNER != NULL)
    {
      FreeMem(g_NATIVE_HIGH_OWNER, NativeNibble_HIGH_BYTES);
      g_NATIVE_HIGH_OWNER = NULL;
    }
  // g_NATIVE_REUSE_OWNER points into the atlas; it is never freed on its own.
  // Native painter levels keep HIGH4 in the atlas. Others, water included,
  // use VRAM when it is free, leaving the atlas for the hardware tile cache.
  if(!EventHasNativePainter())
    g_NATIVE_HIGH_OWNER = (u16 *)AllocMem(NativeNibble_HIGH_BYTES, MEMTYPE_VRAM);
  storage = GameBorrowScreenStorage(NativeNibble_STORAGE_BYTES);
  _level_nibble_require(native_nibble_init(&g_NATIVE_NIBBLE, storage,
                                           NativeNibble_STORAGE_BYTES),
                         "native LOW4 and shared scratch owner");
  g_NATIVE_ATLAS_USED = ((g_NATIVE_ATLAS_USED + 3U) & ~3U);
  if(g_NATIVE_HIGH_OWNER != NULL)
    {
      g_INDEXED_CCBS = (CCB *)(g_LEVEL_ATLAS_OWNER +
                               ((g_NATIVE_ATLAS_USED + 15U) & ~15U));
      records_offset = ((((u32)g_INDEXED_CCBS - (u32)g_LEVEL_ATLAS_OWNER) +
                         (LEVEL_INDEXED_CCBS * sizeof(CCB)) + 15U) & ~15U);
      high = g_NATIVE_HIGH_OWNER;
    }
  else
    {
      high = (u16 *)(g_LEVEL_ATLAS_OWNER + g_NATIVE_ATLAS_USED);
      g_INDEXED_CCBS = (CCB *)(g_LEVEL_ATLAS_OWNER + g_NATIVE_ATLAS_USED +
                               NativeNibble_HIGH_BYTES);
      records_offset = ((g_NATIVE_ATLAS_USED + NativeNibble_HIGH_BYTES +
                         (LEVEL_INDEXED_CCBS * sizeof(CCB)) + 15U) & ~15U);
    }
  boss_offset = (records_offset + NativeNibble_RECORD_OWNER_BYTES);
  required = (boss_offset + BossNativeDrawStorageBytes());
  if((required > LEVEL_ATLAS_CAPACITY_BYTES) ||
     (LEVEL_NATIVE_MODAL_BYTES > (LEVEL_ATLAS_CAPACITY_BYTES - required)))
    game_asset_panic("Jazz/indexed-cel", "HIGH4 clone dirty boss and modal owner bounds");
  low = (unsigned long)storage;
  if((g_TILE_BANK.bytes != g_LEVEL_ATLAS_OWNER) || (g_TILE_BANK.generation == 0U) ||
     (g_TILE_BANK.size > g_NATIVE_ATLAS_USED) ||
     ((low < atlas) ? ((atlas - low) < NativeNibble_STORAGE_BYTES) :
                      ((low - atlas) < LEVEL_ATLAS_CAPACITY_BYTES)))
    game_asset_panic("Jazz/terrain", "PTB1 and native history owner bounds");
  g_NATIVE_RECORD_PAGES = (NativeNibbleRecordPage *)(g_LEVEL_ATLAS_OWNER + records_offset);
  g_NATIVE_BOSS_DRAW_OWNER = (g_LEVEL_ATLAS_OWNER + boss_offset);
  memset(g_NATIVE_RECORD_PAGES, 0, NativeNibble_RECORD_OWNER_BYTES);
  g_NATIVE_ATLAS_USED = required;
  _level_nibble_require(native_nibble_bind(&g_NATIVE_NIBBLE, high,
                                           NativeNibble_HIGH_BYTES,
                                           LevelNativePaletteGroup(0)),
                         "HIGH4 and live palette owner admission");
  _level_nibble_require(native_nibble_reset(&g_NATIVE_NIBBLE, 0),
                         "native physical history reconstruction");
  native_history_restore(g_NATIVE_NIBBLE.shadow, _level_native_history_words());
  for(band = 0; band < 3U; band++)
    memcpy((high + 0x41a0U + (band * 0x3abcU)),
             (g_NATIVE_PROTECTED_HIGH + (band * NativeHistory_BAND_WORDS)),
             (NativeHistory_BAND_WORDS * sizeof(u16)));
  sprites = EventSpriteBank();
  if(sprites->cache_owner != IndexedCel_NO_CACHE_OWNER)
    {
      _level_indexed_require(EventSpriteMember((u16)sprites->cache_owner, &cache_owner),
                             "first native masked cache owner");
      _level_nibble_require(native_nibble_bind_cache_owner(&g_NATIVE_NIBBLE, &cache_owner),
                             "first cached quartet physical alias");
    }
  if(native_nibble_admit_sprite_planes(&g_NATIVE_NIBBLE, sprites))
    g_NATIVE_SPRITE_GENERATION = sprites->generation;
  g_INDEXED_LIST = NULL;
  g_NATIVE_HISTORY_LIVE = 1;
  g_NATIVE_HISTORY_BOUND = 1;
  g_NATIVE_HW_LAST = 0;
  g_NATIVE_HW_SOFTWARE = 0;
  g_NATIVE_EFFECT_ACTIVE = EventHasNativePainter();
  g_NATIVE_PHYSICAL_PRESENTATION_DIRTY = 0;
  g_NATIVE_FRAME_PAINTING = 0;
  g_NATIVE_RECORDING = 0;
  g_NATIVE_FONT_QUEUE = 0;
  g_NATIVE_QUEUE_PASS = -1;
  g_NATIVE_RECORD_PAGE = (EventNativeAccelerationGate() ? 1U : 0U);
  g_NATIVE_LAST_PAINT_TICK = EventNativeTick();
  // Painter levels require exact indexed history. Destination-foreground
  // maps retain software owners so the camera can switch to that history.
  g_NATIVE_HW_READY = 0;
  foreground = (NativeHwForeground *)EventBorrowForegroundTail(sizeof(*foreground));
  g_LEVEL_DESTINATION_FOREGROUND = _level_has_destination_foreground(&foreground);
  painter = (g_NATIVE_EFFECT_ACTIVE && !gLevel.hasWater && (gLevel.paletteEffect == 2U) &&
             !g_LEVEL_DESTINATION_FOREGROUND && (GameGetDetail() == 0) &&
             ((gGame.sc.sc_DisplayType == DI_TYPE_NTSC) ||
              (gGame.sc.sc_DisplayType == DI_TYPE_PAL1)));
  if(!g_NATIVE_EFFECT_ACTIVE || painter)
    {
      u32 limit = (LEVEL_ATLAS_CAPACITY_BYTES - LEVEL_NATIVE_MODAL_BYTES);

      // Prefer a tile cache that leaves room for the interior-reuse cache.
      _level_reserve_hardware((limit - (u32)NativeNibble_REUSE_BYTES), 1);
      if(!g_NATIVE_HW_READY)
        _level_reserve_hardware(limit, 0);
    }
  if(g_NATIVE_HW_READY && (foreground != NULL))
    native_hw_set_foreground(&g_NATIVE_HW, foreground, &g_TILE_BANK);
  _painter_reset(painter && g_NATIVE_HW_READY);
  if(g_PAINTER_ACTIVE)
    {
      u32 cell;
      u32 end = ((u32)gLevel.lw * gLevel.lh) * 2U;

      memset(g_PAINTER_CACHE_REFS, 0, sizeof(g_PAINTER_CACHE_REFS));
      for(cell = 0U; cell < end; cell += 2U)
        if(gLevel.grid[cell] >= 240U)
          g_PAINTER_CACHE_REFS[gLevel.grid[cell] - 240U]++;
    }
  if(!g_NATIVE_HW_READY || g_LEVEL_DESTINATION_FOREGROUND || g_PAINTER_LEASE)
    {
      _level_index_hud_words(sprites);
      _level_index_hud_panel();
      _level_reserve_sprite_cache(sprites);
      _level_reserve_world_glyphs();
      _level_reserve_present_hud();
      _level_reserve_present_groups();
    }
  _level_reserve_reuse();
}


void *
LevelBorrowNativeBossDrawStorage(u32 bytes_)
{
  if(!g_NATIVE_HISTORY_BOUND || g_NATIVE_BONUS_ACTIVE ||
     (g_NATIVE_BOSS_DRAW_OWNER == NULL) ||
     (bytes_ != BossNativeDrawStorageBytes()) ||
     (((u32)g_NATIVE_BOSS_DRAW_OWNER & 15U) != 0U))
    game_asset_panic("Jazz/boss", "designated native draw storage lifetime or extent");
  return g_NATIVE_BOSS_DRAW_OWNER;
}


void
LevelForgetHardwareHud(void)
{
  native_hw_forget_hud(&g_NATIVE_HW);
}


void
LevelRestoreNativeModalHistory(void)
{
  u16 selected;
  u16 background;

  if(!g_NATIVE_HISTORY_BOUND || g_NATIVE_BONUS_ACTIVE)
    game_asset_panic("Jazz/modal", "native close history lifetime");
  _painter_demote();
  selected = EventNativePageOrigin();
  background = (u16)(selected -
                       (EventNativeAccelerationGate() ? 0x3ABCU : 0U));
  _level_nibble_require(native_nibble_restore_modal(&g_NATIVE_NIBBLE,
                                                    background, selected),
                         "ordered native modal close copies");
  // Closing over page1, the final fold copy stores P0's first view word into
  // that word's own R source. Keep the painter out until its quad redraws.
  if(g_PAINTER_LEASE && (selected != background))
    _level_stale_add((g_NATIVE_LAST_CAMERA_X - (s32)((u32)g_NATIVE_LAST_CAMERA_X & 3U)),
                     g_NATIVE_LAST_CAMERA_Y,
                     ((g_NATIVE_LAST_CAMERA_X - (s32)((u32)g_NATIVE_LAST_CAMERA_X & 3U)) + 4),
                     (g_NATIVE_LAST_CAMERA_Y + 1));
  g_NATIVE_PHYSICAL_PRESENTATION_DIRTY = 1;
}


static
void
_level_seed_hud_member(u32 member_, u32 address_, u32 stride_, u32 rows_)
{
  IndexedCelMember member;
  IndexedCelLayer layer;
  IndexedCelRow row;
  IndexedCelPacket packet;
  u32 n;
  u32 y;
  u32 x;
  u32 offset;
  u32 column;
  u32 target;
  u32 shift;
  u32 mask;
  u32 index;

  _level_indexed_require(font_hud_member(&member, member_), "physical HUD member");
  if(rows_ > member.height)
    game_asset_panic("Jazz/hud.bin", "physical HUD row extent");
  for(y = 0; y < rows_; y++)
    {
      for(x = 0; x < ((u32)member.width + 3U) / 4U; x++)
        {
          target = (u16)(address_ + (y * stride_) + x);
          g_NATIVE_NIBBLE.shadow[target] = 0;
          if(target < NativeNibble_HIGH_WORDS)
            g_NATIVE_NIBBLE.high[target] = 0;
        }
    }
  for(n = 0; n < member.layer_count; n++)
    {
      _level_indexed_require(indexed_cel_layer(&member, &layer, n), "physical HUD layer");
      offset = 0;
      for(y = 0; y < rows_; y++)
        {
          _level_indexed_require(indexed_cel_row_init(&row, layer.pdat + offset,
                                                      layer.pdat_bytes - offset, member.width),
                                 "physical HUD packed row");
          offset += row.row_bytes;
          while(row.column < row.width)
            {
              column = row.column;
              _level_indexed_require(indexed_cel_packet_next(&row, &packet),
                                     "physical HUD packet");
              if((packet.kind == IndexedCel_PACKET_EOL) ||
                 (packet.kind == IndexedCel_PACKET_SKIP))
                continue;
              for(x = 0; x < packet.count; x++)
                {
                  index = ((layer.group * 32U) + indexed_cel_packet_value(&packet, x));
                  target = (u16)(address_ + (y * stride_) + ((column + x) >> 2));
                  shift = (((column + x) & 3U) * 4U);
                  mask = (15U << shift);
                  g_NATIVE_NIBBLE.shadow[target] =
                    (u16)((g_NATIVE_NIBBLE.shadow[target] & ~mask) | ((index & 15U) << shift));
                  if(target < NativeNibble_HIGH_WORDS)
                    g_NATIVE_NIBBLE.high[target] =
                      (u16)((g_NATIVE_NIBBLE.high[target] & ~mask) | ((index >> 4) << shift));
                }
            }
        }
    }
}


static
void
_level_seed_native_hud(void)
{
  u32 column;
  u32 glyph;

  // QPN3 owns every opaque source index, including black0 and pitch320 spill.
  // Seed all84 quads before the original special-word/terminal overrides below.
  _level_indexed_require(font_panel_copy(g_NATIVE_NIBBLE.shadow,
                                        g_NATIVE_NIBBLE.high,
                                        NativeNibble_HIGH_WORDS,
                                        HUD_PANEL_WORDS,
                                        HUD_PANEL_WORDS),
                         "native QPN3 physical PANEL seed");
  g_NATIVE_NIBBLE.shadow[0x50] = 0x2222;
  g_NATIVE_NIBBLE.shadow[0x51] = 0xffff;
  g_NATIVE_NIBBLE.shadow[0x52] = 0;
  g_NATIVE_NIBBLE.shadow[0x53] = 0;
  g_NATIVE_NIBBLE.shadow[0xa4] = 0;
  g_NATIVE_NIBBLE.high[0x50] = 0;
  g_NATIVE_NIBBLE.high[0x51] = 0x1111;
  g_NATIVE_NIBBLE.high[0x52] = 0x2222;
  g_NATIVE_NIBBLE.high[0x53] = 0x3333;
  g_NATIVE_NIBBLE.high[0xa4] = 0x8888;
  for(column = 0xa80; column < 0xad4; column++)
    {
      g_NATIVE_NIBBLE.shadow[column] = 0xffff;
      g_NATIVE_NIBBLE.high[column] = 0x1111;
    }
  for(glyph = 0; glyph < HUD_NATIVE_CACHE_TEXT_COUNT; glyph++)
    _level_seed_hud_member((HUD_NATIVE_CACHE_TEXT_FIRST + glyph),
                            (0xfcbf + (glyph * 16)), 2, 8);
  for(glyph = 0; glyph < 12U; glyph++)
    _level_seed_hud_member((glyph + 1), (0xff3f + (glyph * 16)), 2, 7);
}


void
LevelDrawNative42(Item bitmap_, u16 sprite_, s32 world_left_, s32 queue_y_,
                  s32 camera_x_, s32 camera_y_, u32 queue_flags_)
{
  NativeNibbleEffect effect;
  IndexedCelMember member;
  IndexedCelStatus status;
  CCB *cel;
  u32 source_class = 0;
  u32 width = 0;

  if((g_NATIVE_QUEUE_PASS >= 0) &&
     ((queue_flags_ & 0x80U) != (u32)g_NATIVE_QUEUE_PASS))
    return;
  assert(g_NATIVE_HISTORY_BOUND && g_NATIVE_EFFECT_ACTIVE && (g_INDEXED_LIST == NULL));
  status = EventSpriteMember(sprite_, &member);
  if(status == IndexedCelStatus_OK)
    {
      source_class = ((member.flags & IndexedCel_MEMBER_MASKED) ? 2U : 1U);
      width = member.width;
    }
  else if(status != IndexedCelStatus_ABSENT)
    _level_indexed_require(status, "native42 original SPRi geometry");
  // F9 and FA have identical04bc geometry; their0811 raster is frame-independent.
  _level_publish_geometry(world_left_, queue_y_, width, EventSpriteHeight(sprite_),
                            source_class, 0xF9U, queue_flags_);
  effect.world_x_quads = ((world_left_ - (s32)((u32)world_left_ & 3U)) / 4);
  effect.queue_y = queue_y_;
  if(g_PAINTER_ACTIVE)
    {
      s32 q = (effect.world_x_quads - ((camera_x_ - (s32)((u32)camera_x_ & 3U)) / 4));
      s32 y = (queue_y_ - camera_y_);
      s32 right = ((camera_x_ & 3) ? 80 : 79);

      if((q > -(NativeNibble_SCRATCH_WIDTH / 4)) && (q <= right) &&
         (y > -NativeNibble_SCRATCH_HEIGHT) && (y < GAME_VIEW_H))
        _painter_demote();
    }
  _level_nibble_require(native_nibble_begin(&g_NATIVE_NIBBLE, EventNativePageOrigin(),
                                            camera_x_, camera_y_), "native42 source origin");
  _level_nibble_require(native_nibble_render(&g_NATIVE_NIBBLE, &cel, &effect),
                         "native42 physical reflection");
  if(!g_NATIVE_FRAME_PAINTING && (cel != NULL))
    {
      native_present_forget_hud();
      if(DrawCels(bitmap_, cel) < 0)
        game_asset_panic("Jazz/native-index", "native42 CEL draw");
    }
}



static
void
_level_fill_native(s32 x_, s32 y_, s32 width_, s32 height_, u32 index_)
{
  NativeNibbleRect rect;

  rect.x = x_;
  rect.y = y_;
  rect.width = width_;
  rect.height = height_;
  rect.index = index_;
  _level_nibble_require(native_nibble_fill(&g_NATIVE_NIBBLE, &rect),
                        "native background index fill");
}


static
u16
_level_background_origin(void)
{
  return (u16)(EventNativePageOrigin() -
                 (EventNativeAccelerationGate() ? 0x3ABCU : 0U));
}


// Effect 11 reuses indices 156..255 underwater, so its backdrop is flat 127.
static
int
_level_has_water_sky(void)
{
  return (gLevel.hasWater && (gLevel.paletteEffect != 11U));
}


static
u32
_level_background_index(s32 world_y_)
{
  s32 limit = (FIXTOI(g_WATER_INITIAL_BASE) - 167);

  if(world_y_ < 0)
    return 127U;
  if((gLevel.paletteEffect == 2U) ||
     (_level_has_water_sky() && (world_y_ < limit)))
    return (156U + (((u32)world_y_ >> 1) % 100U));
  if(world_y_ == 2047)
    return g_NATIVE_BACKGROUND_LAST;
  return 127U;
}


typedef struct LevelTerrainMergeCell
  {
    NativeNibbleBlit blit;
    NativeTerrainTile tile;
    u8 hazard;
  } LevelTerrainMergeCell;

typedef struct LevelTerrainMergePlan
  {
    // A 324-pixel aligned row intersects at most 11 cells; a 167-row
    // column at most 7. Base bytes and descriptors share one stack owner.
    LevelTerrainMergeCell cells[11];
    u8 base_rows[GAME_VIEW_H];
  } LevelTerrainMergePlan;


// Matches _level_background_index for every hardware backdrop row, including
// the water-level gradient above the initial water base.
static
const u8 *
_level_hardware_background(u8 *rows_, s32 y_)
{
  s32 top = ((y_ < 0) ? 0 : y_);
  s32 end = (y_ + LEVEL_HW_BACKGROUND_ROWS);
  s32 sky_end = (_level_has_water_sky() ? (FIXTOI(g_WATER_INITIAL_BASE) - GAME_VIEW_H) : 0);
  const u8 *sky;

  if((gLevel.paletteEffect == 2U) || (sky_end > end))
    sky_end = end;
  if(top < sky_end)
    {
      sky = (g_SKY_ROWS + ((u32)top % (2U * LEVEL_BACKGROUND_SKY_COLORS)));
      if((top == y_) && (sky_end == end))
        return sky;
      memset(rows_, LEVEL_BACKGROUND_KEY, LEVEL_HW_BACKGROUND_ROWS);
      memcpy((rows_ + (top - y_)), sky, (u32)(sky_end - top));
    }
  else
    memset(rows_, LEVEL_BACKGROUND_KEY, LEVEL_HW_BACKGROUND_ROWS);

  if((y_ <= LEVEL_BACKGROUND_LAST_Y) && (end > LEVEL_BACKGROUND_LAST_Y) &&
     (sky_end <= LEVEL_BACKGROUND_LAST_Y))
    rows_[LEVEL_BACKGROUND_LAST_Y - y_] = g_NATIVE_BACKGROUND_LAST;
  return rows_;
}


static
int
_level_can_merge_terrain_strip(const LevelTerrainMergePlan *plan_)
{
  unsigned long atlas = (unsigned long)g_LEVEL_ATLAS_OWNER;
  unsigned long data = (unsigned long)gLevel.blob;
  u32 grid_cells = ((u32)gLevel.lw * (u32)gLevel.lh);

  // The live history bind proved the immutable PTB1 atlas prefix separate
  // from both physical planes. The grid and this plan must also be disjoint.
  return ((gLevel.blob == g_LEVEL_DATA_OWNER) && (gLevel.blob != NULL) &&
          (gLevel.blobSize >= 14U) && (gLevel.blobSize <= LEVEL_DATA_CAPACITY_BYTES) &&
          (gLevel.grid == gLevel.blob + 14) &&
          (grid_cells <= (gLevel.blobSize - 14U) / 2U) &&
          ((data < atlas) ? (atlas - data >= gLevel.blobSize) :
                            (data - atlas >= g_NATIVE_ATLAS_USED)) &&
          native_nibble_terrain_strip_source_disjoint(&g_NATIVE_NIBBLE, gLevel.grid, grid_cells * 2U) &&
          native_nibble_terrain_strip_source_disjoint(&g_NATIVE_NIBBLE, plan_, sizeof(*plan_)));
}


static
void
_level_commit_terrain_strip(LevelTerrainMergePlan *plan_, u32 count_, int needs_base_,
                             s32 top_, s32 bottom_)
{
  u32 base = NativeNibbleTerrain_NO_BASE;
  int variable_base = 0;
  s32 line;
  u32 n;

  if(needs_base_)
    {
      if(gLevel.paletteEffect == 2U)
        {
          variable_base = 1;
          for(line = top_; line < bottom_; line++)
            plan_->base_rows[line - top_] = (u8)_level_background_index(line);
        }
      else if(!gLevel.hasWater && (top_ <= 2047) && (bottom_ > 2047) &&
              (g_NATIVE_BACKGROUND_LAST != 127U))
        {
          variable_base = 1;
          memset(plan_->base_rows, 127, (u32)(bottom_ - top_));
          plan_->base_rows[2047 - top_] = g_NATIVE_BACKGROUND_LAST;
        }
      else
        base = 127U;
    }
  for(n = 0; n < count_; n++)
    {
      const LevelTerrainMergeCell *cell = &plan_->cells[n];
      const u8 *rows = NULL;
      u32 cell_base = (cell->hazard ? 31U : base);

      if(variable_base && (cell_base == NativeNibbleTerrain_NO_BASE))
        rows = plan_->base_rows + (g_NATIVE_NIBBLE.camera_y + cell->blit.y - top_);
      native_nibble_stamp_terrain_strip_tile(&g_NATIVE_NIBBLE, &cell->tile, &cell->blit,
                                             cell_base, rows);
    }
}


// Backdrop/base component of a terrain span, separated for HW->SW history
// reconstruction. Tile and hazard writes remain the caller's second pass.
static
void
_level_terrain_base(s32 camera_x_, s32 camera_y_, s32 x_, s32 y_,
                    u32 width_, u32 rows_, u32 mode_)
{
  s32 left = (camera_x_ + x_);
  s32 top = (camera_y_ + y_);
  s32 bottom = (top + (s32)rows_);
  s32 line;

  if(_level_is_opaque_view((left >> 5), (top >> 5),
                           (((left + (s32)width_) - 1) >> 5),
                           ((bottom - 1) >> 5)))
    return;
  if((gLevel.paletteEffect == 2U) ||
     (_level_has_water_sky() && (mode_ == NativeNibbleTerrain_BACKGROUND) &&
      (top < (FIXTOI(g_WATER_INITIAL_BASE) - 167))))
    {
      for(line = top; line < bottom; line++)
        _level_fill_native(x_, (line - camera_y_), (s32)width_, 1,
                           _level_background_index(line));
    }
  else
    {
      _level_fill_native(x_, y_, (s32)width_, (s32)rows_, 127);
      if(!gLevel.hasWater && (top <= 2047) && (bottom > 2047) &&
         (g_NATIVE_BACKGROUND_LAST != 127U))
        _level_fill_native(x_, (2047 - camera_y_), (s32)width_, 1,
                           g_NATIVE_BACKGROUND_LAST);
    }
}


// Only source terrain writers select three-page mode. Presentation never calls this.
// A multi-row ROW request is merge-only: on decline the caller replays singles.
static
int
_level_terrain_span(u16 origin_, s32 camera_x_, s32 camera_y_,
                      s32 x_, s32 y_, u32 width_, u32 rows_, u32 mode_,
                      s32 water_y_, int paint_base_)
{
  NativeTerrainTile member;
  LevelTerrainMergePlan plan;
  u32 plan_count = 0;
  int needs_base = 0;
  NativeNibbleBlit blit;
  NativeNibbleBlit *cell_blit;
  int merge;
  int batch = ((mode_ == NativeNibbleTerrain_ROW) && (rows_ > 1U));
  int surface = ((mode_ == NativeNibbleTerrain_INITIAL) && (x_ >= 0) &&
                 (x_ < PainterGeometry_WIDTH) &&
                 (width_ <= (u32)(PainterGeometry_WIDTH - x_)) &&
                 (y_ >= 0) && (y_ < GAME_VIEW_H) && (rows_ <= 2U) &&
                 ((y_ + (s32)rows_) <= GAME_VIEW_H));
  s32 left = (camera_x_ + x_);
  s32 top = (camera_y_ + y_);
  s32 right = (left + (s32)width_);
  s32 bottom = (top + (s32)rows_);
  s32 column;
  s32 row;
  s32 clipped_left;
  s32 clipped_top;
  s32 clipped_right;
  s32 clipped_bottom;
  u32 cell;
  u32 tile;
#ifdef JAZZ_PROFILE
  if(mode_ == NativeNibbleTerrain_ROW)
    g_SPAN_ROW++;
  else if(mode_ == NativeNibbleTerrain_COLUMN)
    g_SPAN_COLUMN++;
  else
    g_SPAN_OTHER++;
#endif

  if(g_PAINTER_ACTIVE && ((mode_ == NativeNibbleTerrain_ROW) || (mode_ == NativeNibbleTerrain_COLUMN)))
    {
      s32 last = (bottom - 1);

      if((last > (s16)water_y_) ||
         ((mode_ == NativeNibbleTerrain_COLUMN) && (last == (s16)water_y_)))
        _painter_demote();
      else
        _painter_edge(origin_, x_, y_, width_, rows_);
    }
  assert((width_ != 0U) && (rows_ != 0U) && ((camera_x_ & 3) == 0));
  if(batch)
    {
      // Starts at the first post-step bottom edge. All later row origins
      // must be accepted individually, and the authored tile row is fixed.
      if((x_ != 0) || (y_ != 166) || (width_ != 324U) ||
         (rows_ > TILE_SIZE) || (((u32)top & (TILE_SIZE - 1U)) + rows_ > TILE_SIZE) ||
         (camera_y_ > 32768 - (s32)rows_) ||
         (origin_ < 0x0AD4U) || ((u32)origin_ + (rows_ - 1U) * 84U > 0x4590U))
        return 0;
    }
  else
    {
      _level_nibble_require(native_nibble_begin(&g_NATIVE_NIBBLE, origin_,
                                                camera_x_, camera_y_),
                             "terrain source ring view");
      _level_nibble_require(native_nibble_set_width(&g_NATIVE_NIBBLE, 336),
                             "terrain physical quad extent");
      _level_nibble_require(native_nibble_terrain(&g_NATIVE_NIBBLE, mode_, water_y_),
                             "three-page source terrain policy");
    }
  // Raw words stay below signed wrap, and every exact shape spans less
  // than the 0x3abc replica stride, even if individual words normalize.
  merge = (g_NATIVE_HISTORY_BOUND && g_NATIVE_HISTORY_LIVE && !g_NATIVE_BONUS_ACTIVE &&
           ((camera_x_ & 3) == 0) && !g_NATIVE_NIBBLE.history_only &&
            (surface ||
             (((mode_ == NativeNibbleTerrain_ROW) && (x_ == 0) &&
               ((y_ == 0) || (y_ == 166)) && (width_ == 324U) &&
               ((rows_ == 1U) || batch)) ||
              ((mode_ == NativeNibbleTerrain_COLUMN) && ((x_ == 0) || (x_ == 320)) &&
               (y_ == 0) && (width_ == 4U) && (rows_ == GAME_VIEW_H)))) &&
           _level_can_merge_terrain_strip(&plan));
  if(batch && !merge)
    return 0;

ordered:
  if(paint_base_ && !merge)
    _level_terrain_base(camera_x_, camera_y_, x_, y_, width_, rows_, mode_);
  for(row = (top >> 5); row <= ((bottom - 1) >> 5); row++)
    {
      for(column = (left >> 5); column <= ((right - 1) >> 5); column++)
        {
          if((column < 0) || (row < 0) || (column >= gLevel.lw) || (row >= gLevel.lh))
            {
              if(merge)
                goto fallback;
              game_asset_panic("Jazz/terrain", "native terrain source cell bounds");
            }
          clipped_left = (column * TILE_SIZE);
          clipped_top = (row * TILE_SIZE);
          clipped_right = (clipped_left + TILE_SIZE);
          clipped_bottom = (clipped_top + TILE_SIZE);
          if(clipped_left < left)
            clipped_left = left;
          if(clipped_top < top)
            clipped_top = top;
          if(clipped_right > right)
            clipped_right = right;
          if(clipped_bottom > bottom)
            clipped_bottom = bottom;
          cell = (u32)(((row * gLevel.lw) + column) * 2);
          tile = g_TILE_SOURCE[gLevel.grid[cell]];
          if(merge)
            {
              LevelTerrainMergeCell *planned;

              if(plan_count == sizeof(plan.cells) / sizeof(plan.cells[0]))
                goto fallback;
              planned = &plan.cells[plan_count++];
              if(!native_terrain_get(&g_TILE_BANK, tile, &planned->tile))
                goto fallback;
              planned->hazard = ((gLevel.grid[cell + 1U] & 128U) != 0U);
              if(!needs_base && !g_TILE_OPAQUE[tile])
                needs_base = 1;
              cell_blit = &planned->blit;
            }
          else
            {
              _level_tile_member(tile, &member);
              if((gLevel.grid[cell + 1U] & 128U) != 0U)
                _level_fill_native((clipped_left - camera_x_), (clipped_top - camera_y_),
                                     (clipped_right - clipped_left),
                                     (clipped_bottom - clipped_top), 31);
              cell_blit = &blit;
            }
          cell_blit->x = (clipped_left - camera_x_);
          cell_blit->y = (clipped_top - camera_y_);
          cell_blit->source_x = (u32)(clipped_left - (column * TILE_SIZE));
          cell_blit->source_y = (u32)(clipped_top - (row * TILE_SIZE));
          cell_blit->width = (u32)(clipped_right - clipped_left);
          cell_blit->rows = (u32)(clipped_bottom - clipped_top);
          cell_blit->repeat_x = 1;
          cell_blit->material = 0;
          if(!merge)
            _level_nibble_require(native_nibble_stamp_terrain_tile(&g_NATIVE_NIBBLE,
                                                                  &member, &blit),
                                   "canonical source terrain crop");
        }
    }
  if(merge)
    {
      // Do not even select the bulk view until the entire plan is valid.
      if(batch &&
         ((native_nibble_begin(&g_NATIVE_NIBBLE, origin_, camera_x_, camera_y_) != NativeNibbleStatus_OK) ||
          (native_nibble_set_width(&g_NATIVE_NIBBLE, 336) != NativeNibbleStatus_OK) ||
          (native_nibble_terrain(&g_NATIVE_NIBBLE, mode_, water_y_) != NativeNibbleStatus_OK)))
        return 0;
      _level_commit_terrain_strip(&plan, plan_count, needs_base, top, bottom);
      native_nibble_commit_terrain_reuse(&g_NATIVE_NIBBLE);
    }
  return 1;

fallback:
  // Planning did not write either plane. Replay base, required tile, hazard,
  // and crop in order, including any failure and its partially painted prefix.
  if(batch)
    return 0;
  merge = 0;
  goto ordered;
}


static
int
_level_water_dry_span(s32 camera_x_, s32 *left_, s32 *right_)
{
  s32 left = (g_NATIVE_WATER_DRY_LEFT - camera_x_);
  s32 right = (g_NATIVE_WATER_DRY_RIGHT - camera_x_);

  if(left < 0)
    left = 0;
  if(right > PainterGeometry_WIDTH)
    right = PainterGeometry_WIDTH;
  *left_ = left;
  *right_ = right;
  return (left < right);
}


// A full INITIAL stamp wets the surface. Retain only the previous CEL
// terrain's dry overlap; a BACKGROUND stamp needs the live water below it.
static
void
_level_seed_handoff_water(u16 background_, u32 mode_)
{
  s32 water_y = FIXTOI(gLevel.waterY);
  s32 bottom = ((sCamY + GAME_VIEW_H) - 1);
  s32 first = ((water_y < sCamY) ? (sCamY - 1) : water_y);

  if(mode_ == NativeNibbleTerrain_INITIAL)
    {
      s32 camera_x = (sCamX & ~3);
      s32 row = (water_y - sCamY);
      s32 left;
      s32 right;

      if((water_y == g_NATIVE_WATER_BOUNDARY) && ((u32)row < GAME_VIEW_H) &&
         _level_water_dry_span(camera_x, &left, &right))
        _level_terrain_span(background_, camera_x, sCamY, left, row,
                            (u32)(right - left), 1, mode_, (water_y + 1), 1);
    }
  else if((mode_ == NativeNibbleTerrain_BACKGROUND) && (first < bottom))
    _level_nibble_require(native_nibble_water_delta(&g_NATIVE_NIBBLE,
                                                    background_, sCamY, bottom, first),
                           "live water on indexed handoff");

  g_NATIVE_WATER_BOUNDARY = water_y;
}


static
void
_level_stale_clear(void)
{
  g_LEVEL_STALE_LEFT = 0;
  g_LEVEL_STALE_TOP = 0;
  g_LEVEL_STALE_RIGHT = 0;
  g_LEVEL_STALE_BOTTOM = 0;
}


// One view is 167 rows of 84 quads from the quad-aligned camera. Any word
// leaving it is rewritten from the grid by a dirty edge before it returns.
static
int
_level_view_meets(s32 camera_x_, s32 camera_y_, s32 left_, s32 top_, s32 right_, s32 bottom_)
{
  s32 view_left = (camera_x_ - (s32)((u32)camera_x_ & 3U));

  return ((left_ < right_) && (top_ < bottom_) &&
          (left_ < (view_left + PainterGeometry_PHYSICAL_WIDTH)) && (right_ > view_left) &&
          (top_ < (camera_y_ + GAME_VIEW_H)) && (bottom_ > camera_y_));
}


// Only live history counts: an ordinary hardware frame leaves a debt that the
// next software paint repays with a complete grid seed.
static
int
_level_stale_live(void)
{
  return (g_NATIVE_HISTORY_BOUND && g_NATIVE_HW_READY && (g_PAINTER_LEASE || !g_NATIVE_HW_LAST));
}


static
void
_level_stale_add(s32 left_, s32 top_, s32 right_, s32 bottom_)
{
  if(!_level_stale_live() ||
     !_level_view_meets(g_NATIVE_LAST_CAMERA_X, g_NATIVE_LAST_CAMERA_Y,
                        left_, top_, right_, bottom_))
    return;
  if(g_LEVEL_STALE_LEFT >= g_LEVEL_STALE_RIGHT)
    {
      g_LEVEL_STALE_LEFT = left_;
      g_LEVEL_STALE_TOP = top_;
      g_LEVEL_STALE_RIGHT = right_;
      g_LEVEL_STALE_BOTTOM = bottom_;
      return;
    }

  if(left_ < g_LEVEL_STALE_LEFT)
    g_LEVEL_STALE_LEFT = left_;
  if(top_ < g_LEVEL_STALE_TOP)
    g_LEVEL_STALE_TOP = top_;
  if(right_ > g_LEVEL_STALE_RIGHT)
    g_LEVEL_STALE_RIGHT = right_;
  if(bottom_ > g_LEVEL_STALE_BOTTOM)
    g_LEVEL_STALE_BOTTOM = bottom_;
}


// A source change of tile_ restyles every in-view cell that names it.
static
void
_level_stale_add_tile(u32 tile_)
{
  s32 view_left = (g_NATIVE_LAST_CAMERA_X - (s32)((u32)g_NATIVE_LAST_CAMERA_X & 3U));
  s32 first_column = (view_left / TILE_SIZE);
  s32 last_column = ((view_left + (PainterGeometry_PHYSICAL_WIDTH - 1)) / TILE_SIZE);
  s32 first_row = (g_NATIVE_LAST_CAMERA_Y / TILE_SIZE);
  s32 last_row = ((g_NATIVE_LAST_CAMERA_Y + (GAME_VIEW_H - 1)) / TILE_SIZE);
  s32 column;
  s32 row;

  if(!_level_stale_live())
    return;
  if(first_column < 0)
    first_column = 0;
  if(first_row < 0)
    first_row = 0;
  if(last_column >= (s32)gLevel.lw)
    last_column = ((s32)gLevel.lw - 1);
  if(last_row >= (s32)gLevel.lh)
    last_row = ((s32)gLevel.lh - 1);
  for(row = first_row; row <= last_row; row++)
    for(column = first_column; column <= last_column; column++)
      {
        if(gLevel.grid[((row * (s32)gLevel.lw) + column) * 2] == tile_)
          _level_stale_add((column * TILE_SIZE), (row * TILE_SIZE),
                           ((column + 1) * TILE_SIZE), ((row + 1) * TILE_SIZE));
      }
}


// Clears bounds that left the view: their words redraw from the grid first.
static
int
_level_stale_visible(s32 camera_x_, s32 camera_y_)
{
  if(_level_view_meets(camera_x_, camera_y_, g_LEVEL_STALE_LEFT, g_LEVEL_STALE_TOP,
                       g_LEVEL_STALE_RIGHT, g_LEVEL_STALE_BOTTOM))
    return 1;
  _level_stale_clear();
  return 0;
}


// Seed the current ring. Only ordinary hardware geometry without indexed
// writes is abandoned; real software and painter R still own their history.
static
void
_level_seed_native_terrain(int tile_command_)
{
  u16 background = _level_background_origin();
  s32 limit = (FIXTOI(g_WATER_INITIAL_BASE) - 167);
  u32 mode;

  g_LEVEL_FC_SEED_ACTIVE = (g_NATIVE_FRAME_PAINTING && g_NATIVE_HW_LAST);
  g_NATIVE_SKY_UPDATE = 1;
  // The seed redraws the whole view from the current grid.
  _level_stale_clear();

  if(limit < 0)
    limit = 0;
  mode = ((sCamY >= limit) ? NativeNibbleTerrain_INITIAL : NativeNibbleTerrain_BACKGROUND);
  if(g_PAINTER_ACTIVE && (mode == NativeNibbleTerrain_INITIAL) &&
     ((sCamY + GAME_VIEW_H - 1) >= (s16)FIXTOI(gLevel.waterY)))
    _painter_demote();

  _level_nibble_require(native_nibble_set_history_only(&g_NATIVE_NIBBLE, 0),
                         "complete physical terrain history");
  _level_terrain_span(background, (sCamX & ~3), sCamY, 0, 0, 336,
                       GAME_VIEW_H, mode, FIXTOI(gLevel.waterY), 1);
  if(g_NATIVE_HW_LAST && gLevel.hasWater)
    _level_seed_handoff_water(background, mode);
  // Capture the full-redraw surface span (and any water handoff) under the
  // live terrain camera so the next full-redraw frame can reuse it under a
  // pure horizontal camera shift. The seed path runs no edge COLUMN replay,
  // so this commit is the frame's authoritative interior-reuse key.
  native_nibble_commit_terrain_reuse(&g_NATIVE_NIBBLE);
  _level_nibble_require(native_nibble_begin(&g_NATIVE_NIBBLE,
                                            EventNativePageOrigin(), sCamX, sCamY),
                         "initial selected native page");
  _level_nibble_require(native_nibble_terrain(&g_NATIVE_NIBBLE,
                                              NativeNibbleTerrain_NORMAL, 0),
                         "selected sprite history policy");
  g_NATIVE_LAST_CAMERA_X = sCamX;
  g_NATIVE_LAST_CAMERA_Y = sCamY;
  g_NATIVE_LAST_BACKGROUND = background;
  g_NATIVE_CAMERA_WATER_Y = FIXTOI(gLevel.waterY);
  if(g_NATIVE_HW_LAST)
    {
      const IndexedCelBank *sprites = EventSpriteBank();
      IndexedCelMember cache_owner;
      u32 cache_x;
      u32 cache_y;
      u32 cache_coverage;
      u8 cache_indices[4];

      g_NATIVE_RECORD_PAGES[0].count = 0;
      g_NATIVE_RECORD_PAGES[1].count = 0;
      g_NATIVE_RECORD_PAGE = (EventNativeAccelerationGate() ? 1U : 0U);

      // FC reconstruction must restore the initial self-observed quartet.
      // Other handoffs retain later software history accumulated in BB08.
      if(tile_command_ && (sprites->cache_owner != IndexedCel_NO_CACHE_OWNER))
        {
          _level_indexed_require(EventSpriteMember((u16)sprites->cache_owner, &cache_owner),
                                 "handoff native masked cache owner");
          _level_nibble_require(native_nibble_seed_cache(&g_NATIVE_NIBBLE, &cache_owner,
                                                         &cache_x, &cache_y, &cache_coverage,
                                                         cache_indices),
                                "handoff cached quartet physical alias");
        }
    }

  // A seed replaces the view without publishing a hardware paint.
  g_NATIVE_HW_FRAME = 0;
  g_NATIVE_HW_LAST = 0;
  native_hw_forget(&g_NATIVE_HW);
  g_NATIVE_PHYSICAL_PRESENTATION_DIRTY = 1;
}


static
u32
_level_replay_native_camera(void)
{
  s32 x = g_NATIVE_LAST_CAMERA_X;
  s32 y = g_NATIVE_LAST_CAMERA_Y;
  s32 ring = g_NATIVE_LAST_BACKGROUND;
  u32 wrapped = 0;

  // Keep interior-reuse eligible through the replay: the horizontal edge
  // loops stamp interior COLUMN spans whose normalized words have a reusable
  // predecessor at the camera-quad delta. The vertical leading-edge ROW spans
  // change camera_y, so the hit predicate (stable camera_y) rejects them and
  // they fall through to the exact loop; the full redraw re-valid below.

  while(y < sCamY)
    {
      y++;
      ring += 84;
      if(ring > 0x4590)
        {
          ring -= 0x3ABC;
          wrapped = 1;
        }
      else if((y < sCamY) && (ring >= 0x0AD4))
        {
          s32 extra = (TILE_SIZE - 1 - ((y + 166) & (TILE_SIZE - 1)));

          if(extra > (sCamY - y))
            extra = (sCamY - y);
          if((ring + extra * 84) > 0x4590)
            extra = ((0x4590 - ring) / 84);
          if((extra > 0) &&
             _level_terrain_span((u16)ring, (x & ~3), y, 0, 166, 324, (u32)(extra + 1),
                                  NativeNibbleTerrain_ROW, g_NATIVE_CAMERA_WATER_Y, 1))
            {
              y += extra;
              ring += (extra * 84);
              continue;
            }
        }
      _level_terrain_span((u16)ring, (x & ~3), y, 0, 166, 324, 1,
                           NativeNibbleTerrain_ROW, g_NATIVE_CAMERA_WATER_Y, 1);
    }
  while(y > sCamY)
    {
      y--;
      ring -= 84;
      if(ring < 0x0AD4)
        {
          ring += 0x3ABC;
          wrapped = 2;
        }
      _level_terrain_span((u16)ring, (x & ~3), y, 0, 0, 324, 1,
                           NativeNibbleTerrain_ROW, g_NATIVE_CAMERA_WATER_Y, 1);
    }
  while(x > sCamX)
    {
      if((x & 3) == 0)
        {
          ring--;
          if(ring < 0x0AD4)
            {
              ring += 0x3ABC;
              wrapped = (wrapped ? 0U : 2U);
            }
          _level_terrain_span((u16)ring, ((x - 1) & ~3), y, 0, 0, 4,
                               GAME_VIEW_H, NativeNibbleTerrain_COLUMN,
                               g_NATIVE_CAMERA_WATER_Y, 1);
        }
      x--;
    }
  while(x < sCamX)
    {
      if((x & 3) == 3)
        {
          ring++;
          if(ring > 0x4590)
            {
              ring -= 0x3ABC;
              wrapped = (wrapped ? 0U : 1U);
            }
          _level_terrain_span((u16)ring, ((x + 1) & ~3), y, 320, 0, 4,
                               GAME_VIEW_H, NativeNibbleTerrain_COLUMN,
                               g_NATIVE_CAMERA_WATER_Y, 1);
        }
      x++;
    }
  if((u16)ring != _level_background_origin())
    game_asset_panic("Jazz/camera", "source ring replay disagrees with accepted camera");
  g_NATIVE_LAST_CAMERA_X = x;
  g_NATIVE_LAST_CAMERA_Y = y;
  g_NATIVE_LAST_BACKGROUND = (u16)ring;
  _level_nibble_require(native_nibble_begin(&g_NATIVE_NIBBLE,
                                            EventNativePageOrigin(), sCamX, sCamY),
                         "current sprite page after dirty edges");
  _level_nibble_require(native_nibble_terrain(&g_NATIVE_NIBBLE,
                                              NativeNibbleTerrain_NORMAL, 0),
                         "selected sprite write policy");
  native_nibble_commit_terrain_reuse(&g_NATIVE_NIBBLE);
  return wrapped;
}


static
void
_level_restore_native_records(u32 wrapped_)
{
  NativeNibbleRecordPage *page;
  u32 selected = (EventNativeAccelerationGate() ? 1U : 0U);
  u32 other = (selected ^ 1U);
  u32 index;

  if(g_PAINTER_ACTIVE)
    _painter_restore(selected, wrapped_);
  if(g_PAINTER_ACTIVE)
    g_NATIVE_NIBBLE.dry_restore_taint = g_PAINTER_TAINT;
  if(wrapped_ != 0U)
    {
      page = &g_NATIVE_RECORD_PAGES[other];
      for(index = 0; index < page->count; index++)
        _level_nibble_require(native_nibble_restore_record(&g_NATIVE_NIBBLE, page,
                                                            other, index, sCamY),
                               "wrapped other-page old sprite restore");
      page->count = 0;
    }
  page = &g_NATIVE_RECORD_PAGES[selected];
  for(index = 0; index < page->count; index++)
    _level_nibble_require(native_nibble_restore_record(&g_NATIVE_NIBBLE, page,
                                                        selected, index, sCamY),
                           "selected old sprite restore");
  g_NATIVE_NIBBLE.dry_restore_taint = NULL;
  page->count = 0;
  g_NATIVE_RECORD_PAGE = selected;
}


// Hardware frames record the destination-independent copies as ordered
// overlay commands; levels using DEST_AND8F/HIGHBIT foreground stay software.
static
void
_level_native_foreground(int hardware_)
{
  const NativeNibbleRecordPage *page = &g_NATIVE_RECORD_PAGES[g_NATIVE_RECORD_PAGE];
  const NativeNibbleRecord *record;
  NativeTerrainTile member;
  NativeNibbleForeground rect;
  s32 camera_quarter = ((sCamX - (s32)((u32)sCamX & 3U)) / 4);
  s32 right_test = ((sCamX & 3) ? 80 : 79);
  s32 right_clip = (right_test + 1);
  s32 world_x;
  s32 world_y;
  s32 last_x;
  s32 last_y;
  s32 column;
  s32 row;
  s32 left;
  s32 top;
  s32 right;
  s32 bottom;
  s32 band_first;
  s32 band_end;
  u32 index;
  u32 offset;
  u32 cell;
  u32 event;
  u32 movement;
  u32 tile;

  // Native LOW explicitly selects the Original80386 LOW quality profile.
  // It does not claim ARM processor detection or change default HIGH quality.
  if(GameGetDetail() == 2)
    return;
  for(index = 0; index < page->count; index++)
    {
      record = &page->records[index];
      if(((record->width & NativeNibble_RECORD_VALID) == 0U) ||
         ((record->height & NativeNibble_RECORD_SKIP_FOREGROUND) != 0U))
        continue;
      offset = (u16)(record->destination - page->origin);
      world_x = (camera_quarter + (s32)(offset % 84U));
      world_y = (page->camera_y + (s32)(offset / 84U));
      last_x = (world_x + (record->width & 0x7fU) - 1);
      last_y = (world_y + (record->height & NativeNibble_RECORD_HEIGHT_MASK) - 1);
      // Both endpoints are inclusive. The next tile begins beyond the record.
      for(row = (world_y >> 5); (row <= (last_y >> 5)) && (row < 64); row++)
        {
          top = (row * 32);
          if(top < sCamY)
            top = sCamY;
          if(top < world_y)
            top = world_y;
          bottom = ((row * 32) + 31);
          if(bottom > (sCamY + 167))
            bottom = (sCamY + 166);
          if(bottom > last_y)
            bottom = last_y;
          if(top > bottom)
            continue;
          for(column = (world_x >> 3);
              (column <= (last_x >> 3)) && (column < 256); column++)
            {
              left = (column * 8);
              if(left < camera_quarter)
                left = camera_quarter;
              if(left < world_x)
                left = world_x;
              right = ((column * 8) + 7);
              if(right > (camera_quarter + right_clip))
                right = (camera_quarter + right_test);
              if(right > last_x)
                right = last_x;
              if(left > right)
                continue;
              cell = (u32)(((row * gLevel.lw) + column) * 2);
              event = (gLevel.grid[cell + 1U] & 127U);
              if(event >= g_NATIVE_EVENT_COUNT)
                game_asset_panic("Jazz/foreground", "native template identity outside source table");
              movement = g_NATIVE_EVENT_RECORDS[(event * 16U) + 5U];
              tile = gLevel.grid[cell];
              if((event == 125U) || (movement == 37U))
                rect.op = NativeNibbleForegroundOp_COPY_KEY127;
              else if((event == 124U) || (movement == 38U))
                rect.op = NativeNibbleForegroundOp_COPY_OPAQUE;
              else if(event == 123U)
                {
                  rect.op = NativeNibbleForegroundOp_COPY_KEY127;
                  tile = (u8)(EventNativeAccelerationGate() ? EventMultiA(123) : EventMultiB(123));
                }
              else if(movement == 40U)
                rect.op = NativeNibbleForegroundOp_DEST_AND8F;
              else if(movement == 45U)
                rect.op = NativeNibbleForegroundOp_HIGHBIT_GATE;
              else
                continue;
              rect.destination = (u16)((u32)page->origin +
                                        ((u32)(top - sCamY) * 84U) +
                                        (u32)(left - camera_quarter));
              rect.source_x = (u8)((left & 7) * 4);
              rect.source_y = (u8)(top & 31);
              rect.width_quads = (u8)(right + 1 - left);
              rect.height = (u8)(bottom + 1 - top);
              band_first = (((top - sCamY) > g_NATIVE_WATER_BAND_TOP) ?
                            (top - sCamY) : g_NATIVE_WATER_BAND_TOP);
              band_end = (((bottom + 1 - sCamY) < g_NATIVE_WATER_BAND_END) ?
                          (bottom + 1 - sCamY) : g_NATIVE_WATER_BAND_END);
              if(hardware_ && g_PAINTER_ACTIVE)
                {
                  if((rect.op != NativeNibbleForegroundOp_COPY_KEY127) &&
                     (rect.op != NativeNibbleForegroundOp_COPY_OPAQUE))
                    _painter_demote();
                  else
                    {
                      _level_tile_member(g_TILE_SOURCE[tile], &member);
                      if(!_painter_defer_foreground(&member, &rect, index))
                        _painter_demote();
                    }
                  hardware_ = g_PAINTER_ACTIVE;
                }
              if(hardware_)
                {
                  if((rect.op != NativeNibbleForegroundOp_COPY_KEY127) &&
                     (rect.op != NativeNibbleForegroundOp_COPY_OPAQUE))
                    game_asset_panic("Jazz/foreground", "hardware destination foreground");
                  _level_tile_member(g_TILE_SOURCE[tile], &member);
                  if(!native_hw_record_foreground(&g_NATIVE_HW, member.words, member.coverage,
                                                  ((rect.op == NativeNibbleForegroundOp_COPY_OPAQUE) ?
                                                   NativeHw_FOREGROUND_OPAQUE :
                                                   NativeHw_FOREGROUND_KEY127),
                                                  ((left * 4) - sCamX), (top - sCamY),
                                                  (u32)(right + 1 - left) * 4U,
                                                  (u32)(bottom + 1 - top),
                                                  rect.source_x, rect.source_y))
                    {
                      if(!g_PAINTER_ACTIVE)
                        game_asset_panic("Jazz/hw-world", "foreground command capacity");
                      _painter_demote();
                      hardware_ = 0;
                    }
                }
              if(hardware_ && !g_PAINTER_ACTIVE && (band_first < band_end))
                {
                  rect.destination = (u16)(rect.destination +
                                           ((band_first - (top - sCamY)) * 84));
                  rect.source_y = (u8)(rect.source_y + (band_first - (top - sCamY)));
                  rect.height = (u8)(band_end - band_first);
                  _level_nibble_require(native_nibble_foreground_terrain_tile(&g_NATIVE_NIBBLE,
                                                                              &member, &rect),
                                        "native foreground shoreline band");
                }
              else if(!hardware_ && (rect.op == NativeNibbleForegroundOp_DEST_AND8F))
                {
                  _level_nibble_require(native_nibble_foreground_terrain_tile(&g_NATIVE_NIBBLE,
                                                                              NULL, &rect),
                                         "native foreground destination material");
                }
              else if(!hardware_)
                {
                  _level_tile_member(g_TILE_SOURCE[tile], &member);
                  _level_nibble_require(native_nibble_foreground_terrain_tile(&g_NATIVE_NIBBLE,
                                                                              &member, &rect),
                                         "native foreground canonical tile");
                }
            }
        }
    }
}


static
Err
_level_prepare_assets(int index_)
{
    const LevelEntry *entry;
    Err err;
    u32 size;
    u8 *blob;

    g_NATIVE_SPRITE_GENERATION = 0;
    native_nibble_detach_sprite_cache(&g_NATIVE_SPRITE_CACHE);
    if((index_ < 0) || (index_ >= LEVEL_COUNT))
        index_ = 0;
    entry = &kLevelTable[index_];
    sLevelIndex = index_;
    kprintf("enter level %d (%s)\n", index_, entry->jlv);

    blob = g_LEVEL_DATA_OWNER;
    size = _level_read_owner(entry->jlv, blob, LEVEL_DATA_CAPACITY_BYTES);

    if (size < 16 || blob[0] != 'J' || blob[1] != 'L'
        || blob[2] != 'V' || blob[3] != '2')
        game_asset_panic(entry->jlv, "JLV2 header");

    gLevel.lw = ((u16)blob[4] << 8) | blob[5];
    gLevel.lh = ((u16)blob[6] << 8) | blob[7];
    gLevel.startX = blob[8];
    gLevel.startY = blob[9];
    gLevel.blob = blob;
    gLevel.blobSize = size;
    gLevel.eventAnimPath = entry->event_anims;
    gLevel.eventSpriteDir = entry->sprite_dir;
    gLevel.spritePresent = entry->sprite_present;
    /* Header: JLV2(4) + lw,lh(4) + start(2) + gridLen(4) = 14. */
    gLevel.grid = blob + 14;
    kprintf("level dimensions %dx%d\n", gLevel.lw, gLevel.lh);
    kprintf("level start %d,%d\n", gLevel.startX, gLevel.startY);

    // Admit level-owned load/format state before replacing any old tile artwork.
    if((size < 40U) ||
       (_level_native_tile_formats((blob + size - 40U), (blob + size)) == NULL))
        game_asset_panic(entry->jlv, "required terminal TFO1 load state");
    native_hw_set_foreground(&g_NATIVE_HW, NULL, NULL);

    _level_load_tiles(entry->tiles);

    err = FontInit();
    if (err < 0)
        game_asset_panic("Jazz/font.json", "HUD font");


    PlayerInit(&sPlayer, gLevel.startX, gLevel.startY);
    _level_reset_camera();

    if (LevelParseAnims() < 0)
        game_asset_panic(entry->jlv, "level sections");
    if(gLevel.paletteEffect == 2U)
        g_NATIVE_BACKGROUND_LAST = 179;
    else if(gLevel.hasWater)
        g_NATIVE_BACKGROUND_LAST = 127;
    g_COMPLETION_PHASE = 0;
    g_COMPLETION_REASON = 0;
    g_COMPLETION_FADE = 0;
    g_EXIT_WORLD_STOPPED = 0;
    g_COMPLETION_NEXT_LEVEL = (u8)gLevel.nextLevel;
    g_COMPLETION_NEXT_WORLD = (u8)gLevel.nextWorld;
    g_RESTORE_ACTIVE = 0;
    g_RESTORE_TICKS = 0;
    g_COMPLETION_ACTION_PENDING = 0;
    g_TELEPORT_PENDING = 0;
    g_NATIVE_FLASH_TICKS = 0;
    LevelClearNativeCameraOffsets();
    if(g_LOAD_PENDING)
      {
        player_set_checkpoint((s32)g_LOAD_SNAPSHOT.checkpoint_x,
                               (s32)g_LOAD_SNAPSHOT.checkpoint_y);
        player_relocate((s32)g_LOAD_SNAPSHOT.checkpoint_x,
                        (s32)g_LOAD_SNAPSHOT.checkpoint_y);
        _level_restore_hud_campaign(g_LOAD_SNAPSHOT.world_number,
                                    g_LOAD_SNAPSHOT.world_id);
        g_CHEATED = g_LOAD_SNAPSHOT.cheated;
        g_BONUS_MAP = g_LOAD_SNAPSHOT.bonus_map;
        g_LOAD_PENDING = 0;
        _level_reset_camera();
        EventResetCameraOrigin();
      }
    LevelSetNativeCheckpointCamera(sCamX, sCamY);
    _level_reset_hud();
    NativePaletteAnimation(&g_TILE_PALETTE, (GameGetColorAnimation() != 2));
    // The deep-water effect picks its backdrop color from the water line.
    NativePaletteWater(&g_TILE_PALETTE, FIXTOI(gLevel.waterY));
    NativePaletteEffect(&g_TILE_PALETTE, gLevel.paletteEffect);
    _level_load_native_history();
    BossPrepareNativeDrawStorage();
    _level_seed_native_hud();
    _level_seed_native_terrain(0);
    EventResetNativeAdmission();
    g_NATIVE_LAST_PAINT_TICK = EventNativeTick();
    g_MESSAGE = FONT_MESSAGE_READY;
    g_MESSAGE_Y = 83;
    g_MESSAGE_DELAY = 30;

    // The full PANEL copy seeds the last timer digit with glyph zero.
    g_HUD_COUNTDOWN_DIGIT = 0;
    BossSetCamera(sCamX, sCamY);

    sLevelFrames = 0;
    _level_reset_flash();
    NativePaletteBeginLevel(&g_TILE_PALETTE, g_NATIVE_PLANET_PENDING);
    g_NATIVE_PLANET_PENDING = 0;
    g_EXIT_PALETTE_STEP = 0;
    g_EXIT_PALETTE_DISPLAY_STEP = 0;
    g_EXIT_PALETTE_DURATION = g_TILE_PALETTE.duration;
    g_NATIVE_PALETTE_ACTIVE = 1;
    g_TNT_REVERSE_TICKS = 0;
    ++g_LEVEL_GENERATION;
    g_NATIVE_PAUSE_CLOCK_LIVE = 0;

    return 0;
}

static
u32
_level_rearm_countdown(void)
{
  u32 duration = (u32)((5 - MenuChosenDifficulty()) * 120);

  // 5:6b75, 5:467d and 5:6c62 write the full duration at this instant,
  // not at the shell sample preceding synchronous asset or restore work.
  sLevelDeadline = (GameSampleNativeCountdown() + duration);
  sTimerFired = 0;
  return duration;
}


Err
LevelEnter(int index_)
{
  const LevelEntry *entry;
  int demo = sQueuedDemo;
  Err err;

  sQueuedDemo = 0;
  audio_transition_reset();
  err = _level_prepare_assets(index_);
  if(err < 0)
    return err;
  entry = &kLevelTable[sLevelIndex];
  assert(sDemoMacro == NULL);
  if(demo != 0)
    {
      sDemoMacro = GameLoadFile(sDemoPaths[demo - LEVEL_DEMO_FIRST_SLOT],
                                &sDemoMacroBytes, MEMTYPE_DRAM);
      if(sDemoMacroBytes != LEVEL_DEMO_TAPE_BYTES)
        game_asset_panic(sDemoPaths[demo - LEVEL_DEMO_FIRST_SLOT],
                         "attract input recording length");
    }
  else
    {
      sDemoMacro = NULL;
      sDemoMacroBytes = 0;
    }

  sDemoIndex = 0;
  sDemoPreviousButtons = 0;
  sDemoPlayback = demo;
  // Demos show their label instead of GET READY.
  if(demo != 0)
    g_MESSAGE_Y = -20;
  sDemoFinish = 0;
  if(SfxSetLevel(entry->level, entry->world) < 0)
    kprintf("level: original sound binding failed\n");
  err = MusicPlay(entry->music);
  if(err < 0)
    return err;
  g_HUD_COUNTDOWN_DISPLAY = _level_rearm_countdown();
  if(g_HUD_COUNTDOWN_DISPLAY > 599U)
    g_HUD_COUNTDOWN_DISPLAY = 599U;
  return 0;
}


void LevelExit(void)
{
    int demo = (sDemoMacro != NULL);

    g_NATIVE_PAUSE_CLOCK_LIVE = 0;
    // Preserve full physical words for in-place reloads. An unrelated borrower
    // parks the protected bands before reusing only the fullscreen front.
    _level_park_native_history();
    if(g_NATIVE_HIGH_OWNER != NULL)
      {
        FreeMem(g_NATIVE_HIGH_OWNER, NativeNibble_HIGH_BYTES);
        g_NATIVE_HIGH_OWNER = NULL;
        g_NATIVE_NIBBLE.high = NULL;
      }
    if(g_NATIVE_REUSE_OWNER != NULL)
      {
        // Atlas-internal pointer, not an AllocMem block: clear the bindings
        // without FreeMem (freeing it would corrupt the allocator).
        g_NATIVE_REUSE_OWNER = NULL;
        g_NATIVE_NIBBLE.reuse_words = NULL;
        g_NATIVE_NIBBLE.reuse_high = NULL;
      }
    g_NATIVE_HISTORY_BOUND = 0;
    g_NATIVE_EFFECT_ACTIVE = 0;
    g_NATIVE_HW_FRAME = 0;
    g_NATIVE_HW_LAST = 0;
    native_hw_forget(&g_NATIVE_HW);
    native_hw_set_foreground(&g_NATIVE_HW, NULL, NULL);
    g_NATIVE_HW_SOFTWARE = 0;
    g_INDEXED_CCBS = NULL;
    g_INDEXED_LIST = NULL;
    _level_reset_flash();
    if(sDemoMacro != NULL)
      {
        UnloadFile(sDemoMacro);
        sDemoMacro = NULL;
        sDemoMacroBytes = 0;
      }

    sQueuedDemo = 0;
    sDemoIndex = 0;
    sDemoPreviousButtons = 0;
    sDemoPlayback = 0;
    sDemoFinish = 0;
    if(!demo)
      sRunScore += EventScore();
    BulletsSetDefinitions(NULL, 0);
    player_end_native_level();
    // 5:8f8d leaves the half-rate gate set for whatever runs next.
    EventSetNativeAccelerationGate(1);
    EventShutdown();
    memset(&g_TILE_BANK, 0, sizeof(g_TILE_BANK));
    if (gLevel.blob)
        {
            gLevel.blob = NULL;
            gLevel.grid = NULL;
            gLevel.nativeEnvironment = NULL;
            gLevel.playerAnimBanks = NULL;
        }
}

u32 LevelReleaseHardwareScratch(void)
{
  if(g_NATIVE_HISTORY_BOUND || (g_PAIR_SURFACE == NULL))
    return 0U;
  native_hw_detach(&g_NATIVE_HW);
  g_NATIVE_HW_READY = 0;
  FreeMem(g_PAIR_SURFACE, NativeHw_SCRATCH_BYTES);
  g_PAIR_SURFACE = NULL;
  return NativeHw_SCRATCH_BYTES;
}

static void LevelClampCamera(void)
{
    s32 maxX;
    s32 maxY;

    maxX = 7852;
    maxY = 1881;

    if (sCamX < 0)
        sCamX = 0;
    if (sCamY < 0)
        sCamY = 0;
    if (sCamX > maxX)
        sCamX = maxX;
    if (sCamY > maxY)
        sCamY = maxY;
}


static
void
_level_rebase_camera(s32 x_, s32 y_)
{
  sCamX = x_;
  sCamY = y_;
  LevelClampCamera();
  EventResetCameraOrigin();
}


static
void
_level_reset_camera(void)
{
  sCamX = (FIXTOI(sPlayer.x) - PLAYER_BODY_HALF_WIDTH);
  sCamY = (FIXTOI(sPlayer.y) - PLAYER_BODY_HEIGHT - 78);
  g_CAMERA_Y_HISTORY[0] = 0;
  g_CAMERA_Y_HISTORY[1] = 0;
  g_CAMERA_HISTORY_HEAD = 0;
  g_CAMERA_IMPULSE_X = 0;
  g_CAMERA_IMPULSE_Y = 0;
  g_CAMERA_REQUEST_Y = 0;
  g_TNT_SHAKE_COUNTER = 0;
  LevelClampCamera();
}


// Original follow commands clamp only the side selected by the actor/camera gap.
static
s32
_level_camera_x_command(s32 maximum_)
{
  s32 gap = (((FIXTOI(sPlayer.x) - PLAYER_BODY_HALF_WIDTH) - sCamX) - 146);
  s32 command;

  if(gap == 0)
    return (s16)(FIXTOI(sPlayer.dx) + g_CAMERA_IMPULSE_X);
  command = (s16)(gap + g_CAMERA_IMPULSE_X);
  if((gap < 0) && (command < -maximum_))
    command = -maximum_;
  else if((gap > 0) && (command > maximum_))
    command = maximum_;
  return command;
}


static
s32
_level_camera_y_command(s32 maximum_)
{
  s32 top = (FIXTOI(sPlayer.y) - PLAYER_BODY_HEIGHT);
  s32 relative = ((top - sCamY) + g_CAMERA_LOOK_Y);
  s32 command = g_CAMERA_REQUEST_Y;
  u32 mode = gLevel.nativeEnvironment[1];

  if(mode >= 3U)
    relative -= ((mode == 3U) ? 30 : 50);
  if(relative < 78)
    {
      if(top >= 0)
        command = (s16)((relative - 78) + g_CAMERA_IMPULSE_Y);
      if(command < -maximum_)
        command = -maximum_;
    }
  else if(relative > 80)
    {
      command = (s16)((relative - 80) + g_CAMERA_IMPULSE_Y);
      if(command > maximum_)
        command = maximum_;
    }
  else
    command = (s16)(FIXTOI(sPlayer.dy) + g_CAMERA_IMPULSE_Y);
  return command;
}


static
void
_level_step_camera(void)
{
  int difficulty = MenuChosenDifficulty();
  s32 dx = _level_camera_x_command((difficulty == 0) ? 8 : ((difficulty == 1) ? 10 : 12));
  s32 dy = _level_camera_y_command((difficulty == 0) ? 7 : 8);

  if(g_CAMERA_IMPULSE_X != 0)
    g_CAMERA_IMPULSE_X += ((g_CAMERA_IMPULSE_X < 0) ? 1 : -1);
  if(g_CAMERA_IMPULSE_Y != 0)
    g_CAMERA_IMPULSE_Y += ((g_CAMERA_IMPULSE_Y < 0) ? 1 : -1);
  // Native5:8b70 stores the raw sample before its signed16 two-row filter.
  g_CAMERA_Y_HISTORY[g_CAMERA_HISTORY_HEAD] = dy;
  dy = (s16)(((dy / 2) + g_CAMERA_Y_HISTORY[0]) + g_CAMERA_Y_HISTORY[1]);
  g_CAMERA_REQUEST_Y = (dy / 2);
  g_NATIVE_SKY_UPDATE = (g_CAMERA_REQUEST_Y != 0);
  g_CAMERA_Y_HISTORY[g_CAMERA_HISTORY_HEAD] = g_CAMERA_REQUEST_Y;
  g_CAMERA_HISTORY_HEAD ^= 1;
  sCamY += g_CAMERA_REQUEST_Y;
  sCamX += dx;
  LevelClampCamera();
}


void
LevelAdvanceNativeCamera(void)
{
  s32 dx;
  s32 dy;
  if((g_TNT_SHAKE_COUNTER > 0) && ((EventNativeTick() & 3U) == 0))
    {
      g_TNT_SHAKE_COUNTER--;
      g_CAMERA_IMPULSE_X = ((s32)native_actor_random(20U) - 10);
      g_CAMERA_IMPULSE_Y = ((s32)native_actor_random(20U) - 10);
    }


  if(g_COMPLETION_PHASE == 0)
    {
      _level_step_camera();
      return;
    }
  LevelClearNativeCameraOffsets();
  g_CAMERA_REQUEST_Y = 0;
  g_NATIVE_SKY_UPDATE = 0;

  if(g_COMPLETION_PHASE != 1)
    return;
  dx = (g_COMPLETION_CAMERA_X - sCamX);
  dy = (s16)(g_COMPLETION_CAMERA_Y - sCamY);
  g_NATIVE_SKY_UPDATE = ((dy < -1) || (dy > 1));
  // Arrival is tested before either axis applies its two-pixel move.
  if((dx >= -1) && (dx <= 1) && (dy >= -1) && (dy <= 1))
    g_COMPLETION_PHASE = 2;
  sCamX += ((dx < -1) ? -2 : ((dx > 1) ? 2 : 0));
  sCamY += ((dy < -1) ? -2 : ((dy > 1) ? 2 : 0));
  LevelClampCamera();
}


static
void
LevelAdvanceWater(void)
{
  s32 difference = (gLevel.waterTarget - gLevel.water_base);
  s32 move;

  if(GameIsPaused())
    return;

  // Retail5:6bda..8e93 owns one water/world/painter frame, not elapsed debt.
  move = ITOFIX(WATER_MOVE_PIXELS);
  // DOS 5:6d05..6d37 moves e182 at most two integer pixels toward 363c,
  // stopping exactly at the target. There is no velocity or acceleration.
  if(difference > move)
    difference = move;
  if(difference < -move)
    difference = -move;
  gLevel.water_base += difference;
}


static
void
LevelCommitWaterSurface(void)
{
  s32 wave;

  // Late WORLD0292 consumes the POST tick. Physics and edge writers used prior W.
  wave = (((WATER_WAVE_AMPLITUDE_PIXELS * 2) *
           native_actor_sin(EventNativeTick() * WATER_WAVE_ANGLE_PER_TICK)) >> 16);
  gLevel.waterY = (gLevel.water_base + ITOFIX(WATER_SURFACE_OFFSET_PIXELS + wave));
}



// Retail HUD: FILE0001.EXE 4:2bff..3755; PANEL.000 owns the glyphs and icons.
// All animation state advances with simulation, never from DrawCels or pause redraws.
#define HUD_TOP_Y 6
#define HUD_LOW_Y 20

static u16 g_HUD_WEAPON_ROWS[HUD_WEAPON_ROWS];
static u32 g_HUD_WEAPON_HEAD;
static u32 g_HUD_FRAME;
static int g_HUD_WEAPON_TYPE;
static int g_HUD_WEAPON_PHASE;
static int g_HUD_WEAPON_STATIC;
static int g_HUD_ENERGY_WIDTH;
static int g_HUD_ENERGY_COLOR;
static int g_HUD_AMMO;
static s32 g_HUD_SCORE;
static u32 g_HUD_PLANET;
static int g_HUD_PREVIOUS_WORLD = -1;


static
void
_level_reset_hud_campaign(void)
{
  g_HUD_PLANET = 0;
  g_HUD_PREVIOUS_WORLD = -1;
}


static
void
_level_restore_hud_campaign(u32 world_number_, u32 world_id_)
{
  g_HUD_PLANET = world_number_;
  g_HUD_PREVIOUS_WORLD = (int)world_id_;
}


static
u32
_level_hud_world_number(void)
{
  return g_HUD_PLANET;
}


static
void
_level_fill_hud_weapon(void)
{
  int row;

  g_HUD_WEAPON_HEAD = 0;
  g_HUD_WEAPON_TYPE = (player_weapon_type() + 1);
  g_HUD_WEAPON_PHASE = HUD_WEAPON_ROWS;
  for(row = 0; row < HUD_WEAPON_ROWS; row++)
    g_HUD_WEAPON_ROWS[row] = (u16)((g_HUD_WEAPON_TYPE << HUD_WEAPON_ID_SHIFT) | row);
}


static
void
_level_reset_hud(void)
{
  int world;

  world = kLevelTable[sLevelIndex].world;
  if(world != g_HUD_PREVIOUS_WORLD)
    {
      g_HUD_PLANET++;
      g_HUD_PREVIOUS_WORLD = world;
    }

  g_HUD_FRAME = 0;
  _level_fill_hud_weapon();
  g_HUD_WEAPON_STATIC = 0;
  g_HUD_ENERGY_WIDTH = 0;
  g_HUD_ENERGY_COLOR = 24;
  g_HUD_AMMO = PlayerAmmo();
  if(g_HUD_AMMO < 0)
    g_HUD_AMMO = 0;

  g_HUD_SCORE = (LevelRunScore() / 10);
}


static
void
_level_step_hud_score(void)
{
  s32 score;
  int ammo;

  score = (LevelRunScore() / 10);
  if(g_HUD_SCORE < score)
    g_HUD_SCORE += (((score - g_HUD_SCORE) > 50) ? 50 : 1);
  else if(g_HUD_SCORE > score)
    g_HUD_SCORE -= (((g_HUD_SCORE - score) > 10) ? 10 : 1);

  ammo = PlayerAmmo();
  if(ammo < 0)
    {
      g_HUD_AMMO = 0;
      return;
    }

  if(ammo > 999)
    ammo = 999;

  if(g_HUD_AMMO < ammo)
    g_HUD_AMMO += (((ammo - g_HUD_AMMO) > 1) ? 2 : 1);
  else if(g_HUD_AMMO > ammo)
    g_HUD_AMMO -= (((g_HUD_AMMO - ammo) > 1) ? 2 : 1);
}


static
void
_level_step_hud_energy(void)
{
  static const int widths[3][5] =
    {
      {10, 20, 37, 50, 63},
      {15, 31, 47, 63, 63},
      {21, 42, 63, 63, 63}
    };
  static const int colors[3][5] =
    {
      {32, 32, 80, 17, 24},
      {32, 80, 17, 24, 24},
      {32, 17, 24, 24, 24}
    };
  int energy;
  int difficulty;
  int target;
  int tier;

  energy = player_energy();
  difficulty = MenuChosenDifficulty();
  if(difficulty > 2)
    difficulty = 2;

  tier = (energy / 8);
  target = 0;
  g_HUD_ENERGY_COLOR = 31;
  if(energy >= 0)
    {
      if(tier > 4)
        tier = 4;

      target = widths[difficulty][tier];
      g_HUD_ENERGY_COLOR = colors[difficulty][tier];

      if(tier == 0)
        g_HUD_ENERGY_COLOR = (32 + (g_HUD_FRAME & 15));
    }

  if(g_HUD_ENERGY_WIDTH < target)
    g_HUD_ENERGY_WIDTH++;
  else if(g_HUD_ENERGY_WIDTH > target)
    g_HUD_ENERGY_WIDTH--;
}


static
void
_level_step_hud_weapon(void)
{
  int weapon;
  int source_row;
  int failed = player_take_failed_weapon_select();

  // 4:351c..358c: a failed change shows14 frames of static. Its seeds advance
  // the generator that enemies share. The static itself is not drawn yet.
  if(g_HUD_WEAPON_STATIC > 0)
    {
      g_HUD_WEAPON_STATIC--;
      if(failed || (g_HUD_WEAPON_STATIC == 0))
        {
          g_HUD_WEAPON_STATIC = 0;
          _level_fill_hud_weapon();
          return;
        }
    }
  else if(failed)
    g_HUD_WEAPON_STATIC = 14;
  if(g_HUD_WEAPON_STATIC > 0)
    {
      (void)native_actor_random(0x3f80U);
      (void)native_actor_random(0x4e20U);
      return;
    }

  weapon = (player_weapon_type() + 1);
  if(weapon != g_HUD_WEAPON_TYPE)
    {
      g_HUD_WEAPON_TYPE = weapon;
      g_HUD_WEAPON_PHASE = 0;
      return;
    }

  if(g_HUD_WEAPON_PHASE >= HUD_WEAPON_ROWS)
    return;

  if(g_HUD_WEAPON_PHASE > 0)
    {
      if(g_HUD_WEAPON_HEAD == 0)
        g_HUD_WEAPON_HEAD = HUD_WEAPON_ROWS;

      g_HUD_WEAPON_HEAD--;
    }

  source_row = ((HUD_WEAPON_ROWS - 1) - g_HUD_WEAPON_PHASE);
  g_HUD_WEAPON_ROWS[g_HUD_WEAPON_HEAD] =
    (u16)((weapon << HUD_WEAPON_ID_SHIFT) | source_row);
  g_HUD_WEAPON_PHASE++;
}


// Original 4:32ab: completion and the 31-step life restore leave all three
// clock fields untouched. At zero only minutes and seconds are rewritten.
static
void
_level_step_hud_clock(void)
{
  s32 seconds;

  if((g_COMPLETION_PHASE != 0) || g_RESTORE_ACTIVE)
    return;
  seconds = _level_time_left();
  if(seconds > 0)
    g_HUD_COUNTDOWN_DIGIT = (GameNativeCountdownDivider() / 7U);
  if(seconds > 599)
    {
      sLevelDeadline -= (u32)(seconds - 599);
      seconds = 599;
    }
  g_HUD_COUNTDOWN_DISPLAY = (u32)((seconds < 0) ? 0 : seconds);
}


static
void
_level_step_hud(void)
{
  _level_step_hud_score();
  _level_step_hud_weapon();
  _level_step_hud_energy();
  _level_step_hud_clock();
  g_HUD_FRAME++;
}


// Scope proof: called after a successful PANEL base restore. Each original
// overlay starts at physical 0, phase 0, width 320, then returns to this same
// selected 324-wide view. Recording is off; the list owns no CELs in this pass.
static
const FontHudWords *
_level_hud_word_view(void)
{
  const LevelHudOverlay *overlay = &g_HUD_OVERLAY;
  u32 identity;
  u32 row;

  if(g_NATIVE_HW_RECORD_HUD)
    return NULL;
  if((overlay->words.glyphs == NULL) || !g_NATIVE_FRAME_PAINTING ||
     !g_NATIVE_HISTORY_BOUND || !g_NATIVE_HISTORY_LIVE || g_NATIVE_BONUS_ACTIVE ||
     (g_NATIVE_GRAPHICS_MODE != 2) ||
     g_NATIVE_RECORDING || g_NATIVE_FONT_QUEUE || (g_NATIVE_QUEUE_PASS != -1) ||
     (g_INDEXED_LIST != NULL) || !g_NATIVE_NIBBLE.seeded || !g_NATIVE_NIBBLE.begun ||
     (g_NATIVE_NIBBLE.terrain != NativeNibbleTerrain_NORMAL) ||
     g_NATIVE_NIBBLE.background || g_NATIVE_NIBBLE.history_only ||
     (g_NATIVE_NIBBLE.shadow != overlay->words.low) ||
     (g_NATIVE_NIBBLE.high != overlay->words.high) ||
     (g_NATIVE_NIBBLE.cache_owner != overlay->cache_owner) ||
     (g_TILE_BANK.generation != overlay->tile_generation) ||
     (EventSpriteBank()->generation != overlay->sprite_generation) ||
     (g_NATIVE_NIBBLE.page_origin != EventNativePageOrigin()) ||
     (g_NATIVE_NIBBLE.camera_x != sCamX) || (g_NATIVE_NIBBLE.camera_y != sCamY) ||
     (g_NATIVE_NIBBLE.phase != ((u32)sCamX & 3U)) || (g_NATIVE_NIBBLE.clip_width != 324U) ||
     ((u32)g_HUD_ENERGY_WIDTH > 63U) || (g_HUD_WEAPON_HEAD >= HUD_WEAPON_ROWS))
    return NULL;

  // Fixed aligned layouts below stay within rows 3..28 and x < 320. The
  // only dynamic extents are the energy prefix and the selected weapon rows.
  // Match the original whole-weapon shortcut: do not inspect unused rows.
  identity = g_HUD_WEAPON_ROWS[g_HUD_WEAPON_HEAD];
  if((identity >> HUD_WEAPON_ID_SHIFT) >= HUD_WEAPON_COUNT)
    return NULL;
  if((identity & HUD_WEAPON_ROW_MASK) != 0U)
    for(row = 0; row < HUD_WEAPON_ROWS; row++)
      {
        identity = g_HUD_WEAPON_ROWS[row];
        if(((identity >> HUD_WEAPON_ID_SHIFT) >= HUD_WEAPON_COUNT) ||
           ((identity & HUD_WEAPON_ROW_MASK) >= HUD_WEAPON_ROWS))
          return NULL;
      }
  return &overlay->words;
}


// Digit groups whose values are unchanged keep their retained hardware HUD
// commands: replay them by count instead of re-recording each glyph.
static
int
_level_hud_section_cached(u32 section_, u32 group_, u32 count_,
                           u32 a_, u32 b_, u32 c_)
{
  u32 key[3];

  if(!g_NATIVE_HW_RECORD_HUD)
    return 0;
  key[0] = a_;
  key[1] = b_;
  key[2] = c_;
  return native_hw_hud_replay(&g_NATIVE_HW, section_, group_, count_, key);
}


static
void
_level_hud_section_done(u32 section_)
{
  if(g_NATIVE_HW_RECORD_HUD)
    native_hw_hud_commit(&g_NATIVE_HW, section_);
}


static
void
HudDrawPanel(Item bmp_)
{
  const FontHudWords *words = _level_hud_word_view();
  u32 score;
  u32 lives;
  int ammo;

  if(g_NATIVE_HW_RECORD_HUD)
    native_hw_hud_panel_begin(&g_NATIVE_HW);
  font_begin_hud(bmp_);
  native_hw_hud_group(&g_NATIVE_HW, NativeHw_HUD_PANEL);

  native_hw_hud_group(&g_NATIVE_HW, NativeHw_HUD_SCORE);
  score = ((g_HUD_SCORE < 0) ? 0 : ((u32)g_HUD_SCORE * 10));
  if(!_level_hud_section_cached(0, NativeHw_HUD_SCORE, 8, score, 0, 0))
    {
      font_draw_hud_number(bmp_, 20, (GAME_VIEW_H + HUD_TOP_Y), score, 8, words);
      _level_hud_section_done(0);
    }
  native_hw_hud_group(&g_NATIVE_HW, NativeHw_HUD_CLOCK);
  if(!_level_hud_section_cached(1, NativeHw_HUD_CLOCK, 4, g_HUD_COUNTDOWN_DISPLAY,
                                g_HUD_COUNTDOWN_DIGIT, 0))
    {
      font_draw_hud_number(bmp_, 108, (GAME_VIEW_H + HUD_TOP_Y), (g_HUD_COUNTDOWN_DISPLAY / 60U), 1, words);
      font_draw_hud_number(bmp_, 120, (GAME_VIEW_H + HUD_TOP_Y), (g_HUD_COUNTDOWN_DISPLAY % 60U), 2, words);
      font_draw_hud_number(bmp_, 140, (GAME_VIEW_H + HUD_TOP_Y), g_HUD_COUNTDOWN_DIGIT, 1, words);
      _level_hud_section_done(1);
    }
  native_hw_hud_group(&g_NATIVE_HW, NativeHw_HUD_STABLE);
  lives = (u32)((PlayerLives() > 0) ? PlayerLives() : 0);
  if(!_level_hud_section_cached(2, NativeHw_HUD_STABLE, 5, lives, g_HUD_PLANET,
                                (u32)(kLevelTable[sLevelIndex].level + 1)))
    {
      font_draw_hud_number(bmp_, 108, (GAME_VIEW_H + HUD_LOW_Y), lives, 2, words);
      font_draw_hud_number(bmp_, 168, (GAME_VIEW_H + HUD_LOW_Y), g_HUD_PLANET, 2, words);
      font_draw_hud_number(bmp_, 188, (GAME_VIEW_H + HUD_LOW_Y),
                           (u32)(kLevelTable[sLevelIndex].level + 1), 1, words);
      _level_hud_section_done(2);
    }
  ammo = ((PlayerAmmo() < 0) ? -1 : g_HUD_AMMO);
  native_hw_hud_group(&g_NATIVE_HW, NativeHw_HUD_AMMO);
  if(!_level_hud_section_cached(3, NativeHw_HUD_AMMO, 3, (u32)ammo, 0, 0))
    {
      font_draw_hud_ammo(bmp_, GAME_VIEW_H, ammo, words);
      _level_hud_section_done(3);
    }
  native_hw_hud_group(&g_NATIVE_HW, NativeHw_HUD_ANIMATED);
  font_draw_hud_weapon(bmp_, GAME_VIEW_H, g_HUD_WEAPON_ROWS, g_HUD_WEAPON_HEAD, words);
  font_draw_hud_energy(bmp_, GAME_VIEW_H, g_HUD_ENERGY_WIDTH, g_HUD_ENERGY_COLOR, words);
  native_hw_hud_group(&g_NATIVE_HW, NativeHw_HUD_PANEL);
  font_end_hud();
  if(g_NATIVE_HW_RECORD_HUD)
    native_hw_hud_panel_end(&g_NATIVE_HW);
}

static
void
_level_restore_native_grid(void)
{
  const char *path = kLevelTable[sLevelIndex].jlv;
  u32 bytes = (((u32)gLevel.lw * gLevel.lh) * 2U);
  u8 header[14];
  FILE *file;

  _painter_demote();
  assert((gLevel.blob != NULL) && (gLevel.grid != NULL));
  file = fopen(path, "rb");
  if(file == NULL)
    game_asset_panic(path, "life grid open");
  if((fread(header, 1, sizeof(header), file) != sizeof(header)) ||
     (memcmp(header, gLevel.blob, sizeof(header)) != 0) ||
     (bytes > (gLevel.blobSize - sizeof(header))))
    game_asset_panic(path, "life grid owner identity");
  if(fread(gLevel.grid, 1, bytes, file) != bytes)
    game_asset_panic(path, "life grid short read");
  if(fclose(file) != 0)
    game_asset_panic(path, "life grid close");
  // Restored authored cells may differ from the live view and add sources.
  _level_stale_add((g_NATIVE_LAST_CAMERA_X - (s32)((u32)g_NATIVE_LAST_CAMERA_X & 3U)),
                   g_NATIVE_LAST_CAMERA_Y,
                   ((g_NATIVE_LAST_CAMERA_X - (s32)((u32)g_NATIVE_LAST_CAMERA_X & 3U)) +
                    PainterGeometry_PHYSICAL_WIDTH),
                   (g_NATIVE_LAST_CAMERA_Y + GAME_VIEW_H));
  g_LEVEL_DESTINATION_CLEAR_VALID = 0;
  if(g_PAINTER_LEASE)
    {
      u32 cell;

      memset(g_PAINTER_CACHE_REFS, 0, sizeof(g_PAINTER_CACHE_REFS));
      for(cell = 0U; cell < bytes; cell += 2U)
        if(gLevel.grid[cell] >= 240U)
          g_PAINTER_CACHE_REFS[gLevel.grid[cell] - 240U]++;
    }
}


// Original5:4519 restores the same mutable owner before this pass's contacts.
static
void
_level_reset_life(void)
{
  EventClearNativeActors();
  EventResetNativeCounters();
  _level_restore_native_grid();
  gLevel.water_base = g_WATER_INITIAL_BASE;
  gLevel.waterTarget = g_WATER_INITIAL_BASE;
  // Consumed completion/secret routes survive life loss in the original.
  g_CAMERA_LOOK_Y = 0;
  g_MESSAGE_Y = -30;
  _level_rearm_countdown();
  sFlashColor[0] = 0;
  sFlashColor[1] = 0;
  sFlashColor[2] = ((gLevel.nativeEnvironment[3] == 1) ? 255 : 0);
  _level_start_palette(31, 0);
  g_RESTORE_ACTIVE = 1;
  g_RESTORE_TICKS = 31;
}


// Original4af6 probes the live native body, before admission and player status.
void
LevelApplyNativeMapHazards(void)
{
  s32 left = (FIXTOI(sPlayer.x) - PLAYER_BODY_HALF_WIDTH);
  s32 top = (FIXTOI(sPlayer.y) - PLAYER_BODY_HEIGHT);
  s32 x;
  s32 y;
  u32 probe;
  u32 cell;

  if(top <= 0)
    return;
  for(probe = 0; probe < 4; probe++)
    {
      x = ((left + ((probe & 1U) ? 20 : 10)) >> 5);
      y = ((top + ((probe & 2U) ? 27 : 0)) >> 5);
      if((x < 0) || (y < 0) || (x >= gLevel.lw) || (y >= gLevel.lh))
        continue;
      cell = ((((u32)y * gLevel.lw) + (u32)x) * 2U);
      if((gLevel.grid[(cell + 1U)] & 127U) == 126U)
        {
          PlayerDamage(player_hit_points());
          return;
        }
    }
}


void
LevelStepNativePlayerStatus(void)
{
  if(g_COMPLETION_FADE != 0)
    g_COMPLETION_FADE++;
  if(!sTimerFired && !player_is_restoring() &&
     (g_COMPLETION_PHASE == 0) && (MenuChosenDifficulty() >= 2) &&
     (_level_time_left() <= 0))
    {
      sTimerFired = 1;
      g_MESSAGE = FONT_MESSAGE_TIME_UP;
      g_MESSAGE_Y = 83;
      g_MESSAGE_DELAY = 30;
      player_kill();
    }
  player_step_native_status();
  if(player_is_restoring() && !g_RESTORE_ACTIVE)
    _level_reset_life();
  if(PlayerTakeGameOver())
    {
      g_COMPLETION_REASON = 0;
      _level_begin_exit_fade(45, 31);
    }
}


static
void
_level_step_restore(void)
{
  if(!g_RESTORE_ACTIVE)
    return;
  g_RESTORE_TICKS--;
  if(g_RESTORE_TICKS != 0)
    return;
  player_restore_checkpoint();
  _level_rebase_camera(g_CHECKPOINT_CAMERA_X, g_CHECKPOINT_CAMERA_Y);
  g_CAMERA_IMPULSE_X = 0;
  g_CAMERA_IMPULSE_Y = 0;
  _painter_demote();
  _level_seed_native_terrain(0);
  EventAdmitNativeWindow();
  _level_rearm_countdown();
  sFlashColor[0] = 0;
  sFlashColor[1] = 0;
  sFlashColor[2] = 0;
  _level_start_palette(31, 1);
  g_RESTORE_ACTIVE = 0;
}


static
void
_level_step_teleport(void)
{
  if(g_RESTORE_ACTIVE || (g_NATIVE_FLASH_TICKS == 0))
    return;
  g_NATIVE_FLASH_TICKS--;
  if(g_NATIVE_FLASH_TICKS != 0)
    return;
  if(g_TELEPORT_PENDING)
    {
      player_restore_teleport(g_TELEPORT_X, g_TELEPORT_Y);
      _level_rebase_camera((g_TELEPORT_X - 146), (g_TELEPORT_Y - 78));
      _painter_demote();
      _level_seed_native_terrain(0);
      EventAdmitNativeWindow();
      g_TELEPORT_PENDING = 0;
    }

  _level_start_palette(31, 1);
}


void
LevelStepNativePlayerLook(int supported_, s32 dx_, u32 buttons_)
{
  if(PlayerIsDying())
    return;
  if((buttons_ & (ControlA | ControlC)) != 0)
    {
      LevelClearNativeCameraOffsets();
      return;
    }

  if((buttons_ & (ControlUp | ControlDown)) == 0)
    {
      LevelClearNativeCameraOffsets();
      return;
    }

  if((buttons_ & ControlDown) && supported_)
    g_CAMERA_LOOK_TICKS = (s16)(g_CAMERA_LOOK_TICKS + 1);
  if((buttons_ & ControlUp) && (dx_ == 0))
    g_CAMERA_LOOK_TICKS = (s16)(g_CAMERA_LOOK_TICKS - 1);
  if(g_CAMERA_LOOK_TICKS < -60)
    g_CAMERA_LOOK_Y -= 2;
  else if(g_CAMERA_LOOK_TICKS > 60)
    g_CAMERA_LOOK_Y += 2;
  if(g_CAMERA_LOOK_Y < -74)
    g_CAMERA_LOOK_Y = -74;
  else if(g_CAMERA_LOOK_Y > 60)
    g_CAMERA_LOOK_Y = 60;
}


/*
 * Simulation step: player, events, hazards, timer, and the
 * completion checks. Paused frames skip this entirely but still
 * redraw a complete frame into the next presentation buffer.
 */
static
s32
_level_time_left(void)
{
  return (s16)(sLevelDeadline - GameNativeCountdown());
}


void
LevelNativeClockSuspend(void)
{
  if((gLevel.blob == NULL) || g_LOAD_PENDING)
    {
      g_NATIVE_PAUSE_CLOCK_LIVE = 0;
      return;
    }
  if(!g_NATIVE_PAUSE_CLOCK_LIVE || (g_NATIVE_PAUSE_GENERATION != g_LEVEL_GENERATION))
    {
      g_NATIVE_PAUSE_COUNTDOWN = GameNativeCountdown();
      g_NATIVE_PAUSE_DIVIDER = GameNativeCountdownDivider();
      g_NATIVE_PAUSE_GENERATION = g_LEVEL_GENERATION;
      g_NATIVE_PAUSE_CLOCK_LIVE = 1;
    }
}


void
LevelNativeClockResume(void)
{
  if(g_NATIVE_PAUSE_CLOCK_LIVE &&
     (g_NATIVE_PAUSE_GENERATION == g_LEVEL_GENERATION) &&
     (gLevel.blob != NULL) && !g_LOAD_PENDING)
    {
      sLevelDeadline += (GameNativeCountdown() - g_NATIVE_PAUSE_COUNTDOWN);
      GameRestoreNativeCountdownDivider(g_NATIVE_PAUSE_DIVIDER);
    }
  g_NATIVE_PAUSE_CLOCK_LIVE = 0;
}


static
void
_level_snapshot_tally(void)
{
  s32 denominator;
  s32 remaining;
  int difficulty = MenuChosenDifficulty();

  if(difficulty > 2)
    difficulty = 2;
  denominator = gLevel.nativeEnemies[difficulty];
  if(denominator < 0)
    denominator = 100;
  if((EventNativeKills() != 0) && (denominator > 0))
    g_COMPLETION_ENEMIES = ((s32)(u16)(EventNativeKills() * 100U) / denominator);
  denominator = gLevel.nativeItems;
  if(denominator > 0)
    g_COMPLETION_ITEMS = ((s32)(s16)(EventNativeItems() * 100U) / denominator);
  if(g_COMPLETION_ENEMIES >= 100)
    {
      g_COMPLETION_ENEMIES = 100;
      g_COMPLETION_PERFECT += 1000;
    }

  if(g_COMPLETION_ITEMS >= 100)
    {
      g_COMPLETION_ITEMS = 100;
      g_COMPLETION_PERFECT += 1000;
    }

  remaining = _level_time_left();
  g_COMPLETION_TIME = ((remaining > 540) ? 1000 : ((remaining / 60) * 100));
}


static
void
_level_finish_tally(int skip_)
{
  int diamond = EventDiamondTaken();

  g_COMPLETION_PHASE = 3;
  _level_begin_exit_fade(40, 31);
  g_COMPLETION_REASON = (diamond ? 9 : 2);
  if(diamond)
    sfx_play_original(gLevel.nativeEnvironment[13]);
  if(skip_ || !diamond)
    sfx_play_original(gLevel.nativeEnvironment[10]);
}


static
int
_level_drain_tally(s32 *pool_)
{
  s32 amount;

  if(*pool_ <= 0)
    return 0;
  amount = ((*pool_ > 50) ? 10 : 1);
  *pool_ -= amount;
  EventAddScore((int)amount);
  return 1;
}


static
int
_level_advance_percent(s32 *progress_, s32 target_)
{
  s32 gap = (target_ - *progress_);

  if(gap <= 0)
    return 0;
  *progress_ += ((gap > 5) ? 5 : 1);
  return 1;
}


static
void
_level_step_tally(void)
{
  int changed;

  if(g_COMPLETION_PHASE != 2)
    return;
  g_COMPLETION_AGE++;
  g_COMPLETION_CADENCE++;
  if(g_COMPLETION_CADENCE <= 2)
    return;
  g_COMPLETION_CADENCE = 0;
  changed = _level_drain_tally(&g_COMPLETION_TIME);
  changed |= _level_drain_tally(&g_COMPLETION_PERFECT);
  changed |= _level_advance_percent(&g_COMPLETION_ENEMY_PROGRESS, g_COMPLETION_ENEMIES);
  changed |= _level_advance_percent(&g_COMPLETION_ITEM_PROGRESS, g_COMPLETION_ITEMS);
  if(changed)
    sfx_play_original(gLevel.nativeEnvironment[9]);
  else if(g_COMPLETION_AGE > 180)
    _level_finish_tally(0);
}


static
void
_level_skip_tally(void)
{
  if((g_COMPLETION_ACTION_PENDING == 0) ||
     (g_COMPLETION_PHASE != 2) || (g_COMPLETION_AGE <= 140) || PlayerIsDying())
    return;
  if(g_COMPLETION_TIME > 0)
    EventAddScore((int)g_COMPLETION_TIME);
  if(g_COMPLETION_PERFECT > 0)
    EventAddScore((int)g_COMPLETION_PERFECT);
  g_COMPLETION_TIME = 0;
  g_COMPLETION_PERFECT = 0;
  g_COMPLETION_ENEMY_PROGRESS = g_COMPLETION_ENEMIES;
  g_COMPLETION_ITEM_PROGRESS = g_COMPLETION_ITEMS;
  _level_finish_tally(1);
}


static
int
_level_route_index(u8 level_, u8 world_)
{
  int index;

  if((level_ == 99) && (world_ == 99))
    return -1;
  for(index = 0; index < LEVEL_COUNT; index++)
    {
      if((kLevelTable[index].level == level_) && (kLevelTable[index].world == world_))
        return index;
    }

  game_asset_panic(kLevelTable[sLevelIndex].jlv, "native destination identity");
  return -1;
}


static
GameState
_level_play_postrun_scene(const char *name_, int stage_)
{
  u32 length = 0;

  strcpy(g_ENDING_PREFIX, "Jazz/");
  while((name_[length] != 0) && (name_[length] != '.'))
    {
      if(length >= (sizeof(g_ENDING_PREFIX) - 6U))
        game_asset_panic(name_, "native scene prefix extent");
      g_ENDING_PREFIX[(5U + length)] =
        (((name_[length] >= 'A') && (name_[length] <= 'Z')) ?
         (name_[length] + ('a' - 'A')) : name_[length]);
      length++;
    }

  g_ENDING_PREFIX[(5U + length)] = 0;
  g_ENDING_STAGE = stage_;
  return GS_ENDSCREEN;
}


static
GameState
_level_adopt_route(void)
{
  // This CD has no DEAD.0SC: retail 7:3155 returns on its failed open,
  // without playing a scene. Required published scenes still fail closed.
  if((PlayerLives() < 0) || (g_POSTRUN_NEXT < 0))
    return _level_finish_episode(g_ENDING_SCORE);
  LevelQueueAdvance(g_POSTRUN_NEXT);
  if(kLevelTable[g_POSTRUN_NEXT].world != g_POSTRUN_PREVIOUS_WORLD)
    {
      PlanetSetWorld(kLevelTable[g_POSTRUN_NEXT].world);
      return GS_PLANET;
    }

  g_ENTRY_PENDING = 1;
  return GS_LEVEL;
}


static
GameState
_level_continue_postrun(void)
{
  if(g_POSTRUN_REASON == 9)
    {
      g_BONUS_WON = 0;
      LevelQueueAdvance(g_POSTRUN_NEXT);
      BonusQueueMap(level_bonus_map());
      return GS_BONUS;
    }

  if((g_POSTRUN_REASON == 2) && (g_POSTRUN_PREVIOUS_WORLD == 18) &&
     (g_COMPLETION_NEXT_LEVEL == 99) && (g_COMPLETION_NEXT_WORLD == 99))
    {
      if(g_CHEATED)
        return _level_play_postrun_scene("CHEAT.0SC", 2);
      return _level_play_postrun_scene("ENDE1", 3);
    }

  return _level_adopt_route();
}


// DOS restarts the lost level with a new score, three lives and no weapons.
// The HUD world number, difficulty and next bonus map carry over.
static
GameState
_level_restart_after_loss(void)
{
  if(SceneDeclined())
    return _level_finish_episode(g_ENDING_SCORE);
  player_begin_run();
  sRunScore = 0;
  g_POSTRUN_REASON = 0;
  LevelQueueAdvance(sLevelIndex);
  g_ENTRY_PENDING = 1;
  return GS_LEVEL;
}


static
int
_level_order_required(void)
{
  int index;

  for(index = 0; index < LEVEL_COUNT; index++)
    {
      if((kLevelTable[index].level == 0) &&
         ((kLevelTable[index].world == 4) || (kLevelTable[index].world == 10)))
        return 0;
    }

  return 1;
}


static
void
_level_start_postrun(void)
{
  if(LevelIsDemo())
    {
      // Attract playback never enters campaign scoring, a Bonus or the next map.
      gGame.state = GS_MENU;
      return;
    }

  g_ENDING_SCORE = LevelRunScore();
  g_POSTRUN_REASON = g_COMPLETION_REASON;
  g_POSTRUN_PREVIOUS_WORLD = kLevelTable[sLevelIndex].world;
  g_POSTRUN_NEXT = _level_route_index(g_COMPLETION_NEXT_LEVEL, g_COMPLETION_NEXT_WORLD);
  if((g_POSTRUN_REASON == 5) || (g_POSTRUN_REASON == 6))
    g_POSTRUN_PREVIOUS_WORLD = g_COMPLETION_NEXT_WORLD;
  if(PlayerLives() < 0)
    {
      gGame.state = _level_play_postrun_scene("CONTINUE.0SC", LEVEL_STAGE_CONTINUE);
      return;
    }

  g_POSTRUN_AUTHORED_SCENE = kLevelTable[sLevelIndex].end_scene;
  if(((g_POSTRUN_REASON == 2) || (g_POSTRUN_REASON == 9)) &&
     (g_POSTRUN_AUTHORED_SCENE[0] != 0))
    gGame.state = _level_play_postrun_scene(g_POSTRUN_AUTHORED_SCENE, 1);
  else
    gGame.state = _level_continue_postrun();
}


static
void
_level_begin_exit_fade(u32 counter_, u32 duration_)
{
  if(g_COMPLETION_FADE == 0)
    audio_transition_begin(AUDIO_NATIVE_MUSIC_LEVEL, AUDIO_NATIVE_SFX_LEVEL);
  g_COMPLETION_FADE = counter_;
  sFlashColor[0] = 0;
  sFlashColor[1] = 0;
  sFlashColor[2] = 0;
  _level_start_palette(duration_, 0);
  g_EXIT_WORLD_STOPPED = 0;
}


// Both endpoints are the original palette and the one native constant RGB buffer.
static
void
_level_start_palette(u32 duration_, int from_constant_)
{
  assert(duration_ > 0U);
  g_TNT_REVERSE_TICKS = 0;
  NativePaletteBeginConstant(&g_TILE_PALETTE,
                             (sFlashColor[0] >> 2),
                             (sFlashColor[1] >> 2),
                             (sFlashColor[2] >> 2),
                             duration_, from_constant_);
  g_EXIT_PALETTE_STEP = 0;
  g_EXIT_PALETTE_DISPLAY_STEP = 0;
  g_EXIT_PALETTE_DURATION = duration_;
  g_NATIVE_PALETTE_ACTIVE = 1;
}


static
void
_level_step_exit_palette(int blocking_)
{
  if(!NativePaletteActive(&g_TILE_PALETTE))
    {
      g_NATIVE_PALETTE_ACTIVE = 0;
      return;
    }
  g_EXIT_PALETTE_DISPLAY_STEP = g_TILE_PALETTE.progress;
  NativePaletteStep(&g_TILE_PALETTE, blocking_);
  g_EXIT_PALETTE_STEP = g_TILE_PALETTE.progress;
  g_EXIT_PALETTE_DURATION = g_TILE_PALETTE.duration;
  g_NATIVE_PALETTE_ACTIVE = NativePaletteActive(&g_TILE_PALETTE);
}


static
void
_level_step_exit_cleanup(void)
{
  if(g_NATIVE_PALETTE_ACTIVE)
    {
      audio_transition_step(AudioTransitionStage_PALETTE);
      _level_step_exit_palette(1);
    }
  else if(!audio_transition_is_done())
    audio_transition_step(AudioTransitionStage_CLEANUP);
  if(!g_NATIVE_PALETTE_ACTIVE && audio_transition_is_done())
    _level_start_postrun();
}



static
u32
_level_demo_buttons(u8 macro_)
{
  u32 buttons = 0;

  if((macro_ & 3U) == 0U)
    buttons |= ControlLeft;
  else if((macro_ & 3U) == 2U)
    buttons |= ControlRight;

  if(((macro_ >> 2) & 3U) == 0U)
    buttons |= ControlUp;
  else if(((macro_ >> 2) & 3U) == 2U)
    buttons |= ControlDown;

  // 5:6dbc..6de6: 10 sets fire (e230), 20 weapon change (e232), 40 jump (e231).
  if((macro_ & 0x10U) != 0U)
    buttons |= ControlC;
  if((macro_ & 0x20U) != 0U)
    buttons |= ControlB;
  if((macro_ & 0x40U) != 0U)
    buttons |= ControlA;

  return buttons;
}

static
void
LevelSim(void)
{
  u32 completed_tick;
  u32 buttons = gGame.padButtons;
  u32 pressed = gGame.padPressed;
  u32 macro;
  int weapon;
#ifdef JAZZ_PROFILE
  u32 profile_sim_start = _level_profile_now();
  u32 profile_paint_start;
  u32 profile_palette_start;
#endif
  if(GameIsPaused())
    {
      EventBeginFrame();
      return;
    }

  if(g_EXIT_WORLD_STOPPED)
    {
      EventBeginFrame();
      _level_step_exit_cleanup();
      return;
    }


  if(sDemoMacro != NULL)
    {
      // 5:6d7b samples the tape every fourth tick; its globals hold in between.
      weapon = 0;
      buttons = sDemoPreviousButtons;
      if(player_accepts_input() && ((sLevelFrames & 3U) == 1U))
        {
          buttons = 0;
          if(sDemoPlayback)
            {
              macro = sDemoMacro[sDemoIndex];
              sDemoIndex = ((sDemoIndex + 1U) & (LEVEL_DEMO_TAPE_BYTES - 1U));
              buttons = _level_demo_buttons(macro);
              weapon = ((buttons & ControlB) != 0U);
              if((macro & 0x80U) != 0U)
                {
                  // 5:6df2 plus5:8d0e/5:8e8c: 50 increments through64, then menu.
                  sDemoPlayback = 0;
                  sDemoFinish = LEVEL_DEMO_TERMINAL_BEGIN;
                }
            }
        }

      pressed = (buttons & ~sDemoPreviousButtons);
      sDemoPreviousButtons = buttons;
      player_hold_tape_buttons(((buttons & ControlA) != 0U), weapon);
    }

  g_COMPLETION_ACTION_PENDING |= (pressed & ControlC);
  LevelAdvanceWater();
  if(g_TNT_REVERSE_TICKS != 0U)
    {
      g_TNT_REVERSE_TICKS--;
      if(g_TNT_REVERSE_TICKS == 0U)
        NativePaletteRestore(&g_TILE_PALETTE, 31);
    }
  _level_step_restore();
  _level_step_teleport();
  _level_skip_tally();
  g_COMPLETION_ACTION_PENDING = 0;

  sLevelFrames++;
  PlayerUpdate(&sPlayer, &gLevel, buttons);
  EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  BulletsUpdate();
  LevelEndNativeTick();


  _level_step_hud();
  if(g_MESSAGE_Y > -20)
    {
      g_MESSAGE_DELAY -= (s32)(EventNativeTick() & 1U);
      if(g_MESSAGE_DELAY < 0)
        g_MESSAGE_Y += g_MESSAGE_DELAY;
      if(g_MESSAGE_Y < -19)
        g_MESSAGE_Y = -20;
    }

  _level_step_tally();
  completed_tick = EventNativeTick();
  g_NATIVE_CAMERA_WATER_Y = FIXTOI(gLevel.waterY);
#ifdef JAZZ_PROFILE
  g_PROFILE_SIM_US += (_level_profile_now() - profile_sim_start);
  ++g_PROFILE_SIM_FRAMES;
  profile_paint_start = _level_profile_now();
#endif
  _level_paint_native_frame();
#ifdef JAZZ_PROFILE
  g_PROFILE_PAINT_US += (_level_profile_now() - profile_paint_start);
  profile_palette_start = _level_profile_now();
#endif
  NativePaletteAnimation(&g_TILE_PALETTE, (GameGetColorAnimation() != 2));
  NativePaletteCycle(&g_TILE_PALETTE, EventNativeAccelerationGate());
  NativePaletteWater(&g_TILE_PALETTE, FIXTOI(gLevel.waterY));
  // Explicit80386 LOW reference profile gates environment, never the fade path.
  if(GameGetDetail() != 2)
    NativePaletteEnvironment(&g_TILE_PALETTE, g_NATIVE_SKY_UPDATE,
                               sCamX, sCamY, EventNativeTick());
  if(g_COMPLETION_FADE != 0)
    audio_transition_step(AudioTransitionStage_WORLD);
  _level_step_exit_palette(0);
#ifdef JAZZ_PROFILE
  g_PROFILE_PALETTE_US += (_level_profile_now() - profile_palette_start);
#endif
  if(g_COMPLETION_FADE > 64)
    {
      g_EXIT_WORLD_STOPPED = 1;
      if(!g_NATIVE_PALETTE_ACTIVE && audio_transition_is_done())
        _level_start_postrun();
    }
  g_NATIVE_LAST_PAINT_TICK = completed_tick;
  if(GameNativePausePending())
    {
      GameCommitNativePause();
      if(GameIsPaused())
        LevelNativeClockSuspend();
    }

  if(sDemoFinish != 0U)
    {
      sDemoFinish++;
      if(sDemoFinish > LEVEL_DEMO_TERMINAL_END)
        gGame.state = GS_MENU;
    }
#ifdef JAZZ_PROFILE
  if((g_PROFILE_SIM_FRAMES % 180U) == 0U)
    {
      kprintf("LDPROF sim=%lu paint=%lu palette=%lu frames=%lu\n",
              (unsigned long)g_PROFILE_SIM_US,
              (unsigned long)g_PROFILE_PAINT_US,
              (unsigned long)g_PROFILE_PALETTE_US,
              (unsigned long)g_PROFILE_SIM_FRAMES);
      kprintf("LDPROF ld-hw=%lu ld-sw=%lu ld-frames=%lu/%lu\n",
              (unsigned long)g_PROFILE_LD_HARDWARE_US,
              (unsigned long)g_PROFILE_LD_SOFTWARE_US,
              (unsigned long)g_PROFILE_LD_HARDWARE_FRAMES,
              (unsigned long)g_PROFILE_LD_SOFTWARE_FRAMES);
      kprintf("PATHPROF seed=%lu replay=%lu row=%lu col=%lu oth=%lu\n",
              (unsigned long)g_SEED_CALLS, (unsigned long)g_REPLAY_CALLS,
              (unsigned long)g_SPAN_ROW, (unsigned long)g_SPAN_COLUMN,
              (unsigned long)g_SPAN_OTHER);
      g_SEED_CALLS = 0U;
      g_REPLAY_CALLS = 0U;
      g_SPAN_ROW = 0U;
      g_SPAN_COLUMN = 0U;
      g_SPAN_OTHER = 0U;
      g_PROFILE_SIM_US = 0U;
      g_PROFILE_PAINT_US = 0U;
      g_PROFILE_PALETTE_US = 0U;
    }
#endif
}

void
LevelStep(void)
{
  LevelSim();
}


void
LevelEndNativeTick(void)
{
  if(EventNativeSteps() == 0)
    return;
  BossEndNativeTick();
  player_step_native_effects();
}




// Skip terrain backdrop prefill only for tiles with full original index coverage.
// Edge patches and key127 holes retain their actual background indices.
static
int
_level_is_opaque_view(s32 left_, s32 top_, s32 right_, s32 bottom_)
{
  s32 row;
  s32 column;
  const u8 *cell;

  if((left_ < 0) || (top_ < 0) || (right_ >= gLevel.lw) || (bottom_ >= gLevel.lh))
    return 0;
  for(row = top_; row <= bottom_; row++)
    {
      cell = (gLevel.grid + (((row * gLevel.lw) + left_) * 2));
      for(column = left_; column <= right_; column++)
        {
          if(g_TILE_OPAQUE[g_TILE_SOURCE[*cell]] == 0)
            return 0;
          cell += 2;
        }
    }

  return 1;
}

static
void
_level_publish_sprite(u16 sprite_, s32 world_x_, s32 world_y_, u32 mode_, u32 flags_)
{
  IndexedCelMember member;
  IndexedCelStatus status;
  u32 width = 0;
  u32 source_class = 0;

  status = EventSpriteMember(sprite_, &member);
  if(status == IndexedCelStatus_OK)
    {
      width = member.width;
      source_class = ((member.flags & IndexedCel_MEMBER_MASKED) ? 2U : 1U);
    }
  else if(status != IndexedCelStatus_ABSENT)
    _level_indexed_require(status, "native special original SPRi geometry");
  _level_publish_geometry(world_x_, world_y_, width, EventSpriteHeight(sprite_),
                            source_class, mode_, flags_);
}


// Original FC horizontal/vertical rejection: the replacement starts 4 pixels
// left of its actor home and spans 8 quads by 32 rows.
static
int
_level_tile_command_visible(s32 world_x_, s32 world_y_, s32 camera_x_, s32 camera_y_)
{
  s32 world_left = (world_x_ - 4);
  s32 fine = (camera_x_ & 3);
  s32 native_x = ((((world_left - (s32)((u32)world_left & 3U)) / 4)) -
                  ((camera_x_ - fine) / 4));

  return ((native_x <= (fine ? 80 : 79)) && ((native_x + 8) > 0) &&
          ((world_y_ - camera_y_) < 167) && (((world_y_ - camera_y_) + 32) > 0));
}


// FC writes the replicated indexed planes. A hardware frame would drop it, so
// any visible command this paint routes the whole frame to software.
static
int
_level_frame_has_tile_command(void)
{
  u32 cursor = 0U;
  s32 x;
  s32 y;

  while(BulletNextNativeTile(&cursor, &x, &y))
    {
      if(_level_tile_command_visible(x, y, sCamX, sCamY))
        return 1;
    }

  return 0;
}

static
void
_level_restore_fc_seed_terrain(void)
{
  u32 cursor = 0U;
  s32 world_x;
  s32 world_y;
  NativeTerrainTile member;
  NativeNibbleBlit blit;
  u8 source;
  int begun = 0;

  if(!g_LEVEL_FC_SEED_ACTIVE)
    return;
  while(BulletNextNativeTile(&cursor, &world_x, &world_y))
    {
      if(!_level_tile_command_visible(world_x, world_y, sCamX, sCamY) ||
         !_level_fc_seed_source(world_x, world_y, &source))
        continue;
      if(!begun)
        {
          _level_nibble_require(native_nibble_begin(&g_NATIVE_NIBBLE,
                                                    _level_background_origin(),
                                                    sCamX, sCamY),
                                "FC seed background source origin");
          _level_nibble_require(native_nibble_set_width(&g_NATIVE_NIBBLE, 336),
                                "FC seed source-clipped physical extent");
          _level_nibble_require(native_nibble_terrain(&g_NATIVE_NIBBLE,
                                                      NativeNibbleTerrain_TILE_COMMAND,
                                                      g_NATIVE_CAMERA_WATER_Y),
                                "FC seed strict prior-water source policy");
          begun = 1;
        }
      blit.x = ((s32)((u32)world_x & ~((u32)TILE_SIZE - 1U)) - sCamX);
      blit.y = (world_y - sCamY);
      blit.source_x = 0;
      blit.source_y = 0;
      blit.width = TILE_SIZE;
      blit.rows = TILE_SIZE;
      blit.repeat_x = 1;
      blit.material = 0;
      _level_fill_native(blit.x, blit.y, TILE_SIZE, TILE_SIZE, 31);
      _level_tile_member(source, &member);
      _level_nibble_require(native_nibble_stamp_terrain_tile(&g_NATIVE_NIBBLE,
                                                            &member, &blit),
                            "FC pre-seed cell terrain");
    }
  if(begun)
    {
      _level_nibble_require(native_nibble_begin(&g_NATIVE_NIBBLE,
                                                EventNativePageOrigin(), sCamX, sCamY),
                            "FC seed selected page restore");
      _level_nibble_require(native_nibble_terrain(&g_NATIVE_NIBBLE,
                                                  NativeNibbleTerrain_NORMAL, 0),
                            "FC seed sprite policy restore");
    }
}


void
LevelDrawNativeTileCommand(Item bitmap_, u16 tile_, s32 world_x_, s32 world_y_,
                           s32 camera_x_, s32 camera_y_)
{
  NativeTerrainTile member;
  NativeNibbleBlit blit;
  s32 world_left = (world_x_ - 4);
  s32 fine = (camera_x_ & 3);
  s32 camera_quarter = ((camera_x_ - fine) / 4);
  s32 native_x = ((world_left - (s32)((u32)world_left & 3U)) / 4) - camera_quarter;
  s32 original_x = native_x;
  s32 right_test = (fine ? 80 : 79);
  s32 right_end = (right_test + 2);
  s32 width = 8;
  u32 source_x = 0;
  Err graphics_error;
  NativePresentStatus present_status;

  if(g_NATIVE_QUEUE_PASS > 0)
    return;
  assert(tile_ < 256U);
  _level_publish_sprite(tile_, world_left, world_y_, 0xFCU, 0);
  if(!_level_tile_command_visible(world_x_, world_y_, camera_x_, camera_y_))
    return;
  if(native_x < 0)
    {
      source_x = (u32)(-native_x * 4);
      width += native_x;
      native_x = 0;
    }
  if((original_x + width) > right_end)
    width = (right_end - original_x);
  _painter_demote();
  // The replacement persists in all three replicas until its words redraw.
  _level_stale_add((world_left - (s32)((u32)world_left & 3U)), world_y_,
                   ((world_left - (s32)((u32)world_left & 3U)) + 32), (world_y_ + 32));
  _level_tile_member(g_TILE_SOURCE[tile_], &member);
  _level_nibble_require(native_nibble_begin(&g_NATIVE_NIBBLE,
                                            _level_background_origin(),
                                            camera_x_, camera_y_),
                         "FC background source origin");
  _level_nibble_require(native_nibble_set_width(&g_NATIVE_NIBBLE, 336),
                         "FC source-clipped physical extent");
  _level_nibble_require(native_nibble_terrain(&g_NATIVE_NIBBLE,
                                              NativeNibbleTerrain_TILE_COMMAND,
                                              g_NATIVE_CAMERA_WATER_Y),
                         "FC strict prior-water source policy");
  blit.x = ((native_x * 4) - fine);
  blit.y = (world_y_ - camera_y_);
  blit.source_x = source_x;
  blit.source_y = 0;
  blit.width = (u32)(width * 4);
  blit.rows = 32;
  blit.repeat_x = 1;
  blit.material = 0;
  _level_fill_native(blit.x, blit.y, (s32)blit.width, 32, 31);
  _level_nibble_require(native_nibble_stamp_terrain_tile(&g_NATIVE_NIBBLE,
                                                        &member, &blit),
                         "FC canonical tile replacement");
  _level_nibble_require(native_nibble_begin(&g_NATIVE_NIBBLE,
                                            EventNativePageOrigin(),
                                            camera_x_, camera_y_),
                         "restore selected page after FC");
  _level_nibble_require(native_nibble_terrain(&g_NATIVE_NIBBLE,
                                              NativeNibbleTerrain_NORMAL, 0),
                         "restore selected sprite policy after FC");
  if(!g_NATIVE_FRAME_PAINTING)
    {
      present_status = _level_present_full_history(&graphics_error, bitmap_, 0);
      if(present_status != NativePresentStatus_OK)
        {
          kprintf("native FC presentation status=%d SDK=%d\n", present_status, graphics_error);
          game_asset_panic("Jazz/FC", "required full-index presentation");
        }
    }
}


static
void
_level_queue_animation(Item bitmap_, u16 animation_, u8 phase_,
                         s32 world_x_, s32 world_y_, u32 flags_, u32 material_)
{
  IndexedCelList list;
  IndexedCelMember member;
  IndexedCelStatus status;
  AnimFrameRec frame;
  const u8 *info;
  u32 link;
  s32 x = (world_x_ - sCamX);
  s32 y = (world_y_ - sCamY);

  if((g_NATIVE_QUEUE_PASS >= 0) &&
     ((flags_ & 0x80U) != (u32)g_NATIVE_QUEUE_PASS))
    return;
  LevelBeginIndexedList(&list, bitmap_);
  LevelSetIndexedQueueFlags(&list, flags_);
  for(link = 0; link <= 9U; link++)
    {
      if(EventAnimLength(animation_) == 0)
        break;
      if(LevelAnimFrame(animation_, phase_, &frame))
        {
          status = EventSpriteMember(frame.sprite, &member);
          if(status == IndexedCelStatus_OK)
            _level_append_indexed(&list, &member, (x + (frame.ox * 4)), (y + frame.oy),
                                   0, member.height, 1, material_, (flags_ == 0U));
          else if(status == IndexedCelStatus_ABSENT)
            _level_publish_geometry((x + sCamX + (frame.ox * 4)),
                                      (y + sCamY + frame.oy), 0, 0, 0,
                                      ((u32)(x + sCamX) & 3U), flags_);
          else
            _level_indexed_require(status, "queued original ANIM member");
        }
      info = EventAnimInfo(animation_);
      if((info == NULL) || (info[2] == 0))
        break;
      x += ((s32)(s8)info[3] * 4);
      y += (s8)info[4];
      animation_ = info[2];
    }
  LevelEndIndexedList(&list);
}


static
void
_level_queue_hero(Item bitmap_)
{
  u16 animation;
  u8 phase;
  s32 x;
  s32 y;

  if(player_native_draw_pose(&animation, &phase, &x, &y))
    _level_queue_animation(bitmap_, animation, phase, x, y, 0,
                            (player_native_hurt_flash() ? NativeNibbleMaterial_HURT : 0));
}


static
void
_level_copy_native_panel(void)
{
  u16 page = g_NATIVE_NIBBLE.page_origin;
  s32 camera_x = g_NATIVE_NIBBLE.camera_x;
  s32 camera_y = g_NATIVE_NIBBLE.camera_y;
  u32 row;
  const u16 *source = g_HUD_PANEL_WORDS;
  u16 *low;
  u16 *high;

  _level_nibble_require(native_nibble_begin(&g_NATIVE_NIBBLE, 0, 0, 0),
                         "native panel physical origin");
  _level_nibble_require(native_nibble_set_width(&g_NATIVE_NIBBLE, 320),
                         "native panel visible80 columns");
  // Only80 quads/row are restored live. The last four seeded words, BB08 cache,
  // dirty records and palette owners are outside this immutable source copy.
  // Keep the original begin/width/begin sequence and its complete state effects.
  if(source == NULL)
    _level_indexed_require(font_panel_copy(g_NATIVE_NIBBLE.shadow,
                                          g_NATIVE_NIBBLE.high,
                                          NativeNibble_HIGH_WORDS,
                                          HUD_PANEL_WORDS,
                                          LEVEL_HUD_PANEL_VISIBLE_WORDS),
                           "native per-frame QPN3 PANEL copy");
  else
    {
      low = g_NATIVE_NIBBLE.shadow;
      high = g_NATIVE_NIBBLE.high;
      for(row = 0; row < HUD_PANEL_ROWS; row++)
        {
          memcpy(low, source, LEVEL_HUD_PANEL_VISIBLE_WORDS * sizeof(u16));
          memcpy(high, (source + LEVEL_HUD_PANEL_PLANE_WORDS),
                 LEVEL_HUD_PANEL_VISIBLE_WORDS * sizeof(u16));
          low += HUD_PANEL_WORDS;
          high += HUD_PANEL_WORDS;
          source += LEVEL_HUD_PANEL_VISIBLE_WORDS;
        }
    }
  _level_nibble_require(native_nibble_begin(&g_NATIVE_NIBBLE, page, camera_x, camera_y),
                         "restore selected page after PANEL");
}


static
void
_level_native_orb(void)
{
  NativeTerrainTile member;
  NativeNibbleForeground rect;
  u32 tile;

  if((GameGetDetail() != 0) || (gLevel.skyOrbFlag != 1))
    return;
  tile = (gLevel.skyOrbTile + ((u32)sCamX & 3U));
  if(tile >= 256U)
    game_asset_panic("Jazz/orb", "source tile identity");
  _level_publish_geometry(((sCamX & ~3) + 256), (sCamY + 20),
                            32, 32, 1, 0xFFU, 0);
  _level_tile_member(g_TILE_SOURCE[tile], &member);
  rect.destination = (u16)(EventNativePageOrigin() + (84U * 20U) + 64U);
  rect.source_x = 0;
  rect.source_y = 0;
  rect.width_quads = 8;
  rect.height = 28;
  rect.op = NativeNibbleForegroundOp_ORB_DEST_GE127;
  _level_nibble_require(native_nibble_foreground_terrain_tile(&g_NATIVE_NIBBLE, &member, &rect),
                         "native conditional28-row orb");
}


static
void
_level_tally_view(NativeTallyView *view_)
{
  view_->phase = g_COMPLETION_PHASE;
  view_->time = g_COMPLETION_TIME;
  view_->enemies = g_COMPLETION_ENEMIES;
  view_->items = g_COMPLETION_ITEMS;
  view_->perfect = g_COMPLETION_PERFECT;
  view_->score = (LevelRunScore() / 10);
}


extern void native_water_rect_armv3(u16 *high_, u32 width_, u32 height_);


// CEL water needs HIGH4 only at its repaired surface row. Unsupported record
// geometry retains the complete queued-rectangle pass and its public checks.
static
int
_level_native_cel_water_marks(s32 water_)
{
  const NativeNibbleRecordPage *page = &g_NATIVE_RECORD_PAGES[g_NATIVE_RECORD_PAGE];
  u32 index;

  for(index = 0U; index < page->count; index++)
    {
      const NativeNibbleRecord *record = &page->records[index];
      u32 diff;
      u32 row;
      u32 width;
      u32 rows;
      s32 world_y;
      s32 height;
      u16 base;
      u16 destination;

      if((record->width & NativeNibble_RECORD_VALID) == 0U)
        continue;
      width = (record->width & 0x7fU);
      diff = (u16)(record->destination - page->origin);
      if((diff >= (GAME_VIEW_H * 84U)) || (width > 82U))
        return 0;
      row = (diff / 84U);
      if((diff - (row * 84U)) > 80U)
        return 0;
      world_y = (s16)(page->camera_y + (s32)row);
      height = (record->height & NativeNibble_RECORD_HEIGHT_MASK);
      if((width == 0U) || ((s16)(sCamY + GAME_VIEW_H) < world_y) ||
         ((s16)(world_y + height) < water_))
        continue;
      base = (u16)(record->destination - ((world_y - sCamY) * 84));
      if((world_y < water_) && ((s16)(world_y + height) >= water_))
        {
          height = (s16)((world_y + height) - water_ - 1);
          world_y = (s16)(water_ + 1);
        }
      if(height <= 0)
        continue;
      destination = (u16)(base + ((world_y - sCamY) * 84));
      width++;
      rows = (u32)(height + 3);
      if(((destination + ((rows - 1U) * 84U)) + width) > NativeNibble_HIGH_WORDS)
        return 0;
      if(world_y == water_)
        native_water_rect_armv3((g_NATIVE_NIBBLE.high + destination), width, 1U);
    }

  return 1;
}


static
void
_level_native_water_overlay(void)
{
  u32 index;

  _level_nibble_require(native_nibble_water_delta(&g_NATIVE_NIBBLE,
                                                   _level_background_origin(),
                                                   sCamY, g_NATIVE_WATER_BOUNDARY,
                                                   FIXTOI(gLevel.waterY)),
                         "native old-boundary row water pass");
  for(index = 0; index < g_NATIVE_RECORD_PAGES[g_NATIVE_RECORD_PAGE].count; index++)
    _level_nibble_require(native_nibble_water_record(&g_NATIVE_NIBBLE,
                                                      &g_NATIVE_RECORD_PAGES[g_NATIVE_RECORD_PAGE],
                                                      index, FIXTOI(gLevel.waterY), sCamY),
                           "native complete queued-rectangle water pass");
  g_NATIVE_WATER_BOUNDARY = FIXTOI(gLevel.waterY);
}


// Keep the original per-glyph R and painter writes. The packed message
// replaces only their adjacent display commands, with the same centering.
static
void
_level_queue_native_message(Item bitmap_)
{
  FontGameMessage message;

  g_NATIVE_FONT_QUEUE = (g_NATIVE_HW_RECORD ? LEVEL_FONT_QUEUE_PACKED_MESSAGE :
                                              LEVEL_FONT_QUEUE_GLYPHS);
  font_draw_game_message(&message, bitmap_, g_MESSAGE, g_MESSAGE_Y);
  if(!g_NATIVE_HW_RECORD)
    return;
  if(!native_hw_record_glyph(&g_NATIVE_HW, &message.packed, message.x, g_MESSAGE_Y,
                              0U, message.packed.height, 1U, 0U))
    {
      if(!g_PAINTER_ACTIVE)
        game_asset_panic("Jazz/hw-world", "packed message command admission");
      _painter_demote();
    }
}


// Predict only the late committed row values; restore the simulation's prior
// fixed-point water state immediately. The band covers both old and new rows.
static
void
_level_prepare_water_band(int hardware_)
{
  s32 saved;
  s32 current;
  s32 previous = g_NATIVE_WATER_BOUNDARY;
  s32 left;
  s32 right;

  g_NATIVE_WATER_BAND_TOP = GAME_VIEW_H;
  g_NATIVE_WATER_BAND_END = 0;
  g_NATIVE_WATER_BAND_CURRENT = GAME_VIEW_H;
  if(!hardware_ || !gLevel.hasWater)
    {
      g_NATIVE_WATER_DRY_LEFT = 0;
      g_NATIVE_WATER_DRY_RIGHT = 0;
      return;
    }

  saved = gLevel.waterY;
  LevelCommitWaterSurface();
  current = FIXTOI(gLevel.waterY);
  gLevel.waterY = saved;
  g_NATIVE_WATER_BAND_TOP = (((current < previous) ? current : previous) - sCamY);
  g_NATIVE_WATER_BAND_END = (((current > previous) ? current : previous) - sCamY + 1);
  g_NATIVE_WATER_BAND_CURRENT = (current - sCamY);

  if(g_PAINTER_LEASE || !g_NATIVE_HW_LAST || (current > previous) ||
     ((u32)g_NATIVE_WATER_BAND_CURRENT >= GAME_VIEW_H))
    {
      g_NATIVE_WATER_DRY_LEFT = 0;
      g_NATIVE_WATER_DRY_RIGHT = 0;
      return;
    }

  // Rising water marks through the previous row, not the new surface. On
  // later paints only columns that leave the view lose that dry history:
  // the original COLUMN stamp wets newly exposed quads at equality.
  left = (sCamX & ~3);
  right = (left + PainterGeometry_WIDTH);
  if(current < previous)
    {
      g_NATIVE_WATER_DRY_LEFT = left;
      g_NATIVE_WATER_DRY_RIGHT = right;
    }
  else
    {
      if(g_NATIVE_WATER_DRY_LEFT < left)
        g_NATIVE_WATER_DRY_LEFT = left;
      if(g_NATIVE_WATER_DRY_RIGHT > right)
        g_NATIVE_WATER_DRY_RIGHT = right;
    }
}

// Consecutive hardware paints do not replay indexed terrain. Rebuild the
// current wet row, or both handoff rows under a painter lease, so the surface
// repair never combines sprites with stale backdrop pixels.
static
void
_level_hardware_water_band(void)
{
  s32 top = g_NATIVE_WATER_BAND_TOP;
  s32 end = g_NATIVE_WATER_BAND_END;
  s32 limit = (FIXTOI(g_WATER_INITIAL_BASE) - 167);
  s32 camera_x = (sCamX & ~3);
  s32 water = FIXTOI(gLevel.waterY);
  u16 origin = _level_background_origin();
  s32 dry_left;
  s32 dry_right;
  u32 mode;
  if(!g_PAINTER_LEASE)
    {
      top = g_NATIVE_WATER_BAND_CURRENT;
      end = (g_NATIVE_WATER_BAND_CURRENT + 1);
    }
  if(top < 0)
    top = 0;
  if(end > GAME_VIEW_H)
    end = GAME_VIEW_H;

  if(top >= end)
    return;
  if(limit < 0)
    limit = 0;
  mode = ((sCamY >= limit) ? NativeNibbleTerrain_INITIAL : NativeNibbleTerrain_BACKGROUND);
  if((mode == NativeNibbleTerrain_INITIAL) &&
     _level_water_dry_span(camera_x, &dry_left, &dry_right) &&
     ((sCamY + top) == water))
    {
      assert(!g_PAINTER_LEASE && ((end - top) == 1));
      if(dry_left != 0)
        _level_terrain_span(origin, camera_x, sCamY, 0, top,
                            (u32)dry_left, 1, mode, water, 1);
      _level_terrain_span(origin, camera_x, sCamY, dry_left, top,
                          (u32)(dry_right - dry_left), 1, mode, (water + 1), 1);
      if(dry_right < PainterGeometry_WIDTH)
        _level_terrain_span(origin, camera_x, sCamY, dry_right, top,
                            (u32)(PainterGeometry_WIDTH - dry_right), 1, mode, water, 1);
    }
  else
    {
      _level_terrain_span(origin, camera_x, sCamY, 0, top, PainterGeometry_WIDTH,
                          (u32)(end - top), mode, water, 1);
    }

  _level_nibble_require(native_nibble_begin(&g_NATIVE_NIBBLE,
                                            EventNativePageOrigin(), sCamX, sCamY),
                        "hardware wet-band selected native page");
  _level_nibble_require(native_nibble_set_width(&g_NATIVE_NIBBLE,
                                                PainterGeometry_WIDTH),
                        "hardware wet-band visible columns");
  _level_nibble_require(native_nibble_terrain(&g_NATIVE_NIBBLE,
                                              NativeNibbleTerrain_NORMAL, 0),
                        "hardware wet-band sprite policy");
}


static
void
_level_paint_native_frame(void)
{
  Item bitmap = gGame.sc.sc_BitmapItems[gGame.sc.sc_curScreen];
  NativeTallyView tally;
  s32 banner_height = 0;
  u32 banner_slot = 0;
  u32 icon_frame = 0;
  u32 index;
  u8 background_rows[LEVEL_HW_BACKGROUND_ROWS];
  u32 wrapped;
  int banner;
  int hardware;
  int detail = GameGetDetail();
  int tile_command;
  int stale;
  int painter_blocked;

  assert(g_NATIVE_HISTORY_BOUND && !g_NATIVE_FRAME_PAINTING);
  g_NATIVE_FRAME_PAINTING = 1;
  g_NATIVE_RECORDING = 0;
  g_NATIVE_FONT_QUEUE = 0;
  g_NATIVE_QUEUE_PASS = -1;
  g_NATIVE_HW_RECORD = 0;
  g_NATIVE_HW_RECORD_HUD = 0;
  g_PAINTER_ORB_VALID = 0;
  g_LEVEL_FC_SEED_ACTIVE = 0;
  _painter_confirm_readmit();
  banner = BossNativeBannerState(&banner_height, &banner_slot);
  // Hardware draws grid terrain: neither an FC drawn this paint nor indexed
  // terrain that still differs from the grid in this view can be shown.
  tile_command = _level_frame_has_tile_command();
  stale = _level_stale_visible(sCamX, sCamY);
  painter_blocked = (banner || (g_COMPLETION_PHASE != 0) || GameNativePausePending() ||
                     (detail != 0) || tile_command || stale);
  if(g_PAINTER_ACTIVE && painter_blocked)
    _painter_demote();
  // Late tally glyphs do not publish R records. Keep their actual indexed
  // writes instead of treating them as independently replaceable overlays.
  if(g_COMPLETION_PHASE >= 2)
    g_NATIVE_HW_SOFTWARE = 1;
  // LOW detail never runs the foreground pass, so its sources cannot matter.
  if(g_NATIVE_HW_READY && !g_NATIVE_HW_SOFTWARE && g_LEVEL_DESTINATION_FOREGROUND &&
     (detail != 2) && _level_view_has_destination_foreground(sCamX, sCamY))
    g_NATIVE_HW_SOFTWARE = 1;
  hardware = (g_NATIVE_HW_READY && !g_NATIVE_BONUS_ACTIVE && !g_NATIVE_HW_SOFTWARE &&
              !tile_command && !stale && (!g_PAINTER_LEASE || g_PAINTER_ACTIVE));
  if(g_PAINTER_LEASE || (!hardware && !g_NATIVE_HW_LAST))
    {
#ifdef JAZZ_PROFILE
      g_REPLAY_CALLS++;
#endif
      wrapped = _level_replay_native_camera();
      _level_restore_native_records(wrapped);
      if(g_PAINTER_LEASE && !g_PAINTER_ACTIVE && !painter_blocked &&
         !g_NATIVE_BONUS_ACTIVE && !g_NATIVE_HW_SOFTWARE &&
         (GameOwnedLevelPaintBitmap(bitmap) != NULL))
        _painter_readmit();
      if(g_PAINTER_ACTIVE)
        _painter_capture_seam();
      if(g_PAINTER_LEASE)
        hardware = g_PAINTER_ACTIVE;
    }
  else if(!hardware)
    {
  #ifdef JAZZ_PROFILE
    g_SEED_CALLS++;
#endif
    _level_seed_native_terrain(tile_command);
      if(tile_command)
        _level_restore_fc_seed_terrain();
    }
  if(hardware)
    {
      u32 selected = (EventNativeAccelerationGate() ? 1U : 0U);

      if(!g_PAINTER_LEASE)
        {
          g_NATIVE_LAST_CAMERA_X = sCamX;
          g_NATIVE_LAST_CAMERA_Y = sCamY;
          g_NATIVE_LAST_BACKGROUND = _level_background_origin();
          g_NATIVE_RECORD_PAGE = selected;
          g_NATIVE_RECORD_PAGES[0].count = 0;
          g_NATIVE_RECORD_PAGES[1].count = 0;
          _level_nibble_require(native_nibble_begin(&g_NATIVE_NIBBLE,
                                                    EventNativePageOrigin(), sCamX, sCamY),
                                "hardware frame HUD page");
        }
      g_NATIVE_CAMERA_WATER_Y = FIXTOI(gLevel.waterY);
      _level_nibble_require(native_nibble_set_width(&g_NATIVE_NIBBLE, 324),
                            "hardware frame HUD width");
      _level_nibble_require(native_nibble_terrain(&g_NATIVE_NIBBLE,
                                                  NativeNibbleTerrain_NORMAL, 0),
                            "hardware frame HUD policy");
      native_hw_begin(&g_NATIVE_HW,
                      bitmap,
                      LevelNativePaletteGroup(0),
                      g_TILE_BANK.generation,
                      _level_hardware_background(background_rows, sCamY),
                      g_NATIVE_HW.hud_ready);
      g_NATIVE_HW_RECORD_HUD = g_NATIVE_HW.hud_frame;
    }
  if(g_PAINTER_ACTIVE)
    g_PAINTER_HUD_PENDING = g_NATIVE_HW_RECORD_HUD;
  if(!g_NATIVE_HW_RECORD_HUD)
    _level_copy_native_panel();
  HudDrawPanel(bitmap);
  if(banner)
    {
      if((g_NATIVE_ICON_PHASE == 0U) && (EventNativeVisualFlash(banner_slot) > 1U))
        g_NATIVE_ICON_PHASE = 1;
      icon_frame = g_NATIVE_ICON_PHASE;
      if(g_NATIVE_ICON_PHASE != 0U)
        {
          g_NATIVE_ICON_PHASE++;
          if(g_NATIVE_ICON_PHASE > EventAnimLength(EventMiscAnim(1)))
            g_NATIVE_ICON_PHASE = 0;
        }
    }
  if(g_COMPLETION_PHASE >= 2)
    _level_tally_view(&tally);
  if(hardware && (!g_PAINTER_LEASE || g_PAINTER_ACTIVE))
    g_NATIVE_HW_RECORD = 1;
  g_NATIVE_RECORDING = 1;
  _level_prepare_water_band(hardware);
  _level_hardware_water_band();
  // Hero, abilities and both projectile ranges emit only queue 0 commands.
  g_NATIVE_QUEUE_PASS = 0;
  _level_queue_hero(bitmap);
  player_draw_abilities(bitmap, sCamX, sCamY);
  BulletDrawBeforeActors(bitmap, sCamX, sCamY);
  EventDraw(bitmap, sCamX, sCamY);
  BulletDrawAll(bitmap, sCamX, sCamY);
  BossDrawEffects(bitmap, sCamX, sCamY);
  if(g_PAINTER_LEASE)
    hardware = g_PAINTER_ACTIVE;
  if(!hardware)
    _level_native_orb();
  else if((GameGetDetail() == 0) && (gLevel.skyOrbFlag == 1))
    {
      NativeTerrainTile member;
      NativeNibbleForeground rect;
      s32 band_first = ((g_NATIVE_WATER_BAND_TOP > 20) ? g_NATIVE_WATER_BAND_TOP : 20);
      s32 band_end = ((g_NATIVE_WATER_BAND_END < 48) ? g_NATIVE_WATER_BAND_END : 48);
      u32 tile = (gLevel.skyOrbTile + ((u32)sCamX & 3U));

      if(tile >= 256U)
        game_asset_panic("Jazz/orb", "source tile identity");
      // The orb's record drives the later foreground pass, as in software.
      _level_publish_geometry(((sCamX & ~3) + 256), (sCamY + 20),
                              32, 32, 1, 0xFFU, 0);
      rect.destination = (u16)(EventNativePageOrigin() + 84U * 20U + 64U);
      rect.source_x = 0;
      rect.source_y = 0;
      rect.width_quads = 8;
      rect.height = 28;
      rect.op = NativeNibbleForegroundOp_ORB_DEST_GE127;
      _level_tile_member(g_TILE_SOURCE[tile], &member);
      if(g_PAINTER_ACTIVE)
        {
          if((band_first >= band_end) && !_painter_frozen_orb(&member))
            {
              _painter_demote();
              _level_nibble_require(native_nibble_foreground_terrain_tile(&g_NATIVE_NIBBLE,
                                                                          &member, &rect),
                                    "native conditional28-row orb");
            }
          hardware = g_PAINTER_ACTIVE;
        }
      if(hardware && !native_hw_record_orb(&g_NATIVE_HW, tile))
        {
          if(!g_PAINTER_ACTIVE)
            game_asset_panic("Jazz/hw-world", "orb command capacity");
          _painter_demote();
          if(band_first < band_end)
            _level_nibble_require(native_nibble_foreground_terrain_tile(&g_NATIVE_NIBBLE,
                                                                        &member, &rect),
                                  "native orb hardware-to-software fallback");
        }
      else if(hardware && (band_first < band_end))
        {
          rect.destination = (u16)(rect.destination + ((band_first - 20) * 84));
          rect.source_y = (u8)(band_first - 20);
          rect.height = (u8)(band_end - band_first);
          _level_nibble_require(native_nibble_foreground_terrain_tile(&g_NATIVE_NIBBLE,
                                                                      &member, &rect),
                                "native conditional shoreline orb");
        }
    }
  if(g_COMPLETION_PHASE == 2)
    {
      g_NATIVE_FONT_QUEUE = LEVEL_FONT_QUEUE_GLYPHS;
      font_draw_native_tally_values(bitmap, sCamX, &tally);
      g_NATIVE_FONT_QUEUE = 0;
    }

  g_NATIVE_QUEUE_PASS = 0x80;
  EventDraw(bitmap, sCamX, sCamY);
  BossDrawEffects(bitmap, sCamX, sCamY);
  if(banner)
    _level_queue_animation(bitmap, EventMiscAnim(1), (u8)icon_frame,
                            (sCamX + 280), (sCamY + 140 - banner_height), 0x80U, 0);
  g_NATIVE_QUEUE_PASS = -1;
  if(g_PAINTER_LEASE)
    hardware = g_PAINTER_ACTIVE;
  _level_native_foreground(hardware);
  if(g_COMPLETION_PHASE != 2)
    {
      g_NATIVE_FONT_QUEUE = LEVEL_FONT_QUEUE_GLYPHS;
      if(LevelIsDemo())
        font_draw_demo(bitmap);
      if(g_MESSAGE_Y > -20)
        _level_queue_native_message(bitmap);
      else if(GameNativePausePending())
        font_draw_pause(bitmap);
      g_NATIVE_FONT_QUEUE = 0;
    }
  if(g_PAINTER_LEASE)
    hardware = g_PAINTER_ACTIVE;
  if(banner && hardware)
    {
      s32 band_first = ((g_NATIVE_WATER_BAND_TOP > (140 - banner_height)) ?
                        g_NATIVE_WATER_BAND_TOP : (140 - banner_height));
      s32 band_end = ((g_NATIVE_WATER_BAND_END < 140) ? g_NATIVE_WATER_BAND_END : 140);

      if(!native_hw_record_fill(&g_NATIVE_HW, 280, (140 - banner_height), 12,
                                (u32)banner_height,
                                ((EventNativeVisualFlash(banner_slot) > 1U) ? 0U : 32U)))
        game_asset_panic("Jazz/hw-world", "banner command capacity");

      if(band_first < band_end)
        {
          _level_publish_geometry((sCamX + 280), (sCamY + 140 - banner_height),
                                  12, (u32)banner_height, 1,
                                  ((u32)sCamX & 3U), 0);
          _level_fill_native(280, band_first, 12, (s32)(band_end - band_first),
                              ((EventNativeVisualFlash(banner_slot) > 1U) ? 0U : 32U));
        }
    }
  else if(banner)
    {
      _level_publish_geometry((sCamX + 280), (sCamY + 140 - banner_height),
                                12, (u32)banner_height, 1,
                                ((u32)sCamX & 3U), 0);
      _level_fill_native(280, (140 - banner_height), 12, banner_height,
                          ((EventNativeVisualFlash(banner_slot) > 1U) ? 0U : 32U));
    }
  LevelCommitWaterSurface();
  // Hardware tints complete rows below the surface. Keep the indexed delta and
  // only the queued surface marks needed to rebuild the authored boundary row.
  if(gLevel.hasWater && hardware)
    {
      s32 water = FIXTOI(gLevel.waterY);

      native_hw_water(&g_NATIVE_HW, ((water - sCamY) + 1));
      _level_nibble_require(native_nibble_water_delta(&g_NATIVE_NIBBLE,
                                                       _level_background_origin(),
                                                       sCamY, g_NATIVE_WATER_BOUNDARY, water),
                            "native hardware-boundary row water pass");
      if(!_level_native_cel_water_marks(water))
        _level_native_water_overlay();
      else
        g_NATIVE_WATER_BOUNDARY = water;
    }
  else if(gLevel.hasWater)
    _level_native_water_overlay();
  g_NATIVE_RECORDING = 0;
  g_NATIVE_HW_RECORD_HUD = 0;
  // Only a paint that called native_hw_begin may be drawn by hardware; a
  // stale flag from a previous level would reach native_hw_draw unprepared.
  g_NATIVE_HW_FRAME = (hardware && g_NATIVE_HW.active);
  if(g_COMPLETION_PHASE >= 2)
    {
      font_draw_native_tally_labels(bitmap, sCamX, &tally);
      if(g_COMPLETION_PHASE == 3)
        font_draw_native_tally_values(bitmap, sCamX, &tally);
    }
  g_NATIVE_HW_RECORD = 0;
  g_NATIVE_FRAME_PAINTING = 0;
  g_NATIVE_HW_LAST = (g_NATIVE_HW_FRAME && !g_PAINTER_LEASE);
  _level_fc_seed_finish();
  g_NATIVE_PHYSICAL_PRESENTATION_DIRTY = 1;
}


// Replace only HIGH4-wet lanes on the LRFORM surface row. Other pixels retain
// their hardware CEL result, including ordinary transparent-pixel history.
static
void
_level_repair_wet_row(const Bitmap *bitmap_, s32 y_)
{
  const u16 *low;
  const u16 *high;
  const u16 *palette = g_NATIVE_NIBBLE.palette;
  u16 *out;
  u32 q;
  u32 word_y;
  s32 x = -(s32)g_NATIVE_NIBBLE.phase;
  u32 count = ((GAME_SCREEN_W + g_NATIVE_NIBBLE.phase + 3U) >> 2);

  if((y_ < 0) || (y_ >= GAME_VIEW_H))
    return;

  word_y = (g_NATIVE_NIBBLE.page_origin + ((u32)y_ * 84U));
  low = (g_NATIVE_NIBBLE.shadow + word_y);
  high = (g_NATIVE_NIBBLE.high + word_y);
  out = ((u16 *)bitmap_->bm_Buffer + ((y_ & ~1) * GAME_SCREEN_W) + (y_ & 1));
  for(q = 0U; q < count; q++, x += 4, low++, high++)
    {
      u32 h = *high;
      u32 l;
      s32 lane;

      if((h & 0x8888U) == 0U)
        continue;
      l = *low;
      if(((h & 0x8888U) == 0x8888U) && (x >= 0) && (x <= (GAME_SCREEN_W - 4)))
        {
          u16 *pixels = (out + (x * 2));

          pixels[0] = palette[((h & 0x000fU) << 4) | (l & 0x000fU)];
          pixels[2] = palette[(h & 0x00f0U) | ((l >> 4) & 0x000fU)];
          pixels[4] = palette[((h & 0x0f00U) >> 4) | ((l >> 8) & 0x000fU)];
          pixels[6] = palette[((h & 0xf000U) >> 8) | ((l >> 12) & 0x000fU)];
          continue;
        }

      for(lane = 0; lane < 4; lane++, h >>= 4, l >>= 4)
        {
          if(((h & 8U) != 0U) && ((u32)(x + lane) < GAME_SCREEN_W))
            out[(x + lane) * 2] = palette[((h & 15U) << 4) | (l & 15U)];
        }
    }
}


void
LevelDraw(void)
{
  Item bitmap = gGame.sc.sc_BitmapItems[gGame.sc.sc_curScreen];
  NativePresentStatus status;
  Err graphics_error;
  Err clip_error;
  GrafCon context;
  Rect rect;
  NativeHwStatus hw_status;
  u32 colors32[256];
  u32 palette_index;
  const u16 *palette;
  int hardware;
#ifdef JAZZ_PROFILE
  u32 profile_start = _level_profile_now();
  u32 profile_vstart = GrafBase->gf_VBLNumber;
  int profile_hardware;
#endif

  assert(g_NATIVE_HISTORY_BOUND && !g_NATIVE_FRAME_PAINTING);
  if(g_PAINTER_ACTIVE)
    {
      if(!g_NATIVE_HW_FRAME)
        _painter_materialize();
      else if(GameOwnedLevelDrawBitmap(bitmap) == NULL)
        _painter_demote();
    }
  // HW_FRAME is a fresh packet. HW_LAST is also an indexed-history debt:
  // holding that packet must not prevent the next software paint from seeding.
  hardware = (g_NATIVE_HW_FRAME || g_NATIVE_HW_LAST);
#ifdef JAZZ_PROFILE
  profile_hardware = hardware;
#endif
  /* Hardware terrain installs the view clip and the HUD restores full height,
   * so only the software presentation needs a leading full-height clip. */
  clip_error = (hardware ? 0 : SetClipHeight(bitmap, GAME_SCREEN_H));
  if(hardware)
    {
      if(g_PAINTER_ACTIVE)
        native_hw_painter_view(&g_NATIVE_HW, &g_PAINTER_SEAM,
                                g_PAINTER_ORB_VALID ? g_PAINTER_ORB_GATE : NULL);
      hw_status = native_hw_draw(&g_NATIVE_HW, bitmap, &g_TILE_BANK,
                                 gLevel.grid, gLevel.lw, gLevel.lh,
                                 g_TILE_SOURCE, g_NATIVE_LAST_CAMERA_X,
                                 g_NATIVE_LAST_CAMERA_Y, &graphics_error);
      g_NATIVE_HW_FRAME = 0;
      if(hw_status != NativeHwStatus_OK)
        {
          kprintf("native hw status=%d graphics=%d camera=%d\n",
                  (s32)hw_status, (s32)graphics_error, (s32)sCamX);
          game_asset_panic("Jazz/hw-world", "required hardware WORLD delivery");
        }
      if(gLevel.hasWater)
        _level_repair_wet_row(gGame.sc.sc_Bitmaps[gGame.sc.sc_curScreen],
                              (FIXTOI(gLevel.waterY) - g_NATIVE_LAST_CAMERA_Y));
      // Foreground, glyph and banner layers were recorded in paint order.
      if(g_NATIVE_HW.hud_frame)
        status = NativePresentStatus_OK;
      else
        {
          palette = LevelNativePaletteGroup(0);
          for(palette_index = 0; palette_index < 256U; palette_index++)
            colors32[palette_index] = palette[palette_index];
          status = native_present_hud(&g_NATIVE_NIBBLE, &graphics_error, bitmap,
                                      colors32);
        }
    }
  else
    {
      status = _level_present_full_history(&graphics_error, bitmap,
                                           ((clip_error >= 0) &&
                                            g_NATIVE_PHYSICAL_PRESENTATION_DIRTY));
    }
  if(status != NativePresentStatus_OK)
    {
      kprintf("native frame presentation status=%d SDK=%d\n", status, graphics_error);
      game_asset_panic("Jazz/native-frame", "required full-index presentation");
    }
  if(GAME_SCREEN_H > 200)
    {
      memset(&context, 0, sizeof(context));
      SetFGPen(&context, 0);
      rect.rect_XLeft = 0;
      rect.rect_XRight = (GAME_SCREEN_W - 1);
      rect.rect_YTop = 200;
      rect.rect_YBottom = (GAME_SCREEN_H - 1);
      FillRect(bitmap, &context, &rect);
    }
  g_NATIVE_PHYSICAL_PRESENTATION_DIRTY = 0;
#ifdef JAZZ_PROFILE
  if(profile_hardware)
    {
      g_PROFILE_LD_HARDWARE_US += (_level_profile_now() - profile_start);
      g_PROFILE_LD_HARDWARE_VBL += (GrafBase->gf_VBLNumber - profile_vstart);
      g_PROFILE_LD_HARDWARE_FRAMES++;
    }
  else
    {
      g_PROFILE_LD_SOFTWARE_US += (_level_profile_now() - profile_start);
      g_PROFILE_LD_SOFTWARE_VBL += (GrafBase->gf_VBLNumber - profile_vstart);
      g_PROFILE_LD_SOFTWARE_FRAMES++;
    }
#endif
}


// Endings share the title timeline player and the one fullscreen CEL owner.
Err
EndScreenEnter(void)
{
  assert(g_ENDING_PREFIX[0] != 0);
  audio_transition_reset();
  return SceneEnter(g_ENDING_PREFIX);
}


void
EndScreenExit(void)
{
  SceneExit();
  MusicStop();
  g_ENDING_STAGE = 0;
}


void
EndScreenUpdate(void)
{
  GameState next;
  Err error;

  SceneUpdate();
  if((gGame.state != GS_MENU) || (g_ENDING_STAGE == 0))
    return;
  if(g_ENDING_STAGE == LEVEL_STAGE_CONTINUE)
    next = _level_restart_after_loss();
  else if(g_ENDING_STAGE == 1)
    next = _level_continue_postrun();
  else if(g_ENDING_STAGE == 2)
    next = _level_play_postrun_scene("ENDE1", 3);
  else if((g_ENDING_STAGE == 3) && _level_order_required())
    next = _level_play_postrun_scene("ORDER.0SC", 5);
  else if((g_ENDING_STAGE == 3) || (g_ENDING_STAGE == 5))
    next = _level_finish_episode(g_ENDING_SCORE);
  else
    next = _level_adopt_route();
  gGame.state = next;
  if(next != GS_ENDSCREEN)
    return;
  SceneExit();
  audio_transition_reset();
  error = SceneEnter(g_ENDING_PREFIX);
  if(error < 0)
    game_asset_panic(g_ENDING_PREFIX, "native postrun scene");
}
