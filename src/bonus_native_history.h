#pragma once

#include "bonus_native_state.h"
#include "types.h"

#include "assert.h"

enum
  {
    BONUS_NATIVE_METADATA_CAPACITY = (176 * 1024),
    // The block-rounded CD read, floor work, and row index have disjoint ranges.
    BONUS_NATIVE_FLOOR_WORK_OFFSET = BONUS_NATIVE_METADATA_CAPACITY,
    BONUS_NATIVE_FLOOR_WORK_BYTES = 2048,
    BONUS_NATIVE_MASK_ROWS_OFFSET = BONUS_NATIVE_FLOOR_WORK_OFFSET + BONUS_NATIVE_FLOOR_WORK_BYTES,
    BONUS_NATIVE_MASK_ROWS_WORDS = 3710, // 91 slot offsets + 3619 authored row prefixes
    BONUS_NATIVE_SCENE_BYTES = BONUS_NATIVE_MASK_ROWS_OFFSET +
                              BONUS_NATIVE_MASK_ROWS_WORDS * sizeof(u16),
    BONUS_NATIVE_METADATA_HEADER_WORDS = 16,
    BONUS_NATIVE_SPRITE_COUNT = 91,
    BONUS_NATIVE_GROUND_FIRST_ROW = 116,
    BONUS_NATIVE_GROUND_LAST_ROW = 199,
    BONUS_NATIVE_GROUND_QUARTETS = 80,
    BONUS_NATIVE_FLOOR_ROWS = 12,
    BONUS_NATIVE_ACTOR_LIMIT = 64,
    BONUS_NATIVE_PLAYER_DEPTH = 90
  };

typedef struct BonusNativeHistoryInit
{
  u16 *words;
  // Borrowed compact first-three-band HIGH4; NULL iff words is NULL.
  u16 *high;
  const u8 *metadata;
  u32 metadata_bytes;
  const u8 *grid;
  const u8 *tiles;
} BonusNativeHistoryInit;

typedef struct BonusNativeFloorBatch BonusNativeFloorBatch;

typedef struct BonusNativeHistory
{
  u16 *words;
  u16 *high;
  const u32 *records;
  const u8 *bank;
  const s16 *sine;
  const u16 *distance;
  const u8 *poses;
  const u16 *params;
  const u8 *grid;
  const u8 *tiles;
  const u8 *sky;
  s16 horizon[2];
  u16 last_displayed_gems;
  s16 last_hud_seconds;
  const u16 *mask_rows;
  BonusNativeFloorBatch *floor_batch;
  // Last ended batch floor (and its lone-player stamp) not yet written to
  // band one. A later floor replaces it; any earlier observer settles it.
  BonusNativeFloorBatch *pending;
  u16 pending_quality;
} BonusNativeHistory;

// Pure derived render geometry; borrows the same raw sources as physical history.
typedef struct BonusNativeGround
{
  const u8 *grid;
  const u8 *tiles;
  const u16 *distance;
  s32 a;
  s32 b;
  u32 center_x;
  u32 center_y;
  u32 anchor_x;
  u32 anchor_y;
  u32 sample_shift;
} BonusNativeGround;

// Borrowed from the Bonus-only floor work range; initialized on demand.
struct BonusNativeFloorBatch
{
  BonusNativeGround ground;
  u16 quality;
  u16 dirty;
  u16 written[BONUS_NATIVE_FLOOR_ROWS * BONUS_NATIVE_GROUND_QUARTETS];
  /* One lone-player stamp owned by the currently pending page-one floor. */
  u16 player_sprite;
  s16 player_y;
};

typedef struct BonusNativeGroundRow
{
  u16 cx;
  u16 dx;
  s16 step_cx;
  s16 step_dx;
  s16 sample_cx;
  s16 sample_dx;
} BonusNativeGroundRow;

// Keep the projection word-sized until the caller packs its row format.
typedef struct BonusNativeGroundProjection
{
  u32 cx;
  u32 dx;
  s32 step_cx;
  s32 step_dx;
} BonusNativeGroundProjection;


static
__inline
void
_bonus_native_ground_project(const BonusNativeGround     *ground_,
                             BonusNativeGroundProjection *projection_,
                             u32                          y_)
{
  enum
    {
      BonusProjection_CENTER_RAY = 30,
      BonusProjection_HALF_SPAN = 40,
      BonusProjection_FRACTION_BITS = 8,
    };
  s32 ray;
  s32 distance;
  s32 u;
  s32 v;
  s32 step_cx;
  s32 step_dx;

  assert(ground_ != NULL);
  assert((y_ >= BONUS_NATIVE_GROUND_FIRST_ROW) && (y_ <= BONUS_NATIVE_GROUND_LAST_ROW));
  ray = (BONUS_NATIVE_GROUND_LAST_ROW - (s32)y_);
  distance = ground_->distance[ray];
  u = (s16)(ground_->a * (ray - BonusProjection_CENTER_RAY));
  v = (s16)(ground_->b * (BonusProjection_CENTER_RAY - ray));
  // Match x86 SAR after signed products and retain the original signed word steps.
  step_cx = (s16)((distance * ground_->a) >> BonusProjection_FRACTION_BITS);
  step_dx = (s16)((distance * ground_->b) >> BonusProjection_FRACTION_BITS);
  projection_->step_cx = step_cx;
  projection_->step_dx = step_dx;
  projection_->cx = ((((u32)(distance * v) + ground_->center_y) >>
                      BonusProjection_FRACTION_BITS) - (BonusProjection_HALF_SPAN * step_cx));
  projection_->dx = ((((u32)(distance * u) + ground_->center_x) >>
                      BonusProjection_FRACTION_BITS) - (BonusProjection_HALF_SPAN * step_dx));
}

// Header inline avoids an ARM60 call for every native floor texel.
static
__inline
u8
bonus_native_ground_index(const BonusNativeGround *ground_, u16 cx_, u16 dx_)
{
  u32 x = ((ground_->anchor_x + (u8)((dx_ >> 8) - ground_->anchor_x)) & 8191U);
  u32 y = ((ground_->anchor_y + (u8)((cx_ >> 8) - ground_->anchor_y)) & 8191U);
  u32 cell = (((y >> 5) * 256U) + (x >> 5));
  u32 tile = (ground_->grid[cell] & 63U);

  assert(tile < 60U);
  return ground_->tiles[((tile * 1024U) + ((y & 31U) * 32U) + (x & 31U))];
}

void
bonus_native_ground_init(BonusNativeGround *ground_,
                         const BonusNativeHistory *history_,
                         const NativeBonusState *state_,
                         u16 quality_);
void
bonus_native_ground_row(const BonusNativeGround *ground_,
                        BonusNativeGroundRow *row_,
                        u32 y_);
// Stable descending unsigned depth, with the player queued last at depth90.
// order_ has at least65 entries; returned count includes the player sentinel.
u16
bonus_native_actor_order(const NativeBonusState *state_, u16 *order_, u32 capacity_);

// BNH1 borrows the full original8-bit sources through BonusExit: its raw bank is
// 161022 bytes, never LOW4-stripped. No source expansion or RGB lookup is needed.
// LOW4 has four1008-word bands; HIGH4 has only the first three (6048 bytes).
// Both mutable pointers are borrowed together and expire before owner release.
// Returns zero on success, negative on an invalid immutable BNH1 layout.
int
bonus_native_history_init(BonusNativeHistory *history_,
                          const BonusNativeHistoryInit *init_);
// Optional derived index in exclusive atlas storage; immutable while in use.
// If the records or storage cannot be admitted, retain generic traversal.
void
bonus_native_history_index_masks(BonusNativeHistory *history_, u16 *storage_, u32 words_);
// Entry clears and raw cache upload are applied by init; initial page0 uses quality1.
void
bonus_native_history_initial(BonusNativeHistory *history_, NativeBonusState *state_);
// Logical native-frame write order only; presentation never calls this operation.
void
bonus_native_history_frame(BonusNativeHistory *history_, NativeBonusState *state_, u16 quality_);
// One shell catch-up. Floor grid, tiles, distance and indexed masks must stay
// immutable until the batch floor is settled or replaced by a later floor.
// End defers the final band-one floor write; settle before observing retained
// bands or releasing the floor work or owners.
void
bonus_native_history_begin(BonusNativeHistory *history_, BonusNativeFloorBatch *batch_);
void
bonus_native_history_end(BonusNativeHistory *history_);
void
bonus_native_history_settle(BonusNativeHistory *history_);
// Exposed for finite physical-page/source-index fixture coverage.
void
bonus_native_history_ground(BonusNativeHistory *history_,
                            const NativeBonusState *state_,
                            u16 quality_,
                            u16 page_);
void
bonus_native_history_text(BonusNativeHistory *history_, const char *text_, s16 x_, s16 y_);
