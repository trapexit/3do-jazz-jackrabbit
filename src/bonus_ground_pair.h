#pragma once

#include "bonus_native_history.h"

/* Quality 1 samples twice per quartet. Keep the native 16-bit coordinates
 * in the upper half of unsigned accumulators: addition wraps without a mask.
 * Subtract the anchor byte before shifting, exactly once per scanline. */
typedef struct BonusGroundPairRow
{
  u32 x, y, dx, dy, half_x, half_y;
  u32 last_texel;
} BonusGroundPairRow;

#if defined(__CC_NORCROFT)
/* The ARMv3 leaves load ground/phase fields directly. */
typedef char BonusFloorRowAbi[(sizeof(u32) == 4 && sizeof(u16) == 2 && sizeof(void *) == 4 &&
  offsetof(BonusNativeGround, grid) == 0 && offsetof(BonusNativeGround, tiles) == 4 &&
  offsetof(BonusNativeGround, anchor_x) == 28 && offsetof(BonusNativeGround, anchor_y) == 32 &&
  offsetof(BonusGroundPairRow, x) == 0 && offsetof(BonusGroundPairRow, y) == 4 &&
  offsetof(BonusGroundPairRow, dx) == 8 && offsetof(BonusGroundPairRow, dy) == 12 &&
  BONUS_NATIVE_GROUND_QUARTETS == 80) ? 1 : -1];

enum
{
  BONUS_ARM_FLOOR_BAD_TILE = 0,
  BONUS_ARM_FLOOR_SAMPLED = 1,
  BONUS_ARM_FLOOR_FALLBACK = 2
};

u32 bonus_floor_row_armv3(u32 *out, const BonusNativeGround *ground,
                         const BonusGroundPairRow *row, const u32 *colors);

/* The 512x512 aperture holds indices at absolute coordinates modulo 512. */
u32 bonus_floor_aperture_row_armv3(u32 *out, const BonusNativeGround *ground,
                                  const BonusGroundPairRow *row, const u32 *colors,
                                  const u8 *pixels);

// Copy one 1024-byte tile from aligned src to 32 aligned 32-byte rows
// starting at dst, spaced 512 bytes apart. Neither buffer may overlap.
void
bonus_floor_copy_tile_armv3(u8 *dst_, const u8 *src_);

/* The two destinations and optional written masks are separate, 4-byte-aligned
 * rows. The leaf consumes only their 80 active words; it knows no row pitch.
 * FALLBACK is write-free; BAD_TILE leaves only a prefix of complete pairs. */
u32 bonus_floor_retained_row_armv3(u16 *low, u16 *high, const BonusNativeGround *ground,
                                  const BonusGroundPairRow *row, const u16 *written);

static __inline int
_bonus_arm_floor_admitted(const BonusNativeGround *ground, const BonusGroundPairRow *row)
{
  return ((row->x | row->y | row->dx | row->dy) & 0xffffU) == 0U &&
         row->half_x == ((u32)((s32)row->dx >> 17) << 16) &&
         row->half_y == ((u32)((s32)row->dy >> 17) << 16) &&
         row->last_texel == 0x01000000U &&
         ground->anchor_x <= 8191U && ground->anchor_y <= 8191U;
}
#endif

/* Quality-1 floor sampling cannot substitute an out-of-bank source index. */
void bonus_ground_bad_tile(void);


static
__inline
void
_bonus_pair_row(const BonusNativeGround *ground_, BonusGroundPairRow *row_, u32 y_)
{
  enum
    {
      BonusPairPhase_ANCHOR_SHIFT = 8,
      BonusPairPhase_WORD_SHIFT = 16,
      BonusPairPhase_EMPTY_KEY = 0x01000000,
    };
  BonusNativeGroundProjection projection;

  assert(row_ != NULL);
  _bonus_native_ground_project(ground_, &projection, y_);
  row_->x = ((projection.dx - (ground_->anchor_x << BonusPairPhase_ANCHOR_SHIFT)) <<
             BonusPairPhase_WORD_SHIFT);
  row_->y = ((projection.cx - (ground_->anchor_y << BonusPairPhase_ANCHOR_SHIFT)) <<
             BonusPairPhase_WORD_SHIFT);
  row_->dx = ((u32)projection.step_dx << BonusPairPhase_WORD_SHIFT);
  row_->dy = ((u32)projection.step_cx << BonusPairPhase_WORD_SHIFT);
  row_->half_x = ((u32)(projection.step_dx >> ground_->sample_shift) << BonusPairPhase_WORD_SHIFT);
  row_->half_y = ((u32)(projection.step_cx >> ground_->sample_shift) << BonusPairPhase_WORD_SHIFT);
  // A 17th key bit forces the first sample to miss, including key zero.
  row_->last_texel = BonusPairPhase_EMPTY_KEY;
}

static __inline u32
_bonus_pair_texel(const BonusNativeGround *ground, u32 sx, u32 sy, u32 last)
{
  u32 x = sx >> 24;
  u32 y = sy >> 24;
  u32 key = x | (y << 8);
  u32 tile;

  /* The anchor and source indices stay fixed for this row. */
  if(key == (last >> 8))
    return last;
  x += ground->anchor_x;
  y += ground->anchor_y;
  tile = ground->grid[((y << 3) & 0xff00U) | ((x >> 5) & 255U)] & 63U;
  if(tile >= 60U)
    {
      assert(tile < 60U);
      bonus_ground_bad_tile();
    }
  return (key << 8) | ground->tiles[(tile << 10) | ((y & 31U) << 5) | (x & 31U)];
}

static __inline u32
_bonus_next_pair(const BonusNativeGround *ground, BonusGroundPairRow *row)
{
  u32 a = _bonus_pair_texel(ground, row->x, row->y, row->last_texel);
  u32 b = _bonus_pair_texel(ground, row->x + row->half_x, row->y + row->half_y, a);
  row->x += row->dx;
  row->y += row->dy;
  row->last_texel = b;
  return (a & 255U) | ((b & 255U) << 8);
}
