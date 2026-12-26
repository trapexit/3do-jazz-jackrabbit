// Hardware-native WORLD delivery: authored terrain packets plus recorded actors.
// The caller owns every storage extent, CCB array and recording buffer.

#include "native_hw.h"

#include "indexed_cel_cursor.h"
#include "native_nibble.h"
#include "font.h"
#include "game.h"
#include "time.h"
#include "world_glyph.h"
#include "lrform_fill.h"
#include "native_hw_copy.h"

#include "assert.h"
#include "string.h"

#ifdef JAZZ_PROFILE
static u32
_hw_profile_now(void)
{
  TimeVal time;

  SampleSystemTimeTV(&time);
  return ((u32)time.tv_sec * 1000000U + (u32)time.tv_usec);
}
#endif

static const u16 g_HUD_BASE[NativeHw_HUD_GROUPS] =
  { 0U, 16U, 52U, 64U, 76U, 84U };
static const u16 g_HUD_CAPACITY[NativeHw_HUD_GROUPS] =
  { 16U, 36U, 12U, 12U, 8U, 96U };


typedef struct HwPanelBounds
  {
    u32 left;
    u32 right;
    u32 top;
    u32 bottom;
  } HwPanelBounds;

enum
  {
    HW_TILE_SLOTS = NativeTile8_SLOTS,
    HW_MAX_LAYERS = 8,
    HW_TILE_WORDS = NativeTile8_WIDTH * NativeTile8_HEIGHT,
    HW_BACKGROUND_ROWS = NativeHw_VIEW_ROWS,
    HW_BACKGROUND_ROW_SHIFT = 8,
    HW_BACKDROP_BLOCK_WORDS = 8,
    HW_STRIP_ABSORBED = 0xffff,
    HW_STRIP_ROW_SHIFT = 8,
    HW_STRIP_POSITION_SHIFT = 16,
    HW_PANEL_ALIGNMENT = 8,
    HW_PANEL_WORDS = (GAME_SCREEN_W / 4),
    HW_PANEL_ROWS = (HUD_PANEL_ROWS + 1U)
  };

static NativeHwStatus _hw_flush(NativeHw *hw_, CCB *cels_, u32 count_,
                               Err *graphics_error_);
static void _hw_tile_ccb_ex(NativeHw *hw_, const NativeTile8Cel *tile_,
                            const NativeTile8Layer *layer_, s32 x_, s32 y_,
                            int load_plut_, CCB *cel_);

static
s32
_hw_floor32(s32 value_)
{
  return ((value_ >= 0) ? (value_ / 32) : (-((31 - value_) / 32)));
}


static
u32
_hw_panel_row(u8 *row_, const u8 *values_, u32 width_)
{
  u32 x = 0U;
  u32 position = 2U;
  u32 row_bytes;
  u32 offset;

  while(x < width_)
    {
      u32 run = 1U;
      u8 value = values_[x];

      if(value == 255U)
        {
          while(((x + run) < width_) && (run < 64U) &&
                (values_[x + run] == 255U))
            run++;
          row_[position++] = (u8)(0x80U | (run - 1U));
          x += run;
          continue;
        }
      while(((x + run) < width_) && (run < 64U) &&
            (values_[x + run] == value))
        run++;
      if(run >= 2U)
        {
          row_[position++] = (u8)(0xc0U | (run - 1U));
          row_[position++] = value;
          x += run;
          continue;
        }
      run = 0U;
      while(((x + run) < width_) && (run < 64U) &&
            (values_[x + run] != 255U))
        {
          if((run > 0U) && ((x + run + 1U) < width_) &&
             (values_[x + run] == values_[x + run + 1U]))
            break;
          run++;
        }
      row_[position++] = (u8)(0x40U | (run - 1U));
      while(run-- != 0U)
        row_[position++] = values_[x++];
    }
  row_[position++] = 0U;
  row_bytes = ((position < 8U) ? 8U : ((position + 3U) & ~3U));
  if((row_bytes > 512U) || (row_bytes < position))
    return 0U;
  memset(row_ + position, 0, row_bytes - position);
  offset = (row_bytes >> 2) - 2U;
  row_[0] = (u8)(offset >> 8);
  row_[1] = (u8)offset;
  return row_bytes;
}


static
u32
_hw_panel_index(const u16 *low_, const u16 *high_, u32 x_)
{
  u32 lane = ((x_ & 3U) * 4U);

  return (((low_[x_ >> 2] >> lane) & 15U) |
          (((high_[x_ >> 2] >> lane) & 15U) << 4));
}


static
void
_hw_panel_bounds(HwPanelBounds *bounds_, const u16 *low_, const u16 *high_)
{
  u32 group;
  u32 y;

  for(group = 0U; group < NativeTile8_GROUPS; group++)
    {
      bounds_[group].left = GAME_SCREEN_W;
      bounds_[group].right = 0U;
      bounds_[group].top = HW_PANEL_ROWS;
      bounds_[group].bottom = 0U;
    }

  for(y = 0U; y < HW_PANEL_ROWS; y++, low_ += HUD_PANEL_WORDS, high_ += HUD_PANEL_WORDS)
    {
      u32 x;

      for(x = 0U; x < GAME_SCREEN_W; x++)
        {
          HwPanelBounds *bounds = &bounds_[_hw_panel_index(low_, high_, x) >> 5];

          if(x < bounds->left)
            bounds->left = x;
          if(x >= bounds->right)
            bounds->right = (x + 1U);
          if(y < bounds->top)
            bounds->top = y;
          bounds->bottom = (y + 1U);
        }
    }
}


static
u32
_hw_panel_encode_layer(u8 *dest_, u32 capacity_, NativeHwPanelLayer *layer_,
                       const HwPanelBounds *bounds_, const u16 *low_, const u16 *high_,
                       u32 group_)
{
  u8 values[GAME_SCREEN_W];
  u8 row[512];
  // Keep the preamble word stride even if only one pixel uses the group.
  u32 left = (bounds_->left & ~(HW_PANEL_ALIGNMENT - 1U));
  u32 right = ((bounds_->right + (HW_PANEL_ALIGNMENT - 1U)) & ~(HW_PANEL_ALIGNMENT - 1U));
  u32 used = 0U;
  u32 y;

  for(y = bounds_->top; y < bounds_->bottom; y++)
    {
      const u16 *low = (low_ + (y * HUD_PANEL_WORDS));
      const u16 *high = (high_ + (y * HUD_PANEL_WORDS));
      u32 bytes;
      u32 x;

      for(x = left; x < right; x++)
        {
          u32 index = _hw_panel_index(low, high, x);

          values[x - left] = (((index >> 5) == group_) ? (u8)(index & 31U) : 255U);
        }

      bytes = _hw_panel_row(row, values, (right - left));
      if((bytes == 0U) || (bytes > (capacity_ - used)))
        return 0U;
      memcpy((dest_ + used), row, bytes);
      used += bytes;
    }

  layer_->rows = dest_;
  layer_->x = (u16)left;
  layer_->width = (u16)(right - left);
  layer_->y = (u8)bounds_->top;
  layer_->height = (u8)(bounds_->bottom - bounds_->top);
  layer_->group = (u8)group_;
  return used;
}


static
void
_hw_panel_encode(NativeHw *hw_)
{
  HwPanelBounds bounds[NativeTile8_GROUPS];
  u32 group;
  u32 used = 0U;
  u32 column;
  u16 *low;
  u16 *high;
  u32 plane_words = (HUD_PANEL_WORDS * HW_PANEL_ROWS);

  hw_->panel_layer_count = 0U;
  hw_->hud_ready = 0;
  if((hw_->tiles.storage == NULL) || (hw_->tiles.bytes < (plane_words * 2U * sizeof(u16))))
    return;
  low = (u16 *)hw_->tiles.storage;
  high = (low + plane_words);
  if(font_panel_copy(low, high, plane_words, HUD_PANEL_WORDS, HW_PANEL_WORDS) !=
     IndexedCelStatus_OK)
    return;
  /* Mirror the original QPN3 overrides in _level_seed_native_hud before
   * deriving coverage; the terminal row is opaque full-index31. */
  low[0x50] = 0x2222;
  high[0x50] = 0;
  low[0x51] = 0xffff;
  high[0x51] = 0x1111;
  low[0x52] = 0;
  high[0x52] = 0x2222;
  low[0x53] = 0;
  high[0x53] = 0x3333;
  low[0xa4] = 0;
  high[0xa4] = 0x8888;
  for(column = 0xa80; column < 0xad4; column++)
    {
      low[column] = 0xffff;
      high[column] = 0x1111;
    }
  _hw_panel_bounds(bounds, low, high);
  for(group = 0U; group < NativeTile8_GROUPS; group++)
    {
      u32 bytes;

      if(bounds[group].right == 0U)
        continue;
      bytes = _hw_panel_encode_layer((hw_->panel_storage + used),
                                    (NativeHw_PANEL_BYTES - used),
                                    &hw_->panel_layers[hw_->panel_layer_count],
                                    &bounds[group], low, high, group);
      if(bytes == 0U)
        return;
      used += bytes;
      hw_->panel_layer_count++;
    }

  hw_->hud_ready = (hw_->panel_layer_count != 0U);
}


enum
  {
    HW_ORB_X = 256,
    HW_ORB_Y = 20,
    HW_ORB_WIDTH = 32,
    HW_ORB_HAZARD = 256,
    HW_ORB_OUTSIDE = 512,
    HW_ORB_KEY = 127
  };

typedef struct HwOrbWindow
  {
    s32 world_x;
    s32 world_y;
    u16 keys[4];
    NativeTerrainTile tiles[4];
  } HwOrbWindow;

typedef struct HwOrbMaskEntry
  {
    const u32 *words;
    const u8 *coverage;
    u32 slot;
    u32 valid;
    u32 high[32];
    u32 uncovered[32];
  } HwOrbMaskEntry;

enum
  {
    HW_ORB_MASK_COUNT = 8
  };

// PTB1 admission excludes 127 from every stored lane, including holes.
static
__inline
u32
_hw_orb_terrain_pair_gate(u32 first_, u32 second_)
{
  u32 high = ((first_ >> 16) | (second_ & 0xffff0000U));
  u32 lanes = ((high >> 3) & 0x11111111U);

  // Gather adjacent pairs three bits apart, then join each quartet.
  lanes |= (lanes >> 3);
  lanes |= (lanes >> 6);
  return ((lanes & 15U) | ((lanes >> 12) & 0xf0U));
}


// Check world-cell identities, not the order of the four screen-relative
// cells: moving through a tile boundary keeps part of the old window.
static
void
_hw_orb_build_mask(HwOrbMaskEntry *mask_, const NativeTerrainTile *tile_, u32 slot_)
{
  u32 y;

  mask_->words = tile_->words;
  mask_->coverage = tile_->coverage;
  mask_->slot = slot_;
  mask_->valid = 1U;
  for(y = 0U; y < 32U; y++)
    {
      u32 high = 0U;
      u32 covered = 0xffffffffU;

      if(tile_->words == NULL)
        covered = 0U;
      else
        {
          const u32 *packed = (tile_->words + (y * NativeTile8_ROW_WORDS));

          if(tile_->coverage != NULL)
            {
              const u8 *mask = (tile_->coverage + (y * 4U));
              covered = ((u32)mask[0] | ((u32)mask[1] << 8) |
                         ((u32)mask[2] << 16) | ((u32)mask[3] << 24));
            }
          high = _hw_orb_terrain_pair_gate(NativeTerrain_WORD(packed), NativeTerrain_WORD(packed + 1)) |
                 (_hw_orb_terrain_pair_gate(NativeTerrain_WORD(packed + 2), NativeTerrain_WORD(packed + 3)) << 8) |
                 (_hw_orb_terrain_pair_gate(NativeTerrain_WORD(packed + 4), NativeTerrain_WORD(packed + 5)) << 16) |
                 (_hw_orb_terrain_pair_gate(NativeTerrain_WORD(packed + 6), NativeTerrain_WORD(packed + 7)) << 24);
          high &= covered;
        }
      mask_->high[y] = high;
      mask_->uncovered[y] = ~covered;
    }
}


static
HwOrbMaskEntry *
_hw_orb_mask(NativeHw *hw_, const HwOrbWindow *window_, u32 cell_)
{
  HwOrbMaskEntry *masks = (HwOrbMaskEntry *)hw_->orb_storage;
  const NativeTerrainTile *tile = &window_->tiles[cell_];
  u32 slot = (u32)(window_->keys[cell_] & 255U);
  u32 i;

  for(i = 0U; i < (u32)HW_ORB_MASK_COUNT; i++)
    if((masks[i].valid != 0U) && (masks[i].slot == slot) &&
       (masks[i].words == tile->words) &&
       (masks[i].coverage == tile->coverage))
      return &masks[i];
  for(i = 0U; i < (u32)HW_ORB_MASK_COUNT; i++)
    if(masks[i].valid == 0U)
      {
        _hw_orb_build_mask(&masks[i], tile, slot);
        return &masks[i];
      }
  {
    u32 cell;
    for(i = 0U; i < (u32)HW_ORB_MASK_COUNT; i++)
      {
        int active = 0;
        for(cell = 0U; cell < 4U; cell++)
          if((masks[i].slot == (u32)(window_->keys[cell] & 255U)) &&
             (masks[i].words == window_->tiles[cell].words) &&
             (masks[i].coverage == window_->tiles[cell].coverage))
            active = 1;
        if(!active)
          {
            _hw_orb_build_mask(&masks[i], tile, slot);
            return &masks[i];
          }
      }
  }
  _hw_orb_build_mask(&masks[0], tile, slot);
  return &masks[0];
}


static
void
_hw_orb_visible_masks(NativeHw *hw_, const HwOrbWindow *window_)
{
  HwOrbMaskEntry *m0;
  HwOrbMaskEntry *m1;
  HwOrbMaskEntry *cell[4];
  u32 phase_x = ((u32)window_->world_x & 31U);
  u32 phase_y = ((u32)window_->world_y & 31U);
  u32 y;

  cell[0] = _hw_orb_mask(hw_, window_, 0U);
  cell[1] = _hw_orb_mask(hw_, window_, 1U);
  cell[2] = _hw_orb_mask(hw_, window_, 2U);
  cell[3] = _hw_orb_mask(hw_, window_, 3U);
  for(y = 0U; y < (u32)NativeHw_ORB_ROWS; y++)
    {
      u32 tile_y = ((phase_y + y) & 31U);
      u32 row = ((phase_y + y) >> 5);
      u32 high;
      u32 backdrop;

      m0 = cell[row * 2U];
      m1 = cell[(row * 2U) + 1U];
      high = m0->high[tile_y] >> phase_x;
      backdrop = (((window_->keys[row * 2U] & HW_ORB_HAZARD) != 0U) ? 0U :
                  m0->uncovered[tile_y]) >> phase_x;
      if(phase_x != 0U)
        {
          high |= m1->high[tile_y] << (32U - phase_x);
          backdrop |= (((window_->keys[(row * 2U) + 1U] & HW_ORB_HAZARD) != 0U) ?
                       0U : m1->uncovered[tile_y]) << (32U - phase_x);
        }
      hw_->orb_high[y] = high;
      hw_->orb_backdrop[y] = backdrop;
    }
}


// Uncovered terrain either exposes this screen row's backdrop or the hazard
// base (index 31). Keep them distinct even when their current gates agree.
static
__inline
u32
_hw_orb_span(s32 left_, s32 right_)
{
  if((right_ <= 0) || (left_ >= HW_ORB_WIDTH))
    return 0U;
  if(left_ < 0)
    left_ = 0;
  if(right_ > HW_ORB_WIDTH)
    right_ = HW_ORB_WIDTH;
  return ((0xffffffffU << (u32)left_) & (0xffffffffU >> (u32)(HW_ORB_WIDTH - right_)));
}


// Actors before the orb suppress it over covered pixels below index 127;
// only group 3 straddles the threshold: index 127 passes as well as 128..255.
static
int
_hw_apply_orb_actor(u32                   *visible_,
                    const NativeHwCommand *command_,
                    s32                    orb_x_,
                    s32                    top_,
                    s32                    bottom_)
{
  u32 layer_index;

  for(layer_index = 0U; layer_index < command_->member.layer_count; layer_index++)
    {
      IndexedCelLayer layer;
      u32 row_bytes;
      u32 offset = 0U;
      s32 y = (command_->y - (s32)command_->source_y);

      if(indexed_cel_layer(&command_->member, &layer, layer_index) != IndexedCelStatus_OK)
        return 0;
      for(; y < bottom_; y++)
        {
          const u8 *bytes = (layer.pdat + offset);
          u32 remaining = command_->member.width;

          if(_indexed_row(NULL, bytes, (layer.pdat_bytes - offset), remaining, &row_bytes, 1) !=
             IndexedCelStatus_OK)
            return 0;
          if(y >= top_)
            {
              u32 *gate = &visible_[y - HW_ORB_Y];
              s32 left = (command_->x - orb_x_);
              s32 repeat = (s32)command_->repeat_x;
              u32 bits = ((row_bytes - 1U) * 8U);
              u32 bit = 0U;

              ++bytes;
              while((remaining != 0U) && (left < HW_ORB_WIDTH))
                {
                  u32 token;
                  u32 kind;
                  u32 count;
                  s32 right;
                  u32 span;
                  u32 i;

                  token = _indexed_packet(bytes, bits, bit, remaining, 0U, NULL, NULL, 0);
                  if(token == INDEXED_BAD_PACKET)
                    return 0;
                  kind = ((token >> 6) & 3U);
                  if(kind == IndexedCel_PACKET_EOL)
                    break;
                  count = ((token & 63U) + 1U);
                  remaining -= count;
                  bit += 8U;
                  right = (left + ((s32)count * repeat));
                  span = _hw_orb_span(left, right);
                  if((kind != IndexedCel_PACKET_SKIP) && (span != 0U))
                    {
                      if(((command_->queue_flags & 0x80U) != 0U) || (command_->material != 0U) ||
                         (layer.group < 3U))
                        {
                          *gate &= ~span;
                        }
                      else if(layer.group > 3U)
                        {
                          *gate |= span;
                        }
                      else
                        {
                          *gate &= ~span;
                          for(i = 0U; (i < count) && (left < HW_ORB_WIDTH); i++, left += repeat)
                            {
                              u32 value_bit = bit;

                              if(kind == IndexedCel_PACKET_LITERAL)
                                value_bit += (i * 6U);
                              if(_indexed_value_bits(bytes, value_bit) == 31U)
                                *gate |= _hw_orb_span(left, (left + repeat));
                            }
                        }
                    }

                  bit += (token >> 8);
                  left = right;
                }
            }

          offset += row_bytes;
        }
    }

  return 1;
}


int
native_hw_painter_orb_actor(u32                   *visible_,
                            const NativeHwCommand *command_,
                            s32                    orb_x_)
{
  s32 top;
  s32 bottom;
  s32 end = (HW_ORB_Y + NativeHw_ORB_ROWS);

  assert(visible_ != NULL);
  assert(command_ != NULL);
  top = command_->y;
  bottom = (top + (s32)command_->rows);

  if((bottom <= HW_ORB_Y) || (top >= end) || (command_->x >= (orb_x_ + HW_ORB_WIDTH)) ||
     ((command_->x + (s32)(command_->member.width * command_->repeat_x)) <= orb_x_))
    return 1;
  if(top < HW_ORB_Y)
    top = HW_ORB_Y;
  if(bottom > end)
    bottom = end;
  return _hw_apply_orb_actor(visible_, command_, orb_x_, top, bottom);
}


// Only the native view's private gate may borrow the admitted row partition.
// The public painter and the fallback keep their original checked packet walk.
static
int
_hw_orb_actor_on_bank(u32                   *visible_,
                      const NativeHwCommand *command_,
                      s32                    orb_x_,
                      const IndexedCelBank  *bank_)
{
  s32 top = command_->y;
  s32 bottom = (top + (s32)command_->rows);
  const s32 end = (HW_ORB_Y + NativeHw_ORB_ROWS);
  const u32 *mask;
  s32 x;
  u32 high;
  u32 *gate;

  if((bottom <= HW_ORB_Y) || (top >= end) || (command_->x >= (orb_x_ + HW_ORB_WIDTH)) ||
     ((command_->x + (s32)(command_->member.width * command_->repeat_x)) <= orb_x_))
    return 1;
  if(top < HW_ORB_Y)
    top = HW_ORB_Y;
  if(bottom > end)
    bottom = end;
  if(command_->repeat_x != 1U)
    return _hw_apply_orb_actor(visible_, command_, orb_x_, top, bottom);
  mask = indexed_cel_orb_rows(bank_, &command_->member);
  if(mask == NULL)
    return _hw_apply_orb_actor(visible_, command_, orb_x_, top, bottom);
  mask += (2U * (command_->source_y + (u32)(top - command_->y)));
  gate = (visible_ + (top - HW_ORB_Y));
  x = (command_->x - orb_x_);
  assert((x > -HW_ORB_WIDTH) && (x < HW_ORB_WIDTH));
  high = (((command_->queue_flags & 0x80U) != 0U) || (command_->material != 0U)) ? 0U : 0xffffffffU;
  if(x < 0)
    {
      for(; top < bottom; top++, gate++, mask += 2)
        *gate = ((*gate & ~(mask[0] >> (u32)-x)) | ((mask[1] & high) >> (u32)-x));
    }
  else
    {
      for(; top < bottom; top++, gate++, mask += 2)
        *gate = ((*gate & ~(mask[0] << (u32)x)) | ((mask[1] & high) << (u32)x));
    }

  return 1;
}


static
__inline
void
_hw_orb_decode_quad(u8 *out_, u32 word_, u32 mask_)
{
  u32 low = (word_ & 0xffffU);
  u32 high = (word_ >> 16);

  out_[0] = (u8)((mask_ & 1U) ? ((low & 15U) | ((high << 4) & 240U)) : HW_ORB_KEY);
  out_[1] = (u8)((mask_ & 2U) ? (((low >> 4) & 15U) | (high & 240U)) : HW_ORB_KEY);
  out_[2] = (u8)((mask_ & 4U) ? (((low >> 8) & 15U) | ((high >> 4) & 240U)) : HW_ORB_KEY);
  out_[3] = (u8)((mask_ & 8U) ? (((low >> 12) & 15U) | ((high >> 8) & 240U)) : HW_ORB_KEY);
}


// Each coverage byte describes two consecutive packed quartets.
static
void
_hw_orb_decode_values(u8 *out_, const NativeTerrainTile *tile_)
{
  const u32 *words = tile_->words;
  const u8 *coverage = tile_->coverage;
  u32 pair;

  for(pair = 0U; pair < (NativeHw_ORB_ROWS * NativeTerrain_ROW_MASK_BYTES); pair++)
    {
      u32 mask = ((coverage == NULL) ? 255U : coverage[pair]);
      u32 first = NativeTerrain_WORD(words);
      u32 second = NativeTerrain_WORD(words + 1);

      _hw_orb_decode_quad(out_, first, mask);
      _hw_orb_decode_quad((out_ + 4U), second, (mask >> 4));
      words += 2;
      out_ += 8;
    }
}


// Selects (filling on first use) the cached indices of one orb source
// tile: covered pixels keep their index and uncovered pixels read 127.
static
void
_hw_orb_select_values(NativeHw *hw_, const NativeTerrainTile *source_)
{
  u32 slot;

  for(slot = 0U; slot < 4U; slot++)
    if((hw_->orb_value_words[slot] == source_->words) &&
       (hw_->orb_value_coverage[slot] == source_->coverage))
      {
        hw_->orb_value_slot = slot;
        return;
      }
  slot = hw_->orb_value_next;
  hw_->orb_value_next = ((slot + 1U) & 3U);
  hw_->orb_value_words[slot] = source_->words;
  hw_->orb_value_coverage[slot] = source_->coverage;
  hw_->orb_value_slot = slot;
  _hw_orb_decode_values(hw_->orb_values[slot], source_);
}


static
u16 *
_hw_row_pixels(u32 *bits_, s32 y_);


// Walk set lanes in ascending word order. Dense paired runs never need
// a destination read; single lanes preserve every bit of the other half.
static
void
_hw_draw_orb_pair(u32       *out_,
                  const u8  *values_,
                  const u16 *palette_,
                  u32        upper_,
                  u32        lower_,
                  u32        high_)
{
  const u32 skip = 4U;
  const u32 skip_mask = ((1U << skip) - 1U);

  while((upper_ | lower_) != 0U)
    {
      if((upper_ & lower_ & 1U) != 0U)
        {
          do
            {
              u32 color0 = palette_[values_[0] | high_];
              u32 color1 = palette_[values_[HW_ORB_WIDTH] | high_];

              *out_ = ((color0 << 16U) | color1);
              out_++;
              values_++;
              upper_ >>= 1U;
              lower_ >>= 1U;
            }
          while((upper_ & lower_ & 1U) != 0U);
          continue;
        }

      if(((upper_ | lower_) & skip_mask) == 0U)
        {
          upper_ >>= skip;
          lower_ >>= skip;
          out_ += skip;
          values_ += skip;
          continue;
        }

      if((upper_ & 1U) != 0U)
        *out_ = ((*out_ & 0x0000ffffU) | ((u32)palette_[values_[0] | high_] << 16U));
      else if((lower_ & 1U) != 0U)
        *out_ = ((*out_ & 0xffff0000U) | palette_[values_[HW_ORB_WIDTH] | high_]);
      out_++;
      values_++;
      upper_ >>= 1U;
      lower_ >>= 1U;
    }
}


// The orb's gated drawable pixels, written where the software orb writes.
// The orb starts on an even row, so each LRFORM word holds one pixel of two
// orb rows.
static
void
_hw_cpu_orb(NativeHw *hw_, s32 top_, s32 bottom_, u32 wet_, u32 *bits_)
{
  const u16 *palette = hw_->palette;
  u32 high = (wet_ ? 128U : 0U);
  u32 slot = hw_->orb_value_slot;
  const u8 *values = hw_->orb_values[slot];
  const u8 *coverage = hw_->orb_value_coverage[slot];
  const u32 *visible = hw_->_painter_orb_gate;
  u32 y;

  if(visible == NULL)
    visible = hw_->orb_visible;

  for(y = 0U; y < (u32)NativeHw_ORB_ROWS; y += 2U, values += (2U * HW_ORB_WIDTH))
    {
      s32 row = (HW_ORB_Y + (s32)y);
      u32 gate0 = (((row >= top_) && (row < bottom_)) ? visible[y] : 0U);
      u32 gate1 = ((((row + 1) >= top_) && ((row + 1) < bottom_)) ?
                   visible[y + 1U] : 0U);
      u32 *out = (bits_ + (((u32)row >> 1) * 320U) + (u32)hw_->orb_x);

      // The borrowed PTB1 tile rejects 127 in every stored lane. The value
      // cache emits that key only for holes, so source coverage is exactly
      // the set of non-key decoded values. A NULL mask is fully covered.
      if(coverage != NULL)
        {
          const u8 *mask = (coverage + (y * NativeTerrain_ROW_MASK_BYTES));

          if(gate0 != 0U)
            gate0 &= ((u32)mask[0] | ((u32)mask[1] << 8U) |
                      ((u32)mask[2] << 16U) | ((u32)mask[3] << 24U));
          if(gate1 != 0U)
            gate1 &= ((u32)mask[4] | ((u32)mask[5] << 8U) |
                      ((u32)mask[6] << 16U) | ((u32)mask[7] << 24U));
        }

      if((gate0 | gate1) != 0U)
        _hw_draw_orb_pair(out, values, palette, gate0, gate1, high);
    }
}


static
int
_hw_has_orb_gate(const u32 *visible_)
{
  u32 y;

  for(y = 0U; y < NativeHw_ORB_ROWS; y++)
    {
      if(visible_[y] != 0U)
        return 1;
    }

  return 0;
}


// Gates this draw's orb. The software orb writes only over destination
// indices >= 127 at its queue position: terrain/backdrop at or above 127, wet
// rows, and the sprites recorded before it (gate_count_ commands).
static
NativeHwStatus
_hw_prepare_orb(NativeHw *hw_, const NativeTerrainBank *terrain_,
                const u8 *grid_, u32 lw_, u32 lh_, const u8 *sources_,
                s32 camera_x_, s32 camera_y_, u32 orb_tile_, u32 gate_count_)
{
  HwOrbWindow window;
  NativeTerrainTile source;
  u32 visible[NativeHw_ORB_ROWS];
  u32 source_slot;
  u32 i;
  s32 base_x;
  s32 base_y;

  hw_->orb_ready = 0U;
  // Pre-shifted orb art sits at physical quad 64: screen x 256 - phase.
  hw_->orb_x = (HW_ORB_X - (s32)((u32)camera_x_ & 3U));
  if(orb_tile_ >= 256U)
    return NativeHwStatus_OK;
  // Cached terrain masks belong to one terrain bank generation.
  if(!hw_->orb_cache_valid || (hw_->orb_generation != hw_->terrain_generation) ||
     (hw_->orb_bank_generation != terrain_->generation))
    {
      memset(hw_->orb_storage, 0, NativeHw_ORB_STORAGE_BYTES);
      memset(hw_->orb_value_words, 0, sizeof(hw_->orb_value_words));
      memset(hw_->orb_value_coverage, 0, sizeof(hw_->orb_value_coverage));
      memset(hw_->orb_mask_keys, 0, sizeof(hw_->orb_mask_keys));
      hw_->orb_mask_phase = 0xffffffffU;
      hw_->orb_generation = hw_->terrain_generation;
      hw_->orb_bank_generation = terrain_->generation;
      hw_->orb_cache_valid = 1;
    }
  source_slot = sources_[orb_tile_];
  if(!native_terrain_get(terrain_, source_slot, &source))
    return NativeHwStatus_DECLINE;
  if(source.words == NULL)
    return NativeHwStatus_OK;

  if(hw_->_painter_orb_gate != NULL)
    {
      if(_hw_has_orb_gate(hw_->_painter_orb_gate))
        {
          _hw_orb_select_values(hw_, &source);
          hw_->orb_ready = 1U;
        }

      return NativeHwStatus_OK;
    }

  window.world_x = (camera_x_ + hw_->orb_x);
  window.world_y = (camera_y_ + HW_ORB_Y);
  base_x = _hw_floor32(window.world_x);
  base_y = _hw_floor32(window.world_y);
  for(i = 0U; i < 4U; i++)
    {
      u32 gx = (u32)(base_x + (s32)(i & 1U));
      u32 gy = (u32)(base_y + (s32)(i >> 1));
      u32 cell;
      u32 slot;

      if((gx >= lw_) || (gy >= lh_))
        {
          window.keys[i] = HW_ORB_OUTSIDE;
          window.tiles[i].words = NULL;
          // Mask cache keys read both planes; leave no stale coverage.
          window.tiles[i].coverage = NULL;
          continue;
        }

      cell = (((gy * lw_) + gx) * 2U);
      slot = sources_[grid_[cell]];
      window.keys[i] = (u16)(slot | (((u32)grid_[cell + 1U] & 128U) << 1));
      if(!native_terrain_get(terrain_, slot, &window.tiles[i]))
        return NativeHwStatus_DECLINE;
    }

  {
    // The rendered rows depend only on the four window cells and the phase,
    // so an unmoved camera reuses the previous masks without rebuilding.
    u32 phase = (((u32)window.world_x & 31U) << 8) | ((u32)window.world_y & 31U);

    if((phase != hw_->orb_mask_phase) ||
       (memcmp(hw_->orb_mask_keys, window.keys, sizeof(window.keys)) != 0))
      {
        _hw_orb_visible_masks(hw_, &window);
        memcpy(hw_->orb_mask_keys, window.keys, sizeof(window.keys));
        hw_->orb_mask_phase = phase;
      }
  }
  for(i = 0U; i < (u32)NativeHw_ORB_ROWS; i++)
    {
      visible[i] = hw_->orb_high[i];
      if(hw_->background_rows[HW_ORB_Y + i] >= 127U)
        visible[i] |= hw_->orb_backdrop[i];
      // Wet destinations carry index bit 7.
      if((HW_ORB_Y + i) >= hw_->water_row)
        visible[i] = 0xffffffffU;
    }
  if(hw_->_painter_seam != NULL)
    painter_seam_patch_orb(hw_->_painter_seam, visible, hw_->orb_x);

  // Replay even an empty base gate: sprite indices 127..255 can open it.
  for(i = 0U; i < gate_count_; i++)
    {
      const NativeHwCommand *command = &hw_->commands[i];

      if((command->kind == NativeHw_COMMAND_SPRITE) &&
         !_hw_orb_actor_on_bank(visible, command, hw_->orb_x, hw_->sprite_bank))
        return NativeHwStatus_DECLINE;
    }

  if(!_hw_has_orb_gate(visible))
    return NativeHwStatus_OK;
  _hw_orb_select_values(hw_, &source);
  memcpy(hw_->orb_visible, visible, sizeof(visible));
  hw_->orb_ready = 1U;
  return NativeHwStatus_OK;
}


static
int
_hw_sprite_member(const NativeHw *hw_, const IndexedCelMember *member_)
{
  const u8 *address = member_->bytes;
  const u8 *base = hw_->sprite_bank->bytes;

  return ((base != NULL) && (address != NULL) && (address >= base) &&
           ((u32)(address - base) < hw_->sprite_bank->size) &&
           (member_->size <= (hw_->sprite_bank->size -
                              (u32)(address - base))));
}


// Terrain CCBs copy this mapping, PIXC and coded BPP8 template. CCB zero is a
// skipped head so every terrain submission can start at CCB one.
static
void
_hw_bind_background(NativeHw *hw_)
{
  CCB *cel = &hw_->background_cel;

  cel->ccb_Flags = NativeTile8_CCB_FLAGS;
  cel->ccb_HDX = NativeTile8_CCB_HDX;
  cel->ccb_VDY = NativeTile8_CCB_VDY;
  cel->ccb_PIXC = NativeTile8_CCB_PIXC;
  cel->ccb_PRE0 = (((HW_BACKGROUND_ROWS - 1U) << 6) | NativeTile8_PRE0_BPP8);
  cel->ccb_PRE1 = ((78U << 16) | NativeTile8_PRE1_TLLSB_PDC0 | 319U);
  cel->ccb_Width = 320;
  cel->ccb_Height = HW_BACKGROUND_ROWS;
}


// Skip only whole bursts covered by closed cells on both scanlines.
static
void
_hw_fill_block_band(u32       *out_,
                    const u32 *pairs_,
                    u32        count_,
                    u32        closed_,
                    s32        x_)
{
  s32 filled_to = 0;
  s32 alignment = (HW_BACKDROP_BLOCK_WORDS - 1);

  while(closed_ != 0U)
    {
      s32 left;
      s32 right;

      while((closed_ & 1U) == 0U)
        {
          closed_ >>= 1;
          x_ += NativeTile8_WIDTH;
        }

      left = (x_ + alignment) & ~alignment;
      do
        {
          closed_ >>= 1;
          x_ += NativeTile8_WIDTH;
        }
      while((closed_ & 1U) != 0U);

      if(left >= GAME_SCREEN_W)
        break;
      right = (x_ & ~alignment);
      if(right > GAME_SCREEN_W)
        right = GAME_SCREEN_W;
      if(left < 0)
        left = 0;
      if(right <= left)
        continue;
      if(filled_to < left)
        lrform_fill_blocks_armv3((out_ + filled_to), pairs_, count_, (u32)(left - filled_to));
      filled_to = right;
    }

  if(filled_to == 0)
    lrform_fill_pairs_armv3(out_, pairs_, count_);
  else if(filled_to < GAME_SCREEN_W)
    lrform_fill_blocks_armv3((out_ + filled_to), pairs_, count_, (u32)(GAME_SCREEN_W - filled_to));
}


// Closed plan columns of a tile row; rows outside the plan have none.
static
u32
_hw_closed_row(const NativeHw *hw_, u32 row_)
{
  return ((row_ < hw_->plan_rows) ? hw_->plan_closed_columns[row_] : 0U);
}


// Closed columns covering one view row; without a plan nothing is closed.
static
u32
_hw_backdrop_row_closed(const NativeHw *hw_, s32 y_, s32 origin_y_)
{
  s32 offset = (y_ - origin_y_);

  if(!hw_->plan_valid || (offset < 0))
    return 0U;
  return _hw_closed_row(hw_, ((u32)offset / NativeTile8_HEIGHT));
}


// Closed columns covering the pair starting at even view row y_. A pair
// straddling a tile-row boundary needs both rows closed. *next_ is the next
// even row whose pair may have a different mask.
static
u32
_hw_backdrop_pair_closed(const NativeHw *hw_, s32 y_, s32 origin_y_, s32 *next_)
{
  s32 offset = (y_ - origin_y_);
  s32 top;
  u32 row;

  if(offset < 0)
    {
      *next_ = ((origin_y_ + 1) & ~1);
      return 0U;
    }

  row = ((u32)offset / NativeTile8_HEIGHT);
  top = (origin_y_ + (s32)(row * NativeTile8_HEIGHT));
  if((y_ + 1) < (top + NativeTile8_HEIGHT))
    {
      *next_ = ((top + NativeTile8_HEIGHT) & ~1);
      return _hw_closed_row(hw_, row);
    }

  *next_ = (y_ + 2);
  return (_hw_closed_row(hw_, row) & _hw_closed_row(hw_, (row + 1U)));
}


static
void
_hw_fill_backdrop_band(u32       *out_,
                       const u32 *pairs_,
                       s32        start_,
                       s32        first_,
                       s32        last_,
                       u32        closed_,
                       s32        origin_x_)
{
  u32 *out = (out_ + ((first_ >> 1) * GAME_SCREEN_W));
  const u32 *pairs = (pairs_ + ((first_ - start_) >> 1));
  u32 count = ((u32)(last_ - first_) >> 1);

  if(closed_ == 0U)
    lrform_fill_pairs_armv3(out, pairs, count);
  else
    _hw_fill_block_band(out, pairs, count, closed_, origin_x_);
}


// Tile rows may start on either LRFORM lane. Consecutive pairs with equal
// closed masks share one band; a straddling pair uses the intersection of
// its two rows, so a skipped burst is closed on both scanlines.
static
void
_hw_fill_backdrop_pairs(const NativeHw *hw_,
                        u32            *out_,
                        const u32      *pairs_,
                        s32             start_,
                        s32             end_,
                        s32             origin_x_,
                        s32             origin_y_)
{
  s32 band = start_;
  s32 y;
  u32 band_closed = _hw_backdrop_pair_closed(hw_, start_, origin_y_, &y);

  while(y < end_)
    {
      s32 next;
      u32 closed = _hw_backdrop_pair_closed(hw_, y, origin_y_, &next);

      if(closed != band_closed)
        {
          _hw_fill_backdrop_band(out_, pairs_, start_, band, y, band_closed, origin_x_);
          band = y;
          band_closed = closed;
        }

      y = next;
    }

  _hw_fill_backdrop_band(out_, pairs_, start_, band, end_, band_closed, origin_x_);
}


// One scanline of an LRFORM pair: keep_ preserves the other lane. Closed
// cells cover the whole scanline, so they are skipped at cell precision.
static
void
_hw_fill_backdrop_lane(u32 *word_, u32 keep_, u32 color_, u32 closed_, s32 x_)
{
  s32 x = 0;
  s32 end;

  while(closed_ != 0U)
    {
      while((closed_ & 1U) == 0U)
        {
          closed_ >>= 1;
          x_ += NativeTile8_WIDTH;
        }

      end = ((x_ < GAME_SCREEN_W) ? x_ : GAME_SCREEN_W);
      for(; x < end; x++)
        word_[x] = ((word_[x] & keep_) | color_);
      do
        {
          closed_ >>= 1;
          x_ += NativeTile8_WIDTH;
        }
      while((closed_ & 1U) != 0U);

      if(x < x_)
        x = x_;
      if(x >= GAME_SCREEN_W)
        return;
    }

  for(; x < GAME_SCREEN_W; x++)
    word_[x] = ((word_[x] & keep_) | color_);
}


typedef struct HwViewPass
  {
    const NativeTerrainBank *terrain;
    const u8 *grid;
    u32 lw;
    const u8 *sources;
    s32 left;
    s32 right;
    s32 top_tile;
    s32 bottom_tile;
    s32 camera_x;
    s32 camera_y;
    s32 origin_x;
    s32 origin_y;
    u32 backdrop;
  } HwViewPass;


// The fill and emitter share the same clipped tile origin.
// The backdrop is one live palette color per row. Coded BPP8 cannot index
// colors above 31 through one PLUT, so fill the LRFORM rows directly; the
// software presenter uses the same palette entry for each row index. Only
// rows [top_, bottom_) of the span are written; wet rows read index | 128.
static
void
_hw_fill_background(NativeHw         *hw_,
                    const HwViewPass *pass_,
                    u32               top_,
                    u32               bottom_,
                    u32               wet_)
{
  u32 start = (pass_->backdrop >> HW_BACKGROUND_ROW_SHIFT);
  u32 end = (start + (pass_->backdrop & ((1U << HW_BACKGROUND_ROW_SHIFT) - 1U)));
  u32 pairs[(HW_BACKGROUND_ROWS + 1U) / 2U];
  const u16 *palette = hw_->palette;
  const u8 *rows = hw_->background_rows;
  u32 high = (wet_ ? 128U : 0U);
  Bitmap *bitmap;
  u32 *bits;
  u32 y;

  hw_->terrain_cels[0] = hw_->background_cel;
  hw_->terrain_cels[0].ccb_Flags |= CCB_SKIP;
  hw_->terrain_cels[0].ccb_NextPtr = (hw_->terrain_cels + 1U);
  if(start < top_)
    start = top_;
  if(end > bottom_)
    end = bottom_;
  if(start >= end)
    return;
  bitmap = (Bitmap *)LookupItem(hw_->bitmap);
  assert((bitmap != NULL) && (bitmap->bm_Width == 320) &&
         (end <= HW_BACKGROUND_ROWS));
  bits = (u32 *)bitmap->bm_Buffer;
  if((start & 1U) != 0U)
    {
      // An odd first row is the low halfword of its LRFORM pair.
      _hw_fill_backdrop_lane((bits + ((start >> 1) * 320U)), 0xffff0000U,
                             palette[rows[start] | high],
                             _hw_backdrop_row_closed(hw_, (s32)start, pass_->origin_y),
                             pass_->origin_x);
      start++;
    }
  if(((end & 1U) != 0U) && (start < end))
    {
      // An even last row is the high halfword of its LRFORM pair.
      end--;
      _hw_fill_backdrop_lane((bits + ((end >> 1) * 320U)), 0x0000ffffU,
                             ((u32)palette[rows[end] | high] << 16),
                             _hw_backdrop_row_closed(hw_, (s32)end, pass_->origin_y),
                             pass_->origin_x);
    }
  if(start >= end)
    return;
  for(y = start; y < end; y += 2U)
    pairs[((y - start) >> 1)] = (((u32)palette[rows[y] | high] << 16) |
                                 palette[rows[y + 1U] | high]);
  if(hw_->plan_valid)
    _hw_fill_backdrop_pairs(hw_, bits, pairs, (s32)start, (s32)end,
                            pass_->origin_x, pass_->origin_y);
  else
    lrform_fill_pairs_armv3((bits + ((start >> 1) * 320U)), pairs, ((end - start) >> 1));
}


u32
native_hw_bind(NativeHw *hw_, void *tile_storage_, u32 tile_bytes_,
               const IndexedCelBank *sprites_,
               NativeHwCommand *commands_, u32 command_count_,
               CCB *terrain_cels_, u32 terrain_count_,
               CCB *actor_cels_, u32 actor_count_)
{
  if((hw_ == NULL) || (tile_storage_ == NULL) || (sprites_ == NULL) ||
     (commands_ == NULL) || (terrain_cels_ == NULL) || (actor_cels_ == NULL) ||
     (terrain_cels_ == actor_cels_) ||
     (tile_bytes_ < NativeTile8_STORAGE_BYTES) || (command_count_ == 0U) ||
     (command_count_ > NativeHw_MAX_COMMANDS) ||
     (terrain_count_ < 16U) || (actor_count_ < 16U))
    return 0;
  memset(hw_, 0, sizeof(*hw_));
  if(native_tile8_bind(&hw_->tiles, tile_storage_, tile_bytes_) !=
     NativeTile8Status_OK)
    return 0;
  hw_->sprite_bank = sprites_;
  hw_->commands = commands_;
  hw_->terrain_cels = terrain_cels_;
  hw_->actor_cels = actor_cels_;
  hw_->command_capacity = command_count_;
  hw_->terrain_capacity = terrain_count_;
  hw_->actor_capacity = actor_count_;
  _hw_bind_background(hw_);
  {
    u32 y;
    u8 *row = (u8 *)hw_->solid31_rows;

    // Zero row offset selects the minimum eight bytes. One repeat paints 32.
    for(y = 0U; y < NativeTile8_HEIGHT; y++, row += NativeTile8_ROW_MIN)
      {
        row[2] = 0xdfU;
        row[3] = 31U;
      }
  }
  return NativeTile8_STORAGE_BYTES;
}


void
native_hw_scratch(NativeHw *hw_, u32 *pair_words_)
{
  NativeHwAux *aux;

  assert(hw_ != NULL);
  assert(pair_words_ != NULL);
  aux = (NativeHwAux *)(pair_words_ + NativeHw_PAIR_WORDS);
  memset(aux, 0, sizeof(*aux));
  hw_->pair_words = pair_words_;
  hw_->panel_storage = aux->panel_storage;
  hw_->material_plut = aux->material_plut;
  hw_->orb_storage = aux->orb_storage;
  hw_->orb_values = aux->orb_values;
  hw_->palette_seen = aux->terrain_palette;
  hw_->tiles.pair_enabled = 1U;
  hw_->tiles.pair_dirty = 1U;
  hw_->background_rows = aux->background_rows;
  _hw_panel_encode(hw_);
}


void
native_hw_detach(NativeHw *hw_)
{
  if(hw_ == NULL)
    return;
  memset(hw_, 0, sizeof(*hw_));
}


static
void
_hw_expand_foreground(u8 *out_, const u32 *words_)
{
  const u8 *coverage = ((const u8 *)words_ + NativeTerrain_WORD_BYTES);
  u32 q;

  for(q = 0U; q < (NativeTerrain_WORD_BYTES / sizeof(*words_)); q++)
    {
      u32 word = NativeTerrain_WORD(words_ + q);
      u32 mask = (coverage[q >> 1] >> ((q & 1U) * 4U));
      u32 lane;

      for(lane = 0U; lane < 4U; lane++)
        {
          *out_++ = (u8)(((mask & 1U) != 0U) ? ((word & 15U) | ((word & 0xf0000U) >> 12)) : 127U);
          word >>= 4;
          mask >>= 1;
        }
    }
}


int
native_hw_prepare_foreground(NativeHwForeground       *view_,
                             const NativeTerrainBank  *terrain_,
                             const u32                *counts_,
                             u32                       event_generation_)
{
  u32 first = 0U;
  u32 second = 0U;
  u32 id;
  u32 a = 0U;
  u32 b = 0U;

  assert(view_ != NULL);
  assert(counts_ != NULL);
  assert((terrain_ != NULL) && (terrain_->bytes != NULL) && (terrain_->generation != 0U));
  assert(event_generation_ != 0U);
  for(id = terrain_->opaque_count; id < terrain_->entry_count; id++)
    {
      u32 count = counts_[id];

      // Resolve equal frequencies by descending physical PTB1 dictionary ID.
      if((count != 0U) && (count >= a))
        {
          second = first;
          b = a;
          first = id;
          a = count;
        }
      else if((count != 0U) && (count >= b))
        {
          second = id;
          b = count;
        }
    }

  if(a == 0U)
    return 0;
  view_->sources[0] = native_terrain_mixed_words(terrain_, first);
  view_->sources[1] = NULL;
  _hw_expand_foreground(view_->pixels[0], view_->sources[0]);
  if(b != 0U)
    {
      view_->sources[1] = native_terrain_mixed_words(terrain_, second);
      _hw_expand_foreground(view_->pixels[1], view_->sources[1]);
    }

  view_->terrain_generation = terrain_->generation;
  view_->event_generation = event_generation_;
  return 1;
}


void
native_hw_set_foreground(NativeHw                 *hw_,
                         const NativeHwForeground *view_,
                         const NativeTerrainBank  *terrain_)
{
  assert(hw_ != NULL);
  assert((view_ == NULL) == (terrain_ == NULL));
  assert((view_ == NULL) || (hw_->sprite_bank != NULL));
  hw_->_foreground_bank = terrain_;
  hw_->_foreground = view_;
}


void
native_hw_begin(NativeHw *hw_, Item bitmap_, const u16 *palette_,
                u32 terrain_generation_, const u8 *background_rows_,
                int hud_)
{
  if(hw_ == NULL)
    return;
  hw_->_drawn = 0;
  if((hw_->commands == NULL) || (bitmap_ <= 0) ||
     (palette_ == NULL) || (terrain_generation_ == 0U) ||
     (background_rows_ == NULL))
    return;
  hw_->bitmap = bitmap_;
  hw_->palette = palette_;
  hw_->_painter_seam = NULL;
  hw_->_painter_orb_gate = NULL;
  hw_->terrain_generation = terrain_generation_;
  memcpy(hw_->background_rows, background_rows_, NativeHw_VIEW_ROWS);
  hw_->command_count = 0;
  hw_->hud_count = 0;
  hw_->hud_group = 0U;
  {
    u32 hud_group_index;
    for(hud_group_index = 0U; hud_group_index < (u32)NativeHw_HUD_GROUPS;
        hud_group_index++)
      hw_->hud_group_commands[hud_group_index] = 0U;
  }
  hw_->hud_frame = (hud_ && hw_->hud_ready);
  hw_->water_row = HW_BACKGROUND_ROWS;
  hw_->unsupported = 0;
  hw_->active = 1;
}


void
native_hw_painter_view(NativeHw          *hw_,
                       const PainterSeam *seam_,
                       const u32         *orb_gate_)
{
  assert(hw_ != NULL);
  assert(hw_->active);
  hw_->_painter_seam = seam_;
  hw_->_painter_orb_gate = orb_gate_;
}


void
native_hw_water(NativeHw *hw_, s32 water_row_)
{
  if(hw_ == NULL)
    return;
  if(water_row_ < 0)
    water_row_ = 0;
  hw_->water_row = ((water_row_ > HW_BACKGROUND_ROWS) ?
                    HW_BACKGROUND_ROWS : (u32)water_row_);
}


static
NativeHwCommand *
_hw_next_command(NativeHw *hw_)
{
  NativeHwCommand *command;

  if((hw_ == NULL) || !hw_->active || hw_->unsupported)
    return NULL;
  if(hw_->command_count >= hw_->command_capacity)
    {
      hw_->unsupported = 1;
      return NULL;
    }
  command = hw_->commands + hw_->command_count++;
  memset(command, 0, sizeof(*command));
  return command;
}


static
int
_hw_member_admissible(const IndexedCelMember *member_, u32 source_y_, u32 rows_,
                      u32 repeat_x_, u32 material_)
{
  return ((member_ != NULL) && (repeat_x_ != 0U) && (repeat_x_ <= 336U) &&
          (source_y_ <= member_->height) && (rows_ <= (member_->height - source_y_)) &&
          ((material_ <= 15U) || (material_ == NativeNibbleMaterial_HURT)) &&
          (member_->layer_count != 0U) && (member_->layer_count <= HW_MAX_LAYERS));
}


// The opaque status panel starts at GAME_VIEW_H and is drawn after the view,
// so a rectangle wholly outside the view cannot contribute a pixel.
static
int
_hw_outside_view(s32 x_, s32 y_, s32 width_, s32 height_)
{
  return ((x_ >= GAME_SCREEN_W) || ((x_ + width_) <= 0) ||
          (y_ >= GAME_VIEW_H) || ((y_ + height_) <= 0));
}


static
int
_hw_record_member(NativeHw *hw_, const IndexedCelMember *member_,
                  s32 x_, s32 y_, u32 source_y_, u32 rows_,
                  u32 repeat_x_, u32 material_, u32 queue_flags_, u32 kind_)
{
  NativeHwCommand *command;

  if((hw_ == NULL) || !hw_->active || hw_->unsupported)
    return 0;
  if(!_hw_member_admissible(member_, source_y_, rows_, repeat_x_, material_) ||
     ((kind_ == NativeHw_COMMAND_SPRITE) && !_hw_sprite_member(hw_, member_)))
    {
      hw_->unsupported = 1;
      return 0;
    }
  if((rows_ == 0U) ||
     _hw_outside_view(x_, y_, (s32)(member_->width * repeat_x_), (s32)rows_))
    return 1;
  command = _hw_next_command(hw_);
  if(command == NULL)
    return 0;
  command->member = *member_;
  command->x = x_;
  command->y = y_;
  command->source_y = source_y_;
  command->rows = rows_;
  command->repeat_x = repeat_x_;
  command->material = material_;
  command->queue_flags = queue_flags_;
  command->kind = (u8)kind_;
  return 1;
}


int
native_hw_record(NativeHw *hw_, const IndexedCelMember *member_,
                 s32 x_, s32 y_, u32 source_y_, u32 rows_,
                 u32 repeat_x_, u32 material_, u32 queue_flags_)
{
  return _hw_record_member(hw_, member_, x_, y_, source_y_, rows_, repeat_x_,
                           material_, queue_flags_, NativeHw_COMMAND_SPRITE);
}


int
native_hw_record_glyph(NativeHw *hw_, const IndexedCelMember *member_,
                       s32 x_, s32 y_, u32 source_y_, u32 rows_,
                       u32 repeat_x_, u32 material_)
{
  return _hw_record_member(hw_, member_, x_, y_, source_y_, rows_, repeat_x_,
                           material_, 0U, NativeHw_COMMAND_GLYPH);
}


int
native_hw_record_foreground(NativeHw *hw_, const u32 *words_, const u8 *coverage_,
                            u32 op_, s32 x_, s32 y_, u32 width_, u32 height_,
                            u32 source_x_, u32 source_y_)
{
  NativeHwCommand *command;

  if((hw_ == NULL) || !hw_->active || hw_->unsupported)
    return 0;
  if((op_ > NativeHw_FOREGROUND_OPAQUE) || (width_ == 0U) || (height_ == 0U) ||
     ((source_x_ + width_) > NativeTile8_WIDTH) ||
     ((source_y_ + height_) > NativeTile8_HEIGHT))
    {
      hw_->unsupported = 1;
      return 0;
    }
  if(((words_ == NULL) && (op_ != NativeHw_FOREGROUND_OPAQUE)) ||
     _hw_outside_view(x_, y_, (s32)width_, (s32)height_))
    return 1;
  command = _hw_next_command(hw_);
  if(command == NULL)
    return 0;
  command->kind = NativeHw_COMMAND_FOREGROUND;
  command->op = (u8)op_;
  command->x = x_;
  command->y = y_;
  command->repeat_x = width_;
  command->rows = height_;
  command->material = source_x_;
  command->source_y = source_y_;
  command->words = words_;
  command->coverage = coverage_;
  return 1;
}


int
native_hw_record_fill(NativeHw *hw_, s32 x_, s32 y_, u32 width_, u32 height_,
                      u32 index_)
{
  NativeHwCommand *command;

  if((hw_ == NULL) || !hw_->active || hw_->unsupported)
    return 0;
  if(index_ > 255U)
    {
      hw_->unsupported = 1;
      return 0;
    }
  if((width_ == 0U) || (height_ == 0U) ||
     _hw_outside_view(x_, y_, (s32)width_, (s32)height_))
    return 1;
  command = _hw_next_command(hw_);
  if(command == NULL)
    return 0;
  command->kind = NativeHw_COMMAND_FILL;
  command->x = x_;
  command->y = y_;
  command->repeat_x = width_;
  command->rows = height_;
  command->material = index_;
  return 1;
}


int
native_hw_record_orb(NativeHw *hw_, u32 tile_)
{
  NativeHwCommand *command;

  if(tile_ >= 256U)
    return 1;
  command = _hw_next_command(hw_);
  if(command == NULL)
    return 0;
  command->kind = NativeHw_COMMAND_ORB;
  command->y = HW_ORB_Y;
  command->rows = NativeHw_ORB_ROWS;
  command->material = tile_;
  return 1;
}


int
native_hw_reuse_hud(NativeHw *hw_)
{
  if((hw_ == NULL) || !hw_->active || !hw_->hud_frame ||
     (hw_->hud_chain_commands == 0U) ||
     (hw_->hud_chain_palette == NULL) ||
     (hw_->hud_chain_font_generation != font_world_glyph_bank()->generation))
    return 0;
  hw_->hud_count = hw_->hud_chain_commands;
  hw_->hud_group = 0U;
  {
    u32 hud_group_index;
    for(hud_group_index = 0U; hud_group_index < (u32)NativeHw_HUD_GROUPS;
        hud_group_index++)
      hw_->hud_group_commands[hud_group_index] =
        hw_->hud_chain_group_commands[hud_group_index];
  }
  return 1;
}


void
native_hw_hud_group(NativeHw *hw_, u32 group_)
{
  if((hw_ != NULL) && (group_ < (u32)NativeHw_HUD_GROUPS))
    hw_->hud_group = group_;
}


int
native_hw_record_hud(NativeHw *hw_, const IndexedCelMember *member_,
                     s32 x_, s32 y_, u32 source_y_, u32 rows_,
                     u32 repeat_x_, u32 material_)
{
  NativeHwCommand *command;
  u32 group;

  if((hw_ == NULL) || !hw_->active || !hw_->hud_frame ||
     (member_ == NULL) || (material_ != 0U) ||
     (hw_->hud_count >= (u32)NativeHw_MAX_HUD_COMMANDS) ||
     (repeat_x_ == 0U) || (repeat_x_ > 336U) ||
     (source_y_ > member_->height) ||
     (rows_ > (member_->height - source_y_)) ||
     (member_->layer_count == 0U) ||
     (member_->layer_count > HW_MAX_LAYERS))
    {
      if(hw_ != NULL)
        hw_->hud_serial++;
      return 0;
    }
  group = hw_->hud_group;
  if(group >= (u32)NativeHw_HUD_GROUPS)
    group = NativeHw_HUD_PANEL;
  command = &hw_->hud_commands[hw_->hud_count];
  hw_->hud_count++;
  hw_->hud_group_commands[group]++;
  hw_->hud_serial++;
  // Several simulation paints can record before one HUD draw. A change stays
  // dirty until that draw rewrites its CCBs, even if a later paint repeats it.
  if((command->member.bytes == member_->bytes) &&
     (command->member.size == member_->size) &&
     (command->member.width == member_->width) &&
     (command->member.height == member_->height) &&
     (command->member.layer_count == member_->layer_count) &&
     (command->member.flags == member_->flags) &&
     (command->x == x_) && (command->y == y_) &&
     (command->source_y == source_y_) && (command->rows == rows_) &&
     (command->repeat_x == repeat_x_) && (command->group == group))
    return 1;
  hw_->hud_command_dirty[hw_->hud_count - 1U] = 1U;
  if(command->group < (u32)NativeHw_HUD_GROUPS)
    hw_->hud_group_palette[command->group] = NULL;
  hw_->hud_group_palette[group] = NULL;
  command->member = *member_;
  command->x = x_;
  command->y = y_;
  command->source_y = source_y_;
  command->rows = rows_;
  command->repeat_x = repeat_x_;
  command->material = 0U;
  command->queue_flags = 0U;
  command->group = (u8)group;
  return 1;
}


void
native_hw_hud_panel_begin(NativeHw *hw_)
{
  u32 index;

  if(hw_ == NULL)
    return;
  if((hw_->hud_serial != hw_->hud_sealed_serial) ||
     (hw_->hud_sealed_font != font_world_glyph_bank()->generation))
    {
      for(index = 0U; index < (u32)NativeHw_HUD_SECTIONS; index++)
        hw_->hud_sections[index].valid = 0U;
    }
}


void
native_hw_hud_panel_end(NativeHw *hw_)
{
  if(hw_ == NULL)
    return;
  hw_->hud_sealed_serial = hw_->hud_serial;
  hw_->hud_sealed_font = font_world_glyph_bank()->generation;
}


int
native_hw_hud_replay(NativeHw *hw_, u32 section_, u32 group_, u32 count_,
                     const u32 *key_)
{
  NativeHwHudSection *section;
  u32 first;

  if((hw_ == NULL) || !hw_->active || !hw_->hud_frame ||
     (section_ >= (u32)NativeHw_HUD_SECTIONS) ||
     (group_ >= (u32)NativeHw_HUD_GROUPS) || (count_ == 0U) ||
     ((hw_->hud_count + count_) > (u32)NativeHw_MAX_HUD_COMMANDS))
    return 0;
  section = &hw_->hud_sections[section_];
  first = hw_->hud_count;
  if(section->valid && (section->first == first) && (section->count == count_) &&
     (section->group == group_) && (section->key[0] == key_[0]) &&
     (section->key[1] == key_[1]) && (section->key[2] == key_[2]))
    {
      hw_->hud_count += count_;
      hw_->hud_group_commands[group_] += count_;
      hw_->hud_serial += count_;
      return 1;
    }
  section->valid = 0U;
  section->first = (u16)first;
  section->count = (u16)count_;
  section->group = (u8)group_;
  section->key[0] = key_[0];
  section->key[1] = key_[1];
  section->key[2] = key_[2];
  return 0;
}


void
native_hw_hud_commit(NativeHw *hw_, u32 section_)
{
  NativeHwHudSection *section;
  u32 index;

  if((hw_ == NULL) || !hw_->active || !hw_->hud_frame ||
     (section_ >= (u32)NativeHw_HUD_SECTIONS))
    return;
  section = &hw_->hud_sections[section_];
  if((section->count == 0U) ||
     (hw_->hud_count != ((u32)section->first + section->count)))
    return;
  for(index = section->first; index < hw_->hud_count; index++)
    if(hw_->hud_commands[index].group != section->group)
      return;
  section->valid = 1U;
}


void
native_hw_forget_hud(NativeHw *hw_)
{
  if(hw_ != NULL)
    memset(hw_->hud_drawn_bitmap, 0, sizeof(hw_->hud_drawn_bitmap));
}


void
native_hw_forget(NativeHw *hw_)
{
  if(hw_ != NULL)
    {
      hw_->active = 0;
      hw_->_drawn = 0;
      hw_->command_count = 0;
      hw_->unsupported = 0;
      hw_->cull_valid = 0;
      hw_->cull_count = 0U;
      hw_->cull_wcount = 0U;
      native_hw_forget_hud(hw_);
    }
}


static
NativeHwStatus
_hw_submit(NativeHw *hw_, CCB *cels_, Err *graphics_error_)
{
  Err error;

#ifdef JAZZ_PROFILE
  {
    u32 profile_start = _hw_profile_now();
    u32 profile_vstart = GrafBase->gf_VBLNumber;

    error = DrawCels(hw_->bitmap, cels_);
    hw_->prof_flush_us += (_hw_profile_now() - profile_start);
    hw_->prof_flush_vbl += (GrafBase->gf_VBLNumber - profile_vstart);
  }
#else
  error = DrawCels(hw_->bitmap, cels_);
#endif
  if(error < 0)
    {
      if(graphics_error_ != NULL)
        *graphics_error_ = error;
      return NativeHwStatus_GRAPHICS;
    }
  return NativeHwStatus_OK;
}


static
void
_hw_link(CCB *cels_, u32 count_)
{
  CCB *last;
  u32 index;

  assert(count_ != 0U);
  for(index = 0U; index < (count_ - 1U); index++)
    {
      cels_[index].ccb_Flags &= ~CCB_LAST;
      cels_[index].ccb_NextPtr = cels_ + (index + 1U);
    }
  last = cels_ + (count_ - 1U);
  last->ccb_Flags |= CCB_LAST;
  last->ccb_NextPtr = NULL;
}


static
NativeHwStatus
_hw_flush(NativeHw *hw_, CCB *cels_, u32 count_, Err *graphics_error_)
{
  if(count_ == 0U)
    return NativeHwStatus_OK;
  _hw_link(cels_, count_);
  return _hw_submit(hw_, cels_, graphics_error_);
}


// With paired pages, the ordinary eight pages prefix the same contiguous
// palette snapshot. The HUD and actors still use their original live PLUTs.
static
const u16 *
_hw_terrain_palette(const NativeHw *hw_)
{
  return (hw_->tiles.pair_count != 0U) ? hw_->palette_seen : hw_->palette;
}


static
u32
_hw_wet_terrain_group(u32 group_)
{
  if(group_ < NativeTile8_GROUPS)
    return (group_ | (NativeTile8_GROUPS / 2U));
  return (group_ + NativeTile8_PAIR_GROUPS);
}


static
void
_hw_tile_ccb_ex(NativeHw *hw_, const NativeTile8Cel *tile_,
                const NativeTile8Layer *layer_, s32 x_, s32 y_,
                int load_plut_, CCB *cel_)
{
  memset(cel_, 0, sizeof(*cel_));
  cel_->ccb_Flags = NativeTile8_CCB_FLAGS;
  if(!load_plut_)
    cel_->ccb_Flags &= ~CCB_LDPLUT;
  cel_->ccb_SourcePtr = (CelData *)layer_->rows;
  cel_->ccb_PLUTPtr = (void *)(((layer_->group < NativeTile8_GROUPS) ?
                                hw_->palette : hw_->palette_seen) +
                               (layer_->group * NativeTile8_VALUES));
  cel_->ccb_XPos = x_ << 16;
  cel_->ccb_YPos = y_ << 16;
  cel_->ccb_HDX = NativeTile8_CCB_HDX;
  cel_->ccb_HDY = 0;
  cel_->ccb_VDX = 0;
  cel_->ccb_VDY = NativeTile8_CCB_VDY;
  cel_->ccb_HDDX = 0;
  cel_->ccb_HDDY = 0;
  cel_->ccb_PIXC = NativeTile8_CCB_PIXC;
  cel_->ccb_PRE0 = tile_->pre0;
  cel_->ccb_PRE1 = tile_->pre1;
  cel_->ccb_Width = tile_->width;
  cel_->ccb_Height = tile_->height;
}


static
void
_hw_tile_ccb(NativeHw *hw_, const NativeTile8Cel *tile_,
             const NativeTile8Layer *layer_, s32 x_, s32 y_, CCB *cel_)
{
  _hw_tile_ccb_ex(hw_, tile_, layer_, x_, y_, 1, cel_);
}


enum
  {
    // Material keys: a flat palette index (wet bit included) or this flag
    // plus the wet bit for the plain hurt mapping 32 | (index & 15).
    HW_MATERIAL_HURT = 0x100,
    HW_MATERIAL_NONE = 0x200
  };


// Commands with equal keys write identical material PLUT contents.
static
u32
_hw_material_key(const IndexedCelMember *member_, u32 material_, u32 wet_)
{
  u32 key;

  if(material_ <= 15U)
    key = material_;
  else if((member_->flags & IndexedCel_MEMBER_MASKED) != 0U)
    key = 53U;
  else
    key = HW_MATERIAL_HURT;
  return (wet_ ? (key | 128U) : key);
}


// Map a material key's source indices into the PLUT. Queued CCBs read it
// at submission, so it changes only after they are flushed.
static
void
_hw_material_plut(const NativeHw *hw_, u32 key_, u16 plut_[IndexedCel_COLORS_PER_GROUP])
{
  u32 index;

  if((key_ & HW_MATERIAL_HURT) == 0U)
    {
      u16 color = hw_->palette[key_];

      for(index = 0; index < IndexedCel_COLORS_PER_GROUP; index++)
        plut_[index] = color;
      return;
    }

  for(index = 0; index < IndexedCel_COLORS_PER_GROUP; index++)
    plut_[index] = hw_->palette[((key_ & 128U) | 32U | (index & 15U))];
}


// Wet pixels read index | 128: the same 32-color slice of the upper half.
static
const u16 *
_hw_group_plut(const NativeHw *hw_, u32 group_, u32 wet_)
{
  return (hw_->palette + ((wet_ ? (group_ | 4U) : group_) * 32U));
}


// A NULL plut_ selects each layer's live palette group.
static
NativeHwStatus
_hw_actor_command(NativeHw              *hw_,
                  const NativeHwCommand *command_,
                  u32                    wet_,
                  const u16             *plut_)
{
  IndexedCelLayer layer;
  u32 index;
  u32 hdx = (command_->repeat_x * (1U << 20));
  int crop = ((command_->source_y != 0U) ||
              (command_->rows != command_->member.height));

  if((command_->member.layer_count > hw_->actor_capacity) ||
     ((hw_->actor_count + command_->member.layer_count) > hw_->actor_capacity))
    return NativeHwStatus_DECLINE;
  // MADAM clips to the bitmap viewport; the source stays in the admitted bank.

  for(index = 0; index < command_->member.layer_count; index++)
    {
      CCB *cel;

      if(indexed_cel_layer(&command_->member, &layer, index) !=
         IndexedCelStatus_OK)
        return NativeHwStatus_DECLINE;
      cel = &hw_->actor_cels[hw_->actor_count];
      if(indexed_cel_clone(cel, &layer,
                           ((plut_ == NULL) ? _hw_group_plut(hw_, layer.group, wet_) : plut_),
                           command_->x, command_->y) != IndexedCelStatus_OK)
        return NativeHwStatus_DECLINE;
      if(crop)
        {
          if(indexed_cel_crop(cel, &layer, command_->source_y,
                              command_->rows) != IndexedCelStatus_OK)
            return NativeHwStatus_DECLINE;
        }
      if(hdx != (1U << 20))
        cel->ccb_HDX = (s32)hdx;
      hw_->actor_count++;
    }
  return NativeHwStatus_OK;
}




static
NativeHwStatus
_hw_hud_write_command(NativeHw *hw_, const NativeHwCommand *command_,
                      u32 cel_base_, u32 limit_)
{
  u32 layer_index;

  if((cel_base_ + command_->member.layer_count) > limit_)
    return NativeHwStatus_DECLINE;
  for(layer_index = 0U; layer_index < command_->member.layer_count; layer_index++)
    {
      IndexedCelLayer layer;
      CCB *cel;
      u32 hdx;

      if((indexed_cel_layer(&command_->member, &layer, layer_index) !=
          IndexedCelStatus_OK) ||
         (indexed_cel_clone(&hw_->hud_cels[cel_base_ + layer_index], &layer,
                            hw_->palette + ((u32)layer.group * 32U),
                            command_->x, command_->y) != IndexedCelStatus_OK))
        return NativeHwStatus_DECLINE;
      cel = &hw_->hud_cels[cel_base_ + layer_index];
      if((command_->source_y != 0U) ||
         (command_->rows != command_->member.height))
        {
          if(indexed_cel_crop(cel, &layer, command_->source_y,
                              command_->rows) != IndexedCelStatus_OK)
            return NativeHwStatus_DECLINE;
        }
      hdx = (command_->repeat_x * (1U << 20));
      if(hdx != (1U << 20))
        cel->ccb_HDX = (s32)hdx;
    }
  return NativeHwStatus_OK;
}


static
NativeHwStatus
_hw_hud_append(NativeHw *hw_, const NativeHwCommand *command_,
               u32 base_, u32 capacity_, u32 *count_)
{
  NativeHwStatus status;

  if((*count_ + command_->member.layer_count) > capacity_)
    {
      kprintf("HUDAPP base=%u count=%u cap=%u\n", base_, *count_, capacity_);
      return NativeHwStatus_DECLINE;
    }
  status = _hw_hud_write_command(hw_, command_, base_ + *count_,
                                 base_ + capacity_);
  if(status == NativeHwStatus_OK)
    *count_ += command_->member.layer_count;
  return status;
}


// Only the admitted immutable font bank can back CCBs that live across frames.
static
int
_hw_hud_chain_borrow(const IndexedCelBank *glyphs_, const IndexedCelMember *member_)
{
  // Use address differences to test ownership of potentially foreign members.
  u32 offset = ((u32)member_->bytes - (u32)glyphs_->bytes);

  return ((offset < glyphs_->size) && (member_->size <= (glyphs_->size - offset)));
}


static
NativeHwStatus
_hw_build_hud_group(NativeHw *hw_, const IndexedCelBank *glyphs_, u32 group_)
{
  NativeTile8Cel panel;
  NativeTile8Layer layer;
  u32 base = g_HUD_BASE[group_];
  u32 capacity = g_HUD_CAPACITY[group_];
  u32 count = 0U;
  u32 commands = hw_->hud_group_commands[group_];
  u32 index;
  int borrowed = (glyphs_->bytes != NULL);
  int full = 0;
  if((hw_->hud_group_generation[group_] == 0U) ||
     (hw_->hud_group_built_commands[group_] != commands) ||
     (hw_->hud_group_font_generation[group_] != glyphs_->generation) ||
     ((group_ == NativeHw_HUD_PANEL) &&
      (hw_->hud_panel_layers != hw_->panel_layer_count)))
    full = 1;
  if(!full)
    for(index = 0U; index < hw_->hud_count; index++)
      {
        const NativeHwCommand *command = &hw_->hud_commands[index];
        if((command->group == group_) && (hw_->hud_command_dirty[index] != 0U) &&
           ((hw_->hud_command_group[index] != group_) ||
            (hw_->hud_command_cels[index] != command->member.layer_count)))
          {
            full = 1;
            break;
          }
      }

  if(!full)
    {
      count = hw_->hud_group_cels[group_];
      for(index = 0U; index < hw_->hud_count; index++)
        {
          const NativeHwCommand *command = &hw_->hud_commands[index];
          NativeHwStatus status;

          if((command->group != group_) || (hw_->hud_command_dirty[index] == 0U))
            continue;
          status = _hw_hud_write_command(hw_, command,
                                         hw_->hud_command_base[index],
                                         base + capacity);
          if(status != NativeHwStatus_OK)
            return status;
          if(borrowed && !_hw_hud_chain_borrow(glyphs_, &command->member))
            borrowed = 0;
        }
    }
  else
    {
      if(group_ == NativeHw_HUD_PANEL)
        for(index = 0U; index < hw_->panel_layer_count; index++)
          {
            const NativeHwPanelLayer *art = &hw_->panel_layers[index];

            if(count >= capacity)
              return NativeHwStatus_DECLINE;
            panel.width = art->width;
            panel.height = art->height;
            panel.pre0 = ((((u32)art->height - 1U) << 6) | NativeTile8_PRE0_BPP8);
            panel.pre1 = (((((u32)art->width / 4U) - 2U) << 16) |
                          NativeTile8_PRE1_TLLSB_PDC0 | ((u32)art->width - 1U));
            layer.rows = art->rows;
            layer.group = art->group;
            _hw_tile_ccb_ex(hw_, &panel, &layer, art->x, (GAME_VIEW_H + art->y), 1,
                            &hw_->hud_cels[base + count++]);
          }
      if(group_ == NativeHw_HUD_PANEL)
        {
          hw_->hud_panel_cels = count;
          hw_->hud_panel_layers = hw_->panel_layer_count;
        }
      for(index = 0U; index < hw_->hud_count; index++)
        {
          const NativeHwCommand *command = &hw_->hud_commands[index];
          NativeHwStatus status;

          if(command->group != group_)
            continue;
          hw_->hud_command_base[index] = (u16)(base + count);
          hw_->hud_command_cels[index] = (u8)command->member.layer_count;
          hw_->hud_command_group[index] = (u8)group_;
          status = _hw_hud_append(hw_, command, base, capacity, &count);
          if(status != NativeHwStatus_OK)
            return status;
          if(borrowed && !_hw_hud_chain_borrow(glyphs_, &command->member))
            borrowed = 0;
        }
    }

  if(count != 0U)
    _hw_link(&hw_->hud_cels[base], count);
  {
    u32 mask = 0U;

    // Every HUD CCB reads one 32-color slice of the live palette.
    for(index = 0U; index < count; index++)
      {
        u32 offset = (u32)((const u16 *)hw_->hud_cels[base + index].ccb_PLUTPtr -
                           hw_->palette);

        if(offset < 256U)
          mask |= (1U << (offset / 32U));
      }
    hw_->hud_group_palette_mask[group_] = mask;
  }
  hw_->hud_group_built_commands[group_] = commands;
  hw_->hud_group_cels[group_] = count;
  hw_->hud_group_font_generation[group_] = glyphs_->generation;
  hw_->hud_group_generation[group_]++;
  hw_->hud_group_palette[group_] = borrowed ? hw_->palette : NULL;
  hw_->hud_chain_palette = NULL;
  return NativeHwStatus_OK;
}


static
u32
_hw_palette_stamp(const NativeHw *hw_, u32 mask_);


static
u32
_hw_hud_buffer_slot(NativeHw *hw_, u32 group_)
{
  u32 index;

  for(index = 0U; index < (u32)NativeHw_HUD_DISPLAY_BUFFERS; index++)
    if(hw_->hud_drawn_bitmap[group_][index] == hw_->bitmap)
      return index;
  for(index = 0U; index < (u32)NativeHw_HUD_DISPLAY_BUFFERS; index++)
    if(hw_->hud_drawn_bitmap[group_][index] == 0)
      return index;
  return 0U;
}


static
NativeHwStatus
_hw_draw_hud(NativeHw *hw_, int repaint_, Err *graphics_error_)
{
  const IndexedCelBank *glyphs;
  NativeHwStatus status;
  u32 group;
  u32 index;

  if(!hw_->hud_frame)
    return NativeHwStatus_OK;
  SetClipHeight(hw_->bitmap, GAME_SCREEN_H);
  glyphs = font_world_glyph_bank();
  /* Terrain is clipped above the status panel; retained HUD CCBs persist in
   * each display buffer. Rebuild changed groups on a bounded cadence while
   * still linking the cached groups every frame. */
  hw_->hud_tick++;
  for(group = 0U; group < (u32)NativeHw_HUD_GROUPS; group++)
    {
      u32 commands = hw_->hud_group_commands[group];

      // Recorded counts change with the HUD; rebuild against the built layout.
      if(((hw_->hud_tick & (u32)NativeHw_HUD_UPDATE_MASK) == 0U) &&
         ((hw_->hud_group_built_commands[group] != commands) ||
          (hw_->hud_group_palette[group] != hw_->palette) ||
          (hw_->hud_group_font_generation[group] != glyphs->generation)))
        {
          status = _hw_build_hud_group(hw_, glyphs, group);
          if(status != NativeHwStatus_OK)
            {
              kprintf("HUDBLD group=%u status=%u\n", group, (u32)status);
              return status;
            }
        }
    }
  memset(hw_->hud_command_dirty, 0, sizeof(hw_->hud_command_dirty));

  {
    CCB *segment[NativeHw_HUD_GROUPS];
    u32 segment_count[NativeHw_HUD_GROUPS];
    u32 segment_group[NativeHw_HUD_GROUPS];
    u32 segments = 0U;
    u32 draw_groups = 0U;

    // The PANEL art underlies every other group, including placeholder
    // digits; once it repaints a buffer, all retained groups repaint too.
    {
      int repaint = repaint_;

      for(group = 0U; group < (u32)NativeHw_HUD_GROUPS; group++)
        {
          u32 slot;

          if(hw_->hud_group_cels[group] == 0U)
            continue;
          slot = _hw_hud_buffer_slot(hw_, group);
          if(!repaint && (hw_->hud_drawn_bitmap[group][slot] == hw_->bitmap) &&
             (hw_->hud_drawn_generation[group][slot] ==
              hw_->hud_group_generation[group]) &&
             (hw_->hud_drawn_palette[group][slot] ==
              _hw_palette_stamp(hw_, hw_->hud_group_palette_mask[group])))
            continue;
          if(group == NativeHw_HUD_PANEL)
            repaint = 1;
          segment[segments] = &hw_->hud_cels[g_HUD_BASE[group]];
          segment_count[segments] = hw_->hud_group_cels[group];
          segment_group[segments] = group;
          segments++;
        }
    }
    if(segments != 0U)
      {
        u32 segment_index;
        for(segment_index = 0U; segment_index < segments; segment_index++)
          {
            _hw_link(segment[segment_index], segment_count[segment_index]);
            if((segment_index + 1U) < segments)
              {
                CCB *last = &segment[segment_index][segment_count[segment_index] - 1U];
                last->ccb_Flags &= ~CCB_LAST;
                last->ccb_NextPtr = segment[segment_index + 1U];
              }
          }
        status = _hw_submit(hw_, segment[0], graphics_error_);
        if(status != NativeHwStatus_OK)
          return status;
        for(segment_index = 0U; segment_index < segments; segment_index++)
          {
            u32 segment;

            segment = segment_group[segment_index];
            if(segment == 0xffffffffU)
              continue;
            {
              u32 slot = _hw_hud_buffer_slot(hw_, segment);
              hw_->hud_drawn_bitmap[segment][slot] = hw_->bitmap;
              hw_->hud_drawn_generation[segment][slot] =
                hw_->hud_group_generation[segment];
              hw_->hud_drawn_palette[segment][slot] =
                _hw_palette_stamp(hw_, hw_->hud_group_palette_mask[segment]);
            }
            draw_groups++;
          }
        (void)draw_groups;
      }
  }

  hw_->hud_chain_commands = hw_->hud_count;
  hw_->hud_chain_cels = 0U;
  for(index = 0U; index < (u32)NativeHw_HUD_GROUPS; index++)
    {
      hw_->hud_chain_group_commands[index] = hw_->hud_group_commands[index];
      hw_->hud_chain_cels += hw_->hud_group_cels[index];
    }
  hw_->hud_chain_font_generation = glyphs->generation;
  {
    u32 palette_ok = 1U;

    for(index = 0U; index < (u32)NativeHw_HUD_GROUPS; index++)
      if(hw_->hud_group_palette[index] != hw_->palette)
        palette_ok = 0U;
    if(palette_ok && (hw_->hud_chain_commands == hw_->hud_count))
      hw_->hud_chain_palette = hw_->palette;
  }
  return NativeHwStatus_OK;
}

enum
  {
    HW_TERRAIN_PASSES = (1 + NativeTile8_DRY_GROUPS),
    HW_TERRAIN_FIXED_ONE = (1 << 16),
    HW_CELL_HAZARD = NativeTile8_SOURCE_HINTS,
    HW_CELL_SOURCE_MASK = (HW_CELL_HAZARD - 1U),
    HW_ART_FLAGS_SHIFT = 8,
    HW_ART_PACKET_MASK = ((1U << HW_ART_FLAGS_SHIFT) - 1U),
    HW_ART_SEEN = 1,
    HW_ART_HOLES = 2,
    HW_ART_MISSING = 4,
    HW_ART_HAZARD = 8,
    HW_ART_FOLDED = 16
  };

typedef struct HwPlanArt
  {
    u16 first;
    u8 count;
    u8 flags;
  } HwPlanArt;


// Compare the actual render inputs, not a hash. Coordinates in the plan are
// relative to its clipped tile rectangle, so an identical rectangle of art
// remains usable even when its world origin changes.
static
int
_hw_snapshot(NativeHw *hw_, const u8 *grid_, u32 lw_, const u8 *sources_,
             s32 left_, s32 right_, s32 top_, s32 bottom_, u32 *old_cells_,
             int preserve_, int *saved_)
{
  u32 columns = (right_ < left_) ? 0U : (u32)((right_ - left_) + 1);
  u32 rows = (bottom_ < top_) ? 0U : (u32)((bottom_ - top_) + 1);
  int same = (hw_->plan_valid && (hw_->plan_generation == hw_->terrain_generation) &&
              (hw_->pairs.cache_epoch ==
               (hw_->tiles.evictions + hw_->tiles.invalidations)) &&
              (hw_->tiles.rejected == hw_->pairs.rejected) &&
              (columns == hw_->plan_columns) && (rows == hw_->plan_rows));
  u32 *out = hw_->plan_cells;
  u32 y;

  // Capture old values only on the first actual cell mismatch.
  *saved_ = 0;

#ifdef JAZZ_PROFILE
  hw_->prof_snapshot_calls++;
  if(!same)
    {
      hw_->prof_snapshot_structural++;
      if(!hw_->plan_valid)
        hw_->prof_struct_invalid++;
      if(hw_->plan_generation != hw_->terrain_generation)
        hw_->prof_struct_generation++;
      if(hw_->tiles.inserts != hw_->pairs.inserts)
        hw_->prof_struct_inserts++;
      if(hw_->tiles.rejected != hw_->pairs.rejected)
        hw_->prof_struct_rejected++;
      if(columns != hw_->plan_columns)
        hw_->prof_struct_columns++;
      if(rows != hw_->plan_rows)
        hw_->prof_struct_rows++;
    }
#endif
  hw_->plan_columns = columns;
  hw_->plan_rows = rows;
  hw_->plan_generation = hw_->terrain_generation;
  if(columns == 0U)
    return same;
  for(y = 0U; y < rows; y++)
    {
      const u8 *cell = grid_ + (((((u32)top_ + y) * lw_) + (u32)left_) * 2U);
      u32 x;

      for(x = 0U; x < columns; x++, cell += 2, out++)
        {
          u32 key = (sources_[cell[0]] | ((cell[1] & 128U) << 1));

          if(*out != key)
            {
              // A full copy is needed only after the first changed cell. The
              // equal prefix and untouched suffix still represent the old plan.
              if(preserve_)
                {
                  memcpy(old_cells_, hw_->plan_cells, sizeof(hw_->plan_cells));
                  *saved_ = 1;
                  preserve_ = 0;
                }
#ifdef JAZZ_PROFILE
              hw_->prof_snapshot_cell_mismatch++;
#endif
              // Keep every changed source key and invalidate the snapshot.
              *out = key;
              same = 0;
            }
        }
    }

  return same;
}


// Packet slots and the PTB1 directory have independent lifetime owners.
static
void
_hw_sync_art_cache(NativeHw              *hw_,
                   const NativeTerrainBank *bank_)
{
  u32 epoch = (hw_->tiles.evictions + hw_->tiles.invalidations);

  if((hw_->plan_art_epoch == epoch) &&
     (hw_->plan_art_generation == hw_->terrain_generation) &&
     (hw_->plan_art_bank == bank_->bytes) &&
     (hw_->plan_art_bank_generation == bank_->generation))
    return;

  memset(hw_->plan_art, 0, sizeof(hw_->plan_art));
  hw_->plan_art_epoch = epoch;
  hw_->plan_art_generation = hw_->terrain_generation;
  hw_->plan_art_bank = bank_->bytes;
  hw_->plan_art_bank_generation = bank_->generation;
}


// Zero means the original planner would decline. Nonzero results pack flags
// above a one-based packet slot, with zero slot for absent and all-key art.
static
u32
_hw_resolve_cold_art(NativeHw                *hw_,
                     const NativeTerrainBank *bank_,
                     u32                      cell_,
                     u32                     *unique_)
{
  NativeTerrainTile raster;
  NativeTile8Key key;
  NativeTile8Cel tile;
  int hazard = ((cell_ & HW_CELL_HAZARD) != 0U);
  u32 flags = (HW_ART_SEEN | (hazard ? HW_ART_HAZARD : 0U));
  NativeTile8Status status;

  if(!native_terrain_get(bank_, (cell_ & HW_CELL_SOURCE_MASK), &raster))
    return ((flags | HW_ART_HOLES | HW_ART_MISSING) << HW_ART_FLAGS_SHIFT);
  if(raster.words == NULL)
    return ((flags | HW_ART_HOLES) << HW_ART_FLAGS_SHIFT);
  if(raster.coverage == NULL)
    hazard = 0;
  else
    flags |= (HW_ART_HOLES | (hazard ? HW_ART_FOLDED : 0U));

  if(*unique_ == NativeTile8_SLOTS)
    return 0U;
  (*unique_)++;
  if(native_tile8_key_raster(&key, &raster, hw_->terrain_generation) != NativeTile8Status_OK)
    return 0U;
  if(hazard && (native_tile8_key_hazard(&key) != NativeTile8Status_OK))
    return 0U;
  status = (hazard ? native_tile8_get_hazard(&hw_->tiles, &key, &raster, &tile) :
            native_tile8_get(&hw_->tiles, &key, &raster, &tile));
  if(status != NativeTile8Status_OK)
    return 0U;
  assert(tile.slot < NativeTile8_SLOTS);
  assert(tile.layer_count <= NativeTile8_MAX_LAYERS);
  return ((flags << HW_ART_FLAGS_SHIFT) | (tile.slot + 1U));
}


static
u32
_hw_resolve_art(NativeHw                *hw_,
                const NativeTerrainBank *bank_,
                u32                      cell_,
                u32                     *unique_)
{
  u32 art = hw_->plan_art[cell_];
  u32 packet;

  if(art == 0U)
    {
      art = _hw_resolve_cold_art(hw_, bank_, cell_, unique_);
      // Only a cold publication can change the borrow epoch mid-plan.
      if(hw_->plan_art_epoch != (hw_->tiles.evictions + hw_->tiles.invalidations))
        _hw_sync_art_cache(hw_, bank_);
      hw_->plan_art[cell_] = art;
      return art;
    }

  packet = (art & HW_ART_PACKET_MASK);
  if(packet == 0U)
    return art;
  if(*unique_ == NativeTile8_SLOTS)
    return 0U;
  (*unique_)++;
  native_tile8_touch_slot(&hw_->tiles, (packet - 1U));
  return art;
}


static
void
_hw_append_packet_layers(NativeHwTileDraw *out_,
                         const u8         *member_,
                         u32               count_,
                         u32               column_,
                         u32               row_)
{
  const u32 *directory = (const u32 *)member_;
  u32 layer;

  for(layer = 0U; layer < count_; layer++, out_++)
    {
      u32 descriptor = directory[layer];
      u32 bytes = (descriptor >> NativeTile8_DIRECTORY_SHIFT);

      out_->rows = (member_ + ((descriptor & NativeTile8_DIRECTORY_MASK) * sizeof(u32)));
      out_->bytes = (u16)((bytes & NativeTile8_DIRECTORY_MASK) * sizeof(u32));
      out_->pass = (u8)(((descriptor >> NativeTile8_DIRECTORY_GROUP_SHIFT) &
                        (NativeTile8_DRY_GROUPS - 1U)) + 1U);
      out_->height = NativeTile8_HEIGHT;
      out_->column = (u8)column_;
      out_->row = (u8)row_;
    }
}


static
void
_hw_repeat_layers(NativeHwTileDraw       *out_,
                   const NativeHwTileDraw *in_,
                   u32                     count_,
                   u32                     column_,
                   u32                     row_)
{
  const NativeHwTileDraw *end = (in_ + count_);

  for(; in_ != end; in_++, out_++)
    {
      *out_ = *in_;
      out_->column = (u8)column_;
      out_->row = (u8)row_;
    }
}


static
int
_hw_plan_cell(NativeHw                *hw_,
              HwPlanArt               *art_,
              const NativeTerrainBank *bank_,
              u32                     *unique_,
              u32                     *used_,
              u32                      key_,
              u32                      column_,
              u32                      row_,
              u8                      *open_)
{
  u32 first = *used_;
  u32 flags = art_->flags;
  u32 count = art_->count;
  u32 variant = (((key_ & HW_CELL_HAZARD) != 0U) ? HW_ART_HAZARD : 0U);
  u32 underlay = 0U;
  const u8 *member = NULL;
  int resolve = ((flags == 0U) ||
                 (((flags & HW_ART_HOLES) != 0U) && ((flags & HW_ART_HAZARD) != variant)));

  *open_ = 0U;
  if(resolve)
    {
      u32 art = _hw_resolve_art(hw_, bank_, key_, unique_);
      u32 packet = (art & HW_ART_PACKET_MASK);

      if(art == 0U)
        return 0;
      flags = (art >> HW_ART_FLAGS_SHIFT);
      count = 0U;
      if(packet != 0U)
        {
          const NativeTile8Entry *entry = &hw_->tiles.entries[packet - 1U];

          member = (hw_->tiles.storage + entry->offset);
          count = entry->layer_count;
        }
    }

  if((flags & (HW_ART_HOLES | HW_ART_FOLDED)) == HW_ART_HOLES)
    {
      *open_ = ((variant == 0U) || ((flags & HW_ART_MISSING) != 0U));
      underlay = (*open_ == 0U);
    }

  if((first + count + underlay) > NativeHw_PLAN_SINGLES)
    return 0;
  assert(count <= NativeTile8_MAX_LAYERS);
  if(resolve)
    {
      _hw_append_packet_layers(&hw_->plan_singles[first], member, count, column_, row_);
      art_->first = (u16)first;
      art_->count = (u8)count;
      art_->flags = (u8)flags;
    }
  else
    _hw_repeat_layers(&hw_->plan_singles[first], &hw_->plan_singles[art_->first],
                      count, column_, row_);

  if(underlay != 0U)
    {
      // The ordinary all-key hazard is emitted after this cell's source
      // layers; pass zero still draws before all authored palette banks.
      NativeHwTileDraw *draw = &hw_->plan_singles[first + count];

      draw->rows = (const u8 *)hw_->solid31_rows;
      draw->bytes = (u16)sizeof(hw_->solid31_rows);
      draw->pass = 0U;
      draw->height = NativeTile8_HEIGHT;
      draw->column = (u8)column_;
      draw->row = (u8)row_;
    }

  *used_ = (first + count + underlay);
  return 1;
}


static
void
_hw_plan_open_compute(NativeHw *hw_)
{
  const u8 *cell = hw_->plan_cell_open;
  u32 columns = hw_->plan_columns;
  u32 rows = hw_->plan_rows;
  u32 all_closed = ((1U << columns) - 1U);
  u32 first_open = rows;
  u32 after_open = 0U;
  u32 row;

  for(row = 0U; row < rows; row++)
    {
      u32 closed = 0U;
      u32 column;

      for(column = 0U; column < columns; column++, cell++)
        if(*cell == 0U)
          closed |= (1U << column);

      hw_->plan_closed_columns[row] = closed;
      if(closed != all_closed)
        {
          if(row < first_open)
            first_open = row;
          after_open = (row + 1U);
        }
    }

  hw_->plan_open_top = (s32)(first_open * NativeTile8_HEIGHT);
  hw_->plan_open_bottom = (s32)(after_open * NativeTile8_HEIGHT);
}


static
int
_hw_plan_singles(NativeHw *hw_, const NativeTerrainBank *bank_)
{
  HwPlanArt art[256];
  u32 unique = 0U;
  u32 single_count = 0U;
  u32 columns = hw_->plan_columns;
  u32 rows = hw_->plan_rows;
  u32 column;

  _hw_sync_art_cache(hw_, bank_);
  memset(art, 0, sizeof(art));
  memset(hw_->plan_cell_open, 0, sizeof(hw_->plan_cell_open));
  // Preserve the full plan's column-major visit and layer insertion order.
  for(column = 0U; column < columns; column++)
    {
      u32 cell = column;
      u32 row;

      for(row = 0U; row < rows; row++, cell += columns)
        {
          u32 key = hw_->plan_cells[cell];

          if(!_hw_plan_cell(hw_, &art[key & HW_CELL_SOURCE_MASK], bank_, &unique,
                            &single_count, key, column, row, &hw_->plan_cell_open[cell]))
            return 0;
        }
    }
  hw_->plan_single_count = single_count;
  _hw_plan_open_compute(hw_);
  return 1;
}


// A full append arena recycles the backing for every previously borrowed row.
// Rebuild once against the new arena. If it recycles again, stream the ordered
// tiles instead; that path flushes its CCBs before a cache miss can recycle them.
static
int
_hw_rebuild_plan(NativeHw              *hw_,
                 const NativeTerrainBank *bank_)
{
  u32 invalidations = hw_->tiles.invalidations;

  if(!_hw_plan_singles(hw_, bank_))
    return 0;
  if(hw_->tiles.invalidations == invalidations)
    return 1;

  invalidations = hw_->tiles.invalidations;
  return (_hw_plan_singles(hw_, bank_) && (hw_->tiles.invalidations == invalidations));
}


static
int
_hw_plan_incremental(NativeHw *hw_, const NativeTerrainBank *bank_,
                     s32 old_left_, s32 old_top_, u32 old_columns_,
                     u32 old_rows_, const u32 *old_cells_, const u8 *old_open_)
{
  HwPlanArt art[256];
  u8 reused[NativeHw_PLAN_ROWS * NativeHw_PLAN_COLUMNS];
  u32 unique = 0U;
  NativeHwTileDraw *out = hw_->plan_singles;
  const NativeHwTileDraw *in = out;
  const NativeHwTileDraw *end;
  s32 dx = (old_left_ - hw_->plan_left);
  s32 dy = (old_top_ - hw_->plan_top);
  u32 single_count;
  u32 columns = hw_->plan_columns;
  u32 rows = hw_->plan_rows;
  u32 index = 0U;
  u32 row;

  assert(hw_->plan_single_layers <= (u32)NativeHw_PLAN_SINGLES);
  end = (in + hw_->plan_single_layers);
  _hw_sync_art_cache(hw_, bank_);
  memset(art, 0, sizeof(art));
  memset(reused, 0, sizeof(reused));
  memset(hw_->plan_cell_open, 0, sizeof(hw_->plan_cell_open));
  // Rebuild emits one group per cell. Stable compaction of whole groups
  // and appending each missing cell once preserve that order on shifts.
  while(in != end)
    {
      const NativeHwTileDraw *first = in;
      u32 old_column = first->column;
      u32 old_row = first->row;
      s32 column = (dx + (s32)old_column);
      s32 dest_row = (dy + (s32)old_row);
      u32 old_index;
      u32 new_index;

      do
        {
          in++;
        }
      while((in != end) && (in->column == old_column) && (in->row == old_row));

      if(((u32)column >= columns) || ((u32)dest_row >= rows))
        continue;
      if((old_column >= old_columns_) || (old_row >= old_rows_))
        continue;
      old_index = ((old_row * old_columns_) + old_column);
      new_index = (((u32)dest_row * columns) + (u32)column);
      if(hw_->plan_cells[new_index] != old_cells_[old_index])
        continue;

      hw_->plan_cell_open[new_index] = old_open_[old_index];
      reused[new_index] = 1U;
      // The write cursor never overtakes the read cursor.
      do
        {
          *out = *first;
          out->column = (u8)column;
          out->row = (u8)dest_row;
          first++;
          out++;
        }
      while(first != in);
    }

  single_count = (u32)(out - hw_->plan_singles);
  for(row = 0U; row < rows; row++)
    {
      u32 column;

      for(column = 0U; column < columns; column++, index++)
        {
          u32 key;

          if(reused[index] != 0U)
            continue;
          key = hw_->plan_cells[index];
          if(!_hw_plan_cell(hw_, &art[key & HW_CELL_SOURCE_MASK], bank_, &unique,
                            &single_count, key, column, row, &hw_->plan_cell_open[index]))
            return 0;
        }
    }
  hw_->plan_single_count = single_count;
  _hw_plan_open_compute(hw_);
  return 1;
}


// The startup-reserved pair arena holds whole strips and their lookup keys.
// An authored slot eviction or invalidation retires every borrowed key.
static
u8 *
_hw_pair_room(NativeHw *hw_, u32 bytes_)
{
  NativeHwPairSpace *space_ = &hw_->pairs;
  u8 *out;

  if((hw_->pair_words == NULL) ||
     (bytes_ > (((u32)NativeHw_PAIR_WORDS * sizeof(u32)) - space_->extra)))
    return NULL;
  out = ((u8 *)hw_->pair_words + space_->extra);
  space_->extra += bytes_;
  return out;
}


// A packed row's offset is local to the row. Copy each member directly to
// its final strip once, rather than building and recopying merge prefixes.
static
const u8 *
_hw_strip_rows(NativeHw                      *hw_,
               const NativeHwTileDraw *const *draws_,
               u32                            count_,
               u32                            bytes_)
{
  NativeHwPairSpace *space = &hw_->pairs;
  u32 key_bytes = (count_ * sizeof(const u8 *));
  u32 buckets = (sizeof(space->strip) / sizeof(space->strip[0]));
  u32 hash = count_;
  u32 i;
  u32 j;
  NativeHwStrip *strip;
  const u8 **sources;
  u8 *rows;
  u8 *out;

  assert((count_ >= 2U) && (count_ <= NativeHw_PLAN_ROWS) && ((bytes_ & 3U) == 0U));
  for(j = 0U; j < count_; j++)
    hash = (((hash << 5) - hash) ^ ((u32)draws_[j]->rows >> 2));
  strip = &space->strip[((hash ^ (hash >> 8)) ^ (hash >> 16)) & (buckets - 1U)];
  for(i = 0U; i < buckets; i++)
    {
      if(strip->sources == NULL)
        break;
      if((strip->hash == hash) && (strip->count == count_))
        {
          for(j = 0U; (j < count_) && (strip->sources[j] == draws_[j]->rows); j++)
            ;
          if(j == count_)
            return ((const u8 *)strip->sources + key_bytes);
        }

      strip++;
      if(strip == &space->strip[buckets])
        strip = space->strip;
    }

  out = (i == buckets) ? NULL : _hw_pair_room(hw_, (key_bytes + bytes_));
  if(out == NULL)
    {
      space->full = 1;
      return NULL;
    }

  sources = (const u8 **)out;
  out += key_bytes;
  rows = out;
  for(j = 0U; j < count_; j++)
    {
      const NativeHwTileDraw *draw = draws_[j];

      sources[j] = draw->rows;
      // Packed rows and the strip arena are word aligned and disjoint.
      assert((((u32)out | (u32)draw->rows | draw->bytes) & 3U) == 0U);
      native_hw_copy_words_armv3((u32 *)out, (const u32 *)draw->rows,
                                 (draw->bytes >> 2));
      out += draw->bytes;
    }

  strip->sources = sources;
  strip->hash = hash;
  strip->count = count_;
  return rows;
}


// Link only increasing adjacent rows within one pass and column. Preserve
// the singles order for all other layers, including incrementally added art.
static
void
_hw_link_strips(const NativeHwTileDraw *singles_,
                u16                    *next_,
                u32                     singles_count_)
{
  u32 following[HW_TERRAIN_PASSES];
  const NativeHwTileDraw *draw = (singles_ + singles_count_);

  memset(following, 0, sizeof(following));
  while(singles_count_ != 0U)
    {
      u32 pass;
      u32 after;
      u32 position;

      draw--;
      pass = draw->pass;
      after = following[pass];
      // Keep the next cell's coordinates above its one-based layer index.
      // An empty slot has row zero, never the row below this draw.
      position = (((u32)draw->row << HW_STRIP_ROW_SHIFT) | draw->column);
      following[pass] = ((position << HW_STRIP_POSITION_SHIFT) | singles_count_);
      singles_count_--;
      if((after >> HW_STRIP_POSITION_SHIFT) != (position + (1U << HW_STRIP_ROW_SHIFT)))
        after = 0U;
      next_[singles_count_] = (u16)after;
    }
}


static
void
_hw_compose_strip(NativeHw         *hw_,
                  NativeHwTileDraw *draw_,
                  u16              *next_,
                  u32               first_)
{
  const NativeHwTileDraw *draws[NativeHw_PLAN_ROWS];
  u32 bytes = draw_->bytes;
  u32 count = 1U;
  u32 link = next_[first_];
  const u8 *rows;

  draws[0] = &hw_->plan_singles[first_];
  while(link != 0U)
    {
      const NativeHwTileDraw *draw = &hw_->plan_singles[link - 1U];

      assert(count < NativeHw_PLAN_ROWS);
      draws[count++] = draw;
      bytes += draw->bytes;
      link = next_[link - 1U];
    }

  // A full arena can still hold an existing strip or a shorter one.
  do
    {
      rows = _hw_strip_rows(hw_, draws, count, bytes);
      if(rows != NULL)
        {
          u32 i;

          assert(bytes <= 0xffffU);
          draw_->rows = rows;
          draw_->bytes = (u16)bytes;
          draw_->height = (u16)(count * NativeTile8_HEIGHT);
          link = next_[first_];
          for(i = 1U; i < count; i++)
            {
              u32 lower = (link - 1U);

              link = next_[lower];
              next_[lower] = HW_STRIP_ABSORBED;
            }

          return;
        }

      bytes -= draws[--count]->bytes;
    }
  while(count > 1U);
}


static
void
_hw_compose_strips(NativeHw *hw_, u32 *cursor_)
{
  NativeHwPairSpace *space = &hw_->pairs;
  u16 next[NativeHw_PLAN_SINGLES];
  const NativeHwTileDraw *single = hw_->plan_singles;
  NativeHwTileDraw *draw = hw_->tile_draws;
  u32 layers = hw_->plan_single_count;
  u32 count = 0U;
  u32 i;

  if(space->full || (space->generation != hw_->terrain_generation) ||
     (space->cache_epoch != (hw_->tiles.evictions + hw_->tiles.invalidations)) ||
     (space->rejected != hw_->tiles.rejected))
    {
      space->generation = hw_->terrain_generation;
      space->inserts = hw_->tiles.inserts;
      space->cache_epoch = (hw_->tiles.evictions + hw_->tiles.invalidations);
      space->rejected = hw_->tiles.rejected;
      space->extra = 0U;
      memset(space->strip, 0, sizeof(space->strip));
      space->full = 0;
    }

  memset(cursor_, 0, (HW_TERRAIN_PASSES * sizeof(*cursor_)));
  hw_->plan_single_layers = layers;
  _hw_link_strips(single, next, layers);
  for(i = 0U; i < layers; i++, single++)
    {
      u32 link = next[i];

      if(link == HW_STRIP_ABSORBED)
        continue;
      *draw = *single;
      if(link != 0U)
        _hw_compose_strip(hw_, draw, next, i);
      cursor_[draw->pass]++;
      draw++;
      count++;
    }

  hw_->plan_layers = count;
}


static
void
_hw_order_plan(NativeHw *hw_, u32 *cursor_)
{
  const NativeHwTileDraw *draw = hw_->tile_draws;
  u16 *order = hw_->tile_order;
  u32 layers = hw_->plan_layers;
  u32 index;
  u32 start = 0U;

  for(index = 0U; index < HW_TERRAIN_PASSES; index++)
    {
      u32 size = cursor_[index];
      cursor_[index] = start;
      start += size;
    }

  for(index = 0U; index < layers; index++, draw++)
    order[cursor_[draw->pass]++] = (u16)index;
}


// Return the smallest single backdrop band covering open tile rows and any
// world edges. Terrain can still draw past the backdrop's bottom scanline.
static
u32
_hw_backdrop_span(const NativeHw *hw_, s32 origin_x_, s32 origin_y_)
{
  s32 right = (origin_x_ + (s32)(hw_->plan_columns * NativeTile8_WIDTH));
  s32 bottom = (origin_y_ + (s32)(hw_->plan_rows * NativeTile8_HEIGHT));
  s32 start;
  s32 end;

  if((origin_x_ > 0) || (right < GAME_SCREEN_W) || (hw_->plan_rows == 0U))
    return HW_BACKGROUND_ROWS;
  start = (origin_y_ > 0) ? 0 : (origin_y_ + hw_->plan_open_top);
  end = (origin_y_ + hw_->plan_open_bottom);
  if((bottom < HW_BACKGROUND_ROWS) || (end > HW_BACKGROUND_ROWS))
    end = HW_BACKGROUND_ROWS;
  if(start < 0)
    start = 0;
  if(end <= start)
    return 0U;
  return (((u32)start << HW_BACKGROUND_ROW_SHIFT) | (u32)(end - start));
}


static
void
_hw_terrain_ccb(NativeHw *hw_, CCB *cel_, const u8 *rows_, u32 height_, u32 group_,
                int load_plut_, s32 x_, s32 y_)
{
  // The background template has identical mapping, PIXC and BPP8 flags.
  *cel_ = hw_->background_cel;
  if(!load_plut_)
    cel_->ccb_Flags &= ~CCB_LDPLUT;
  cel_->ccb_SourcePtr = (CelData *)rows_;
  cel_->ccb_PLUTPtr = (void *)(_hw_terrain_palette(hw_) + (group_ * NativeTile8_VALUES));
  cel_->ccb_XPos = (x_ * HW_TERRAIN_FIXED_ONE);
  cel_->ccb_YPos = (y_ * HW_TERRAIN_FIXED_ONE);
  cel_->ccb_PRE0 = (((height_ - 1U) << 6) | NativeTile8_PRE0_BPP8);
  cel_->ccb_PRE1 = ((((NativeTile8_WIDTH / 4U) - 2U) << 16) |
                    NativeTile8_PRE1_TLLSB_PDC0 | (NativeTile8_WIDTH - 1U));
  cel_->ccb_Width = NativeTile8_WIDTH;
  cel_->ccb_Height = (s32)height_;
}


static
void
_hw_patch_terrain_batch(NativeHw *hw_, s32 origin_x_, s32 origin_y_)
{
  CCB *cels = hw_->terrain_cels;
  u32 layers = hw_->plan_layers;
  const u16 *palette = _hw_terrain_palette(hw_);

  // For a nonempty plan both old and new origins are viewport-relative.
  if((layers != 0U) &&
     ((origin_x_ != hw_->plan_batch_x) || (origin_y_ != hw_->plan_batch_y)))
    {
      CCB *cel = (cels + 1U);
      const CCB *end = (cel + layers);
      s32 dx = ((origin_x_ - hw_->plan_batch_x) * HW_TERRAIN_FIXED_ONE);
      s32 dy = ((origin_y_ - hw_->plan_batch_y) * HW_TERRAIN_FIXED_ONE);

      if((dx != 0) && (dy != 0))
        {
          for(; cel != end; cel++)
            {
              cel->ccb_XPos += dx;
              cel->ccb_YPos += dy;
            }
        }
      else if(dx != 0)
        {
          for(; cel != end; cel++)
            cel->ccb_XPos += dx;
        }
      else if(dy != 0)
        {
          for(; cel != end; cel++)
            cel->ccb_YPos += dy;
        }

      hw_->plan_batch_x = origin_x_;
      hw_->plan_batch_y = origin_y_;
    }

  if(hw_->plan_batch_palette != palette)
    {
      u32 index;

      cels[0].ccb_PLUTPtr = (void *)palette;
      for(index = 0U; index < layers; index++)
        {
          u32 pass = hw_->tile_draws[hw_->tile_order[index]].pass;
          u32 group = (pass == 0U) ? 0U : (pass - 1U);

          cels[index + 1U].ccb_PLUTPtr = (void *)(palette + (group * NativeTile8_VALUES));
        }

      hw_->plan_batch_palette = palette;
    }
}


enum
  {
    HW_DRY_TILE_FIXED_SHIFT = 21,
    HW_DRY_CONTINUATION = (NativeTile8_CCB_FLAGS & ~(CCB_LDSIZE | CCB_LDPRS | CCB_LDPPMP))
  };


// The first CCB and final link/submit still use the common terrain path.
static
void
_hw_emit_dry_continuations(CCB                    *cel_,
                           const NativeHwTileDraw *draws_,
                           const u16              *order_,
                           const u16              *end_,
                           const u16              *palette_,
                           u32                     origin_x_,
                           u32                     origin_y_,
                           u32                     previous_group_)
{
  for(; order_ != end_; order_++, cel_++)
    {
      const NativeHwTileDraw *draw = &draws_[*order_];
      u32 group = draw->pass;

      if(group != 0U)
        group--;
      cel_->ccb_Flags = ((group == previous_group_) ?
                        (HW_DRY_CONTINUATION & ~CCB_LDPLUT) : HW_DRY_CONTINUATION);
      cel_->ccb_SourcePtr = (CelData *)draw->rows;
      cel_->ccb_PLUTPtr = (void *)(palette_ + (group * NativeTile8_VALUES));
      cel_->ccb_XPos = (s32)(origin_x_ + ((u32)draw->column << HW_DRY_TILE_FIXED_SHIFT));
      cel_->ccb_YPos = (s32)(origin_y_ + ((u32)draw->row << HW_DRY_TILE_FIXED_SHIFT));
      cel_->ccb_HDX = (s32)((((u32)draw->height - 1U) << 6) | NativeTile8_PRE0_BPP8);
      previous_group_ = group;
    }
}


// CCB-cull test: true when a tile with this source pointer, group, screen
// rect and height was already submitted last frame, so the MADAM framebuffer
// already holds its pixels and the CCB can be skipped. Linear scan over the
// <=128-entry last-frame signature table.
static
int
_hw_cull_signature_match(NativeHw          *hw_,
                         const u8          *rows_,
                         u32                group_,
                         s32                x_,
                         s32                y_,
                         u32                height_)
{
  u32 index;

  for(index = 0U; index < hw_->cull_count; index++)
    {
      if((hw_->cull_sig_rows[index] == rows_) &&
         (hw_->cull_sig_group[index] == group_) &&
         (hw_->cull_sig_x[index] == x_) &&
         (hw_->cull_sig_y[index] == y_) &&
         (hw_->cull_sig_height[index] == height_))
        return 1;
    }
  return 0;
}

// Emits the plan's tile layers that touch view rows [top_, bottom_). Only a
// complete dry emission leaves a reusable batch with the live palette.
// Each submission's first CEL loads unit mapping, zero perspective and
// PIXC. In continuation CCBs the first word after X/Y is packed PRE0.
static
NativeHwStatus
_hw_emit_terrain_plan(NativeHw *hw_, s32 origin_x_, s32 origin_y_,
                      u32 first_, s32 top_, s32 bottom_, u32 wet_,
                      Err *graphics_error_)
{
  CCB *cels = hw_->terrain_cels;
  const NativeHwTileDraw *draws = hw_->tile_draws;
  const u16 *order = hw_->tile_order;
  const u16 *end = (order + hw_->plan_layers);
  const u16 *palette = _hw_terrain_palette(hw_);
  const u32 capacity = hw_->terrain_capacity;
  const u32 continuation = (NativeTile8_CCB_FLAGS &
                            ~(CCB_LDSIZE | CCB_LDPRS | CCB_LDPPMP));
  u32 count = 1U;
  u32 first = first_;
  u32 previous_group = NativeTile8_TOTAL_GROUPS;
  int complete = ((top_ <= 0) && (bottom_ >= HW_BACKGROUND_ROWS) && !wet_);
  u32 cull_epoch = (hw_->tiles.evictions + hw_->tiles.invalidations);
  NativeHwStatus status;

  // The cull reference is only valid while the tile8 storage epoch is
  // unchanged; any eviction/invalidation can move or rewrite a source, so a
  // mismatch forces a full redraw and re-stamps the epoch. The cache is also
  // keyed on the draw bitmap: the game triple-buffers its display slots, so a
  // slot rotation presents a different physical buffer that may not hold the
  // previous frame's pixels, and skipping a CCB against the wrong buffer would
  // leave stale pixels. A bitmap change forces a full redraw.
  if(hw_->cull_valid && ((hw_->cull_epoch != cull_epoch) ||
                         (hw_->cull_bitmap != hw_->bitmap)))
    hw_->cull_valid = 0;
  hw_->cull_epoch = cull_epoch;
  hw_->cull_bitmap = hw_->bitmap;

  if(complete && (first == 1U) && (order != end) && (hw_->plan_layers < capacity))
    {
      const NativeHwTileDraw *head = &draws[*order];
      u32 group = (head->pass == 0U) ? 0U : (head->pass - 1U);
      s32 x = (origin_x_ + (head->column * NativeTile8_WIDTH));
      s32 y = (origin_y_ + (head->row * NativeTile8_HEIGHT));

      _hw_terrain_ccb(hw_, (cels + 1U), head->rows, head->height, group, 1, x, y);
      _hw_emit_dry_continuations((cels + 2U), draws, (order + 1U), end, palette,
                                 ((u32)origin_x_ << 16), ((u32)origin_y_ << 16), group);
      count += hw_->plan_layers;
      // Record the whole batch's signatures for the next frame's cull test.
      if(hw_->cull_epoch == cull_epoch)
        {
          const u16 *record = order;

          for(; (record != end) && (hw_->cull_wcount < 128U); record++)
            {
              const NativeHwTileDraw *draw = &draws[*record];
              u32 dgroup = (draw->pass == 0U) ? 0U : (draw->pass - 1U);

              hw_->cull_sig_rows[hw_->cull_wcount] = draw->rows;
              hw_->cull_sig_group[hw_->cull_wcount] = dgroup;
              hw_->cull_sig_x[hw_->cull_wcount] =
                (origin_x_ + (draw->column * NativeTile8_WIDTH));
              hw_->cull_sig_y[hw_->cull_wcount] =
                (origin_y_ + (draw->row * NativeTile8_HEIGHT));
              hw_->cull_sig_height[hw_->cull_wcount] = (u32)draw->height;
              hw_->cull_wcount++;
            }
        }
    }
  else
    {
      for(; order != end; ++order)
        {
          const NativeHwTileDraw *draw = &draws[*order];
          CCB *cel;
          s32 x;
          u32 group = (draw->pass == 0U) ? 0U : (draw->pass - 1U);
          s32 y = (origin_y_ + (draw->row * NativeTile8_HEIGHT));

          if(!complete && ((y >= bottom_) || ((y + (s32)draw->height) <= top_)))
            continue;
          if(wet_)
            group = _hw_wet_terrain_group(group);
          x = (origin_x_ + (draw->column * NativeTile8_WIDTH));

          // CCB-cull: skip a tile whose source, group and screen rect are
          // unchanged from the previous frame; the MADAM framebuffer already
          // holds those pixels. Only on the stable full-view dry path, and
          // only when this is not the head CCB (count == first) that must load
          // the unit mapping / PIXC.
          if(hw_->cull_valid && (count != first) &&
             (_hw_cull_signature_match(hw_, draw->rows, group,
                                       x, y, draw->height) != 0U))
            {
#ifdef JAZZ_PROFILE
              hw_->prof_cull_hits++;
#endif
              continue;
            }

          if(count == capacity)
            {
              status = _hw_flush(hw_, (cels + first), (count - first), graphics_error_);
              if(status != NativeHwStatus_OK)
                return status;
              first = 0U;
              count = 0U;
              previous_group = NativeTile8_TOTAL_GROUPS;
              complete = 0;
            }

          cel = &cels[count];
          if(count == first)
            _hw_terrain_ccb(hw_, cel, draw->rows, draw->height, group,
                            (group != previous_group), x, y);
          else
            {
              u32 flags = continuation;

              if(group == previous_group)
                flags &= ~CCB_LDPLUT;
              cel->ccb_Flags = flags;
              cel->ccb_SourcePtr = (CelData *)draw->rows;
              cel->ccb_PLUTPtr = (void *)(palette + (group * NativeTile8_VALUES));
              cel->ccb_XPos = (x * HW_TERRAIN_FIXED_ONE);
              cel->ccb_YPos = (y * HW_TERRAIN_FIXED_ONE);
              cel->ccb_HDX = (s32)((((u32)draw->height - 1U) << 6) | NativeTile8_PRE0_BPP8);
            }
          count++;
          previous_group = group;

          // Record this tile's signature for the next frame's cull test. This
          // runs whenever the storage epoch is stable (cull_valid is only the
          // skip-test gate), so the cache populates on the first stable frame.
          if(hw_->cull_epoch == cull_epoch && (hw_->cull_wcount < 128U))
            {
              hw_->cull_sig_rows[hw_->cull_wcount] = draw->rows;
              hw_->cull_sig_group[hw_->cull_wcount] = group;
              hw_->cull_sig_x[hw_->cull_wcount] = x;
              hw_->cull_sig_y[hw_->cull_wcount] = y;
              hw_->cull_sig_height[hw_->cull_wcount] = (u32)draw->height;
              hw_->cull_wcount++;
            }
        }
    }

  status = _hw_flush(hw_, (cels + first), (count - first), graphics_error_);
  if((status == NativeHwStatus_OK) && complete &&
     (hw_->plan_layers != 0U) && (hw_->plan_layers < hw_->terrain_capacity))
    {
      hw_->plan_batch_palette = palette;
      hw_->plan_batch_x = origin_x_;
      hw_->plan_batch_y = origin_y_;
    }
  else
    hw_->plan_batch_palette = NULL;

  return status;
}


// A pair selects two disjoint authored slices, not two approximated colors.
// Copy their full RGB555/V words after cycling/fading, including index|128
// for shoreline splits. A retained dry CCB keeps the same palette address.
static
void
_hw_refresh_pair_palettes(NativeHw *hw_, u32 changed_)
{
  u32 slot;
  u32 half;

  for(slot = 0U; slot < hw_->tiles.pair_count; slot++)
    {
      u16 *dry = (hw_->palette_seen + ((NativeTile8_GROUPS + slot) * NativeTile8_VALUES));
      u16 *wet = (dry + (NativeTile8_PAIR_GROUPS * NativeTile8_VALUES));

      for(half = 0U; half < 2U; half++)
        {
          u32 base = hw_->tiles.pair_bases[slot][half];
          u32 offset = (half * NativeTile8_HALF_VALUES);
          u32 wet_base = (base | 128U);

          if((changed_ & (1U << (base / NativeTile8_VALUES))) != 0U)
            memcpy((dry + offset), (hw_->palette + base), (NativeTile8_HALF_VALUES * sizeof(u16)));
          if((changed_ & (1U << (wet_base / NativeTile8_VALUES))) != 0U)
            memcpy((wet + offset), (hw_->palette + wet_base), (NativeTile8_HALF_VALUES * sizeof(u16)));
        }
    }
}


// Content changes per 32-color group; retained HUD pixels compare these.
// Both tables are word aligned: compare and copy 16 words per group.
static
void
_hw_track_palette(NativeHw *hw_)
{
  const u32 *live = (const u32 *)hw_->palette;
  u32 *seen = (u32 *)hw_->palette_seen;
  u32 group;
  u32 changed = 0U;

  for(group = 0U; group < 8U; group++, live += 16, seen += 16)
    {
      u32 word;

      for(word = 0U; word < 16U; word++)
        if(live[word] != seen[word])
          break;
      if(word == 16U)
        continue;
      for(; word < 16U; word++)
        seen[word] = live[word];
      hw_->palette_epoch[group]++;
      changed |= (1U << group);
    }

  if(hw_->tiles.pair_dirty)
    {
      changed = ((1U << NativeTile8_GROUPS) - 1U);
      hw_->tiles.pair_dirty = 0U;
    }

  if((changed != 0U) && (hw_->tiles.pair_count != 0U))
    _hw_refresh_pair_palettes(hw_, changed);
}


static
u32
_hw_palette_stamp(const NativeHw *hw_, u32 mask_)
{
  u32 stamp = 0U;
  u32 group;

  for(group = 0U; group < 8U; group++)
    if((mask_ & (1U << group)) != 0U)
      stamp += hw_->palette_epoch[group];
  return stamp;
}


// LRFORM keeps each even/odd row pair in one big-endian word: the even row is
// the high (lower-addressed) halfword, so a row is every other u16.
static
u16 *
_hw_row_pixels(u32 *bits_, s32 y_)
{
  return ((u16 *)(bits_ + (((u32)y_ >> 1) * 320U)) + ((u32)y_ & 1U));
}


// Foreground copies over everything drawn before them. Covered source pixels
// are never 127; OPAQUE also writes 127 into every uncovered pixel.
static
void
_hw_cpu_foreground(const NativeHw *hw_, const NativeHwCommand *command_,
                   s32 top_, s32 bottom_, u32 wet_, u32 *bits_)
{
  const u16 *palette = hw_->palette;
  u32 high = (wet_ ? 128U : 0U);
  u16 hole = palette[(127U | high)];
  s32 first = 0;
  s32 last = (s32)command_->repeat_x;
  s32 row = 0;
  s32 rows = (s32)command_->rows;

  if(command_->x < 0)
    first = -command_->x;
  if((command_->x + last) > GAME_SCREEN_W)
    last = (GAME_SCREEN_W - command_->x);
  if(command_->y < top_)
    row = (top_ - command_->y);
  if((command_->y + rows) > bottom_)
    rows = (bottom_ - command_->y);
  for(; row < rows; row++)
    {
      s32 y = (command_->y + row);
      u32 ty = (command_->source_y + (u32)row);
      const u32 *packed = ((command_->words == NULL) ? NULL :
                           (command_->words + (ty * NativeTile8_ROW_WORDS)));
      u32 covered = 0U;
      u16 *out = _hw_row_pixels(bits_, y);
      s32 column;

      if(packed != NULL)
        {
          if(command_->coverage == NULL)
            covered = 0xffffffffU;
          else
            {
              const u8 *mask = (command_->coverage + (ty * 4U));
              covered = ((u32)mask[0] | ((u32)mask[1] << 8) |
                         ((u32)mask[2] << 16) | ((u32)mask[3] << 24));
            }
        }
      for(column = first; column < last;)
        {
          u32 tx = (command_->material + (u32)column);
          u32 quad = (tx >> 2);
          u32 lane = (tx & 3U);
          u32 span = (4U - lane);
          u32 mask = ((covered >> tx) & 15U);
          u32 word;
          u32 n;

          if(span > (u32)(last - column))
            span = (u32)(last - column);
          if((span == 4U) && (mask == 0U))
            {
              u16 *dst = (out + ((command_->x + column) * 2));

              if(command_->op != NativeHw_FOREGROUND_OPAQUE)
                {
                  column += 4;
                  continue;
                }
              dst[0] = hole;
              dst[2] = hole;
              dst[4] = hole;
              dst[6] = hole;
              column += 4;
              continue;
            }
          word = ((packed == NULL) ? 0U : NativeTerrain_WORD(packed + quad));
          if((span == 4U) && (mask == 15U))
            {
              u16 *dst = (out + ((command_->x + column) * 2));

              dst[0] = palette[(high | ((word & 15U) |
                                        (((word >> 16) & 15U) << 4)))];
              dst[2] = palette[(high | (((word >> 4) & 15U) |
                                        (((word >> 20) & 15U) << 4)))];
              dst[4] = palette[(high | (((word >> 8) & 15U) |
                                        (((word >> 24) & 15U) << 4)))];
              dst[6] = palette[(high | (((word >> 12) & 15U) |
                                        (((word >> 28) & 15U) << 4)))];
              column += 4;
              continue;
            }
          for(n = 0U; n < span; n++)
            {
              u32 source = (tx + n);
              u32 shift = ((source & 3U) * 4U);
              u32 index;

              if(((covered >> source) & 1U) != 0U)
                index = (((word >> shift) & 15U) |
                         (((word >> (16U + shift)) & 15U) << 4));
              else if(command_->op == NativeHw_FOREGROUND_OPAQUE)
                index = 127U;
              else
                continue;
              out[(command_->x + column + (s32)n) * 2] = palette[(index | high)];
            }
          column += (s32)span;
        }
    }
}


static
void
_hw_dense_rows(const u8  *pixels_,
               const u16 *palette_,
               u32       *bits_,
               s32        x_,
               s32        y_,
               s32        bottom_,
               u32        width_,
               u32        high_)
{
  for(; y_ < bottom_;)
    {
      const u8 *pixel = pixels_;
      const u8 *end = (pixel + width_);
      u8 *out = ((u8 *)(bits_ + (((u32)y_ >> 1) * GAME_SCREEN_W) + x_) +
                 (((u32)y_ & 1U) * sizeof(u16)));

      do
        {
          u32 index = *pixel++;

          if(index != 127U)
            {
              const u8 *color = (const u8 *)(palette_ + (index | high_));

              out[1] = color[1];
              out[0] = color[0];
            }

          out += sizeof(u32);
        }
      while(pixel != end);
      if(++y_ == bottom_)
        break;
      pixels_ += NativeTile8_WIDTH;
    }
}


static
int
_hw_dense_foreground(const NativeHw        *hw_,
                     const NativeHwCommand *command_,
                     s32                    top_,
                     s32                    bottom_,
                     u32                    wet_,
                     u32                   *bits_)
{
  const NativeHwForeground *view = hw_->_foreground;
  const NativeTerrainBank *terrain = hw_->_foreground_bank;
  const IndexedCelBank *event = hw_->sprite_bank;
  u32 slot = 0U;
  u32 width = command_->repeat_x;
  u32 height = command_->rows;
  u32 sx = command_->material;
  u32 sy = command_->source_y;
  s32 x = command_->x;
  s32 y = command_->y;
  s32 right;
  s32 bottom;

  if((view == NULL) || (command_->op != NativeHw_FOREGROUND_KEY127) ||
     (command_->coverage == NULL) || (event == NULL) || (event->bytes == NULL) ||
     (terrain == NULL) || (terrain->bytes == NULL) ||
     (view->terrain_generation != terrain->generation) ||
     (view->event_generation != event->generation))
    return 0;
  if(command_->words != view->sources[0])
    {
      if(command_->words != view->sources[1])
        return 0;
      slot = 1U;
    }

  // Both planes must denote this exact admitted mixed record.
  if((command_->words == NULL) ||
     (command_->coverage != ((const u8 *)command_->words + NativeTerrain_WORD_BYTES)))
    return 0;
  if((width == 0U) || (height == 0U) || (sx >= NativeTile8_WIDTH) || (sy >= NativeTile8_HEIGHT) ||
     (width > (NativeTile8_WIDTH - sx)) || (height > (NativeTile8_HEIGHT - sy)))
    return 0;
  if((x <= -(s32)width) || (x >= GAME_SCREEN_W) ||
     (y <= -(s32)height) || (y >= bottom_) || (top_ >= bottom_))
    return 1;
  right = (x + (s32)width);
  bottom = (y + (s32)height);
  if(bottom <= top_)
    return 1;
  if(x < 0)
    {
      sx += (u32)-x;
      x = 0;
    }

  if(y < top_)
    {
      sy += (u32)(top_ - y);
      y = top_;
    }

  if(right > GAME_SCREEN_W)
    right = GAME_SCREEN_W;
  if(bottom > bottom_)
    bottom = bottom_;
  _hw_dense_rows((view->pixels[slot] + ((sy * NativeTile8_WIDTH) + sx)), hw_->palette,
                 bits_, x, y, bottom, (u32)(right - x), (wet_ ? 128U : 0U));
  return 1;
}


static
void
_hw_draw_foreground(const NativeHw        *hw_,
                    const NativeHwCommand *command_,
                    s32                    top_,
                    s32                    bottom_,
                    u32                    wet_,
                    u32                   *bits_)
{
  if(!_hw_dense_foreground(hw_, command_, top_, bottom_, wet_, bits_))
    _hw_cpu_foreground(hw_, command_, top_, bottom_, wet_, bits_);
}


static
void
_hw_cpu_fill(const NativeHw *hw_, const NativeHwCommand *command_,
             s32 top_, s32 bottom_, u32 wet_, u32 *bits_)
{
  u16 color = hw_->palette[command_->material | (wet_ ? 128U : 0U)];
  u32 pair = (((u32)color << 16) | (u32)color);
  s32 left = ((command_->x < 0) ? 0 : command_->x);
  s32 right = (command_->x + (s32)command_->repeat_x);
  s32 y = ((command_->y < top_) ? top_ : command_->y);
  s32 bottom = (command_->y + (s32)command_->rows);
  s32 x;

  if(right > GAME_SCREEN_W)
    right = GAME_SCREEN_W;
  if(bottom > bottom_)
    bottom = bottom_;
  if((y & 1) != 0)
    {
      u16 *out = _hw_row_pixels(bits_, y);

      if(y < bottom)
        for(x = left; x < right; x++)
          out[x * 2] = color;
      y++;
    }
  for(; (y + 1) < bottom; y += 2)
    {
      u32 *out = (bits_ + (((u32)y >> 1) * GAME_SCREEN_W));

      for(x = left; x < right; x++)
        out[x] = pair;
    }
  if(y < bottom)
    {
      u16 *out = _hw_row_pixels(bits_, y);

      for(x = left; x < right; x++)
        out[x * 2] = color;
    }
}


// Commands draw in recording order; CEL members batch until a CPU command.
// Material commands with one key share the PLUT; a new key first submits
// every queued CCB that reads it.
static
NativeHwStatus
_hw_draw_overlays(NativeHw *hw_, s32 top_, s32 bottom_, u32 wet_, u32 *bits_,
                  Err *graphics_error_)
{
  u32 index;
  u32 plut_key = HW_MATERIAL_NONE;
  int plut_queued = 0;
  NativeHwStatus status;

  hw_->actor_count = 0U;
  for(index = 0U; index < hw_->command_count; index++)
    {
      const NativeHwCommand *command = (hw_->commands + index);

      if((command->y >= bottom_) || ((command->y + (s32)command->rows) <= top_))
        continue;
      if((command->kind == NativeHw_COMMAND_SPRITE) ||
         (command->kind == NativeHw_COMMAND_GLYPH))
        {
          const u16 *plut = NULL;

          if((hw_->actor_count + command->member.layer_count) > hw_->actor_capacity)
            {
              status = _hw_flush(hw_, hw_->actor_cels, hw_->actor_count, graphics_error_);
              if(status != NativeHwStatus_OK)
                return status;
              hw_->actor_count = 0U;
              plut_queued = 0;
            }
          if(command->material != 0U)
            {
              u32 key = _hw_material_key(&command->member, command->material, wet_);

              if(key != plut_key)
                {
                  if(plut_queued)
                    {
                      status = _hw_flush(hw_, hw_->actor_cels, hw_->actor_count,
                                         graphics_error_);
                      if(status != NativeHwStatus_OK)
                        return status;
                      hw_->actor_count = 0U;
                      plut_queued = 0;
                    }
                  _hw_material_plut(hw_, key, hw_->material_plut);
                  plut_key = key;
                }
              plut = hw_->material_plut;
              plut_queued = 1;
            }
          status = _hw_actor_command(hw_, command, wet_, plut);
          if(status != NativeHwStatus_OK)
            return status;
          continue;
        }
      // A hidden orb changes no pixel: draw nothing and keep the batch.
      if((command->kind == NativeHw_COMMAND_ORB) && !hw_->orb_ready)
        continue;
      status = _hw_flush(hw_, hw_->actor_cels, hw_->actor_count, graphics_error_);
      if(status != NativeHwStatus_OK)
        return status;
      hw_->actor_count = 0U;
      plut_queued = 0;
      if(command->kind == NativeHw_COMMAND_FOREGROUND)
        _hw_draw_foreground(hw_, command, top_, bottom_, wet_, bits_);
      else if(command->kind == NativeHw_COMMAND_FILL)
        _hw_cpu_fill(hw_, command, top_, bottom_, wet_, bits_);
      else
        _hw_cpu_orb(hw_, top_, bottom_, wet_, bits_);
    }
  status = _hw_flush(hw_, hw_->actor_cels, hw_->actor_count, graphics_error_);
  hw_->actor_count = 0U;
  return status;
}


// Without a plan, emit each visible tile through the cache.
static
NativeHwStatus
_hw_emit_terrain_tiles(NativeHw *hw_, const HwViewPass *pass_, s32 top_, s32 bottom_,
                       u32 wet_, Err *graphics_error_)
{
  u32 count = 1U;
  s32 gx;
  s32 gy;
  NativeHwStatus status;

  hw_->plan_batch_palette = NULL;
  for(gy = pass_->top_tile; gy <= pass_->bottom_tile; gy++)
    {
      s32 y = ((gy * NativeTile8_HEIGHT) - pass_->camera_y);

      if((y >= bottom_) || ((y + NativeTile8_HEIGHT) <= top_))
        continue;
      for(gx = pass_->left; gx <= pass_->right; gx++)
        {
          NativeTile8Key key;
          NativeTile8Cel tile;
          NativeTerrainTile raster;
          NativeTile8Layer layer;
          u32 cell = (((u32)gy * pass_->lw) + (u32)gx) * 2U;
          u32 slot;
          u32 n;
          s32 x = ((gx * NativeTile8_WIDTH) - pass_->camera_x);

          slot = pass_->sources[pass_->grid[cell]];
          if(!native_terrain_get(pass_->terrain, slot, &raster))
            continue;
          if(((pass_->grid[cell + 1U] & 128U) != 0U) &&
             ((raster.words == NULL) || (raster.coverage != NULL)))
            {
              if(count == hw_->terrain_capacity)
                {
                  status = _hw_flush(hw_, hw_->terrain_cels, count, graphics_error_);
                  if(status != NativeHwStatus_OK)
                    return status;
                  count = 0U;
                }
              _hw_terrain_ccb(hw_, &hw_->terrain_cels[count++],
                              (const u8 *)hw_->solid31_rows, NativeTile8_HEIGHT,
                              (wet_ ? 4U : 0U), 1, x, y);
            }
          if(raster.words == NULL)
            continue;
          if(native_tile8_key_raster(&key, &raster, hw_->terrain_generation) !=
             NativeTile8Status_OK)
            return NativeHwStatus_DECLINE;
          if((count != 0U) &&
             (native_tile8_lookup(&hw_->tiles, &key, &tile) == NativeTile8Status_ABSENT))
            {
              status = _hw_flush(hw_, hw_->terrain_cels, count, graphics_error_);
              if(status != NativeHwStatus_OK)
                return status;
              count = 0;
            }
          if(native_tile8_get(&hw_->tiles, &key, &raster, &tile) != NativeTile8Status_OK)
            return NativeHwStatus_DECLINE;
          for(n = 0; n < tile.layer_count; n++)
            {
              if(native_tile8_layer(&tile, n, &layer) != NativeTile8Status_OK)
                return NativeHwStatus_DECLINE;
              if(count >= hw_->terrain_capacity)
                {
                  status = _hw_flush(hw_, hw_->terrain_cels, count, graphics_error_);
                  if(status != NativeHwStatus_OK)
                    return status;
                  count = 0U;
                }
              _hw_tile_ccb(hw_, &tile, &layer, x, y, &hw_->terrain_cels[count]);
              if(wet_)
                hw_->terrain_cels[count].ccb_PLUTPtr =
                  (void *)(_hw_terrain_palette(hw_) +
                           (_hw_wet_terrain_group(layer.group) * NativeTile8_VALUES));
              count++;
            }
        }
    }
  return _hw_flush(hw_, hw_->terrain_cels, count, graphics_error_);
}


// One row band of the view: backdrop, terrain and ordered overlays, with the
// dry or wet palette half. The caller owns the bitmap clip.
static
NativeHwStatus
_hw_draw_view(NativeHw *hw_, const HwViewPass *pass_, s32 top_, s32 bottom_,
              u32 wet_, Err *graphics_error_)
{
  Bitmap *bitmap;
  NativeHwStatus status;

  _hw_fill_background(hw_, pass_, (u32)top_, (u32)bottom_, wet_);
  if(hw_->plan_valid)
    {
      // CCB zero is the skipped head; the first terrain CCB loads PLUT,
      // mapping and PIXC.
      if((top_ == 0) && (bottom_ == HW_BACKGROUND_ROWS) && !wet_ &&
         (hw_->plan_batch_palette != NULL))
        {
          _hw_patch_terrain_batch(hw_, pass_->origin_x, pass_->origin_y);
          status = _hw_submit(hw_, (hw_->terrain_cels + 1U), graphics_error_);
        }
      else
        status = _hw_emit_terrain_plan(hw_, pass_->origin_x, pass_->origin_y, 1U,
                                       top_, bottom_, wet_, graphics_error_);
    }
  else
    status = _hw_emit_terrain_tiles(hw_, pass_, top_, bottom_, wet_, graphics_error_);
  if(status != NativeHwStatus_OK)
    return status;
  bitmap = (Bitmap *)LookupItem(hw_->bitmap);
  assert(bitmap != NULL);
  if((hw_->_painter_seam != NULL) && (wet_ == 0U) &&
     (top_ == 0) && (bottom_ == HW_BACKGROUND_ROWS))
    painter_seam_apply(hw_->_painter_seam, (u32 *)bitmap->bm_Buffer, hw_->palette);
  return _hw_draw_overlays(hw_, top_, bottom_, wet_, (u32 *)bitmap->bm_Buffer,
                           graphics_error_);
}

// A mixed frame needs one disjoint wet CCB for every plan layer touching the
// water. Preflight the whole requirement so exhaustion selects the ordered
// fallback before any mixed pixels are submitted.
static
int
_hw_mixed_capacity(const NativeHw *hw_, const HwViewPass *pass_, s32 water_)
{
  const u32 first = (hw_->plan_layers + 1U);
  u32 count = 0U;
  u32 layer;

  if(first > hw_->terrain_capacity)
    return 0;
  for(layer = 0U; layer < hw_->plan_layers; layer++)
    {
      const NativeHwTileDraw *draw = &hw_->tile_draws[hw_->tile_order[layer]];
      s32 y = (pass_->origin_y + (draw->row * NativeTile8_HEIGHT));
      s32 end = (y + draw->height);

      if((y >= GAME_VIEW_H) || (end <= water_))
        continue;
      if(count == (hw_->terrain_capacity - first))
        return 0;
      count++;
    }
  return 1;
}


// The retained dry list occupies indices 1..plan_layers. Wet CCBs start after
// it; the caller has already proved that the complete wet list fits.
static
NativeHwStatus
_hw_draw_mixed_wet(NativeHw *hw_, const HwViewPass *pass_, s32 water_,
                    CCB *overlays_, Err *graphics_error_)
{
  const u32 first = (hw_->plan_layers + 1U);
  const u32 continuation = (NativeTile8_CCB_FLAGS &
                            ~(CCB_LDSIZE | CCB_LDPRS | CCB_LDPPMP));
  CCB *cels;
  u32 capacity;
  u32 count = 0U;
  u32 previous = NativeTile8_TOTAL_GROUPS;
  const u16 *palette = _hw_terrain_palette(hw_);
  const NativeHwTileDraw *draw;
  const u8 *rows;
  u32 group;
  u32 layer;
  u32 offset;
  s32 height;
  s32 x;
  s32 y;
  s32 end;
  CCB *cel;

  assert(first <= hw_->terrain_capacity);
  capacity = (hw_->terrain_capacity - first);
  cels = (hw_->terrain_cels + first);
  for(layer = 0U; layer < hw_->plan_layers; layer++)
    {
      draw = &hw_->tile_draws[hw_->tile_order[layer]];
      y = (pass_->origin_y + (draw->row * NativeTile8_HEIGHT));
      end = (y + draw->height);
      if((y >= GAME_VIEW_H) || (end <= water_))
        continue;
      rows = draw->rows;
      if(y < water_)
        {
          for(; y < water_; y++)
            {
              offset = (((u32)rows[0] << 8) | rows[1]);
              rows += ((offset + 2U) * 4U);
            }
        }
      height = (((end < GAME_VIEW_H) ? end : GAME_VIEW_H) - y);
      assert(count < capacity);
      cel = &cels[count];
      x = (pass_->origin_x + (draw->column * NativeTile8_WIDTH));
      group = _hw_wet_terrain_group((draw->pass == 0U) ? 0U : (draw->pass - 1U));
      if(count == 0U)
        _hw_terrain_ccb(hw_, cel, rows, (u32)height, group, 1, x, y);
      else
        {
          cel->ccb_Flags = ((group == previous) ? (continuation & ~CCB_LDPLUT) : continuation);
          cel->ccb_SourcePtr = (CelData *)rows;
          cel->ccb_PLUTPtr = (void *)(palette + (group * NativeTile8_VALUES));
          cel->ccb_XPos = (x * HW_TERRAIN_FIXED_ONE);
          cel->ccb_YPos = (y * HW_TERRAIN_FIXED_ONE);
          cel->ccb_HDX = (s32)((((u32)height - 1U) << 6) | NativeTile8_PRE0_BPP8);
        }
      previous = group;
      count++;
    }

  if(overlays_ == NULL)
    return _hw_flush(hw_, cels, count, graphics_error_);
  if(count == 0U)
    return _hw_submit(hw_, overlays_, graphics_error_);
  _hw_link(cels, count);
  cels[count - 1U].ccb_Flags &= ~CCB_LAST;
  cels[count - 1U].ccb_NextPtr = overlays_;
  return _hw_submit(hw_, cels, graphics_error_);
}


static
NativeHwStatus
_hw_draw_mixed_dry(NativeHw *hw_, const HwViewPass *pass_, s32 water_,
                    Err *graphics_error_)
{
  NativeHwStatus status;

  SetClipHeight(hw_->bitmap, water_);
  if(hw_->plan_batch_palette != NULL)
    {
      _hw_patch_terrain_batch(hw_, pass_->origin_x, pass_->origin_y);
      status = _hw_submit(hw_, (hw_->terrain_cels + 1U), graphics_error_);
    }
  else
    status = _hw_emit_terrain_plan(hw_, pass_->origin_x, pass_->origin_y, 1U,
                                   0, GAME_VIEW_H, 0U, graphics_error_);
  SetClipHeight(hw_->bitmap, GAME_VIEW_H);
  return status;
}


// Material-zero CEL overlays can be clipped into dry/wet pieces without a PLUT
// flush. Their commands and member layers stay in recording order.
static
int
_hw_mixed_overlay_batch(NativeHw *hw_, s32 water_)
{
  NativeHwCommand clipped;
  const NativeHwCommand *command;
  s32 top;
  s32 bottom;
  s32 pad;
  u32 i;
  u32 wet;

  hw_->actor_count = 0U;
  for(i = 0U; i < hw_->command_count; i++)
    {
      command = &hw_->commands[i];
      if((command->kind == NativeHw_COMMAND_ORB) && !hw_->orb_ready)
        continue;
      top = command->y;
      bottom = (top + (s32)command->rows);
      if((bottom <= 0) || (top >= GAME_VIEW_H))
        continue;
      if((command->material != 0U) ||
         ((command->kind != NativeHw_COMMAND_SPRITE) &&
          (command->kind != NativeHw_COMMAND_GLYPH)))
        return 0;
      if((top < water_) && (bottom > water_))
        {
          clipped = *command;
          pad = (water_ - top);
          clipped.rows = (u32)pad;
          if(_hw_actor_command(hw_, &clipped, 0U, NULL) != NativeHwStatus_OK)
            return 0;
          clipped.y = water_;
          clipped.source_y += (u32)pad;
          clipped.rows = (u32)(bottom - water_);
          if(_hw_actor_command(hw_, &clipped, 1U, NULL) != NativeHwStatus_OK)
            return 0;
        }
      else
        {
          wet = (top >= water_);
          if(_hw_actor_command(hw_, command, wet, NULL) != NativeHwStatus_OK)
            return 0;
        }
    }
  return 1;
}


static
NativeHwStatus
_hw_draw_mixed(NativeHw *hw_, const HwViewPass *pass_, s32 water_, Err *graphics_error_)
{
  const Bitmap *bitmap = (const Bitmap *)LookupItem(hw_->bitmap);
  u32 *out = (u32 *)bitmap->bm_Buffer;
  NativeHwStatus status;

  _hw_fill_background(hw_, pass_, 0U, (u32)water_, 0U);
  _hw_fill_background(hw_, pass_, (u32)water_, GAME_VIEW_H, 1U);
  status = _hw_draw_mixed_dry(hw_, pass_, water_, graphics_error_);
  if(status != NativeHwStatus_OK)
    return status;
  if(_hw_mixed_overlay_batch(hw_, water_))
    {
      CCB *overlays = NULL;

      if(hw_->actor_count != 0U)
        {
          overlays = hw_->actor_cels;
          _hw_link(overlays, hw_->actor_count);
        }
      hw_->actor_count = 0U;
      return _hw_draw_mixed_wet(hw_, pass_, water_, overlays, graphics_error_);
    }
  status = _hw_draw_mixed_wet(hw_, pass_, water_, NULL, graphics_error_);
  if(status != NativeHwStatus_OK)
    return status;
  status = _hw_draw_overlays(hw_, water_, GAME_VIEW_H, 1U, out, graphics_error_);
  if(status != NativeHwStatus_OK)
    return status;
  SetClipHeight(hw_->bitmap, water_);
  status = _hw_draw_overlays(hw_, 0, water_, 0U, out, graphics_error_);
  SetClipHeight(hw_->bitmap, GAME_VIEW_H);
  return status;
}


NativeHwStatus
native_hw_draw(NativeHw                *hw_,
               Item                     bitmap_,
               const NativeTerrainBank *terrain_,
               const u8                *grid_,
               u32                      lw_,
               u32                      lh_,
               const u8                *sources_,
               s32                      camera_x_,
               s32                      camera_y_,
               Err                     *graphics_error_)
{
  s32 left, right, top, bottom;
  s32 origin_x = 0;
  s32 origin_y = 0;
  u32 backdrop = HW_BACKGROUND_ROWS;
  int plan_changed;
  int incremental;
  int old_saved;
  u32 old_columns = 0U;
  u32 old_rows = 0U;
  s32 old_left = 0;
  s32 old_top = 0;
  u32 old_cells[NativeHw_PLAN_ROWS * NativeHw_PLAN_COLUMNS];
  u8 old_open[NativeHw_PLAN_ROWS * NativeHw_PLAN_COLUMNS];
  u32 cursor[HW_TERRAIN_PASSES];
  NativeHwStatus status;
#ifdef JAZZ_PROFILE
  u32 profile_start = _hw_profile_now();
  u32 profile_plan_start;
  u32 profile_mark;
  u32 profile_start_vbl = GrafBase->gf_VBLNumber;
  u32 profile_vmark = profile_start_vbl;
  u32 profile_plan_vstart = profile_vmark;
#endif

  if(graphics_error_ != NULL)
    *graphics_error_ = 0;
  if((hw_ == NULL) || (bitmap_ <= 0) || (!hw_->active && !hw_->_drawn) ||
     hw_->unsupported ||
     (terrain_ == NULL) || (grid_ == NULL) || (sources_ == NULL) ||
     (hw_->palette == NULL) || (lw_ == 0U) || (lh_ == 0U))
    return NativeHwStatus_DECLINE;
  assert(((hw_->_painter_orb_gate == NULL) && (hw_->_painter_seam == NULL)) ||
         (hw_->water_row >= HW_BACKGROUND_ROWS));

  if((hw_->command_count != 0U) && (hw_->terrain_capacity < 16U))
    {
      return NativeHwStatus_DECLINE;
    }

  hw_->bitmap = bitmap_;
  left = _hw_floor32(camera_x_);
  right = _hw_floor32((camera_x_ + (GAME_SCREEN_W - 1)));
  top = _hw_floor32(camera_y_);
  bottom = _hw_floor32((camera_y_ + (HW_BACKGROUND_ROWS - 1)));
  if(left < 0)
    left = 0;
  if(top < 0)
    top = 0;
  if(right >= (s32)lw_)
    right = ((s32)lw_ - 1);
  if(bottom >= (s32)lh_)
    bottom = ((s32)lh_ - 1);

#ifdef JAZZ_PROFILE
  profile_mark = _hw_profile_now();
  profile_plan_start = profile_mark;
#endif
  incremental = (hw_->plan_valid && (hw_->plan_columns != 0U) &&
                 (hw_->plan_rows != 0U) &&
                 (hw_->plan_cache_epoch ==
                  (hw_->tiles.evictions + hw_->tiles.invalidations)) &&
                 (hw_->plan_tile_rejected == hw_->tiles.rejected));
  if(incremental)
    {
      old_columns = hw_->plan_columns;
      old_rows = hw_->plan_rows;
      old_left = hw_->plan_left;
      old_top = hw_->plan_top;
    }
  plan_changed = !_hw_snapshot(hw_, grid_, lw_, sources_, left, right, top,
                               bottom, old_cells, incremental, &old_saved);
#ifdef JAZZ_PROFILE
  hw_->prof_snapshot_us += (_hw_profile_now() - profile_mark);
  hw_->prof_snapshot_vbl += (GrafBase->gf_VBLNumber - profile_vmark);
  profile_mark = _hw_profile_now();
  profile_vmark = GrafBase->gf_VBLNumber;
#endif
  if(plan_changed)
    {
      hw_->plan_batch_palette = NULL;
#ifdef JAZZ_PROFILE
      hw_->prof_plan_builds++;
#endif
      hw_->plan_left = left;
      hw_->plan_top = top;
      if(incremental)
        {
          u32 invalidations = hw_->tiles.invalidations;

          if(!old_saved)
            memcpy(old_cells, hw_->plan_cells, sizeof(old_cells));
          memcpy(old_open, hw_->plan_cell_open, sizeof(old_open));
          hw_->plan_valid = _hw_plan_incremental(hw_, terrain_, old_left, old_top,
                                                 old_columns, old_rows,
                                                 old_cells, old_open);
          if(hw_->tiles.invalidations != invalidations)
            hw_->plan_valid = 0;
        }
      else
        hw_->plan_valid = 0;
      if(!hw_->plan_valid)
        hw_->plan_valid = _hw_rebuild_plan(hw_, terrain_);
      if(hw_->plan_valid)
        {
          hw_->plan_cache_epoch =
            (hw_->tiles.evictions + hw_->tiles.invalidations);
          hw_->plan_tile_rejected = hw_->tiles.rejected;
        }
#ifdef JAZZ_PROFILE
      hw_->prof_singles_us += (_hw_profile_now() - profile_mark);
      hw_->prof_singles_vbl += (GrafBase->gf_VBLNumber - profile_vmark);
      profile_mark = _hw_profile_now();
      profile_vmark = GrafBase->gf_VBLNumber;
#endif
          if(hw_->plan_valid)
        {
          _hw_compose_strips(hw_, cursor);
#ifdef JAZZ_PROFILE
          hw_->prof_pairs_us += (_hw_profile_now() - profile_mark);
          hw_->prof_pairs_vbl += (GrafBase->gf_VBLNumber - profile_vmark);
          profile_mark = _hw_profile_now();
          profile_vmark = GrafBase->gf_VBLNumber;
#endif
          _hw_order_plan(hw_, cursor);
#ifdef JAZZ_PROFILE
          hw_->prof_order_us += (_hw_profile_now() - profile_mark);
          hw_->prof_order_vbl += (GrafBase->gf_VBLNumber - profile_vmark);
#endif
        }
#ifdef JAZZ_PROFILE
      else
        hw_->prof_plan_failures++;
#endif
    }
#ifdef JAZZ_PROFILE
  hw_->prof_plan_us += (_hw_profile_now() - profile_plan_start);
  hw_->prof_plan_vbl += (GrafBase->gf_VBLNumber - profile_plan_vstart);
  profile_mark = _hw_profile_now();
  profile_vmark = GrafBase->gf_VBLNumber;
#endif

  if(hw_->plan_valid)
    {
      origin_x = ((left * NativeTile8_WIDTH) - camera_x_);
      origin_y = ((top * NativeTile8_HEIGHT) - camera_y_);
      backdrop = _hw_backdrop_span(hw_, origin_x, origin_y);
    }
  // Reset the write cursor; cull_count stays as the previous frame's read
  // reference until the tail swaps it for this frame's recordings.
  hw_->cull_wcount = 0U;

  _hw_track_palette(hw_);
  {
    u32 index;

    hw_->orb_ready = 0U;
    for(index = 0U; index < hw_->command_count; index++)
      if(hw_->commands[index].kind == NativeHw_COMMAND_ORB)
        {
          status = _hw_prepare_orb(hw_, terrain_, grid_, lw_, lh_, sources_,
                                   camera_x_, camera_y_, hw_->commands[index].material,
                                   index);
          if(status != NativeHwStatus_OK)
            return status;
          break;
        }
  }
  SetClipHeight(hw_->bitmap, GAME_VIEW_H);
  {
    HwViewPass pass;
    u32 water = hw_->water_row;

    pass.terrain = terrain_;
    pass.grid = grid_;
    pass.lw = lw_;
    pass.sources = sources_;
    pass.left = left;
    pass.right = right;
    pass.top_tile = top;
    pass.bottom_tile = bottom;
    pass.camera_x = camera_x_;
    pass.camera_y = camera_y_;
    pass.origin_x = origin_x;
    pass.origin_y = origin_y;
    pass.backdrop = backdrop;
    if(water >= HW_BACKGROUND_ROWS)
      status = _hw_draw_view(hw_, &pass, 0, HW_BACKGROUND_ROWS, 0U, graphics_error_);
    else if(water == 0U)
      status = _hw_draw_view(hw_, &pass, 0, HW_BACKGROUND_ROWS, 1U, graphics_error_);
    else if(hw_->plan_valid && _hw_mixed_capacity(hw_, &pass, (s32)water))
      status = _hw_draw_mixed(hw_, &pass, (s32)water, graphics_error_);
    else
      {
        // Wet rows first at full view height; layers crossing the waterline
        // also paint above it. The dry pass then repaints every layer touching
        // the rows above, clipped there, over a fresh dry backdrop.
        status = _hw_draw_view(hw_, &pass, (s32)water, HW_BACKGROUND_ROWS, 1U,
                               graphics_error_);
        if(status == NativeHwStatus_OK)
          {
            SetClipHeight(hw_->bitmap, (s32)water);
            status = _hw_draw_view(hw_, &pass, 0, (s32)water, 0U, graphics_error_);
            SetClipHeight(hw_->bitmap, GAME_VIEW_H);
          }
      }
  }
  if(status != NativeHwStatus_OK)
    {
      hw_->plan_batch_palette = NULL;
      return status;
    }

#ifdef JAZZ_PROFILE
  hw_->prof_terrain_us += (_hw_profile_now() - profile_mark);
  hw_->prof_terrain_vbl += (GrafBase->gf_VBLNumber - profile_vmark);
  profile_mark = _hw_profile_now();
  profile_vmark = GrafBase->gf_VBLNumber;
#endif
  // A held packet drawn as a menu underlay sits below foreign pixels that may
  // cover the HUD rows, so repaint it. In WORLD itself (including a pause)
  // only this HUD writes rows 167-199 between the resident transitions'
  // native_hw_forget_hud calls; each buffer's group stamps decide reuse.
  status = _hw_draw_hud(hw_, (!hw_->active && (gGame.state != GS_LEVEL)),
                        graphics_error_);
  if(status != NativeHwStatus_OK)
    return status;

  // Every hardware frame ends at full height: the HUD normally restores it,
  // and frames without a HUD must not leave the terrain clip for later scenes.
  if(!hw_->hud_frame)
    SetClipHeight(hw_->bitmap, GAME_SCREEN_H);
#ifdef JAZZ_PROFILE
  hw_->prof_hud_us += (_hw_profile_now() - profile_mark);
  hw_->prof_hud_vbl += (GrafBase->gf_VBLNumber - profile_vmark);
  hw_->prof_total_us += (_hw_profile_now() - profile_start);
  hw_->prof_total_vbl += (GrafBase->gf_VBLNumber - profile_start_vbl);
  hw_->prof_frames++;
  if((hw_->prof_frames % 180U) == 0U)
    {
      kprintf("HWPROF tot=%lu snap=%lu sing=%lu\n",
              (unsigned long)hw_->prof_total_vbl,
              (unsigned long)hw_->prof_snapshot_vbl,
              (unsigned long)hw_->prof_singles_vbl);
      kprintf("HWPROF pair=%lu ord=%lu bg=%lu\n",
              (unsigned long)hw_->prof_pairs_vbl,
              (unsigned long)hw_->prof_order_vbl,
              (unsigned long)hw_->prof_background_vbl);
      kprintf("HWPROF terr=%lu act=%lu hud=%lu\n",
              (unsigned long)hw_->prof_terrain_vbl,
              (unsigned long)hw_->prof_actor_vbl,
              (unsigned long)hw_->prof_hud_vbl);
      kprintf("HWPROF fl=%lu plan=%lu bld=%lu\n",
              (unsigned long)hw_->prof_flush_vbl,
              (unsigned long)hw_->prof_plan_vbl,
              (unsigned long)hw_->prof_plan_builds);
      kprintf("HWPROF cull-hits=%lu\n", (unsigned long)hw_->prof_cull_hits);
    }
#endif
  hw_->active = 0;
  hw_->_drawn = ((hw_->_painter_seam == NULL) && (hw_->_painter_orb_gate == NULL));
  // Swap the CCB-cull signature table: this frame's recordings become the
  // reference for the next frame. A frame that did not build a valid plan
  // leaves cull_valid clear, so the next frame rebuilds fully.
  hw_->cull_count = hw_->cull_wcount;
  hw_->cull_valid = (hw_->plan_valid != 0) && (hw_->cull_count != 0U);
  return NativeHwStatus_OK;
}
