// Owns true RGB6 world palette state and stable live coded-CEL PLUTs.
// Generic scene ramp rotation remains independent of the world fade owner.

#include "palette.h"

#include "assert.h"
#include "string.h"

#define PALETTE_RAMP_COLORS 16U
#define PALETTE_RAMP_COUNT 5U
#define PALETTE_RING_COLORS (PALETTE_RAMP_COLORS - 1U)
#define PALETTE_FIRST_INDEX 112U
#define PALETTE_SECOND_INDEX 192U
#define PALETTE_THREE_CYCLES 3U
#define PALETTE_FIVE_CYCLES 5U
#define PALETTE_MAIN_OFFSET 32U
#define PALETTE_SKY_OFFSET 800U
#define PALETTE_DEEP_SKY_Y 164
#define PALETTE_FADE_ONE 256U
#define PALETTE_RGB6_MAX 63U
#define PALETTE_TNT_DURATION 15U
#define PALETTE_BYTE_LANES 0x00ff00ffU
#define PALETTE_RGB6_WHITE_WORD 0x3f3f3f3fU

static
u32
_palette_uniform_prefix(NativePalette *state_, u32 factor_);

static
void
_palette_publish(NativePalette *state_, u32 first_, u32 count_);

static
s32
_palette_signed_word(s32 value_);

static
void
_palette_initialize_effect(NativePalette *state_, u32 effect_);

static
u32
_rotate_ramps(u16 *palette_, u32 second_start_, u32 native_steps_);

static
u32
_rotation_cycles(u32 shift_);

static
void
_rotate_ramp(u16 *ramp_, u32 shift_, u32 cycles_);

static
void
_rotate_cycle(u16 *ramp_, u32 first_, u32 shift_);

// Reads bounded header fields without requiring host or target pointer alignment.
static
u32
_palette_be32(const u8 *bytes_)
{
  return ((((u32)bytes_[0] << 24U) | ((u32)bytes_[1] << 16U)) |
          (((u32)bytes_[2] << 8U) | bytes_[3]));
}


static
u32
_palette_be16(const u8 *bytes_)
{
  return (((u32)bytes_[0] << 8U) | bytes_[1]);
}


NativePaletteStatus
NativePaletteBind(NativePalette *state_, const void *bytes_, u32 size_)
{
  const u8 *bytes = (const u8 *)bytes_;
  u32 index;

  if((state_ == NULL) || (bytes == NULL))
    return NativePaletteStatus_ARG;
  if(size_ != NativePalette_FILE_BYTES)
    return NativePaletteStatus_FORMAT;
  if((_palette_be32(bytes) != 0x50414c34U) ||
     (_palette_be32(bytes + 4) != NativePalette_FILE_BYTES) ||
     (_palette_be16(bytes + 8) != 4U) ||
     (_palette_be16(bytes + 10) != NativePalette_COLORS) ||
     (_palette_be16(bytes + 12) != (NativePalette_COLORS * 2U)) ||
     (_palette_be16(bytes + 14) != 0) ||
     (_palette_be32(bytes + 16) != PALETTE_MAIN_OFFSET) ||
     (_palette_be32(bytes + 20) != PALETTE_SKY_OFFSET) ||
     (_palette_be32(bytes + 24) != 0) ||
     (_palette_be32(bytes + 28) != 0))
    return NativePaletteStatus_FORMAT;
  for(index = PALETTE_MAIN_OFFSET; index < NativePalette_FILE_BYTES; index++)
    {
      if(bytes[index] > PALETTE_RGB6_MAX)
        return NativePaletteStatus_FORMAT;
    }

  state_->source = bytes;
  state_->progress = 0;
  state_->duration = 0;
  state_->step_factor = 0;
  state_->active = 0;
  state_->from_scratch = 0;
  state_->cycle_phase = 0;
  state_->water_y = 0;
  state_->effect = 0xffffffffU;
  state_->cycle_enabled = 1;
  state_->gap_6177 = 0;
  state_->animation_enabled = 1;
  memset(state_->scratch, 0, NativePalette_RGB_BYTES);
  memcpy(state_->base, bytes + PALETTE_MAIN_OFFSET, NativePalette_RGB_BYTES);
  memcpy(state_->output, state_->base, NativePalette_RGB_BYTES);
  _palette_publish(state_, 0, NativePalette_COLORS);
  return NativePaletteStatus_OK;
}


void
NativePaletteAnimation(NativePalette *state_, int enabled_)
{
  assert(state_ != NULL);
  assert(state_->source != NULL);
  state_->animation_enabled = (enabled_ != 0);
}


void
NativePaletteEffect(NativePalette *state_, u32 effect_)
{
  assert(state_ != NULL);
  assert(state_->source != NULL);
  assert(state_->active == 0);
  _palette_initialize_effect(state_, effect_);
}


void
NativePaletteWater(NativePalette *state_, s32 water_y_)
{
  u32 word = (((u32)water_y_) & 65535U);

  assert(state_ != NULL);
  assert(state_->source != NULL);
  state_->water_y = (word < 32768U) ? (s32)word : ((s32)word - 65536);
}


void
NativePaletteCycle(NativePalette *state_, int enabled_)
{
  assert(state_ != NULL);
  assert(state_->source != NULL);
  state_->cycle_enabled = (enabled_ != 0);
}


void
NativePaletteBeginTnt(NativePalette *state_)
{
  u32 index;
  u32 red;

  assert(state_ != NULL);
  assert(state_->source != NULL);
  // Original5:3166 snapshots5cf8, never the DAC or an interrupted fade's output.
  for(index = 0; index < NativePalette_RGB_BYTES; index += 3U)
    {
      red = (((u32)state_->base[index] + 15U) * 2U);
      if(red > PALETTE_RGB6_MAX)
        red = PALETTE_RGB6_MAX;
      state_->scratch[index] = (u8)red;
      state_->scratch[(index + 1U)] = (u8)(state_->base[(index + 1U)] >> 1U);
      state_->scratch[(index + 2U)] = (u8)(state_->base[(index + 2U)] >> 1U);
    }

  state_->progress = 0;
  state_->duration = PALETTE_TNT_DURATION;
  state_->step_factor = (PALETTE_FADE_ONE / PALETTE_TNT_DURATION);
  state_->from_scratch = 1;
  state_->active = 1;
}


void
NativePaletteBeginConstant(NativePalette *state_,
                           u8 red6_,
                           u8 green6_,
                           u8 blue6_,
                           u32 duration_,
                           int from_constant_)
{
  u32 index;

  assert(state_ != NULL);
  assert(state_->source != NULL);
  assert((red6_ <= PALETTE_RGB6_MAX) && (green6_ <= PALETTE_RGB6_MAX) &&
         (blue6_ <= PALETTE_RGB6_MAX));
  assert((duration_ > 0) && (duration_ <= 32767U));
  for(index = 0; index < NativePalette_RGB_BYTES; index += 3U)
    {
      state_->scratch[index] = red6_;
      state_->scratch[(index + 1U)] = green6_;
      state_->scratch[(index + 2U)] = blue6_;
    }

  state_->progress = 0;
  state_->duration = duration_;
  state_->step_factor = (PALETTE_FADE_ONE / duration_);
  // SOURCE is the endpoint; from_constant starts with SCRATCH and ends at BASE.
  state_->from_scratch = (from_constant_ == 0);
  state_->active = 1;
}


void
NativePaletteRestore(NativePalette *state_, u32 duration_)
{
  assert(state_ != NULL);
  assert(state_->source != NULL);
  assert((duration_ > 0) && (duration_ <= 32767U));
  state_->progress = 0;
  state_->duration = duration_;
  state_->step_factor = (PALETTE_FADE_ONE / duration_);
  state_->from_scratch = 0;
  state_->active = 1;
}


// Original1:39ff/3a27 selects the constant; 1:3be5 rearms the final
// 31-step nonblocking fade. The initial DAC is visible before WORLD step 0.
void
NativePaletteBeginLevel(NativePalette *state_, int from_planet_)
{
  u8 component = from_planet_ ? PALETTE_RGB6_MAX : 0;
  u16 word = from_planet_ ? 0x7fffU : 0;
  u32 index;

  NativePaletteRestore(state_, 31);
  memset(state_->scratch, component, NativePalette_RGB_BYTES);
  memset(state_->output, component, NativePalette_RGB_BYTES);
  for(index = 0; index < NativePalette_COLORS; index++)
    state_->plut[index] = word;
}


void
NativePaletteStep(NativePalette *state_, int blocking_)
{
  const u8 *source;
  const u8 *destination;
  u32 factor;
  u32 index;
  u32 delta;

  assert(state_ != NULL);
  assert(state_->source != NULL);
  if(state_->active == 0)
    return;
  assert((state_->duration > 0) && (state_->progress <= state_->duration));
  source = (state_->from_scratch != 0) ? state_->scratch : state_->base;
  destination = (state_->from_scratch != 0) ? state_->base : state_->scratch;
  if((blocking_ != 0) && (state_->progress == state_->duration))
    memcpy(state_->output, source, NativePalette_RGB_BYTES);
  else
    {
      // MUL uses byte ptr[bp-2], including the low-byte wrap at factor256.
      factor = ((state_->step_factor * state_->progress) & 255U);
      for(index = _palette_uniform_prefix(state_, factor);
          index < NativePalette_RGB_BYTES; index++)
        {
          if(source[index] >= destination[index])
            {
              delta = ((((u32)source[index] - destination[index]) * factor) >> 8U);
              state_->output[index] = (u8)(destination[index] + delta);
            }
          else
            {
              delta = ((((u32)destination[index] - source[index]) * factor) >> 8U);
              state_->output[index] = (u8)(destination[index] - delta);
            }
        }
    }

  _palette_publish(state_, 0, NativePalette_COLORS);
  state_->progress++;
  if(state_->progress > state_->duration)
    {
      state_->active = 0;
      if(state_->from_scratch != 0)
        memcpy(state_->base, state_->scratch, NativePalette_RGB_BYTES);
    }
}


u16
NativePaletteColor(const NativePalette *state_, u32 native_index_)
{
  assert(state_ != NULL);
  assert(state_->source != NULL);
  assert(native_index_ < NativePalette_COLORS);
  return state_->plut[native_index_];
}


const u16 *
NativePaletteGroup(const NativePalette *state_, u32 group_)
{
  assert(state_ != NULL);
  assert(state_->source != NULL);
  assert(group_ < NativePalette_GROUPS);
  return (state_->plut + (group_ * NativePalette_GROUP_COLORS));
}


int
NativePaletteActive(const NativePalette *state_)
{
  assert(state_ != NULL);
  assert(state_->source != NULL);
  return (state_->active != 0);
}


// Update complete black/white groups only; the scalar loop owns the remainder.
static
u32
_palette_uniform_prefix(NativePalette *state_, u32 factor_)
{
  u32 component = state_->scratch[0];
  u32 constant;
  u32 outside;
  u32 weight;
  u32 bias;
  u32 index;
  u32 scratch;
  u32 base;
  u32 lanes;
  u32 even;
  u32 odd;
  u32 result;

  if((component != 0) && (component != PALETTE_RGB6_MAX))
    return 0;
  constant = (component != 0) ? PALETTE_RGB6_WHITE_WORD : 0;
  outside = (component != 0) ? (~PALETTE_RGB6_WHITE_WORD) : 0;
  weight = (state_->from_scratch != 0) ? (PALETTE_FADE_ONE - factor_) : factor_;
  bias = (state_->from_scratch != 0) ? PALETTE_BYTE_LANES : 0;
  for(index = 0; index < NativePalette_RGB_BYTES; index += sizeof(u32))
    {
#ifdef __CC_NORCROFT
      // NativePalette's arrays are word-aligned on ARM; Norcroft emits LDR/STR.
      scratch = *(const u32 *)(const void *)(state_->scratch + index);
      base = *(const u32 *)(const void *)(state_->base + index);
#else
      memcpy(&scratch, state_->scratch + index, sizeof(scratch));
      memcpy(&base, state_->base + index, sizeof(base));
#endif
      if((scratch != constant) || ((base & outside) != 0))
        break;
      // Complement white to/from black. Toward SCRATCH the low FF rounds up.
      lanes = (base ^ constant);
      even = (((lanes & PALETTE_BYTE_LANES) * weight) + bias);
      odd = ((((lanes >> 8U) & PALETTE_BYTE_LANES) * weight) + bias);
      result = (((odd & (PALETTE_BYTE_LANES << 8U)) |
                 ((even >> 8U) & PALETTE_BYTE_LANES)) ^ constant);
#ifdef __CC_NORCROFT
      *(u32 *)(void *)(state_->output + index) = result;
#else
      memcpy(state_->output + index, &result, sizeof(result));
#endif
    }

  return index;
}


static
void
_palette_publish(NativePalette *state_, u32 first_, u32 count_)
{
  const u8 *color = (state_->output + (first_ * 3U));
  u32 index;
  u32 end = (first_ + count_);

  assert(end <= NativePalette_COLORS);
  for(index = first_; index < end; index++)
    {
      state_->plut[index] =
        (u16)((((u32)(color[0] >> 1U) << 10U) |
               ((u32)(color[1] >> 1U) << 5U)) | (color[2] >> 1U));
      color += 3;
    }
}


void
PaletteRotateRamps(u16 palette_[256], u32 native_steps_)
{
  assert(palette_ != NULL);
  if(native_steps_ == 0)
    return;

  _rotate_ramps(palette_ + PALETTE_FIRST_INDEX,
                (PALETTE_SECOND_INDEX - PALETTE_FIRST_INDEX),
                native_steps_);
}


static
int
_palette_has_water(u32 effect_)
{
  return (((effect_ >= 3U) && (effect_ <= 7U)) || (effect_ == 11U));
}


// Original1:3265..3668 derives the upper128 from SAVED lower128 RGB6.
static
void
_palette_water_color(u8 *out_, const u8 *color_, u32 effect_)
{
  u32 red = color_[0];
  u32 green = color_[1];
  u32 blue = color_[2];

  assert(_palette_has_water(effect_));
  switch(effect_)
    {
    case 3:
    case 11:
      red >>= 1U;
      green = ((green >> 1U) + 8U);
      blue = (blue - (blue >> 2U));
      break;
    case 4:
      red >>= 2U;
      green = ((green >> 1U) + 30U);
      blue = ((blue >> 1U) + 10U);
      break;
    case 5:
      red = (23U - (red >> 2U));
      green = (43U - (green >> 1U));
      blue = (33U - (blue >> 1U));
      break;
    case 6:
      red = (((red * 3U) >> 2U) + 15U);
      // PAL4 green is at most 63: floor(43*g/64) equals floor(2*g/3).
      green = ((green * 43U) >> 6U);
      blue = (((blue * 3U) >> 2U) + 15U);
      break;
    case 7:
      red = (red + (red >> 2U));
      green = (green + (green >> 2U));
      blue >>= 2U;
      if(red > PALETTE_RGB6_MAX)
        red = PALETTE_RGB6_MAX;
      if(green > PALETTE_RGB6_MAX)
        green = PALETTE_RGB6_MAX;
      break;
    default:
      assert(0);
      break;
    }

  out_[0] = (u8)red;
  out_[1] = (u8)green;
  out_[2] = (u8)blue;
}


// Preserve original writer extents: a completed fade may leave OUTPUT != BASE.
static
void
_palette_write(NativePalette *state_, u32 first_, u32 count_)
{
  u32 offset = (first_ * 3U);

  assert((first_ + count_) <= NativePalette_COLORS);
  if(state_->active != 0)
    return;
  memcpy(state_->output + offset, state_->base + offset, (count_ * 3U));
  _palette_publish(state_, first_, count_);
}


static
void
_palette_initialize_effect(NativePalette *state_, u32 effect_)
{
  const u8 *main = (state_->source + PALETTE_MAIN_OFFSET);
  u32 index;

  assert(state_->effect == 0xffffffffU);
  state_->effect = effect_;
  if((effect_ == 2U) && (state_->animation_enabled == 0))
    {
      //1:2ee2..2f5b is the static-sky load path, not a runtime ring step.
      for(index = 0; index <= 50U; index++)
        {
          memcpy(state_->base + ((156U + index) * 3U),
                 state_->source + PALETTE_SKY_OFFSET + (index * 6U),
                 3);
          memcpy(state_->base + ((255U - index) * 3U),
                 state_->source + PALETTE_SKY_OFFSET + ((index * 6U) + 3U),
                 3);
        }

      _palette_write(state_, 156, 100);
    }
  if(!_palette_has_water(effect_))
    return;
  for(index = 128; index < NativePalette_COLORS; index++)
    _palette_water_color(state_->base + (index * 3U), main + ((index - 128U) * 3U), effect_);
  if(effect_ == 11U)
    {
      // The flat backdrop above deep water is one sky entry, picked by the
      // water line. Fitted to DOS captures of LEVEL1.038 and LEVEL0.041.
      index = ((state_->water_y > PALETTE_DEEP_SKY_Y) ?
               ((((u32)state_->water_y - PALETTE_DEEP_SKY_Y) / 3U) & 255U) : 0U);
      memcpy(state_->base + (127U * 3U),
             state_->source + PALETTE_SKY_OFFSET + (index * 3U),
             3);
      _palette_write(state_, 127, 1);
      state_->base[765] = 0;
      state_->base[766] = 0;
      state_->base[767] = PALETTE_RGB6_MAX;
    }

  _palette_write(state_, 128, 128);
}


// Loader1:2f5d..2f8c joins the raw sky endpoints and duplicates the first256.
static
const u8 *
_palette_sky_color(const NativePalette *state_, u32 index_)
{
  const u8 *sky = (state_->source + PALETTE_SKY_OFFSET);

  assert(index_ < (NativePalette_COLORS * 4U));
  if(index_ >= (NativePalette_COLORS * 3U))
    return (state_->source + PALETTE_MAIN_OFFSET +
            ((index_ - (NativePalette_COLORS * 3U)) * 3U));
  if(index_ >= (NativePalette_COLORS * 2U))
    index_ = (index_ - (NativePalette_COLORS * 2U));
  if(index_ == 255U)
    index_ = 256U;
  else if(index_ == 511U)
    index_ = 0;
  return (sky + (index_ * 3U));
}


static
void
_palette_sky(NativePalette *state_, s32 camera_y_)
{
  s32 y = _palette_signed_word((camera_y_ - 10));
  u32 half_y;
  u32 destination;
  u32 source;
  u32 remaining = 100U;

  if(y < 0)
    y = 0;
  assert(y < 2048);
  // Original 78e6 rotates the destination, not the source.
  // Exact on y < 2048: 41/4096 for half_y/100, 683/2048 for y/3.
  half_y = ((u32)y >> 1U);
  destination = (156U + (half_y - (((half_y * 41U) >> 12U) * 100U)));
  source = (((u32)y * 683U) >> 11U);
  while(remaining != 0U)
    {
      u32 run = (NativePalette_COLORS - destination);

      if(run > remaining)
        run = remaining;
      if(source < (NativePalette_COLORS * 3U))
        {
          // Each last sky entry is a legacy alias, not contiguous with
          // its preceding colors. Copy it as a one-color run.
          u32 contiguous = ((NativePalette_COLORS - 1U) -
                            (source & (NativePalette_COLORS - 1U)));

          if(contiguous == 0U)
            contiguous = 1U;
          if(run > contiguous)
            run = contiguous;
        }

      memcpy(state_->base + (destination * 3U), _palette_sky_color(state_, source),
             (run * 3U));
      source += run;
      remaining -= run;
      destination += run;
      if(destination == NativePalette_COLORS)
        destination = 156U;
    }

  _palette_write(state_, 156, 100);
}


static
void
_palette_camera_square(NativePalette *state_, u32 x_, u32 y_)
{
  const u8 *main = (state_->source + PALETTE_MAIN_OFFSET);
  u32 index;
  u32 destination;

  for(index = 0; index < 64U; index++)
    {
      destination = (128U + (((((index >> 3U) + (y_ >> 2U)) & 7U) << 3U) |
                              (((index & 7U) + (x_ >> 2U)) & 7U)));
      memcpy(state_->base + (destination * 3U), main + ((128U + index) * 3U), 3);
    }

  _palette_write(state_, 128, 64);
}


static
void
_palette_ring(NativePalette *state_, u32 first_, u32 phase_)
{
  const u8 *main = (state_->source + PALETTE_MAIN_OFFSET);
  u32 index;
  u32 source;

  assert((first_ == 128U) || (first_ == 160U) || (first_ == 192U));
  for(index = 0; index < 32U; index++)
    {
      source = (first_ + ((index + phase_) & 31U));
      memcpy(state_->base + ((first_ + index) * 3U), main + (source * 3U), 3);
    }

  _palette_write(state_, first_, 32);
}


static
void
_palette_diagonal(NativePalette *state_, u32 x_, u32 y_)
{
  const u8 *main = (state_->source + PALETTE_MAIN_OFFSET);
  u32 index;
  u32 destination;
  u32 phase = (((x_ >> 1U) + y_) & 31U);

  for(index = 0; index < 32U; index++)
    {
      destination = (128U + ((index + phase) & 31U));
      memcpy(state_->base + (destination * 3U), main + ((128U + index) * 3U), 3);
    }

  _palette_write(state_, 128, 32);
}


static
void
_palette_cycle_ramp(u8 *target_, const u8 *colors_, const u8 *slots_, u32 count_, u32 water_)
{
  const u8 *end = (slots_ + count_);

  assert((count_ == 4U) || (count_ == 8U) || (count_ == 3U));
  for(; slots_ != end; slots_++)
    {
      const u8 *source = (colors_ + ((u32)*slots_ * 3U));

      memcpy(target_, source, 3);
      if(water_ != 0)
        _palette_water_color(target_ + (128U * 3U), source, water_);
      target_ += 3;
    }
}


static
void
_palette_cycle(NativePalette *state_, u32 effect_, s32 camera_y_)
{
  // Repeated tails make each rotation a contiguous slice of source slots.
  static const u8 DESCENDING_4[] =
    {
      3,
      2,
      1,
      0,
      3,
      2,
      1
    };
  static const u8 ASCENDING_8[] =
    {
      4,
      5,
      6,
      7,
      8,
      9,
      10,
      11,
      4,
      5,
      6,
      7,
      8,
      9,
      10
    };
  static const u8 DESCENDING_3[] =
    {
      14,
      13,
      12,
      14,
      13
    };
  const u8 *colors = (state_->source + PALETTE_MAIN_OFFSET + (PALETTE_FIRST_INDEX * 3U));
  u8 *target = (state_->base + (PALETTE_FIRST_INDEX * 3U));
  u32 phase;
  u32 phase3;
  u32 water = 0;

  if(state_->cycle_enabled == 0)
    return;
  phase = ((state_->cycle_phase + 1U) & 7U);
  state_->cycle_phase = phase;
  if(_palette_has_water(effect_) &&
     (_palette_signed_word((camera_y_ + 167)) >= state_->water_y))
    water = effect_;
  phase3 = phase;
  if(phase3 >= 6U)
    phase3 -= 6U;
  else if(phase3 >= 3U)
    phase3 -= 3U;
  _palette_cycle_ramp(target, colors, DESCENDING_4 + (3U - (phase & 3U)), 4, water);
  _palette_cycle_ramp(target + (4U * 3U), colors, ASCENDING_8 + (7U - phase), 8, water);
  _palette_cycle_ramp(target + (12U * 3U), colors, DESCENDING_3 + (2U - phase3), 3, water);
  _palette_write(state_, PALETTE_FIRST_INDEX, 15);
  if(water != 0)
    _palette_write(state_, 240, 15);
}


static
s32
_palette_signed_word(s32 value_)
{
  u32 word = (((u32)value_) & 65535U);

  return (word < 32768U) ? (s32)word : ((s32)word - 65536);
}


static
void
_palette_depth(NativePalette *state_, s32 camera_y_)
{
  const u8 *source = (state_->source + PALETTE_MAIN_OFFSET);
  u8 *target = (state_->base + (128U * 3U));
  s32 depth = _palette_signed_word((camera_y_ - state_->water_y));
  u32 factor;
  u32 index;

  if(depth < 0)
    return;
  factor = (depth > 510) ? 0U : (255U - ((u32)depth >> 1U));
  for(index = 0; index < 112U; index++)
    {
      // Fuse the immutable1:3313 water derivation with its6:007e attenuation.
      target[0] = (u8)((((u32)source[0] >> 1U) * factor) >> 8U);
      target[1] = (u8)(((((u32)source[1] >> 1U) + 8U) * factor) >> 8U);
      target[2] = (u8)((((u32)source[2] - (source[2] >> 2U)) * factor) >> 8U);
      source += 3;
      target += 3;
    }

  state_->gap_6177 = ((PALETTE_RGB6_MAX * factor) >> 8U);
  _palette_write(state_, 128, 112);
  if(state_->active != 0)
    return;
  //6:00a6 stores its blue into GAP6177, not BASE255B. Only DAC255 changes.
  state_->output[765] = 0;
  state_->output[766] = 0;
  state_->output[767] = (u8)state_->gap_6177;
  _palette_publish(state_, 255, 1);
}


void
NativePaletteEnvironment(NativePalette *state_, int sky_update_, s32 x_, s32 y_, u32 tick_)
{
  u32 effect_;
  u32 x = (((u32)x_) & 65535U);
  u32 y = (((u32)y_) & 65535U);
  s32 signed_y = _palette_signed_word(y_);

  assert(state_ != NULL);
  assert(state_->source != NULL);
  effect_ = state_->effect;
  if(state_->animation_enabled == 0)
    return;
  if(effect_ == 11U)
    _palette_depth(state_, signed_y);
  else if((effect_ == 2U) && (sky_update_ || state_->active))
    _palette_sky(state_, signed_y);
  else if(effect_ == 8U)
    {
      _palette_camera_square(state_, x, y);
      _palette_ring(state_, 192, tick_);
    }
  else if((effect_ == 9U) || (effect_ == 10U))
    {
      if(effect_ == 9U)
        _palette_diagonal(state_, x, y);
      _palette_ring(state_, 192, tick_);
      _palette_ring(state_, 160, tick_);
      if(effect_ == 10U)
        _palette_ring(state_, 128, tick_);
    }

  _palette_cycle(state_, effect_, signed_y);
}


static
u32
_rotate_ramps(u16 *palette_, u32 second_start_, u32 native_steps_)
{
  u32 shift = native_steps_;
  u32 cycles;
  u32 ramp;
  u32 offset = second_start_;

  assert(native_steps_ != 0);
  if(shift >= PALETTE_RING_COLORS)
    shift = (shift % PALETTE_RING_COLORS);

  cycles = _rotation_cycles(shift);
  _rotate_ramp(palette_, shift, cycles);
  for(ramp = 1; ramp < PALETTE_RAMP_COUNT; ramp++)
    {
      _rotate_ramp(palette_ + offset, shift, cycles);
      offset = (offset + PALETTE_RAMP_COLORS);
    }

  return shift;
}


static
u32
_rotation_cycles(u32 shift_)
{
  assert(shift_ < PALETTE_RING_COLORS);
  switch(shift_)
    {
    case 0:
      return 0;
    case PALETTE_THREE_CYCLES:
    case (PALETTE_THREE_CYCLES * 2U):
    case (PALETTE_THREE_CYCLES * 3U):
    case (PALETTE_THREE_CYCLES * 4U):
      return PALETTE_THREE_CYCLES;
    case PALETTE_FIVE_CYCLES:
    case (PALETTE_FIVE_CYCLES * 2U):
      return PALETTE_FIVE_CYCLES;
    default:
      return 1;
    }
}


static
void
_rotate_ramp(u16 *ramp_, u32 shift_, u32 cycles_)
{
  u32 first;

  assert(ramp_ != NULL);
  for(first = 1; first <= cycles_; first++)
    _rotate_cycle(ramp_, first, shift_);

  ramp_[0] = ramp_[PALETTE_RING_COLORS];
}


static
void
_rotate_cycle(u16 *ramp_, u32 first_, u32 shift_)
{
  u16 saved = ramp_[first_];
  u32 destination = first_;
  u32 source = (first_ + shift_);

  assert((first_ > 0) && (first_ <= PALETTE_FIVE_CYCLES));
  assert((shift_ > 0) && (shift_ < PALETTE_RING_COLORS));
  if(source > PALETTE_RING_COLORS)
    source = (source - PALETTE_RING_COLORS);

  while(source != first_)
    {
      ramp_[destination] = ramp_[source];
      destination = source;
      source = (source + shift_);
      if(source > PALETTE_RING_COLORS)
        source = (source - PALETTE_RING_COLORS);
    }

  ramp_[destination] = saved;
}
