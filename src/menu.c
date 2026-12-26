/* Copyright (c) 2026. Native retail Jazz Jackrabbit menu reconstruction. */
// Owns controller navigation, source-art menu screens and the planet approach.
#include "menu.h"
#include "menu_snow.h"
#include "menu_dac.h"

#include "bonus.h"
#include "game.h"
#include "level.h"
#include "indexed_cel.h"
#include "levels_meta_gen.h"
#include "music.h"
#include "save.h"

#include "blockfile.h"
#include "celutils.h"
#include "controlpad.h"
#include "debug.h"
#include "event.h"
#include "mem.h"
#include "hardware.h"

#include "assert.h"
#include "stdio.h"
#include "string.h"

#define MENU_CONFIRM (ControlA | ControlStart)
#define MENU_BACK (ControlB | ControlX)
#define MENU_GLYPHS 96
#define MENU_TEXT_BATCH_CELS 16
#define MENU_FONT_PLUT_WORDS 32U
#define MENU_FONT_RGB6_OFFSET 16U
#define MENU_FONT_GROUP_PLUT (MENU_FONT_RGB6_OFFSET + (256U * 3U))
#define MENU_FONT_NORMAL_PLUT (MENU_FONT_GROUP_PLUT + (7U * MENU_FONT_PLUT_WORDS * 2U))
#define MENU_FONT_SELECTED_PLUT (MENU_FONT_GROUP_PLUT + (8U * MENU_FONT_PLUT_WORDS * 2U))
#define MENU_FONT_ENTRIES (MENU_FONT_SELECTED_PLUT + (MENU_FONT_PLUT_WORDS * 2U))
#define MENU_FONT_ENTRY_BYTES 12U
#define MENU_FONT_RAMP_COLORS 8U
#define MENU_FONT_NORMAL_INDEX 240U
#define MENU_FONT_SELECTED_INDEX 248U
#define MENU_COMPONENT_HEADER_BYTES 32U
#define MENU_COMPONENT_ENTRY_BYTES 32U
#define MENU_COMPONENT_ALIGNMENT 4U
#define MENU_COMPONENT_SECTOR_BYTES 2048U
#define MENU_COMPONENT_ATLAS_BYTES (512U * 1024U)
#define MENU_COMPONENT_LIMIT 34U
#define MENU_COMPONENT_CCB_PREFIX_BYTES 12U
#define MENU_COMPONENT_CHUNK_HEADER_BYTES 8U
#define MENU_COMPONENT_ROW_HEADER_BYTES 2U
#define MENU_COMPONENT_ROW_MIN_BYTES 8U
#define MENU_COMPONENT_PIXEL_BYTES 2U
#define MENU_COMPONENT_PACKET_TYPE_SHIFT 6U
#define MENU_COMPONENT_PACKET_COUNT_MASK 63U
#define MENU_COMPONENT_REQUIRED_FLAGS (CCB_PACKED | CCB_CCBPRE | CCB_LDSIZE | \
                                       CCB_LDPRS | CCB_LDPPMP | CCB_BGND | CCB_NOBLK)
#define PLASMA_FIELD_OFFSET 2080
#define PLASMA_DATA_BYTES (PLASMA_FIELD_OFFSET + 65536)
#define PLASMA_FIELD_BYTES 65536U
#define PLASMA_FIELD_WORDS (PLASMA_FIELD_BYTES / 4U)
#define PLASMA_FIELD_ALIGNMENTS 4U
#define PLASMA_SCRATCH_BYTES (PLASMA_DATA_BYTES + (3U * PLASMA_FIELD_BYTES))
#define PLASMA_PHASE_MASK 1023
#define PLASMA_WIDTH 160
#define PLASMA_WORD_PIXELS 4
#define PLASMA_WORDS_ROW (PLASMA_WIDTH / PLASMA_WORD_PIXELS)
#define PLASMA_WORD_MASK 0x0F0F0F0FU
#define PLASMA_BLANK_INDEX 16
#define MENU_STDIO_BEGIN 0
// Retail Main advances only after completed neutral Main-menu presentations.
#define MENU_DEMO_IDLE_PRESENTATIONS 700U
#define MENU_ATTRACT_DEMOS 4
#define MENU_HISCORE_HOLD_UNITS 10U
#define MENU_SCORE_EDIT_HOLD_UNITS 30U
#define MENU_STDIO_END 2
#define MENU_NAME_ALPHABET " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
#define MENU_NAME_CHARACTERS 37
#define PLANET_STARS 512
// Retail4:10d9 caps the highest active index at509; storage still has512 pairs.
#define PLANET_ACTIVE_STARS_MAX 510
#define PLANET_HEADER_BYTES 576
#define PLANET_OWNER_BYTES 16384U
#define PLANET_INDEX_BYTES 65536U
#define PLANET_RGB_BYTES (PLANET_INDEX_BYTES * 2U)
#define PLANET_RASTER_BYTES (PLANET_INDEX_BYTES + PLANET_RGB_BYTES)
#define PLANET_DEPTH_RESET 500
#define PLANET_COORDINATE_COUNT 129U
#define PLANET_PROJECTION_BYTES ((PLANET_DEPTH_RESET + 1U) * PLANET_COORDINATE_COUNT * 4U)
#define PLANET_COLOR_BYTES (256U * 4U)
#define PLANET_HISTORY_SLOTS 8U
#define PLANET_HISTORY_MASK (PLANET_HISTORY_SLOTS - 1U)
#define PLANET_HISTORY_BYTES (PLANET_STARS * PLANET_HISTORY_SLOTS * 4U)
#define PLANET_STAR_BYTES (PLANET_STARS * 16U)
#define PLANET_SCRATCH_BYTES (PLANET_RASTER_BYTES + PLANET_PROJECTION_BYTES + PLANET_COLOR_BYTES + PLANET_STAR_BYTES + PLANET_HISTORY_BYTES)
// Native DS:02b2 is initialized to2 and read by both head/tail projections.
#define PLANET_DEPTH_SPEED 2
#define PLANET_TAIL_DISTANCE 16
#define PLANET_BACKGROUND_INDEX 255
#define PLANET_ROW_PIXELS 320
#define MENU_PAD_DIRECTIONS (ControlLeft | ControlRight | ControlUp | ControlDown)
#define MENU_BINDING_ROWS (GAME_BINDING_COUNT + 2)
#define MENU_BINDING_FIRST_Y 66
#define MENU_BINDING_ROW_HEIGHT 14

typedef enum SetupPage
  {
    SetupPage_MAIN,
    SetupPage_KEYS,
    SetupPage_PAD
  } SetupPage;

typedef enum BindingCapture
  {
    BindingCapture_IDLE,
    BindingCapture_RELEASE,
    BindingCapture_PRESS
  } BindingCapture;

typedef enum PadStage
  {
    PadStage_NEUTRAL,
    PadStage_UP_LEFT,
    PadStage_DOWN_RIGHT
  } PadStage;

typedef enum MenuComponentKind
  {
    MenuComponentKind_BASE,
    MenuComponentKind_NORMAL_ENTRY,
    MenuComponentKind_HIGHLIGHT_ENTRY,
    MenuComponentKind_PICTURE,
    MenuComponentKind_COUNT
  } MenuComponentKind;

// Every CEL borrows its final bank owner and occurs at most once in a draw list.
typedef struct MenuComponent
  {
    CCB *cel;
    u32 kind;
    u32 index;
  } MenuComponent;

typedef struct MenuComponentBank
  {
    u8 *owner;
    u32 bytes;
    u32 count;
    u32 first;
  } MenuComponentBank;

typedef struct MenuComponentCel
  {
    const CCB *ccb;
    const u8 *pixels;
    u32 bytes;
  } MenuComponentCel;

static const u32 g_MENU_BINDING_MASKS[GAME_BINDING_BUTTON_COUNT] =
  {
    ControlLeft,
    ControlRight,
    ControlUp,
    ControlDown,
    ControlA,
    ControlB,
    ControlC
  };
static const char *const g_MENU_BINDING_NAMES[GAME_BINDING_BUTTON_COUNT] =
  {
    "D-PAD LEFT",
    "D-PAD RIGHT",
    "D-PAD UP",
    "D-PAD DOWN",
    "A",
    "B",
    "C"
  };

static CCB *g_MENU_SCREEN;
static CCB *g_MENU_PLASMA;
// Component CCBs borrow the active page's two final owners; never UnloadCel these.
static MenuComponent g_MENU_COMPONENTS[MENU_COMPONENT_LIMIT];
static u32 g_MENU_COMPONENT_COUNT;
static u32 g_MENU_SELECTION_COUNT;
static u32 g_MENU_SELECTION;
static CCB *g_MENU_GLYPHS[MENU_GLYPHS];
static u32 g_MENU_WIDTHS[MENU_GLYPHS];
static u8 *g_MENU_FONT_OWNER;
static u16 *g_MENU_NORMAL_PLUT;
static u16 *g_MENU_SELECTED_PLUT;
static const u8 *g_MENU_RGB6;
static u16 *g_MENU_GROUPS;
static IndexedCelBank g_MENU_OVERLAY;
static int g_MENU_WORLD_PALETTE;
static int g_MENU_CLOCK_AFTER_COPY;
static u8 *g_MENU_PLASMA_OWNER;
static u8 *g_MENU_PLASMA_FIELDS[PLASMA_FIELD_ALIGNMENTS];
static u32 g_MENU_FONT_BYTES;
static MenuDac g_MENU_DAC;
static u8 g_MENU_DAC_SOURCE[MENU_DAC_RGB6_BYTES];
static int g_MENU_DAC_RESIDENT;
static int g_MENU_DAC_FIRST;
static int g_MENU_DAC_EXIT = -1;
static int g_MENU_DAC_BLACK;
static int g_MENU_DAC_REOPEN;
static u32 g_MENU_PAGE_EDGES;
/* Winter-only views in already reserved, mutually exclusive frontend owners. */
static MenuSnow *g_SNOW;
static CCB g_SNOW_CEL;
static u16 g_SNOW_COLORS[256];
static int g_SNOW_ENABLED;
static u32 g_SNOW_RANDOM;
static u32 g_SNOW_TICKS;
static u32 g_SNOW_PARITY;
static u32 g_SNOW_SELECTION;
static u8 *g_SNOW_BANK;
static u32 g_SNOW_BANK_BYTES;
static u8 *g_SNOW_STATIC;
static u8 *g_SNOW_DYNAMIC;
static u8 *g_SNOW_PREVIOUS;
static u8 *g_SNOW_GLYPHS;
#define SNOW_GLYPH_W 13U
#define SNOW_GLYPH_H 19U
// Plasma field/sine data borrow the dormant DRAM atlas, never a new owner.
static u32 g_MENU_PHASE;
static u32 g_MENU_LAST_USECS;
static u32 g_MENU_CLOCK_CARRY;
static u32 g_PLANET_LAST_USECS;
static u32 g_PLANET_CLOCK_CARRY;
static u32 g_MENU_INPUT_USECS;
static u32 g_MENU_INPUT_NEXT;
static u32 g_MENU_INPUT_HELD;
static u32 g_MENU_INPUT_PRESSED;
static int g_MENU_INPUT_VALID;
static u32 g_MENU_IDLE_PRESENTATIONS;
// Original DS:0012 survives user menu actions and advances after each attract.
static int g_MENU_ATTRACT_STEP = 1;
static int g_MENU_ATTRACT_ACTIVE;
static GameState g_MENU_HISCORE_RETURN = GS_MENU;
static u32 g_MENU_HISCORE_HOLD = MENU_HISCORE_HOLD_UNITS;
static u32 g_MENU_HISCORE_ENTRY;
static int g_MENU_HISCORE_CLOCK_VALID;
static int g_MENU_MAIN_SELECTION;
static int g_MENU_EPISODE;
static int g_MENU_DIFFICULTY = 1;
static int g_MENU_MAP;
static GameState g_MENU_RETURN = GS_MENU;
static int g_MENU_SLOT;
static int g_MENU_WRITING;
static int g_MENU_EDITING;
static int g_MENU_NAME_POSITION;
static char g_MENU_NAME[SAVE_GAME_NAME_LEN + 1];
static SaveGameStatus g_MENU_SLOT_STATUS;
static SaveGameInfo g_MENU_SLOT_INFO[SAVE_GAME_SLOTS];
static SaveGameStatus g_MENU_SLOT_RESULTS[SAVE_GAME_SLOTS];
static int g_MENU_SETUP_SELECTION;
static SetupPage g_MENU_SETUP_PAGE;
static int g_MENU_BINDING_SELECTION;
static BindingCapture g_MENU_BINDING_CAPTURE;
static PadStage g_MENU_PAD_STAGE;
static int g_MENU_PAD_CONFIRM_READY;
static u32 g_MENU_SETUP_RAW_PREVIOUS;
static int g_MENU_GAME_SELECTION;
static int g_MENU_QUIT_CONFIRM;
static GameState g_MENU_GAME_RETURN = GS_LEVEL;
static int g_MENU_SCORE;
static int g_MENU_SCORE_EPISODE;
static char g_MENU_INITIALS[SAVE_NAME_LEN + 1];
static int g_MENU_INITIAL_POSITION;
static int g_MENU_PERSIST_FAILED;
static GameState g_MENU_PERSIST_TARGET;
static int g_MENU_SCORE_SUBMITTED;
static SaveHiScoreEntry g_MENU_SCORE_BACKUP;
static CCB *g_PLANET_CELS[3];
static CCB g_PLANET_RASTER_CEL;
static CCB g_PLANET_INDEX_CEL;
static u16 g_PLANET_WHITE[32];
static int g_PLANET_RGB_LIVE;
static int g_PLANET_RGB_NEEDED;
static u8 *g_PLANET_INDICES;
static u16 *g_PLANET_PIXELS;
static const u16 *g_PLANET_PALETTE;
static u32 *g_PLANET_PROJECTIONS;
static u32 *g_PLANET_RENDER_COLORS;
static s32 *g_PLANET_HEAD_HISTORY;
static u32 g_PLANET_HISTORY_PHASE;
static u8 *g_PLANET_OWNER;
static u32 g_PLANET_BYTES;
static int g_PLANET_WORLD = -1;
static int g_PLANET_COUNTER;
static int g_PLANET_WIDTH;
static int g_PLANET_ZOOM;
static int g_PLANET_TEXT_SCALE;
static int g_PLANET_TEXT_Y;
static int g_PLANET_STAR_COUNT;
static int g_PLANET_FLASH;
static u32 g_PLANET_RANDOM = 1;
static s32 *g_PLANET_STAR_X;
static s32 *g_PLANET_STAR_Y;
static s32 *g_PLANET_STAR_Z;
static s32 *g_PLANET_TAIL_Z;
static int g_PAGE_QUITTING;

static
u32
_read_word(const u8 *bytes_)
{
  return (((u32)bytes_[0] << 24) | ((u32)bytes_[1] << 16) |
          ((u32)bytes_[2] << 8) | (u32)bytes_[3]);
}


static
void
_position_cel(CCB *cel_, int x_, int y_)
{
  assert(cel_ != NULL);
  cel_->ccb_XPos = (x_ * 65536);
  cel_->ccb_YPos = (y_ * 65536);
  cel_->ccb_HDX = (1 << 20);
  cel_->ccb_HDY = 0;
  cel_->ccb_VDX = 0;
  cel_->ccb_VDY = (1 << 16);
  cel_->ccb_Flags = ((cel_->ccb_Flags & ~CCB_SKIP) | CCB_LAST);
}


static void
_snow_selection(u32 selection_)
{
  u32 count = g_MENU_SELECTION_COUNT ? g_MENU_SELECTION_COUNT : 1U;
  if(!menu_snow_decode(g_SNOW_STATIC, g_SNOW_BANK, g_SNOW_BANK_BYTES, count, selection_))
    game_asset_panic("Jazz/menu", "seasonal collision raster");
  g_SNOW_SELECTION = selection_;
}


static u32
_snow_bits(const u8 *row_, u32 *bit_, u32 count_)
{
  u32 bit = *bit_, index = bit >> 3;
  u32 pair = ((u32)row_[index] << 8);
  if((bit & 7U) + count_ > 8U)
    pair |= row_[index + 1U];
  *bit_ += count_;
  return (pair >> (16U - (bit & 7U) - count_)) & ((1U << count_) - 1U);
}


/* Decode the actual MNF3 packed glyphs once for dialog collision. The UI can
 * paint outside its panel (notably error text); a bounding box is not ink. */
static void
_snow_glyphs(void)
{
  u32 i, y, x, kind, count, run, bit, value, limit, pitch;
  const u8 *row;
  CCB *cel;
  u8 *dst;
  memset(g_SNOW_GLYPHS, 0, MENU_GLYPHS * SNOW_GLYPH_W * SNOW_GLYPH_H);
  for(i = 0; i < MENU_GLYPHS; ++i)
    {
      cel = g_MENU_GLYPHS[i];
      if(!cel) continue;
      if((u32)cel->ccb_Width > SNOW_GLYPH_W || (u32)cel->ccb_Height > SNOW_GLYPH_H)
        game_asset_panic("Jazz/menufont.bin", "seasonal glyph bounds");
      dst = g_SNOW_GLYPHS + i * SNOW_GLYPH_W * SNOW_GLYPH_H;
      row = (const u8 *)CEL_DATAPTR(cel);
      for(y = 0; y < (u32)cel->ccb_Height; ++y, dst += SNOW_GLYPH_W)
        {
          pitch = ((u32)row[0] + 2U) * 4U;
          limit = pitch * 8U;
          x = 0;
          bit = 8;
          while(bit + 2U <= limit && x < (u32)cel->ccb_Width)
            {
              kind = _snow_bits(row, &bit, 2);
              if(!kind) break;
              if(bit + 6U > limit) game_asset_panic("Jazz/menufont.bin", "seasonal packet");
              count = _snow_bits(row, &bit, 6) + 1U;
              if(count > (u32)cel->ccb_Width - x ||
                 bit + (kind == 1U ? count * 6U : kind == 3U ? 6U : 0U) > limit)
                game_asset_panic("Jazz/menufont.bin", "seasonal glyph run");
              value = kind == 3U ? _snow_bits(row, &bit, 6) : 0;
              for(run = 0; run < count; ++run, ++x)
                {
                  if(kind == 2U) continue;
                  if(kind == 1U) value = _snow_bits(row, &bit, 6);
                  dst[x] = (u8)(MENU_FONT_NORMAL_INDEX + value - 16U);
                }
            }
          row += pitch;
        }
    }
}


static void
_snow_open(const char *base_, u8 *owner_, u32 capacity_, u8 *work_, u32 work_bytes_)
{
  char path[64];
  s32 size = -1;
  u32 glyph_bytes = MENU_GLYPHS * SNOW_GLYPH_W * SNOW_GLYPH_H;
  u32 prefix = (sizeof(MenuSnow) + 3U) & ~3U;
  u32 needed = g_MENU_SELECTION_COUNT ? MENU_SNOW_CLASS_BYTES :
                 (MENU_SNOW_PIXELS + glyph_bytes);
  if(work_bytes_ < needed || capacity_ <= prefix)
    game_asset_panic("Jazz/menu", "winter scratch capacity");
  sprintf(path, "Jazz/%s.snw", base_);
  g_SNOW = (MenuSnow *)owner_;
  g_SNOW->front = g_MENU_PLASMA_OWNER + PLASMA_DATA_BYTES;
  g_SNOW->pixels = (u16 *)(g_SNOW->front + PLASMA_FIELD_BYTES);
  g_SNOW->palette = g_SNOW_COLORS;
  g_SNOW_BANK = owner_ + prefix;
  if(!LoadFileHere(path, &size, g_SNOW_BANK, capacity_ - prefix) || size < 0)
    game_asset_panic(path, "winter collision bank");
  g_SNOW_BANK_BYTES = (u32)size;
  g_SNOW_STATIC = work_;
  g_SNOW_PREVIOUS = NULL;
  g_SNOW_DYNAMIC = NULL;
  g_SNOW_GLYPHS = NULL;
  if(!g_MENU_SELECTION_COUNT)
    {
      if(g_SNOW_BANK_BYTES <= MENU_SNOW_PIXELS) game_asset_panic(path, "winter dialog index tail");
      g_SNOW_BANK_BYTES -= MENU_SNOW_PIXELS;
      g_SNOW_PREVIOUS = work_;
      g_SNOW_DYNAMIC = (u8 *)g_SNOW->pixels;
      g_SNOW_GLYPHS = work_ + MENU_SNOW_PIXELS;
      _snow_glyphs();
    }
  menu_snow_init(g_SNOW, (const s16 *)(g_MENU_PLASMA_OWNER + 32), g_SNOW_RANDOM);
  _snow_selection(g_MENU_SELECTION);
  menu_snow_reset(g_SNOW);
  memcpy(g_SNOW_COLORS, g_MENU_GROUPS, sizeof(g_SNOW_COLORS));
  if(g_SNOW_DYNAMIC)
    {
      g_SNOW_STATIC = g_SNOW_BANK + g_SNOW_BANK_BYTES;
      memcpy(g_SNOW_PREVIOUS, g_SNOW_STATIC, MENU_SNOW_PIXELS);
      menu_snow_picture(g_SNOW, g_SNOW_STATIC, NULL);
    }
  if(InitCel(&g_SNOW_CEL, GAME_SCREEN_W, GAME_SCREEN_H, 16, CREATECEL_UNCODED) != 2U * MENU_SNOW_PIXELS)
    game_asset_panic(path, "indexed winter VGA projection geometry");
  g_SNOW_CEL.ccb_SourcePtr = (CelData *)g_SNOW->pixels;
  g_SNOW_CEL.ccb_PIXC = PIXC_OPAQUE;
  g_SNOW_CEL.ccb_Flags |= CCB_BGND | CCB_NOBLK;
  _position_cel(&g_SNOW_CEL, 0, 0);
  g_SNOW_TICKS = 0;
}


static void
_snow_ink(u32 x_, u32 y_, u32 c_)
{
  u32 n = y_ * MENU_SNOW_WIDTH + x_;
  g_SNOW_DYNAMIC[n] = (u8)c_;
}


static void
_snow_glyph(u32 i_, int x_, int y_, int selected_)
{
  u32 x, y, c;
  const CCB *cel = g_MENU_GLYPHS[i_];
  const u8 *src = g_SNOW_GLYPHS + i_ * SNOW_GLYPH_W * SNOW_GLYPH_H;
  for(y = 0; y < (u32)cel->ccb_Height; ++y, src += SNOW_GLYPH_W)
    if((u32)(y_ + (int)y) < MENU_SNOW_HEIGHT)
      for(x = 0; x < (u32)cel->ccb_Width; ++x)
        {
          c = src[x];
          if(c && (u32)(x_ + (int)x) < MENU_SNOW_WIDTH)
            _snow_ink((u32)x_ + x, (u32)y_ + y,
                      selected_ ? c + MENU_FONT_SELECTED_INDEX - MENU_FONT_NORMAL_INDEX : c);
        }
}


static
int
_is_component_visible(const MenuComponent *component_)
{
  if(component_->kind == MenuComponentKind_BASE)
    return 1;
  if(component_->kind == MenuComponentKind_NORMAL_ENTRY)
    return (component_->index != g_MENU_SELECTION);
  return (component_->index == g_MENU_SELECTION);
}


static void
_snow_art(u8 *dest_)
{
  MenuDacPosition positions[MENU_COMPONENT_LIMIT];
  u32 n = 0, i;
  for(i = 0; i < g_MENU_COMPONENT_COUNT; ++i)
    if(_is_component_visible(&g_MENU_COMPONENTS[i]))
      {
        CCB *c = g_MENU_COMPONENTS[i].cel;
        positions[n].x = (u16)(c->ccb_XPos >> 16);
        positions[n].y = (u16)(c->ccb_YPos >> 16);
        ++n;
      }
  memset(dest_, 0, MENU_SNOW_PIXELS);
  if(!MenuDac_paint(&g_MENU_DAC, dest_, positions, n))
    game_asset_panic("Jazz/menu", "winter indexed source painter");
}

static
void
_select_screen(int selection_)
{
  CCB *tail = NULL;
  MenuComponent *component;
  u32 index;
  int visible;

  assert((selection_ >= 0) && ((u32)selection_ < g_MENU_SELECTION_COUNT));
  assert((g_MENU_COMPONENT_COUNT > 0) && (g_MENU_COMPONENT_COUNT <= MENU_COMPONENT_LIMIT));
  if(g_SNOW && !g_MENU_DAC_FIRST)
    _snow_art((u8 *)g_SNOW->pixels + MENU_SNOW_PIXELS);
  if(!g_MENU_DAC_RESIDENT)
    MenuDac_clear_selection(&g_MENU_DAC);
  g_MENU_SELECTION = (u32)selection_;
  g_MENU_SCREEN = NULL;
  for(index = 0; index < g_MENU_COMPONENT_COUNT; index++)
    {
      component = &g_MENU_COMPONENTS[index];
      visible = _is_component_visible(component);
      if(g_MENU_DAC_RESIDENT)
        g_MENU_DAC.cels[index].visible = visible;
      else if((g_MENU_DAC_FIRST || visible) &&
              !MenuDac_bind(&g_MENU_DAC, (u8 *)CEL_DATAPTR(component->cel),
                            component->cel->ccb_Width, component->cel->ccb_Height, visible))
        game_asset_panic("Jazz/menu", "MCP2 source index or active DAC extent");
      if(!visible)
        continue;
      assert(component->cel != NULL);
      component->cel->ccb_Flags =
        ((component->cel->ccb_Flags | CCB_NPABS) & ~CCB_LAST);
      if(tail == NULL)
        g_MENU_SCREEN = component->cel;
      else
        tail->ccb_NextPtr = component->cel;
      tail = component->cel;
    }

  assert(tail != NULL);
  tail->ccb_NextPtr = NULL;
  tail->ccb_Flags |= CCB_LAST;
  if(g_SNOW && !g_MENU_DAC_FIRST)
    {
      u8 *art = (u8 *)g_SNOW->pixels;
      const u8 *previous = art + MENU_SNOW_PIXELS;
      _snow_selection((u32)selection_);
      _snow_art(art);
      if(g_MENU_SELECTION_COUNT != 6U)
        {
          menu_snow_reset(g_SNOW);
          menu_snow_picture(g_SNOW, art, (const u8 *)g_MENU_PLASMA->ccb_SourcePtr);
        }
      else
        {
          for(index = 0; index < MENU_SNOW_PIXELS; ++index)
            if(previous[index] != art[index]) menu_snow_change(g_SNOW, index, art[index]);
          menu_snow_project(g_SNOW);
        }
    }
}


static
u32
_selection_count(const char *base_)
{
  assert(base_ != NULL);
  if(strcmp(base_, "mainmenu") == 0)
    return 6U;
  if(strcmp(base_, "difficulty") == 0)
    return 4U;
  if(strcmp(base_, "episode") == 0)
    return (EPISODE_COUNT + 1U);
  return 0;
}


static
void
_validate_component_chunk(const char *path_, MenuComponentCel *state_,
                          const u8 *chunk_, u32 bytes_)
{
  if(memcmp(chunk_, "CCB ", 4) == 0)
    {
      if((state_->ccb != NULL) ||
         (bytes_ != (sizeof(CCB) + MENU_COMPONENT_CCB_PREFIX_BYTES)) ||
         (_read_word(chunk_ + 8) != 0))
        game_asset_panic(path_, "component CEL single CCB extent");
      state_->ccb = (const CCB *)(chunk_ + MENU_COMPONENT_CCB_PREFIX_BYTES);
    }
  else if(memcmp(chunk_, "PDAT", 4) == 0)
    {
      if((state_->ccb == NULL) || (state_->pixels != NULL) ||
         (bytes_ == MENU_COMPONENT_CHUNK_HEADER_BYTES))
        game_asset_panic(path_, "component CEL pixel chunk");
      state_->pixels = (chunk_ + MENU_COMPONENT_CHUNK_HEADER_BYTES);
      state_->bytes = (bytes_ - MENU_COMPONENT_CHUNK_HEADER_BYTES);
    }
  else
    game_asset_panic(path_, "component CEL unsupported chunk");
}


static
void
_validate_component_format(const char *path_, const CCB *ccb_)
{
  u32 height = (((ccb_->ccb_PRE0 & PRE0_VCNT_MASK) >> PRE0_VCNT_SHIFT) +
                PRE0_VCNT_PREFETCH);
  u32 width = ((ccb_->ccb_PRE1 & PRE1_TLHPCNT_MASK) + PRE1_TLHPCNT_PREFETCH);

  if(((ccb_->ccb_Flags & MENU_COMPONENT_REQUIRED_FLAGS) != MENU_COMPONENT_REQUIRED_FLAGS) ||
     ((ccb_->ccb_Flags & CCB_LDPLUT) != 0) ||
     ((ccb_->ccb_PRE0 & ~PRE0_VCNT_MASK) != (PRE0_LINEAR | PRE0_BPP_16)) ||
     ((ccb_->ccb_PRE1 & PRE1_LRFORM) != 0) ||
     (height != (u32)ccb_->ccb_Height) || (width != (u32)ccb_->ccb_Width))
    game_asset_panic(path_, "component CEL packed16 preamble/geometry/flags");
}


// Packed16 controls and pixel values are byte-aligned; no pixel decoding is needed.
static
void
_validate_component_row(const char *path_, const u8 *row_, u32 bytes_, u32 width_)
{
  u32 cursor = MENU_COMPONENT_ROW_HEADER_BYTES;
  u32 pixels = 0;
  u32 packet;
  u32 kind;
  u32 count;
  u32 payload;

  while(cursor < bytes_)
    {
      packet = row_[cursor++];
      kind = (packet >> MENU_COMPONENT_PACKET_TYPE_SHIFT);
      if(kind == 0)
        return;
      count = ((packet & MENU_COMPONENT_PACKET_COUNT_MASK) + 1U);
      if(count > (width_ - pixels))
        game_asset_panic(path_, "component CEL packet exceeds native width");
      payload = 0;
      if(kind == 1U)
        payload = (count * MENU_COMPONENT_PIXEL_BYTES);
      else if(kind == 3U)
        payload = MENU_COMPONENT_PIXEL_BYTES;
      if(payload > (bytes_ - cursor))
        game_asset_panic(path_, "component CEL packet exceeds packed row");
      cursor += payload;
      pixels += count;
    }
}


static
void
_validate_component_pixels(const char *path_, const MenuComponentCel *state_)
{
  const u8 *row;
  u32 cursor = 0;
  u32 bytes;
  u32 index;

  for(index = 0; index < (u32)state_->ccb->ccb_Height; index++)
    {
      if((state_->bytes - cursor) < MENU_COMPONENT_ROW_HEADER_BYTES)
        game_asset_panic(path_, "component CEL missing packed row header");
      row = (state_->pixels + cursor);
      bytes = (((((u32)row[0] << 8) | row[1]) + 2U) * MENU_COMPONENT_ALIGNMENT);
      if((bytes < MENU_COMPONENT_ROW_MIN_BYTES) || (bytes > (state_->bytes - cursor)))
        game_asset_panic(path_, "component CEL packed row outside PDAT");
      _validate_component_row(path_, row, bytes, (u32)state_->ccb->ccb_Width);
      cursor += bytes;
    }

  if(cursor != state_->bytes)
    game_asset_panic(path_, "component CEL packed rows exact extent");
}


// Admission walks serialized chunks before ParseCel can mutate any bank bytes.
static
void
_validate_component_cel(const char *path_, const u8 *cel_, u32 length_, const u8 *entry_)
{
  MenuComponentCel state;
  const CCB *ccb;
  const u8 *chunk;
  u32 cursor = 0;
  u32 bytes;
  u32 x = _read_word(entry_ + 8);
  u32 y = _read_word(entry_ + 12);

  memset(&state, 0, sizeof(state));

  while(cursor < length_)
    {
      if((length_ - cursor) < MENU_COMPONENT_CHUNK_HEADER_BYTES)
        game_asset_panic(path_, "component CEL truncated chunk");
      chunk = (cel_ + cursor);
      bytes = _read_word(chunk + 4);
      if((bytes < MENU_COMPONENT_CHUNK_HEADER_BYTES) ||
         ((bytes & (MENU_COMPONENT_ALIGNMENT - 1U)) != 0) ||
         (bytes > (length_ - cursor)))
        game_asset_panic(path_, "component CEL chunk range/alignment");
      _validate_component_chunk(path_, &state, chunk, bytes);
      cursor += bytes;
    }

  ccb = state.ccb;
  if((ccb == NULL) || (state.pixels == NULL))
    game_asset_panic(path_, "component CEL missing CCB/pixels");
  if((x >= GAME_SCREEN_W) || (y >= GAME_SCREEN_H) ||
     (ccb->ccb_Width <= 0) || (ccb->ccb_Height <= 0) ||
     (ccb->ccb_HDDX != 0) || (ccb->ccb_HDDY != 0) ||
     ((u32)ccb->ccb_Width > (GAME_SCREEN_W - x)) ||
     ((u32)ccb->ccb_Height > (GAME_SCREEN_H - y)))
    game_asset_panic(path_, "component CEL native screen bounds");
  if((_read_word(entry_) != MenuComponentKind_BASE) &&
     (ccb->ccb_Width == GAME_SCREEN_W) && (ccb->ccb_Height == GAME_SCREEN_H))
    game_asset_panic(path_, "whole-screen selection component prohibited");
  _validate_component_format(path_, ccb);
  _validate_component_pixels(path_, &state);
}


static
void
_validate_component_entry(const char *path_, const MenuComponentBank *bank_,
                          u32 ordinal_, u32 *end_, u32 *roles_)
{
  const u8 *entry = (bank_->owner + MENU_COMPONENT_HEADER_BYTES +
                     (ordinal_ * MENU_COMPONENT_ENTRY_BYTES));
  u32 kind = _read_word(entry);
  u32 index = _read_word(entry + 4);
  u32 offset = _read_word(entry + 16);
  u32 length = _read_word(entry + 20);
  u32 padded;
  u32 cursor;

  if((kind >= MenuComponentKind_COUNT) || (index >= g_MENU_SELECTION_COUNT))
    game_asset_panic(path_, "component kind/index");
  if(((kind == MenuComponentKind_BASE) &&
      ((index != 0) || ((bank_->first + ordinal_) != 0))) ||
     (((bank_->first + ordinal_) == 0) && (kind != MenuComponentKind_BASE)) ||
     ((kind == MenuComponentKind_PICTURE) && (g_MENU_SELECTION_COUNT == 6U)) ||
     ((roles_[kind] & (1U << index)) != 0))
    game_asset_panic(path_, "component first base/unique role");
  if((_read_word(entry + 24) != MENU_COMPONENT_ALIGNMENT) ||
     (_read_word(entry + 28) != 0) || (offset != *end_) ||
     ((offset & (MENU_COMPONENT_ALIGNMENT - 1U)) != 0) ||
     (offset > bank_->bytes) || (length == 0) || (length > (bank_->bytes - offset)))
    game_asset_panic(path_, "component alignment/range/order/reserved");
  padded = (((offset + length) + (MENU_COMPONENT_ALIGNMENT - 1U)) &
            ~(MENU_COMPONENT_ALIGNMENT - 1U));
  if(padded > bank_->bytes)
    game_asset_panic(path_, "component padding range");
  for(cursor = (offset + length); cursor < padded; cursor++)
    {
      if(bank_->owner[cursor] != 0)
        game_asset_panic(path_, "component nonzero padding");
    }

  _validate_component_cel(path_, (bank_->owner + offset), length, entry);
  roles_[kind] |= (1U << index);
  *end_ = padded;
}


static
void
_load_component_bank(const char *path_, MenuComponentBank *bank_, u32 capacity_)
{
  s32 size = -1;

  assert((bank_->owner != NULL) &&
         (((u32)bank_->owner & (MENU_COMPONENT_ALIGNMENT - 1U)) == 0));
  if(LoadFileHere(path_, &size, bank_->owner, capacity_) == NULL)
    {
      kprintf("component read %s bytes=%ld capacity=%lu\n", path_, size, capacity_);
      game_asset_panic(path_, "component bank read");
    }

  bank_->bytes = (u32)size;
  if((size < (s32)MENU_COMPONENT_HEADER_BYTES) || ((u32)size > capacity_) ||
     (memcmp(bank_->owner, "MCP2", 4) != 0) ||
     (_read_word(bank_->owner + 4) != 2U) ||
     (_read_word(bank_->owner + 8) != (u32)size) ||
     (_read_word(bank_->owner + 16) != g_MENU_SELECTION_COUNT) ||
     (_read_word(bank_->owner + 20) != bank_->first) ||
     (_read_word(bank_->owner + 24) != g_MENU_COMPONENT_COUNT) ||
     (_read_word(bank_->owner + 28) != 0))
    game_asset_panic(path_, "component bank header magic/version/size/ordinals");
  bank_->count = _read_word(bank_->owner + 12);
  if((bank_->count == 0) || (bank_->first >= g_MENU_COMPONENT_COUNT) ||
     (bank_->count > (g_MENU_COMPONENT_COUNT - bank_->first)) ||
     ((MENU_COMPONENT_HEADER_BYTES +
       (bank_->count * MENU_COMPONENT_ENTRY_BYTES)) > bank_->bytes))
    game_asset_panic(path_, "component bank member count");
}


static
void
_validate_component_bank(const char *path_, const MenuComponentBank *bank_, u32 *roles_)
{
  u32 end = (MENU_COMPONENT_HEADER_BYTES + (bank_->count * MENU_COMPONENT_ENTRY_BYTES));
  u32 index;

  for(index = 0; index < bank_->count; index++)
    _validate_component_entry(path_, bank_, index, &end, roles_);
  if(end != bank_->bytes)
    game_asset_panic(path_, "component bank exact extent");
}


static
void
_parse_component_bank(const char *path_, const MenuComponentBank *bank_)
{
  const u8 *entry;
  MenuComponent *component;
  u32 index;

  for(index = 0; index < bank_->count; index++)
    {
      entry = (bank_->owner + MENU_COMPONENT_HEADER_BYTES +
               (index * MENU_COMPONENT_ENTRY_BYTES));
      component = &g_MENU_COMPONENTS[(bank_->first + index)];
      component->kind = _read_word(entry);
      component->index = _read_word(entry + 4);
      component->cel = ParseCel((bank_->owner + _read_word(entry + 16)),
                                _read_word(entry + 20));
      if(component->cel == NULL)
        game_asset_panic(path_, "component CEL parse");
      _position_cel(component->cel, _read_word(entry + 8), _read_word(entry + 12));
    }
}


static
void
_load_menu_components(const char *base_)
{
  MenuComponentBank banks[2];
  u32 roles[MenuComponentKind_COUNT];
  char paths[2][64];
  u32 count = 1;
  u32 index;
  u32 choices = ((1U << g_MENU_SELECTION_COUNT) - 1U);
  u32 screen_capacity = GameScreenStorageCapacity();
  u32 pictures = (g_MENU_SELECTION_COUNT == 6U) ? 0 : choices;
  u32 capacity = (((MENU_COMPONENT_ATLAS_BYTES - PLASMA_SCRATCH_BYTES) /
                   MENU_COMPONENT_SECTOR_BYTES) * MENU_COMPONENT_SECTOR_BYTES);
  u32 used0;
  u32 dac_capacity;
  u8 *dac_indices;
  FILE *file;

  assert(g_MENU_PLASMA_OWNER != NULL);
  assert(g_MENU_SELECTION_COUNT != 0);
  g_MENU_COMPONENT_COUNT = (1U + (g_MENU_SELECTION_COUNT * 2U));
  if(pictures != 0)
    g_MENU_COMPONENT_COUNT += g_MENU_SELECTION_COUNT;
  assert(g_MENU_COMPONENT_COUNT <= MENU_COMPONENT_LIMIT);
  memset(roles, 0, sizeof(roles));
  banks[0].owner = (u8 *)LevelBorrowAtlasStorage((PLASMA_SCRATCH_BYTES + capacity));
  assert(banks[0].owner == g_MENU_PLASMA_OWNER);
  banks[0].owner += PLASMA_SCRATCH_BYTES;
  banks[0].first = 0;
  sprintf(paths[0], "Jazz/%s.mcb0", base_);
  _load_component_bank(paths[0], &banks[0], capacity);
  if(banks[0].count < g_MENU_COMPONENT_COUNT)
    {
      banks[1].owner = (u8 *)GameBorrowScreenStorage(screen_capacity);
      banks[1].first = banks[0].count;
      sprintf(paths[1], "Jazz/%s.mcb1", base_);
      _load_component_bank(paths[1], &banks[1], screen_capacity);
      count++;
    }

  if((banks[(count - 1U)].first + banks[(count - 1U)].count) != g_MENU_COMPONENT_COUNT)
    game_asset_panic(paths[0], "incomplete component page");
  for(index = 0; index < count; index++)
    _validate_component_bank(paths[index], &banks[index], roles);
  if((roles[MenuComponentKind_BASE] != 1U) ||
     (roles[MenuComponentKind_NORMAL_ENTRY] != choices) ||
     (roles[MenuComponentKind_HIGHLIGHT_ENTRY] != choices) ||
     (roles[MenuComponentKind_PICTURE] != pictures))
    game_asset_panic(paths[0], "component complete role coverage");
  for(index = 0; index < count; index++)
    _parse_component_bank(paths[index], &banks[index]);
  used0 = (banks[0].bytes + 3U) & ~3U;
  if(g_SNOW_ENABLED)
    {
      u32 work = MENU_SNOW_CLASS_BYTES;
      u32 used1 = (count > 1U) ? ((banks[1].bytes + 3U) & ~3U) : 0U;
      _snow_open(base_, (u8 *)GameBorrowScreenStorage(screen_capacity) + used1,
                 screen_capacity - used1, banks[0].owner + used0, capacity - used0);
      used0 += work;
    }
  sprintf(paths[0], "Jazz/%s.rgb6", base_);
  file = fopen(paths[0], "rb");
  if(!file || fread(g_MENU_DAC_SOURCE, 1, MENU_DAC_RGB6_BYTES, file) != MENU_DAC_RGB6_BYTES ||
     fgetc(file) != EOF || fclose(file) != 0)
    game_asset_panic(paths[0], "MCP2 source RGB6");
  dac_indices = banks[0].owner + used0;
  dac_capacity = capacity - used0;
  g_MENU_DAC_RESIDENT = 0;
  /* A single bank needs at most one cached index per packed 16-bit word.
   * Keep two-bank, winter and gameplay owners on the active-only path. */
  if(count == 1U && !g_SNOW_ENABLED && !GameHasResidentGameplay())
    {
      u32 limit = banks[0].bytes / MENU_COMPONENT_PIXEL_BYTES;
      if(limit > dac_capacity && limit <= screen_capacity)
        {
          dac_indices = (u8 *)GameBorrowScreenStorage(limit);
          dac_capacity = limit;
        }
      g_MENU_DAC_RESIDENT = (limit <= dac_capacity);
    }
  if(!dac_capacity ||
     !MenuDac_init(&g_MENU_DAC, g_MENU_DAC_SOURCE, dac_indices, dac_capacity))
    game_asset_panic(paths[0], "MCP2 DAC scratch or palette");
  if(g_MENU_SELECTION_COUNT == 6U) MenuDac_full(&g_MENU_DAC);
  /* The fade gate prevents selection until the entering fade has returned
   * to the settled DAC; inactive members keep that factor throughout. */
  if(g_MENU_DAC_RESIDENT)
    for(index = 0; index < g_MENU_COMPONENT_COUNT; ++index)
      {
        CCB *cel = g_MENU_COMPONENTS[index].cel;
        if(!MenuDac_bind(&g_MENU_DAC, (u8 *)CEL_DATAPTR(cel),
                         cel->ccb_Width, cel->ccb_Height, 1))
          game_asset_panic(paths[0], "MCP2 source index or resident DAC extent");
      }
  g_MENU_DAC_FIRST = 1;
}


static
Item
_bitmap(void)
{
  return gGame.sc.sc_BitmapItems[gGame.sc.sc_curScreen];
}


static
int
_is_game_overlay(const char *base_)
{
  return ((strcmp(base_, "gameoptions") == 0) ||
          (GameHasResidentGameplay() &&
           ((strcmp(base_, "load") == 0) || (strcmp(base_, "save") == 0) ||
            (strcmp(base_, "setup") == 0) || (strcmp(base_, "controls") == 0) ||
            (strcmp(base_, "joystick") == 0))));
}


const IndexedCelBank *
MenuLoadIndexedOverlay(const char *path_)
{
  u32 capacity = LevelModalScreenStorageCapacity();
  u8 *owner;
  s32 size = -1;

  assert(path_ != NULL);
  if(capacity == 0)
    capacity = GameScreenStorageCapacity();
  owner = (u8 *)GameBorrowScreenStorage(capacity);
  if(LoadFileHere(path_, &size, owner, capacity) == NULL)
    game_asset_panic(path_, "indexed overlay read");
  if((size < 0) || ((u32)size > capacity) ||
     (indexed_cel_bind(&g_MENU_OVERLAY, owner, (u32)size, "MDB2", 1) !=
      IndexedCelStatus_OK))
    game_asset_panic(path_, "MDB2 overlay bank");
  return &g_MENU_OVERLAY;
}


static
void
_load_screen(const char *base_, int selection_)
{
  char path[64];

  g_MENU_SCREEN = NULL;
  memset(&g_MENU_OVERLAY, 0, sizeof(g_MENU_OVERLAY));
  if(_is_game_overlay(base_))
    {
      sprintf(path, "Jazz/%s-overlay.bin", base_);
      MenuLoadIndexedOverlay(path);
      return;
    }

  if(selection_ < 0)
    sprintf(path, "Jazz/%s.cel", base_);
  else
    sprintf(path, "Jazz/%s%d.cel", base_, selection_);
  GameLoadScreenCel(path, &g_MENU_SCREEN);
  _position_cel(g_MENU_SCREEN, 0, 0);
  if(g_SNOW_ENABLED)
    {
      u32 available = MENU_COMPONENT_ATLAS_BYTES - PLASMA_SCRATCH_BYTES;
      u32 work = MENU_SNOW_PIXELS + MENU_GLYPHS * SNOW_GLYPH_W * SNOW_GLYPH_H;
      u8 *tail = (u8 *)LevelBorrowAtlasStorage(MENU_COMPONENT_ATLAS_BYTES) + PLASMA_SCRATCH_BYTES;
      if(g_SNOW) g_SNOW_RANDOM = g_SNOW->rng;
      _snow_open(base_, tail + work, available - work, tail, work);
    }
}


static
u16
_menu_palette_color(u32 index_)
{
  const u8 *color;

  assert((index_ < 256U) && (g_MENU_RGB6 != NULL));
  if(g_MENU_WORLD_PALETTE)
    {
      assert(GameHasResidentGameplay());
      if(GameGameplayState() == GS_LEVEL)
        return LevelNativePaletteColor(index_);
      assert(GameGameplayState() == GS_BONUS);
      return BonusNativePaletteColor(index_);
    }

  color = (g_MENU_RGB6 + (index_ * 3U));
  return (u16)((((u32)color[0] >> 1) << 10) |
               (((u32)color[1] >> 1) << 5) | ((u32)color[2] >> 1));
}


static
void
_refresh_menu_palette(int mode_)
{
  // Original1:11b0..11da XLAT precedes compiled GAME glyph emission.
  static const u8 world_gray[MENU_FONT_RAMP_COLORS] =
    {
      15,
      13,
      11,
      9,
      6,
      4,
      2,
      0
    };
  u32 index;
  u32 normal;
  u32 selected;

  assert((mode_ >= 0) && (mode_ <= 2));
  assert((g_MENU_NORMAL_PLUT != NULL) && (g_MENU_SELECTED_PLUT != NULL));
  for(index = 0; index < MENU_FONT_RAMP_COLORS; index++)
    {
      normal = (g_MENU_WORLD_PALETTE ? world_gray[index] :
                  (MENU_FONT_NORMAL_INDEX + index));
      selected = (g_MENU_WORLD_PALETTE ? (normal | ((mode_ == 2) ? 48U : 32U)) :
                    (MENU_FONT_SELECTED_INDEX + index));
      g_MENU_NORMAL_PLUT[16U + index] = _menu_palette_color(normal);
      g_MENU_SELECTED_PLUT[16U + index] = _menu_palette_color(selected);
    }
}


static
void
_load_menu_font(void)
{
  u32 i;
  u32 offset;
  u32 length;
  const u8 *entry;
  u32 end = (MENU_FONT_ENTRIES + (MENU_GLYPHS * MENU_FONT_ENTRY_BYTES));
  CCB *cel;

  g_MENU_FONT_OWNER = GameLoadFile("Jazz/menufont.bin", &g_MENU_FONT_BYTES, MEMTYPE_VRAM);
  if((g_MENU_FONT_BYTES < end) ||
     (memcmp(g_MENU_FONT_OWNER, "MNF3", 4) != 0) ||
     (_read_word(g_MENU_FONT_OWNER + 4) != MENU_GLYPHS) ||
     (_read_word(g_MENU_FONT_OWNER + 8) != g_MENU_FONT_BYTES) ||
     (_read_word(g_MENU_FONT_OWNER + 12) != 0))
    game_asset_panic("Jazz/menufont.bin", "menu font header");

  g_MENU_NORMAL_PLUT = (u16 *)(g_MENU_FONT_OWNER + MENU_FONT_NORMAL_PLUT);
  g_MENU_RGB6 = (g_MENU_FONT_OWNER + MENU_FONT_RGB6_OFFSET);
  g_MENU_GROUPS = (u16 *)(g_MENU_FONT_OWNER + MENU_FONT_GROUP_PLUT);
  for(i = 0; i < (256U * 3U); i++)
    {
      if(g_MENU_RGB6[i] > 63U)
        game_asset_panic("Jazz/menufont.bin", "MNF3 RGB6 component");
    }

  for(i = 0; i < 256U; i++)
    g_MENU_GROUPS[i] = _menu_palette_color(i);
  g_MENU_SELECTED_PLUT = (u16 *)(g_MENU_FONT_OWNER + MENU_FONT_SELECTED_PLUT);
  _refresh_menu_palette(1);

  for(i = 0; i < MENU_GLYPHS; i++)
    {
      entry = (g_MENU_FONT_OWNER + MENU_FONT_ENTRIES + (i * MENU_FONT_ENTRY_BYTES));
      offset = _read_word(entry);
      length = _read_word(entry + 4);
      g_MENU_WIDTHS[i] = _read_word(entry + 8);
      g_MENU_GLYPHS[i] = NULL;
      if(length == 0)
        {
          if(offset != 0)
            game_asset_panic("Jazz/menufont.bin", "empty menu glyph offset");
          continue;
        }

      if(((offset & 3) != 0) || (offset != end) || (offset > g_MENU_FONT_BYTES) ||
         (length > (g_MENU_FONT_BYTES - offset)))
        game_asset_panic("Jazz/menufont.bin", "menu glyph range/order");
      end = (offset + length);
      g_MENU_GLYPHS[i] = ParseCel(g_MENU_FONT_OWNER + offset, length);
      if(g_MENU_GLYPHS[i] == NULL)
        game_asset_panic("Jazz/menufont.bin", "menu glyph CEL");
      cel = g_MENU_GLYPHS[i];
      if(((cel->ccb_Flags & CCB_PACKED) == 0) ||
         ((cel->ccb_PRE0 & (PRE0_LINEAR | PRE0_BPP_MASK)) != PRE0_BPP_6) ||
         (cel->ccb_PLUTPtr != NULL))
        game_asset_panic("Jazz/menufont.bin", "menu glyph coded6/shared PLUT contract");
      cel->ccb_Flags |= CCB_LDPLUT;
      cel->ccb_PLUTPtr = g_MENU_NORMAL_PLUT;
    }

  if(end != g_MENU_FONT_BYTES)
    game_asset_panic("Jazz/menufont.bin", "menu font exact extent");
}


static
int
_text_width(const char *text_)
{
  int width = 0;
  u32 character;

  assert(text_ != NULL);
  while(*text_ != '\0')
    {
      character = (u8)*text_++;
      if((character >= 32) && (character < 128))
        width += (g_MENU_WIDTHS[(character - 32)] +
                  ((g_MENU_GLYPHS[(character - 32)] != NULL) ? 1 :
                   (g_MENU_WORLD_PALETTE ? 2 : 0)));
    }

  return width;
}


static
void
_menu_draw_cels(CCB *cels_, const char *phase_)
{
  Err result = DrawCels(_bitmap(), cels_);

  if(result >= 0)
    return;
  kprintf("menu DrawCels phase=%s error=%d\n", phase_, result);
  game_asset_panic("Jazz/menu", phase_);
}


static
const u16 *
_menu_palette_group(u32 group_)
{
  u32 index;
  u32 first = (group_ * 32U);

  assert(group_ < 8U);
  if(g_MENU_WORLD_PALETTE && (GameGameplayState() == GS_LEVEL))
    return LevelNativePaletteGroup(group_);
  for(index = first; index < (first + 32U); index++)
    g_MENU_GROUPS[index] = _menu_palette_color(index);
  return (g_MENU_GROUPS + first);
}


static
void
_draw_overlay(void)
{
  IndexedCelMember member;
  IndexedCelLayer layer;
  CCB cels[8];
  u32 index;

  if(indexed_cel_member(&g_MENU_OVERLAY, &member, 0) != IndexedCelStatus_OK)
    game_asset_panic("Jazz/menu", "required MDB2 overlay member");

  for(index = 0; index < member.layer_count; index++)
    {
      if(indexed_cel_layer(&member, &layer, index) != IndexedCelStatus_OK)
        game_asset_panic("Jazz/menu", "MDB2 overlay layer");
      if(indexed_cel_clone(&cels[index], &layer, _menu_palette_group(layer.group),
                           0, 0) != IndexedCelStatus_OK)
        game_asset_panic("Jazz/menu", "MDB2 overlay clone");
      if(index != 0)
        {
          cels[index - 1U].ccb_Flags &= ~CCB_LAST;
          cels[index - 1U].ccb_NextPtr = &cels[index];
        }
    }

  if(member.layer_count != 0)
    _menu_draw_cels(cels, "indexed overlay CEL draw");
}


static
u32
_append_text(CCB *cels_, u32 count, int x_, int y_, const char *text_, int selected_)
{
  u32 character;
  u32 index;
  u16 *plut = selected_ ? g_MENU_SELECTED_PLUT : g_MENU_NORMAL_PLUT;
  // DOS advances one extra pixel per glyph. Only gameplay dialogs widen spaces.
  u32 gap;
  CCB *cel;

  while(*text_ != '\0')
    {
      character = (u8)*text_++;
      if((character < 32) || (character >= 128))
        continue;
      index = (character - 32);
      cel = g_MENU_GLYPHS[index];
      gap = ((cel != NULL) ? 1U : (g_MENU_WORLD_PALETTE ? 2U : 0U));
      if(cel != NULL)
        {
          if(g_SNOW_DYNAMIC)
            {
              _snow_glyph(index, x_, y_, selected_);
              x_ += (g_MENU_WIDTHS[index] + gap);
              continue;
            }
          // Each occurrence owns its position, even when the glyph repeats.
          cels_[count] = *cel;
          cels_[count].ccb_SourcePtr = CEL_DATAPTR(cel);
          cel = &cels_[count];
          _position_cel(cel, x_, y_);
          cel->ccb_Flags |= (CCB_NPABS | CCB_SPABS | CCB_PPABS);
          cel->ccb_PLUTPtr = plut;
          cel->ccb_NextPtr = NULL;
          if(count != 0)
            {
              cels_[(count - 1)].ccb_Flags &= ~CCB_LAST;
              cels_[(count - 1)].ccb_NextPtr = cel;
            }

          count++;
          if(count == MENU_TEXT_BATCH_CELS)
            {
              _menu_draw_cels(cels_, "text batch CEL draw");
              count = 0;
            }
        }

      x_ += (g_MENU_WIDTHS[index] + gap);
    }

  return count;
}


static
void
_draw_text(int x_, int y_, const char *text_, int selected_)
{
  CCB cels[MENU_TEXT_BATCH_CELS];
  u32 count;

  assert(text_ != NULL);
  assert((selected_ >= 0) && (selected_ <= 2));
  if(g_MENU_WORLD_PALETTE)
    _refresh_menu_palette(selected_);
  count = _append_text(cels, 0, x_, y_, text_, selected_);
  if(count != 0)
    _menu_draw_cels(cels, "text CEL draw");
}


static
int
_sine(u32 phase_)
{
  const s16 *sine = (const s16 *)(g_MENU_PLASMA_OWNER + 32);
  u32 index = ((phase_ >> 16) & PLASMA_PHASE_MASK);
  int first = sine[index];
  int difference = (sine[(index + 1) & PLASMA_PHASE_MASK] - first);

  return (first + ((difference * (int)(phase_ & 65535)) / 65536));
}


static
int
_orbit_position(u32 phase_, int radius_)
{
  int scaled = (_sine(phase_) * radius_);

  return (48 + ((scaled >= 0) ? ((scaled + 16384) / 32768) :
               -((-scaled + 16384) / 32768)));
}


static
u32
_native_ticks(u32 *last_, u32 *carry_)
{
  u32 now = GameTimeUsec();
  u32 delta = (now - *last_);
  u32 seconds = (delta / 1000000);
  u32 millis = ((delta / 1000) % 1000);
  u32 fraction = (seconds * 86);
  u32 part = (millis * 70086);
  u32 ticks = ((seconds * 70) + (fraction / 1000) + (part / 1000000));

  *last_ = now;
  *carry_ += (((fraction % 1000) * 1000000) + ((part % 1000000) * 1000) +
              ((delta % 1000) * 70086));
  ticks += (*carry_ / 1000000000);
  *carry_ %= 1000000000;
  return ticks;
}




// The ARMv3 leaf reads and writes exactly one 40-word plasma row.
typedef char MenuPlasmaRowExtent[(PLASMA_WORDS_ROW == 40) ? 1 : -1];
extern void menu_plasma_row_armv3(u32 *, const u32 *, const u32 *);
extern void menu_plasma_winter_row_armv3(u32 *, const u8 *, const u8 *);

static
void
_step_plasma(void)
{
  u32 *pixels = (u32 *)g_MENU_PLASMA->ccb_SourcePtr;
  u32 phase192 = (g_MENU_PHASE * 55629U);
  u32 phase256 = (g_MENU_PHASE * 41722U);
  u32 phase136 = (g_MENU_PHASE * 78534U);
  int first;
  int second;
  int y;
  int row;
  const u32 *a;
  const u32 *b;
  u32 *destination;

  // Retail2:0634 samples two moving windows in the native2:0549 field.
  first = ((_orbit_position(phase192, 47) * 256) +
           _orbit_position(phase256 + (256U << 16), 48));
  second = ((_orbit_position(phase192 + (256U << 16), 47) * 256) +
            _orbit_position(phase136, 48));
  for(y = (g_MENU_PHASE & 1); y < GAME_SCREEN_H; y += 2)
    {
      row = ((y / 2) * 256);
      // Native orbit bounds keep each contiguous 160-pixel window below64KiB.
      if(g_SNOW_ENABLED)
        {
          menu_plasma_winter_row_armv3(pixels + y * PLASMA_WORDS_ROW,
            g_MENU_PLASMA_FIELDS[0] + ((first + row) & 65535),
            g_MENU_PLASMA_FIELDS[0] + ((second + row) & 65535));
          continue;
        }
      a = (const u32 *)(g_MENU_PLASMA_FIELDS[((u32)first & 3U)] +
                        ((first + row) & 65532));
      b = (const u32 *)(g_MENU_PLASMA_FIELDS[((u32)second & 3U)] +
                        ((second + row) & 65532));
      destination = (pixels + (y * PLASMA_WORDS_ROW));
      menu_plasma_row_armv3(destination, a, b);
    }

  g_MENU_PHASE++;
}


static
void
_update_plasma(void)
{
  u32 ticks = _native_ticks(&g_MENU_LAST_USECS, &g_MENU_CLOCK_CARRY);
  if(g_SNOW)
    {
      /* Disk I/O between presentations is not a backlog of DOS snow calls;
       * 2:0634 waits for a *changed* retrace and performs one step per call. */
      ticks = (ticks != 0U);
      g_SNOW_TICKS = ticks;
      g_SNOW_PARITY = g_MENU_PHASE & 1U;
    }
  // Each phase replaces one alternating row set. Only the last two writes
  // survive a catch-up; replaying earlier pixels creates a render-time spiral.
  if(ticks > 2)
    {
      g_MENU_PHASE += (ticks - 2);
      ticks = 2;
    }

  while(ticks-- > 0)
    _step_plasma();
  _position_cel(g_MENU_PLASMA, 0, 0);
  g_MENU_PLASMA->ccb_HDX = (2 << 20);
}


static
void
_prepare_plasma_field(void)
{
  u32 *source = (u32 *)(g_MENU_PLASMA_OWNER + PLASMA_FIELD_OFFSET);
  u32 *destination;
  u32 index;
  u32 alignment;
  u32 shift;

  g_MENU_PLASMA_FIELDS[0] = (u8 *)source;
  for(index = 0; index < PLASMA_FIELD_WORDS; index++)
    source[index] &= PLASMA_WORD_MASK;
  if(g_SNOW_ENABLED) return; /* index front + RGB555 projection replace the three shifted replicas */

  // All four ARM60-aligned windows borrow unused atlas bytes. Build once,
  // rather than rebuilding unaligned words for every displayed native tick.
  for(alignment = 1; alignment < PLASMA_FIELD_ALIGNMENTS; alignment++)
    {
      g_MENU_PLASMA_FIELDS[alignment] =
        (g_MENU_PLASMA_OWNER + PLASMA_DATA_BYTES +
         ((alignment - 1U) * PLASMA_FIELD_BYTES));
      destination = (u32 *)g_MENU_PLASMA_FIELDS[alignment];
      shift = (alignment * 8U);
      for(index = 0; index < PLASMA_FIELD_WORDS; index++)
        destination[index] = ((source[index] << shift) |
                              (source[((index + 1U) & (PLASMA_FIELD_WORDS - 1U))] >>
                               (32U - shift)));
    }
}


static
void
_load_plasma_field(void)
{
  const char *path = "Jazz/menuplasma.bin";
  FILE *file;
  s32 bytes;
  u8 marker[4];

  g_MENU_PLASMA_OWNER = (u8 *)LevelBorrowAtlasStorage(PLASMA_SCRATCH_BYTES);
  file = fopen(path, "rb");
  if(file == NULL)
    game_asset_panic(path, "open");
  if(fseek(file, 0, MENU_STDIO_END) != 0)
    game_asset_panic(path, "seek");
  bytes = ftell(file);
  if(((bytes != PLASMA_DATA_BYTES) && (bytes != PLASMA_DATA_BYTES + 4)) ||
     (fseek(file, 0, MENU_STDIO_BEGIN) != 0))
    game_asset_panic(path, "plasma field extent");
  if(fread(g_MENU_PLASMA_OWNER, 1, PLASMA_DATA_BYTES, file) != PLASMA_DATA_BYTES)
    game_asset_panic(path, "short read");
  g_SNOW_ENABLED = (bytes == PLASMA_DATA_BYTES + 4);
  if(g_SNOW_ENABLED && (fread(marker, 1, 4, file) != 4 || memcmp(marker, "SNOW", 4)))
    game_asset_panic(path, "seasonal menu marker");
  if(fclose(file) != 0)
    game_asset_panic(path, "close");
  _prepare_plasma_field();
}




static
void
_begin_menu_context(int world_, int clock_after_copy_)
{
  g_MENU_WORLD_PALETTE = world_;
  g_MENU_CLOCK_AFTER_COPY = clock_after_copy_;
  if(g_MENU_WORLD_PALETTE && (GameGameplayState() == GS_LEVEL))
    {
      // Actual ENTER follows the shell's old-pause settlement, before file I/O.
      // WORLD children return to the game; no parent backup remains live.
      if(!clock_after_copy_)
        g_MENU_RETURN = GS_LEVEL;
      LevelNativeClockSuspend();
    }
}


static
Err
_open_menu(const char *base_, int selection_)
{
  u32 size;

  assert(g_MENU_SELECTION_COUNT == 0);

  _load_menu_font();
  g_MENU_LAST_USECS = GameTimeUsec();
  g_MENU_CLOCK_CARRY = 0;
  g_MENU_INPUT_VALID = 0;
  if(_is_game_overlay(base_))
    {
      _load_screen(base_, selection_);
      return 0;
    }

  _load_plasma_field();
  GameLoadCel("Jazz/menuplasma.cel", &g_MENU_PLASMA);
  if((g_MENU_PLASMA->ccb_Width != PLASMA_WIDTH) ||
     (g_MENU_PLASMA->ccb_Height != GAME_SCREEN_H) ||
     ((g_MENU_PLASMA->ccb_Flags & CCB_PACKED) != 0) ||
     ((g_MENU_PLASMA->ccb_PRE0 & (PRE0_LINEAR | PRE0_BPP_MASK)) != PRE0_BPP_8) ||
     (g_MENU_PLASMA->ccb_PLUTPtr == NULL) ||
     (((const u16 *)g_MENU_PLASMA->ccb_PLUTPtr)[PLASMA_BLANK_INDEX] != 0))
    game_asset_panic("Jazz/menuplasma.cel", "indexed plasma source geometry");
  g_MENU_PLASMA->ccb_Flags |= (CCB_BGND | CCB_NOBLK);
  size = ((u32)GAME_SCREEN_H * (u32)PLASMA_WIDTH);
  memset(g_MENU_PLASMA->ccb_SourcePtr, PLASMA_BLANK_INDEX, size);
  g_MENU_SELECTION_COUNT = _selection_count(base_);
  if(g_MENU_SELECTION_COUNT != 0)
    {
      g_MENU_SELECTION = (u32)selection_;
      _load_menu_components(base_);
      _select_screen(selection_);
    }
  else
    _load_screen(base_, selection_);
  return 0;
}


static
void
_close_menu(void)
{
  u32 alignment;
  u32 component;

  if(g_MENU_WORLD_PALETTE && (GameGameplayState() == GS_LEVEL))
    {
      if(!g_MENU_CLOCK_AFTER_COPY)
        LevelNativeClockResume();
      LevelRestoreNativeModalHistory();
      if(g_MENU_CLOCK_AFTER_COPY)
        LevelNativeClockResume();
    }

  // Expire all borrowed views before either owner can be reused by another scene.
  g_MENU_SCREEN = NULL;
  for(component = 0; component < MENU_COMPONENT_LIMIT; component++)
    {
      g_MENU_COMPONENTS[component].cel = NULL;
      g_MENU_COMPONENTS[component].kind = 0;
      g_MENU_COMPONENTS[component].index = 0;
    }

  g_MENU_COMPONENT_COUNT = 0;
  g_MENU_SELECTION_COUNT = 0;
  memset(&g_MENU_DAC, 0, sizeof(g_MENU_DAC));
  g_MENU_DAC_RESIDENT = 0;
  g_MENU_DAC_EXIT = -1;
  g_MENU_DAC_FIRST = g_MENU_DAC_BLACK = 0;
  g_MENU_DAC_REOPEN = 0;
  g_MENU_SELECTION = 0;

  if(g_SNOW) g_SNOW_RANDOM = g_SNOW->rng;
  g_SNOW = NULL;
  g_SNOW_BANK = g_SNOW_STATIC = g_SNOW_PREVIOUS = g_SNOW_DYNAMIC = g_SNOW_GLYPHS = NULL;
  g_SNOW_ENABLED = 0;
  if(g_MENU_FONT_OWNER != NULL)
    UnloadFile(g_MENU_FONT_OWNER);
  if(g_MENU_PLASMA != NULL)
    UnloadCel(g_MENU_PLASMA);
  g_MENU_FONT_OWNER = NULL;
  g_MENU_NORMAL_PLUT = NULL;
  g_MENU_SELECTED_PLUT = NULL;
  g_MENU_PLASMA_OWNER = NULL;
  g_MENU_RGB6 = NULL;
  g_MENU_GROUPS = NULL;
  g_MENU_WORLD_PALETTE = 0;
  g_MENU_CLOCK_AFTER_COPY = 0;
  memset(&g_MENU_OVERLAY, 0, sizeof(g_MENU_OVERLAY));
  for(alignment = 0; alignment < PLASMA_FIELD_ALIGNMENTS; alignment++)
    g_MENU_PLASMA_FIELDS[alignment] = NULL;
  g_MENU_PLASMA = NULL;
}


static
void
_advance_snow(void)
{
  u32 i;
  if(!g_SNOW) return;
  if(g_SNOW_DYNAMIC)
    {
      for(i = 0; i < MENU_SNOW_PIXELS; ++i)
        if(g_SNOW_DYNAMIC[i] != g_SNOW_PREVIOUS[i])
          {
            menu_snow_change(g_SNOW, i, g_SNOW_DYNAMIC[i]);
            g_SNOW_PREVIOUS[i] = g_SNOW_DYNAMIC[i];
          }
      menu_snow_project(g_SNOW);
    }
  if(g_SNOW_TICKS) menu_snow_step(g_SNOW, (const u8 *)g_MENU_PLASMA->ccb_SourcePtr, g_SNOW_PARITY);
}

static void
_finish_snow(void)
{
  if(!g_SNOW) return;
  _advance_snow();
  _menu_draw_cels(&g_SNOW_CEL, "winter snow");
}


static
void
_draw_menu(void)
{
  CCB *head = g_MENU_SCREEN;

  if(g_MENU_OVERLAY.bytes != NULL)
    {
      _draw_overlay();
      return;
    }

  if(g_MENU_PLASMA != NULL)
    {
      _update_plasma();
      if(g_SNOW)
        {
          if(g_SNOW_DYNAMIC) memcpy(g_SNOW_DYNAMIC, g_SNOW_STATIC, MENU_SNOW_PIXELS);
          else _finish_snow();
          return;
        }
      g_MENU_PLASMA->ccb_Flags =
        ((g_MENU_PLASMA->ccb_Flags | CCB_NPABS) & ~CCB_LAST);
      g_MENU_PLASMA->ccb_NextPtr = head;
      head = g_MENU_PLASMA;
    }

  _menu_draw_cels(head, "menu CEL draw");
  if(g_MENU_PLASMA != NULL)
    {
      // UnloadCel must never follow a temporary link into the borrowed art bank.
      g_MENU_PLASMA->ccb_Flags |= CCB_LAST;
      g_MENU_PLASMA->ccb_NextPtr = NULL;
    }
}

/* 6:28a3/27ef only change the DAC while retraces pass. Keep polling the
 * shell, but do not advance the frozen plasma or snowfall beneath a fade. */
static int
_present_dac(void)
{
  u16 *plut;
  u32 i, now = GameTimeUsec();
  int active;
  g_MENU_PAGE_EDGES = gGame.padPressed;
  if(g_MENU_DAC_REOPEN)
    {
      /* The first DOS post-fade poll sees keys still down, including the
       * confirm which opened this page. A press released in the gate is gone. */
      g_MENU_PAGE_EDGES |= gGame.padButtons;
      g_MENU_DAC_REOPEN = 0;
    }
  if(g_MENU_DAC_FIRST)
    {
      if(g_MENU_SELECTION_COUNT != 6U)
        MenuDac_start(&g_MENU_DAC, now);
      if(g_SNOW || g_MENU_SELECTION_COUNT != 6U)
        {
          if(g_SNOW)
            {
              /* The two pre-copy snow calls read active VGA, still cleared,
               * independently of the destination of the plasma publisher. */
              memset(g_SNOW->front, 0, MENU_SNOW_PIXELS);
              memset(g_SNOW->backing, 0, MENU_SNOW_PIXELS);
              memset(g_SNOW->hold, 0, sizeof(g_SNOW->hold));
            }
          for(i = 0; i < 2U; ++i)
            {
              _step_plasma();
              if(g_SNOW && g_MENU_SELECTION_COUNT != 6U) menu_snow_step(g_SNOW, NULL, 0);
            }
          if(g_SNOW)
            {
              u8 *art = (u8 *)g_SNOW->pixels;
              _snow_art(art);
              menu_snow_picture(g_SNOW, art, (const u8 *)g_MENU_PLASMA->ccb_SourcePtr);
            }
          _position_cel(g_MENU_PLASMA, 0, 0);
          g_MENU_PLASMA->ccb_HDX = (2 << 20);
        }
      g_MENU_DAC_FIRST = 0;
    }
  if(!g_MENU_DAC.running && g_MENU_DAC_EXIT < 0)
    return 0;
  active = MenuDac_update(&g_MENU_DAC, now);
  plut = (u16 *)g_MENU_PLASMA->ccb_PLUTPtr;
  for(i = 0; i < 16U; ++i)
    plut[i] = g_MENU_DAC_BLACK ? 0 : MenuDac_color(&g_MENU_DAC, i);
  if(g_SNOW && !g_MENU_DAC_BLACK)
    {
      for(i = 0; i < 256U; ++i) g_SNOW_COLORS[i] = MenuDac_color(&g_MENU_DAC, i);
      menu_snow_project(g_SNOW);
      _menu_draw_cels(&g_SNOW_CEL, "winter indexed DAC");
    }
  else
    {
      _menu_draw_cels(g_MENU_PLASMA, "menu DAC plasma");
      if(!g_MENU_DAC_BLACK) _menu_draw_cels(g_MENU_SCREEN, "menu DAC artwork");
    }
  if(!active && g_MENU_DAC_EXIT < 0)
    g_MENU_DAC_REOPEN = 1;
  if(!active && g_MENU_DAC_EXIT >= 0)
    {
      gGame.state = (GameState)g_MENU_DAC_EXIT;
      g_MENU_DAC_EXIT = -1;
    }
  if(!active)
    {
      g_MENU_LAST_USECS = now;
      g_MENU_CLOCK_CARRY = 0;
    }
  return 1;
}


static void
_fade_to(GameState state_, u32 retraces_, int clear_)
{
  g_MENU_DAC_EXIT = (int)state_;
  g_MENU_DAC_BLACK = clear_;
  MenuDac_fade_out(&g_MENU_DAC, GameTimeUsec(), retraces_);
  _present_dac();
}

static
u32
_menu_pressed(void)
{
  u32 now = GameTimeUsec();
  u32 held = (gGame.padButtons & (ControlUp | ControlDown | ControlLeft | ControlRight));

  if(g_MENU_INPUT_VALID && (now == g_MENU_INPUT_USECS))
    return g_MENU_INPUT_PRESSED;
  g_MENU_INPUT_USECS = now;
  g_MENU_INPUT_PRESSED = g_MENU_SELECTION_COUNT ? g_MENU_PAGE_EDGES : gGame.padPressed;
  if(!g_MENU_INPUT_VALID || (held != g_MENU_INPUT_HELD))
    {
      g_MENU_INPUT_HELD = held;
      g_MENU_INPUT_NEXT = (now + 500000);
    }
  else if((held != 0) && ((s32)(now - g_MENU_INPUT_NEXT) >= 0))
    {
      g_MENU_INPUT_PRESSED |= held;
      g_MENU_INPUT_NEXT += 33000;
    }
  g_MENU_INPUT_VALID = 1;
  return g_MENU_INPUT_PRESSED;
}



static
int
_move_cursor(int selection_, int count_)
{
  if((_menu_pressed() & ControlUp) != 0)
    selection_ = ((selection_ + (count_ - 1)) % count_);
  if((_menu_pressed() & ControlDown) != 0)
    selection_ = ((selection_ + 1) % count_);
  return selection_;
}


int
MenuChosenEpisode(void)
{
  return g_MENU_EPISODE;
}


int
MenuChosenDifficulty(void)
{
  return g_MENU_DIFFICULTY;
}


int
MenuChosenMap(void)
{
  return g_MENU_MAP;
}


void
MenuSelectAttract(int episode_, int difficulty_)
{
  assert((episode_ >= 0) && (episode_ < EPISODE_COUNT));
  assert((difficulty_ >= 0) && (difficulty_ < SAVE_DIFFICULTY_COUNT));
  g_MENU_EPISODE = episode_;
  g_MENU_DIFFICULTY = difficulty_;
}


void
MenuSetReturnState(int state_)
{
  assert((state_ == GS_MENU) || (state_ == GS_LEVEL) || (state_ == GS_BONUS) ||
         (state_ == GS_GAMEOPTIONS));
  g_MENU_RETURN = (GameState)state_;
}


void
MenuRestoreSelection(int episode_, int difficulty_)
{
  // Saved input is recoverable; campaign validation normally rejects this case.
  if((episode_ < 0) || (episode_ >= EPISODE_COUNT) ||
     (difficulty_ < 0) || (difficulty_ >= SAVE_DIFFICULTY_COUNT))
    {
      episode_ = 0;
      difficulty_ = 1;
    }

  g_MENU_EPISODE = episode_;
  g_MENU_DIFFICULTY = difficulty_;
  SaveSetEpisode((u8)episode_);
  SaveSetDifficulty((u8)difficulty_);
}


static
void
_queue_attract_demo(void)
{
  assert((g_MENU_ATTRACT_STEP >= 1) && (g_MENU_ATTRACT_STEP <= MENU_ATTRACT_DEMOS));
  g_MENU_ATTRACT_ACTIVE = 1;
  if(g_MENU_ATTRACT_STEP == 1)
    {
      BonusQueueDemo(BONUS_DEMO_MAP, g_MENU_ATTRACT_STEP);
      gGame.state = GS_BONUS;
    }
  else
    {
      LevelQueueDemo(g_MENU_ATTRACT_STEP);
      gGame.state = GS_LEVEL;
    }
}


static
void
_start_attract(void)
{
  assert((g_MENU_ATTRACT_STEP >= 1) &&
         (g_MENU_ATTRACT_STEP <= (MENU_ATTRACT_DEMOS + 1)));
  // Original2:2eb7 resets the main highlight on every idle exit.
  g_MENU_MAIN_SELECTION = 0;
  if(g_MENU_ATTRACT_STEP > MENU_ATTRACT_DEMOS)
    {
      g_MENU_ATTRACT_STEP = 0;
      g_MENU_ATTRACT_ACTIVE = 1;
      gGame.state = GS_TITLE;
      return;
    }

  if((g_MENU_ATTRACT_STEP & 1) == 0)
    {
      g_MENU_EPISODE = 0;
      g_MENU_HISCORE_RETURN = GS_BONUS;
      g_MENU_HISCORE_HOLD = MENU_HISCORE_HOLD_UNITS;
      gGame.state = GS_HISCORES;
      return;
    }

  _queue_attract_demo();
}


Err
MainMenuEnter(void)
{
  Err error;

  if(g_MENU_ATTRACT_ACTIVE)
    {
      assert((g_MENU_ATTRACT_STEP >= 0) && (g_MENU_ATTRACT_STEP <= MENU_ATTRACT_DEMOS));
      g_MENU_ATTRACT_STEP++;
      g_MENU_ATTRACT_ACTIVE = 0;
    }

  g_MENU_RETURN = GS_MENU;

  _open_menu("mainmenu", g_MENU_MAIN_SELECTION);
  g_MENU_IDLE_PRESENTATIONS = 0;
  error = MusicEnsurePlaying("Jazz/MUS/MENUSNG.MUS");
  if(error < 0)
    game_asset_panic("Jazz/MUS/MENUSNG.MUS", "menu music");
  MusicSetVolume(gSave.settings.musicVol);
  return 0;
}


void
MainMenuExit(void)
{
  _close_menu();
}


void
MainMenuUpdate(void)
{
  int idle = ((gGame.padButtons == 0U) && (gGame.padPressed == 0U));
  int selection;
  static const GameState STATES[6] =
    {
      GS_DIFFICULTY,
      GS_LOAD,
      GS_INSTRUCT,
      GS_SETUP,
      GS_ORDER,
      GS_QUIT
    };

  if(!idle)
    g_MENU_IDLE_PRESENTATIONS = 0;
  if(_present_dac()) return;

  selection = _move_cursor(g_MENU_MAIN_SELECTION, 6);
  if((gGame.padPressed & MENU_BACK) != 0)
    selection = 5;
  if(selection != g_MENU_MAIN_SELECTION)
    {
      g_MENU_MAIN_SELECTION = selection;
      _select_screen(selection);
    }

  if((gGame.padPressed & MENU_CONFIRM) != 0)
    {
      if(selection == 0) _fade_to(GS_DIFFICULTY, 15U, 0);
      else gGame.state = STATES[selection];
      return;
    }

  _draw_menu();
  if(idle)
    {
      g_MENU_IDLE_PRESENTATIONS++;
      if(g_MENU_IDLE_PRESENTATIONS >= MENU_DEMO_IDLE_PRESENTATIONS)
        _start_attract();
    }
}


Err
DifficultyMenuEnter(void)
{
  return _open_menu("difficulty", g_MENU_DIFFICULTY);
}


void
DifficultyMenuExit(void)
{
  _close_menu();
}


void
DifficultyMenuUpdate(void)
{
  int selection;
  if(_present_dac()) return;
  selection = _move_cursor(g_MENU_DIFFICULTY, SAVE_DIFFICULTY_COUNT);

  if(selection != g_MENU_DIFFICULTY)
    {
      g_MENU_DIFFICULTY = selection;
      SaveSetDifficulty((u8)selection);
      _select_screen(selection);
    }

  if((g_MENU_PAGE_EDGES & MENU_BACK) != 0)
    _fade_to(GS_MENU, 15U, 1);
  else if((g_MENU_PAGE_EDGES & MENU_CONFIRM) != 0)
    {
      SaveSetDifficulty((u8)selection);
      _fade_to(GS_EPISODE, 15U, 0);
    }
  else
    _draw_menu();
}


Err
EpisodeMenuEnter(void)
{
  Err err = _open_menu("episode", g_MENU_EPISODE);

  if(err >= 0)
    LevelNativeBonusEpisodeCache();
  return err;
}


void
EpisodeMenuExit(void)
{
  _close_menu();
}


void
EpisodeMenuUpdate(void)
{
  int selection;
  if(_present_dac()) return;
  selection = _move_cursor(g_MENU_EPISODE, (EPISODE_COUNT + 1));

  if(selection != g_MENU_EPISODE)
    {
      g_MENU_EPISODE = selection;
      if(selection < EPISODE_COUNT)
        SaveSetEpisode((u8)selection);
      _select_screen(selection);
    }
  if((g_MENU_PAGE_EDGES & MENU_BACK) != 0)
    _fade_to(GS_DIFFICULTY, 31U, 0);
  else if((g_MENU_PAGE_EDGES & MENU_CONFIRM) != 0)
    {
      if(selection < EPISODE_COUNT)
        SaveSetEpisode((u8)selection);
      g_PLANET_WORLD = -1;
      _fade_to((selection == EPISODE_COUNT) ? GS_BONUS : GS_PLANET, 31U, 0);
    }
  else
    _draw_menu();
}


static
void
_draw_slots(void)
{
  const char *label;
  int row;
  int game = (g_MENU_RETURN != GS_MENU);

  _draw_menu();
  for(row = 0; row < SAVE_GAME_SLOTS; row++)
    {
      if(g_MENU_SLOT_RESULTS[row] == SaveGameStatus_EMPTY)
        label = "EMPTY";
      else if(g_MENU_SLOT_RESULTS[row] == SaveGameStatus_OK)
        label = g_MENU_SLOT_INFO[row].name;
      else
        label = SaveGameErrorText(g_MENU_SLOT_RESULTS[row]);
      _draw_text((game ? 60 : 80), (game ? (65 + (row * 12)) : (64 + (row * 14))),
                 label, (row == g_MENU_SLOT));
    }

  _draw_text((game ? 50 : 80), (game ? 118 : 120),
             (game ? "QUIT BACK TO GAME" : "QUIT BACK TO MENU"),
             (g_MENU_SLOT == SAVE_GAME_SLOTS));
  if(g_MENU_SLOT_STATUS != SaveGameStatus_OK)
    _draw_text(66, 150, SaveGameErrorText(g_MENU_SLOT_STATUS), 0);
  _finish_snow();
}


static
int
_name_character(char character_)
{
  const char *found = strchr(MENU_NAME_ALPHABET, character_);

  if(found == NULL)
    return 0;
  return (found - MENU_NAME_ALPHABET);
}


static
void
_edit_name(char *name_, int *position_, int length_)
{
  int value;
  u32 pressed = _menu_pressed();

  assert((*position_ >= 0) && (*position_ < length_));
  value = _name_character(name_[*position_]);
  if((pressed & ControlUp) != 0)
    value = ((value + 1) % MENU_NAME_CHARACTERS);
  if((pressed & ControlDown) != 0)
    value = ((value + (MENU_NAME_CHARACTERS - 1)) % MENU_NAME_CHARACTERS);
  name_[*position_] = MENU_NAME_ALPHABET[value];
  if(((pressed & ControlLeft) != 0) && (*position_ > 0))
    (*position_)--;
  if(((pressed & ControlRight) != 0) && (*position_ < (length_ - 1)))
    (*position_)++;
}


static
void
_update_slot_name(void)
{
  _edit_name(g_MENU_NAME, &g_MENU_NAME_POSITION, SAVE_GAME_NAME_LEN);
  if((gGame.padPressed & MENU_BACK) != 0)
    {
      g_MENU_EDITING = 0;
      return;
    }

  if((gGame.padPressed & MENU_CONFIRM) != 0)
    {
      g_MENU_SLOT_STATUS = GameSaveSlot(g_MENU_SLOT, g_MENU_NAME);
      g_MENU_EDITING = 0;
      if(g_MENU_SLOT_STATUS == SaveGameStatus_OK)
        gGame.state = g_MENU_RETURN;
      return;
    }

  _draw_menu();
  _draw_text(72, 66, "ENTER NAME", 0);
  _draw_text(72, 86, g_MENU_NAME, 2);
  _draw_text((72 + (g_MENU_NAME_POSITION * 8)), 98, "-", 0);
  _draw_text(72, 116, "UP/DOWN LETTER  LEFT/RIGHT", 0);
  _draw_text(72, 130, "A SAVE  X CANCEL", 0);
  _finish_snow();
}


static
void
_update_slots(void)
{
  SaveGameInfo info;
  SaveGameStatus status;

  if(g_MENU_EDITING)
    {
      _update_slot_name();
      return;
    }

  g_MENU_SLOT = _move_cursor(g_MENU_SLOT, (SAVE_GAME_SLOTS + 1));
  if((gGame.padPressed & MENU_BACK) != 0)
    {
      gGame.state = g_MENU_RETURN;
      return;
    }

  if((gGame.padPressed & MENU_CONFIRM) == 0)
    {
      _draw_slots();
      return;
    }

  if(g_MENU_SLOT == SAVE_GAME_SLOTS)
    {
      gGame.state = g_MENU_RETURN;
      return;
    }

  if(!g_MENU_WRITING)
    {
      g_MENU_SLOT_STATUS = GameLoadSlot(g_MENU_SLOT);
      if(g_MENU_SLOT_STATUS == SaveGameStatus_OK)
        gGame.state = GS_LEVEL;
      return;
    }

  info = g_MENU_SLOT_INFO[g_MENU_SLOT];
  status = g_MENU_SLOT_RESULTS[g_MENU_SLOT];
  memset(g_MENU_NAME, ' ', SAVE_GAME_NAME_LEN);
  g_MENU_NAME[SAVE_GAME_NAME_LEN] = '\0';
  if(status == SaveGameStatus_OK)
    memcpy(g_MENU_NAME, info.name, strlen(info.name));
  g_MENU_EDITING = 1;
  g_MENU_NAME_POSITION = 0;
}


static
void
_read_slots(void)
{
  int row;

  for(row = 0; row < SAVE_GAME_SLOTS; row++)
    g_MENU_SLOT_RESULTS[row] = SaveGameSlotInfo(row, &g_MENU_SLOT_INFO[row]);
}


Err
LoadMenuEnter(void)
{
  _begin_menu_context(((g_MENU_RETURN != GS_MENU) && GameHasResidentGameplay()), 0);
  g_MENU_WRITING = 0;
  g_MENU_EDITING = 0;
  g_MENU_SLOT_STATUS = SaveGameStatus_OK;
  _read_slots();
  return _open_menu("load", -1);
}


void
LoadMenuExit(void)
{
  _close_menu();
}


void
LoadMenuUpdate(void)
{
  _update_slots();
}


Err
SaveMenuEnter(void)
{
  _begin_menu_context(((g_MENU_RETURN != GS_MENU) && GameHasResidentGameplay()), 0);
  g_MENU_WRITING = 1;
  g_MENU_EDITING = 0;
  g_MENU_SLOT_STATUS = SaveGameStatus_OK;
  _read_slots();
  return _open_menu("save", -1);
}


void
SaveMenuExit(void)
{
  _close_menu();
}


void
SaveMenuUpdate(void)
{
  _update_slots();
}


static
void
_draw_key_setup(void)
{
  static const char *const ACTIONS[GAME_BINDING_COUNT] =
    {
      "LEFT",
      "RIGHT",
      "UP",
      "DOWN",
      "JUMP",
      "FIRE",
      "SPECIAL"
    };
  const char *label;
  int row;
  int selected;
  int y;

  _draw_menu();
  _draw_text(60, MENU_BINDING_FIRST_Y, "LOAD DEFAULT KEYS", (g_MENU_BINDING_SELECTION == 0));
  for(row = 0; row < GAME_BINDING_COUNT; row++)
    {
      selected = (g_MENU_BINDING_SELECTION == (row + 1));
      y = (MENU_BINDING_FIRST_Y + ((row + 1) * MENU_BINDING_ROW_HEIGHT));
      label = g_MENU_BINDING_NAMES[GameGetBinding(row)];
      if(selected && (g_MENU_BINDING_CAPTURE != BindingCapture_IDLE))
        label = (g_MENU_BINDING_CAPTURE == BindingCapture_RELEASE) ?
                  "RELEASE A/START" : "PRESS PAD";
      _draw_text(60, y, ACTIONS[row], selected);
      _draw_text(160, y, label, selected);
    }

  _draw_text(60,
             (MENU_BINDING_FIRST_Y + ((MENU_BINDING_ROWS - 1) * MENU_BINDING_ROW_HEIGHT)),
             "DONE",
             (g_MENU_BINDING_SELECTION == (MENU_BINDING_ROWS - 1)));
  if(g_MENU_BINDING_CAPTURE != BindingCapture_IDLE)
    _draw_text(160,
               (MENU_BINDING_FIRST_Y + ((MENU_BINDING_ROWS - 1) * MENU_BINDING_ROW_HEIGHT)),
               "X CANCEL",
               0);
  _finish_snow();
}


static
void
_return_to_setup(void)
{
  g_MENU_SETUP_PAGE = SetupPage_MAIN;
  g_MENU_BINDING_CAPTURE = BindingCapture_IDLE;
  g_MENU_INPUT_VALID = 0;
  GameSuppressPadUntilRelease();
  _load_screen("setup", -1);
}


static
void
_capture_binding(void)
{
  u32 raw = GamePadRawButtons();
  u32 pressed = (raw & ~g_MENU_SETUP_RAW_PREVIOUS);
  int button;

  assert((g_MENU_BINDING_SELECTION > 0) &&
         (g_MENU_BINDING_SELECTION < (MENU_BINDING_ROWS - 1)));
  g_MENU_SETUP_RAW_PREVIOUS = raw;
  if((pressed & ControlX) != 0)
    {
      g_MENU_BINDING_CAPTURE = BindingCapture_IDLE;
      g_MENU_INPUT_VALID = 0;
      GameSuppressPadUntilRelease();
      return;
    }

  if(g_MENU_BINDING_CAPTURE == BindingCapture_RELEASE)
    {
      if((raw & MENU_CONFIRM) == 0)
        g_MENU_BINDING_CAPTURE = BindingCapture_PRESS;
      return;
    }

  for(button = 0; button < GAME_BINDING_BUTTON_COUNT; button++)
    {
      if((pressed & g_MENU_BINDING_MASKS[button]) != 0)
        {
          GameSetBinding((g_MENU_BINDING_SELECTION - 1), button);
          g_MENU_BINDING_CAPTURE = BindingCapture_IDLE;
          g_MENU_INPUT_VALID = 0;
          GameSuppressPadUntilRelease();
          return;
        }
    }
}


static
void
_update_key_setup(void)
{
  if(g_MENU_BINDING_CAPTURE != BindingCapture_IDLE)
    _capture_binding();
  else if((gGame.padPressed & MENU_BACK) != 0)
    _return_to_setup();
  else
    {
      g_MENU_BINDING_SELECTION = _move_cursor(g_MENU_BINDING_SELECTION, MENU_BINDING_ROWS);
      if((gGame.padPressed & MENU_CONFIRM) != 0)
        {
          if(g_MENU_BINDING_SELECTION == 0)
            GameResetBindings();
          else if(g_MENU_BINDING_SELECTION == (MENU_BINDING_ROWS - 1))
            _return_to_setup();
          else
            {
              g_MENU_BINDING_CAPTURE = BindingCapture_RELEASE;
              g_MENU_SETUP_RAW_PREVIOUS = GamePadRawButtons();
            }
        }
    }

  if(g_MENU_SETUP_PAGE == SetupPage_KEYS)
    _draw_key_setup();
}


static
void
_draw_pad_feedback(u32 raw_)
{
  _draw_text(60, 108, "UP", ((raw_ & ControlUp) != 0));
  _draw_text(130, 108, "DOWN", ((raw_ & ControlDown) != 0));
  _draw_text(60, 122, "LEFT", ((raw_ & ControlLeft) != 0));
  _draw_text(130, 122, "RIGHT", ((raw_ & ControlRight) != 0));
  _draw_text(60, 144, "A", ((raw_ & ControlA) != 0));
  _draw_text(90, 144, "B", ((raw_ & ControlB) != 0));
  _draw_text(120, 144, "C", ((raw_ & ControlC) != 0));
  _draw_text(150, 144, "START", ((raw_ & ControlStart) != 0));
  _draw_text(60, 158, "L", ((raw_ & ControlLeftShift) != 0));
  _draw_text(90, 158, "R", ((raw_ & ControlRightShift) != 0));
  _draw_text(120, 158, "X", ((raw_ & ControlX) != 0));
}


static
void
_draw_digital_pad(void)
{
  static const char *const PROMPTS[] =
    {
      "CENTER THE D-PAD",
      "HOLD UP AND LEFT",
      "HOLD DOWN AND RIGHT"
    };

  _draw_menu();
  _draw_text(60, 66, PROMPTS[g_MENU_PAD_STAGE], 1);
  if(g_MENU_PAD_STAGE == PadStage_NEUTRAL)
    _draw_text(60, 80, "THEN PRESS A OR START", 0);
  else
    _draw_text(60, 80, "DIGITAL DIRECTION TEST", 0);
  _draw_pad_feedback(GamePadRawButtons());
  _draw_text(60, 180, "B / X  CANCEL", 0);
  _finish_snow();
}


static
void
_update_digital_pad(void)
{
  u32 raw = GamePadRawButtons();
  u32 directions = (raw & MENU_PAD_DIRECTIONS);
  u32 pressed = (raw & ~g_MENU_SETUP_RAW_PREVIOUS);

  g_MENU_SETUP_RAW_PREVIOUS = raw;
  if((pressed & MENU_BACK) != 0)
    {
      _return_to_setup();
      return;
    }

  if((raw & MENU_CONFIRM) == 0)
    g_MENU_PAD_CONFIRM_READY = 1;
  if(g_MENU_PAD_STAGE == PadStage_NEUTRAL)
    {
      if(g_MENU_PAD_CONFIRM_READY && (directions == 0) &&
         ((pressed & MENU_CONFIRM) != 0))
        g_MENU_PAD_STAGE = PadStage_UP_LEFT;
    }
  else if(g_MENU_PAD_STAGE == PadStage_UP_LEFT)
    {
      if(directions == (ControlUp | ControlLeft))
        g_MENU_PAD_STAGE = PadStage_DOWN_RIGHT;
    }
  else if(directions == (ControlDown | ControlRight))
    {
      _return_to_setup();
      return;
    }

  _draw_digital_pad();
}


static
void
_open_setup_page(int selection_)
{
  g_MENU_INPUT_VALID = 0;
  g_MENU_SETUP_RAW_PREVIOUS = GamePadRawButtons();
  if(selection_ == 2)
    {
      g_MENU_SETUP_PAGE = SetupPage_PAD;
      g_MENU_PAD_STAGE = PadStage_NEUTRAL;
      g_MENU_PAD_CONFIRM_READY = 0;
      _load_screen("joystick", -1);
    }
  else
    {
      g_MENU_SETUP_PAGE = SetupPage_KEYS;
      g_MENU_BINDING_SELECTION = 0;
      g_MENU_BINDING_CAPTURE = BindingCapture_IDLE;
      _load_screen("controls", -1);
    }
}


static
void
_draw_indexed_fill(s32 x_, s32 y_, u32 width_, u32 height_, u32 index_)
{
  CCB cel;
  u32 pixels[2];

  assert((index_ < 256U) && (height_ != 0));
  if(width_ == 0)
    return;
  // A single packedcoded6 literal, with the original index's exact group/local.
  pixels[0] = (0x00400000U | ((index_ & 31U) << 10));
  pixels[1] = 0;
  memset(&cel, 0, sizeof(cel));
  cel.ccb_Flags = (CCB_LAST | CCB_NPABS | CCB_SPABS | CCB_PPABS |
                   CCB_LDSIZE | CCB_LDPRS | CCB_LDPPMP | CCB_LDPLUT |
                   CCB_CCBPRE | CCB_YOXY | CCB_ACW | CCB_ACCW |
                   CCB_ACE | CCB_USEAV | CCB_PACKED | CCB_BGND | CCB_NOBLK);
  cel.ccb_SourcePtr = (CelData *)pixels;
  cel.ccb_PLUTPtr = (void *)_menu_palette_group((index_ >> 5));
  cel.ccb_XPos = (x_ * 65536);
  cel.ccb_YPos = (y_ * 65536);
  cel.ccb_HDX = (width_ << 20);
  cel.ccb_VDY = (height_ << 16);
  cel.ccb_PIXC = 0x1F001F00U;
  cel.ccb_PRE0 = PRE0_BPP_6;
  cel.ccb_PRE1 = PRE1_TLLSB_PDC0;
  cel.ccb_Width = 1;
  cel.ccb_Height = 1;
  if(!g_SNOW_DYNAMIC) _menu_draw_cels(&cel, "source-index volume CEL draw");
  if(g_SNOW_DYNAMIC)
    {
      u32 x, y;
      for(y = 0; y < height_; ++y)
        for(x = 0; x < width_; ++x) _snow_ink(x_ + x, y_ + y, index_);
    }
}


static
void
_draw_volume(int x_, int y_, int percent_, int game_)
{
  u32 raw;
  u32 width;

  assert((percent_ >= 0) && (percent_ <= 100));
  // Declared port admission: persisted percentages/audio remain unchanged.
  // Original normal controls cap raw volume at240; their raster consumes raw>>3.
  raw = (((u32)percent_ * 240U) / 100U);
  width = (raw >> 3);
  if(game_)
    _draw_indexed_fill(x_, y_, 32, 9, 31);
  _draw_indexed_fill(x_, y_, width, (game_ ? 9U : 12U), (game_ ? 16U : 144U));
}


static
void
_draw_setup(void)
{
  static const char *const DETAIL[] = {"HIGH", "MEDIUM", "LOW"};
  static const char *const COLORS[] =
    {"[DEFAULT] FAST COLORS", "SLOW COLOR ANIMATION", "NO COLOR ANIMATION"};
  char label[40];

  _draw_menu();
  _draw_text(70, 94, "MUSIC VOLUME", (g_MENU_SETUP_SELECTION == 0));
  _draw_volume(220, 94, gSave.settings.musicVol, 0);
  _draw_text(70, 108, "SOUND FX VOLUME", (g_MENU_SETUP_SELECTION == 1));
  _draw_volume(220, 108, gSave.settings.sfxVol, 0);
  _draw_text(70, 122, "SETUP JOYSTICK", (g_MENU_SETUP_SELECTION == 2));
  _draw_text(70, 136, "CHANGE KEYS", (g_MENU_SETUP_SELECTION == 3));
  sprintf(label, "GRAPHICS DETAIL %s", DETAIL[GameGetDetail()]);
  _draw_text(70, 150, label, (g_MENU_SETUP_SELECTION == 4));
  _draw_text(70, 164, COLORS[GameGetColorAnimation()], (g_MENU_SETUP_SELECTION == 5));
  _draw_text(70, 178, "DONE", (g_MENU_SETUP_SELECTION == 6));
  _finish_snow();
}


static
void
_change_volume(int selection_)
{
  int value;
  int step = 0;
  int selection = selection_;

  if(selection > 1)
    return;
  if((_menu_pressed() & ControlLeft) != 0)
    step = -10;
  if((_menu_pressed() & (ControlRight | MENU_CONFIRM)) != 0)
    step = 10;
  if(step == 0)
    return;
  value = ((selection == 0) ? gSave.settings.musicVol : gSave.settings.sfxVol);
  value += step;
  if(value < 0)
    value = 0;
  if(value > 100)
    value = 100;
  if(selection == 0)
    {
      gSave.settings.musicVol = value;
      MusicSetVolume(value);
    }
  else
    {
      gSave.settings.sfxVol = value;
      GameSetSfxVolume(value);
    }
}


// Commit before leaving the owning page so failed writes remain recoverable.
static
void
_persist_menu(GameState target_)
{
  g_MENU_PERSIST_TARGET = target_;
  if(SavePersist() < 0)
    {
      g_MENU_PERSIST_FAILED = 1;
      return;
    }

  g_MENU_PERSIST_FAILED = 0;
  GameSuppressPadUntilRelease();
  gGame.state = target_;
}


static
int
_update_persist_error(void)
{
  if(!g_MENU_PERSIST_FAILED)
    return 0;
  if((gGame.padPressed & MENU_CONFIRM) != 0)
    _persist_menu(g_MENU_PERSIST_TARGET);
  else if((gGame.padPressed & ControlC) != 0)
    {
      // Explicit acknowledgement: retain RAM values, without claiming a save.
      g_MENU_PERSIST_FAILED = 0;
      GameSuppressPadUntilRelease();
      gGame.state = g_MENU_PERSIST_TARGET;
    }
  else if((gGame.padPressed & MENU_BACK) != 0)
    {
      g_MENU_PERSIST_FAILED = 0;
      if(g_MENU_SCORE_SUBMITTED)
        {
          gSave.hiscores[g_MENU_SCORE_EPISODE] = g_MENU_SCORE_BACKUP;
          g_MENU_SCORE_SUBMITTED = 0;
        }
    }

  _draw_menu();
  _draw_text(38, 90, "NVRAM SAVE FAILED", 1);
  _draw_text(38, 110, "CHANGES ARE ONLY IN MEMORY", 0);
  _draw_text(38, 138, "A RETRY  X CANCEL", 0);
  _draw_text(38, 154, "C CONTINUE WITHOUT SAVING", 0);
  _finish_snow();
  return 1;
}


Err
SetupMenuEnter(void)
{
  g_MENU_SETUP_PAGE = SetupPage_MAIN;
  g_MENU_BINDING_CAPTURE = BindingCapture_IDLE;
  g_MENU_PERSIST_FAILED = 0;
  g_MENU_SCORE_SUBMITTED = 0;
  return _open_menu("setup", -1);
}


void
SetupMenuExit(void)
{
  _close_menu();
}


void
SetupMenuUpdate(void)
{
  if(_update_persist_error())
    return;

  if(g_MENU_SETUP_PAGE == SetupPage_KEYS)
    {
      _update_key_setup();
      return;
    }

  if(g_MENU_SETUP_PAGE == SetupPage_PAD)
    {
      _update_digital_pad();
      return;
    }

  g_MENU_SETUP_SELECTION = _move_cursor(g_MENU_SETUP_SELECTION, 7);
  if((gGame.padPressed & MENU_BACK) != 0)
    {
      _persist_menu(g_MENU_RETURN);
      return;
    }

  _change_volume(g_MENU_SETUP_SELECTION);
  if((_menu_pressed() & (MENU_CONFIRM | ControlLeft | ControlRight)) != 0)
    {
      int step = ((_menu_pressed() & ControlLeft) != 0) ? 2 : 1;

      if(g_MENU_SETUP_SELECTION == 4)
        GameSetDetail((GameGetDetail() + step) % 3);
      else if(g_MENU_SETUP_SELECTION == 5)
        GameSetColorAnimation((GameGetColorAnimation() + step) % 3);
      else if((gGame.padPressed & MENU_CONFIRM) != 0)
        {
          if(g_MENU_SETUP_SELECTION == 6)
            {
              _persist_menu(g_MENU_RETURN);
            }
          else if((g_MENU_SETUP_SELECTION == 2) || (g_MENU_SETUP_SELECTION == 3))
            _open_setup_page(g_MENU_SETUP_SELECTION);
        }
    }

  if((gGame.state == GS_SETUP) && (g_MENU_SETUP_PAGE == SetupPage_MAIN))
    _draw_setup();
}


Err
GameOptionsEnter(void)
{
  _begin_menu_context(1, 1);
  g_MENU_GAME_RETURN = (GameState)GameGameplayState();
  g_MENU_RETURN = g_MENU_GAME_RETURN;
  g_MENU_QUIT_CONFIRM = 0;
  g_MENU_PERSIST_FAILED = 0;
  g_MENU_SCORE_SUBMITTED = 0;
  return _open_menu("gameoptions", -1);
}


void
GameOptionsExit(void)
{
  _close_menu();
}


void
GameOptionsUpdate(void)
{
  static const char *const DETAIL[] = {"HIGH DETAIL", "MEDIUM DETAIL", "LOW DETAIL"};
  u32 pressed = _menu_pressed();
  int step = ((pressed & ControlLeft) != 0) ? 2 : 1;

  if(_update_persist_error())
    return;

  if(g_MENU_QUIT_CONFIRM)
    {
      if((pressed & MENU_CONFIRM) != 0)
        {
          _persist_menu(GS_MENU);
          return;
        }
      if((pressed & MENU_BACK) != 0)
        g_MENU_QUIT_CONFIRM = 0;
    }
  else
    {
      g_MENU_GAME_SELECTION = _move_cursor(g_MENU_GAME_SELECTION, 8);
      if((pressed & MENU_BACK) != 0)
        {
          _persist_menu(g_MENU_GAME_RETURN);
          return;
        }
      if((g_MENU_GAME_SELECTION == 3) || (g_MENU_GAME_SELECTION == 4))
        _change_volume(g_MENU_GAME_SELECTION - 3);
      else if((pressed & (MENU_CONFIRM | ControlLeft | ControlRight)) != 0)
        {
          if(g_MENU_GAME_SELECTION == 5)
            GameSetSlowMotion(!GameIsSlowMotion());
          else if(g_MENU_GAME_SELECTION == 6)
            GameSetDetail((GameGetDetail() + step) % 3);
          else if((pressed & MENU_CONFIRM) != 0)
            {
              if(g_MENU_GAME_SELECTION == 0)
                _persist_menu(g_MENU_GAME_RETURN);
              else if((g_MENU_GAME_SELECTION == 1) || (g_MENU_GAME_SELECTION == 2))
                _persist_menu((g_MENU_GAME_SELECTION == 1) ? GS_SAVE : GS_LOAD);
              else
                g_MENU_QUIT_CONFIRM = 1;
            }
        }
    }
  if(gGame.state != GS_GAMEOPTIONS)
    return;
  _draw_menu();
  _draw_text(30, 45, "CONTINUE GAME", (g_MENU_GAME_SELECTION == 0));
  _draw_text(30, 57, "SAVE GAME", (g_MENU_GAME_SELECTION == 1));
  _draw_text(30, 69, "LOAD GAME", (g_MENU_GAME_SELECTION == 2));
  _draw_text(30, 81, "MUSIC", (g_MENU_GAME_SELECTION == 3));
  _draw_volume(128, 82, gSave.settings.musicVol, 1);
  _draw_text(30, 93, "SOUND FX", (g_MENU_GAME_SELECTION == 4));
  _draw_volume(128, 94, gSave.settings.sfxVol, 1);
  _draw_text(30, 105, GameIsSlowMotion() ? "SLOW MOTION ON" : "SLOW MOTION OFF",
             (g_MENU_GAME_SELECTION == 5));
  _draw_text(30, 117, DETAIL[GameGetDetail()], (g_MENU_GAME_SELECTION == 6));
  _draw_text(30, 129, g_MENU_QUIT_CONFIRM ? "QUIT A/B" : "QUIT GAME",
             (g_MENU_GAME_SELECTION == 7));
}


// DOS separates thousands with a period.
static
void
_format_score(char *text_, u32 value_)
{
  if(value_ >= 1000000U)
    sprintf(text_, "%lu.%03lu.%03lu", (unsigned long)(value_ / 1000000U),
            (unsigned long)((value_ / 1000U) % 1000U), (unsigned long)(value_ % 1000U));
  else if(value_ >= 1000U)
    sprintf(text_, "%lu.%03lu", (unsigned long)(value_ / 1000U),
            (unsigned long)(value_ % 1000U));
  else
    sprintf(text_, "%lu", (unsigned long)value_);
}


static
void
_draw_highscores(void)
{
  static const char *const EPISODES[SAVE_HISCORE_SLOTS] =
    {
      "1", "2", "3", "4", "5", "6", "A", "B", "C", "X"
    };
  char score[24];
  CCB cels[MENU_TEXT_BATCH_CELS];
  u32 count = 0;
  const char *name;
  u32 value;
  int row;
  int selected;
  int y;

  // Both score screens load their MENU ramps once in _open_menu's font load.
  assert(!g_MENU_WORLD_PALETTE);
  _draw_menu();
  for(row = 0; row < SAVE_HISCORE_SLOTS; row++)
    {
      y = (60 + (row * 12));
      count = _append_text(cels, count, (54 - (_text_width(EPISODES[row]) / 2)), y,
                           EPISODES[row], 0);
      selected = ((gGame.state == GS_NAMEENTRY) && (row == g_MENU_SCORE_EPISODE));
      name = selected ? g_MENU_INITIALS : gSave.hiscores[row].name;
      value = selected ? (u32)g_MENU_SCORE : gSave.hiscores[row].score;
      count = _append_text(cels, count, 94, y, name, selected);
      _format_score(score, value);
      count = _append_text(cels, count, (292 - _text_width(score)), y, score, selected);
    }
  if(count != 0)
    _menu_draw_cels(cels, "text CEL draw");
  _finish_snow();
}


Err
HiscoreMenuEnter(void)
{
  g_MENU_HISCORE_CLOCK_VALID = 0;
  return _open_menu("hiscore", -1);
}


void
HiscoreMenuExit(void)
{
  _close_menu();
  g_MENU_HISCORE_RETURN = GS_MENU;
  g_MENU_HISCORE_HOLD = MENU_HISCORE_HOLD_UNITS;
}


void
HiscoreMenuUpdate(void)
{
  u32 units = GameNativeCountdown();

  if(!g_MENU_HISCORE_CLOCK_VALID)
    {
      g_MENU_HISCORE_ENTRY = units;
      g_MENU_HISCORE_CLOCK_VALID = 1;
    }

  // Original2:096c continues while countdown >= entry - duration.
  // Any new key/button ends the wait but still continues the same demo.
  if((gGame.padPressed != 0) ||
     ((u32)(units - g_MENU_HISCORE_ENTRY) > g_MENU_HISCORE_HOLD))
    {
      GameSuppressPadUntilRelease();
      if(g_MENU_HISCORE_RETURN == GS_BONUS)
        _queue_attract_demo();
      else
        gGame.state = GS_MENU;
      return;
    }

  _draw_highscores();
}


void
MenuBeginScore(int episode_, int score_, int eligible_)
{
  assert((episode_ >= 0) && (episode_ < SAVE_HISCORE_SLOTS));
  g_MENU_SCORE_EPISODE = episode_;
  g_MENU_SCORE = score_;
  g_MENU_HISCORE_RETURN = GS_MENU;
  g_MENU_HISCORE_HOLD = MENU_HISCORE_HOLD_UNITS;
  gGame.state = (eligible_ && SaveScoreQualifies(episode_, score_)) ?
                  GS_NAMEENTRY : GS_HISCORES;
}


Err
NameEntryEnter(void)
{
  memset(g_MENU_INITIALS, ' ', SAVE_NAME_LEN);
  g_MENU_INITIALS[0] = 'A';
  g_MENU_INITIALS[SAVE_NAME_LEN] = '\0';
  g_MENU_INITIAL_POSITION = 0;
  g_MENU_PERSIST_FAILED = 0;
  g_MENU_SCORE_SUBMITTED = 0;
  return _open_menu("nameentry", -1);
}


void
NameEntryExit(void)
{
  _close_menu();
}


void
NameEntryUpdate(void)
{
  if(_update_persist_error())
    return;

  if((gGame.padPressed & MENU_BACK) != 0)
    {
      g_MENU_HISCORE_HOLD = MENU_SCORE_EDIT_HOLD_UNITS;
      GameSuppressPadUntilRelease();
      gGame.state = GS_HISCORES;
      return;
    }

  _edit_name(g_MENU_INITIALS, &g_MENU_INITIAL_POSITION, SAVE_NAME_LEN);
  if((gGame.padPressed & MENU_CONFIRM) != 0)
    {
      g_MENU_SCORE_BACKUP = gSave.hiscores[g_MENU_SCORE_EPISODE];
      SaveSubmitScore(g_MENU_SCORE_EPISODE, g_MENU_SCORE, g_MENU_INITIALS);
      g_MENU_SCORE_SUBMITTED = 1;
      g_MENU_HISCORE_HOLD = MENU_SCORE_EDIT_HOLD_UNITS;
      _persist_menu(GS_HISCORES);
      return;
    }

  _draw_highscores();
}


static
Err
_enter_pages(const char *prefix_, int quitting_)
{
  g_PAGE_QUITTING = quitting_;
  return SceneEnter(prefix_);
}


static
void
_update_pages(void)
{
  SceneUpdate();
  if((g_PAGE_QUITTING != 0) && (gGame.state == GS_MENU))
    gGame.quit = 1;
}


Err
InstructMenuEnter(void)
{
  return _enter_pages("Jazz/instr", 0);
}


void
InstructMenuExit(void)
{
  SceneExit();
}


void
InstructMenuUpdate(void)
{
  _update_pages();
}


Err
OrderMenuEnter(void)
{
  return _enter_pages("Jazz/order", 0);
}


void
OrderMenuExit(void)
{
  SceneExit();
}


void
OrderMenuUpdate(void)
{
  _update_pages();
}


Err
QuitMenuEnter(void)
{
  return _enter_pages("Jazz/quit", 1);
}


void
QuitMenuExit(void)
{
  SceneExit();
}


void
QuitMenuUpdate(void)
{
  _update_pages();
}


static
u32
_planet_random(u32 limit_)
{
  g_PLANET_RANDOM = ((g_PLANET_RANDOM * 22695477U) + 1U);
  return ((g_PLANET_RANDOM >> 16) % limit_);
}


/* SHL AX,8 discards the original high byte. Select the big-endian
   projection lane for this signed coordinate once, not on every tick. */
static s32
_planet_column(int coordinate_, int axis_)
{
  int byte = coordinate_ & 255;
  int negative = (byte >= 128);
  int magnitude = negative ? (256 - byte) : byte;
  return magnitude * (PLANET_DEPTH_RESET + 1) * 4 + axis_ + negative;
}


static
void
_init_star(int star_)
{
  int side = _planet_random(5);
  int x = (32 + _planet_random(250));
  int y = (32 + _planet_random(250));
  int depth = (150 + _planet_random(250));

  assert((star_ >= 0) && (star_ < PLANET_STARS));
  if((side == 0) || (side == 2))
    x = -x;
  if(side >= 2)
    y = -y;
  g_PLANET_STAR_X[star_] = _planet_column(x, 0);
  g_PLANET_STAR_Y[star_] = _planet_column(y, 2);
  g_PLANET_STAR_Z[star_] = depth;
  g_PLANET_TAIL_Z[star_] = depth;
}


extern int menu_stars_tick_armv3(s32 *x, s32 *history, const u32 *table,
                                u8 *index, int count, int tail_history_bytes);
extern void menu_stars_rgb_armv3(s32 *x, s32 *history, const u32 *table,
                                u8 *index, int count, int tail_history_bytes,
                                const u32 *colors);

static
void
_update_stars(void)
{
  if(!g_PLANET_RGB_LIVE)
    {
      g_PLANET_RGB_NEEDED |= menu_stars_tick_armv3(g_PLANET_STAR_X,
        g_PLANET_HEAD_HISTORY + g_PLANET_HISTORY_PHASE, g_PLANET_PROJECTIONS,
        g_PLANET_INDICES, g_PLANET_STAR_COUNT,
        g_PLANET_HISTORY_PHASE == PLANET_HISTORY_MASK ? -28 : 4);
    }
  else
    menu_stars_rgb_armv3(g_PLANET_STAR_X,
      g_PLANET_HEAD_HISTORY + g_PLANET_HISTORY_PHASE, g_PLANET_PROJECTIONS,
      g_PLANET_INDICES, g_PLANET_STAR_COUNT,
      g_PLANET_HISTORY_PHASE == PLANET_HISTORY_MASK ? -28 : 4,
      g_PLANET_RENDER_COLORS);
  g_PLANET_HISTORY_PHASE = ((g_PLANET_HISTORY_PHASE + 1U) & PLANET_HISTORY_MASK);
}


static
void
_prepare_planet_tables(void)
{
  u32 depth;
  u32 coordinate;
  u32 *row;
  u32 whole, step, carry, quotient, minus_x, plus_y, minus_y;

  g_PLANET_PROJECTIONS = (u32 *)(g_PLANET_INDICES + PLANET_RASTER_BYTES);
  g_PLANET_RENDER_COLORS = (u32 *)((u8 *)g_PLANET_PROJECTIONS + PLANET_PROJECTION_BYTES);
  // ARM60 has no halfword load/store; keep hot star state word-aligned.
  g_PLANET_STAR_X = (s32 *)((u8 *)g_PLANET_RENDER_COLORS + PLANET_COLOR_BYTES);
  g_PLANET_STAR_Y = (g_PLANET_STAR_X + PLANET_STARS);
  g_PLANET_STAR_Z = (g_PLANET_STAR_Y + PLANET_STARS);
  g_PLANET_TAIL_Z = (g_PLANET_STAR_Z + PLANET_STARS);
  g_PLANET_HEAD_HISTORY = (g_PLANET_TAIL_Z + PLANET_STARS);
  /* Temporarily reuse the not-yet-loaded color words. Each coordinate's
     four lanes are X+, X-, Y+, Y-. 255 means rejected for that lane;
     X+ stores distance from 160, the remaining lanes store screen coords. */
  for(quotient = 0; quotient <= 157; quotient++)
    {
      minus_x = 160 - quotient;
      plus_y = quotient <= 97 ? 100 + quotient : 255;
      minus_y = quotient <= 98 ? 100 - quotient : 255;
      g_PLANET_RENDER_COLORS[quotient] =
        ((quotient <= 156 ? quotient : 255U) << 24) |
        (minus_x << 16) | (plus_y << 8) | minus_y;
    }
  for(depth = 1; depth <= PLANET_DEPTH_RESET; depth++)
    {
      row = g_PLANET_PROJECTIONS + depth;
      whole = 256U / depth;
      step = 256U - whole * depth;
      quotient = carry = 0;
      for(coordinate = 0; coordinate < PLANET_COORDINATE_COUNT; coordinate++)
        {
          row[coordinate * (PLANET_DEPTH_RESET + 1U)] =
            quotient <= 157 ? g_PLANET_RENDER_COLORS[quotient] : 0xffffffffU;
          quotient += whole;
          carry += step;
          if(carry >= depth)
            {
              carry -= depth;
              quotient++;
            }
        }
    }
  for(coordinate = 0; coordinate < 256U; coordinate++)
    g_PLANET_RENDER_COLORS[coordinate] = (u32)g_PLANET_PALETTE[coordinate];
}


static
void
_init_planet_raster(void)
{
  u32 pixel;

  g_PLANET_INDICES = (u8 *)LevelBorrowAtlasStorage(PLANET_SCRATCH_BYTES);
  g_PLANET_PIXELS = (u16 *)(g_PLANET_INDICES + PLANET_INDEX_BYTES);
  g_PLANET_PALETTE = (const u16 *)(g_PLANET_OWNER + 32);
  _prepare_planet_tables();
  memset(g_PLANET_INDICES, PLANET_BACKGROUND_INDEX, PLANET_INDEX_BYTES);
  g_PLANET_RGB_LIVE = g_PLANET_RGB_NEEDED = 0;
  for(pixel = 0; pixel < 32; pixel++)
    g_PLANET_WHITE[pixel] = 0x7fff;
  if(InitCel(&g_PLANET_INDEX_CEL, GAME_SCREEN_W, GAME_SCREEN_H,
             8, CREATECEL_CODED) != (GAME_SCREEN_W * GAME_SCREEN_H))
    game_asset_panic("planet raster", "coded8 CEL geometry");
  g_PLANET_INDEX_CEL.ccb_SourcePtr = (CelData *)g_PLANET_INDICES;
  g_PLANET_INDEX_CEL.ccb_PLUTPtr = (void *)(g_PLANET_PALETTE + 224);
  g_PLANET_INDEX_CEL.ccb_PIXC = PIXC_OPAQUE;
  g_PLANET_INDEX_CEL.ccb_Flags |= (CCB_BGND | CCB_NOBLK | CCB_LDPLUT | CCB_LAST);
  _position_cel(&g_PLANET_INDEX_CEL, 0, 0);
  if(InitCel(&g_PLANET_RASTER_CEL,
             GAME_SCREEN_W,
             GAME_SCREEN_H,
             16,
             CREATECEL_UNCODED) != ((GAME_SCREEN_W * GAME_SCREEN_H) * 2))
    game_asset_panic("planet raster", "uncoded16 CEL geometry");
  g_PLANET_RASTER_CEL.ccb_SourcePtr = (CelData *)g_PLANET_PIXELS;
  g_PLANET_RASTER_CEL.ccb_Flags |= (CCB_BGND | CCB_NOBLK | CCB_LAST);
  _position_cel(&g_PLANET_RASTER_CEL, 0, 0);
}


static
void
_draw_scaled_planet(CCB *cel_, int width_, int height_, int center_y_)
{
  if((width_ < 2) || (height_ < 2))
    return;
  _position_cel(cel_, (160 - (width_ / 2)), (center_y_ - (height_ / 2)));
  cel_->ccb_HDX = ((width_ << 20) / cel_->ccb_Width);
  cel_->ccb_VDY = ((height_ << 16) / cel_->ccb_Height);
  _menu_draw_cels(cel_, "scaled planet CEL draw");
}


void
PlanetSetWorld(int world_)
{
  g_PLANET_WORLD = world_;
}


Err
PlanetEnter(void)
{
  static const int WORLDS[EPISODE_COUNT] =
    {
      0, 3, 6, 9, 12, 15, 30, 33, 36, 50
    };
  char path[40];
  u32 offset;
  u32 length;
  u32 next_offset = PLANET_HEADER_BYTES;
  int index;

  if(g_PLANET_WORLD < 0)
    g_PLANET_WORLD = WORLDS[g_MENU_EPISODE];
  sprintf(path, "Jazz/planet%03d.bin", g_PLANET_WORLD);
  assert((PLANET_SCRATCH_BYTES + PLANET_OWNER_BYTES) <= (512U * 1024U));
  g_PLANET_OWNER = LevelBorrowAtlasTailStorage(PLANET_OWNER_BYTES);
  {
    s32 loaded = 0;

    if(LoadFileHere(path, &loaded, g_PLANET_OWNER, PLANET_OWNER_BYTES) == NULL)
      game_asset_panic(path, "planet owner read");
    g_PLANET_BYTES = (u32)loaded;
  }
  if((g_PLANET_BYTES < PLANET_HEADER_BYTES) ||
     (memcmp(g_PLANET_OWNER, "PLN2", 4) != 0) ||
     (_read_word(g_PLANET_OWNER + 4) != 3))
    game_asset_panic(path, "planet bundle header");
  for(index = 0; index < 3; index++)
    {
      offset = _read_word(g_PLANET_OWNER + 8 + (index * 8));
      length = _read_word(g_PLANET_OWNER + 12 + (index * 8));
      if((offset < next_offset) || ((offset & 3U) != 0) ||
         (offset > g_PLANET_BYTES) || (length == 0) ||
         (length > (g_PLANET_BYTES - offset)))
        game_asset_panic(path, "planet CEL range");
      next_offset = (offset + length);
      g_PLANET_CELS[index] = ParseCel(g_PLANET_OWNER + offset, length);
      if(g_PLANET_CELS[index] == NULL)
        game_asset_panic(path, "planet CEL parse");
    }

  _init_planet_raster();
  for(index = 0; index < PLANET_STARS; index++)
    _init_star(index);
  g_PLANET_HISTORY_PHASE = 0;
  g_PLANET_COUNTER = -140;
  g_PLANET_WIDTH = 2;
  g_PLANET_ZOOM = 0;
  g_PLANET_TEXT_SCALE = 2;
  g_PLANET_TEXT_Y = 120;
  g_PLANET_STAR_COUNT = 32;
  g_PLANET_FLASH = 0;
  g_PLANET_LAST_USECS = GameTimeUsec();
  g_PLANET_CLOCK_CARRY = 0;
  return 0;
}


void
PlanetExit(void)
{
  int index;

  g_PLANET_RASTER_CEL.ccb_SourcePtr = NULL;
  g_PLANET_INDEX_CEL.ccb_SourcePtr = NULL;
  g_PLANET_INDEX_CEL.ccb_PLUTPtr = NULL;
  g_PLANET_INDICES = NULL;
  g_PLANET_PIXELS = NULL;
  g_PLANET_PALETTE = NULL;
  g_PLANET_PROJECTIONS = NULL;
  g_PLANET_RENDER_COLORS = NULL;
  g_PLANET_HEAD_HISTORY = NULL;
  g_PLANET_STAR_X = NULL;
  g_PLANET_STAR_Y = NULL;
  g_PLANET_STAR_Z = NULL;
  g_PLANET_TAIL_Z = NULL;
  for(index = 0; index < 3; index++)
    g_PLANET_CELS[index] = NULL;
  // The planet bundle is an atlas-tail borrow, not an SDK allocation.
  g_PLANET_OWNER = NULL;
  g_PLANET_BYTES = 0;
}


void
PlanetUpdate(void)
{
  int scale;
  int width;
  u32 pixel;
  u32 ticks = _native_ticks(&g_PLANET_LAST_USECS, &g_PLANET_CLOCK_CARRY);

  if(g_PLANET_FLASH)
    {
      gGame.state = GS_LEVEL;
      return;
    }
  if((gGame.padPressed & (MENU_CONFIRM | MENU_BACK)) != 0)
    g_PLANET_WIDTH = 201;

  while((ticks > 0) && (g_PLANET_WIDTH <= 200))
    {
      ticks--;
      if(g_PLANET_STAR_COUNT < PLANET_ACTIVE_STARS_MAX)
        g_PLANET_STAR_COUNT++;
      if(g_PLANET_COUNTER <= 350)
        _update_stars();
      if((g_PLANET_COUNTER > -20) && (g_PLANET_COUNTER <= 350))
        {
          if(g_PLANET_TEXT_SCALE < 64)
            g_PLANET_TEXT_SCALE++;
          if(g_PLANET_TEXT_Y < 187)
            g_PLANET_TEXT_Y++;
          if((g_PLANET_COUNTER > 0) && (g_PLANET_WIDTH < 64))
            g_PLANET_WIDTH++;
        }

      if(g_PLANET_COUNTER > 350)
        {
          g_PLANET_ZOOM++;
          g_PLANET_WIDTH += g_PLANET_ZOOM;
        }

      g_PLANET_COUNTER++;
    }

  if(g_PLANET_WIDTH > 200)
    {
      g_PLANET_INDEX_CEL.ccb_PLUTPtr = g_PLANET_WHITE;
      _menu_draw_cels(&g_PLANET_INDEX_CEL, "planet flash CEL draw");
      g_PLANET_FLASH = 1;
      return;
    }

  // All missed native ticks mutate sparse source pixels; submit the raster once.
  // Opaque BGND/NOBLK replaces the previous menu and every rotating framebuffer.
  if(g_PLANET_RGB_NEEDED && !g_PLANET_RGB_LIVE)
    {
      for(pixel = 0; pixel < (GAME_SCREEN_W * GAME_SCREEN_H); pixel++)
        g_PLANET_PIXELS[pixel] = (u16)g_PLANET_RENDER_COLORS[g_PLANET_INDICES[pixel]];
      g_PLANET_RGB_LIVE = 1;
    }
  _menu_draw_cels(g_PLANET_RGB_LIVE ? &g_PLANET_RASTER_CEL : &g_PLANET_INDEX_CEL,
                  "planet CEL draw");
  if((g_PLANET_COUNTER > -20) && (g_PLANET_COUNTER <= 350))
    {
      scale = g_PLANET_TEXT_SCALE;
      width = ((g_PLANET_CELS[1]->ccb_Width * scale) / 64);
      _draw_scaled_planet(g_PLANET_CELS[1], width, ((22 * scale) / 64),
                          (75 - scale));
      width = ((g_PLANET_CELS[2]->ccb_Width * scale) / 64);
      _draw_scaled_planet(g_PLANET_CELS[2], width, ((22 * scale) / 64),
                          g_PLANET_TEXT_Y);
    }
  if(g_PLANET_COUNTER > 0)
    _draw_scaled_planet(g_PLANET_CELS[0], g_PLANET_WIDTH,
                        ((g_PLANET_WIDTH * 51) / 64), 100);

}
