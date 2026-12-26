// Repairs the single physical ring endpoint visible to canonical P0.

#include "native_painter_seam.h"

#include "types_null.h"

#include "assert.h"

// Screen and orb geometry match GAME_SCREEN_W/HW_BACKGROUND_ROWS and
// HW_ORB_Y/NativeHw_ORB_ROWS in the dry hardware compositor.
enum PainterSeamLayout
{
  PainterSeam_RING_BEGIN = 0x0ad4,
  PainterSeam_RING_END   = 0x4590,
  PainterSeam_RING_STEP  = (PainterSeam_RING_END - PainterSeam_RING_BEGIN),
  PainterSeam_NEXT_END   = (PainterSeam_RING_END + PainterSeam_RING_STEP),
  PainterSeam_PITCH      = 84,
  PainterSeam_WIDTH      = 320,
  PainterSeam_ROWS       = 167,
  PainterSeam_LANES      = 4,
  PainterSeam_NIBBLE     = 4,
  PainterSeam_HALF       = 16,
  PainterSeam_ORB_WIDTH  = 32,
  PainterSeam_ORB_TOP    = 20,
  PainterSeam_ORB_ROWS   = 28,
  PainterSeam_ORB_GATE   = 127
};

typedef char PainterSeamStateFits[(sizeof(PainterSeam) <= 16U) ? 1 : -1];
typedef char PainterSeamOneAlias[
  (((PainterSeam_ROWS * PainterSeam_PITCH) < PainterSeam_RING_STEP) &&
   ((PainterSeam_WIDTH / PainterSeam_LANES) < PainterSeam_PITCH)) ? 1 : -1];

static
u32
_painter_seam_index(u32 word_);

void
painter_seam_capture(PainterSeam *seam_,
                     const u16   *low_,
                     const u16   *high_,
                     u32          origin_,
                     u32          phase_)
{
  u32 alias = PainterSeam_RING_BEGIN;
  u32 delta;
  u32 row;
  s32 x;
  s32 first = 0;
  s32 end = PainterSeam_LANES;

  assert(seam_ != NULL);
  assert(phase_ < PainterSeam_LANES);
  assert((origin_ >= PainterSeam_RING_BEGIN) && (origin_ <= PainterSeam_NEXT_END));
  seam_->_length = 0U;
  if(origin_ > PainterSeam_RING_BEGIN)
    alias = ((origin_ <= PainterSeam_RING_END) ? PainterSeam_RING_END : PainterSeam_NEXT_END);

  // Do not fold 4590 or 804C back to 0AD4. P0 reads a linear physical view.
  delta = (alias - origin_);
  if(delta >= (PainterSeam_ROWS * PainterSeam_PITCH))
    return;
  row = (delta / PainterSeam_PITCH);
  x = ((s32)((delta - (row * PainterSeam_PITCH)) * PainterSeam_LANES) - (s32)phase_);
  if(x >= PainterSeam_WIDTH)
    return;
  if(x < 0)
    first = -x;
  if((x + end) > PainterSeam_WIDTH)
    end = (PainterSeam_WIDTH - x);
  assert(low_ != NULL);
  assert(high_ != NULL);
  seam_->_word = ((((u32)high_[alias] << PainterSeam_HALF) | (u32)low_[alias]) >>
                 ((u32)first * PainterSeam_NIBBLE));
  seam_->_x = (u16)(x + first);
  seam_->_y = (u8)row;
  seam_->_length = (u8)(end - first);
}


void
painter_seam_apply(const PainterSeam *seam_,
                   u32               *bits_,
                   const u16         *palette_)
{
  u32 *out;
  u32 word;
  u32 shift;
  u32 keep;
  u32 i;

  assert(seam_ != NULL);
  if(seam_->_length == 0U)
    return;
  assert(bits_ != NULL);
  assert(palette_ != NULL);
  assert((seam_->_y < PainterSeam_ROWS) &&
         ((seam_->_x + seam_->_length) <= PainterSeam_WIDTH));
  out = ((bits_ + ((seam_->_y >> 1) * PainterSeam_WIDTH)) + seam_->_x);
  word = seam_->_word;
  shift = ((seam_->_y & 1U) ? 0U : PainterSeam_HALF);
  keep = ~(0xffffU << shift);
  for(i = 0U; i < seam_->_length; i++, word >>= PainterSeam_NIBBLE)
    out[i] = ((out[i] & keep) | ((u32)palette_[_painter_seam_index(word)] << shift));
}


void
painter_seam_patch_orb(const PainterSeam *seam_,
                       u32               *visible_,
                       s32                orb_x_)
{
  u32 word;
  u32 covered;
  u32 passing = 0U;
  u32 i;
  s32 offset;

  assert(seam_ != NULL);
  if((seam_->_length == 0U) || (seam_->_y < PainterSeam_ORB_TOP) ||
     (seam_->_y >= (PainterSeam_ORB_TOP + PainterSeam_ORB_ROWS)))
    return;
  assert((orb_x_ >= 0) && (orb_x_ <= (PainterSeam_WIDTH - PainterSeam_ORB_WIDTH)));
  offset = ((s32)seam_->_x - orb_x_);
  if((offset >= PainterSeam_ORB_WIDTH) || ((offset + (s32)seam_->_length) <= 0))
    return;
  assert(visible_ != NULL);
  assert(seam_->_length <= PainterSeam_LANES);
  word = seam_->_word;
  covered = ((1U << seam_->_length) - 1U);
  for(i = 0U; i < seam_->_length; i++, word >>= PainterSeam_NIBBLE)
    passing |= ((u32)(_painter_seam_index(word) >= PainterSeam_ORB_GATE) << i);

  if(offset < 0)
    {
      covered >>= (u32)-offset;
      passing >>= (u32)-offset;
    }
  else
    {
      covered <<= (u32)offset;
      passing <<= (u32)offset;
    }

  i = (seam_->_y - PainterSeam_ORB_TOP);
  visible_[i] = ((visible_[i] & ~covered) | passing);
}


static
u32
_painter_seam_index(u32 word_)
{
  return ((word_ & 0x0fU) | ((word_ >> (PainterSeam_HALF - PainterSeam_NIBBLE)) & 0xf0U));
}
