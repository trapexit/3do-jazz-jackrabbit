// Owns the retail camera-addressed palette effects and their pure state key.

#include "environment.h"

#include "assert.h"
#include "stddef.h"

enum
  {
    Environment_GRID_EFFECT = 8,
    Environment_DIAGONAL_EFFECT = 9,
    Environment_CYCLE_EFFECT = 10,
    Environment_EFFECT_SHIFT = 16,
    Environment_PHASE_SHIFT = 8,
    Environment_GRID_CAMERA_SHIFT = 2,
    Environment_GRID_BITS = 3,
    Environment_GRID_MASK = 7,
    Environment_RING_MASK = 31,
    Environment_RING_COLORS = 32,
    Environment_MAIN_START = 128,
    Environment_SECOND_START = 160,
    Environment_THIRD_START = 192,
    Environment_NATIVE_WORD_MASK = 65535
  };

static
u32
_source_index(u32 effect_, u32 destination_, u32 key_);

static
void
_apply_ring(u16 *palette_, const u16 *source_, u32 start_, u32 phase_);


u32
EnvironmentPaletteKey(u32 effect_, s32 camera_x_, s32 camera_y_, u32 native_tick_)
{
  u32 x = (((u32)camera_x_) & Environment_NATIVE_WORD_MASK);
  u32 y = (((u32)camera_y_) & Environment_NATIVE_WORD_MASK);
  u32 key = ((native_tick_ & Environment_RING_MASK) << Environment_PHASE_SHIFT);

  if((effect_ < Environment_GRID_EFFECT) || (effect_ > Environment_CYCLE_EFFECT))
    return 0;
  if(effect_ == Environment_GRID_EFFECT)
    key |= ((((y >> Environment_GRID_CAMERA_SHIFT) & Environment_GRID_MASK) <<
             Environment_GRID_BITS) |
            ((x >> Environment_GRID_CAMERA_SHIFT) & Environment_GRID_MASK));
  else if(effect_ == Environment_DIAGONAL_EFFECT)
    key |= (((x >> 1) + y) & Environment_RING_MASK);

  return ((effect_ << Environment_EFFECT_SHIFT) | key);
}


void
EnvironmentApplyPalette(u16 *palette_, const u16 *source_, u32 key_)
{
  u32 effect = (key_ >> Environment_EFFECT_SHIFT);
  u32 destination;
  u32 end = Environment_THIRD_START;
  u32 source;

  assert(palette_ != NULL);
  assert(source_ != NULL);
  if(key_ == 0)
    return;

  assert((effect >= Environment_GRID_EFFECT) && (effect <= Environment_CYCLE_EFFECT));
  if(effect != Environment_GRID_EFFECT)
    end = Environment_SECOND_START;

  // Native6:01df..027a writes a camera-permuted8x8 palette square;
  // 0307..036b writes a32-entry diagonal ring. Both read the saved main
  // palette at DS517c, not either sky palette at487c/4b7c.
  for(destination = Environment_MAIN_START; destination < end; destination++)
    {
      source = _source_index(effect, destination, key_);
      palette_[(destination - Environment_FIRST_INDEX)] =
        source_[(source - Environment_SOURCE_FIRST_INDEX)];
    }

  // Native6:0283..02d6 and039c..04db rotate whole32-color rings from
  // the immutable main palette. They do not use the overwritten16-color wrap.
  _apply_ring(palette_, source_, Environment_THIRD_START, (key_ >> Environment_PHASE_SHIFT));
  if(effect != Environment_GRID_EFFECT)
    _apply_ring(palette_, source_, Environment_SECOND_START, (key_ >> Environment_PHASE_SHIFT));
}


static
u32
_source_index(u32 effect_, u32 destination_, u32 key_)
{
  u32 index = (destination_ - Environment_MAIN_START);
  u32 column;
  u32 row;

  if(effect_ == Environment_GRID_EFFECT)
    {
      column = ((index - key_) & Environment_GRID_MASK);
      row = (((index >> Environment_GRID_BITS) -
              (key_ >> Environment_GRID_BITS)) & Environment_GRID_MASK);
      return ((Environment_MAIN_START + (row << Environment_GRID_BITS)) + column);
    }

  if(effect_ == Environment_DIAGONAL_EFFECT)
    return (Environment_MAIN_START + ((index - key_) & Environment_RING_MASK));

  return (Environment_MAIN_START +
          ((index + (key_ >> Environment_PHASE_SHIFT)) & Environment_RING_MASK));
}


static
void
_apply_ring(u16 *palette_, const u16 *source_, u32 start_, u32 phase_)
{
  u32 index;
  u32 source;

  assert((start_ == Environment_SECOND_START) || (start_ == Environment_THIRD_START));
  for(index = 0; index < Environment_RING_COLORS; index++)
    {
      source = (start_ + ((index + phase_) & Environment_RING_MASK));
      palette_[((start_ - Environment_FIRST_INDEX) + index)] =
        source_[(source - Environment_SOURCE_FIRST_INDEX)];
    }
}
