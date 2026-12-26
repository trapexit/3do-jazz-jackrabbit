// Shares full source indices with RGB and updates retained LOW4/HIGH4 together.
#include "bonus_native_history.h"
#include "bonus_ground_pair.h"

#include "native_history.h"

#include "assert.h"
#include "stdio.h"
#include "string.h"
#if defined(__CC_NORCROFT)
#include "game.h"
#else
#include "stdlib.h"
#endif

enum
  {
    NATIVE_PAGE_BYTES = 0x4440,
    NATIVE_PITCH_BYTES = 84,
    NATIVE_RECORD_WORDS = 8,
    NATIVE_FIRST_BAND = 0x41a0,
    NATIVE_FIRST_BAND_END = 0x4590,
    NATIVE_FLOOR_FIRST_ROW = 171,
    NATIVE_FLOOR_LAST_ROW = NATIVE_FLOOR_FIRST_ROW + BONUS_NATIVE_FLOOR_ROWS - 1,
    NATIVE_NO_FLOOR = 3,
    NATIVE_BANK_BYTES = 161022,
    NATIVE_MASK_MAX_WIDTH = 19,
    NATIVE_MASK_MAX_HEIGHT = 88
  };

static
void
_settle(BonusNativeHistory *history_);

// span / 84 for every band span below 1008, without a runtime divide.
static
__inline
u32
_band_row(u32 span_)
{
  assert(span_ < NativeHistory_BAND_WORDS);
  return ((span_ * 49933U) >> 22);
}

// Compact HIGH4 deliberately excludes the fourth FC10 band: water has no owner
// there. Every non-floor retained write uses this compact-offset merge.
static
void
_write_owned(BonusNativeHistory *history_, u16 *word_, u16 low_, u16 high_, u16 mask_)
{
  u32 offset = (u32)(word_ - history_->words);

  // A deferred floor precedes this write in native order when they share a lane.
  if((history_->pending != NULL) && (offset >= NativeHistory_BAND_WORDS) &&
     (offset < 2U * NativeHistory_BAND_WORDS) &&
     ((offset - NativeHistory_BAND_WORDS -
       (_band_row(offset - NativeHistory_BAND_WORDS) * NATIVE_PITCH_BYTES)) <
      BONUS_NATIVE_GROUND_QUARTETS))
    _settle(history_);
  *word_ = (u16)((*word_ & (u16)~mask_) | (low_ & mask_));
  if(offset < (3U * NativeHistory_BAND_WORDS))
    {
      u16 *high = history_->high + offset;
      *high = (u16)((*high & (u16)~mask_) | (high_ & mask_));
    }
  if((offset >= NativeHistory_BAND_WORDS) && (offset < 2U * NativeHistory_BAND_WORDS))
    {
      BonusNativeFloorBatch *batch = history_->floor_batch;
      if((batch != NULL) && (batch->quality != NATIVE_NO_FLOOR))
        {
          u32 span = offset - NativeHistory_BAND_WORDS;
          u32 row = _band_row(span);
          u32 q = span - (row * NATIVE_PITCH_BYTES);

          if(q < BONUS_NATIVE_GROUND_QUARTETS)
            {
              if(!batch->dirty)
                {
                  memset(batch->written, 0, sizeof(batch->written));
                  batch->dirty = 1;
                }
              batch->written[(row * BONUS_NATIVE_GROUND_QUARTETS) + q] |= mask_;
            }
        }
    }
}


static
void
_write(BonusNativeHistory *history_, u16 address_, u16 low_, u16 high_, u16 mask_)
{
  u16 *word;

  assert((history_->words != NULL) && (history_->high != NULL));
  word = native_history_word(history_->words, address_);
  if(word != NULL)
    _write_owned(history_, word, low_, high_, mask_);
}


static
void
_cache(BonusNativeHistory *history_);
static
void
_actors(BonusNativeHistory *history_, NativeBonusState *state_, u16 page_, u16 horizon_page_);
static
void
_hud(BonusNativeHistory *history_, const NativeBonusState *state_, int initial_);
static
void
_text_page(BonusNativeHistory *history_, const char *text_, s16 x_, s16 y_, u16 page_);
static
void
_masked(BonusNativeHistory *history_, u16 sprite_, s16 x_, s16 y_, u16 page_);
static
void
_flush_player(BonusNativeHistory *history_);
static
s16
_scaled(BonusNativeHistory *history_,
        const NativeBonusState *state_,
        const NativeBonusActor *actor_,
        u16 page_);
static
void
_background(BonusNativeHistory *history_, u16 page_);

int
bonus_native_history_init(BonusNativeHistory *history_,
                          const BonusNativeHistoryInit *init_)
{
  const u32 *header;
  u32 address;
  u32 slot;
  const u32 *record;

  assert((history_ != NULL) && (init_ != NULL));
  if((init_->metadata == NULL) ||
     (init_->metadata_bytes < (BONUS_NATIVE_METADATA_HEADER_WORDS * 4U)) ||
     (((u32)init_->metadata & 3U) != 0) || (init_->grid == NULL) || (init_->tiles == NULL))
    return -1;
  if(((init_->words == NULL) != (init_->high == NULL)) ||
     (((u32)init_->words & 3U) != 0) || (((u32)init_->high & 3U) != 0))
    return -1;
  header = (const u32 *)init_->metadata;
  if((header[0] != 0x424e4831U) || (header[1] != 1) ||
     (header[2] != init_->metadata_bytes) || (header[3] != BONUS_NATIVE_SPRITE_COUNT) ||
     (header[4] != (BONUS_NATIVE_METADATA_HEADER_WORDS * 4U)) ||
     (header[5] != ((BONUS_NATIVE_METADATA_HEADER_WORDS * 4U) +
                    (BONUS_NATIVE_SPRITE_COUNT * NATIVE_RECORD_WORDS * 4U))) ||
     (header[6] != NATIVE_BANK_BYTES) || (header[7] != ((header[5] + header[6] + 3) & ~3U)) ||
     (header[8] != (header[7] + 2048)) || (header[9] != (header[8] + 168)) ||
     (header[10] != ((header[9] + 11) & ~3U)) || (header[11] != 30) ||
     ((header[10] + 240) != header[12]) || (header[13] != 16) ||
     (header[14] != 448) || ((header[12] + header[14]) != header[2]) || (header[15] != 0))
    return -1;
  memset(history_, 0, sizeof(*history_));
  history_->words = init_->words;
  history_->high = init_->high;
  history_->records = (const u32 *)(init_->metadata + header[4]);
  history_->bank = (init_->metadata + header[5]);
  history_->sine = (const s16 *)(init_->metadata + header[7]);
  history_->distance = (const u16 *)(init_->metadata + header[8]);
  history_->poses = (init_->metadata + header[9]);
  history_->params = (const u16 *)(init_->metadata + header[10]);
  history_->last_displayed_gems = 1;
  history_->grid = init_->grid;
  history_->tiles = init_->tiles;
  history_->last_hud_seconds = -1;
  history_->sky = (init_->metadata + header[12]);
  history_->horizon[0] = 43;
  history_->horizon[1] = 43;
  for(slot = 0; slot < BONUS_NATIVE_SPRITE_COUNT; slot++)
    {
      record = (history_->records + (slot * NATIVE_RECORD_WORDS));
      if((record[7] > 3) || ((record[4] + record[3]) > header[6]) ||
         ((record[7] == 1) && ((record[5] + (record[2] * 4)) > header[6])) ||
         ((record[7] == 3) && ((record[5] + (record[2] * 4)) > header[6])))
        return -1;
    }

  if(history_->words == NULL)
    return 0;
  for(address = NATIVE_FIRST_BAND; address < NATIVE_FIRST_BAND_END; address++)
    _write(history_, (u16)address, 0, 0, 0xffffU);
  _cache(history_);
  return 0;
}


void
bonus_native_history_index_masks(BonusNativeHistory *history_, u16 *storage_, u32 words_)
{
  u32 end = BONUS_NATIVE_SPRITE_COUNT;
  u32 slot;

  history_->mask_rows = NULL;
  if((history_->words == NULL) || (storage_ == NULL) || (words_ < end))
    return;
  for(slot = 0; slot < BONUS_NATIVE_SPRITE_COUNT; slot++)
    {
      const u32 *record = history_->records + slot * NATIVE_RECORD_WORDS;
      const u8 *mask;
      u32 width = record[0];
      u32 height = record[1];
      u32 cursor = 0;
      u32 y;
      u32 x;

      if(record[7] != 1)
        continue;
      if((width == 0) || (width > NATIVE_MASK_MAX_WIDTH) ||
         (height == 0) || (height > NATIVE_MASK_MAX_HEIGHT) ||
         (record[3] != width * height) || (record[2] > record[3]) ||
         (record[4] > NATIVE_BANK_BYTES - record[3]) ||
         (record[5] > NATIVE_BANK_BYTES - 4U * record[2]) ||
         ((height + 1U) > words_ - end) || ((height + 1U) > 65535U - end))
        return;
      storage_[slot] = (u16)end;
      mask = history_->bank + record[4];
      for(y = 0; y < height; y++)
        {
          storage_[end++] = (u16)cursor;
          for(x = 0; x < width; x++)
            {
              if(*mask > 15U)
                return;
              cursor += (*mask++ != 0);
            }
        }
      if(cursor != record[2])
        return;
      storage_[end++] = (u16)cursor;
    }
  history_->mask_rows = storage_;
}


void
bonus_native_history_initial(BonusNativeHistory *history_, NativeBonusState *state_)
{
  assert((history_ != NULL) && (state_ != NULL));
  _hud(history_, state_, 1);
  bonus_native_history_ground(history_, state_, 1, 0);
  _actors(history_, state_, 0, 1);
}


void
bonus_native_history_frame(BonusNativeHistory *history_, NativeBonusState *state_, u16 quality_)
{
  assert((history_ != NULL) && (state_ != NULL));
  // 3:50d5..52c6 writes both HUD pages before the selected scene page.
  _hud(history_, state_, 0);
  bonus_native_history_ground(history_, state_, quality_, state_->page);
  // Native3916 can begin above row0 after a repeated scaled wall. Negative rows
  // wrap physically into page0's tail or FC10; preserve the preceding code bytes.
  _background(history_, state_->page);
  // Source0db5 shadow stops at170, and3ecf effect at34: neither reaches a band.
  _actors(history_, state_, state_->page, state_->page);
}


void
bonus_native_ground_init(BonusNativeGround *ground_,
                         const BonusNativeHistory *history_,
                         const NativeBonusState *state_,
                         u16 quality_)
{
  assert((ground_ != NULL) && (history_ != NULL) && (state_ != NULL));
  assert((state_->zoom >= 400) && (state_->zoom <= 600));
  assert(quality_ <= 2U);
  ground_->grid = history_->grid;
  ground_->tiles = history_->tiles;
  ground_->distance = history_->distance;
  // All three original ground variants mask theta, even the spin value512.
  ground_->a = (history_->sine[((state_->angle & 511U) * 2U)] / state_->zoom);
  ground_->b = (history_->sine[(((state_->angle + 128U) & 511U) * 2U)] / state_->zoom);
  ground_->center_x = ((state_->pos_x << 5) + 0x00800000U);
  ground_->center_y = ((state_->pos_y << 5) + 0x00800000U);
  ground_->anchor_x = ((state_->pos_x >> 11) & 8191U);
  ground_->anchor_y = ((state_->pos_y >> 11) & 8191U);
  ground_->sample_shift = ((quality_ == 1U) ? 1U : 2U);
}


void
bonus_native_ground_row(const BonusNativeGround *ground_,
                        BonusNativeGroundRow *row_,
                        u32 y_)
{
  BonusNativeGroundProjection projection;

  assert(row_ != NULL);
  _bonus_native_ground_project(ground_, &projection, y_);
  row_->step_cx = (s16)projection.step_cx;
  row_->step_dx = (s16)projection.step_dx;
  row_->sample_cx = (s16)(projection.step_cx >> ground_->sample_shift);
  row_->sample_dx = (s16)(projection.step_dx >> ground_->sample_shift);
  row_->cx = (u16)projection.cx;
  row_->dx = (u16)projection.dx;
}


u16
bonus_native_actor_order(const NativeBonusState *state_, u16 *order_, u32 capacity_)
{
  u16 count;
  u16 i;
  u16 j;
  u16 value;
  u16 depth;
  u16 preceding_depth;

  assert((state_ != NULL) && (order_ != NULL));
  count = state_->actor_count;
  assert((count <= BONUS_NATIVE_ACTOR_LIMIT) && (capacity_ > count));
  for(i = 0; i <= count; i++)
    order_[i] = i;
  for(i = 1; i <= count; i++)
    {
      value = order_[i];
      depth = ((value == count) ? BONUS_NATIVE_PLAYER_DEPTH :
               (u16)state_->actors[value].projection.depth);
      j = i;
      while(j > 0)
        {
          preceding_depth = ((order_[(j - 1)] == count) ? BONUS_NATIVE_PLAYER_DEPTH :
                             (u16)state_->actors[order_[(j - 1)]].projection.depth);
          if(preceding_depth >= depth)
            break;
          order_[j] = order_[(j - 1)];
          j--;
        }

      order_[j] = value;
    }

  return (u16)(count + 1U);
}


void
bonus_ground_bad_tile(void)
{
#if defined(__CC_NORCROFT)
  game_asset_panic("Jazz/Bonus", "floor tile index");
  for(;;)
    {
    }
#else
  fputs("required asset Jazz/Bonus phase=floor tile index\n", stderr);
  exit(1);
#endif
}


static
__inline
void
_floor_merge(u16 *low_, u16 *high_, u16 low, u16 high, u16 mask_)
{
  *low_ = (u16)((*low_ & mask_) | (low & (u16)~mask_));
  *high_ = (u16)((*high_ & mask_) | (high & (u16)~mask_));
}


// Materialize the floor itself, excluding the four gutter words in each row.
static
void
_ground(BonusNativeHistory *history_, const BonusNativeGround *ground_,
        u16 quality_, const u16 *written_)
{
  BonusNativeGroundRow scan;
  u32 row;
  u8 index = 0;
  u16 pixel_cx;
  u16 pixel_dx;
  u16 packed;
  u16 high;
  u32 q;
  u32 plane;

  if(quality_ == 1U)
    {
      /* Page 1 row 171 starts at 0x7c5c, the start of retained band 1.
       * Its 12 rows have 84 addresses each: write 80, preserve the 4 gutters. */
      for(row = NATIVE_FLOOR_FIRST_ROW; row <= NATIVE_FLOOR_LAST_ROW; row++)
        {
          BonusGroundPairRow pair_row;
          u32 offset = NativeHistory_BAND_WORDS + (row - NATIVE_FLOOR_FIRST_ROW) * NATIVE_PITCH_BYTES;
          u16 *low = history_->words + offset;
          u16 *hi = history_->high + offset;
          _bonus_pair_row(ground_, &pair_row, row);
#if defined(__CC_NORCROFT)
          if((((u32)low | (u32)hi | (u32)written_) & 3U) == 0U &&
             _bonus_arm_floor_admitted(ground_, &pair_row))
            {
              u32 result = bonus_floor_retained_row_armv3(low, hi, ground_, &pair_row, written_);
              if(result != BONUS_ARM_FLOOR_FALLBACK)
                {
                  if(result != BONUS_ARM_FLOOR_SAMPLED)
                    {
                      bonus_ground_bad_tile();
                      return;
                    }
                  if(written_ != NULL)
                    written_ += BONUS_NATIVE_GROUND_QUARTETS;
                  continue;
                }
            }
#endif
          if(written_ == NULL)
            for(q = 0; q < BONUS_NATIVE_GROUND_QUARTETS; q++)
              {
                u32 pair = _bonus_next_pair(ground_, &pair_row);
                low[q] = (u16)((pair & 0x0f0fU) * 17U);
                hi[q] = (u16)(((pair >> 4) & 0x0f0fU) * 17U);
              }
          else
            {
              for(q = 0; q < BONUS_NATIVE_GROUND_QUARTETS; q++)
                {
                  u32 pair = _bonus_next_pair(ground_, &pair_row);
                  _floor_merge(low + q, hi + q, (u16)((pair & 0x0f0fU) * 17U),
                               (u16)(((pair >> 4) & 0x0f0fU) * 17U), written_[q]);
                }
              written_ += BONUS_NATIVE_GROUND_QUARTETS;
            }
        }
      return;
    }
  for(row = NATIVE_FLOOR_FIRST_ROW; row <= NATIVE_FLOOR_LAST_ROW; row++)
    {
      u32 offset = NativeHistory_BAND_WORDS + (row - NATIVE_FLOOR_FIRST_ROW) * NATIVE_PITCH_BYTES;
      bonus_native_ground_row(ground_, &scan, row);
      for(q = 0; q < BONUS_NATIVE_GROUND_QUARTETS; q++)
        {
          packed = 0;
          high = 0;
          pixel_cx = scan.cx;
          pixel_dx = scan.dx;
          for(plane = 0; plane < 4; plane++)
            {
              if((plane == 0) || (quality_ >= 2))
                {
                  index = bonus_native_ground_index(ground_, pixel_cx, pixel_dx);
                  pixel_cx = (u16)(pixel_cx + scan.sample_cx);
                  pixel_dx = (u16)(pixel_dx + scan.sample_dx);
                }

              packed |= (u16)((index & 15U) << (plane * 4));
              high |= (u16)((index >> 4) << (plane * 4));
            }

          if(written_ != NULL)
            _floor_merge(history_->words + offset + q, history_->high + offset + q,
                         packed, high, written_[q]);
          else
            {
              history_->words[offset + q] = packed;
              history_->high[offset + q] = high;
            }
          scan.cx = (u16)(scan.cx + scan.step_cx);
          scan.dx = (u16)(scan.dx + scan.step_dx);
        }
      if(written_ != NULL)
        written_ += BONUS_NATIVE_GROUND_QUARTETS;
    }
}


// Replays a deferred end in native order: lone-player stamp, then floor merge.
static
void
_settle(BonusNativeHistory *history_)
{
  BonusNativeFloorBatch *batch = history_->pending;
  BonusNativeFloorBatch *active = history_->floor_batch;
  u16 quality;
  u16 sprite;

  if(batch == NULL)
    return;
  history_->pending = NULL;
  quality = batch->quality;
  // The stamp's lanes join the deferred floor's written mask.
  history_->floor_batch = batch;
  batch->quality = history_->pending_quality;
  sprite = batch->player_sprite;
  if(sprite != BONUS_NATIVE_SPRITE_COUNT)
    {
      batch->player_sprite = BONUS_NATIVE_SPRITE_COUNT;
      _masked(history_, sprite, 31, batch->player_y, 1);
    }
  _ground(history_, &batch->ground, batch->quality, batch->dirty ? batch->written : NULL);
  batch->quality = quality;
  history_->floor_batch = active;
}


// A newer floor rewrites every lane of a deferred one, including its stamp.
static
void
_drop_pending(BonusNativeHistory *history_)
{
  if(history_->pending == NULL)
    return;
  history_->pending->player_sprite = BONUS_NATIVE_SPRITE_COUNT;
  history_->pending = NULL;
}

void
bonus_native_history_ground(BonusNativeHistory *history_,
                            const NativeBonusState *state_,
                            u16 quality_,
                            u16 page_)
{
  BonusNativeGround ground;
  BonusNativeFloorBatch *batch = history_->floor_batch;

  assert((state_->zoom >= 400) && (state_->zoom <= 600));
  assert(page_ <= 1);
  if((history_->words == NULL) || (page_ == 0))
    return;
  _drop_pending(history_);
  if(batch == NULL)
    {
      bonus_native_ground_init(&ground, history_, state_, quality_);
      _ground(history_, &ground, quality_, NULL);
    }
  else
    {
      // A new floor replaces the previous floor and all earlier writes to its lanes.
      bonus_native_ground_init(&batch->ground, history_, state_, quality_);
      batch->quality = quality_;
      batch->dirty = 0;
      batch->player_sprite = BONUS_NATIVE_SPRITE_COUNT;
    }
}


void
bonus_native_history_begin(BonusNativeHistory *history_, BonusNativeFloorBatch *batch_)
{
  assert((history_->floor_batch == NULL) && (batch_ != NULL));
  assert((history_->pending == NULL) || (history_->pending == batch_));
  batch_->quality = NATIVE_NO_FLOOR;
  // A deferred floor keeps its lone-player stamp until settled or replaced.
  if(history_->pending != batch_)
    batch_->player_sprite = BONUS_NATIVE_SPRITE_COUNT;
  history_->floor_batch = batch_;
}


void
bonus_native_history_end(BonusNativeHistory *history_)
{
  BonusNativeFloorBatch *batch = history_->floor_batch;

  if(batch == NULL)
    return;
  history_->floor_batch = NULL;
  // Defer this batch's floor and stamp; the next floor normally replaces both.
  if(batch->quality != NATIVE_NO_FLOOR)
    {
      history_->pending = batch;
      history_->pending_quality = batch->quality;
    }
}


void
bonus_native_history_settle(BonusNativeHistory *history_)
{
  assert(history_->floor_batch == NULL);
  _settle(history_);
}


void
bonus_native_history_text(BonusNativeHistory *history_, const char *text_, s16 x_, s16 y_)
{
  assert((history_ != NULL) && (text_ != NULL));
  if(history_->words == NULL)
    return;
  _flush_player(history_);
  _text_page(history_, text_, x_, y_, 1);
  _text_page(history_, text_, x_, y_, 0);
}


static
void
_cache(BonusNativeHistory *history_)
{
  const u32 *record;
  static const u32 starts[] =
    {
      0xb718U,
      0xfc10U
    };
  u32 slot;
  u32 band;
  u32 first;
  u32 last;
  u32 byte;
  u32 plane;
  u16 packed;
  u16 high;
  u8 index;

  for(slot = 0; slot < BONUS_NATIVE_SPRITE_COUNT; slot++)
    {
      record = (history_->records + (slot * NATIVE_RECORD_WORDS));
      if(record[7] != 1)
        continue;
      for(band = 0; band < 2; band++)
        {
          first = ((record[6] > starts[band]) ? record[6] : starts[band]);
          last = (record[6] + record[2]);
          if(last > (starts[band] + 1008U))
            last = (starts[band] + 1008U);
          for(byte = first; byte < last; byte++)
            {
              packed = 0;
              high = 0;
              for(plane = 0; plane < 4; plane++)
                {
                  index = history_->bank[(record[5] + (plane * record[2]) +
                                          (byte - record[6]))];
                  packed |= (u16)((index & 15U) << (plane * 4));
                  high |= (u16)((index >> 4) << (plane * 4));
                }

              _write(history_, (u16)byte, packed, high, 0xffffU);
            }
        }
    }
}


static
void
_pixel(BonusNativeHistory *history_, u16 address_, u32 plane_, u8 index_)
{
  u32 shift = (plane_ * 4U);

  assert(plane_ < 4U);
  _write(history_, address_, (u16)((index_ & 15U) << shift),
         (u16)((index_ >> 4) << shift), (u16)(15U << shift));
}


typedef char NativeMaskBandWholeRows[
  (NativeHistory_BAND_WORDS % NATIVE_PITCH_BYTES == 0) ? 1 : -1];


static
__inline
u16 *
_masked_band(BonusNativeHistory *history_, u16 first_, u32 span_, s32 *start_)
{
  u32 band;

  /* Admitted masks span at most 7327 words, shorter than any gap between
     bands on the 16-bit ring. Accept at most one relative start in
     [1 - band words, span), including a mask wrapping after FC10. */
  for(band = 0; band < NativeHistory_BANDS; band++)
    {
      u16 delta = (u16)(g_NATIVE_HISTORY_STARTS[band] - first_);
      /* Bias the modular window to zero, then sign-extend only a hit. */
      if((u16)(delta + NativeHistory_BAND_WORDS - 1) <
         (span_ + NativeHistory_BAND_WORDS - 1))
        {
          *start_ = (s32)delta - ((delta & 0x8000U) ? 0x10000 : 0);
          return history_->words + band * NativeHistory_BAND_WORDS;
        }
    }
  return NULL;
}


static
void
_masked_rows(BonusNativeHistory *history_, const u32 *record_, const u8 *mask_,
             const u16 *rows_, u16 first_)
{
  u32 width = record_[0];
  u32 height = record_[1];
  u32 stride = record_[2];
  const u8 *planes = history_->bank + record_[5];
  s32 start;
  u16 *band = _masked_band(history_, first_, (height - 1) * NATIVE_PITCH_BYTES + width,
                           &start);
  u32 end;
  u32 phase;
  u32 last;
  s32 first_row;
  s32 row;
  u32 y;

  if(band == NULL)
    return;

  /* Both physical band edges have the same mask-row phase: the band is
     exactly 12 pitches. Select only rows with [row, row + width) overlapping
     the band. last is exclusive; row below is relative to the band start. */
  end = (u32)(start + NativeHistory_BAND_WORDS);
  last = end / NATIVE_PITCH_BYTES;
  phase = end - last * NATIVE_PITCH_BYTES;
  first_row = (s32)last - (NativeHistory_BAND_WORDS / NATIVE_PITCH_BYTES) + (phase >= width);
  last += (phase != 0);
  if(last > height)
    last = height;
  y = (first_row > 0) ? (u32)first_row : 0;
  row = (s32)(y * NATIVE_PITCH_BYTES) - start;
  mask_ += y * width;
  for(; y < last; y++, row += NATIVE_PITCH_BYTES, mask_ += width)
    {
      u32 left = (row < 0) ? (u32)-row : 0;
      u32 right = (u32)(NativeHistory_BAND_WORDS - row);
      u32 cursor = rows_[y];
      u16 *word = band + (row + (s32)left);
      u32 x;

      if(right > width)
        right = width;
      for(x = 0; x < left; x++)
        cursor += (mask_[x] != 0);
      for(; x < right; x++, word++)
        {
          u32 bits = mask_[x];
          u16 low = 0;
          u16 high = 0;
          u16 coverage = 0;
          u32 shift = 0;
          u32 source = cursor;

          if(bits == 0)
            continue;
          do
            {
              if(bits & 1U)
                {
                  u32 index = planes[source];
                  low |= (u16)((index & 15U) << shift);
                  high |= (u16)((index >> 4) << shift);
                  coverage |= (u16)(15U << shift);
                }
              shift += 4;
              source += stride;
              bits >>= 1;
            }
          while(bits != 0);
          _write_owned(history_, word, low, high, coverage);
          cursor++;
        }
    }
}


static
void
_masked(BonusNativeHistory *history_, u16 sprite_, s16 x_, s16 y_, u16 page_)
{
  const u32 *record = (history_->records + (sprite_ * NATIVE_RECORD_WORDS));
  const u8 *mask = (history_->bank + record[4]);
  u32 quartet;
  u32 cursor = 0;
  u32 plane;
  u16 address;

  assert(sprite_ < BONUS_NATIVE_SPRITE_COUNT);
  if((history_->words == NULL) || (record[7] != 1))
    return;
  if(history_->mask_rows != NULL)
    {
      u16 first = (u16)(((s32)page_ * NATIVE_PAGE_BYTES) + x_ +
                        ((s32)y_ * NATIVE_PITCH_BYTES));
      _masked_rows(history_, record, mask, history_->mask_rows + history_->mask_rows[sprite_],
                   first);
      return;
    }
#ifdef NDEBUG
  /* Leave the mask coverage assertion below active in diagnostic builds.
     Bound the rectangle to one VGA ring before multiplying its dimensions. */
  if((record[0] != 0) && (record[0] <= NATIVE_PITCH_BYTES) &&
     (record[1] != 0) && (record[1] <= (0x10000U / NATIVE_PITCH_BYTES)) &&
     (record[3] == (record[0] * record[1])))
    {
      u16 first = (u16)(((s32)page_ * NATIVE_PAGE_BYTES) + x_ +
                        ((s32)y_ * NATIVE_PITCH_BYTES));
      u32 count = (((record[1] - 1) * NATIVE_PITCH_BYTES) + record[0]);

      /* The span includes gaps between mask rows; only reject if all miss. */
      if(!native_history_span_intersects(first, count))
        return;
    }
#endif
  for(quartet = 0; quartet < record[3]; quartet++)
    {
      if(mask[quartet] == 0)
        continue;
      address = (u16)((page_ * NATIVE_PAGE_BYTES) + x_ + ((y_ + (quartet / record[0])) * NATIVE_PITCH_BYTES) + (quartet % record[0]));
      if(native_history_const_word(history_->words, address) == NULL)
        {
          cursor++;
          continue;
        }
      for(plane = 0; plane < 4; plane++)
        if((mask[quartet] & (1U << plane)) != 0)
          _pixel(history_, address, plane, history_->bank[(record[5] + (plane * record[2]) + cursor)]);
      cursor++;
    }

  assert(cursor == record[2]);
}


static
void
_flush_player(BonusNativeHistory *history_)
{
  BonusNativeFloorBatch *batch = history_->floor_batch;

  if((batch != NULL) && (batch->player_sprite != BONUS_NATIVE_SPRITE_COUNT))
    {
      // A deferred stamp precedes this caller's writes in native order.
      if((history_->pending == batch) && (batch->quality == NATIVE_NO_FLOOR))
        {
          _settle(history_);
          return;
        }
      _masked(history_, batch->player_sprite, 31, batch->player_y, 1);
      batch->player_sprite = BONUS_NATIVE_SPRITE_COUNT;
    }
}


static
int
_defer_lone_player(BonusNativeHistory *history_, u16 sprite_, s16 y_, u16 page_)
{
  BonusNativeFloorBatch *batch = history_->floor_batch;
  const u32 *record;

  if((batch == NULL) || (history_->mask_rows == NULL) || (y_ < 4))
    return 0;
  assert(sprite_ < BONUS_NATIVE_SPRITE_COUNT);
  record = history_->records + sprite_ * NATIVE_RECORD_WORDS;
  // Indexed masks are at most 19 words wide at x31, inside the floor's
  // 80 active words. Rows 4..182 miss on page zero and touch only the
  // floor on page one, without wrapping into another retained band.
  if(record[7] != 1 || y_ + (s32)record[1] > NATIVE_FLOOR_LAST_ROW + 1)
    return 0;
  if(page_ != 0)
    {
      assert(batch->player_sprite == BONUS_NATIVE_SPRITE_COUNT);
      batch->player_sprite = sprite_;
      batch->player_y = y_;
    }
  return 1;
}


static
s16
_scaled(BonusNativeHistory *history_,
        const NativeBonusState *state_,
        const NativeBonusActor *actor_,
        u16 page_)
{
  const u32 *record = (history_->records + (actor_->sprite * NATIVE_RECORD_WORDS));
  s32 variant;
  s32 width;
  s32 height;
  s32 bottom;
  s32 repeat;
  u32 x;
  u32 y;
  u32 source_x;
  u32 source_y;
  u8 pixel;
  s32 address;
  s32 first;
  u32 row_words;
  u32 span;
  u32 x_step = 0;
  u32 y_step = 0;
  int sampled = 0;
  u32 source_row;
  u32 phase;
  u32 word;
  u16 low;
  u16 high;
  u16 mask;

  if((record[7] != 2) && (actor_->repeat == 255))
    {
      _masked(history_, actor_->sprite, actor_->projection.x, actor_->projection.y, page_);
      return 32767;
    }
  if(record[7] != 2)
    return 32767;
  variant = 0;
  if(actor_->projection.depth >= 100)
    variant = ((actor_->projection.depth + ((600 - state_->zoom) / 2)) / 16);
  if(variant > 31)
    variant = 31;
  if(variant < 0)
    variant = 0;
  variant = (32 - variant);
  width = (((variant * record[0]) / 10) + 1);
  height = (((variant * record[1]) / 10) + 1);
  if((actor_->projection.x + width) > 336)
    return 32767;
  phase = ((u32)actor_->projection.x & 3U);
  row_words = ((((phase + (u32)width) - 1U) >> 2) + 1U);
  span = 0;
  if((height > 0) && (height <= NATIVE_PITCH_BYTES) && (row_words <= NATIVE_PITCH_BYTES))
    span = ((((u32)height - 1U) * NATIVE_PITCH_BYTES) + row_words);

  first = (((s32)page_ * NATIVE_PAGE_BYTES) +
           ((actor_->projection.x >> 2) - ((width - 1) >> 4)));
  bottom = actor_->projection.y;
  for(repeat = 0; (repeat <= actor_->repeat) && (bottom > 60); repeat++)
    {
      // The modular envelope includes all source rows and the gaps between them.
      address = (first + ((bottom - height) * NATIVE_PITCH_BYTES));
      if((history_->words == NULL) ||
         ((span != 0U) && !native_history_span_intersects((u16)address, span)))
        {
          bottom -= height;
          continue;
        }

      if(!sampled)
        {
          x_step = ((record[0] << 16) / width);
          y_step = ((record[1] << 16) / height);
          sampled = 1;
        }

      for(y = 0; y < (u32)height; y++, address += NATIVE_PITCH_BYTES)
        {
          if(!native_history_span_intersects((u16)address, row_words))
            continue;
          source_y = ((y * y_step) >> 16);
          source_row = (record[5] + (source_y * record[0]));
          // Merge each physical word's opaque planes into one write.
          source_x = 0;
          word = 0;
          low = 0;
          high = 0;
          mask = 0;
          for(x = 0; x < (u32)width; x++, source_x += x_step)
            {
              u32 slot = (phase + x);
              u32 shift;

              if((slot >> 2) != word)
                {
                  if(mask != 0U)
                    _write(history_, (u16)(address + (s32)word), low, high, mask);
                  word = (slot >> 2);
                  low = 0;
                  high = 0;
                  mask = 0;
                }

              pixel = history_->bank[(source_row + (source_x >> 16))];
              // Original compiler4:040f compares against caller3:0607 key0.
              if(pixel == 0)
                continue;
              shift = ((slot & 3U) * 4U);
              low |= (u16)((pixel & 15U) << shift);
              high |= (u16)((pixel >> 4) << shift);
              mask |= (u16)(15U << shift);
            }

          if(mask != 0U)
            _write(history_, (u16)(address + (s32)word), low, high, mask);
        }

      bottom -= height;
    }

  return (s16)bottom;
}


static
void
_actors(BonusNativeHistory *history_, NativeBonusState *state_, u16 page_, u16 horizon_page_)
{
  u16 order[BONUS_NATIVE_ACTOR_LIMIT + 1];
  u16 count;
  u16 i;
  s16 bottom;
  s16 horizon = (s16)(94 + state_->y_offset);

  if((state_->actor_count == 0) &&
     _defer_lone_player(history_, state_->player_sprite, horizon, page_))
    {
      history_->horizon[horizon_page_] = horizon;
      state_->horizon[horizon_page_] = horizon;
      return;
    }
  _flush_player(history_);
  count = bonus_native_actor_order(state_, order, (BONUS_NATIVE_ACTOR_LIMIT + 1U));

  for(i = 0; i < count; i++)
    {
      if(order[i] == state_->actor_count)
        _masked(history_, state_->player_sprite, 31, (s16)(94 + state_->y_offset), page_);
      else
        {
          bottom = _scaled(history_, state_, &state_->actors[order[i]], page_);
          if(bottom < horizon)
            horizon = bottom;
        }
    }
  history_->horizon[horizon_page_] = horizon;
  state_->horizon[horizon_page_] = horizon;
}

static
void
_background(BonusNativeHistory *history_, u16 page_)
{
  s32 row = history_->horizon[page_];
  u32 q;
  u16 packed;
  u8 index;

  if(history_->words == NULL)
    return;
  // Every shipped scaled source is at most23 pixels high, hence native B>=-13.
  // Retain16 preceding CS rows so even the instruction bytes are original indices.
  assert(row >= -16);
  if(row < 4)
    _flush_player(history_);
  for(; row < 4; row++)
    for(q = 0; q < NATIVE_PITCH_BYTES; q++)
      {
        index = history_->sky[(((row + 16) * 4) + (q & 3U))];
        packed = (u16)((index & 15U) * 0x1111U);
        _write(history_, (u16)((page_ * NATIVE_PAGE_BYTES) +
                              (row * NATIVE_PITCH_BYTES) + q),
               packed, (u16)((index >> 4) * 0x1111U), 0xffffU);
      }
}



static
void
_text_page(BonusNativeHistory *history_, const char *text_, s16 x_, s16 y_, u16 page_)
{
  const u32 *record;
  u32 glyph;
  u32 x;
  u32 y;
  u32 stride;
  u32 plane;
  u32 byte;
  u8 index;
  u16 address;
  unsigned char ch;

  while(*text_ != 0)
    {
      ch = (unsigned char)*text_++;
      if((ch >= '0') && (ch <= '9'))
        glyph = (26U + ch - '0');
      else if((ch >= 'a') && (ch <= 'z'))
        glyph = (ch - 'a');
      else if((ch >= 'A') && (ch <= 'Z'))
        glyph = (ch - 'A');
      else if(ch == ':')
        glyph = 36;
      else if(ch == '!')
        glyph = 37;
      else if(ch == '/')
        glyph = 38;
      else if(ch == '.')
        glyph = 39;
      else
        {
          x_ += 12;
          continue;
        }

      record = (history_->records + ((51 + glyph) * NATIVE_RECORD_WORDS));
      stride = (record[2] / record[1]);
      for(y = 0; y < record[1]; y++)
        {
          // Rows whose physical span misses every retained band write nothing.
          u32 first = (x_ + 0U) >> 2;
          u32 last = (x_ + (stride * 4U) - 1U) >> 2;

          if((stride == 0U) ||
             !native_history_span_intersects(
               (u16)((page_ * NATIVE_PAGE_BYTES) + ((y_ + y) * NATIVE_PITCH_BYTES) + first),
               (last - first) + 1U))
            continue;
          for(x = 0; x < (stride * 4); x++)
            {
              plane = (x & 3U);
              byte = ((y * stride) + (x >> 2));
              index = history_->bank[(record[5] + (plane * record[2]) + byte)];
              if(index == 254)
                continue;
              address = (u16)((page_ * NATIVE_PAGE_BYTES) + ((y_ + y) * NATIVE_PITCH_BYTES) + ((x_ + x) >> 2));
              _pixel(history_, address, ((x_ + x) & 3U), index);
            }
        }

      x_ = (s16)(x_ + record[0]);
    }
}


static
void
_hud(BonusNativeHistory *history_, const NativeBonusState *state_, int initial_)
{
  char text[24];
  s16 seconds = state_->last_hud_seconds;

  if(initial_)
    seconds = state_->time_seconds;
  if(initial_ || (seconds != history_->last_hud_seconds))
    {
      text[0] = (char)('0' + (seconds / 60));
      text[1] = ':';
      text[2] = (char)('0' + ((seconds % 60) / 10));
      text[3] = (char)('0' + (seconds % 10));
      text[4] = 0;
      bonus_native_history_text(history_, text, 230, 0);
      history_->last_hud_seconds = seconds;
    }

  if(!initial_ && (history_->last_displayed_gems != state_->displayed_gems))
    {
      sprintf(text, "!%02u/%02u", (unsigned int)state_->displayed_gems, (unsigned int)state_->target_gems);
      bonus_native_history_text(history_, text, 0, 0);
      history_->last_displayed_gems = state_->displayed_gems;
    }
}
