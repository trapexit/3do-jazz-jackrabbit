/*
 * ISC License
 *
 * Copyright (c) 2026, Antonio SJ Musumeci <trapexit@spawn.link>
 *
 * Permission to use, copy, modify, and/or distribute this software for
 * any purpose with or without fee is hereby granted, provided that the
 * above copyright notice and this permission notice appear in all
 * copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL
 * WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE
 * AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL
 * DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA
 * OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER
 * TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR
 * PERFORMANCE OF THIS SOFTWARE.
 */

// main.c owns Portfolio startup, presentation, input edges, and game scheduling.

#include "audio.h"
#include "bonus.h"
#include "blockfile.h"
#include "font.h"
#include "game.h"
#include "level.h"
#include "loading.h"
#include "menu.h"
#include "music.h"
#include "native_present.h"
#include "pickup.h"
#include "save.h"
#include "sim_clock.h"

#include "celutils.h"
#include "controlpad.h"
#include "debug.h"
#include "deletecelmagic.h"
#include "displayutils.h"
#include "event.h"
#include "hardware.h"
#include "io.h"
#include "item.h"
#include "kernel.h"
#include "mem.h"
#include "operror.h"
#include "time.h"

#include "limits.h"
#include "stdio.h"
#include "stdlib.h"
#include "string.h"
#include "assert.h"

Err TitleEnter(void);
void TitleExit(void);
void TitleUpdate(void);
Game gGame;
static Item sVblIOReq;
static SimClock g_SIM_CLOCK;
static Item g_CLOCK_IOREQ;
static IOInfo g_CLOCK_READ;
static TimeVal g_CLOCK_SAMPLE;
static u32 g_NATIVE_PIT_LAST_USEC;
static u32 g_NATIVE_PIT_CYCLES;
static u32 g_NATIVE_PIT_FRACTION;
static u32 g_NATIVE_COUNTDOWN_UNITS;
static u32 g_NATIVE_COUNTDOWN_IRQS;
static int g_NATIVE_PIT_VALID;
static void _sample_sim_time(void);
static Err _present_frame(void);
static Err _queue_paced_frame(void);
static u32 g_PAD_PREVIOUS;
static u32 g_PAD_RAW;
static int g_PAD_MAPPED;
static u32 g_PAD_PENDING;
static int g_PAUSED;
static int g_NATIVE_PAUSE_PENDING;
static u32 g_NATIVE_PAUSE_REQUEST_GENERATION;
static u32 g_PAUSE_STARTED_USEC;
static int g_RESIDENT_GAME = -1;
static u32 g_PAD_SUPPRESSED;
static int g_SLOW_MOTION;
static int g_SLOW_PHASE;
#define GAME_DISPLAY_BUFFERS 3
#define GAME_NATIVE_COUNTDOWN_IRQS 69U
// Public field stamp of the last paced DisplayScreen, not a pump counter.
static u32 g_QUEUE_FIELD;
static Item g_QUEUE_IOREQ;
static u32 g_QUEUE_INTERVAL;
static u32 g_PAL_PHASE;
static int g_WORLD_DEFERRED;
static u32 g_PRESENT_FIELD;
static int g_PRESENT_PENDING;
static Item g_LEVEL_DRAW_GROUP;
static u32 g_LEVEL_DRAW_SLOT;
static int g_LEVEL_DRAW_ACTIVE;
static struct LevelDrawOwner
  {
    Item screen;
    Item bitmap;
    Item vdl;
    const void *buffer;
    s32 pitch_control;
  } g_LEVEL_DRAW_OWNERS[GAME_DISPLAY_BUFFERS];

/* Fullscreen front and protected native-history tail share one startup owner. */
static void *g_SCREEN_CEL_OWNER;

static const u32 g_BINDING_BUTTONS[GAME_BINDING_BUTTON_COUNT] =
  {
    ControlLeft,
    ControlRight,
    ControlUp,
    ControlDown,
    ControlA,
    ControlB,
    ControlC
  };
static const u32 g_BINDING_ACTIONS[GAME_BINDING_COUNT] =
  {
    ControlLeft,
    ControlRight,
    ControlUp,
    ControlDown,
    ControlA,
    ControlC,
    ControlB
  };


static
int
_pad_is_mapped(void)
{
  return ((gGame.state == GS_LEVEL) ||
          ((gGame.state == GS_BONUS) && !BonusIsQuitPending()));
}


static
u32
_pad_translate(u32 buttons_, int mapped_)
{
  u32 logical;
  int i;

  if(!mapped_)
    return buttons_;

  logical = (buttons_ & (~(ControlLeft | ControlRight | ControlUp | ControlDown |
                           ControlA | ControlB | ControlC)));
  for(i = 0; i < GAME_BINDING_COUNT; ++i)
    {
      if((buttons_ & g_BINDING_BUTTONS[gSave.settings.bindings[i]]) != 0)
        logical = (logical | g_BINDING_ACTIONS[i]);
    }

  return logical;
}


static
void
_pad_rebase(void)
{
  g_PAD_MAPPED = _pad_is_mapped();
  g_PAD_PREVIOUS = _pad_translate((g_PAD_RAW & (~g_PAD_SUPPRESSED)), g_PAD_MAPPED);
  gGame.padButtons = g_PAD_PREVIOUS;
  gGame.padPressed = 0;
  g_PAD_PENDING = 0;
}


int
GameIsPaused(void)
{
  return g_PAUSED;
}
// paint_phase_: native recording runs during LevelStep, outside the shell's
// LevelDraw scope and before the pause image. The structural proof is the
// same; only the draw-phase and pause-image gates differ.
static
const
Bitmap *
_game_owned_level_bitmap(Item bitmap_, int paint_phase_)
{
  const ScreenContext *sc = &gGame.sc;
  const ScreenGroup *group;
  const Bitmap *bitmaps[GAME_DISPLAY_BUFFERS];
  const Bitmap *bitmap;
  const Screen *screen;
  const struct LevelDrawOwner *owner;
  Item task;
  u32 address;
  u32 other;
  u32 i;
  const u32 bytes = (GAME_SCREEN_W * GAME_SCREEN_H * 2U);

  if((g_LEVEL_DRAW_GROUP <= 0) ||
     (sc->sc_ScreenGroup != g_LEVEL_DRAW_GROUP) ||
     (sc->sc_nScreens != GAME_DISPLAY_BUFFERS) ||
     (sc->sc_curScreen != g_LEVEL_DRAW_SLOT) ||
     (bitmap_ != g_LEVEL_DRAW_OWNERS[g_LEVEL_DRAW_SLOT].bitmap) ||
     ((sc->sc_DisplayType != DI_TYPE_NTSC) && (sc->sc_DisplayType != DI_TYPE_PAL1)))
    return NULL;
  if(paint_phase_)
    {
      if((gGame.state != GS_LEVEL) || (g_RESIDENT_GAME != GS_LEVEL))
        return NULL;
    }
  else if(!g_LEVEL_DRAW_ACTIVE || g_PAUSED)
    return NULL;

  task = CURRENTTASK->t.n_Item;
  group = (const ScreenGroup *)CheckItem(g_LEVEL_DRAW_GROUP, NST_GRAPHICS, SCREENGROUPNODE);
  if((group == NULL) || (group->sg.n_Owner != task) || !group->sg_Add_SG_Called ||
     (group->sg_ScreenHeight != GAME_SCREEN_H) || (group->sg_DisplayHeight != GAME_SCREEN_H))
    return NULL;

  for(i = 0; i < GAME_DISPLAY_BUFFERS; i++)
    {
      owner = &g_LEVEL_DRAW_OWNERS[i];
      if((sc->sc_Screens[i] != owner->screen) || (sc->sc_BitmapItems[i] != owner->bitmap))
        return NULL;
      screen = (const Screen *)CheckItem(owner->screen, NST_GRAPHICS, SCREENNODE);
      bitmap = (const Bitmap *)CheckItem(owner->bitmap, NST_GRAPHICS, BITMAPNODE);
      if((screen == NULL) || (screen->scr.n_Owner != task) ||
         (screen->scr_ScreenGroupPtr != group) || (screen->scr_VDLType != VDLTYPE_SIMPLE) ||
         (screen->scr_VDLItem != owner->vdl) ||
         (bitmap == NULL) || (bitmap != sc->sc_Bitmaps[i]) ||
         (bitmap != screen->scr_TempBitmap) || (bitmap->bm.n_Owner != task) ||
         !bitmap->bm_SysMalloc || (bitmap->bm_Buffer == NULL) ||
         (bitmap->bm_Buffer != owner->buffer) ||
         (bitmap->bm_Width != GAME_SCREEN_W) || (bitmap->bm_Height != GAME_SCREEN_H))
        return NULL;
      bitmaps[i] = bitmap;
    }

  bitmap = bitmaps[g_LEVEL_DRAW_SLOT];
  address = (u32)bitmap->bm_Buffer;
  if(((address & 3U) != 0U) ||
     (bitmap->bm_VerticalOffset != 0) ||
     (bitmap->bm_ClipWidth != GAME_SCREEN_W) || (bitmap->bm_ClipHeight != GAME_SCREEN_H) ||
     (bitmap->bm_ClipX != 0) || (bitmap->bm_ClipY != 0) ||
     (bitmap->bm_CEControl != (s32)CECONTROL_DEFAULT) ||
     (bitmap->bm_REGCTL0 != g_LEVEL_DRAW_OWNERS[g_LEVEL_DRAW_SLOT].pitch_control) ||
     ((u32)bitmap->bm_REGCTL2 != address) || ((u32)bitmap->bm_REGCTL3 != address) ||
     ((GetMemType(bitmap->bm_Buffer) & MEMTYPE_VRAM) == 0U) ||
     !IsMemWritable(bitmap->bm_Buffer, (s32)bytes))
    return NULL;
  for(i = 0; i < GAME_DISPLAY_BUFFERS; i++)
    {
      if(i == g_LEVEL_DRAW_SLOT)
        continue;
      other = (u32)bitmaps[i]->bm_Buffer;
      if(((address < other) ? (other - address) : (address - other)) < bytes)
        return NULL;
    }
  return bitmap;
}


const
Bitmap *
GameOwnedLevelDrawBitmap(Item bitmap_)
{
  return _game_owned_level_bitmap(bitmap_, 0);
}


// Called by native WORLD recording during LevelStep. The pause image itself
// never re-admits the painter; that is gated separately in level.c.
const
Bitmap *
GameOwnedLevelPaintBitmap(Item bitmap_)
{
  return _game_owned_level_bitmap(bitmap_, 1);
}



int
GameNativePausePending(void)
{
  return (g_NATIVE_PAUSE_PENDING && (gGame.state == GS_LEVEL) &&
          (LevelGeneration() == g_NATIVE_PAUSE_REQUEST_GENERATION) &&
          !LevelLoadPending() && !gGame.quit);
}


u32
GameTimeUsec(void)
{
  return ((u32)g_CLOCK_SAMPLE.tv_sec * 1000000U +
          (u32)g_CLOCK_SAMPLE.tv_usec);
}


u32
GameSampleTimeUsec(void)
{
  _sample_sim_time();
  return GameTimeUsec();
}


void
GameNativePitPhase(u32 *cycles_, u32 *fraction_)
{
  _sample_sim_time();
  *cycles_ = g_NATIVE_PIT_CYCLES;
  *fraction_ = g_NATIVE_PIT_FRACTION;
}


u32
GameNativeCountdown(void)
{
  return g_NATIVE_COUNTDOWN_UNITS;
}


u32
GameSampleNativeCountdown(void)
{
  _sample_sim_time();
  return g_NATIVE_COUNTDOWN_UNITS;
}


u32
GameNativeCountdownDivider(void)
{
  return (GAME_NATIVE_COUNTDOWN_IRQS - g_NATIVE_COUNTDOWN_IRQS);
}


void
GameRestoreNativeCountdownDivider(u32 divider_)
{
  assert((divider_ > 0U) && (divider_ <= GAME_NATIVE_COUNTDOWN_IRQS));
  g_NATIVE_COUNTDOWN_IRQS = (GAME_NATIVE_COUNTDOWN_IRQS - divider_);
}




int
GameHasResidentGameplay(void)
{
  return (g_RESIDENT_GAME >= 0);
}


int
GameGameplayState(void)
{
  return g_RESIDENT_GAME;
}


int
GameIsSlowMotion(void)
{
  return g_SLOW_MOTION;
}


void
GameSetSlowMotion(int enabled_)
{
  g_SLOW_MOTION = (enabled_ != 0);
  g_SLOW_PHASE = 0;
}


int
GameGetDetail(void)
{
  return gSave.settings.detail;
}


void
GameSetDetail(int detail_)
{
  assert((detail_ >= 0) && (detail_ <= 2));
  gSave.settings.detail = (u8)detail_;
}


int
GameGetColorAnimation(void)
{
  return gSave.settings.colors;
}


void
GameSetColorAnimation(int animation_)
{
  assert((animation_ >= 0) && (animation_ <= 2));
  gSave.settings.colors = (u8)animation_;
}


void
GameSetSfxVolume(int percent_)
{
  assert((percent_ >= 0) && (percent_ <= 100));
  gSave.settings.sfxVol = (u8)percent_;
  SfxSetVolume(percent_);
}


int
GameGetBinding(int action_)
{
  assert((action_ >= 0) && (action_ < GAME_BINDING_COUNT));
  return gSave.settings.bindings[action_];
}


void
GameSetBinding(int action_, int button_)
{
  assert((action_ >= 0) && (action_ < GAME_BINDING_COUNT));
  assert((button_ >= 0) && (button_ < GAME_BINDING_BUTTON_COUNT));
  gSave.settings.bindings[action_] = (u8)button_;
  GameSuppressPadUntilRelease();
}


void
GameResetBindings(void)
{
  SaveResetBindings();
  GameSuppressPadUntilRelease();
}


u32
GamePadRawButtons(void)
{
  return g_PAD_RAW;
}


void
GameSuppressPadUntilRelease(void)
{
  u32 sources = (ControlA | ControlB | ControlC | ControlStart | ControlX |
                 ControlLeftShift | ControlRightShift);
  int i;

  // D-pad sources are suppressed only when bound to an edge/click action.
  for(i = 4; i < GAME_BINDING_COUNT; ++i)
    sources = (sources | g_BINDING_BUTTONS[gSave.settings.bindings[i]]);
  g_PAD_SUPPRESSED = (g_PAD_SUPPRESSED | (g_PAD_RAW & sources));
  _pad_rebase();
}


void
game_asset_panic(const char *path_, const char *phase_)
{
  kprintf("required asset %s phase=%s\n", path_, phase_);
  for(;;)
    {
    }
}


void
GameReserveScreen(void)
{
  // The third framebuffer needs VRAM; fullscreen CEL sources can use DRAM.
  g_SCREEN_CEL_OWNER = AllocMem(GAME_SCREEN_STORAGE_BYTES, MEMTYPE_DRAM);
  if(g_SCREEN_CEL_OWNER == NULL)
    game_asset_panic("Jazz/fullscreen", "screen owner memory");
}
u32
GameScreenStorageCapacity(void)
{
  return (GAME_SCREEN_STORAGE_BYTES - NativeHistory_BYTES);
}


u16 *
GameNativeHistoryStorage(void)
{
  if(g_SCREEN_CEL_OWNER == NULL)
    game_asset_panic("Jazz/native-history", "screen tail owner");
  return (u16 *)((u8 *)g_SCREEN_CEL_OWNER + GameScreenStorageCapacity());
}



void *
GameBorrowScreenStorage(u32 bytes_)
{
  void *modal = LevelBorrowModalScreenStorage(bytes_);

  if(modal != NULL)
    return modal;
  if((g_SCREEN_CEL_OWNER == NULL) || (bytes_ > GameScreenStorageCapacity()))
    game_asset_panic("Jazz/fullscreen", "shared scene owner extent");
  return g_SCREEN_CEL_OWNER;
}


Err
GameLoadScreenCel(const char *path_, CCB **out_)
{
  s32 size;
  CCB *cel;
  void *owner;
  u32 capacity = LevelModalScreenStorageCapacity();

  if(capacity != 0)
    owner = LevelBorrowModalScreenStorage(capacity);
  else
    {
      capacity = GameScreenStorageCapacity();
      owner = GameBorrowScreenStorage(capacity);
    }

  if(LoadFileHere(path_, &size, owner, capacity) == NULL)
    game_asset_panic(path_, "screen read");
  cel = ParseCel(owner, size);
  if(cel == NULL)
    game_asset_panic(path_, "screen CEL parse");
  *out_ = cel;
  return 0;
}


// Only an owner allocation miss may reclaim idle renderer scratch and retry;
// open, geometry, request, read and close failures panic without reclaiming.
static
void *
_load_file_owner(const char *path, u32 *outSize, u32 memory_type_,
                 u32 reclaim_scratch_)
{
  BlockFile file;
  Item read_item = -1;
  IOReq *read_request;
  void *owner = NULL;
  const char *phase = "open";
  u32 raw_bytes = 0;
  u32 block_bytes = 0;
  u32 capacity = 0;
  u32 padding;
  s32 actual = 0;
  Err error;
  Err cleanup_error;

  assert(path != NULL);
  assert(outSize != NULL);
  assert((memory_type_ == MEMTYPE_DRAM) || (memory_type_ == MEMTYPE_VRAM));
  file.fDevice = 0;

  // One SDK block read into the final tracked owner; no payload staging.
  do
    {
      error = OpenBlockFile((char *)path, &file);
      if(error < 0)
        break;

      phase = "block geometry";
      raw_bytes = file.fStatus.fs_ByteCount;
      block_bytes = file.fStatus.fs.ds_DeviceBlockSize;
      if((raw_bytes == 0U) || (raw_bytes > (u32)INT_MAX) ||
         (block_bytes == 0U) || (block_bytes > (u32)INT_MAX))
        {
          error = BADSIZE;
          break;
        }

      padding = (raw_bytes % block_bytes);
      if(padding != 0U)
        padding = (block_bytes - padding);
      if(raw_bytes > ((u32)INT_MAX - padding))
        {
          error = BADSIZE;
          break;
        }

      capacity = (raw_bytes + padding);
      phase = "owner memory";
      owner = AllocMem((s32)capacity, (memory_type_ | MEMTYPE_TRACKSIZE));
      if((owner == NULL) && (reclaim_scratch_ != 0U) &&
         (LevelReleaseHardwareScratch() != 0U))
        owner = AllocMem((s32)capacity, (memory_type_ | MEMTYPE_TRACKSIZE));
      if(owner == NULL)
        {
          error = NOMEM;
          break;
        }

      phase = "read request";
      read_item = CreateBlockFileIOReq(file.fDevice, 0);
      if(read_item < 0)
        {
          error = read_item;
          break;
        }

      phase = "read request lookup";
      read_request = (IOReq *)LookupItem(read_item);
      if(read_request == NULL)
        {
          error = BADITEM;
          break;
        }

      phase = "read submit";
      error = AsynchReadBlockFile(&file, read_item, owner, (s32)capacity, 0);
      if(error < 0)
        break;

      phase = "read wait";
      error = WaitReadDoneBlockFile(read_item);
      if(error < 0)
        break;

      phase = "read completion";
      error = read_request->io_Error;
      actual = read_request->io_Actual;
      if(error < 0)
        break;

      // Logical EOF may report raw bytes rather than the padded block capacity.
      phase = "read byte count";
      if((actual < (s32)raw_bytes) || (actual > (s32)capacity))
        error = BADSIZE;
    }
  while(0);

  // Join partial acquisition here so request/file cleanup precedes owner release.
  if(read_item >= 0)
    {
      cleanup_error = DeleteIOReq(read_item);
      if(cleanup_error < 0)
        {
          kprintf("required asset %s phase=request delete error=%d\n", path, cleanup_error);
          if(error >= 0)
            {
              error = cleanup_error;
              phase = "request delete";
            }
        }
    }

  if(file.fDevice > 0)
    {
      // CloseBlockFile is void; use the public close result instead.
      cleanup_error = CloseDiskFile(file.fDevice);
      file.fDevice = 0;
      if(cleanup_error < 0)
        {
          kprintf("required asset %s phase=close error=%d\n", path, cleanup_error);
          if(error >= 0)
            {
              error = cleanup_error;
              phase = "close";
            }
        }
    }

  if(error < 0)
    {
      if(owner != NULL)
        UnloadFile(owner);
      kprintf("required asset %s raw=%u block=%u\n", path, raw_bytes, block_bytes);
      kprintf("asset read capacity=%u actual=%d error=%d\n", capacity, actual, error);
      game_asset_panic(path, phase);
    }

  *outSize = raw_bytes;
  return owner;
}

void *
GameLoadFile(const char *path, u32 *outSize, u32 memory_type_)
{
  return _load_file_owner(path, outSize, memory_type_, 0U);
}


Err
GameLoadCel(const char *path, CCB **out)
{
  void *owner;
  u32 size;
  CCB *ccb;

  assert(out != NULL);

  // Large resident gameplay data is reserved in DRAM; presentation CELs use VRAM.
  owner = _load_file_owner(path, &size, MEMTYPE_VRAM, 1U);
  ccb = ParseCel(owner, (s32)size);
  if(ccb == NULL)
    {
      UnloadFile(owner);
      game_asset_panic(path, "CEL parse");
    }

  // Same DeleteCel magic as Lib3DO LoadCel, so UnloadCel frees the tracked owner.
  // Preserve file flags and optional PLUT for both coded and linear CELs.
  ModifyMagicCel_(ccb, DELETECELMAGIC_DATA_ONLY, owner, LastCelInList(ccb));
  *out = ccb;
  return 0;
}

static
void
PollPad(void)
{
  Err err;
  u32 buttons = 0;
  u32 continuous = (ControlStart | ControlA | ControlB | ControlC |
                    ControlUp | ControlDown | ControlLeft | ControlRight |
                    ControlX | ControlLeftShift | ControlRightShift);

  if(g_PAD_MAPPED != _pad_is_mapped())
    _pad_rebase();

  err = DoControlPad(1, &buttons, continuous);
  gGame.padPressed = 0;
  if(err < 0)
    {
      // A failed read is not a release; retain held state without new edges.
      gGame.padButtons = g_PAD_PREVIOUS;
      return;
    }

  // The continuous mask requests held snapshots. A successful zero is a
  // release, not evidence of protocol noise; do not add four frames of lag.
  g_PAD_RAW = buttons;
  g_PAD_SUPPRESSED = (g_PAD_SUPPRESSED & buttons);
  buttons = _pad_translate((buttons & (~g_PAD_SUPPRESSED)), g_PAD_MAPPED);
  gGame.padButtons = buttons;
  gGame.padPressed = (buttons & (~g_PAD_PREVIOUS));
  g_PAD_PREVIOUS = buttons;
}

static Err StateEnter(void)
{
    LevelNativeHistorySceneEnter((int)gGame.state);
    switch (gGame.state)
        {
        case GS_TITLE:
            return TitleEnter();
        case GS_MENU:
            return MainMenuEnter();
        case GS_EPISODE:
            return EpisodeMenuEnter();
        case GS_DIFFICULTY:
            return DifficultyMenuEnter();
        case GS_LOAD:
            return LoadMenuEnter();
        case GS_SAVE:
            return SaveMenuEnter();
        case GS_SETUP:
            return SetupMenuEnter();
        case GS_QUIT:
            return QuitMenuEnter();
        case GS_PLANET:
            audio_transition_reset();
            return PlanetEnter();
        case GS_GAMEOPTIONS:
            return GameOptionsEnter();
        case GS_LEVEL:
            return LevelEnter(LevelTakeEntryIndex());
        case GS_HISCORES:
            return HiscoreMenuEnter();
        case GS_INSTRUCT:
            return InstructMenuEnter();
        case GS_ORDER:
            return OrderMenuEnter();
        case GS_NAMEENTRY:
            return NameEntryEnter();
        case GS_BONUS:
            audio_transition_reset();
            return BonusEnter(BonusTakeMap(MenuChosenMap()));
        case GS_ENDSCREEN:
            return EndScreenEnter();
        }

    return -1;
}

static void StateExitFor(GameState st)
{
    switch (st)
        {
        case GS_TITLE:
            TitleExit();
            break;
        case GS_MENU:
            MainMenuExit();
            break;
        case GS_EPISODE:
            EpisodeMenuExit();
            break;
        case GS_DIFFICULTY:
            DifficultyMenuExit();
            break;
        case GS_LOAD:
            LoadMenuExit();
            break;
        case GS_SAVE:
            SaveMenuExit();
            break;
        case GS_SETUP:
            SetupMenuExit();
            break;
        case GS_QUIT:
            QuitMenuExit();
            break;
        case GS_PLANET:
            PlanetExit();
            break;
        case GS_GAMEOPTIONS:
            GameOptionsExit();
            break;
        case GS_LEVEL:
            g_NATIVE_PAUSE_PENDING = 0;
            LevelExit();
            break;
        case GS_INSTRUCT:
            InstructMenuExit();
            break;
        case GS_ORDER:
            OrderMenuExit();
            break;
        case GS_NAMEENTRY:
            NameEntryExit();
            break;
        case GS_BONUS:
            BonusExit();
            break;
        case GS_ENDSCREEN:
            EndScreenExit();
            break;
        case GS_HISCORES:
            HiscoreMenuExit();
            break;
        }
}


static void
_init_sim_time(void)
{
  g_CLOCK_IOREQ = CreateTimerIOReq();
  if(g_CLOCK_IOREQ < 0)
    game_asset_panic("(system clock)", "timer request");
  g_CLOCK_READ.ioi_Command = CMD_READ;
  g_CLOCK_READ.ioi_Flags = IO_QUICK;
  g_CLOCK_READ.ioi_Unit = TIMER_UNIT_USEC;
  g_CLOCK_READ.ioi_Recv.iob_Buffer = &g_CLOCK_SAMPLE;
  g_CLOCK_READ.ioi_Recv.iob_Len = sizeof(g_CLOCK_SAMPLE);
  g_NATIVE_PIT_VALID = 0;
  _sample_sim_time();
}


static void
_sample_sim_time(void)
{
  /* Timer-device reads returned valid native timestamps where
   * SampleSystemTimeTV reported an out-of-range microsecond field in PAL. */
#ifndef JAZZ_SMOKE_MENU_FLOW
  if(DoIO(g_CLOCK_IOREQ, &g_CLOCK_READ) < 0)
    game_asset_panic("(system clock)", "timer read");
#endif
  {
    u32 now = GameTimeUsec();
    u32 elapsed;
    u32 seconds;
    u32 remainder;
    u32 scaled;
    u32 fraction;
    u32 cycles;

    if(!g_NATIVE_PIT_VALID)
      {
        g_NATIVE_PIT_LAST_USEC = now;
        g_NATIVE_PIT_CYCLES = 0;
        g_NATIVE_PIT_FRACTION = 0;
        g_NATIVE_COUNTDOWN_UNITS = 0;
        // Original DS:3e48 starts at zero: the first IRQ decrements the countdown.
        g_NATIVE_COUNTDOWN_IRQS = (GAME_NATIVE_COUNTDOWN_IRQS - 1U);
        g_NATIVE_PIT_VALID = 1;
        return;
      }

    elapsed = (now - g_NATIVE_PIT_LAST_USEC);
    g_NATIVE_PIT_LAST_USEC = now;
    seconds = (elapsed / 1000000U);
    remainder = (elapsed % 1000000U);
    scaled = (remainder * 193U);
    //1193180 =1000000 +193*1000 +180, keeping every product within u32.
    // Whole seconds add30 cycles modulo17045, since1193180=70*17045+30.
    cycles = ((seconds * 30U) + remainder + (scaled / 1000U));
    fraction = (((scaled % 1000U) * 1000U) + (remainder * 180U) +
                g_NATIVE_PIT_FRACTION);
    cycles += (fraction / 1000000U);
    g_NATIVE_PIT_FRACTION = (fraction % 1000000U);
    cycles += g_NATIVE_PIT_CYCLES;
    g_NATIVE_COUNTDOWN_IRQS += ((seconds * 70U) + (cycles / 17045U));
    g_NATIVE_COUNTDOWN_UNITS += (g_NATIVE_COUNTDOWN_IRQS / GAME_NATIVE_COUNTDOWN_IRQS);
    g_NATIVE_COUNTDOWN_IRQS %= GAME_NATIVE_COUNTDOWN_IRQS;
    g_NATIVE_PIT_CYCLES = (cycles % 17045U);
  }
}


static
void
_reset_sim_clock(void)
{
  _sample_sim_time();
  sim_clock_reset(&g_SIM_CLOCK, (u32)g_CLOCK_SAMPLE.tv_sec,
                  (u32)g_CLOCK_SAMPLE.tv_usec);
}


void
GameCommitNativePause(void)
{
  if(!GameNativePausePending())
    {
      g_NATIVE_PAUSE_PENDING = 0;
      return;
    }

  assert(!g_PAUSED);
  g_NATIVE_PAUSE_PENDING = 0;
  g_PAUSED = 1;
  g_PAD_PENDING = 0;
  gGame.padPressed = 0;
  _reset_sim_clock();
  g_PAUSE_STARTED_USEC = GameTimeUsec();
}


static
Err
_transition_state(GameState *active_)
{
  Err err;
  int modal;
  int reload;
  GameState previous = *active_;

  if((gGame.state == *active_) &&
     !((gGame.state == GS_LEVEL) && LevelLoadPending()))
    return 0;
  native_present_forget_hud();   // Enter/exit can replace owners without presenting.
  if(g_RESIDENT_GAME == GS_LEVEL)
    LevelForgetHardwareHud();
  modal = ((gGame.state == GS_GAMEOPTIONS) || (gGame.state == GS_SAVE) ||
           (gGame.state == GS_LOAD) || (gGame.state == GS_SETUP));
  reload = ((gGame.state == GS_LEVEL) && LevelLoadPending());

  if(g_PAUSED && (*active_ == GS_LEVEL) &&
     (g_RESIDENT_GAME == GS_LEVEL) && !LevelLoadPending())
    LevelNativeClockResume();

  if((int)*active_ != g_RESIDENT_GAME)
    StateExitFor(*active_);
  if((g_RESIDENT_GAME >= 0) &&
     ((!modal && ((int)gGame.state != g_RESIDENT_GAME)) || reload))
    {
      StateExitFor((GameState)g_RESIDENT_GAME);
      g_RESIDENT_GAME = -1;
    }
  *active_ = gGame.state;
  g_PAUSED = 0;
  g_NATIVE_PAUSE_PENDING = 0;
  g_PAD_PENDING = 0;
  gGame.padPressed = 0;
  if((int)gGame.state == g_RESIDENT_GAME)
    err = 0;
  else
    {
      /* Retail 2:1577 / 16fc / 26ca displays once before I/O; the Planet
         approach belongs to this same load. Resident returns and demos skip it. */
      err = 0;
      if((gGame.state == GS_PLANET) ||
         ((gGame.state == GS_LEVEL) && (previous != GS_PLANET) && !LevelIsDemo()))
        {
          LevelDrawPendingLoading();
          err = _queue_paced_frame();
        }
      else if(gGame.state == GS_BONUS)
        {
          int map = BonusPendingLoadingMap(MenuChosenMap());
          if(map >= 0)
            {
              LoadingDrawBonus(map);
              err = _queue_paced_frame();
            }
        }
      if(err >= 0)
        err = StateEnter();
      if((err >= 0) && ((gGame.state == GS_LEVEL) || (gGame.state == GS_BONUS)))
        g_RESIDENT_GAME = (int)gGame.state;
    }
  GameSuppressPadUntilRelease();
  _reset_sim_clock();
  if(err < 0)
    {
      kprintf("state enter failed: %ld\n", (long)err);
      gGame.quit = 1;
    }
  return err;
}


static
void
_advance_game(void)
{
  GameState active = gGame.state;
  u32 steps;
  int bonus_batch;

  u32 generation = LevelGeneration();
  if(active == GS_LEVEL)
    EventBeginFrame();

  if(g_NATIVE_PAUSE_PENDING && !GameNativePausePending())
    g_NATIVE_PAUSE_PENDING = 0;

  if((active != GS_LEVEL) && (active != GS_BONUS))
    return;

  /* The attract demo is not interactive: any controller press leaves it
   * for the menu. Do this before pause/quit handling so Start/X cannot
   * turn the demo into a paused or options screen. */
  if((((active == GS_BONUS) && BonusIsDemo()) ||
      ((active == GS_LEVEL) && LevelIsDemo())) && (gGame.padPressed != 0))
    {
      g_PAUSED = 0;
      g_PAD_PENDING = 0;
      gGame.state = GS_MENU;
      GameSuppressPadUntilRelease();
      _reset_sim_clock();
      return;
    }

  if((active == GS_BONUS) && BonusIsQuitPending())
    {
      if((gGame.padPressed & (ControlA | ControlStart)) != 0)
        BonusAcceptQuit();
      else if((gGame.padPressed & (ControlB | ControlX)) != 0)
        {
          BonusCancelQuit();
          GameSuppressPadUntilRelease();
        }

      g_PAD_PENDING = 0;
      _reset_sim_clock();
      return;
    }

  if((gGame.padPressed & ControlX) != 0)
    {
      if(active == GS_BONUS)
        {
          g_PAUSED = 0;
          g_PAD_PENDING = 0;
          BonusRequestQuit();
          GameSuppressPadUntilRelease();
          _reset_sim_clock();
          return;
        }

      MenuSetReturnState((int)active);
      gGame.state = GS_GAMEOPTIONS;
      return;
    }

  if((active == GS_LEVEL) &&
     ((gGame.padPressed & (ControlLeftShift | ControlRightShift)) != 0))
    {
      MenuSetReturnState((int)active);
      gGame.state = ((gGame.padPressed & ControlLeftShift) ? GS_LOAD : GS_SAVE);
      return;
    }

  if(((gGame.padPressed & ControlStart) != 0) &&
     (active == GS_LEVEL) && !g_PAUSED)
    {
      // Original P finishes the current native image before its blocking wait.
      g_NATIVE_PAUSE_PENDING = 1;
      g_NATIVE_PAUSE_REQUEST_GENERATION = generation;
    }
  else if((gGame.padPressed & ControlStart) != 0)
    {
      g_PAUSED = (g_PAUSED ^ 1);
      g_PAUSE_STARTED_USEC = GameTimeUsec();
      g_PAD_PENDING = 0;
      if(!g_PAUSED)
        {
          if(active == GS_LEVEL)
            LevelNativeClockResume();
          else if(active == GS_BONUS)
            BonusNativeClockResume();
          GameSuppressPadUntilRelease();
        }

      _reset_sim_clock();
      return;
    }

  if(g_PAUSED)
    {
      g_PAD_PENDING = 0;
      _reset_sim_clock();
      return;
    }

  g_PAD_PENDING = (g_PAD_PENDING | gGame.padPressed);
  // Retail5:6bda..8e93 completes one world, image and display per outer loop.
  // Only non-WORLD scenes retain elapsed-time catch-up; PAL is not resampled.
  steps = ((active == GS_LEVEL) ? 1U :
           sim_clock_advance(&g_SIM_CLOCK, (u32)g_CLOCK_SAMPLE.tv_sec,
                             (u32)g_CLOCK_SAMPLE.tv_usec));
  bonus_batch = ((active == GS_BONUS) && (steps > 1U));
  if(bonus_batch)
    BonusAdvanceBegin();
  while(steps != 0)
    {
      if(g_SLOW_MOTION)
        {
          g_SLOW_PHASE ^= 1;
          if(g_SLOW_PHASE)
            {
              --steps;
              continue;
            }
        }
      gGame.padPressed = g_PAD_PENDING;
      g_PAD_PENDING = 0;
      if(active == GS_LEVEL)
        LevelStep();
      else
        BonusSim();
      if((gGame.state != active) || gGame.quit)
        {
          g_NATIVE_PAUSE_PENDING = 0;
          break;
        }

      if((active == GS_LEVEL) &&
         (LevelLoadPending() || (LevelGeneration() != generation)))
        {
          // Settle a queued map replacement before the next input/frame pump.
          g_NATIVE_PAUSE_PENDING = 0;
          _reset_sim_clock();
          GameSuppressPadUntilRelease();
          break;
        }

      if(g_PAUSED)
        break;

      --steps;
    }

  if(bonus_batch)
    BonusAdvanceEnd();
}


static
void
_present_scene(void)
{
  // The only interval that can retain HUD slot bits is uninterrupted LEVEL
  // projection. End it before any menu/Bonus/pause or resident underlay
  // painter, even if a combined update/draw changes scenes without a flip.
  if(gGame.state != GS_LEVEL || g_PAUSED || g_RESIDENT_GAME == GS_BONUS)
    native_present_forget_hud();
  if((int)gGame.state != g_RESIDENT_GAME)
    {
      if(g_RESIDENT_GAME == GS_LEVEL)
        LevelDraw();
      else if(g_RESIDENT_GAME == GS_BONUS)
        BonusDraw();
    }
  switch(gGame.state)
    {
      case GS_TITLE:
        TitleUpdate();
        break;
      case GS_MENU:
        MainMenuUpdate();
        break;
      case GS_EPISODE:
        EpisodeMenuUpdate();
        break;
      case GS_DIFFICULTY:
        DifficultyMenuUpdate();
        break;
      case GS_LOAD:
        LoadMenuUpdate();
        break;
      case GS_SAVE:
        SaveMenuUpdate();
        break;
      case GS_SETUP:
        SetupMenuUpdate();
        break;
      case GS_QUIT:
        QuitMenuUpdate();
        break;
      case GS_PLANET:
        PlanetUpdate();
        break;
      case GS_GAMEOPTIONS:
        GameOptionsUpdate();
        break;
      case GS_LEVEL:
        g_LEVEL_DRAW_ACTIVE = 1;
        LevelDraw();
        g_LEVEL_DRAW_ACTIVE = 0;
        break;
      case GS_ENDSCREEN:
        EndScreenUpdate();
        break;
      case GS_HISCORES:
        HiscoreMenuUpdate();
        break;
      case GS_INSTRUCT:
        InstructMenuUpdate();
        break;
      case GS_ORDER:
        OrderMenuUpdate();
        break;
      case GS_NAMEENTRY:
        NameEntryUpdate();
        break;
      case GS_BONUS:
        BonusDraw();
        if(g_PAUSED)
          {
            u32 elapsed = (GameTimeUsec() - g_PAUSE_STARTED_USEC);
            s32 count;
            s32 pairs;
            s32 y;

            // Native bonus pause rises from187 to5 with paired velocities -13..-1.
            if(elapsed > 500000U)
              elapsed = 500000U;
            count = (s32)((((elapsed / 1000U) * GAME_NATIVE_HZ_MILLI) / 1000000U) + 1U);
            if(count > 26)
              count = 26;
            pairs = (count >> 1);
            y = (187 + (pairs * (pairs - 27)));
            if((count & 1) != 0)
              y += (pairs - 13);
            BonusDrawPause(y);
          }
        break;
      default:
        gGame.quit = 1;
        break;
    }
}

static Err _present_frame(void)
{
    Err err;
    ScreenContext *sc = &gGame.sc;

    // Refuse subsequent direct draws if anything outside this rotation queued
    // an unexpected member through this pump. Keep the legacy pump unchanged.
    if((g_LEVEL_DRAW_GROUP != sc->sc_ScreenGroup) ||
       (sc->sc_curScreen != g_LEVEL_DRAW_SLOT) || (sc->sc_nScreens != GAME_DISPLAY_BUFFERS) ||
       (sc->sc_Screens[g_LEVEL_DRAW_SLOT] != g_LEVEL_DRAW_OWNERS[g_LEVEL_DRAW_SLOT].screen))
        g_LEVEL_DRAW_GROUP = 0;

    if(g_PRESENT_PENDING && (GrafBase->gf_VBLNumber == g_PRESENT_FIELD))
        {
            err = WaitVBL(sVblIOReq, 1);
            if(err < 0)
                return err;
        }
    err = DisplayScreen(gGame.sc.sc_Screens[gGame.sc.sc_curScreen], 0);
    if(err < 0)
        return err;
    g_PRESENT_FIELD = GrafBase->gf_VBLNumber;
    g_PRESENT_PENDING = 1;
    if(++gGame.sc.sc_curScreen == gGame.sc.sc_nScreens)
        gGame.sc.sc_curScreen = 0;
    if(g_LEVEL_DRAW_GROUP > 0)
        g_LEVEL_DRAW_SLOT = sc->sc_curScreen;
    return 0;
}


static
Err
_queue_paced_frame(void)
{
  u32 field;
  u32 elapsed;
  u32 next = 2U;
  Err err;

  if(g_QUEUE_INTERVAL != 0U)
    {
      err = WaitIO(g_QUEUE_IOREQ);
      if(err < 0)
        return err;
      err = QueryGraphics(QUERYGRAF_TAG_FIELDCOUNT, &field);
      if(err < 0)
        return err;
      elapsed = (field - g_QUEUE_FIELD);
      // The new queue's stamp can cross a field after its timer was armed.
      if(elapsed < g_QUEUE_INTERVAL)
        {
          err = WaitVBL(sVblIOReq, (g_QUEUE_INTERVAL - elapsed));
          if(err < 0)
            return err;
        }
    }
  if((gGame.sc.sc_DisplayType == DI_TYPE_PAL1) && (++g_PAL_PHASE == 3U))
    {
      g_PAL_PHASE = 0;
      next = 1U;
    }

  // Arm the next interval now, not after its rendering work. An IRQ
  // between an end-of-frame field query and a relative wait costs a field.
  err = WaitVBLDefer(g_QUEUE_IOREQ, next);
  if(err < 0)
    return err;
  err = _present_frame();
  g_WORLD_DEFERRED = 0;
  if(err < 0)
    return err;
  err = QueryGraphics(QUERYGRAF_TAG_FIELDCOUNT, &g_QUEUE_FIELD);
  if(err < 0)
    return err;

  // NTSC: two fields. PAL: five fields per three pictures, not 25 FPS.
  g_QUEUE_INTERVAL = next;
  return 0;
}


// Return 1 only for a successful queue, 0 to poll again, or a folio error.
// Preserve each WORLD step and indexed paint. Only the final projection is
// dispensable when we are still in the field of the previous queue. Menus
// update inside their draw, so they must always run before that decision.
static
int
_pump_scene(GameState active_)
{
  int gameplay = ((active_ == GS_LEVEL) || (active_ == GS_BONUS));
  u32 field;
  Err err;

  if(!gameplay)
    {
      _present_scene();
      if((gGame.state != active_) || gGame.quit)
        return 0;
    }
  // Bonus already batches elapsed steps. Waiting before its floor pass
  // would leave just one field of a two-field budget for the entire draw.
  if((active_ != GS_BONUS) && (g_QUEUE_INTERVAL == 2U) &&
     !g_PAUSED && !g_WORLD_DEFERRED)
    {
      err = QueryGraphics(QUERYGRAF_TAG_FIELDCOUNT, &field);
      if(err < 0)
        return err;
      if(field == g_QUEUE_FIELD)
        {
          // Admit at most one more WORLD paint, without spending its
          // projection budget asleep. The final queue still waits if early.
          if(active_ == GS_LEVEL)
            {
              g_WORLD_DEFERRED = 1;
              return 0;
            }
          err = WaitVBL(sVblIOReq, 1);
          return ((err < 0) ? err : 0);
        }
    }
  if(gameplay)
    _present_scene();
  err = _queue_paced_frame();
  return ((err < 0) ? err : 1);
}


static
Err
_create_game_display(void)
{
  TagArg tags[] =
    {
      {CSG_TAG_DISPLAYTYPE, (void *)DI_TYPE_NTSC},
      {CSG_TAG_SCREENCOUNT, (void *)GAME_DISPLAY_BUFFERS},
      {CSG_TAG_SCREENHEIGHT, (void *)GAME_SCREEN_H},
      {CSG_TAG_DISPLAYHEIGHT, (void *)GAME_SCREEN_H},
      {CSG_TAG_DONE, NULL}
    };
  ScreenContext *sc = &gGame.sc;
  Screen *screen;
  u32 display_type;
  u32 page_size;
  u32 i;
  int stock_layout = 1;
  Err err;

  native_present_forget_hud();
  g_LEVEL_DRAW_GROUP = 0;
  err = OpenGraphicsFolio();
  if(err < 0)
    return err;
  err = QueryGraphics(QUERYGRAF_TAG_DEFAULTDISPLAYTYPE, &display_type);
  if(err < 0)
    {
      CloseGraphicsFolio();
      return err;
    }
  if((display_type == DI_TYPE_PAL1) || (display_type == DI_TYPE_PAL2))
    tags[0].ta_Arg = (void *)DI_TYPE_PAL1;
  sc->sc_ScreenGroup = CreateScreenGroup(sc->sc_Screens, tags);
  if(sc->sc_ScreenGroup < 0)
    {
      CloseGraphicsFolio();
      return sc->sc_ScreenGroup;
    }
  err = AddScreenGroup(sc->sc_ScreenGroup, NULL);
  if(err < 0)
    {
      DeleteScreenGroup(sc->sc_ScreenGroup);
      CloseGraphicsFolio();
      return err;
    }
  sc->sc_DisplayType = (u32)tags[0].ta_Arg;
  sc->sc_nScreens = GAME_DISPLAY_BUFFERS;
  sc->sc_BitmapWidth = GAME_SCREEN_W;
  sc->sc_BitmapHeight = GAME_SCREEN_H;
  page_size = GetPageSize(MEMTYPE_VRAM);
  sc->sc_nFrameBufferPages =
    ((GAME_SCREEN_W * GAME_SCREEN_H * 2 + page_size - 1) / page_size);
  sc->sc_nFrameByteCount = (sc->sc_nFrameBufferPages * page_size);
  for(i = 0; i < GAME_DISPLAY_BUFFERS; i++)
    {
      screen = (Screen *)LookupItem(sc->sc_Screens[i]);
      sc->sc_Bitmaps[i] = screen->scr_TempBitmap;
      sc->sc_BitmapItems[i] = sc->sc_Bitmaps[i]->bm.n_Item;
      memset(sc->sc_Bitmaps[i]->bm_Buffer, 0,
             GAME_SCREEN_W * GAME_SCREEN_H * 2);
      g_LEVEL_DRAW_OWNERS[i].screen = sc->sc_Screens[i];
      g_LEVEL_DRAW_OWNERS[i].bitmap = sc->sc_BitmapItems[i];
      g_LEVEL_DRAW_OWNERS[i].buffer = sc->sc_Bitmaps[i]->bm_Buffer;
      g_LEVEL_DRAW_OWNERS[i].vdl = screen->scr_VDLItem;
      g_LEVEL_DRAW_OWNERS[i].pitch_control = sc->sc_Bitmaps[i]->bm_REGCTL0;
      if((sc->sc_Bitmaps[i]->bm_Width != GAME_SCREEN_W) ||
         (sc->sc_Bitmaps[i]->bm_Height != GAME_SCREEN_H) ||
         (sc->sc_Bitmaps[i]->bm_CEControl != (s32)CECONTROL_DEFAULT))
        stock_layout = 0;
      err = DisableHAVG(sc->sc_Screens[i]);
      if(err >= 0)
        err = DisableVAVG(sc->sc_Screens[i]);
      if(err < 0)
        {
          DeleteScreenGroup(sc->sc_ScreenGroup);
          CloseGraphicsFolio();
          return err;
        }
    }
  // All three visible backings were zeroed. The default CEL projector retains
  // their V bit (15); Bonus is the only other CPU writer and admits only RGB555.
  // _present_frame waits for the previous VBL before queueing the next item,
  // so its third, distinct slot is neither front nor queued during LevelDraw.
  // Screen zero is the initial front. Start the pump on the first back slot.
  sc->sc_curScreen = 1;
  g_LEVEL_DRAW_SLOT = sc->sc_curScreen;
  if(stock_layout)
    g_LEVEL_DRAW_GROUP = sc->sc_ScreenGroup;
  g_QUEUE_IOREQ = CreateVBLIOReq();
  if(g_QUEUE_IOREQ < 0)
    {
      err = DeleteBasicDisplay(sc);
      if(err < 0)
        kprintf("DeleteBasicDisplay failed: %ld\n", (long)err);
      return g_QUEUE_IOREQ;
    }

  g_QUEUE_INTERVAL = 0U;
  g_PAL_PHASE = 0U;
  return 0;
}


static
void
_delete_game_display(void)
{
  // Portfolio aborts and joins an outstanding timer when deleting its item.
  Err err = DeleteVBLIOReq(g_QUEUE_IOREQ);

  if(err < 0)
    kprintf("Delete paced VBL request failed: %ld\n", (long)err);
  err = DeleteBasicDisplay(&gGame.sc);
  if(err < 0)
    kprintf("DeleteBasicDisplay failed: %ld\n", (long)err);
}


int main(int argc, char **argv)
{
    Err err;
    GameState prev;

    (void)argc;
    (void)argv;

    kprintf("jazz3do boot\n");

    memset(&gGame, 0, sizeof(gGame));
    gGame.state = GS_TITLE;
    prev = GS_TITLE;

    err = InitControlPad(1);
    if (err < 0)
        {
            kprintf("InitControlPad failed: ");
            PrintfSysErr(err);
            return (int)err;
        }

    err = _create_game_display();
    if (err < 0)
        {
            kprintf("native display creation failed: ");
            PrintfSysErr(err);
            KillControlPad();
            return (int)err;
        }

    GameReserveScreen();
    LevelReserveAssets();
    EventReserveSprites();
    FontInit();
    SfxInit();
    err = MusicInit();
    if (err < 0)
        {
            kprintf("MusicInit failed: %ld\n", (long)err);
            PrintfSysErr(err);
            _delete_game_display();
            KillControlPad();
            return (int)err;
        }

    /* NVRAM persistence: hiscores and settings once at boot. */
    SaveLoad();
    MenuRestoreSelection((int)SaveLastEpisode(), (int)gSave.settings.difficulty);
    GameSetSfxVolume(gSave.settings.sfxVol);
    MusicSetVolume(gSave.settings.musicVol);
    _init_sim_time();
    _reset_sim_clock();

    err = StateEnter();
    if (err < 0)
        {
            kprintf("initial state enter failed: %ld\n", (long)err);
            DeleteTimerIOReq(g_CLOCK_IOREQ);
            _delete_game_display();
            KillControlPad();
            return (int)err;
        }

    sVblIOReq = CreateVBLIOReq();
    if(sVblIOReq < 0)
      {
        kprintf("CreateVBLIOReq failed: %ld\n", (long)sVblIOReq);
        StateExitFor(prev);
        DeleteTimerIOReq(g_CLOCK_IOREQ);
        _delete_game_display();
        KillControlPad();
        return (int)sVblIOReq;
      }

    _reset_sim_clock();
    while(!gGame.quit)
      {
        PollPad();
        _sample_sim_time();
        _advance_game();
        err = _transition_state(&prev);
        if((err < 0) || gGame.quit)
          break;

        err = _pump_scene(prev);
        if(err < 0)
          {
            kprintf("frame presentation failed: %ld\n", (long)err);
            break;
          }
        if(gGame.state != prev)
          {
            // Menu update/draw is combined. Do not display its old buffer
            // after the update has selected a different asset owner.
            err = _transition_state(&prev);
            if(err < 0)
              break;
          }
      }

    StateExitFor(prev);
    if((g_RESIDENT_GAME >= 0) && ((int)prev != g_RESIDENT_GAME))
      StateExitFor((GameState)g_RESIDENT_GAME);
    MusicStop();
    err = DeleteTimerIOReq(g_CLOCK_IOREQ);
    if(err < 0)
      kprintf("DeleteTimerIOReq failed: %ld\n", (long)err);
    err = DeleteVBLIOReq(sVblIOReq);
    if(err < 0)
      kprintf("DeleteVBLIOReq failed: %ld\n", (long)err);

    _delete_game_display();
    KillControlPad();

    return 0;
}
