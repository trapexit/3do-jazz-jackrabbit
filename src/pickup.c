/*
 * Copyright (c) 2026. 3DO port of Jazz Jackrabbit (DOS).
 *
 * Level pickups (JJ1 "events"): the EVN1 type table from the level blob plus pickup
 * instances spawned from grid event bytes. Event animations come from
 * the converter's evanims.bin (EAN2); their frame sprite indices
 * address the combined MAINCHAR+SPRITES slot space in the resident SBK2 bank
 * emitted by tools/jz_convert.py convert_eventsprites().
 */

#include "pickup.h"

#include "audio.h"
#include "boss.h"
#include "debug.h"
#include "game.h"
#include "menu.h"
#include "native_actor.h"
#include "player.h"

#include "blockfile.h"
#include "mem.h"

#include "assert.h"
#include "stdio.h"
#include "stdlib.h"
#include "string.h"

#define MAX_EVENT_TYPES     128
enum
  {
    EVENT_SCORE_SCALE = 10,
    EVENT_CULL_MARGIN_PX = (TILE_SIZE * 4),
    EVENT_QUARTER_PIXELS = 4,
    EVENT_NATIVE_MAX_COORDINATE = 2047,
    EVENT_CONTACT_REPEAT_TICKS = 32,
    EVENT_CONTACT_PAN_RIGHT = 20,
    EVENT_CONTACT_PAN_LEFT = 60,
    EVENT_CONTACT_SAMPLE_X_QUARTERS = 3,
    EVENT_CONTACT_SAMPLE_Y_PX = 19,
    EVENT_VGA_RING_BEGIN = 0x0ad4,
    EVENT_VGA_RING_END = 0x4590,
    EVENT_VGA_RING_BYTES = 0x3abc,
    EVENT_VGA_ROW_BYTES = 0x54,
    EVENT_BANK_SLOTS = 256,
    EVENT_FRAME_CACHE_SLOTS = 256,
    EVENT_BANK_HEADER_BYTES = (8 + (EVENT_BANK_SLOTS * 8)),
    EVENT_BANK_LIMIT_BYTES = (336 * 1024),
    // C stdio uses ANSI origins, not Portfolio StreamSeekOrigin (1/2/3).
    EVENT_STDIO_BEGIN = 0,
    EVENT_STDIO_END = 2,
    EVENT_NATIVE_HIT_FLASH = 4,
    EVENT_BLOCK_ANIMATION = 128,
    EVENT_BLOCK_SPRITE = 254,
    EVENT_SENTINEL_SPRITE = 255,
    EVENT_BLOCK_WIDTH_QUARTERS = 8,
    EVENT_BLOCK_HEIGHT = 32,
    EVENT_COLLISION_LINK_LIMIT = 9,
    EVENT_OVERLAP_PROJECTILE = 0,
    EVENT_OVERLAP_CONTACT = 1,
    EVENT_OVERLAP_HOSTILE = 2,
    EVENT_NATIVE_ANIMATIONS = 128,
    EVENT_NATIVE_ANIMATION_BYTES = 64,
    EVENT_NATIVE_ANIMATION_FRAMES = 19,
    EVENT_ANIMATION_MOVEMENT_FIELD = 5,
    EVENT_ANIMATION_LENGTH_FIELD = 6,
    EVENT_ANIMATION_SPRITE_FIELD = 7,
    EVENT_EAN_BYTES = 9494,
    // The block-file read is sector-rounded; keep one aligned tail slot.
    EVENT_EAN_OWNER_BYTES = 10240,
    EVENT_BRIDGE_OWNERS = 4,
    EVENT_BRIDGE_PIECES = 32,
    EVENT_BRIDGE_QUARTER_TURN = 256,
    EVENT_BRIDGE_HALF_TURN = 512,
    EVENT_BRIDGE_PLAYER_WIDTH_QUARTERS = 8,
    EVENT_BRIDGE_FOOT_OFFSET_PX = 1
  };



#define EVENT_MOD_DIAMOND 37

typedef struct {
    u16 animL;
    u16 animR;
    u8 movement;
    u8 strength;
    u8 modifier;
    u8 points;
    s8 magnitude;         /* EVN1 offset 6, signed */
    u8 difficulty;
    // EVM3 retains native multi-state, cadence, render flags and byte27 seed.
    s8 multiA;            /* signed: spring height, tube direction */
    s8 multiB;            /* signed: path index et al. */
    u8 pieceSize;
    u8 pieces;
    u8 angle;
    u8 speedDiv;          // Raw native cadence byte, including zero.
    u8 bullet;
    u8 bulletPeriod;
    u8 allowance;         // Native template byte1; zero is unlimited.
    u8 renderFlags;       // Native loader normalizes any reflection byte to bit7.
    u8 finishL;
    u8 finishR;
    u8 shootL;
    u8 shootR;
    u8 sound;
    u8 stateSeed;         // Native byte27: path cursor or movement31 Y phase.
    u16 animSpeed;
} EventTypeRec;


/* PTHS movement paths: pointers into the level blob, one record per
 * path.  Steps pack (i8 dy, i8 dx) with dx stored divided by 4 --
 * consumers multiply dx by 4. */
#define MAX_EVENT_PATHS     16

typedef struct {
    const u8 *steps;
    u16 count;
} EventPathRec;

static EventPathRec sPaths[MAX_EVENT_PATHS];
static int sPathCount;

static EventTypeRec sTypes[MAX_EVENT_TYPES];
static int sTypeCount;
/* Chosen difficulty (MenuChosenDifficulty: Easy=0 Normal=1 Hard=2
 * Turbo=3), latched at EventInit. */
static int sSpawnDifficulty;

// Original special flags additionally select Easy, Normal, and Hard/Turbo.
static int EventAllowed(int t)
{
    if (t <= 0 || t >= sTypeCount)
        return 0;

    return LevelDifficultyAllows(sTypes[t].difficulty);
}



typedef struct EventRender
{
  Item bitmap;
  s32 cam_x;
  s32 cam_y;
  IndexedCelList list;
  u32 role;
  u32 queue_flags;
} EventRender;

// A traversal visits at most48 slots. Capture only the settled painter inputs:
// a later allocation may reuse a retired slot before presentation consumes it.
typedef struct EventSubmission
  {
    u16 x;
    u16 y;
    u16 home_x;
    u16 home_y;
    u16 type;
    u16 animation;
    u16 sprite;
    u16 angle;
    u8 frame;
    u8 fine_x;
    u8 flags;
    u8 flash;
    u8 cursor;
    u8 movement;
    u8 bridge;
    u8 active;
    u8 pieces;
    u8 head_only;
  } EventSubmission;

static NativeActor g_EVENT_ACTORS[MAX_EVENT_CHILDREN];
static EventSubmission g_EVENT_SUBMISSIONS[MAX_EVENT_CHILDREN];
static u8 g_EVENT_BLOCK_OWNERS[16];
// Original78e0 has one observable predicate: nonzero. Boss state retains kind2.
static u8 g_EVENT_CELL_ACTIVE[(LEVEL_LW * LEVEL_LH) / 8];
static u8 g_EVENT_RENDER_FLASH[MAX_EVENT_CHILDREN];
static u32 g_EVENT_PROJECTILE_TICK;
static int g_EVENT_BIRD_TARGET;


// Ordinary raw4 instances replace record[20] with their physical slot.
// Capture their authored template separately; guardians own their own type.
static u8 g_EVENT_TEMPLATE_TYPE[MAX_EVENT_CHILDREN];
static int g_EVENT_GRID_COUNT;
static int g_EVENT_HAS_NATIVE_PAINTER;
static u8 g_EVENT_CHILD_OWNER[MAX_EVENT_CHILDREN];
static u16 g_EVENT_CHILD_INDEX[MAX_EVENT_CHILDREN];
static u32 g_EVENT_NATIVE_ACTIVE_COUNT;
static u16 g_EVENT_NATIVE_CELL[MAX_EVENT_CHILDREN];
static s32 g_EVENT_SCAN_COLUMN;
static s32 g_EVENT_SCAN_ROW;
static u32 g_EVENT_NATIVE_TICK;
static u32 g_EVENT_NATIVE_STEPS;
static u32 g_EVENT_CONTACT_START_TICK;
static s32 g_EVENT_CAMERA_DELTA_X;
static s32 g_EVENT_CAMERA_DELTA_Y;
static u16 g_EVENT_KILLS;
static u16 g_EVENT_ITEMS;
static u16 g_EVENT_GEMS;
static u32 g_EVENT_CONTACT_LAST_TICK;
static int g_EVENT_CONTACT_ACTIVE;
static int g_EVENT_CONTACT_PLAYED;
static s32 g_EVENT_CAMERA_X;
static s32 g_EVENT_CAMERA_Y;
static s32 g_EVENT_VGA_RING;
// Source e200 is process-owned: boot1, carried through full WORLD reloads.
static int g_EVENT_NATIVE_HALF = 1;
static int g_EVENT_RIDER_INDEX = -1;
static int g_EVENT_RIDER_EDGE;
static s32 g_EVENT_CARRY_DX;
static s32 g_EVENT_CARRY_DY;
static int sCollected;
static int sDiamondTaken;      /* the modifier-37 Diamond secret-exit token */
// Original initialized DS:1484 survives scene/death resets; modifier30 replaces it.
static u16 g_EVENT_TNT_ANIMATION = 121;


static u8 *sAnimBlob;
static u32 sAnimBlobSize;
static u8 *sAnimRaw;
// Native safety fix: initialize the entire extra AINF record before the source's
// six writes. Original GetMem left the other58 bytes undefined; this is not an
// oracle claim that those original heap bytes were zero.128 is never normalized.
static const u8 g_NATIVE_ANIMATION_TAIL[EVENT_NATIVE_ANIMATION_BYTES] =
  {
    0, 0, 0, 0, 0, 0, 1, 254, 0, 254
  };
static u16 g_EVENT_SPRITE_LIMIT;
static const u8 *sSpriteOffsets;
static const u8 *g_EVENT_SPRITE_HEIGHTS;
static u16 sSpriteOffsetCount;
static u8 *g_EVENT_BANK;
static u32 g_EVENT_BANK_BYTES;
static IndexedCelBank g_EVENT_INDEXED_BANK;

typedef struct EventMemberCacheEntry
  {
    IndexedCelMember member;
    u32 key;
  } EventMemberCacheEntry;

typedef struct EventFrameCacheEntry
  {
    EventFrameRef value;
    u32 key;
  } EventFrameCacheEntry;

typedef struct EventContactArea
  {
    Rect bounds;
    int valid;
  } EventContactArea;

enum { EVENT_MEMBER_CACHE_SLOTS = 8 };
static EventMemberCacheEntry g_EVENT_MEMBER_CACHE[EVENT_MEMBER_CACHE_SLOTS];

static EventFrameCacheEntry g_EVENT_FRAME_CACHE[EVENT_FRAME_CACHE_SLOTS];
static u8 g_EVENT_WIDTH_VALUES[EVENT_BANK_SLOTS];


// Native8:0134..0154 searches four owners and aliases the occupied fourth.
// All six authored bridge cells remain in JLV, not six live owner records.
typedef struct EventBridge
  {
    s16 y[EVENT_BRIDGE_PIECES];
    s16 limit[EVENT_BRIDGE_PIECES];
    u16 sprite;
    u8 last;
    u8 pressed;
    u8 height;
    u8 owner;
  } EventBridge;

static EventBridge g_EVENT_BRIDGES[EVENT_BRIDGE_OWNERS];
static s16 g_EVENT_BRIDGE_DRAW_Y[MAX_EVENT_CHILDREN][EVENT_BRIDGE_PIECES];
static int g_EVENT_BRIDGE_COUNT;
static int g_EVENT_BRIDGE_SUPPORT;


static int _is_event_near_view(s32 x_, s32 y_, s32 cam_x_, s32 cam_y_);
static void _native_scan_grid(int initial_);
static void _step_native_slots(s32 px_, s32 py_);
static void _native_release(int slot_, int permanent_);
static int _native_child_active(int slot_);
static int _native_init_bridge(int slot_);

static u16 ReadU16(const u8 *p)
{
    return (u16)(((u16)p[0] << 8) | p[1]);
}


/* DOS scoring multiplies the event's raw point value by 10
 * (OpenJazz JJ1LevelPlayer::takeEvent: addScore(points * 10)); the
 * hiscore table's scale assumes it. */
void EventAddScore(int points)
{
    sCollected += (points * EVENT_SCORE_SCALE);
}

int EventScore(void)
{
    return sCollected;
}

/* The Diamond secret-exit token: taken this level, cleared on read. */
int EventDiamondTaken(void)
{
    int taken = sDiamondTaken;

    sDiamondTaken = 0;
    return taken;
}


static
void
_clear_event_bank(void)
{
  // Detach all borrowed views before the startup reservation or its tail is reused.
  // Generation survives detach so the next bind identifies a new scene lifetime.
  g_EVENT_INDEXED_BANK.bytes = NULL;
  g_EVENT_INDEXED_BANK.size = 0U;
  g_EVENT_INDEXED_BANK.members = 0U;
  g_EVENT_INDEXED_BANK.cache_owner = IndexedCel_NO_CACHE_OWNER;
  g_EVENT_BANK_BYTES = 0U;
}

void
EventShutdown(void)
{
  BossShutdown();
  _clear_event_bank();
  memset(g_EVENT_MEMBER_CACHE, 0, sizeof(g_EVENT_MEMBER_CACHE));
  // The animation table is a sprite-bank tail borrow, not SDK storage.
  sAnimBlob = NULL;

  sAnimRaw = NULL;
  g_EVENT_SPRITE_LIMIT = 0;
  sTypeCount = 0;
  sPathCount = 0;
  sCollected = 0;
  sDiamondTaken = 0;
  g_EVENT_GRID_COUNT = 0;
  g_EVENT_HAS_NATIVE_PAINTER = 0;
  g_EVENT_NATIVE_ACTIVE_COUNT = 0;
  memset(g_EVENT_CHILD_OWNER, 0, sizeof(g_EVENT_CHILD_OWNER));
  memset(g_EVENT_CHILD_INDEX, 0, sizeof(g_EVENT_CHILD_INDEX));
  memset(g_EVENT_CELL_ACTIVE, 0, sizeof(g_EVENT_CELL_ACTIVE));
  memset(g_EVENT_NATIVE_CELL, 0, sizeof(g_EVENT_NATIVE_CELL));
  memset(g_EVENT_ACTORS, 0, sizeof(g_EVENT_ACTORS));
  memset(g_EVENT_SUBMISSIONS, 0, sizeof(g_EVENT_SUBMISSIONS));
  memset(g_EVENT_BLOCK_OWNERS, 0, sizeof(g_EVENT_BLOCK_OWNERS));
  memset(g_EVENT_BRIDGES, 0, sizeof(g_EVENT_BRIDGES));
  memset(g_EVENT_TEMPLATE_TYPE, 0, sizeof(g_EVENT_TEMPLATE_TYPE));
  // DD3c is slot-owned visual state. Original constructors do not clear it.
  g_EVENT_PROJECTILE_TICK = ~0U;
  g_EVENT_NATIVE_STEPS = 0;
  g_EVENT_CAMERA_DELTA_X = 0;
  g_EVENT_CAMERA_DELTA_Y = 0;
  g_EVENT_KILLS = 0;
  g_EVENT_ITEMS = 0;
  g_EVENT_GEMS = 0;
  g_EVENT_CONTACT_START_TICK = 0;
  g_EVENT_CONTACT_LAST_TICK = 0;
  g_EVENT_CONTACT_ACTIVE = 0;
  g_EVENT_CONTACT_PLAYED = 0;
  g_EVENT_CAMERA_X = 0;
  g_EVENT_CAMERA_Y = 0;
  g_EVENT_VGA_RING = EVENT_VGA_RING_BEGIN;
  g_EVENT_RIDER_INDEX = -1;
  g_EVENT_RIDER_EDGE = 0;
  g_EVENT_CARRY_DX = 0;
  g_EVENT_CARRY_DY = 0;
  g_EVENT_BRIDGE_COUNT = 0;
  g_EVENT_BRIDGE_SUPPORT = 0;
  memset(g_EVENT_FRAME_CACHE, 0, sizeof(g_EVENT_FRAME_CACHE));
  memset(g_EVENT_WIDTH_VALUES, 0, sizeof(g_EVENT_WIDTH_VALUES));
  sSpriteOffsets = NULL;
  g_EVENT_SPRITE_HEIGHTS = NULL;
  sSpriteOffsetCount = 0;
}

// 1:1ee2..1f9e: a spring without a picture still collides as the invisible
// block. Only the empty frames of spring animations change.
static
void
_event_solidify_hidden_springs(void)
{
  u8 *record;
  int type;
  int side;
  int frame;
  u16 animation;

  for(type = 1; type < 127; type++)
    {
      if((sTypes[type].movement != 26) || (sTypes[type].modifier != 29))
        continue;
      for(side = 0; side < 2; side++)
        {
          animation = ((side == 0) ? sTypes[type].animL : sTypes[type].animR);
          if(animation >= EVENT_NATIVE_ANIMATIONS)
            continue;
          record = (sAnimRaw + (animation * EVENT_NATIVE_ANIMATION_BYTES) +
                    EVENT_ANIMATION_SPRITE_FIELD);
          for(frame = 0; frame < EVENT_NATIVE_ANIMATION_FRAMES; frame++)
            if(record[frame] > g_EVENT_SPRITE_LIMIT)
              record[frame] = EVENT_BLOCK_SPRITE;
        }
    }
}


static
int
LoadAnimTable(void)
{
  const u8 *p;
  const u8 *end;
  u8 *record;
  int animation;
  int frame;

  sAnimBlob = (u8 *)EventBorrowSpriteTailStorage(EVENT_EAN_OWNER_BYTES);
  {
    s32 loaded = 0;

    if(LoadFileHere(gLevel.eventAnimPath, &loaded, sAnimBlob,
                    EVENT_EAN_OWNER_BYTES) == NULL)
      return -1;
    sAnimBlobSize = (u32)loaded;
  }
  p = sAnimBlob;
  end = (p + sAnimBlobSize);
  if((sAnimBlobSize != EVENT_EAN_BYTES) || (memcmp(p, "EAN2", 4) != 0) ||
     (ReadU16(p + 6) != EVENT_NATIVE_ANIMATIONS))
    return -1;
  // Header word4 is the original SPRITES comparison limit, not highest-present.
  g_EVENT_SPRITE_LIMIT = ReadU16(p + 4);
  sAnimRaw = (sAnimBlob + 8);
  p = (sAnimRaw + (EVENT_NATIVE_ANIMATIONS * EVENT_NATIVE_ANIMATION_BYTES));
  if((memcmp(p, "SINF", 4) != 0) || (ReadU16(p + 4) != EVENT_BANK_SLOTS))
    return -1;
  sSpriteOffsets = (p + 6);
  sSpriteOffsetCount = EVENT_BANK_SLOTS;
  p += (6 + (EVENT_BANK_SLOTS * 4));
  if(((end - p) != (8 + EVENT_BANK_SLOTS)) || (memcmp(p, "SHGT", 4) != 0) ||
     (ReadU16(p + 4) != EVENT_BANK_SLOTS) || (ReadU16(p + 6) != 0))
    return -1;
  g_EVENT_SPRITE_HEIGHTS = (p + 8);
  for(animation = 0; animation < EVENT_NATIVE_ANIMATIONS; animation++)
    {
      record = (sAnimRaw + (animation * EVENT_NATIVE_ANIMATION_BYTES));
      // Original1:1e3b/1e4b/1e5b. Keep field5's signed byte uses intact.
      if(record[EVENT_ANIMATION_MOVEMENT_FIELD] == 0)
        record[EVENT_ANIMATION_MOVEMENT_FIELD] = 31;
      if(record[EVENT_ANIMATION_LENGTH_FIELD] > EVENT_NATIVE_ANIMATION_FRAMES)
        record[EVENT_ANIMATION_LENGTH_FIELD] = EVENT_NATIVE_ANIMATION_FRAMES;
      if(record[2] > 127)
        record[2] = 0;
      for(frame = 0; frame < EVENT_NATIVE_ANIMATION_FRAMES; frame++)
        if(record[(EVENT_ANIMATION_SPRITE_FIELD + frame)] > g_EVENT_SPRITE_LIMIT)
          record[(EVENT_ANIMATION_SPRITE_FIELD + frame)] = EVENT_SENTINEL_SPRITE;
    }
  _event_solidify_hidden_springs();

  // Sprite validation and byte-wrapped SINF additions are query-normalized by
  // EventRawAnimFrame over ALL19 slots (original1:1ed3), never a second time.
  return 0;
}

static
void
_event_bank_panic(const char *stage_, u32 slot_)
{
  kprintf("event bank %s: %s slot=%lu\n",
          (gLevel.eventSpriteDir != NULL) ? gLevel.eventSpriteDir : "(startup)",
          stage_,
          slot_);
  for(;;)
    {
    }
}


void
EventReserveSprites(void)
{
  assert(g_EVENT_BANK == NULL);
  // Reserve before audio/menu allocations can fragment either memory pool.
  g_EVENT_BANK = (u8 *)AllocMem(EVENT_BANK_LIMIT_BYTES, MEMTYPE_VRAM);
  if(g_EVENT_BANK == NULL)
    _event_bank_panic("resident VRAM reservation", 0);
}


void *
EventBorrowSpriteStorage(u32 bytes_)
{
  if((g_EVENT_BANK == NULL) || (g_EVENT_BANK_BYTES != 0) ||
     (g_EVENT_INDEXED_BANK.bytes != NULL) || (bytes_ == 0) ||
     (bytes_ > EVENT_BANK_LIMIT_BYTES))
    _event_bank_panic("exclusive scene owner extent", 0);
  return g_EVENT_BANK;
}


void *
EventBorrowSpriteTailStorage(u32 bytes_)
{
  u32 offset;

  assert(bytes_ > 0U);
  if((g_EVENT_BANK == NULL) || (g_EVENT_BANK_BYTES == 0U) || (bytes_ == 0U))
    _event_bank_panic("scene sprite tail owner", 0U);
  offset = ((g_EVENT_BANK_BYTES + 3U) & ~3U);
  if((offset > EVENT_BANK_LIMIT_BYTES) || (bytes_ > (EVENT_BANK_LIMIT_BYTES - offset)))
    _event_bank_panic("scene sprite tail extent", 0U);
  return (g_EVENT_BANK + offset);
}


void *
EventBorrowForegroundTail(u32 bytes_)
{
  u32 used = indexed_cel_orb_end(&g_EVENT_INDEXED_BANK);
  u32 start;

  assert((bytes_ != 0U) && ((bytes_ & 3U) == 0U));
  if((g_EVENT_INDEXED_BANK.bytes == NULL) || (g_EVENT_INDEXED_BANK.bytes != g_EVENT_BANK) ||
     (g_EVENT_INDEXED_BANK.size != g_EVENT_BANK_BYTES) || (bytes_ > EVENT_BANK_LIMIT_BYTES))
    return NULL;
  start = (EVENT_BANK_LIMIT_BYTES - bytes_);
  if((used <= (((g_EVENT_BANK_BYTES + 3U) & ~3U) + EVENT_EAN_OWNER_BYTES)) || (used > start))
    return NULL;
  return (g_EVENT_BANK + start);
}


static
void
_event_bind_bank(void)
{
  IndexedCelMember member;
  IndexedCelStatus status;
  u32 slot;
  int present;

  // Keep the full sector-rounded animation owner before the mask table.
  u32 orb_at = (((g_EVENT_BANK_BYTES + 3U) & ~3U) + EVENT_EAN_OWNER_BYTES);

  status = indexed_cel_bind_event(&g_EVENT_INDEXED_BANK, g_EVENT_BANK, g_EVENT_BANK_BYTES,
                                  EVENT_BANK_LIMIT_BYTES, orb_at);
  if(status != IndexedCelStatus_OK)
    _event_bank_panic("indexed bank bind", 0U);

  if(g_EVENT_INDEXED_BANK.cache_owner >= EVENT_BANK_SLOTS)
    _event_bank_panic("native sprite cache owner", g_EVENT_INDEXED_BANK.cache_owner);
  status = indexed_cel_member(&g_EVENT_INDEXED_BANK,
                              &member,
                              g_EVENT_INDEXED_BANK.cache_owner);
  if((status != IndexedCelStatus_OK) ||
     ((member.flags & IndexedCel_MEMBER_MASKED) == 0U))
    _event_bank_panic("native sprite cache storage", g_EVENT_INDEXED_BANK.cache_owner);

  for(slot = 0U; slot < EVENT_BANK_SLOTS; slot++)
    {
      status = indexed_cel_member(&g_EVENT_INDEXED_BANK, &member, slot);
      present = ((gLevel.spritePresent[(slot >> 3)] & (1U << (slot & 7U))) != 0U);
      if((present && (status != IndexedCelStatus_OK)) ||
         (!present && (status != IndexedCelStatus_ABSENT)))
        _event_bank_panic("presence metadata", slot);
      g_EVENT_WIDTH_VALUES[slot] = present ? (u8)(member.width / EVENT_QUARTER_PIXELS) : 0U;
    }
}


static
void
_event_load_bank(void)
{
  char path[64];
  FILE *file;
  long bytes;
  assert(g_EVENT_BANK != NULL);

  sprintf(path, "%s/sprites.bin", gLevel.eventSpriteDir);
  file = fopen(path, "rb");
  if(file == NULL)
    _event_bank_panic("open", 0);
  if(fseek(file, 0, EVENT_STDIO_END) != 0)
    _event_bank_panic("size seek", 0);
  bytes = ftell(file);
  if((bytes < EVENT_BANK_HEADER_BYTES) || (bytes > EVENT_BANK_LIMIT_BYTES))
    _event_bank_panic("size", 0);
  g_EVENT_BANK_BYTES = (u32)bytes;
  if((fseek(file, 0, EVENT_STDIO_BEGIN) != 0) ||
     (fread(g_EVENT_BANK, 1, g_EVENT_BANK_BYTES, file) != g_EVENT_BANK_BYTES))
    _event_bank_panic("read", 0);
  if(fclose(file) != 0)
    _event_bank_panic("close", 0);
  _event_bind_bank();
}


static
__inline
u8
_event_sprite_width(u8 sprite_)
{
  // Original installs sprite254's synthetic header independently of decoded art.
  return (sprite_ == EVENT_BLOCK_SPRITE) ? EVENT_BLOCK_WIDTH_QUARTERS :
                                           g_EVENT_WIDTH_VALUES[sprite_];
}

// The synthetic tail is a logical header, never part of the serialized table.
static
__inline
const
u8 *
_event_animation_header(u16 animation_, int allow_block_)
{
  if((animation_ >= EVENT_NATIVE_ANIMATIONS) || (sAnimRaw == NULL))
    return ((allow_block_ && (animation_ == EVENT_BLOCK_ANIMATION)) ?
             g_NATIVE_ANIMATION_TAIL : NULL);
  return (sAnimRaw + (animation_ * EVENT_NATIVE_ANIMATION_BYTES));
}


static
__inline
int
_event_animation_length(const u8 *info_)
{
  return (info_ == NULL) ? 0 : info_[EVENT_ANIMATION_LENGTH_FIELD];
}


// Only called on overflow with positive length. One step usually wraps once.
static
__inline
u8
_wrap_event_frame(u8 frame_, int length_)
{
  u32 length = (u32)length_;
  u32 remaining = ((u32)frame_ - length);

  return (u8)((remaining < length) ? remaining : (remaining % length));
}


static
__inline
int
_is_event_sprite_in_limit(u8 sprite_)
{
  return (sprite_ <= g_EVENT_SPRITE_LIMIT);
}


static
__inline
u8
_normalize_event_sprite(u8 sprite_)
{
  // Loading leaves254 only where a spring uses the invisible block.
  return ((_is_event_sprite_in_limit(sprite_) || (sprite_ == EVENT_BLOCK_SPRITE)) ?
          sprite_ : EVENT_SENTINEL_SPRITE);
}


const
u8 *
EventAnimInfo(u16 animation_)
{
  return _event_animation_header(animation_, 0);
}


int
EventAnimLength(u16 animation_)
{
  return _event_animation_length(_event_animation_header(animation_, 1));
}


int
EventAnimShoot(u16 anim, u32 phase, s32 *x, s32 *y)
{
  const u8 *info;
  EventFrameRef frame;
  int length;

  info = EventAnimInfo(anim);
  length = EventAnimLength(anim);
  if((info == NULL) || (length == 0)
     || !EventAnimFrame(anim, (u8)(phase % length), &frame))
    return 0;
  *x = (((s8)info[0] + frame.ox) * 4);
  *y = ((s8)info[1] + frame.oy);
  return 1;
}


int
EventAnimOffset(u16 anim)
{
  const u8 *info;

  info = EventAnimInfo(anim);
  return (info == NULL) ? 0 : (s8)info[EVENT_ANIMATION_MOVEMENT_FIELD];
}


int
EventSpriteOffset(u16 sprite, s32 *x, s32 *y)
{
  const u8 *p;

  if((sprite >= sSpriteOffsetCount) || (sSpriteOffsets == NULL)
     || (gLevel.spritePresent == NULL)
     || !(gLevel.spritePresent[sprite >> 3] & (1 << (sprite & 7))))
    return 0;
  p = (sSpriteOffsets + (sprite * 4));
  *x = ReadU16(p);
  *y = ReadU16(p + 2);
  return 1;
}


u32
EventSpriteHeight(u16 sprite_)
{
  //1:1deb installs the loaded synthetic sprite header globally, not just ANIM128.
  if(sprite_ == 254U)
    return 32;
  if((sprite_ >= EVENT_BANK_SLOTS) || (g_EVENT_SPRITE_HEIGHTS == NULL))
    return 0;
  return g_EVENT_SPRITE_HEIGHTS[sprite_];
}


int
EventNativeFrameRect(u16 animation_, u8 frame_, Rect *out_)
{
  EventFrameRef frame;
  s32 width;

  if(animation_ == EVENT_BLOCK_ANIMATION)
    {
      out_->rect_XLeft = 0;
      out_->rect_XRight = EVENT_BLOCK_WIDTH_QUARTERS;
      out_->rect_YTop = 0;
      out_->rect_YBottom = EVENT_BLOCK_HEIGHT;
      return 1;
    }
  if(!EventAnimFrame(animation_, frame_, &frame) || (frame.sprite == EVENT_SENTINEL_SPRITE))
    return 0;
  width = _event_sprite_width((u8)frame.sprite);
  out_->rect_XLeft = frame.ox;
  out_->rect_YTop = frame.oy;
  out_->rect_XRight = (out_->rect_XLeft + width);
  out_->rect_YBottom = (out_->rect_YTop + EventSpriteHeight(frame.sprite));
  return 1;
}




// Read the logical loaded AINF image, including aliases into the next record.
// Normalize the physical field being read, not the caller's apparent frame.
static
int
_native_animation_byte(u32 offset_, u8 *out_)
{
  const u8 *record;
  const u8 *sprite_offset;
  u32 field;
  u32 frame;
  u8 sprite;
  u8 value;

  if(sAnimRaw == NULL)
    return 0;
  if(offset_ >= (EVENT_NATIVE_ANIMATIONS * EVENT_NATIVE_ANIMATION_BYTES))
    {
      offset_ -= (EVENT_NATIVE_ANIMATIONS * EVENT_NATIVE_ANIMATION_BYTES);
      if(offset_ >= EVENT_NATIVE_ANIMATION_BYTES)
        return 0;
      *out_ = g_NATIVE_ANIMATION_TAIL[offset_];
      return 1;
    }
  record = (sAnimRaw + (offset_ & ~(EVENT_NATIVE_ANIMATION_BYTES - 1U)));
  field = (offset_ & (EVENT_NATIVE_ANIMATION_BYTES - 1U));
  value = record[field];
  if((field >= EVENT_ANIMATION_SPRITE_FIELD) && (field < 26U))
    value = _normalize_event_sprite(value);
  else if(field >= 26U)
    {
      frame = (field < 45U) ? (field - 26U) : (field - 45U);
      sprite = record[(EVENT_ANIMATION_SPRITE_FIELD + frame)];
      if(_is_event_sprite_in_limit(sprite))
        {
          sprite_offset = (sSpriteOffsets + (sprite * 4U));
          if(field < 45U)
            value = (u8)(value + (ReadU16(sprite_offset) / EVENT_QUARTER_PIXELS));
          else
            value = (u8)(value + ReadU16(sprite_offset + 2));
        }
    }
  *out_ = value;
  return 1;
}


int
EventNativeRawFrameRect(u16 animation_, u8 frame_, Rect *out_)
{
  u32 base = ((u32)animation_ * EVENT_NATIVE_ANIMATION_BYTES);
  u8 sprite;
  u8 ox;
  u8 oy;
  s32 width;
  int sprite_status;
  int x_status;
  int y_status;

  sprite_status = _native_animation_byte((base + 7U + frame_), &sprite);
  x_status = _native_animation_byte((base + 26U + frame_), &ox);
  y_status = _native_animation_byte((base + 45U + frame_), &oy);
  if(!sprite_status || !x_status || !y_status)
    return 0;
  width = _event_sprite_width(sprite);
  out_->rect_XLeft = (s8)ox;
  out_->rect_XRight = (out_->rect_XLeft + width);
  out_->rect_YTop = (s8)oy;
  out_->rect_YBottom = (out_->rect_YTop + EventSpriteHeight(sprite));
  return 1;
}


static
int
_native_rect_overlap(const Rect *area_, const Rect *body_, int policy_)
{
  s32 left = body_->rect_XLeft;

  // Friendly4:3a93 accepts equality at the query's right edge. Hostile4:3933
  // instead insets only the player's left edge; common contact is strict.
  if(policy_ == EVENT_OVERLAP_HOSTILE)
    ++left;
  return (((policy_ == EVENT_OVERLAP_PROJECTILE) ?
             (area_->rect_XRight >= left) : (area_->rect_XRight > left)) &&
          (body_->rect_XRight > area_->rect_XLeft) &&
          (area_->rect_YBottom > body_->rect_YTop) &&
          (body_->rect_YBottom > area_->rect_YTop));
}


// Reject only when neither signed-word Y edge can wrap. Every ordinary
// frame has a signed-byte offset and an unsigned-byte height; the synthetic
// block fits the same bounds. A declined link still leads to the next link.
static
__inline
int
_can_overlap_native_row(s32 y_, const Rect *area_)
{
  enum
    {
      MIN_FRAME_TOP = -128,
      MAX_FRAME_BOTTOM = (127 + 255),
      LAST_UNWRAPPED_ORIGIN = (32767 - MAX_FRAME_BOTTOM)
    };

  return (((u32)y_ > LAST_UNWRAPPED_ORIGIN) ||
          (((y_ + MIN_FRAME_TOP) < area_->rect_YBottom) &&
           ((y_ + MAX_FRAME_BOTTOM) > area_->rect_YTop)));
}


static
int
_native_chain_overlap(u16 animation_, u8 frame_, s32 x_, s32 y_,
                      const Rect *area_, int policy_)
{
  const u8 *info;
  Rect body;
  int depth;

  for(depth = 0; depth <= EVENT_COLLISION_LINK_LIMIT; depth++)
    {
      if(_can_overlap_native_row(y_, area_) && EventNativeFrameRect(animation_, frame_, &body))
        {
          body.rect_XLeft = (s16)(u16)(x_ + body.rect_XLeft);
          body.rect_XRight = (s16)(u16)(x_ + body.rect_XRight);
          body.rect_YTop = (s16)(u16)(y_ + body.rect_YTop);
          body.rect_YBottom = (s16)(u16)(y_ + body.rect_YBottom);
          if(_native_rect_overlap(area_, &body, policy_))
            return 1;
        }

      info = EventAnimInfo(animation_);
      if((info == NULL) || (info[2] == 0) || (info[2] > EVENT_BLOCK_ANIMATION))
        break;
      x_ = (s16)(u16)(x_ + (s8)info[3]);
      y_ = (s16)(u16)(y_ + (s8)info[4]);
      animation_ = info[2];
    }

  return 0;
}


int
EventNativePlayerOverlap(s32 x_, s32 y_, u32 width_, u32 height_)
{
  u16 animation;
  u8 frame;
  s32 player_x;
  s32 player_y;
  Rect area;

  if(!player_native_current_pose(&animation, &frame, &player_x, &player_y))
    return 0;
  area.rect_XLeft = (s16)(u16)x_;
  area.rect_XRight = (s16)(u16)(x_ + width_);
  area.rect_YTop = (s16)(u16)y_;
  area.rect_YBottom = (s16)(u16)(y_ + height_);
  return _native_chain_overlap(animation, frame, player_x, player_y, &area,
                                EVENT_OVERLAP_HOSTILE);
}


static
int
_read_player_contact_area(Rect *area_)
{
  u16 player_animation;
  u8 player_frame;
  s32 player_x;
  s32 player_y;

  if(!player_native_current_pose(&player_animation, &player_frame, &player_x, &player_y) ||
     !EventNativeFrameRect(player_animation, player_frame, area_))
    return 0;
  // Original4:3b59 prepares only this primary player frame, not its links.
  area_->rect_XLeft = (s16)(u16)(player_x + area_->rect_XLeft + 1);
  area_->rect_XRight = (s16)(u16)(player_x + area_->rect_XRight - 1);
  area_->rect_YTop = (s16)(u16)(player_y + area_->rect_YTop);
  area_->rect_YBottom = (s16)(u16)(player_y + area_->rect_YBottom);
  return 1;
}


int
EventNativePlayerContact(u16 animation_, u8 frame_, s32 x_, s32 y_)
{
  Rect area;

  return (_read_player_contact_area(&area) &&
          _native_chain_overlap(animation_, frame_, x_, y_, &area, EVENT_OVERLAP_CONTACT));
}


u16
EventMiscAnim(int slot)
{
  return (((slot >= 0) && (slot < 4)) ? gLevel.miscAnim[slot] : 0);
}

// The complete authored population remains in the mutable JLV grid. It is not
// a pool of simultaneously active objects: the original admits only48 copies.
static
int
_count_grid_events(void)
{
  u32 cell;
  u32 type;
  int count = 0;

  for(cell = 0; cell < ((u32)gLevel.lw * gLevel.lh); cell++)
    {
      type = (gLevel.grid[((cell * 2U) + 1U)] & 127U);
      if((type >= 122U) || !EventAllowed((int)type))
        continue;
      ++count;
      if(sTypes[type].movement == 42)
        g_EVENT_HAS_NATIVE_PAINTER = 1;
    }

  return count;
}


void
EventResetCameraOrigin(void)
{
  LevelCameraPosition(&g_EVENT_CAMERA_X, &g_EVENT_CAMERA_Y);
}


int EventInit(const u8 *p, const u8 *end)
{
    int firstAnim;
    const u8 *evStart;
    u16 count;
    u16 mcount;
    u16 npaths;
    int i;

    EventShutdown();
    EventResetCameraOrigin();
    sSpawnDifficulty = MenuChosenDifficulty();

    /* --- EVN1 type table --- */
    if (end - p < 6 || p[0] != 'E' || p[1] != 'V' || p[2] != 'N'
        || p[3] != '1')
        return -1;
    count = ReadU16(p + 4);
    evStart = p;
    if (count > MAX_EVENT_TYPES)
        count = MAX_EVENT_TYPES;
    p += 6;
    sTypeCount = count;
    for (i = 0; i < count; i++)
        {
            sTypes[i].animL = ReadU16(p);
            sTypes[i].animR = ReadU16(p + 2);
            sTypes[i].movement = p[5];
            sTypes[i].strength = p[7];
            sTypes[i].modifier = p[8];
            sTypes[i].points = p[9];
            sTypes[i].magnitude = (s8)p[6];
            sTypes[i].difficulty = p[4];
            sTypes[i].bullet = p[10];
            sTypes[i].bulletPeriod = p[11];
            sTypes[i].allowance = p[13];
            p += 16;
        }

    // EVM3 is required: its final byte retains the original byte27 state seed.
    if(((end - p) < 6) || (memcmp(p, "EVM3", 4) != 0))
        return -1;
    mcount = ReadU16(p + 4);
    if((mcount != count) || ((end - p) < (6 + (mcount * 8))))
        return -1;
    p += 6;
    for(i = 0; i < mcount; i++)
        {
            sTypes[i].multiA = (s8)p[0];
            sTypes[i].multiB = (s8)p[1];
            sTypes[i].pieceSize = p[2];
            sTypes[i].pieces = p[3];
            sTypes[i].angle = p[4];
            sTypes[i].speedDiv = p[5];
            sTypes[i].renderFlags = (p[6] != 0) ? 128 : 0;
            sTypes[i].stateSeed = p[7];
            p += 8;
        }

    /* --- PTHS movement paths (pointers into the level blob) --- */
    sPathCount = 0;
    if (end - p >= 6 && p[0] == 'P' && p[1] == 'T' && p[2] == 'H'
        && p[3] == 'S')
        {
            npaths = ReadU16(p + 4);

            p += 6;
            if (npaths > MAX_EVENT_PATHS)
                npaths = MAX_EVENT_PATHS;
            for (i = 0; i < npaths && end - p >= 2; i++)
                {
                    u16 steps = ReadU16(p);

                    p += 2;
                    if (end - p < (s32)steps * 2)
                        break;
                    sPaths[sPathCount].steps = p;
                    sPaths[sPathCount].count = steps;
                    sPathCount++;
                    p += (s32)steps * 2;
                }
        }

    if((gLevel.eventDetails == NULL) || (gLevel.eventDetailCount != count))
        return -1;
    for(i = 0; i < count; i++)
        {
            const u8 *detail = (gLevel.eventDetails + (i * 8));

            sTypes[i].finishL = detail[0];
            sTypes[i].finishR = detail[1];
            sTypes[i].shootL = detail[2];
            sTypes[i].shootR = detail[3];
            sTypes[i].animSpeed = ReadU16(detail + 4);
            sTypes[i].sound = detail[6];
            if(sTypes[i].animSpeed == 0)
                return -1;
            if((i > 0) && (i < 127))
                {
                    // Original1:18dd..193c normalizes the immutable template
                    // before both placed and raw4 constructors copy it.
                    if((sTypes[i].magnitude == 0) && (sTypes[i].modifier != 32) &&
                       (sTypes[i].movement != 37) && (sTypes[i].movement != 38))
                        sTypes[i].magnitude = -1;
                    if((sSpawnDifficulty == 3) && (sTypes[i].modifier == 0) &&
                       ((s8)sTypes[i].strength > 0))
                        ++sTypes[i].strength;
                    if(sTypes[i].movement == 21)
                        sTypes[i].animL = sTypes[i].animR = 128;
                }
        }
    kprintf("events: %d multi types, %d path(s)\n", mcount,
            sPathCount);

    _event_load_bank();
    firstAnim = LoadAnimTable();
    if (firstAnim < 0)
        {
            kprintf("no event anim table\n");
            return -1;
        }
    BossInit(evStart, end);
    g_EVENT_GRID_COUNT = _count_grid_events();
    kprintf("events: %d authored, %d native slots\n",
            g_EVENT_GRID_COUNT,
            MAX_EVENT_CHILDREN);
    // The cold caller admits once, at its final post-relocation camera.
    // Original5:6a6a consumes the incoming RNG stream before5:6aa8 resets it.
    return 0;
}


void
EventResetNativeAdmission(void)
{
  assert(g_EVENT_NATIVE_ACTIVE_COUNT == 0U);
  _native_scan_grid(1);
  native_actor_random_reset(0);
  // Original5:6a6a admission and6aa8 RNG reset precede6ac1's gameplay tick0.
  g_EVENT_NATIVE_TICK = 0U;
}

void
EventClearNativeActors(void)
{
  int slot;
  u8 owner;

  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    {
      owner = g_EVENT_CHILD_OWNER[slot];
      if(owner == 0)
        continue;
      if((slot == (MAX_EVENT_CHILDREN - 1)) && ((owner == 3) || (owner == 6)))
        continue;
      _native_release(slot, 0);
      if(slot == (MAX_EVENT_CHILDREN - 1))
        g_EVENT_CHILD_OWNER[slot] = owner;
    }

  // Original8:3d20 clears47 bytes, not48; cleanup above still visits every slot.
  // Block/bridge backing state and support/count history are not cold-reset here.
  BossClearNativeActors();
  memset(g_EVENT_CELL_ACTIVE, 0, sizeof(g_EVENT_CELL_ACTIVE));
}


void
EventResetNativeCounters(void)
{
  g_EVENT_KILLS = 0;
  g_EVENT_ITEMS = 0;
  g_EVENT_GEMS = 0;
  sDiamondTaken = 0;
}


void
EventAdmitNativeWindow(void)
{
  _native_scan_grid(1);
}


u16
EventNativeKills(void)
{
  return g_EVENT_KILLS;
}


u16
EventNativeItems(void)
{
  return g_EVENT_ITEMS;
}


void
EventAddNativeKill(void)
{
  ++g_EVENT_KILLS;
}

u16
EventNativeTntAnimation(void)
{
  return g_EVENT_TNT_ANIMATION;
}


u8
EventNativeVisualFlash(u32 slot_)
{
  assert(slot_ < MAX_EVENT_CHILDREN);
  return g_EVENT_RENDER_FLASH[slot_];
}


void
EventNativeWoundFlash(u32 slot_)
{
  assert(slot_ < MAX_EVENT_CHILDREN);
  g_EVENT_RENDER_FLASH[slot_] = EVENT_NATIVE_HIT_FLASH;
}


u32
EventNativeAllowance(u32 definition_)
{
  assert(definition_ < (u32)sTypeCount);
  return sTypes[definition_].allowance;
}




// Slot flags, source-cell activation and permanent low7-bit grid tombstones are
// different native owners. Re-admission reconstructs every copied byte.
static
int
_native_child_active(int slot_)
{
  return (g_EVENT_CHILD_OWNER[slot_] != 0);
}


static
int
_native_free_slot(void)
{
  int slot;

  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    {
      if(!_native_child_active(slot))
        return slot;
    }

  return -1;
}


int
EventRegisterBossChild(void)
{
  int slot = _native_free_slot();

  if(slot < 0)
    return 0;
  g_EVENT_CHILD_OWNER[slot] = 3;
  g_EVENT_CHILD_INDEX[slot] = (u16)slot;
  g_EVENT_NATIVE_CELL[slot] = 0xffffU;
  return (slot + 1);
}


static
void
_native_definition(NativeActor *actor_, u32 type_)
{
  EventTypeRec *type = &sTypes[type_];
  u8 *record = actor_->record;

  // Indexes are the original serialized32-byte record offsets.
  memset(record, 0, sizeof(actor_->record));
  record[0] = type->difficulty;
  record[1] = type->allowance;
  record[2] = type->renderFlags;
  record[4] = type->movement;
  record[5] = (u8)type->animL;
  record[6] = (u8)type->animR;
  record[8] = (u8)type->magnitude;
  record[9] = (u8)type->strength;
  record[10] = type->modifier;
  record[11] = type->points;
  record[12] = type->bullet;
  record[13] = type->bulletPeriod;
  record[15] = type->speedDiv;
  record[17] = (u8)(type->animSpeed - 1);
  record[20] = (u8)type_;
  record[21] = type->sound;
  record[22] = (u8)type->multiA;
  record[23] = (u8)type->multiB;
  record[24] = type->pieceSize;
  record[25] = type->pieces;
  record[26] = type->angle;
  record[27] = type->stateSeed;
  record[28] = type->finishL;
  record[29] = type->finishR;
  record[30] = type->shootL;
  record[31] = type->shootR;
}


int
EventReadNative(u32 slot_, NativeActor *out_)
{
  if((slot_ >= MAX_EVENT_CHILDREN) || (out_ == NULL) ||
     ((g_EVENT_CHILD_OWNER[slot_] != 1) && (g_EVENT_CHILD_OWNER[slot_] != 4)))
    return 0;
  *out_ = g_EVENT_ACTORS[slot_];
  return 1;
}


static
void
_native_pose(int slot_, u32 type_, s32 x_, s32 raw_y_, s32 facing_, int dynamic_)
{
  NativeActor *actor = &g_EVENT_ACTORS[slot_];
  u8 *record = actor->record;

  actor->home_x = (u16)(x_ / EVENT_QUARTER_PIXELS);
  actor->home_y = (u16)raw_y_;
  actor->x = actor->home_x;
  actor->y = (u16)(raw_y_ + TILE_SIZE - EventAnimOffset(record[5]));
  actor->cell_x = (u8)(actor->home_x / (TILE_SIZE / EVENT_QUARTER_PIXELS));
  actor->cell_y = (u8)(actor->home_y / TILE_SIZE);
  if(dynamic_)
    {
      record[8] = (u8)facing_;
      record[20] = (u8)slot_;
    }
  else if((record[4] != 21) && (record[4] != 28))
    record[7] = (u8)native_actor_random(31);

  g_EVENT_CHILD_OWNER[slot_] = dynamic_ ? 1 : 4;
  g_EVENT_CHILD_INDEX[slot_] = (u16)slot_;
  g_EVENT_TEMPLATE_TYPE[slot_] = (u8)type_;
}

static
void
_native_start(int slot_, u32 type_, s32 x_, s32 raw_y_, s32 facing_, int dynamic_)
{
  _native_definition(&g_EVENT_ACTORS[slot_], type_);
  _native_pose(slot_, type_, x_, raw_y_, facing_, dynamic_);
}


static
int
_native_cell_active(u32 cell_)
{
  return ((g_EVENT_CELL_ACTIVE[cell_ >> 3] & (1U << (cell_ & 7U))) != 0);
}


static
void
_native_cell_claim(u32 cell_, int active_)
{
  u8 mask = (u8)(1U << (cell_ & 7U));

  if(active_)
    g_EVENT_CELL_ACTIVE[cell_ >> 3] |= mask;
  else
    g_EVENT_CELL_ACTIVE[cell_ >> 3] &= (u8)~mask;
}



static
int
_native_grid_owner(u32 cell_, int slot_)
{
  int result;
  int cache;
  NativeActor *actor;
  u32 type = (gLevel.grid[(cell_ * 2U) + 1U] & 127U);
  s32 x = ((s32)(cell_ % gLevel.lw) * TILE_SIZE);
  s32 y = ((s32)(cell_ / gLevel.lw) * TILE_SIZE);

  result = BossAdmitNative(cell_, (u32)slot_);
  if(result != 0)
    {
      if(result < 0)
        return 0;
      g_EVENT_CHILD_OWNER[slot_] = 6;
      g_EVENT_CHILD_INDEX[slot_] = (u16)(result - 1);
      return 1;
    }

  actor = &g_EVENT_ACTORS[slot_];
  _native_definition(actor, type);
  if(actor->record[4] == 21)
    {
      for(cache = 0; cache < 16; cache++)
        {
          if(g_EVENT_BLOCK_OWNERS[cache] == 0)
            break;
        }

      if(cache == 16)
        {
          g_EVENT_CHILD_OWNER[slot_] = 4;
          g_EVENT_CHILD_INDEX[slot_] = (u16)slot_;
          g_EVENT_TEMPLATE_TYPE[slot_] = (u8)type;
          // Native5:4822..483a uses the exhausted cache index, not slot_.
          if((g_EVENT_CHILD_OWNER[16] == 3) || (g_EVENT_CHILD_OWNER[16] == 6))
            BossReleaseNative(g_EVENT_CHILD_INDEX[16]);
          g_EVENT_CHILD_OWNER[16] = 0;
          return 0;
        }

      g_EVENT_BLOCK_OWNERS[cache] = 1;
      _native_pose(slot_, type, x, y, 0, 0);
      actor->y = actor->home_y;
      actor->record[5] = 128;
      actor->record[6] = 128;
      actor->record[26] = gLevel.grid[cell_ * 2U];
      actor->record[27] = (u8)cache;
      LevelNativeCacheBlock((u32)cache, actor->record[26]);
      LevelNativeReplaceBlockTile(cell_, (u8)(240 + cache));
    }
  else
    {
      _native_pose(slot_, type, x, y, 0, 0);
      if(actor->record[4] == 28)
        _native_init_bridge(slot_);
    }
  return 1;
}


// Original5:4682 admission, including decorative/healthless templates.
static
void
_native_admit_cell(s32 column_, s32 row_)
{
  u32 cell;
  u32 type;
  u32 movement;
  int slot;

  if((column_ < 0) || (row_ < 0) || (column_ >= gLevel.lw) || (row_ >= gLevel.lh))
    return;
  cell = (u32)((row_ * gLevel.lw) + column_);
  type = (gLevel.grid[((cell * 2U) + 1U)] & 127U);
  if((type == 0) || (type >= 122U) || !EventAllowed((int)type))
    return;
  movement = sTypes[type].movement;
  if((movement == 25) || (movement == 37) || (movement == 38) ||
     (movement == 40) || (movement == 45))
    return;
  if(_native_cell_active(cell))
    return;
  slot = _native_free_slot();
  if(slot < 0)
    return;
  _native_cell_claim(cell, 1);
  if(!_native_grid_owner(cell, slot))
    {
      _native_cell_claim(cell, 0);
      return;
    }
  g_EVENT_NATIVE_CELL[slot] = (u16)cell;
}


static
void
_native_scan_column(s32 column_, s32 camera_row_)
{
  s32 row;

  for(row = (camera_row_ - 2); row <= (camera_row_ + 8); row++)
    _native_admit_cell(column_, row);
}


static
void
_native_scan_grid(int initial_)
{
  s32 camera_x;
  s32 camera_y;
  s32 column;
  s32 row;
  s32 x;

  LevelCameraPosition(&camera_x, &camera_y);
  column = (camera_x / TILE_SIZE);
  row = (camera_y / TILE_SIZE);
  if(initial_)
    {
      for(x = (column - 4); x <= (column + 12); x++)
        _native_scan_column(x, row);
    }
  else
    {
      if(column != g_EVENT_SCAN_COLUMN)
        {
          if(g_EVENT_CAMERA_DELTA_X < 0)
            _native_scan_column((column - 4), row);
          else if(g_EVENT_CAMERA_DELTA_X > 0)
            _native_scan_column((column + 12), row);
        }

      if((row != g_EVENT_SCAN_ROW) && (g_EVENT_CAMERA_DELTA_Y != 0))
        {
          for(x = (column - 4); x <= (column + 12); x++)
            _native_admit_cell(x, (row + ((g_EVENT_CAMERA_DELTA_Y < 0) ? -2 : 8)));
        }
    }

  g_EVENT_SCAN_COLUMN = column;
  g_EVENT_SCAN_ROW = row;
}


int
EventSpawnTemplate(u32 type_, s32 x_, s32 raw_y_, s32 facing_)
{
  int slot;
  int result;
  EventTypeRec *type;

  if((type_ == 0) || (type_ >= 122U) || (type_ >= (u32)sTypeCount))
    return 0;
  slot = _native_free_slot();
  if(slot < 0)
    return 0;
  type = &sTypes[type_];
  if((type->modifier == 8) || (type->movement == 47))
    {
      result = BossSpawnTemplate((u32)slot, type_, x_, raw_y_, facing_);
      if(result == 0)
        return 0;
      g_EVENT_CHILD_OWNER[slot] = 3;
      g_EVENT_CHILD_INDEX[slot] = (u16)(result - 1);
      g_EVENT_NATIVE_CELL[slot] = 0xffffU;
    }
  else
    {
      _native_start(slot, type_, x_, raw_y_, facing_, 1);
      g_EVENT_NATIVE_CELL[slot] = (u16)(((raw_y_ / TILE_SIZE) * gLevel.lw) +
          ((x_ / EVENT_QUARTER_PIXELS) / (TILE_SIZE / EVENT_QUARTER_PIXELS)));
    }

  return 1;
}


// Original8:63bf..6c5c: range policy consumes native words, not render pixels.
static
void
_native_retire_window(Rect *window_, u32 modifier_)
{
  static const s16 bounds[6][4] =
    {
      {320, 400, 320, 512},
      {160, 240, 192, 384},
      {80, 160, 160, 320},
      {48, 128, 128, 288},
      {32, 104, 96, 288},
      {120, 200, 192, 384}
    };
  s16 count = (s16)(u16)g_EVENT_NATIVE_ACTIVE_COUNT;
  u32 tier = 0;
  s32 camera_x;
  s32 camera_y;
  s32 right;
  s32 bottom;

  assert(window_ != NULL);
  if(modifier_ == 6U)
    tier = 5;
  else if(count > 30)
    tier = 4;
  else if(count > 20)
    tier = 3;
  else if(count > 10)
    tier = 2;
  else if(count > 5)
    tier = 1;
  LevelCameraPosition(&camera_x, &camera_y);
  camera_x = ((u16)camera_x >> 2);
  camera_y = (s16)(u16)camera_y;
  right = (camera_x + bounds[tier][1]);
  bottom = (s16)(u16)(camera_y + bounds[tier][3]);

  // The world ceiling excludes any coordinate whose left/top addition
  // could wrap. Right never wraps unsigned; bottom still wraps signed.
  window_->rect_XLeft = (camera_x - bounds[tier][0]);
  window_->rect_YTop = (camera_y - bounds[tier][2]);
  window_->rect_XRight = (right < EVENT_NATIVE_MAX_COORDINATE) ? right : EVENT_NATIVE_MAX_COORDINATE;
  window_->rect_YBottom = (bottom < EVENT_NATIVE_MAX_COORDINATE) ? bottom : EVENT_NATIVE_MAX_COORDINATE;
}


static
__inline
int
_is_outside_window(const Rect *window_, s32 xq_, s32 y_)
{
  assert(window_ != NULL);
  return ((xq_ < window_->rect_XLeft) || (xq_ > window_->rect_XRight) ||
          (y_ < window_->rect_YTop) || (y_ > window_->rect_YBottom));
}


static
int
_native_range_outside(s16 xq_, s16 y_, u32 modifier_)
{
  Rect window;

  // This bypass precedes every window and world ceiling, regardless of death.
  if((gLevel.nativeEnvironment[1] >= 3U) && (modifier_ == 8U))
    return 0;
  _native_retire_window(&window, modifier_);
  return _is_outside_window(&window, xq_, y_);
}


int
EventNativeChildOutside(s32 x_, s32 y_)
{
  return _native_range_outside((s16)(u16)(x_ / EVENT_QUARTER_PIXELS),
                               (s16)(u16)y_, 0U);
}

static
__inline
u16
_native_animation(int slot_)
{
  const u8 *record = g_EVENT_ACTORS[slot_].record;

  return record[((s8)record[8] < 0) ? 5 : 6];
}


// Original8:0134..0282: four reusable138-byte owners, including fourth alias.
static
int
_native_init_bridge(int slot_)
{
  NativeActor *actor = &g_EVENT_ACTORS[slot_];
  EventBridge *bridge;
  EventFrameRef frame;
  IndexedCelMember member;
  int last = ((int)actor->record[22] - 1);
  int owner = 0;
  int step;
  int i;

  if((last < 1) || !EventAnimFrame(actor->record[5], 0, &frame) ||
     (EventSpriteMember(frame.sprite, &member) != IndexedCelStatus_OK))
    game_asset_panic(gLevel.eventAnimPath, "native bridge geometry");
  if(last >= EVENT_BRIDGE_PIECES)
    last = (EVENT_BRIDGE_PIECES - 1);
  while((owner < (EVENT_BRIDGE_OWNERS - 1)) && g_EVENT_BRIDGES[owner].owner)
    ++owner;
  bridge = &g_EVENT_BRIDGES[owner];
  if(bridge->owner == 0)
    ++g_EVENT_BRIDGE_COUNT;
  bridge->owner = (u8)(slot_ + 1);
  bridge->sprite = frame.sprite;
  bridge->last = (u8)last;
  bridge->pressed = 0;
  bridge->height = g_EVENT_SPRITE_HEIGHTS[frame.sprite];
  actor->record[10] = 6;
  actor->record[27] = (u8)owner;
  step = (EVENT_BRIDGE_HALF_TURN / last);
  for(i = 0; i <= last; i++)
    {
      bridge->y[i] = (s16)actor->y;
      bridge->limit[i] = (s16)(actor->y +
          native_actor_wave((u16)(i * step), actor->record[23]));
    }

  // Queued per-native-slot presentation survives physical owner reuse.
  return 1;
}


static
void
_bend_native_bridge(EventBridge *bridge_, s32 base_)
{
  int i;
  int step;
  s32 depth;

  if(bridge_->pressed == 0)
    return;
  assert(bridge_->pressed <= bridge_->last);
  depth = (bridge_->y[bridge_->pressed] - base_);
  step = (EVENT_BRIDGE_QUARTER_TURN / bridge_->pressed);
  for(i = 0; i < bridge_->pressed; i++)
    bridge_->y[i] = (s16)(base_ + native_actor_wave((u16)(i * step), (u16)depth));
  step = (EVENT_BRIDGE_QUARTER_TURN / ((bridge_->last - bridge_->pressed) + 1));
  for(i = (bridge_->pressed + 1); i <= bridge_->last; i++)
    bridge_->y[i] = (s16)(base_ - native_actor_wave(
        (u16)((i - bridge_->last) * step), (u16)depth));
}


static
int
_contact_native_bridge(EventBridge *bridge_, const NativeActor *actor_,
                       s32 px_, s32 py_)
{
  s32 player_x = ((px_ - PLAYER_BODY_HALF_WIDTH) >> 2);
  s32 foot = (py_ - EVENT_BRIDGE_FOOT_OFFSET_PX);
  s32 x = actor_->x;
  int i;

  if(PlayerIsDying())
    return 0;
  for(i = 1; i <= bridge_->last; i++)
    {
      if((player_x <= x) && ((player_x + EVENT_BRIDGE_PLAYER_WIDTH_QUARTERS) > x) &&
         (foot > bridge_->y[i]) && (foot <= (bridge_->y[i] + bridge_->height)))
        {
          bridge_->pressed = (u8)i;
          bridge_->y[i]++;
          if(bridge_->y[i] > bridge_->limit[i])
            bridge_->y[i] = bridge_->limit[i];
          player_support_bridge(bridge_->y[i]);
          g_EVENT_BRIDGE_SUPPORT = 1;
          return 1;
        }

      x += actor_->record[24];
    }

  return 0;
}


static
void
_move_native_bridge(int slot_, s32 px_, s32 py_)
{
  NativeActor *actor = &g_EVENT_ACTORS[slot_];
  EventBridge *bridge = &g_EVENT_BRIDGES[actor->record[27]];
  int contact;

  if(g_EVENT_NATIVE_STEPS == 0)
    return;
  assert(g_EVENT_NATIVE_STEPS == 1);
  contact = _contact_native_bridge(bridge, actor, px_, py_);
  if(!contact && g_EVENT_NATIVE_HALF)
    {
      if(bridge->y[bridge->pressed] > actor->y)
        bridge->y[bridge->pressed]--;
      else
        bridge->pressed = 0;
    }

  _bend_native_bridge(bridge, actor->y);
}




// 5:60d9..6249: native double-buffer phase also flips at VGA camera-ring wraps.
static
int
_normalize_native_camera_ring(int vertical_, int wrapped_)
{
  assert((vertical_ == 0) || (vertical_ == 1));
  assert((wrapped_ >= 0) && (wrapped_ <= 2));
  while(g_EVENT_VGA_RING > EVENT_VGA_RING_END)
    {
      g_EVENT_VGA_RING -= EVENT_VGA_RING_BYTES;
      if((vertical_ != 0) || (wrapped_ == 0))
        wrapped_ = 1;
      else
        wrapped_ = 0;
    }

  while(g_EVENT_VGA_RING < EVENT_VGA_RING_BEGIN)
    {
      g_EVENT_VGA_RING += EVENT_VGA_RING_BYTES;
      if((vertical_ != 0) || (wrapped_ == 0))
        wrapped_ = 2;
      else
        wrapped_ = 0;
    }

  return wrapped_;
}


static
void
_step_native_camera_phase(void)
{
  s32 camera_x;
  s32 camera_y;
  int wrapped;

  if(g_EVENT_NATIVE_STEPS == 0)
    return;
  LevelCameraPosition(&camera_x, &camera_y);
  g_EVENT_CAMERA_DELTA_X = (camera_x - g_EVENT_CAMERA_X);
  g_EVENT_CAMERA_DELTA_Y = (camera_y - g_EVENT_CAMERA_Y);
  // Vertical then horizontal normalization preserves the inclusive-endpoint path.
  g_EVENT_VGA_RING += ((camera_y - g_EVENT_CAMERA_Y) * EVENT_VGA_ROW_BYTES);
  wrapped = _normalize_native_camera_ring(1, 0);
  g_EVENT_VGA_RING += ((camera_x / EVENT_QUARTER_PIXELS) -
                      (g_EVENT_CAMERA_X / EVENT_QUARTER_PIXELS));
  wrapped = _normalize_native_camera_ring(0, wrapped);
  // Source horizontal wrap can cancel a prior vertical flag; test final3658.
  if(wrapped)
    g_EVENT_NATIVE_HALF ^= 1;
  g_EVENT_CAMERA_X = camera_x;
  g_EVENT_CAMERA_Y = camera_y;
}


void
EventBeginFrame(void)
{
  g_EVENT_NATIVE_STEPS = 0;
}


u32
EventNativeSteps(void)
{
  return g_EVENT_NATIVE_STEPS;
}


int
EventNativeAccelerationGate(void)
{
  return (g_EVENT_NATIVE_HALF != 0);
}


void
EventSetNativeAccelerationGate(int half_)
{
  assert((half_ == 0) || (half_ == 1));
  g_EVENT_NATIVE_HALF = half_;
}

u32
EventNativeTick(void)
{
  return g_EVENT_NATIVE_TICK;
}


s32
EventNativeCameraDeltaX(void)
{
  return g_EVENT_CAMERA_DELTA_X;
}


int
EventNativeStopped(void)
{
  return (LevelNativeCompletionPhase() == 2);
}

int
EventNativePlayerSupported(void)
{
  return ((g_EVENT_RIDER_INDEX >= 0) || (g_EVENT_BRIDGE_SUPPORT != 0));
}


int
EventNativePlayerSupportEdge(void)
{
  return ((g_EVENT_BRIDGE_SUPPORT || (g_EVENT_RIDER_INDEX < 0)) ? 0 :
          g_EVENT_RIDER_EDGE);
}


static void
_collect_inventory(int modifier)
{
  if((modifier >= 15) && (modifier <= 17))
    player_add_weapon_ammo((modifier - 15), 15);
  else if((modifier >= 18) && (modifier <= 20))
    player_add_weapon_ammo((modifier - 18), 2);
  else if(modifier == 39)
    player_add_weapon_ammo(3, 15);
  else if(modifier == 40)
    player_add_weapon_ammo(3, 2);
  else if(modifier == 30)
    player_add_weapon_ammo(4, 1);
}


static void
_collect_player_effect(const NativeActor *actor_)
{
  switch(actor_->record[10])
    {
    case 1: player_set_invincible((u32)actor_->record[22] * 60U); break;
    case 2: PlayerHeal(player_hit_points()); break;
    case 3: PlayerFullHeal(); break;
    case 4: PlayerAddLife(); break;
    case 5: player_add_jump_boost(); break;
    case 12: player_add_rapid_fire(); break;
    case 22:
    case 23:
    case 24:
    case 25:
      player_collect_native_mode(actor_->record[10]);
      break;
    case 26: player_give_fast_feet_native((u32)actor_->record[22] * 60U); break;
    case 33: PlayerSetShield(1); break;
    case 34: player_add_bird(); break;
    case 35: player_set_flying(1); break;
    case 38: player_set_flying(0); break;
    case 36: PlayerSetShield(4); break;
    default: break;
    }
}


static
u32
_native_source_cell(const NativeActor *actor_)
{
  if((actor_->cell_x >= gLevel.lw) || (actor_->cell_y >= gLevel.lh))
    return ~0U;
  return (((u32)actor_->cell_y * gLevel.lw) + actor_->cell_x);
}


static
void
_native_tombstone(const NativeActor *actor_)
{
  u32 cell = _native_source_cell(actor_);

  if(cell != ~0U)
    gLevel.grid[((cell * 2U) + 1U)] &= 128U;
}


static
void
_native_release(int slot_, int permanent_)
{
  NativeActor *actor = &g_EVENT_ACTORS[slot_];
  u32 owner = g_EVENT_CHILD_OWNER[slot_];
  u32 cell;
  u32 index;
  EventBridge *bridge;

  if((owner == 3U) || (owner == 6U))
    {
      index = g_EVENT_CHILD_INDEX[slot_];
      cell = BossNativeSourceCell(index);
      if(cell < (LEVEL_LW * LEVEL_LH))
        {
          if(BossNativeTombstone(index))
            _native_cell_claim(cell, 1);
          else if(!permanent_)
            _native_cell_claim(cell, 0);
        }
      BossReleaseNative(index);
    }
  else
    {
      cell = _native_source_cell(actor);
      if(permanent_)
        _native_tombstone(actor);
      else if(cell != ~0U)
        _native_cell_claim(cell, 0);
      if(actor->record[4] == 21)
        {
          if(actor->record[27] < 16)
            {
              LevelNativeReleaseBlock(actor->record[27], actor->record[26]);
              g_EVENT_BLOCK_OWNERS[actor->record[27]] = 0;
            }
          if(cell != ~0U)
            LevelNativeReplaceBlockTile(cell, permanent_ ? actor->record[22] : actor->record[26]);
        }
      else if(actor->record[4] == 28)
        {
          bridge = &g_EVENT_BRIDGES[actor->record[27]];
          if(bridge->owner != 0)
            --g_EVENT_BRIDGE_COUNT;
          bridge->owner = 0;
        }
    }

  g_EVENT_CHILD_OWNER[slot_] = 0;
}


static
void
_native_collect(int slot_, s32 sound_x_)
{
  NativeActor *actor = &g_EVENT_ACTORS[slot_];
  int modifier = actor->record[10];
  u16 finish = actor->record[((s8)actor->record[8] < 0) ? 28 : 29];

  if((modifier == 31) && (gLevel.water_base >= ITOFIX(2047)))
    return;
  if(finish != 0)
    BossSpawnEffect(finish, ((s16)actor->x * EVENT_QUARTER_PIXELS), (s16)actor->y, 0);
  actor->record[9] = 157;
  _native_release(slot_, 1);
  if(modifier == 31)
    {
      sfx_play_original_world(actor->record[21], sound_x_);
      gLevel.waterTarget = ITOFIX((s16)actor->y);
    }
  else
    {
      EventAddScore(actor->record[11]);
      sfx_play_original_world(actor->record[21], sound_x_);
      _collect_inventory(modifier);
      _collect_player_effect(actor);
      if(modifier == 9)
        LevelCollectNativeTime();
      else if(modifier == 10)
        {
          s32 camera_x;
          s32 camera_y;

          LevelCameraPosition(&camera_x, &camera_y);
          LevelSetNativeCheckpointCamera(camera_x, camera_y);
          player_set_checkpoint((((s16)actor->x * EVENT_QUARTER_PIXELS) +
                                  PLAYER_BODY_HALF_WIDTH),
                                ((s16)actor->y - 8));
        }
      else if(modifier == 11)
        ++g_EVENT_ITEMS;
      else if(modifier == 14)
        g_EVENT_GEMS = (u16)(g_EVENT_GEMS + 10U);
      else if(modifier == 21)
        ++g_EVENT_GEMS;
      else if(modifier == 30)
        g_EVENT_TNT_ANIMATION = actor->record[22];
      else if(modifier == 27)
        LevelBeginNativeCompletion(((s16)actor->x * EVENT_QUARTER_PIXELS),
                                    (s16)actor->y);
      else if(modifier == 41)
        LevelBeginNativeSecret(actor->record[22], actor->record[23]);
      else if(modifier == EVENT_MOD_DIAMOND)
        {
          sDiamondTaken = 1;
          LevelFlashNative(255, 255, 0, 10);
        }
    }
}


static
void
_native_contact_effect(int slot_)
{
  const NativeActor *actor = &g_EVENT_ACTORS[slot_];
  EventFrameRef frame;
  s32 speed = (player_horizontal_speed() / FIX_SCALE);
  s32 dx;

  if(speed == 0)
    dx = -(s8)actor->record[8];
  else
    dx = ((speed / 4) + ((speed > 0) ? 1 : -1));
  if(EventAnimFrame(_native_animation(slot_), actor->record[7], &frame))
    BossSpawnContactEffect(frame.sprite, ((s16)actor->x * EVENT_QUARTER_PIXELS),
                            (s16)actor->y, (dx * EVENT_QUARTER_PIXELS));
}


static
void
_native_death_effect(int slot_, const ProjectileRect *shot_, int contact_, int ordinary_)
{
  const NativeActor *actor = &g_EVENT_ACTORS[slot_];
  u16 finish = actor->record[((s8)actor->record[8] < 0) ? 28 : 29];
  u32 animation;

  if(contact_ && ordinary_)
    {
      _native_contact_effect(slot_);
      return;
    }
  if(ordinary_ && (finish != 0))
    BossSpawnEffect(finish, ((s16)actor->x * EVENT_QUARTER_PIXELS), (s16)actor->y, 0);
  else if(shot_ != NULL)
    {
      animation = bullets_target_death_animation(actor->record[4]);
      BossSpawnEffect(animation, ((shot_->x + shot_->impact_width) * EVENT_QUARTER_PIXELS),
                        shot_->y, 0);
    }
  else
    BossSpawnEffect(g_EVENT_TNT_ANIMATION, ((s16)actor->x * EVENT_QUARTER_PIXELS),
                      (s16)actor->y, 0);
}


static
int
_native_wound(int slot_, int damage_, const ProjectileRect *shot_,
               ProjectileHit *hit_, int contact_)
{
  NativeActor *actor = &g_EVENT_ACTORS[slot_];
  u8 *record = actor->record;
  int ordinary;

  assert((damage_ > 0) && (hit_ != NULL));
  if(!_native_child_active(slot_) || ((s8)record[9] <= 0))
    return 0;
  if(!contact_ || (damage_ >= record[9]))
    g_EVENT_RENDER_FLASH[slot_] = EVENT_NATIVE_HIT_FLASH;
  hit_->movement = record[4];
  hit_->play_impact = (damage_ < record[9]);
  if(damage_ < record[9])
    {
      record[9] = (u8)(record[9] - damage_);
      if((record[4] == 21) && (record[23] != 0))
        {
          LevelNativeDamageBlock(record[27], record[23]);
          BulletsAppendNativeTile(record[23],
                                    ((s16)actor->home_x * EVENT_QUARTER_PIXELS),
                                    (s16)actor->home_y);
        }
      else if((shot_ == NULL) && !contact_)
        BossSpawnEffect(g_EVENT_TNT_ANIMATION,
                          ((s16)actor->x * EVENT_QUARTER_PIXELS), (s16)actor->y, 0);
      return 1;
    }

  hit_->play_impact = 0;
  if(!contact_ && (record[4] == 7) && (record[23] > 0))
    {
      s32 dx = 0;
      s32 dy = 1;

      if(shot_ != NULL)
        {
          dx = (shot_->dx > 0) ? 4 : -4;
          dy = 0;
        }

      BossSpawnMovingEffect(record[25], ((s16)actor->x * EVENT_QUARTER_PIXELS),
                              (s16)actor->y, dx, dy);
      --record[23];
      record[9] = sTypes[record[20]].strength;
      return 1;
    }

  ordinary = ((record[10] == 0) || (record[10] == 6) || (record[4] == 21));
  _native_death_effect(slot_, shot_, contact_, ordinary);
  sfx_play_original_world(record[21], hit_->sound_x);
  if(ordinary)
    {
      EventAddScore(record[11]);
      if(record[4] != 21)
        ++g_EVENT_KILLS;
      _native_release(slot_, 1);
      if(record[4] == 21)
        BulletsAppendNativeTile(record[22],
                                  ((s16)actor->home_x * EVENT_QUARTER_PIXELS),
                                  (s16)actor->home_y);
    }
  else
    _native_tombstone(actor);
  record[9] = 157;
  record[7] = 0;
  record[18] = 0;
  return 1;
}


int
EventProjectileHit(const ProjectileRect *shot_, int damage_, ProjectileHit *hit_)
{
  NativeActor *actor;
  Rect area;
  int slot;
  u32 owner;
  s32 x;
  s32 y;

  assert((shot_ != NULL) && (hit_ != NULL) && (damage_ > 0));
  area.rect_XLeft = (s16)(u16)shot_->x;
  area.rect_XRight = (s16)(u16)(shot_->x + shot_->width);
  area.rect_YTop = (s16)(u16)shot_->y;
  area.rect_YBottom = (s16)(u16)(shot_->y + shot_->height);
  for(slot = 0; slot < ((shot_->sprite == 0) ? 1 : MAX_EVENT_CHILDREN); slot++)
    {
      owner = g_EVENT_CHILD_OWNER[slot];
      if((owner == 3U) || (owner == 6U))
        {
          if(BossShotNative(g_EVENT_CHILD_INDEX[slot], shot_, hit_))
            {
              if(!BossNativePosition(g_EVENT_CHILD_INDEX[slot], &x, &y))
                _native_release(slot, 1);
              return 1;
            }
        }
      else if((owner == 1U) || (owner == 4U))
        {
          actor = &g_EVENT_ACTORS[slot];
          if(((s8)actor->record[9] > 0) &&
             _native_chain_overlap(_native_animation(slot), actor->record[7],
               actor->x, actor->y, &area, EVENT_OVERLAP_PROJECTILE))
            return _native_wound(slot, damage_, shot_, hit_, 0);
        }
    }

  return 0;
}


int
EventDetonate(s32 pixel_center_x_, s32 pixel_bottom_y_)
{
  static const s8 offsets[6][2] =
    {
      {0, -30},
      {-24, -10},
      {24, -10},
      {-24, 10},
      {24, 10},
      {0, 30}
    };
  ProjectileHit hit;
  int slot;
  int hits = 0;
  u32 owner;
  s32 x;
  s32 y;
  u32 seed;

  for(seed = 0; seed < 6U; seed++)
    BossSpawnEffect(g_EVENT_TNT_ANIMATION,
                      ((pixel_center_x_ - PLAYER_BODY_HALF_WIDTH) + offsets[seed][0]),
                      ((pixel_bottom_y_ - PLAYER_BODY_HEIGHT) + offsets[seed][1]),
                      128);

  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    {
      owner = g_EVENT_CHILD_OWNER[slot];
      if((owner == 3U) || (owner == 6U))
        {
          if(BossNativePosition(g_EVENT_CHILD_INDEX[slot], &x, &y))
            {
              hit.sound_x = x;
              hits += BossWoundNative(g_EVENT_CHILD_INDEX[slot], 2, &hit);
              if(!BossNativePosition(g_EVENT_CHILD_INDEX[slot], &x, &y))
                _native_release(slot, 1);
            }
        }
      else if((owner == 1U) || (owner == 4U))
        {
          hit.sound_x = ((s16)g_EVENT_ACTORS[slot].x * EVENT_QUARTER_PIXELS);
          hits += _native_wound(slot, 2, NULL, &hit, 0);
        }
    }

  LevelBeginNativeTnt();
  return hits;
}


int
EventBirdTarget(void)
{
  return g_EVENT_BIRD_TARGET;
}


void
EventBeginProjectilePass(void)
{
  int slot;

  if((g_EVENT_NATIVE_STEPS == 0) || (g_EVENT_PROJECTILE_TICK == g_EVENT_NATIVE_TICK))
    return;
  g_EVENT_PROJECTILE_TICK = g_EVENT_NATIVE_TICK;
  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    {
      if(g_EVENT_RENDER_FLASH[slot] != 0)
        --g_EVENT_RENDER_FLASH[slot];
    }
}


static
__inline
void
_native_advance_frame(u8 *record_)
{
  ++record_[18];
  if(record_[18] > record_[17])
    {
      record_[18] = 0;
      ++record_[7];
    }
}


static
void
_native_emit(int slot_, u16 animation_)
{
  const NativeActor *actor = &g_EVENT_ACTORS[slot_];
  const u8 *info = EventAnimInfo(animation_);

  if(info == NULL)
    return;
  bullets_spawn_enemy(actor->record[12],
    (((s16)actor->x + (s8)info[0]) * EVENT_QUARTER_PIXELS),
    (s16)(u16)(actor->y + (s8)info[1]), (s8)actor->record[8]);
}


static
int
_advance_native_shoot(int slot_, u16 *animation_, u8 *record_)
{
  int length;
  int penultimate;
  u16 walk;
  u16 shoot;

  ++record_[14];
  if((record_[14] < record_[13]) ||
     ((sTypes[record_[20]].allowance != 0) && (record_[1] == 0)))
    return 0;
  --record_[1];
  if(record_[14] == record_[13])
    record_[7] = 0;
  walk = _native_animation(slot_);
  shoot = record_[((s8)record_[8] < 0) ? 30 : 31];
  if(shoot == walk)
    {
      _native_emit(slot_, walk);
      record_[14] = 0;
      return 0;
    }
  if((record_[4] == 21) || (record_[4] == 28))
    return 0;
  _native_advance_frame(record_);
  length = EventAnimLength(shoot);
  if(record_[7] >= length)
    {
      record_[7] = 0;
      record_[14] = 0;
      return 0;
    }

  penultimate = (length > 1) ? (length - 2) : 0;
  if(record_[7] == penultimate)
    {
      _native_emit(slot_, shoot);
      ++record_[7];
    }
  *animation_ = shoot;
  return 1;
}


static
__inline
int
_native_shoot(int slot_, u16 *animation_)
{
  u8 *record = g_EVENT_ACTORS[slot_].record;

  if((record[13] == 0) || (record[4] == 8))
    return 0;
  return _advance_native_shoot(slot_, animation_, record);
}


static
void
_capture_native_pose(int slot_, u16 animation_, u8 fine_, u8 head_only_)
{
  const NativeActor *actor = &g_EVENT_ACTORS[slot_];
  EventSubmission *draw = &g_EVENT_SUBMISSIONS[slot_];
  EventBridge *bridge;
  s32 camera_x;
  s32 camera_y;
  u32 movement = actor->record[4];
  u32 rate = (u32)(sTypes[actor->record[20]].magnitude + 1);
  u32 angle = (actor->record[26] * EVENT_QUARTER_PIXELS);

  draw->x = actor->x;
  draw->y = actor->y;
  draw->home_x = actor->home_x;
  draw->home_y = actor->home_y;
  draw->type = g_EVENT_TEMPLATE_TYPE[slot_];
  draw->animation = animation_;
  draw->frame = actor->record[7];
  draw->fine_x = fine_;
  draw->flags = actor->record[2];
  draw->flash = g_EVENT_RENDER_FLASH[slot_];
  draw->cursor = actor->record[27];
  draw->bridge = actor->record[27];
  draw->movement = (u8)movement;
  draw->sprite = 0U;
  if(movement == 42U)
    {
      // Original8:59dd..59ec captures e42a + PRE full-camera fine X.
      LevelCameraPosition(&camera_x, &camera_y);
      draw->sprite = (u16)(gLevel.skyOrbTile + ((u32)camera_x & 3U));
    }

  if(rate != 0U)
    angle += (g_EVENT_NATIVE_TICK * rate);
  if(movement == 30U)
    angle = (u16)native_actor_wave((u16)angle, EVENT_BRIDGE_QUARTER_TURN);
  draw->angle = (u16)angle;
  draw->pieces = actor->record[23];
  draw->head_only = head_only_;
  draw->active = 1;
  if((movement == 28U) && !head_only_)
    {
      bridge = &g_EVENT_BRIDGES[draw->bridge];
      memcpy(g_EVENT_BRIDGE_DRAW_Y[slot_], bridge->y,
             sizeof(g_EVENT_BRIDGE_DRAW_Y[slot_]));
    }
}


static
__inline
void
_native_snapshot(int slot_, u16 animation_, u8 fine_)
{
  _capture_native_pose(slot_, animation_, fine_, (u8)(animation_ != _native_animation(slot_)));
}


static
int
_native_outside(const NativeActor *actor_)
{
  return _native_range_outside((s16)actor_->x, (s16)actor_->y,
                               actor_->record[10]);
}


// FILE0001 8:5bb1..5cf7: the switcher's BULT9 emits a live bouncing actor,
// not a Bullet. A side hit clears only slot occupancy, not the source grid.
static void
_move_native_bouncing_shot(int slot_, u8 gate_)
{
  NativeActor *actor = &g_EVENT_ACTORS[slot_];
  u8 *record = actor->record;
  u16 side;
  int left = ((s8)record[8] < 0);

  if(record[27] == 0)
    {
      record[27] = 1;
      record[26] = record[22] = (u8)-8;
    }
  if(gate_ && ((s8)record[22] < 8))
    ++record[22];
  actor->y = (u16)(actor->y + (s8)record[22]);
  if(!native_mask_passable((u16)(actor->x + 4), actor->y))
    {
      record[22] = ++record[26];
      record[25] = 2;
    }

  actor->x = (u16)(actor->x + (left ? -(1 + gate_) : (1 + gate_)));
  side = left ? actor->x : (u16)(actor->x + 6);
  if(!native_mask_passable(side, (u16)(actor->y - 20)))
    {
      record[24] = 2;
      g_EVENT_CHILD_OWNER[slot_] = 0;
      BossSpawnEffect(record[28], ((s16)actor->x * EVENT_QUARTER_PIXELS),
                      (s16)actor->y, 0);
    }
  if(record[24] || record[25])
    {
      LevelRollImpactShake(record[24], record[25]);
      if(record[24])
        --record[24];
      if(record[25])
        --record[25];
    }
}


// Frame normalization uses the incoming facing, even when movement turns
// the actor before submission. The block tail has a distinct header.
static
__inline
const
u8 *
_advance_native_walk(int slot_)
{
  NativeActor *actor = &g_EVENT_ACTORS[slot_];
  const u8 *info;
  int length;

  assert((slot_ >= 0) && (slot_ < MAX_EVENT_CHILDREN));
  _native_advance_frame(actor->record);
  // 8:4788..47bb: a fired spring returns to rest once its animation has played.
  if((actor->record[4] == 26) &&
     (_event_animation_length(_event_animation_header(actor->record[22], 1)) <=
      actor->record[7]))
    {
      actor->record[5] = actor->record[6];
      actor->record[7] = 1;
      actor->record[23] = 0;
    }

  info = _event_animation_header(_native_animation(slot_), 1);
  length = _event_animation_length(info);
  if(length == 0)
    {
      game_asset_panic(gLevel.eventAnimPath, "native active animation length");
      return NULL;
    }

  if(actor->record[7] >= length)
    actor->record[7] = _wrap_event_frame(actor->record[7], length);
  return info;
}


// Non-shooting movement zero turns in place. Platform carry and the two
// exceptional retirement policies stay on the general path.
static
void
_step_facing_actor(int slot_, const Rect *window_, s16 player_x_)
{
  NativeActor *actor = &g_EVENT_ACTORS[slot_];
  const u8 *info;

  assert(actor->record[4] == 0);
  ++actor->record[16];
  info = _advance_native_walk(slot_);
  if(info == NULL)
    return;
  native_actor_face_player(actor, player_x_);
  _capture_native_pose(slot_, _native_animation(slot_), 0, 0);
  if(_is_outside_window(window_, (s16)actor->x, (s16)actor->y))
    _native_release(slot_, 0);
}


static
void
_native_step(int slot_, s32 px_, s32 py_)
{
  NativeActor *actor = &g_EVENT_ACTORS[slot_];
  NativeActorStep step;
  const u8 *info;
  u16 animation;
  u16 old_x = actor->x;
  u16 old_y = actor->y;
  u8 old_fine = actor->record[28];
  u8 sprite;
  u8 movement;
  u8 ridden;
  u8 fine = 0;
  int release = 0;
  s32 camera_x;
  s32 camera_y;
  s32 player_x = ((px_ - PLAYER_BODY_HALF_WIDTH) / EVENT_QUARTER_PIXELS);

  ++actor->record[16];
  if(_native_shoot(slot_, &animation))
    {
      _native_snapshot(slot_, animation, 0);
      // Original8:45a3/4715 also retire after the shooting paint point.
      if(_native_outside(actor))
        _native_release(slot_, 0);
      return;
    }

  info = _advance_native_walk(slot_);
  if(info == NULL)
    return;

  // Rider identity is sampled before movement, which may release the rider.
  movement = actor->record[4];
  ridden = (u8)(g_EVENT_RIDER_INDEX == slot_);
  // Facing consumes only the signed player-left word. No sprite geometry or
  // camera query is needed, but the common animation and retirement still run.
  if(movement == 0)
    native_actor_face_player(actor, (s16)player_x);
  else if(movement == 28)
    _move_native_bridge(slot_, px_, py_);
  else if(movement == 50)
    _move_native_bouncing_shot(slot_, (u8)g_EVENT_NATIVE_HALF);
  else if((movement != 21) && (movement != 42))
    {
      // The loader caps length at 19. Movement needs the sprite, not SINF offsets.
      sprite = (info == g_NATIVE_ANIMATION_TAIL) ? EVENT_BLOCK_SPRITE :
               _normalize_event_sprite(info[(EVENT_ANIMATION_SPRITE_FIELD + actor->record[7])]);
      LevelCameraPosition(&camera_x, &camera_y);
      step.player_x = (s16)player_x;
      step.player_y = (s16)(py_ - PLAYER_BODY_HEIGHT);
      step.camera_x = (u16)(camera_x / EVENT_QUARTER_PIXELS);
      step.camera_y = (s16)camera_y;
      step.water_y = (s16)FIXTOI(gLevel.waterY);
      step.tick = (u16)g_EVENT_NATIVE_TICK;
      step.gate = (u8)g_EVENT_NATIVE_HALF;
      step.width = _event_sprite_width(sprite);
      step.animation_field5 = (s8)info[EVENT_ANIMATION_MOVEMENT_FIELD];
      step.player_facing = (u8)(PlayerFacingSign() > 0);
      step.native_slot = (u8)slot_;
      step.ridden = ridden;
      step.definition_magnitude = sTypes[actor->record[20]].magnitude;
      step.definition_rearm = (u8)sTypes[actor->record[20]].multiB;
      step.definition_period = sTypes[actor->record[20]].bulletPeriod;
      release = native_actor_move(actor, &step, &fine);
    }

  if(ridden && (actor->record[10] == 6))
    {
      g_EVENT_CARRY_DX =
        (s16)(u16)((((s16)(u16)(actor->x - old_x)) * EVENT_QUARTER_PIXELS) +
          (((actor->record[4] >= 29) && (actor->record[4] <= 31)) ?
            ((s32)fine - old_fine) : 0));
      g_EVENT_CARRY_DY = (s16)(u16)(actor->y - old_y);
    }
  animation = _native_animation(slot_);
  if((actor->record[4] == 53) &&
     ((s16)(u16)(actor->y + step.animation_field5 - 3) <= step.water_y))
    animation = actor->record[((s8)actor->record[8] < 0) ? 22 : 23];
  _native_snapshot(slot_, animation, fine);
  if(release || _native_outside(actor))
    _native_release(slot_, 0);
}


static
void
_step_native_slots(s32 px_, s32 py_)
{
  NativeActor *actor;
  int slot;
  int bird;
  int facing;
  s32 bird_x;
  s32 bird_y;
  s32 x;
  s32 y;
  u32 count = 0;
  u32 owner;
  u32 index;
  Rect window;

  if(g_EVENT_NATIVE_STEPS == 0)
    return;
  // Camera and previous occupancy remain fixed throughout the slot walk.
  _native_retire_window(&window, 0U);
  memset(g_EVENT_SUBMISSIONS, 0, sizeof(g_EVENT_SUBMISSIONS));
  g_EVENT_BIRD_TARGET = 0;
  bird = player_native_bird(&bird_x, &bird_y, &facing);
  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    {
      owner = g_EVENT_CHILD_OWNER[slot];
      if(owner == 0)
        continue;
      ++count;
      index = g_EVENT_CHILD_INDEX[slot];
      if((owner == 3U) || (owner == 6U))
        {
          player_body_origin(&px_, &py_);
          if(bird && BossTargetNative(index, (bird_x * EVENT_QUARTER_PIXELS), bird_y, facing))
            g_EVENT_BIRD_TARGET = 1;
          BossStepNative(index, (u32)slot, px_, py_);
          g_EVENT_SUBMISSIONS[slot].type = BossSnapshotNative(index, (u32)slot);
          g_EVENT_SUBMISSIONS[slot].flags =
            sTypes[g_EVENT_SUBMISSIONS[slot].type].renderFlags;
          g_EVENT_SUBMISSIONS[slot].active = 2;
          if(!BossNativePosition(index, &x, &y))
            _native_release(slot, 1);
          else if(_native_range_outside((s16)(u16)(x / EVENT_QUARTER_PIXELS),
                                        (s16)(u16)y,
                                        sTypes[g_EVENT_SUBMISSIONS[slot].type].modifier))
            _native_release(slot, 0);
        }
      else
        {
          actor = &g_EVENT_ACTORS[slot];
          // Earlier encounters can move the player. Movement 0 only needs
          // the separately committed native X word sampled at the call below.
          if(actor->record[4] != 0)
            player_body_origin(&px_, &py_);
          if(bird && ((actor->record[10] == 0) || (actor->record[10] == 8) ||
                      (actor->record[10] == 21)) &&
             ((s16)actor->y > (bird_y - 16)) && ((s16)actor->y < (bird_y + 48)) &&
             ((facing > 0) ? ((s16)actor->x > bird_x) : ((s16)actor->x < bird_x)))
            g_EVENT_BIRD_TARGET = 1;
          if((actor->record[4] == 0) && (actor->record[13] == 0) &&
             (actor->record[10] != 6) && (actor->record[10] != 8))
            {
              _step_facing_actor(slot, &window, (s16)player_native_quarter_x());
            }
          else
            {
              _native_step(slot,
                           (((s32)(s16)player_native_quarter_x() * EVENT_QUARTER_PIXELS) +
                            PLAYER_BODY_HALF_WIDTH),
                           py_);
            }
        }
    }

  g_EVENT_NATIVE_ACTIVE_COUNT = count;
}


u16
EventNativePageOrigin(void)
{
  return (u16)(g_EVENT_VGA_RING + (g_EVENT_NATIVE_HALF ? EVENT_VGA_RING_BYTES : 0));
}


int
EventHasNativePainter(void)
{
  return g_EVENT_HAS_NATIVE_PAINTER;
}


// 5:5f4d..5f76: e186 is native left/4; e188 is native top.
// Convert the port's center/bottom origin before applying the +3/+19 sample.
// Original SHR uses unsigned16 coordinates, including above-world wrap.
static
const EventTypeRec *
_sample_contact_type(s32 px_, s32 py_, int airborne_)
{
  u16 native_x = ((u16)(px_ - PLAYER_BODY_HALF_WIDTH) / EVENT_QUARTER_PIXELS);
  u16 sample_y = (u16)((py_ - PLAYER_BODY_HEIGHT) + EVENT_CONTACT_SAMPLE_Y_PX);
  // Unlike9:0002 masks, this direct grid read has WORD byte-offset arithmetic.
  u16 offset = (u16)((((u16)(native_x + EVENT_CONTACT_SAMPLE_X_QUARTERS) >> 3) << 7) +
                     ((sample_y >> 5) << 1));
  u32 cell = (offset >> 1);
  u32 column = (cell >> 6);
  u32 row = (cell & 63U);
  u32 index;
  const EventTypeRec *type;

  if(cell >= ((u32)gLevel.lw * gLevel.lh))
    return NULL;
  index = (gLevel.grid[((((row * gLevel.lw) + column) * 2U) + 1U)] & 127U);
  assert(index < (u32)sTypeCount);
  type = &sTypes[index];
  if((type->modifier == 32) || (type->movement == 37) || (type->movement == 38) ||
     ((type->modifier == 28) && !airborne_))
    return type;
  return NULL;
}


// 5:5fde/5ff5/602a/6041: one shared e431/e438 contact latch, not one per actor.
static
void
_play_contact_sound(const EventTypeRec *type_)
{
  if(type_ == NULL)
    {
      g_EVENT_CONTACT_ACTIVE = 0;
      return;
    }

  if(!g_EVENT_CONTACT_ACTIVE)
    {
      g_EVENT_CONTACT_START_TICK = g_EVENT_NATIVE_TICK;
      g_EVENT_CONTACT_ACTIVE = 1;
    }

  if((g_EVENT_NATIVE_TICK & (EVENT_CONTACT_REPEAT_TICKS - 1)) !=
     (g_EVENT_CONTACT_START_TICK & (EVENT_CONTACT_REPEAT_TICKS - 1)))
    return;
  // Repeated contact consumers in the same native frame cannot replay its sound.
  if(g_EVENT_CONTACT_PLAYED && (g_EVENT_CONTACT_LAST_TICK == g_EVENT_NATIVE_TICK))
    return;
  g_EVENT_CONTACT_LAST_TICK = g_EVENT_NATIVE_TICK;
  g_EVENT_CONTACT_PLAYED = 1;
  sfx_play_original_at(type_->sound,
                       ((PlayerFacingSign() > 0) ? EVENT_CONTACT_PAN_RIGHT
                                                : EVENT_CONTACT_PAN_LEFT));
}


int
EventNativePlayerEnvironment(s32 center_x_, s32 bottom_y_, int airborne_,
                             EventPlayerEnvironment *out_)
{
  const EventTypeRec *type = _sample_contact_type(center_x_, bottom_y_, airborne_);

  assert(out_ != NULL);
  _play_contact_sound(type);
  if(type == NULL)
    return 0;
  out_->dx = type->magnitude;
  out_->dy = (u8)type->multiA;
  if((u8)type->multiB == 1U)
    out_->dy = -out_->dy;
  out_->direct = type->pieceSize;
  out_->align = (((type->movement == 37) || (type->movement == 38)) &&
                (out_->dx == 0));
  return 1;
}


// 5:36dc uses the LEFT animation's raw frame, with no falling-velocity gate.
static
void
_contact_native_platform(int slot_)
{
  const NativeActor *actor = &g_EVENT_ACTORS[slot_];
  Rect bounds;
  u16 animation;
  u8 frame;
  s32 player_x;
  s32 player_y;
  s32 left;
  s32 top;
  s32 width;

  if((g_EVENT_RIDER_INDEX >= 0) || (actor->record[4] == 28) ||
     !player_native_current_pose(&animation, &frame, &player_x, &player_y) ||
     (EventNativeRawFrameRect(actor->record[5], actor->record[7], &bounds) != 1))
    return;
  left = (s16)(u16)(actor->x + bounds.rect_XLeft);
  top = (s16)(u16)(actor->y + bounds.rect_YTop);
  width = ((bounds.rect_XRight - bounds.rect_XLeft) - 2);
  if((((s16)(u16)(player_x + 6)) <= left) ||
     (((s16)(u16)(left + width)) <= player_x) ||
     (((s16)(u16)(top + 5)) <= player_y) ||
     (((s16)(u16)(player_y + 30)) <= top))
    return;
  player_support_platform(top);
  g_EVENT_RIDER_INDEX = slot_;
  g_EVENT_RIDER_EDGE = 0;
  if(player_x < left)
    g_EVENT_RIDER_EDGE = -1;
  else if((s16)(u16)(player_x + 5) > (s16)(u16)(left + width))
    g_EVENT_RIDER_EDGE = 1;
}


static
void
_contact_native_actor(int slot_, EventContactArea *player_)
{
  enum
    {
      EventContactModifier_RELEASE_ON_DEATH = 7,
      EventContactModifier_DAMAGE_ONLY = 8
    };
  NativeActor *actor = &g_EVENT_ACTORS[slot_];
  u8 *record = actor->record;
  ProjectileHit hit;
  int modifier = record[10];
  int strength;

  if(modifier == 6)
    {
      player_->valid = 0;
      _contact_native_platform(slot_);
      return;
    }

  strength = (s8)record[9];
  if(strength > 0)
    {
      if((modifier != 0) && (modifier != EventContactModifier_DAMAGE_ONLY))
        return;
    }
  else if(strength == 0)
    {
      if((modifier == EventContactModifier_RELEASE_ON_DEATH) ||
         (modifier == EventContactModifier_DAMAGE_ONLY))
        return;
    }

  // Misses cannot change the pose. Invalidate before every actionable
  // contact so that the next slot sees its effects in original order.
  if(strength >= 0)
    {
      if(!player_->valid)
        player_->valid = _read_player_contact_area(&player_->bounds);
      if(!player_->valid ||
         !_native_chain_overlap(_native_animation(slot_), record[7],
                                (s16)actor->x, (s16)actor->y,
                                &player_->bounds, EVENT_OVERLAP_CONTACT))
        return;
    }

  player_->valid = 0;
  if((modifier == 0) && (record[4] != 21) &&
     (strength > 0) && player_can_contact_attack())
    {
      hit.sound_x = ((s16)actor->x * EVENT_QUARTER_PIXELS);
      if(_native_wound(slot_, 1, NULL, &hit, 1) && ((s8)record[9] <= 0))
        player_finish_contact_attack();
      return;
    }

  if(strength > 0)
    {
      PlayerDamage(player_hit_points());
      return;
    }

  if(modifier == 13)
    {
      EventAddScore(record[11]);
      LevelBeginNativeTeleport(((u32)record[22] * TILE_SIZE),
                                ((u32)record[23] * TILE_SIZE));
      return;
    }

  if((modifier == 29) || (modifier == 43))
    {
      LevelClearNativeCameraOffsets();
      if(modifier == 29)
        record[23] = 1;
      player_spring_native(sTypes[record[20]].magnitude);
      sfx_play_original(record[21]);
      if((modifier == 29) && (record[27] == 1))
        {
          record[9] = 157;
          _native_release(slot_, 1);
        }
      return;
    }

  if(modifier == EventContactModifier_RELEASE_ON_DEATH)
    {
      _native_release(slot_, 1);
      return;
    }

  if(modifier != EventContactModifier_DAMAGE_ONLY)
    _native_collect(slot_, ((s16)actor->x * EVENT_QUARTER_PIXELS));
}


static
void
_contact_native_slots(s32 px_, s32 py_)
{
  EventContactArea player;
  int slot;
  u32 owner;
  s32 x;
  s32 y;

  player.valid = 0;
  g_EVENT_RIDER_INDEX = -1;
  g_EVENT_RIDER_EDGE = 0;
  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    {
      owner = g_EVENT_CHILD_OWNER[slot];
      if((owner == 3U) || (owner == 6U))
        {
          player.valid = 0;
          BossContactNative(g_EVENT_CHILD_INDEX[slot], px_, py_);
          // Source5:3ba7 releases the flag now, not at the next actor pass.
          // _native_release leaves this tick's already-captured draw range intact.
          if(!BossNativePosition(g_EVENT_CHILD_INDEX[slot], &x, &y))
            _native_release(slot, 1);
        }
      else if((owner == 1U) || (owner == 4U))
        _contact_native_actor(slot, &player);
    }
}


void
EventUpdate(s32 px_, s32 py_)
{
  s32 camera_x;
  s32 camera_y;

  if(GameIsPaused())
    {
      EventBeginFrame();
      return;
    }

  g_EVENT_CAMERA_DELTA_X = 0;
  g_EVENT_CAMERA_DELTA_Y = 0;
  g_EVENT_NATIVE_STEPS = 1;
  LevelCameraPosition(&camera_x, &camera_y);
  BossSetCamera(camera_x, camera_y);
  BossBeginNativeTick(g_EVENT_NATIVE_TICK, g_EVENT_NATIVE_HALF);
  g_EVENT_BRIDGE_SUPPORT = 0;
  g_EVENT_CARRY_DX = 0;
  g_EVENT_CARRY_DY = 0;
  _step_native_slots(px_, py_);
  player_resolve_native_pose();
  if((g_EVENT_CARRY_DX != 0) || (g_EVENT_CARRY_DY != 0))
    player_carry_native(g_EVENT_CARRY_DX, g_EVENT_CARRY_DY);
  // Original8cbf toggles after actors and before camera60d9.
  g_EVENT_NATIVE_HALF ^= 1;
  LevelAdvanceNativeCamera();
  player_commit_native_position();
  _step_native_camera_phase();
  g_EVENT_NATIVE_TICK = (u16)(g_EVENT_NATIVE_TICK + 1U);
  LevelApplyNativeMapHazards();
  _native_scan_grid(0);
  LevelStepNativePlayerStatus();
  if((LevelNativeCompletionPhase() < 2) && !PlayerIsDying())
    _contact_native_slots(px_, py_);
}

int
EventRawAnimFrame(u16 animation_, u8 frame_, EventFrameRef *out_)
{
  const u8 *record;
  const u8 *offset;
  u8 sprite;

  if(animation_ == EVENT_BLOCK_ANIMATION)
    {
      if(frame_ != 0)
        return 0;
      out_->sprite = EVENT_BLOCK_SPRITE;
      out_->ox = 0;
      out_->oy = 0;
      return 1;
    }
  record = EventAnimInfo(animation_);
  if((record == NULL) || (frame_ >= EVENT_NATIVE_ANIMATION_FRAMES))
    return 0;
  sprite = record[(EVENT_ANIMATION_SPRITE_FIELD + frame_)];
  out_->ox = (s8)record[(26 + frame_)];
  out_->oy = (s8)record[(45 + frame_)];
  if(!_is_event_sprite_in_limit(sprite))
    sprite = _normalize_event_sprite(sprite);
  else
    {
      offset = (sSpriteOffsets + (sprite * 4));
      out_->ox = (s8)(out_->ox + (ReadU16(offset) / EVENT_QUARTER_PIXELS));
      out_->oy = (s8)(out_->oy + ReadU16(offset + 2));
    }
  out_->sprite = sprite;
  return 1;
}


u16
EventAnimFirstSprite(u16 animation_)
{
  const u8 *record;

  if(animation_ == EVENT_BLOCK_ANIMATION)
    return EVENT_BLOCK_SPRITE;
  record = EventAnimInfo(animation_);
  if(record == NULL)
    return 0;
  return _normalize_event_sprite(record[EVENT_ANIMATION_SPRITE_FIELD]);
}


int
EventAnimFrame(u16 animation_, u8 frame_, EventFrameRef *out_)
{
  // Cache the requested frame. A hit already includes length wrapping and
  // SINF normalization for this immutable bank; zero is the unbound key.
  u32 key = ((((u32)animation_ << 8) | frame_) + 1U);
  u32 slot = ((((u32)animation_ * EVENT_NATIVE_ANIMATION_FRAMES) + frame_) &
              (EVENT_FRAME_CACHE_SLOTS - 1U));
  EventFrameCacheEntry *cached = &g_EVENT_FRAME_CACHE[slot];
  int length;

  if(cached->key != key)
    {
      length = EventAnimLength(animation_);
      if(length == 0)
        return 0;
      if(frame_ >= length)
        frame_ = _wrap_event_frame(frame_, length);
      if(!EventRawAnimFrame(animation_, frame_, &cached->value))
        return 0;
      cached->key = key;
    }

  *out_ = cached->value;
  return 1;
}

IndexedCelStatus
EventSpriteMember(u16 sprite_, IndexedCelMember *out_)
{
  u32 key = ((u32)sprite_ + 1U);
  EventMemberCacheEntry *cached = &g_EVENT_MEMBER_CACHE[(sprite_ & (EVENT_MEMBER_CACHE_SLOTS - 1U))];
  IndexedCelStatus status;

  // Only the admitted descriptor is immutable. The CEL and cache-owner
  // payload behind its original pointer is still consumed live by the painter.
  if((cached->key == key) && (out_ != NULL))
    {
      *out_ = cached->member;
      return IndexedCelStatus_OK;
    }

  status = indexed_cel_member(&g_EVENT_INDEXED_BANK, out_, sprite_);
  if(status == IndexedCelStatus_OK)
    {
      cached->member = *out_;
      cached->key = key;
    }

  return status;
}


const
IndexedCelBank *
EventSpriteBank(void)
{
  return &g_EVENT_INDEXED_BANK;
}


int EventMultiA(int t)
{
    if (t <= 0 || t >= sTypeCount)
        return 0;
    return sTypes[t].multiA;
}

int EventMultiB(int t)
{
    if (t <= 0 || t >= sTypeCount)
        return 0;
    return sTypes[t].multiB;
}

int EventPieceSize(int t)
{
    if (t <= 0 || t >= sTypeCount)
        return 0;
    return sTypes[t].pieceSize;
}

int EventPieces(int t)
{
    if (t <= 0 || t >= sTypeCount)
        return 0;
    return sTypes[t].pieces;
}

int EventAngle(int t)
{
    if (t <= 0 || t >= sTypeCount)
        return 0;
    return sTypes[t].angle;
}

const u8 *EventPath(int idx)
{
    if (idx < 0 || idx >= sPathCount)
        return NULL;
    return sPaths[idx].steps;
}

int EventPathLen(int idx)
{
    if (idx < 0 || idx >= sPathCount)
        return 0;
    return sPaths[idx].count;
}

int EventSpeedDiv(int t)
{
    if (t <= 0 || t >= sTypeCount)
        return 0;
    return sTypes[t].speedDiv;
}


// The largest staged event art is bounded by the conservative pixel margin.
static
int
_is_event_near_view(s32 x_,
                    s32 y_,
                    s32 cam_x_,
                    s32 cam_y_)
{
  s32 x = (x_ - cam_x_);
  s32 y = (y_ - cam_y_);

  return (x > -EVENT_CULL_MARGIN_PX) &&
         (x < (GAME_SCREEN_W + EVENT_CULL_MARGIN_PX)) &&
         (y > -EVENT_CULL_MARGIN_PX) &&
         (y < (GAME_VIEW_H + EVENT_CULL_MARGIN_PX));
}



static
void
_append_event_sprite(EventRender *render_, u16 sprite_, s32 x_, s32 y_)
{
  LevelAppendQueuedSprite(&render_->list, sprite_, x_, y_,
                           render_->queue_flags, render_->role, 0);
}


static
void
_append_native_frame(EventRender *render_, u16 animation_, u8 frame_,
                      s32 x_, s32 y_)
{
  EventFrameRef frame;
  s32 x;
  s32 y;

  if(!EventAnimFrame(animation_, frame_, &frame))
    return;
  x = (x_ + (frame.ox * EVENT_QUARTER_PIXELS));
  y = (y_ + frame.oy);
  if(_is_event_near_view(x, y, render_->cam_x, render_->cam_y))
    _append_event_sprite(render_, frame.sprite,
                          (x - render_->cam_x), (y - render_->cam_y));
}


// Settled submissions, not live slots, own every painter input.
static
void
_append_native_animation(EventRender *render_, u16 animation_, u8 frame_,
                          s32 x_, s32 y_)
{
  const u8 *info;
  EventFrameRef frame;
  int depth;
  s32 x;
  s32 y;

  for(depth = 0; depth <= EVENT_COLLISION_LINK_LIMIT; depth++)
    {
      if(EventAnimFrame(animation_, frame_, &frame))
        {
          x = (x_ + (frame.ox * EVENT_QUARTER_PIXELS));
          y = (y_ + frame.oy);
          if(_is_event_near_view(x, y, render_->cam_x, render_->cam_y))
            _append_event_sprite(render_, frame.sprite,
                                  (x - render_->cam_x), (y - render_->cam_y));
        }

      info = EventAnimInfo(animation_);
      if((info == NULL) || (info[2] == 0))
        return;
      x_ += ((s8)info[3] * EVENT_QUARTER_PIXELS);
      y_ = (s16)(u16)(y_ + (s8)info[4]);
      animation_ = info[2];
    }
}


static
void
_append_native_bridge(EventRender *render_, int slot_)
{
  const EventSubmission *draw = &g_EVENT_SUBMISSIONS[slot_];
  const EventTypeRec *type = &sTypes[draw->type];
  u16 sprite = EventAnimFirstSprite(type->animL);
  s32 x = ((s16)draw->x * EVENT_QUARTER_PIXELS);
  s32 y;
  int last = ((u8)type->multiA - 1);
  int i;

  if(last >= EVENT_BRIDGE_PIECES)
    last = (EVENT_BRIDGE_PIECES - 1);
  for(i = 0; i <= last; i++)
    {
      y = g_EVENT_BRIDGE_DRAW_Y[slot_][i];
      if(_is_event_near_view(x, y, render_->cam_x, render_->cam_y))
        _append_event_sprite(render_, sprite,
                              (x - render_->cam_x), (y - render_->cam_y));
      x += (type->pieceSize * EVENT_QUARTER_PIXELS);
    }
}


static
void
_append_native_chain(EventRender *render_, const EventSubmission *draw_)
{
  const EventTypeRec *type = &sTypes[draw_->type];
  s16 dx;
  s16 dy;
  u16 radius;
  u16 sprite;
  u16 quarter_x;
  u8 fine;
  s32 x;
  s32 y;
  int i;

  for(i = 0; i <= type->pieceSize; i++)
    {
      radius = (u16)(i * type->pieces);
      dx = native_actor_wave(draw_->angle, radius);
      dy = native_actor_wave((u16)(draw_->angle + 255U), radius);
      sprite = (u8)((i == 0) ? type->multiA : type->multiB);
      quarter_x = native_actor_wave_x(draw_->home_x, dx, &fine);
      x = (((s16)quarter_x * EVENT_QUARTER_PIXELS) + fine);
      y = (s16)(u16)(draw_->home_y + dy);
      if(_is_event_near_view(x, y, render_->cam_x, render_->cam_y))
        _append_event_sprite(render_, sprite,
                              (x - render_->cam_x), (y - render_->cam_y));
    }
}


// 8:0f25 adds the path length once, then clamps to native table index2.
static
void
_append_native_path_piece(EventRender *render_, const EventSubmission *draw_,
                           u16 animation_, u32 lag_)
{
  const EventTypeRec *type = &sTypes[draw_->type];
  const u8 *path = EventPath((u8)type->multiA);
  int count = EventPathLen((u8)type->multiA);
  s16 back = (s16)(u16)(draw_->cursor - lag_);
  u32 offset;
  s32 x;
  s32 y;

  assert((path != NULL) && (count >= 2));
  if(back < 0)
    back = (s16)(u16)(back + count);
  if(back < 2)
    back = 2;
  assert(back <= count);
  offset = ((back - 1U) * 2U);
  x = ((s16)(u16)(draw_->home_x + (s8)path[(offset + 1U)]) *
        EVENT_QUARTER_PIXELS);
  y = (s16)(u16)(draw_->home_y + (s8)path[offset]);
  _append_native_animation(render_, animation_, draw_->frame, x, y);
}


static
void
_append_native_path_body(EventRender *render_, const EventSubmission *draw_)
{
  const EventTypeRec *type = &sTypes[draw_->type];
  int piece;

  _append_native_path_piece(render_, draw_, type->pieceSize,
                             ((draw_->pieces + 2U) * type->angle));
  for(piece = draw_->pieces; piece > 0; piece--)
    _append_native_path_piece(render_, draw_, type->pieces,
                               ((piece + 1U) * type->angle));
}


static
void
_append_generic_event(EventRender *render_, int slot_)
{
  const EventSubmission *draw = &g_EVENT_SUBMISSIONS[slot_];
  s32 x = (((s16)draw->x * EVENT_QUARTER_PIXELS) + draw->fine_x);
  s32 y = (s16)draw->y;
  u8 frame = draw->frame;

  render_->role = draw->flash;
  render_->queue_flags = (draw->flags & 128U);
  if(draw->movement == 21)
    return;
  if(draw->movement == 42)
    {
      LevelEndIndexedList(&render_->list);
      LevelDrawNative42(render_->bitmap,
                        draw->sprite,
                        ((s16)draw->x * EVENT_QUARTER_PIXELS),
                        (y - 2),
                        render_->cam_x,
                        render_->cam_y,
                        (draw->flags & 128U));
      LevelBeginIndexedList(&render_->list, render_->bitmap);
      return;
    }

  if(!draw->head_only)
    {
      if(draw->movement == 28)
        {
          _append_native_bridge(render_, slot_);
          return;
        }

      if((draw->movement == 29) || (draw->movement == 30))
        _append_native_chain(render_, draw);
      else if(draw->movement == 7)
        _append_native_path_body(render_, draw);
      if((draw->movement >= 29) && (draw->movement <= 31))
        {
          _append_native_frame(render_, draw->animation, 0, x, y);
          return;
        }
    }

  _append_native_animation(render_, draw->animation, frame, x, y);
}


static
void
_draw_event_pass(EventRender *render_, u32 queue_flags_)
{
  const EventSubmission *draw;
  int slot;

  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    {
      draw = &g_EVENT_SUBMISSIONS[slot];
      if((draw->active == 0) || ((draw->flags & 128U) != queue_flags_))
        continue;
      if(draw->active != 2)
        {
          _append_generic_event(render_, slot);
          continue;
        }

      LevelEndIndexedList(&render_->list);
      BossDrawNativeSlot(render_->bitmap,
                         (u32)slot,
                         render_->cam_x,
                         render_->cam_y,
                         queue_flags_);
      LevelBeginIndexedList(&render_->list, render_->bitmap);
    }
}


void
EventDraw(Item bmp_, s32 cam_x_, s32 cam_y_)
{
  EventRender render;
  s32 queue_pass = LevelNativeQueuePass();

  render.bitmap = bmp_;
  render.cam_x = cam_x_;
  render.cam_y = cam_y_;
  LevelBeginIndexedList(&render.list, bmp_);
  _draw_event_pass(&render, ((queue_pass > 0) ? 128U : 0U));
  if(queue_pass < 0)
    _draw_event_pass(&render, 128U);
  LevelEndIndexedList(&render.list);
}
