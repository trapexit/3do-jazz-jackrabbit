// Owns draw-only scanout of final WORLD/HUD physical indexed history.
// Reuses the native patch scratch only after each synchronous CEL submission.

#include "native_present.h"

#include "game.h"
#include "hardware.h"
#include "celutils.h"
#include "native_nibble_internal.h"

#include "assert.h"
#include "string.h"
#include "native_present_hud.h"

static HudCert *g_HUD_CERT;
static const u16 *g_HUD_LOW, *g_HUD_HIGH, *g_HUD_PANEL;
static int g_HUD_VALID;
static u32 *g_GROUP_TABLE;
static const u16 *g_GROUP_LOW, *g_GROUP_HIGH;
static int g_GROUP_VALID;

void native_present_forget_hud(void)
{
  g_HUD_VALID = 0;
}

void native_present_detach_hud(void)
{
  native_present_forget_hud();
  g_HUD_CERT = NULL;
  g_HUD_LOW = g_HUD_HIGH = g_HUD_PANEL = NULL;
}

u32 native_present_bind_hud(const NativeNibble *state_, const u16 *panel_,
                            void *storage_, u32 bytes_)
{
  assert(g_HUD_CERT == NULL);
  if(!panel_ || !storage_ || !state_->shadow || !state_->high ||
     bytes_ < sizeof(HudCert) ||
     (((u32)panel_ | (u32)storage_ | (u32)state_->shadow | (u32)state_->high) & 3U))
    return 0;
  g_HUD_CERT = (HudCert *)storage_;
  g_HUD_PANEL = panel_;
  g_HUD_LOW = state_->shadow;
  g_HUD_HIGH = state_->high;
  return sizeof(HudCert);
}


enum
  {
    NATIVE_PRESENT_WIDTH = 320,
    NATIVE_PRESENT_WORLD_ROWS = 167,
    NATIVE_PRESENT_HUD_ROWS = 33,
    NATIVE_PRESENT_ROWS = (NATIVE_PRESENT_WORLD_ROWS + NATIVE_PRESENT_HUD_ROWS),
    NATIVE_PRESENT_QUADS = (NATIVE_PRESENT_WIDTH / 4),
    NATIVE_PRESENT_HISTORY_STRIDE = 84,
    NATIVE_PRESENT_BITMAP_BYTES = (NATIVE_PRESENT_WIDTH * NATIVE_PRESENT_ROWS * 2),
    NATIVE_PRESENT_PIXEL_BYTES = 2,
    NATIVE_PRESENT_FIXED_ONE = 65536,
    NATIVE_PRESENT_CHUNK_ROWS = (NativeNibble_PATCH_BYTES /
                                 (NATIVE_PRESENT_WIDTH * NATIVE_PRESENT_PIXEL_BYTES)),
    NATIVE_PRESENT_REPEAT_QUADS = 8,
    NATIVE_PRESENT_REPEAT_COLUMNS = (8 * NATIVE_PRESENT_REPEAT_QUADS),
    NATIVE_PRESENT_REPEAT_SAMPLES = 16,
    NATIVE_PRESENT_REPEAT_MIN_HITS = 3,
    NATIVE_PRESENT_GROUPS = 16,
    NATIVE_PRESENT_GROUP_COLORS = 16,
    NATIVE_PRESENT_GROUP_WORDS = (NATIVE_PRESENT_GROUP_COLORS * NATIVE_PRESENT_GROUP_COLORS),
    NATIVE_PRESENT_GROUP_SNAPSHOT = (NATIVE_PRESENT_GROUPS * NATIVE_PRESENT_GROUP_WORDS),
    NATIVE_PRESENT_GROUP_TABLE_WORDS = (NATIVE_PRESENT_GROUP_SNAPSHOT +
                                        NATIVE_PRESENT_GROUPS * NATIVE_PRESENT_GROUP_COLORS)
  };

typedef char NativePresentGroupLayout[(NATIVE_PRESENT_GROUP_WORDS * sizeof(u32) == 1024U &&
                                       NATIVE_PRESENT_GROUP_SNAPSHOT * sizeof(u32) == 16384U &&
                                       NATIVE_PRESENT_GROUP_TABLE_WORDS * sizeof(u32) == 17408U)
                                      ? 1 : -1];

// Submits bounded patches in source-row order; never reuses a live CEL source.
static
NativePresentStatus
_present_region(NativeNibble *state_,
                Err          *graphics_error_,
                Item          bitmap_,
                int           hud_,
                const u32    *colors32_);

NativePresentStatus
native_present_frame(NativeNibble *state_,
                     Err          *graphics_error_,
                     Item          bitmap_,
                     const u32    *colors32_)
{
  NativePresentStatus status;
  u32 phase;
  u16 page_origin;

  if(graphics_error_ == NULL)
    return NativePresentStatus_ARG;
  *graphics_error_ = 0;
  if(state_ == NULL)
    return NativePresentStatus_ARG;
  if((state_->shadow == NULL) || (state_->high == NULL) ||
     (state_->scratch == NULL) || (state_->patch == NULL) ||
     (state_->palette == NULL) || (state_->seeded == 0) || (state_->begun == 0) ||
     (state_->history_only != 0) || (state_->phase > 3U))
    return NativePresentStatus_HISTORY;
  page_origin = state_->page_origin;
  phase = state_->phase;
  native_present_forget_hud();   // Legacy may leave a partially painted slot on error.
  status = _present_region(state_, graphics_error_, bitmap_, 0, colors32_);
  if(status == NativePresentStatus_OK)
    {
      state_->page_origin = 0;
      state_->phase = 0;
      status = _present_region(state_, graphics_error_, bitmap_, 1, colors32_);
    }

  state_->page_origin = page_origin;
  state_->phase = phase;
  return status;
}


NativePresentStatus
native_present_hud(NativeNibble *state_, Err *graphics_error_, Item bitmap_,
                   const u32 *colors32_)
{
  NativePresentStatus status;
  u32 phase;
  u16 page_origin;

  if(graphics_error_ == NULL)
    return NativePresentStatus_ARG;
  *graphics_error_ = 0;
  if((state_ == NULL) || (state_->shadow == NULL) || (state_->high == NULL) ||
     (state_->scratch == NULL) || (state_->patch == NULL) ||
     (state_->palette == NULL) || !state_->seeded || !state_->begun ||
     (state_->history_only != 0))
    return NativePresentStatus_HISTORY;
  native_present_forget_hud();
  page_origin = state_->page_origin;
  phase = state_->phase;
  state_->page_origin = 0;
  state_->phase = 0;
  status = _present_region(state_, graphics_error_, bitmap_, 1, colors32_);
  state_->page_origin = page_origin;
  state_->phase = phase;
  return status;
}


static
NativePresentStatus
_present_region(NativeNibble *state_,
                Err          *graphics_error_,
                Item          bitmap_,
                int           hud_,
                const u32    *colors32_)
{
  u32 row = 0;
  u32 rows;
  u32 remaining = (hud_ ? NATIVE_PRESENT_HUD_ROWS : NATIVE_PRESENT_WORLD_ROWS);
  NativeNibbleStatus status;
  CCB *cel;
  Err error;

  assert((state_ != NULL) && (graphics_error_ != NULL));
  while(remaining != 0U)
    {
      rows = remaining;
      if(rows > NATIVE_PRESENT_CHUNK_ROWS)
        rows = NATIVE_PRESENT_CHUNK_ROWS;
      status = native_nibble_patch_wide(state_, &cel, 0, (s32)row,
                                        NATIVE_PRESENT_WIDTH, rows, colors32_);
      if(status != NativeNibbleStatus_OK)
        return NativePresentStatus_HISTORY;
      assert(cel != NULL);
      // patch strides84 physical quads/row but displays only80. HUD source rows
      // 0..32 stay below AD4; their four trailing physical quads are not shown.
      // Init retains BGND/NOBLK, so RGB555 black is opaque, not a source key.
      if(hud_)
        cel->ccb_YPos = (s32)((NATIVE_PRESENT_WORLD_ROWS + row) * NATIVE_PRESENT_FIXED_ONE);
      error = DrawCels(bitmap_, cel);
      if(error < 0)
        {
          *graphics_error_ = error;
          return NativePresentStatus_GRAPHICS;
        }

      row = (row + rows);
      remaining = (remaining - rows);
    }

  return NativePresentStatus_OK;
}


static
int
_present_disjoint(const void *first_, u32 first_bytes_,
                  const void *second_, u32 second_bytes_)
{
  unsigned long first = (unsigned long)first_;
  unsigned long second = (unsigned long)second_;

  return ((first <= second) ? ((second - first) >= first_bytes_) :
                               ((first - second) >= second_bytes_));
}


static
int
_present_disjoint_history(const NativeNibble *state_, const void *bytes_, u32 size_)
{
  return (_present_disjoint(bytes_, size_, state_->shadow, NativeNibble_STORAGE_BYTES) &&
          _present_disjoint(bytes_, size_, state_->high, NativeNibble_HIGH_BYTES));
}


void native_present_detach_group_table(void)
{
  g_GROUP_VALID = 0;
  g_GROUP_TABLE = NULL;
  g_GROUP_LOW = g_GROUP_HIGH = NULL;
}


u32 native_present_bind_group_table(const NativeNibble *state_, void *storage_, u32 bytes_)
{
  const u32 size = NATIVE_PRESENT_GROUP_TABLE_WORDS * sizeof(u32);

  assert(g_GROUP_TABLE == NULL);
  if(!storage_ || !state_->shadow || !state_->high || !state_->palette ||
     bytes_ < size || ((unsigned long)storage_ & 3UL) ||
     !_present_disjoint_history(state_, storage_, size) ||
     !_present_disjoint(state_, sizeof(*state_), storage_, size) ||
     !_present_disjoint(state_->palette, 256U * sizeof(u16), storage_, size))
    return 0;
  g_GROUP_VALID = 0;
  g_GROUP_LOW = state_->shadow;
  g_GROUP_HIGH = state_->high;
  g_GROUP_TABLE = (u32 *)storage_;
  return size;
}


static
void
_present_refresh_group_table(const u32 *colors_)
{
  u32 *table = g_GROUP_TABLE;
  u32 *snapshot = table + NATIVE_PRESENT_GROUP_SNAPSHOT;
  const u32 palette_bytes = NATIVE_PRESENT_GROUP_COLORS * sizeof(u32);
  u32 group;
  u32 even, odd;
  u32 even_rgb;

  for(group = 0; group < NATIVE_PRESENT_GROUPS; group++)
    {
      // An uninitialized atlas tail is never read or trusted.
      if(!g_GROUP_VALID || memcmp(snapshot, colors_, palette_bytes) != 0)
        {
          for(even = 0; even < NATIVE_PRESENT_GROUP_COLORS; even++)
            {
              even_rgb = colors_[even] << 16;
              for(odd = 0; odd < NATIVE_PRESENT_GROUP_COLORS; odd++)
                table[even + odd * NATIVE_PRESENT_GROUP_COLORS] = even_rgb | colors_[odd];
            }
          memcpy(snapshot, colors_, palette_bytes);
        }
      table += NATIVE_PRESENT_GROUP_WORDS;
      snapshot += NATIVE_PRESENT_GROUP_COLORS;
      colors_ += NATIVE_PRESENT_GROUP_COLORS;
    }
  g_GROUP_VALID = 1;
}


static
int
_present_can_store(const NativeNibble *state_, const u32 *colors_)
{
  const CCB *cel;
  const void *bits;
  unsigned long low;
  u32 index;
  const u32 flags = (CCB_LAST | CCB_SPABS | CCB_CCBPRE | CCB_YOXY |
                     CCB_LDSIZE | CCB_LDPRS | CCB_LDPPMP | CCB_ACW |
                     CCB_ACCW | CCB_ACE | CCB_BGND | CCB_NOBLK);
  const u32 other_flags = (CCB_SKIP | CCB_PACKED | CCB_PXOR | CCB_TWD | CCB_MARIA | CCB_LCE);

  if((state_ == NULL) || (colors_ == NULL) || (state_->shadow == NULL) ||
     (state_->high == NULL) || (state_->palette == NULL) ||
     !state_->seeded || !state_->begun || state_->history_only || (state_->phase > 3U))
    return 0;
  // This checks the last addressed quad in wide arithmetic. A generic chunk
  // may wrap its u16 address or fail after earlier chunks; leave that path alone.
  if(((u32)state_->page_origin + ((NATIVE_PRESENT_WORLD_ROWS - 1U) *
      NATIVE_PRESENT_HISTORY_STRIDE) + ((NATIVE_PRESENT_WIDTH - 1U + state_->phase) >> 2)) >=
     NativeNibble_HIGH_WORDS)
    return 0;
  low = (unsigned long)state_->shadow;
  if((((low | (unsigned long)state_->high | (unsigned long)state_->palette |
        (unsigned long)colors_) & 3UL) != 0UL) ||
     ((unsigned long)state_->scratch != (low + (NativeNibble_SHADOW_WORDS * 2U))) ||
     ((unsigned long)state_->patch != (low + NativeNibble_STORAGE_BYTES - NativeNibble_PATCH_BYTES)))
    return 0;

  cel = &state_->patch_cel;
  if(((cel->ccb_Flags & (flags | other_flags)) != flags) ||
     ((const void *)cel->ccb_SourcePtr != state_->patch) ||
     (cel->ccb_PIXC != PIXC_OPAQUE) || (cel->ccb_HDX != 1048576) ||
     (cel->ccb_HDY != 0) || (cel->ccb_VDX != 0) || (cel->ccb_VDY != NATIVE_PRESENT_FIXED_ONE) ||
     (cel->ccb_HDDX != 0) || (cel->ccb_HDDY != 0))
    return 0;

  // In particular, do not bypass the original scratch feedback path when a
  // borrowed state or either palette touches the scratch/plane backing.
  if(!_present_disjoint(state_->shadow, NativeNibble_STORAGE_BYTES,
                        state_->high, NativeNibble_HIGH_BYTES) ||
     !_present_disjoint_history(state_, state_, sizeof(*state_)) ||
     !_present_disjoint_history(state_, state_->palette, 256U * sizeof(u16)) ||
     !_present_disjoint_history(state_, colors_, 256U * sizeof(u32)) ||
     !_present_disjoint(state_, sizeof(*state_), state_->palette, 256U * sizeof(u16)) ||
     !_present_disjoint(state_, sizeof(*state_), colors_, 256U * sizeof(u32)) ||
     !_present_disjoint(state_->palette, 256U * sizeof(u16), colors_, 256U * sizeof(u32)))
    return 0;
  // The shell has authenticated all three live Bitmap items. Neither plane
  // nor either palette may borrow any draw, queued or front backing.
  for(index = 0; index < gGame.sc.sc_nScreens; index++)
    {
      bits = gGame.sc.sc_Bitmaps[index]->bm_Buffer;
      if(!_present_disjoint_history(state_, bits, NATIVE_PRESENT_BITMAP_BYTES) ||
         !_present_disjoint(state_, sizeof(*state_), bits, NATIVE_PRESENT_BITMAP_BYTES) ||
         !_present_disjoint(state_->palette, 256U * sizeof(u16), bits, NATIVE_PRESENT_BITMAP_BYTES) ||
         !_present_disjoint(colors_, 256U * sizeof(u32), bits, NATIVE_PRESENT_BITMAP_BYTES))
        return 0;
    }
  for(index = 0; index < 256U; index++)
    if((colors_[index] > 0x7fffU) || (colors_[index] != state_->palette[index]))
      return 0;
  return 1;
}


// HIGH nibble words are already shifted left four bits here. On the SDK's
// big-endian ARM, one word stores the even row above the odd row at this x.
#define PRESENT_COLOR(colors_, lo_, hi_, shift_) \
  ((colors_)[(((lo_) >> (shift_)) & 15U) | (((hi_) >> (shift_)) & 0xf0U)])
#define PRESENT_PAIR(colors_, even_low_, even_high_, odd_low_, odd_high_, shift_) \
  ((PRESENT_COLOR((colors_), (even_low_), (even_high_), (shift_)) << 16) | \
    PRESENT_COLOR((colors_), (odd_low_), (odd_high_), (shift_)))

static
u32 *
_present_pair_fragment(u32 *bits_, const NativeNibble *state_, u32 address_,
                       u32 first_, u32 end_, const u32 *colors_)
{
  u32 even_low = state_->shadow[address_];
  u32 even_high = ((u32)state_->high[address_] << 4);
  u32 odd_low = state_->shadow[address_ + NATIVE_PRESENT_HISTORY_STRIDE];
  u32 odd_high = ((u32)state_->high[address_ + NATIVE_PRESENT_HISTORY_STRIDE] << 4);
  u32 shift = (first_ * 4U);
  u32 stop = (end_ * 4U);

  do
    {
      *bits_++ = PRESENT_PAIR(colors_, even_low, even_high, odd_low, odd_high, shift);
      shift += 4U;
    }
  while(shift < stop);
  return bits_;
}

// The SDK leaf reads the odd row at a fixed 168-byte displacement.
typedef char NativePresentPairStride[(NATIVE_PRESENT_HISTORY_STRIDE * sizeof(u16) == 168U)
                                     ? 1 : -1];
extern u32 *native_present_pair_armv3(u32 *bits_, const u16 *low_, const u16 *high_,
                                     const u32 *colors_, u32 blocks_);
extern u32 *native_present_group_pair_armv3(u32 *bits_, const u16 *low_, const u16 *high_,
                                           const u32 *table_, u32 blocks_);
extern u32 *native_present_repeat_pair_armv3(u32       *bits_,
                                            const u16 *low_,
                                            const u16 *high_,
                                            const u32 *palette_or_group_,
                                            u32        blocks_,
                                            int        use_group_);


static
void
_present_row_pair(u32 *bits_, const NativeNibble *state_, u32 address_, u32 phase_,
                  const u32 *colors_, const u32 *group_table_, int repeat_)
{
  u32 aligned;
  u32 quads = NATIVE_PRESENT_QUADS;

  if(phase_ != 0U)
    {
      bits_ = _present_pair_fragment(bits_, state_, address_, phase_, 4, colors_);
      address_++;
      quads--;
    }
  // Both plane bases and the row stride are word-aligned. Peel only
  // complete quads; address_ still identifies the end fragment below.
  aligned = address_;
  if((aligned & 1U) != 0U)
    {
      bits_ = _present_pair_fragment(bits_, state_, aligned, 0, 4, colors_);
      aligned++;
      quads--;
    }
  // At least 78 complete quads remain; the leaf gets only whole pairs.
  if(repeat_)
    bits_ = native_present_repeat_pair_armv3(bits_,
                                            (state_->shadow + aligned),
                                            (state_->high + aligned),
                                            ((group_table_ != NULL) ? group_table_ : colors_),
                                            (quads >> 1),
                                            (group_table_ != NULL));
  else if(group_table_ != NULL)
    bits_ = native_present_group_pair_armv3(bits_, state_->shadow + aligned,
                                           state_->high + aligned, group_table_, quads >> 1);
  else
    bits_ = native_present_pair_armv3(bits_, state_->shadow + aligned,
                                     state_->high + aligned, colors_, quads >> 1);
  if((quads & 1U) != 0U)
    bits_ = _present_pair_fragment(bits_, state_, aligned + quads - 1U, 0, 4, colors_);
  if(phase_ != 0U)
    (void)_present_pair_fragment(bits_, state_, address_ + NATIVE_PRESENT_QUADS - 1U,
                                 0, phase_, colors_);
}


#define PRESENT_QUAD(bits_, colors_, even_low_, even_high_, odd_low_, odd_high_) \
  do { \
    (bits_)[0] = PRESENT_PAIR(colors_, even_low_, even_high_, odd_low_, odd_high_, 0); \
    (bits_)[1] = PRESENT_PAIR(colors_, even_low_, even_high_, odd_low_, odd_high_, 4); \
    (bits_)[2] = PRESENT_PAIR(colors_, even_low_, even_high_, odd_low_, odd_high_, 8); \
    (bits_)[3] = PRESENT_PAIR(colors_, even_low_, even_high_, odd_low_, odd_high_, 12); \
  } while(0)


static
void
_present_world_hud_pair(u32 *bits_, const NativeNibble *state_, u32 address_,
                        const u32 *colors_)
{
  const u16 *hud_low = state_->shadow;
  const u16 *hud_high = state_->high;
  const u16 *world_low = hud_low + address_;
  const u16 *world_high = hud_high + address_;
  u32 quad;

  /* WORLD y166 uses the view phase; HUD y0 always starts at origin 0. */
  if(state_->phase == 0U)
    {
      /* The admitted phase-zero range ends at WORLD quad 79. */
      for(quad = 0; quad < NATIVE_PRESENT_QUADS; quad++, bits_ += 4)
        {
          u32 even_low = world_low[quad];
          u32 even_high = (u32)world_high[quad] << 4;
          u32 odd_low = hud_low[quad];
          u32 odd_high = (u32)hud_high[quad] << 4;

          PRESENT_QUAD(bits_, colors_, even_low, even_high, odd_low, odd_high);
        }
    }
  else
    {
      u32 shift = state_->phase * 4U;
      u32 carry = 16U - shift;
      u32 current_low = world_low[0];
      u32 current_high = world_high[0];

      /* Each plane keeps the remaining nibbles from this WORLD quad and
         fills the high lanes from its successor. Carry that load forward;
         the last output quad uses the admitted WORLD quad 80. */
      for(quad = 0; quad < NATIVE_PRESENT_QUADS; quad++, bits_ += 4)
        {
          u32 next_low = world_low[quad + 1U];
          u32 next_high = world_high[quad + 1U];
          u32 even_low = (current_low >> shift) | (next_low << carry);
          u32 even_high = ((current_high >> shift) | (next_high << carry)) << 4;
          u32 odd_low = hud_low[quad];
          u32 odd_high = (u32)hud_high[quad] << 4;

          PRESENT_QUAD(bits_, colors_, even_low, even_high, odd_low, odd_high);
          current_low = next_low;
          current_high = next_high;
        }
    }
}

#undef PRESENT_QUAD
#undef PRESENT_PAIR
#undef PRESENT_COLOR

static void
_present_certified_hud(u32 *bits, const NativeNibble *state, const u32 *colors)
{
  u16 dirty[HUDCERT_PAIRS];
  u32 row, x, blocks, mask, address = NATIVE_PRESENT_HISTORY_STRIDE;
  if(!g_HUD_VALID)
    {
      hudcert_reset(g_HUD_CERT);
      g_HUD_VALID = 1;
    }
  hudcert_frame(g_HUD_CERT, state->shadow, state->high, g_HUD_PANEL,
                state->palette, gGame.sc.sc_curScreen, dirty);
  for(row = 0; row < HUDCERT_PAIRS; ++row)
    {
      mask = dirty[row];
      x = 0;
      while(mask)
        {
          while(!(mask & 1U)) { x += 32; mask >>= 1; }
          blocks = 0;
          do { blocks += 4; mask >>= 1; } while(mask & 1U);
          (void)native_present_pair_armv3(bits + x, state->shadow + address + (x >> 2),
                                          state->high + address + (x >> 2), colors, blocks);
          x += blocks * 8;
        }
      bits += NATIVE_PRESENT_WIDTH;
      address += 2U * NATIVE_PRESENT_HISTORY_STRIDE;
    }
}


// Delivers complete HUD LRFORM pairs, starting at physical y168.
static
void
_present_hud_pairs(u32                *bits_,
                   const NativeNibble *state_,
                   const u32          *colors_)
{
  u32 address = NATIVE_PRESENT_HISTORY_STRIDE;
  u32 row;

  if((g_HUD_CERT != NULL) && (state_->shadow == g_HUD_LOW) && (state_->high == g_HUD_HIGH))
    {
      _present_certified_hud(bits_, state_, colors_);
      return;
    }

  native_present_forget_hud();
  for(row = 1; row < NATIVE_PRESENT_HUD_ROWS; row += 2)
    {
      _present_row_pair(bits_, state_, address, 0, colors_, NULL, 0);
      bits_ += NATIVE_PRESENT_WIDTH;
      address += (2U * NATIVE_PRESENT_HISTORY_STRIDE);
    }
}


static
int
_is_present_repeat_sample(const u16 *low_,
                          const u16 *high_,
                          u32        back_quads_)
{
  const u16 *back_low = (low_ - back_quads_);
  const u16 *back_high = (high_ - back_quads_);
  const u32 end_quad = (NATIVE_PRESENT_REPEAT_QUADS - 1U);

  return ((low_[0] == back_low[0]) &&
          (low_[1] == back_low[1]) &&
          (low_[end_quad] == back_low[end_quad]) &&
          (high_[0] == back_high[0]) &&
          (low_[NATIVE_PRESENT_HISTORY_STRIDE] == back_low[NATIVE_PRESENT_HISTORY_STRIDE]) &&
          (high_[NATIVE_PRESENT_HISTORY_STRIDE] == back_high[NATIVE_PRESENT_HISTORY_STRIDE]));
}


static
int
_is_present_solid8(const u16 *plane_)
{
  const u32 first = plane_[0];

  return ((((first ^ (first >> 4)) & 0xfffU) == 0U) && (first == plane_[1]));
}


static
int
_present_repeat_workload(const u16 *low_, const u16 *high_)
{
  const u16 *low;
  const u16 *high;
  u32 column = NATIVE_PRESENT_REPEAT_QUADS;
  u32 hits = 0;
  u32 sample;

  // Every fifth WORLD row pair starting at y2. Rotate over blocks 1..8
  // (block 0 has no predecessor). These hints only select the kernel;
  // the kernel independently verifies every projected-pixel reuse.
  low_ += (2U * NATIVE_PRESENT_HISTORY_STRIDE);
  high_ += (2U * NATIVE_PRESENT_HISTORY_STRIDE);
  for(sample = 0; sample < NATIVE_PRESENT_REPEAT_SAMPLES; sample++)
    {
      low = (low_ + column);
      high = (high_ + column);
      if(_is_present_repeat_sample(low, high, NATIVE_PRESENT_REPEAT_QUADS) ||
         ((column >= (2U * NATIVE_PRESENT_REPEAT_QUADS)) &&
          _is_present_repeat_sample(low, high, (2U * NATIVE_PRESENT_REPEAT_QUADS))) ||
         (_is_present_solid8(low) && _is_present_solid8(high) &&
          _is_present_solid8(low + NATIVE_PRESENT_HISTORY_STRIDE) &&
          _is_present_solid8(high + NATIVE_PRESENT_HISTORY_STRIDE)))
        {
          hits++;
          if(hits == NATIVE_PRESENT_REPEAT_MIN_HITS)
            return 1;
        }

      column += (3U * NATIVE_PRESENT_REPEAT_QUADS);
      if(column > NATIVE_PRESENT_REPEAT_COLUMNS)
        column -= NATIVE_PRESENT_REPEAT_COLUMNS;
      low_ += (10U * NATIVE_PRESENT_HISTORY_STRIDE);
      high_ += (10U * NATIVE_PRESENT_HISTORY_STRIDE);
    }

  return 0;
}


static int _present_group_workload(const u16 *aligned_)
{
  const u16 *row;
  const u16 *pair;
  u32 column = 0;
  u32 sample;
  u32 hits = 0;
  u32 high;

  // Sparse exact checks avoid both table refresh and per-block tests on
  // mixed-color frames. The aligned prefix always contains 78 whole quads.
  // Sample every fifth row pair, rotating across those 39 blocks.
  row = (aligned_ + (2U * NATIVE_PRESENT_HISTORY_STRIDE));
  for(sample = 0; sample < 16U; sample++)
    {
      pair = row + column;
      high = pair[0];
      hits += (((high ^ (high >> 4)) & 0x0fffU) == 0U) &&
              high == pair[1] && high == pair[NATIVE_PRESENT_HISTORY_STRIDE] &&
              high == pair[NATIVE_PRESENT_HISTORY_STRIDE + 1U];
      column += 26U;
      if(column >= NATIVE_PRESENT_QUADS - 2U)
        column -= NATIVE_PRESENT_QUADS - 2U;
      row += 10U * NATIVE_PRESENT_HISTORY_STRIDE;
    }
  return hits >= 10U;
}


int
native_present_owned_frame(const NativeNibble *state_, Item bitmap_, const u32 *colors32_)
{
  const Bitmap *bitmap = GameOwnedLevelDrawBitmap(bitmap_);
  const u32 *group_table = NULL;
  u32 aligned;
  int repeat;
  u32 *bits;
  u32 row;
  u32 address;

  if((bitmap == NULL) || !_present_can_store(state_, colors32_))
    return 0;
  // Match the row helper's phase fragment and complete-quad alignment peel.
  aligned = ((state_->page_origin + (state_->phase != 0U) + 1U) & ~1U);
  repeat = _present_repeat_workload((state_->shadow + aligned), (state_->high + aligned));
  if(g_GROUP_TABLE && state_->shadow == g_GROUP_LOW && state_->high == g_GROUP_HIGH &&
     _present_group_workload(state_->high + aligned))
    {
      _present_refresh_group_table(colors32_);
      group_table = g_GROUP_TABLE;
    }
  bits = (u32 *)bitmap->bm_Buffer;
  address = state_->page_origin;
  for(row = 0; row < (NATIVE_PRESENT_WORLD_ROWS - 1U); row += 2)
    {
      _present_row_pair(bits, state_, address, state_->phase, colors32_, group_table, repeat);
      bits += NATIVE_PRESENT_WIDTH;
      address += (2U * NATIVE_PRESENT_HISTORY_STRIDE);
    }
  _present_world_hud_pair(bits, state_, address, colors32_);
  _present_hud_pairs((bits + NATIVE_PRESENT_WIDTH), state_, colors32_);
  return 1;
}
