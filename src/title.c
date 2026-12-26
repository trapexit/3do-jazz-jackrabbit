/* Copyright (c) 2026. Retail compiled scene playback at the DOS canvas size. */
// Owns one small timeline; frame CELs borrow the existing shared screen owner.
#include "game.h"

#include "level.h"
#include "music.h"
#include "scene_animation.h"

#include "blockfile.h"
#include "celutils.h"
#include "controlpad.h"
#include "event.h"
#include "mem.h"

#include "assert.h"
#include "stdio.h"
#include "string.h"

#define SCENE_HEADER_BYTES 8U
#define SCENE_PAGE_BYTES 24U
#define SCENE_CONTROL_BYTES 52U
#define SCENE_MUSIC_BYTES 32U
#define SCENE_USEC_PER_SECOND 1000000U
#define SCENE_RATE_SCALE 256U
#define SCENE_PATH_BYTES 64U
#define SCENE_NATIVE_HZ_MILLI 70086U
#define SCENE_NATIVE_CLOCK_UNITS 1000000000U
#define SCENE_FADE_STEPS 15U
#define SCENE_FADE_GAIN_STEP 17U
#define SCENE_FADE_SCALE 256U
#define SCENE_PIT_HZ 1193180U
#define SCENE_IRQ_REQUEST_HZ 70U
#define SCENE_IRQ_DIVISOR (SCENE_PIT_HZ / SCENE_IRQ_REQUEST_HZ)
#define SCENE_BIOS_DIVISOR (65536000U / SCENE_IRQ_DIVISOR)
#define SCENE_TRANSITION_FADE 0U
#define SCENE_TRANSITION_CIRCLE 2U
#define SCENE_TRANSITION_CUT 4U
#define SCENE_ACTIVE_PROMPT 2U
#define SCENE_CIRCLE_RADII 222U
#define SCENE_CIRCLE_RADII_PER_TICK 3U
#define SCENE_CIRCLE_TICKS (SCENE_CIRCLE_RADII / SCENE_CIRCLE_RADII_PER_TICK)
#define SCENE_MASK_ROW_BYTES 32U
#define SCENE_MASK_PACKET_PIXELS 64U
#define SCENE_CIRCLE_CENTER_X (GAME_SCREEN_W / 2)
#define SCENE_CIRCLE_CENTER_Y (GAME_SCREEN_H / 2)
#define SCENE_MASK_BYTES (GAME_SCREEN_H * SCENE_MASK_ROW_BYTES)
#define SCENE_REVEAL_STORAGE_BYTES (SCENE_MASK_BYTES + \
                                    (GAME_SCREEN_H * ((2U * sizeof(s32)) + sizeof(u8))))
#define SCENE_CD_SECTOR_BYTES 2048U

typedef enum ScenePhase
  {
    ScenePhase_IN,
    ScenePhase_HOLD,
    ScenePhase_OUT,
    ScenePhase_FINISHED
  } ScenePhase;

static CCB *g_SCENE_CEL;
static u8 *g_SCENE_SCRIPT;
static u32 g_SCENE_BYTES;
static u32 g_SCENE_PAGES;
static u32 g_SCENE_PAGE;
static u32 g_SCENE_LOADED_FRAME;
static u32 g_SCENE_ELAPSED;
static u32 g_SCENE_PAGE_ELAPSED;
static u32 g_SCENE_LAST_USECS;
static const u8 *g_SCENE_CONTROLS;
static const char *g_SCENE_PREFIX;
static int g_SCENE_MUSIC_OWNED;
static ScenePhase g_SCENE_PHASE;
static u32 g_SCENE_FADE_LEVEL;
static u32 g_SCENE_FADE_CARRY;
static int g_SCENE_NEXT_PAGE;
static int g_SCENE_DECLINED;
static s32 g_SCENE_COLOR_LEVEL[MAXSCREENS];
static u32 g_SCENE_COLOR_ENTRIES[32];
// Packed mask and exact row spans borrow the screen bucket before its protected tail.
static CCB g_SCENE_MASK_CEL;
static u8 *g_SCENE_MASK;
static s32 *g_SCENE_REVEAL_LEFT;
static s32 *g_SCENE_REVEAL_RIGHT;
static u8 *g_SCENE_REVEAL_WRAP;
static u32 g_SCENE_REVEAL_RADIUS;
static u32 g_SCENE_REVEAL_TICKS;
static u32 g_SCENE_CLEAR_COLOR;

static
u32
_scene_word(const u8 *bytes_)
{
  return (((u32)bytes_[0] << 24) | ((u32)bytes_[1] << 16) |
          ((u32)bytes_[2] << 8) | bytes_[3]);
}


static
const u8 *
_scene_page(void)
{
  assert(g_SCENE_PAGE < g_SCENE_PAGES);
  return (g_SCENE_SCRIPT + SCENE_HEADER_BYTES + (g_SCENE_PAGE * SCENE_PAGE_BYTES));
}


static
u32
_scene_transition(void)
{
  return _scene_word(g_SCENE_CONTROLS + (g_SCENE_PAGE * SCENE_CONTROL_BYTES) + 40U);
}


static
u32
_scene_surface_capacity(void)
{
  u32 capacity = LevelModalScreenStorageCapacity();

  if(capacity == 0U)
    capacity = GameScreenStorageCapacity();
  if(capacity < (SCENE_REVEAL_STORAGE_BYTES + (GAME_SCREEN_W * GAME_SCREEN_H * sizeof(u16))))
    game_asset_panic(g_SCENE_PREFIX, "scene surface and reveal owner capacity");
  return capacity;
}


// Admit the CEL directly below the reserved reveal tail, without a second owner/read.
static
void
_scene_load_static(const char *path_)
{
  u32 capacity = _scene_surface_capacity();
  void *owner = GameBorrowScreenStorage(capacity);
  s32 bytes;

  // LoadFileHere reads whole device blocks; keep admission integral on the CD.
  capacity = (((capacity - SCENE_REVEAL_STORAGE_BYTES) / SCENE_CD_SECTOR_BYTES) *
              SCENE_CD_SECTOR_BYTES);
  if(LoadFileHere(path_, &bytes, owner, capacity) == NULL)
    game_asset_panic(path_, "scene bounded screen read");
  g_SCENE_CEL = ParseCel(owner, bytes);
  if(g_SCENE_CEL == NULL)
    game_asset_panic(path_, "scene bounded screen CEL parse");
}




// Native6:245b copies a word after clipping its FIRST indexed pixel only.
static
void
_scene_reveal_word(s32 x_, s32 y_)
{
  if((x_ < 0) || (x_ >= GAME_SCREEN_W) || (y_ < 0) || (y_ >= GAME_SCREEN_H))
    return;
  if(x_ < g_SCENE_REVEAL_LEFT[y_])
    g_SCENE_REVEAL_LEFT[y_] = x_;
  if((x_ + 2) > g_SCENE_REVEAL_RIGHT[y_])
    g_SCENE_REVEAL_RIGHT[y_] = (((x_ + 2) > GAME_SCREEN_W) ? GAME_SCREEN_W : (x_ + 2));
  if((x_ == (GAME_SCREEN_W - 1)) && (y_ < (GAME_SCREEN_H - 1)))
    g_SCENE_REVEAL_WRAP[y_ + 1] = 1;
}


// Exact midpoint recurrence from6:249a, including its two-pixel horizontal copy.
static
void
_scene_reveal_circle(s32 radius_)
{
  s32 x = radius_;
  s32 y = 0;
  s32 decrease = (-2 - (2 * radius_));
  s32 increase = 1;
  s32 error = 0;

  while((-decrease) >= increase)
    {
      _scene_reveal_word((SCENE_CIRCLE_CENTER_X + y), (SCENE_CIRCLE_CENTER_Y + x));
      _scene_reveal_word((SCENE_CIRCLE_CENTER_X - y), (SCENE_CIRCLE_CENTER_Y + x));
      _scene_reveal_word((SCENE_CIRCLE_CENTER_X - y), (SCENE_CIRCLE_CENTER_Y - x));
      _scene_reveal_word((SCENE_CIRCLE_CENTER_X + y), (SCENE_CIRCLE_CENTER_Y - x));
      _scene_reveal_word((SCENE_CIRCLE_CENTER_X + x), (SCENE_CIRCLE_CENTER_Y - y));
      _scene_reveal_word((SCENE_CIRCLE_CENTER_X - x), (SCENE_CIRCLE_CENTER_Y - y));
      _scene_reveal_word((SCENE_CIRCLE_CENTER_X + x), (SCENE_CIRCLE_CENTER_Y + y));
      _scene_reveal_word((SCENE_CIRCLE_CENTER_X - x), (SCENE_CIRCLE_CENTER_Y + y));
      y++;
      error += increase;
      if(error > radius_)
        {
          error += decrease;
          decrease += 2;
          x--;
        }

      increase += 2;
    }
}


static
void
_scene_mask_run(u8 *row_, u32 *cursor_, u32 count_, int visible_)
{
  u32 length;

  while(count_ != 0U)
    {
      length = ((count_ > SCENE_MASK_PACKET_PIXELS) ? SCENE_MASK_PACKET_PIXELS : count_);
      assert((*cursor_ + 3U) < SCENE_MASK_ROW_BYTES);
      row_[(*cursor_)++] = (u8)((visible_ ? 0x80U : 0xc0U) | (length - 1U));
      if(!visible_)
        {
          row_[(*cursor_)++] = (u8)(g_SCENE_CLEAR_COLOR >> 8);
          row_[(*cursor_)++] = (u8)g_SCENE_CLEAR_COLOR;
        }

      count_ -= length;
    }
}


static
void
_scene_rebuild_mask(void)
{
  u8 *row;
  u32 cursor;
  u32 y;
  u32 left;
  u32 right;
  u32 wrap;

  for(y = 0; y < GAME_SCREEN_H; y++)
    {
      row = ((u8 *)g_SCENE_MASK + (y * SCENE_MASK_ROW_BYTES));
      row[0] = 0;
      row[1] = ((SCENE_MASK_ROW_BYTES / sizeof(u32)) - 2U);
      cursor = 2;
      left = (u32)g_SCENE_REVEAL_LEFT[y];
      right = (u32)g_SCENE_REVEAL_RIGHT[y];
      if(right == 0U)
        left = 0;
      wrap = (((left != 0U) && (g_SCENE_REVEAL_WRAP[y] != 0)) ? 1U : 0U);
      _scene_mask_run(row, &cursor, wrap, 1);
      _scene_mask_run(row, &cursor, (left - wrap), 0);
      _scene_mask_run(row, &cursor, (right - left), 1);
      _scene_mask_run(row, &cursor, (GAME_SCREEN_W - right), 0);
      row[cursor] = 0;
    }
}


static
void
_scene_reveal_radii(u32 stop_)
{
  while(g_SCENE_REVEAL_RADIUS < stop_)
    {
      _scene_reveal_circle((s32)g_SCENE_REVEAL_RADIUS);
      g_SCENE_REVEAL_RADIUS++;
    }

  _scene_rebuild_mask();
}


static
void
_scene_begin_reveal(void)
{
  u32 y;
  u32 capacity = _scene_surface_capacity();
  u8 *owner = (u8 *)GameBorrowScreenStorage(capacity);

  g_SCENE_MASK = (owner + (capacity - SCENE_REVEAL_STORAGE_BYTES));
  g_SCENE_REVEAL_LEFT = (s32 *)(g_SCENE_MASK + SCENE_MASK_BYTES);
  g_SCENE_REVEAL_RIGHT = (g_SCENE_REVEAL_LEFT + GAME_SCREEN_H);
  g_SCENE_REVEAL_WRAP = (u8 *)(g_SCENE_REVEAL_RIGHT + GAME_SCREEN_H);
  g_SCENE_CLEAR_COLOR = _scene_word(g_SCENE_CONTROLS +
                                    (g_SCENE_PAGE * SCENE_CONTROL_BYTES) + 48U);

  for(y = 0; y < GAME_SCREEN_H; y++)
    {
      g_SCENE_REVEAL_LEFT[y] = GAME_SCREEN_W;
      g_SCENE_REVEAL_RIGHT[y] = 0;
      g_SCENE_REVEAL_WRAP[y] = 0;
    }

  if(InitCel(&g_SCENE_MASK_CEL,
             GAME_SCREEN_W,
             GAME_SCREEN_H,
             16,
             CREATECEL_UNCODED) != (GAME_SCREEN_W * GAME_SCREEN_H * sizeof(u16)))
    game_asset_panic(g_SCENE_PREFIX, "scene occlusion CEL geometry");
  g_SCENE_MASK_CEL.ccb_SourcePtr = (CelData *)g_SCENE_MASK;
  g_SCENE_MASK_CEL.ccb_Flags |= (CCB_PACKED | CCB_BGND | CCB_NOBLK | CCB_LAST);
  g_SCENE_REVEAL_RADIUS = 0;
  g_SCENE_REVEAL_TICKS = 0;
  // Native6:25a0 copies radii0,1,2 before its first retrace wait.
  _scene_reveal_radii(SCENE_CIRCLE_RADII_PER_TICK);
}


static
void
_scene_load_frame(u32 frame_)
{
  const u8 *page = _scene_page();
  u32 offset = _scene_word(page + 20);
  u32 frame = _scene_word(g_SCENE_SCRIPT + offset + (frame_ * sizeof(u32)));
  char path[SCENE_PATH_BYTES];

  if(frame == g_SCENE_LOADED_FRAME)
    return;
  if(_scene_word(page) > 1U)
    {
      if(g_SCENE_LOADED_FRAME == ~0U)
        {
          sprintf(path, "%s%lu.anm", g_SCENE_PREFIX, (unsigned long)g_SCENE_PAGE);
          SceneAnimationBegin(path, &g_SCENE_CEL);
        }

      SceneAnimationFrame(frame_);
    }
  else
    {
      sprintf(path, "%s%lu.cel", g_SCENE_PREFIX, (unsigned long)g_SCENE_PAGE);
      _scene_load_static(path);
    }
  g_SCENE_CEL->ccb_XPos = 0;
  g_SCENE_CEL->ccb_YPos = 0;
  g_SCENE_CEL->ccb_HDX = (1 << 20);
  g_SCENE_CEL->ccb_HDY = 0;
  g_SCENE_CEL->ccb_VDX = 0;
  g_SCENE_CEL->ccb_VDY = (1 << 16);
  g_SCENE_CEL->ccb_Flags = ((g_SCENE_CEL->ccb_Flags & ~CCB_SKIP) | CCB_LAST);
  g_SCENE_LOADED_FRAME = frame;
}


static
void
_scene_begin_page(void)
{
  const u8 *control = (g_SCENE_CONTROLS + (g_SCENE_PAGE * SCENE_CONTROL_BYTES));
  Err error;

  SceneAnimationEnd();
  if(control[0] != 0)
    {
      error = MusicPlay((const char *)control);
      if(error < 0)
        game_asset_panic((const char *)control, "scene page music");
      g_SCENE_MUSIC_OWNED = 1;
    }

  g_SCENE_ELAPSED = 0;
  g_SCENE_PAGE_ELAPSED = 0;
  g_SCENE_PHASE = ScenePhase_IN;
  g_SCENE_FADE_LEVEL = 0;
  g_SCENE_FADE_CARRY = 0;
  g_SCENE_LOADED_FRAME = ~0U;
  _scene_load_frame(0);
  if(_scene_transition() == SCENE_TRANSITION_CIRCLE)
    _scene_begin_reveal();
  else if(_scene_transition() == SCENE_TRANSITION_CUT)
    {
      g_SCENE_PHASE = ScenePhase_HOLD;
      g_SCENE_FADE_LEVEL = SCENE_FADE_STEPS;
    }
  // Disc loading and synchronous music changes are not animation time.
  g_SCENE_LAST_USECS = GameSampleTimeUsec();
}


static void _scene_complete_fade_out(void);


static
void
_scene_request_page(int page_)
{
  assert(g_SCENE_PHASE == ScenePhase_HOLD);
  if(page_ == (int)g_SCENE_PAGE)
    return;
  g_SCENE_NEXT_PAGE = page_;
  if(_scene_transition() == SCENE_TRANSITION_CUT)
    {
      _scene_complete_fade_out();
      return;
    }

  g_SCENE_PHASE = ScenePhase_OUT;
  g_SCENE_FADE_LEVEL = SCENE_FADE_STEPS;
  g_SCENE_FADE_CARRY = 0;
}


static
u32
_scene_validate_pages(const char *path_)
{
  const u8 *page;
  u32 frames;
  u32 unique;
  u32 offset;
  u32 number;
  u32 frame;
  u32 end = (SCENE_HEADER_BYTES + (g_SCENE_PAGES * SCENE_PAGE_BYTES));

  for(number = 0; number < g_SCENE_PAGES; number++)
    {
      page = (g_SCENE_SCRIPT + SCENE_HEADER_BYTES + (number * SCENE_PAGE_BYTES));
      frames = _scene_word(page);
      unique = _scene_word(page + 16);
      offset = _scene_word(page + 20);
      if((frames == 0U) || (unique == 0U) || (unique > frames) ||
         (offset != end) || (frames > ((g_SCENE_BYTES - end) / sizeof(u32))))
        game_asset_panic(path_, "scene frame directory");
      if((_scene_word(page + 4) > 65535U) ||
         ((_scene_word(page + 4) % SCENE_RATE_SCALE) != 0U) ||
         ((frames > 1U) && (_scene_word(page + 4) == 0U)))
        game_asset_panic(path_, "scene source frame rate");
      for(frame = 0; frame < frames; frame++)
        {
          if(_scene_word(g_SCENE_SCRIPT + offset + (frame * sizeof(u32))) >= unique)
            game_asset_panic(path_, "scene frame index");
        }

      end += (frames * sizeof(u32));
    }

  return end;
}


static
void
_scene_validate_controls(const char *path_, u32 offset_)
{
  const u8 *control;
  u32 number;
  u32 byte;

  if(((g_SCENE_BYTES - offset_) < sizeof(u32)) ||
     (memcmp(g_SCENE_SCRIPT + offset_, "CTL4", sizeof(u32)) != 0))
    game_asset_panic(path_, "scene control header");
  offset_ += sizeof(u32);
  if((g_SCENE_BYTES - offset_) != (g_SCENE_PAGES * SCENE_CONTROL_BYTES))
    game_asset_panic(path_, "scene control directory");
  g_SCENE_CONTROLS = (g_SCENE_SCRIPT + offset_);
  for(number = 0; number < g_SCENE_PAGES; number++)
    {
      control = (g_SCENE_CONTROLS + (number * SCENE_CONTROL_BYTES));
      for(byte = 0; byte < SCENE_MUSIC_BYTES; byte++)
        if(control[byte] == 0)
          break;
      if(byte == SCENE_MUSIC_BYTES)
        game_asset_panic(path_, "scene music path");
      if((_scene_word(control + 36) > 255U) ||
         ((_scene_word(control + 40) != SCENE_TRANSITION_FADE) &&
          (_scene_word(control + 40) != SCENE_TRANSITION_CIRCLE) &&
          (_scene_word(control + 40) != SCENE_TRANSITION_CUT)))
        game_asset_panic(path_, "scene brightness or transition selector");
      if(_scene_word(control + 48U) > 0x7fffU)
        game_asset_panic(path_, "scene clear palette color");
      if((_scene_word(control + 32U) > 7U) || (_scene_word(control + 44U) > 1U))
        game_asset_panic(path_, "scene animation slot or music-stop control");
    }
}


Err
SceneEnter(const char *prefix_)
{
  char path[SCENE_PATH_BYTES];
  u32 controls;

  assert(prefix_ != NULL);
  assert(g_SCENE_SCRIPT == NULL);
  assert(strlen(prefix_) < (SCENE_PATH_BYTES - 16U));
  g_SCENE_PREFIX = prefix_;
  sprintf(path, "%s.bin", prefix_);
  g_SCENE_SCRIPT = GameLoadFile(path, &g_SCENE_BYTES, MEMTYPE_DRAM);
  if((g_SCENE_BYTES < SCENE_HEADER_BYTES) ||
     (memcmp(g_SCENE_SCRIPT, "SCN3", sizeof(u32)) != 0))
    game_asset_panic(path, "scene script header");
  g_SCENE_PAGES = _scene_word(g_SCENE_SCRIPT + sizeof(u32));
  if((g_SCENE_PAGES == 0U) ||
     (g_SCENE_PAGES > ((g_SCENE_BYTES - SCENE_HEADER_BYTES) / SCENE_PAGE_BYTES)))
    game_asset_panic(path, "scene page directory");
  controls = _scene_validate_pages(path);
  _scene_validate_controls(path, controls);
  memset(g_SCENE_COLOR_LEVEL, 0xff, sizeof(g_SCENE_COLOR_LEVEL));
  g_SCENE_PAGE = 0;
  g_SCENE_DECLINED = 0;
  _scene_begin_page();
  return 0;
}


int
SceneDeclined(void)
{
  return g_SCENE_DECLINED;
}


void
SceneExit(void)
{
  u32 screen;
  Err error;

  SceneAnimationEnd();
  for(screen = 0; screen < (u32)gGame.sc.sc_NumScreens; screen++)
    {
      error = ResetScreenColors(gGame.sc.sc_Screens[screen]);
      if(error < 0)
        game_asset_panic(g_SCENE_PREFIX, "scene display color reset");
    }

  // Music's worker borrows its path from these controls until Stop acknowledges.
  if(g_SCENE_MUSIC_OWNED)
    MusicStop();
  g_SCENE_MUSIC_OWNED = 0;
  if(g_SCENE_SCRIPT != NULL)
    UnloadFile(g_SCENE_SCRIPT);
  g_SCENE_SCRIPT = NULL;
  g_SCENE_CONTROLS = NULL;
  g_SCENE_PREFIX = NULL;
  g_SCENE_CEL = NULL;
  g_SCENE_MASK = NULL;
  g_SCENE_REVEAL_LEFT = NULL;
  g_SCENE_REVEAL_RIGHT = NULL;
  g_SCENE_REVEAL_WRAP = NULL;
  g_SCENE_MASK_CEL.ccb_SourcePtr = NULL;
}


// The source installs IRQ0 at floor(1193180 / 70), independent of VGA retrace.
static
u32
_scene_irq_ticks(u32 elapsed_)
{
  u32 seconds = (elapsed_ / SCENE_USEC_PER_SECOND);
  u32 millis = ((elapsed_ / 1000U) % 1000U);
  u32 remainder = (seconds * (SCENE_PIT_HZ % SCENE_IRQ_DIVISOR));
  u32 ticks = ((seconds * SCENE_IRQ_REQUEST_HZ) + (remainder / SCENE_IRQ_DIVISOR));
  u32 divisor = (SCENE_IRQ_DIVISOR * 1000U);
  u32 part = (((remainder % SCENE_IRQ_DIVISOR) * 1000U) + (millis * SCENE_PIT_HZ));

  ticks += (part / divisor);
  part = ((part % divisor) + (((elapsed_ % 1000U) * SCENE_PIT_HZ) / 1000U));
  return (ticks + (part / divisor));
}


static
u32
_scene_animation_frame(u32 rate_)
{
  u32 period = ((SCENE_IRQ_REQUEST_HZ / (rate_ / SCENE_RATE_SCALE)) + 1U);

  // Native 7:0967 waits while elapsed <= floor(70 / source_speed).
  return (_scene_irq_ticks(g_SCENE_ELAPSED) / period);
}


static
u32
_scene_fade_steps(u32 elapsed_)
{
  u32 seconds = (elapsed_ / SCENE_USEC_PER_SECOND);
  u32 millis = ((elapsed_ / 1000U) % 1000U);
  u32 fraction = (seconds * (SCENE_NATIVE_HZ_MILLI % 1000U));
  u32 part = (millis * SCENE_NATIVE_HZ_MILLI);
  u32 ticks = ((seconds * (SCENE_NATIVE_HZ_MILLI / 1000U)) +
               (fraction / 1000U) + (part / SCENE_USEC_PER_SECOND));

  // The retail movie mode is 70.086 Hz, independent of NTSC/PAL presentation.
  g_SCENE_FADE_CARRY += (((fraction % 1000U) * SCENE_USEC_PER_SECOND) +
                         ((part % SCENE_USEC_PER_SECOND) * 1000U) +
                         ((elapsed_ % 1000U) * SCENE_NATIVE_HZ_MILLI));
  ticks += (g_SCENE_FADE_CARRY / SCENE_NATIVE_CLOCK_UNITS);
  g_SCENE_FADE_CARRY %= SCENE_NATIVE_CLOCK_UNITS;
  return ticks;
}


static
void
_scene_complete_fade_out(void)
{
  const u8 *control = (g_SCENE_CONTROLS + (g_SCENE_PAGE * SCENE_CONTROL_BYTES));

  if(_scene_word(control + 44) != 0U)
    {
      MusicStop();
      g_SCENE_MUSIC_OWNED = 0;
    }

  if((g_SCENE_NEXT_PAGE < 0) || ((u32)g_SCENE_NEXT_PAGE >= g_SCENE_PAGES))
    {
      g_SCENE_PHASE = ScenePhase_FINISHED;
      return;
    }

  g_SCENE_PAGE = (u32)g_SCENE_NEXT_PAGE;
  _scene_begin_page();
}


static
void
_scene_step_reveal(u32 ticks_)
{
  u32 stop;

  if(ticks_ >= (SCENE_CIRCLE_TICKS - g_SCENE_REVEAL_TICKS))
    {
      g_SCENE_REVEAL_TICKS = SCENE_CIRCLE_TICKS;
      g_SCENE_PHASE = ScenePhase_HOLD;
      g_SCENE_FADE_LEVEL = SCENE_FADE_STEPS;
      g_SCENE_ELAPSED = 0;
      return;
    }

  g_SCENE_REVEAL_TICKS += ticks_;
  stop = ((g_SCENE_REVEAL_TICKS + 1U) * SCENE_CIRCLE_RADII_PER_TICK);
  if(stop > g_SCENE_REVEAL_RADIUS)
    _scene_reveal_radii(stop);
}


static
void
_scene_step_fade(u32 elapsed_)
{
  u32 ticks = _scene_fade_steps(elapsed_);

  if(g_SCENE_PHASE == ScenePhase_IN)
    {
      g_SCENE_PAGE_ELAPSED += elapsed_;
      if(_scene_transition() == SCENE_TRANSITION_CIRCLE)
        {
          _scene_step_reveal(ticks);
          return;
        }

      if(ticks < (SCENE_FADE_STEPS - g_SCENE_FADE_LEVEL))
        {
          g_SCENE_FADE_LEVEL += ticks;
          return;
        }

      g_SCENE_FADE_LEVEL = SCENE_FADE_STEPS;
      g_SCENE_PHASE = ScenePhase_HOLD;
      g_SCENE_ELAPSED = 0;
      return;
    }

  if(ticks < g_SCENE_FADE_LEVEL)
    {
      g_SCENE_FADE_LEVEL -= ticks;
      return;
    }

  g_SCENE_FADE_LEVEL = 0;
  _scene_complete_fade_out();
}


static
void
_scene_apply_colors(void)
{
  u32 screen = (u32)gGame.sc.sc_curScreen;
  u32 factor = (g_SCENE_FADE_LEVEL * SCENE_FADE_GAIN_STEP);
  u32 index;
  u32 source;
  u32 color;
  Err error;

  // Selectors2 and4 install the exact palette, not fade-in's255/256 endpoint.
  if((_scene_transition() != SCENE_TRANSITION_FADE) &&
     ((g_SCENE_PHASE == ScenePhase_IN) || (g_SCENE_PHASE == ScenePhase_HOLD)))
    factor = SCENE_FADE_SCALE;
  if(_scene_word(_scene_page()) > 1U)
    SceneAnimationSetGain(factor);

  if(g_SCENE_COLOR_LEVEL[screen] == (s32)factor)
    return;
  for(index = 0; index < 32U; index++)
    {
      source = ((index << 3) | (index >> 2));
      color = ((source * factor) / SCENE_FADE_SCALE);
      g_SCENE_COLOR_ENTRIES[index] = MakeCLUTColorEntry(index, color, color, color);
    }

  error = SetScreenColors(gGame.sc.sc_Screens[screen], g_SCENE_COLOR_ENTRIES, 32);
  if(error < 0)
    game_asset_panic(g_SCENE_PREFIX, "scene display fade");
  g_SCENE_COLOR_LEVEL[screen] = (s32)factor;
}


static
void
_scene_step_page(u32 elapsed_)
{
  const u8 *page = _scene_page();
  u32 frames = _scene_word(page);
  u32 seconds = (_scene_word(page + 8) & 255U);
  u32 manual = (_scene_word(page + 8) >> 8);
  u32 active = _scene_word(page + 12);
  u32 frame;

  if((gGame.padPressed & (ControlX | ControlB)) != 0)
    {
      g_SCENE_DECLINED = (active == SCENE_ACTIVE_PROMPT);
      _scene_request_page(-1);
      return;
    }

  // The Y/N prompt loops its animation until answered. Directions do nothing.
  if(active == SCENE_ACTIVE_PROMPT)
    {
      if((gGame.padPressed & (ControlA | ControlStart)) != 0)
        {
          _scene_request_page((int)(g_SCENE_PAGE + 1U));
          return;
        }

      g_SCENE_ELAPSED += elapsed_;
      _scene_load_frame(_scene_animation_frame(_scene_word(page + 4)) % frames);
      return;
    }

  if((manual != 0U) &&
     ((gGame.padPressed & (ControlA | ControlStart | ControlDown | ControlRight)) != 0))
    {
      _scene_request_page((int)(g_SCENE_PAGE + 1U));
      return;
    }

  if((manual != 0U) && ((gGame.padPressed & (ControlUp | ControlLeft)) != 0))
    {
      if(g_SCENE_PAGE != 0U)
        _scene_request_page((int)(g_SCENE_PAGE - 1U));
      return;
    }

  g_SCENE_ELAPSED += elapsed_;
  g_SCENE_PAGE_ELAPSED += elapsed_;
  if((seconds != 0U) &&
     (((_scene_irq_ticks(g_SCENE_PAGE_ELAPSED) * 1000U) / SCENE_BIOS_DIVISOR) >
      (seconds * 18U)))
    {
      _scene_request_page((int)(g_SCENE_PAGE + 1U));
      return;
    }

  if((frames <= 1U) || (active == 0U))
    {
      if((manual == 0U) && (seconds == 0U))
        _scene_request_page((int)(g_SCENE_PAGE + 1U));
      return;
    }

  frame = _scene_animation_frame(_scene_word(page + 4));
  if(frame >= frames)
    {
      if((manual == 0U) && (seconds == 0U))
        {
          _scene_request_page((int)(g_SCENE_PAGE + 1U));
          return;
        }

      frame = (frames - 1U);
    }

  _scene_load_frame(frame);
}


void
SceneUpdate(void)
{
  u32 now = GameTimeUsec();
  u32 elapsed = (now - g_SCENE_LAST_USECS);

  if(g_SCENE_PHASE == ScenePhase_FINISHED)
    {
      gGame.state = GS_MENU;
      return;
    }
  g_SCENE_LAST_USECS = now;
  if(g_SCENE_PHASE == ScenePhase_HOLD)
    _scene_step_page(elapsed);
  else
    _scene_step_fade(elapsed);
  _scene_apply_colors();
  if(_scene_word(_scene_page()) > 1U)
    SceneAnimationDraw(g_SCENE_PHASE == ScenePhase_HOLD);
  else if(DrawCels(gGame.sc.sc_BitmapItems[gGame.sc.sc_curScreen], g_SCENE_CEL) < 0)
    game_asset_panic(g_SCENE_PREFIX, "scene page draw");
  if((g_SCENE_PHASE == ScenePhase_IN) &&
     (_scene_transition() == SCENE_TRANSITION_CIRCLE))
    {
      if(DrawCels(gGame.sc.sc_BitmapItems[gGame.sc.sc_curScreen], &g_SCENE_MASK_CEL) < 0)
        game_asset_panic(g_SCENE_PREFIX, "scene occlusion draw");
    }
}


Err
TitleEnter(void)
{
  Err error;

  // Retail starts MENUSNG before STARTUP and retains it through the menu.
  error = MusicPlay("Jazz/MUS/MENUSNG.MUS");
  if(error < 0)
    game_asset_panic("Jazz/MUS/MENUSNG.MUS", "startup music");
  return SceneEnter("Jazz/startup");
}


void
TitleExit(void)
{
  SceneExit();
}


void
TitleUpdate(void)
{
  SceneUpdate();
}
