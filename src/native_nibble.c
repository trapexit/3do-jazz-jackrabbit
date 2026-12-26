// Owns low-four-bit VGA provenance and movement42's physical-address reflection.
// Storage and resident packet metadata belong to the caller, not this module.

#include "native_nibble.h"

#include "native_nibble_internal.h"

#include "celutils.h"
#include "hardware.h"

#include "assert.h"
#include "string.h"

static unsigned long g_REUSE_HIT;
static unsigned long g_REUSE_PARTIAL;
static unsigned long g_REUSE_DELTA_REJ;
static unsigned long g_REUSE_COMMIT_OK;
static unsigned long g_COMMIT_CALLS;
static unsigned long g_HIT_OK;
static unsigned long g_CLASS_FASTLEAF;
static unsigned long g_CLASS_BACKED_HIT;
static unsigned long g_CLASS_BACKED_FALL;
static unsigned long g_CLASS_ROWPAIRS;
static unsigned long g_CLASS_GENERIC;
static unsigned long g_CLASS_COLHIT;

#if defined(JAZZ_PROFILE)
#define _nibble_prof_inc(x_)  ((x_)++)
#else
#define _nibble_prof_inc(x_)  ((void)0)
#endif
static unsigned long g_BF_INELIG;
static unsigned long g_BF_INVALID;
static unsigned long g_BF_ORIGIN;
static unsigned long g_BF_CAMXY;
static unsigned long g_BF_WATER;
static unsigned long g_BF_NOSRC;
static unsigned long g_BF_DELTA;
static unsigned long g_BF_PARTIAL;


enum
  {
    NIBBLE_HEADER_BYTES = 16,
    NIBBLE_PALETTE_OFFSET = 1044,
    NIBBLE_PALETTE_COLORS = 16,
    NIBBLE_PLANE_MASK = 15,
    NIBBLE_STRIDE_WORDS = 84,
    NIBBLE_VIEW_ROWS = 167,
    NIBBLE_EFFECT_WORDS = 8,
    NIBBLE_WORD_PIXELS = 4,
    NIBBLE_SPRITE_ROW_PIXELS = 84,
    NIBBLE_SPRITE_ROW_QUADS = (NIBBLE_SPRITE_ROW_PIXELS / NIBBLE_WORD_PIXELS),
    NIBBLE_PACKET_COUNT_MASK = 63,
    NIBBLE_PACKET_SHIFT = 6,
    NIBBLE_PACKET_EOL = 0,
    NIBBLE_PACKET_LITERAL = 1,
    NIBBLE_PACKET_SKIP = 2,
    NIBBLE_PACKET_REPEAT = 3,
    NIBBLE_FIXED_ONE = 65536,
    NIBBLE_HDX_ONE = 1048576
  };


typedef struct NibbleEffectClip
  {
    s32 x;
    s32 y;
    s32 width;
    s32 height;
    u16 destination;
  } NibbleEffectClip;

static int _nibble_has_storage(const NativeNibble *state_);
static int _nibble_is_ready(const NativeNibble *state_);
static void _nibble_stamp_pixel(NativeNibble *state_, s32 x_, s32 y_, u32 index_);
static void _nibble_fill_row(NativeNibble *state_, s32 first_, s32 last_, s32 y_, u32 index_);
static
void
_nibble_fill_row_words(NativeNibble *state_,
                         s32           first_,
                         s32           last_,
                         s32           y_,
                         u32           index_,
                         int           direct_);
static int _nibble_has_gap_span(u32 row_address_, u32 first_, u32 last_);
static int _nibble_source_is_disjoint(const NativeNibble *state_, const void *source_, u32 bytes_);
static int _nibble_clip_effect(const NativeNibble       *state_,
                              NibbleEffectClip         *clip_,
                              const NativeNibbleEffect *effect_);
static void _nibble_reflect_row(NativeNibble          *state_,
                               const NibbleEffectClip *clip_,
                               s32                    row_);
static void _nibble_map_cel(NativeNibble *state_, const NibbleEffectClip *clip_);
static void _nibble_stamp_pixels_row(NativeNibble *state_,
                                      const NativeNibblePixels *pixels_,
                                      u32 source_y_,
                                      s32 destination_y_);
static int _nibble_has_history_row(const NativeNibble *state_, s32 y_);
static u32 _nibble_terrain_index(const NativeNibble *state_, u32 index_, s32 row_);
static void _nibble_merge_word(NativeNibble *state_, u16 address_,
                                u32 low_, u32 high_, u32 mask_);
static void _nibble_stamp_cache_repeat(NativeNibble *state_, s32 left_, s32 top_,
                                        u32 column_, u32 count_, u32 repeat_, u32 index_);
static int _nibble_ranges_disjoint(const void *first_, unsigned long first_bytes_,
                                    const void *second_, unsigned long second_bytes_);


static
int
_nibble_literal_source_is_disjoint(const NativeNibble *state_,
                                    const void *source_, unsigned long bytes_)
{
  return (_nibble_ranges_disjoint(source_, bytes_, state_->shadow,
                                    (NativeNibble_SHADOW_WORDS * 2U)) &&
          _nibble_ranges_disjoint(source_, bytes_, state_->high, NativeNibble_HIGH_BYTES));
}


static
int
_nibble_literal_can_batch(const NativeNibble *state_,
                           const IndexedCelMember *member_, const NativeNibbleBlit *blit_)
{
  // A caller can borrow descriptors from history. Those calls retain all
  // original reads and writes, as does the self-observing BB08 cache owner.
  return ((blit_->material == 0U) && (blit_->repeat_x == 1U) && (blit_->width >= 4U) &&
          (state_->phase <= 3U) && (state_->high != NULL) &&
          (member_->bytes != state_->cache_owner) &&
          _nibble_ranges_disjoint(state_->shadow, (NativeNibble_SHADOW_WORDS * 2U),
                                    state_->high, NativeNibble_HIGH_BYTES) &&
          _nibble_literal_source_is_disjoint(state_, state_, sizeof(*state_)) &&
          _nibble_literal_source_is_disjoint(state_, member_, sizeof(*member_)) &&
          _nibble_literal_source_is_disjoint(state_, blit_, sizeof(*blit_)) &&
          // The consumer reads the eight-byte header plus twelve bytes/layer.
          // Underspecified borrowed extents remain valid on the scalar path.
          (member_->size >= (8U + ((u32)member_->layer_count * 12U))) &&
          _nibble_literal_source_is_disjoint(state_, member_->bytes, member_->size));
}


// The batch/layer contract already excludes source/state/plane feedback.
// Bound the complete visible row without the original u16 address wrap.
static
int
_nibble_is_direct_packet_row(const NativeNibble *state_, s32 top_)
{
  u32 row_address;

  if((state_->background != 0) || (state_->history_only != 0) ||
     (state_->terrain != NativeNibbleTerrain_NORMAL) || (state_->high == NULL) ||
     (top_ < 0) || (top_ >= NIBBLE_VIEW_ROWS) ||
     (state_->phase > 3U) || (state_->clip_width == 0U))
    return 0;
  row_address = ((u32)state_->page_origin + ((u32)top_ * NIBBLE_STRIDE_WORDS));
  return ((row_address + ((state_->clip_width - 1U) >> 2)) < NativeNibble_HIGH_WORDS);
}


// Return one page for the unchanged ordinary row, three for stable replicated
// packets, or zero for generic merging. Only the batch/layer caller uses this.
static
int
_nibble_packet_word_mode(const NativeNibble *state_, s32 top_)
{
  if(_nibble_is_direct_packet_row(state_, top_))
    return 1;
  if((state_->background == 0) || (state_->history_only != 0) ||
     (state_->high == NULL) || (top_ < 0) || (top_ >= NIBBLE_VIEW_ROWS) ||
     (state_->phase > 3U) || (state_->clip_width == 0U) ||
     (state_->clip_width > (NIBBLE_STRIDE_WORDS * NIBBLE_WORD_PIXELS)))
    return 0;
  return 3;
}


// Each raw u16 word is normalized separately: a row can cross signed4590.
// The inclusive base bound proves all six stores, including third-page BB08.
static
int
_nibble_store_replicated_word(NativeNibble *state_,
                              u16           address_,
                              u32           low_,
                              u32           high_)
{
  u16 base = address_;

  if((s16)base > (s16)0x4590)
    base = (u16)(base - 0x3ABCU);
  if((base < 0x0AD4U) || (base > 0x4590U))
    return 0;
  assert(state_->seeded && state_->begun);
  state_->shadow[base] = (u16)low_;
  state_->high[base] = (u16)high_;
  state_->shadow[(base + 0x3ABCU)] = (u16)low_;
  state_->high[(base + 0x3ABCU)] = (u16)high_;
  state_->shadow[(base + (2U * 0x3ABCU))] = (u16)low_;
  state_->high[(base + (2U * 0x3ABCU))] = (u16)high_;
  return 1;
}


// packet_next already admitted every value of this literal. No value accessor
// can fail, and the admission gate keeps all its inputs stable through writes.
// Only four fully visible lanes of one physical word are reordered; clipped
// fragments keep the original scalar terrain/write sequence.
static
void
_nibble_stamp_literal(NativeNibble *state_, const IndexedCelPacket *packet_,
                        u32 offset_, u32 count_, s32 left_, s32 top_, u32 group_,
                        int direct_)
{
  s32 physical = (left_ + (s32)state_->phase);
  u32 base = (group_ * 32U);
  u32 low;
  u32 high;
  const u8 *source;
  u32 bit;
  u32 shift;
  u32 bits;
  u32 high_base = (group_ * 2U);
  u32 index;
  u32 xor_mask = 0;
  u32 or_mask = 0;
  int terrain_ready = 0;
  u16 address;

  assert(state_->seeded && state_->begun);
  while(count_ != 0U)
    {
      if((physical >= 0) && (((u32)physical & 3U) == 0U) && (count_ >= 4U) &&
         (((u32)physical + 3U) < state_->clip_width))
        {
          if((direct_ != 1) && !terrain_ready)
            {
              // Admission keeps row/state stable. Terrain changes only bit7:
              // F(0)==0 is identity; otherwise F(128) distinguishes XOR/OR.
              // Probe only after a scalar head reaches its first full quad.
              if(_nibble_terrain_index(state_, 0, top_) != 0U)
                {
                  if(_nibble_terrain_index(state_, 128U, top_) == 0U)
                    xor_mask = 0x8888U;
                  else
                    or_mask = 0x8888U;
                }

              terrain_ready = 1;
            }

          // Four coded6 values occupy 24 bits. The admitted packet has all
          // three bytes and has a fourth exactly when the start is unaligned.
          bit = (packet_->bit + (offset_ * 6U));
          shift = (bit & 7U);
          source = (packet_->bytes + (bit >> 3));
          bits = ((((u32)source[0] << 16) |
                   ((u32)source[1] << 8) | source[2]) << shift);
          if(shift != 0U)
            bits |= ((u32)source[3] >> (8U - shift));
          low = (((bits >> 18) & 0x000FU) |
                 ((bits >> 8) & 0x00F0U) |
                 ((bits << 2) & 0x0F00U) |
                 ((bits << 12) & 0xF000U));
          // Retain the original nibble wrap even for unchecked values >=32.
          high = (((high_base + ((bits >> 22) & 3U)) & 15U) |
                  (((high_base + ((bits >> 16) & 3U)) & 15U) << 4) |
                  (((high_base + ((bits >> 10) & 3U)) & 15U) << 8) |
                  (((high_base + ((bits >> 4) & 3U)) & 15U) << 12));

          high = ((high ^ xor_mask) | or_mask);

          address = (u16)(((s32)state_->page_origin + (NIBBLE_STRIDE_WORDS * top_)) +
                           (physical >> 2));
          if(direct_ == 1)
            {
              state_->shadow[address] = (u16)low;
              state_->high[address] = (u16)high;
            }
          else if((direct_ != 3) ||
                  !_nibble_store_replicated_word(state_, address, low, high))
            {
              // Unbounded raw words retain signed/page/gap merging.
              _nibble_merge_word(state_, address, low, high, 0xFFFFU);
            }
          offset_ += 4U;
          count_ -= 4U;
          physical += 4;
          left_ += 4;
        }
      else
        {
          index = (base + indexed_cel_packet_value(packet_, offset_));
          _nibble_stamp_pixel(state_, left_, top_, index);
          offset_++;
          count_--;
          physical++;
          left_++;
        }
    }
}


NativeNibbleStatus
native_nibble_init(NativeNibble *state_, void *storage_, u32 storage_bytes_)
{
  if((state_ == NULL) || (storage_ == NULL) ||
     (storage_bytes_ < NativeNibble_STORAGE_BYTES) || (((u32)storage_ & 3U) != 0U))
    return NativeNibbleStatus_ARG;
  memset(state_, 0, sizeof(*state_));
  if(InitCel(&state_->cel,
             NativeNibble_SCRATCH_WIDTH,
             NativeNibble_SCRATCH_HEIGHT,
             16,
             CREATECEL_UNCODED) !=
     (NativeNibble_SCRATCH_WIDTH * NativeNibble_SCRATCH_HEIGHT * 2))
    return NativeNibbleStatus_STATE;
  state_->shadow = (u16 *)storage_;
  state_->scratch = (state_->shadow + NativeNibble_SHADOW_WORDS);
  state_->cel.ccb_SourcePtr = (CelData *)state_->scratch;
  state_->patch = (u8 *)(state_->scratch +
                         (NativeNibble_SCRATCH_WIDTH * NativeNibble_SCRATCH_HEIGHT));
  state_->cel.ccb_Flags |= (CCB_BGND | CCB_NOBLK | CCB_LAST);
  state_->cel.ccb_NextPtr = NULL;
  state_->patch_cel = state_->cel;
  state_->patch_cel.ccb_SourcePtr = (CelData *)state_->patch;
  return NativeNibbleStatus_OK;
}


void
native_nibble_deinit(NativeNibble *state_)
{
  if(state_ != NULL)
    memset(state_, 0, sizeof(*state_));
}


NativeNibbleStatus
native_nibble_bind_reuse(NativeNibble *state_, u16 *cache_)
{
  if(!_nibble_has_storage(state_))
    return NativeNibbleStatus_STATE;
  if((cache_ == NULL) || (((u32)cache_ & 3U) != 0U))
    return NativeNibbleStatus_ARG;
  state_->reuse_words = cache_;
  state_->reuse_high = (cache_ + NativeNibble_REUSE_WORDS);
  state_->reuse_valid = 0U;
  state_->reuse_eligible = 1U;
  return NativeNibbleStatus_OK;
}


void
native_nibble_commit_terrain_reuse(NativeNibble *state_)
{
  if((state_ == NULL) || (state_->reuse_words == NULL))
    return;
  state_->reuse_origin = state_->page_origin;
  state_->reuse_camera_y = state_->camera_y;
  state_->reuse_camera_x = state_->camera_x;
  state_->reuse_water_y = state_->water_y;
  state_->reuse_valid = 1U;
}


void
native_nibble_set_reuse_eligible(NativeNibble *state_, int eligible_)
{
  if((state_ == NULL) || ((eligible_ != 0) && (eligible_ != 1)))
    return;
  state_->reuse_eligible = (u32)eligible_;
  if(eligible_ == 0)
    state_->reuse_valid = 0U;
}


NativeNibbleStatus
native_nibble_bind(NativeNibble *state_, u16 *high_, u32 high_bytes_, const u16 *palette_)
{
  if(!_nibble_has_storage(state_))
    return NativeNibbleStatus_STATE;
  if((high_ == NULL) || (((u32)high_ & 3U) != 0U) ||
     (high_bytes_ < NativeNibble_HIGH_BYTES) ||
     (palette_ == NULL) || (((u32)palette_ & 3U) != 0U))
    return NativeNibbleStatus_ARG;
  state_->high = high_;
  state_->palette = palette_;
  memset(high_, 0, NativeNibble_HIGH_BYTES);
  return NativeNibbleStatus_OK;
}


NativeNibbleStatus
native_nibble_reset(NativeNibble *state_, u16 plane_word_)
{
  u32 address;

  if(!_nibble_has_storage(state_))
    return NativeNibbleStatus_STATE;
  for(address = 0; address < NativeNibble_SHADOW_WORDS; address++)
    state_->shadow[address] = plane_word_;
  if(state_->high != NULL)
    memset(state_->high, 0, NativeNibble_HIGH_BYTES);
  state_->seeded = 1;
  state_->begun = 0;
  state_->cache_owner = NULL;
  state_->cache_coverage = 0;
  return NativeNibbleStatus_OK;
}


NativeNibbleStatus
native_nibble_seed(NativeNibble *state_, const u16 *words_, u32 count_)
{
  if(!_nibble_has_storage(state_))
    return NativeNibbleStatus_STATE;
  if((words_ == NULL) || (count_ != NativeNibble_SHADOW_WORDS))
    return NativeNibbleStatus_ARG;
  if(words_ != state_->shadow)
    memcpy(state_->shadow, words_, (NativeNibble_SHADOW_WORDS * sizeof(u16)));
  state_->seeded = 1;
  state_->begun = 0;
  state_->cache_owner = NULL;
  state_->cache_coverage = 0;
  return NativeNibbleStatus_OK;
}


void native_nibble_reuse_dump(void)
{
  kprintf("REUSE hit=%lu commit=%lu\n", g_HIT_OK, g_REUSE_COMMIT_OK);
  kprintf("CLASS fastleaf=%lu backedhit=%lu backedfall=%lu rowpairs=%lu generic=%lu colhit=%lu\n",
          g_CLASS_FASTLEAF, g_CLASS_BACKED_HIT, g_CLASS_BACKED_FALL,
          g_CLASS_ROWPAIRS, g_CLASS_GENERIC, g_CLASS_COLHIT);
  kprintf("BF inelig=%lu invalid=%lu origin=%lu camxy=%lu water=%lu nosrc=%lu delta=%lu partial=%lu\n",
          g_BF_INELIG, g_BF_INVALID, g_BF_ORIGIN, g_BF_CAMXY, g_BF_WATER,
          g_BF_NOSRC, g_BF_DELTA, g_BF_PARTIAL);
}

NativeNibbleStatus
native_nibble_begin(NativeNibble *state_, u16 page_origin_, s32 camera_x_, s32 camera_y_)
{
  if(!_nibble_has_storage(state_) || !state_->seeded)
    return NativeNibbleStatus_STATE;
  // Port draw cameras also include signed edge shake; retain the legacy upper
  // unsigned-word domain and the unchanged signed-word Y domain.
  if((camera_x_ < -32768) || (camera_x_ > 65535) ||
     (camera_y_ < -32768) || (camera_y_ > 32767))
    return NativeNibbleStatus_ARG;
  state_->page_origin = page_origin_;
  state_->camera_x = camera_x_;
  state_->camera_y = camera_y_;
  state_->phase = ((u32)camera_x_ & 3U);
  state_->clip_width = 324;
  state_->begun = 1;
  return NativeNibbleStatus_OK;
}


NativeNibbleStatus
native_nibble_set_width(NativeNibble *state_, u32 width_)
{
  if(!_nibble_is_ready(state_))
    return NativeNibbleStatus_STATE;
  if((width_ != 320U) && ((width_ < 324U) || (width_ > 327U)) && (width_ != 336U))
    return NativeNibbleStatus_ARG;
  state_->clip_width = width_;
  return NativeNibbleStatus_OK;
}


NativeNibbleStatus
native_nibble_set_history_only(NativeNibble *state_, int enabled_)
{
  if(!_nibble_has_storage(state_))
    return NativeNibbleStatus_STATE;
  if((enabled_ != 0) && (enabled_ != 1))
    return NativeNibbleStatus_ARG;
  state_->history_only = enabled_;
  return NativeNibbleStatus_OK;
}


NativeNibbleStatus
native_nibble_stamp_member(NativeNibble *state_, const IndexedCelMember *member_,
                           s32 x_, s32 y_, u32 source_y_, u32 rows_,
                           u32 repeat_x_, u32 material_)
{
  NativeNibbleBlit blit;

  if(member_ == NULL)
    return NativeNibbleStatus_ARG;
  blit.x = x_;
  blit.y = y_;
  blit.source_x = 0;
  blit.source_y = source_y_;
  blit.width = member_->width;
  blit.rows = rows_;
  blit.repeat_x = repeat_x_;
  blit.material = material_;
  return native_nibble_stamp_member_crop(state_, member_, &blit);
}


// One packet walk retains source phase, crop and repeat before physical clipping.
// The existing literal/repeat ordering also preserves self-observed BB08 values.
NativeNibbleStatus
native_nibble_stamp_member_crop(NativeNibble *state_, const IndexedCelMember *member_,
                                 const NativeNibbleBlit *blit_)
{
  IndexedCelLayer layer;
  IndexedCelRow row;
  IndexedCelPacket packet;
  IndexedCelStatus status;
  u32 n;
  u32 y;
  u32 offset;
  u32 column;
  u32 first;
  u32 end;
  u32 pixel;
  u32 index;
  s32 left;
  s32 top;
  int constant;
  int cache_row;
  int batch;
  int batch_layer;
  int direct_row;

  if(!_nibble_is_ready(state_))
    return NativeNibbleStatus_STATE;
  if((member_ == NULL) || (member_->bytes == NULL) || (blit_ == NULL))
    return NativeNibbleStatus_ARG;
  if((blit_->source_x > member_->width) ||
     (blit_->width > (member_->width - blit_->source_x)) ||
     (blit_->source_y > member_->height) ||
     (blit_->rows > (member_->height - blit_->source_y)) ||
     (blit_->repeat_x == 0U) || (blit_->repeat_x > 336U) ||
     ((blit_->width * blit_->repeat_x) > 65535U) ||
     (blit_->x < -65535) || (blit_->x > 65535) ||
     (blit_->y < -65535) || (blit_->y > 65535) ||
     ((blit_->material > 15U) && (blit_->material != NativeNibbleMaterial_HURT)))
    return NativeNibbleStatus_ARG;
  if((blit_->width == 0U) || (blit_->rows == 0U))
    return NativeNibbleStatus_OK;
  constant = ((blit_->material != 0U) && (blit_->material != NativeNibbleMaterial_HURT));
  if((blit_->material == NativeNibbleMaterial_HURT) &&
     ((member_->flags & IndexedCel_MEMBER_MASKED) != 0U))
    constant = 1;
  batch = (_nibble_literal_can_batch(state_, member_, blit_) &&
           _nibble_literal_source_is_disjoint(state_, &layer, sizeof(layer)) &&
           _nibble_literal_source_is_disjoint(state_, &row, sizeof(row)) &&
           _nibble_literal_source_is_disjoint(state_, &packet, sizeof(packet)));
  for(n = 0; n < member_->layer_count; n++)
    {
      status = indexed_cel_layer(member_, &layer, n);
      if(status != IndexedCelStatus_OK)
        return NativeNibbleStatus_FORMAT;
      if(!_nibble_source_is_disjoint(state_, layer.pdat, layer.pdat_bytes))
        return NativeNibbleStatus_ARG;
      // Layer group/source pointer and each row/packet descriptor are local
      // copies, made before painting. Future layers are still decoded only
      // after the complete preceding layer, including any original error.
      batch_layer = (batch &&
                       _nibble_literal_source_is_disjoint(state_, layer.pdat, layer.pdat_bytes));
      offset = 0;
      for(y = 0; y < (blit_->source_y + blit_->rows); y++)
        {
          status = indexed_cel_row_init(&row,
                                       (layer.pdat + offset),
                                       (layer.pdat_bytes - offset),
                                       member_->width);
          if(status != IndexedCelStatus_OK)
            return NativeNibbleStatus_FORMAT;
          offset += row.row_bytes;
          top = ((blit_->y + (s32)y) - (s32)blit_->source_y);
          if((y < blit_->source_y) || (top < 0) || (top >= NIBBLE_VIEW_ROWS) ||
             (state_->history_only && !_nibble_has_history_row(state_, top)))
            continue;
          direct_row = batch_layer ? _nibble_packet_word_mode(state_, top) : 0;
          cache_row = ((blit_->material == 0U) &&
                       (member_->bytes == state_->cache_owner) &&
                       (y == state_->cache_y));
          while(row.column < row.width)
            {
              column = row.column;
              status = indexed_cel_packet_next(&row, &packet);
              if(status != IndexedCelStatus_OK)
                return NativeNibbleStatus_FORMAT;
              if((packet.kind == IndexedCel_PACKET_SKIP) ||
                 (packet.kind == IndexedCel_PACKET_EOL))
                continue;
              first = column;
              end = (column + packet.count);
              if(first < blit_->source_x)
                first = blit_->source_x;
              if(end > (blit_->source_x + blit_->width))
                end = (blit_->source_x + blit_->width);
              if(first >= end)
                continue;
              left = (blit_->x + (s32)((first - blit_->source_x) * blit_->repeat_x));
              if(constant || (packet.kind == IndexedCel_PACKET_REPEAT))
                {
                  index = blit_->material;
                  if(!constant)
                    {
                      index = ((layer.group * 32U) + indexed_cel_packet_value(&packet, 0));
                      if(blit_->material == NativeNibbleMaterial_HURT)
                        index = (32U | (index & 15U));
                    }

                  if(cache_row && (first < (state_->cache_x + 4U)) &&
                     (end > state_->cache_x))
                    _nibble_stamp_cache_repeat(state_, left, top, first,
                                                 (end - first), blit_->repeat_x, index);
                  else
                    _nibble_fill_row_words(state_,
                                           left,
                                           (left + (s32)((end - first) * blit_->repeat_x)),
                                           top,
                                           index,
                                           direct_row);
                  continue;
                }

              if(batch_layer && (packet.kind == IndexedCel_PACKET_LITERAL))
                {
                  _nibble_stamp_literal(state_,
                                          &packet,
                                          (first - column),
                                          (end - first),
                                          left,
                                          top,
                                          layer.group,
                                          direct_row);
                  continue;
                }

              for(pixel = first; pixel < end; pixel++)
                {
                  index = ((layer.group * 32U) +
                           indexed_cel_packet_value(&packet, (pixel - column)));
                  if(blit_->material == NativeNibbleMaterial_HURT)
                    index = (32U | (index & 15U));
                  if(cache_row && (pixel >= state_->cache_x) &&
                     (pixel < (state_->cache_x + 4U)) &&
                     ((state_->cache_coverage & (1U << (pixel - state_->cache_x))) != 0U))
                    {
                      u32 shift = ((pixel - state_->cache_x) * 4U);
                      index = (((state_->shadow[0xbb08] >> shift) & 15U) |
                               (((state_->high[0xbb08] >> shift) & 15U) << 4));
                    }

                  if(blit_->repeat_x == 1U)
                    _nibble_stamp_pixel(state_, left, top, index);
                  else
                    _nibble_fill_row(state_, left, (left + (s32)blit_->repeat_x), top, index);
                  left += (s32)blit_->repeat_x;
                }
            }
        }
    }

  return NativeNibbleStatus_OK;
}


// One scratch row now fits 21 quads in 168 bytes, below the old 192.
// Match the cache's LOW4/HIGH4 halfwords; coverage remains independent.
typedef struct NibbleTerrainWord
  {
    u32 packed;
    u32 mask;
  } NibbleTerrainWord;

typedef struct NibbleTerrainCursor
  {
    const u8 *row;
    u32 high_group;
  } NibbleTerrainCursor;


static
u32
_nibble_terrain_value(const u8 *bytes_, u32 bit_)
{
  const u8 *source = (bytes_ + (bit_ >> 3));
  u32 shift = (bit_ & 7U);
  u32 bits = ((u32)source[0] << shift);

  if(shift > 2U)
    bits |= ((u32)source[1] >> (8U - shift));
  return ((bits >> 2) & 31U);
}


// The immutable layer was admitted with bounded packets and disjoint
// coverage. Do not unpack values left of the crop or parse its right suffix.
// first_ and right_ are quad-aligned; words_ holds the entire cropped span.
static
void
_nibble_collect_terrain_row(const u8 *row_, u32 first_, u32 right_,
                             u32 high_group_, NibbleTerrainWord *words_)
{
  const u8 *bytes = (row_ + 1);
  const u8 *source;
  NibbleTerrainWord *word;
  u32 bit = 0;
  u32 column = 0;
  u32 shift;
  u32 header;
  u32 kind;
  u32 count;
  u32 next;
  u32 first;
  u32 end;
  u32 value_bit;
  u32 bits;
  u32 packed;
  u32 low;
  u32 high;
  u32 mask;

  while(column < right_)
    {
      source = (bytes + (bit >> 3));
      shift = (bit & 7U);
      header = (((u32)source[0] << shift) & 255U);
      if(shift != 0U)
        header |= ((u32)source[1] >> (8U - shift));
      kind = (header >> NIBBLE_PACKET_SHIFT);
      if(kind == NIBBLE_PACKET_EOL)
        break;
      count = ((header & NIBBLE_PACKET_COUNT_MASK) + 1U);
      next = (column + count);
      bit += 8U;
      value_bit = bit;
      if(kind == NIBBLE_PACKET_LITERAL)
        bit += (count * 6U);
      else if(kind == NIBBLE_PACKET_REPEAT)
        bit += 6U;
      if((next > first_) && (kind != NIBBLE_PACKET_SKIP))
        {
          first = ((column < first_) ? first_ : column);
          end = ((next > right_) ? right_ : next);
          if(kind == NIBBLE_PACKET_REPEAT)
            {
              bits = _nibble_terrain_value(bytes, value_bit);
              packed = (((bits & 15U) | ((bits >> 4) << 16)) * 0x1111U);
              packed |= (high_group_ << 16);
              while(first < end)
                {
                  word = (words_ + ((first - first_) >> 2));
                  count = (4U - (first & 3U));
                  if(count > (end - first))
                    count = (end - first);
                  mask = ((0xffffU >> (16U - (count * 4U))) << ((first & 3U) * 4U));
                  word->packed |= (packed & (mask | (mask << 16)));
                  word->mask |= mask;
                  first += count;
                }
            }
          else
            {
              value_bit += ((first - column) * 6U);
              while(first < end)
                {
                  word = (words_ + ((first - first_) >> 2));
                  if(((first & 3U) == 0U) && ((end - first) >= 4U))
                    {
                      // Exactly 24 admitted bits; only unaligned starts need
                      // a fourth byte. The admitted value's bit 5 is zero.
                      source = (bytes + (value_bit >> 3));
                      shift = (value_bit & 7U);
                      bits = ((((u32)source[0] << 16) |
                               ((u32)source[1] << 8) | source[2]) << shift);
                      if(shift != 0U)
                        bits |= ((u32)source[3] >> (8U - shift));
                      low = (((bits >> 18) & 0x000fU) |
                             ((bits >> 8) & 0x00f0U) |
                             ((bits << 2) & 0x0f00U) |
                             ((bits << 12) & 0xf000U));
                      high = (high_group_ |
                              ((bits >> 22) & 0x0001U) |
                              ((bits >> 12) & 0x0010U) |
                              ((bits >> 2) & 0x0100U) |
                              ((bits << 8) & 0x1000U));
                      word->packed = (low | (high << 16));
                      word->mask = 0xffffU;
                      first += 4U;
                      value_bit += 24U;
                    }
                  else
                    {
                      bits = _nibble_terrain_value(bytes, value_bit);
                      shift = ((first & 3U) * 4U);
                      high = ((high_group_ & 15U) | (bits >> 4));
                      word->packed |= (((bits & 15U) | (high << 16)) << shift);
                      word->mask |= (15U << shift);
                      first++;
                      value_bit += 6U;
                    }
                }
            }
        }
      column = next;
    }
}


int
native_nibble_admit_sprite_planes(const NativeNibble *state_, const IndexedCelBank *sprites_)
{
  return (_nibble_has_storage(state_) && (state_->high != NULL) &&
          (sprites_->bytes != NULL) && (sprites_->size != 0U) && (sprites_->generation != 0U) &&
          _nibble_ranges_disjoint(state_->shadow, (NativeNibble_SHADOW_WORDS * 2U),
                                   state_->high, NativeNibble_HIGH_BYTES) &&
          _nibble_literal_source_is_disjoint(state_, state_, sizeof(*state_)) &&
          _nibble_literal_source_is_disjoint(state_, sprites_->bytes, sprites_->size));
}


void
native_nibble_detach_sprite_cache(NativeNibbleSpriteCache *cache_)
{
  cache_->bank = NULL;
  cache_->pool = NULL;
  cache_->generation = 0;
  cache_->capacity_bytes = 0;
  cache_->used_bytes = 0;
  cache_->entry_count = 0;
}


void
native_nibble_bind_sprite_cache(NativeNibbleSpriteCache *cache_,
                                const IndexedCelBank *bank_, void *pool_, u32 bytes_)
{
  native_nibble_detach_sprite_cache(cache_);
  if((bank_ == NULL) || (bank_->bytes == NULL) || (bank_->size == 0U) ||
     (bank_->generation == 0U) || (pool_ == NULL) || (((unsigned long)pool_ & 3U) != 0U) ||
     (bytes_ < (sizeof(u32) + sizeof(u16))) || (bytes_ > NativeNibble_SPRITE_CACHE_BYTES) ||
     !_nibble_ranges_disjoint(pool_, bytes_, bank_->bytes, bank_->size))
    return;
  cache_->bank = bank_;
  cache_->pool = (u8 *)pool_;
  cache_->generation = bank_->generation;
  cache_->capacity_bytes = bytes_;
}


static
int
_nibble_init_sprite_cursors(const IndexedCelMember *member_, u32 source_y_,
                             NibbleTerrainCursor *cursor_)
{
  IndexedCelLayer layer;
  unsigned long offset;
  const u8 *row;
  u32 n;
  u32 y;

  for(n = 0; n < member_->layer_count; n++)
    {
      if((indexed_cel_layer(member_, &layer, n) != IndexedCelStatus_OK) ||
         (layer.pdat == NULL) || (layer.group >= IndexedCel_GROUPS))
        return 0;
      offset = ((unsigned long)layer.pdat - (unsigned long)member_->bytes);
      if((offset > member_->size) || (layer.pdat_bytes > (member_->size - offset)))
        return 0;
      row = layer.pdat;
      for(y = 0; y < source_y_; y++)
        row += (((u32)row[0] + 2U) * 4U);
      cursor_[n].row = row;
      cursor_[n].high_group = (layer.group * 0x2222U);
    }
  return 1;
}


int
native_nibble_pack_member(NativeNibbleSpriteEntry *entry_, const IndexedCelMember *member_,
                          u8 *pool_, u32 capacity_, u32 *used_)
{
  NibbleTerrainCursor cursor[IndexedCel_GROUPS];
  NibbleTerrainWord words[NIBBLE_SPRITE_ROW_QUADS];
  const u8 *row;
  u32 *packed;
  u16 *masks;
  u32 start;
  u32 stride;
  u32 quads;
  u32 bytes;
  u32 n;
  u32 y;

  if((member_->width == 0U) || (member_->width > NIBBLE_SPRITE_ROW_PIXELS) ||
     ((member_->width & 3U) != 0U) ||
     (member_->layer_count == 0U) || (member_->layer_count > IndexedCel_GROUPS))
    return 0;
  // Per member, one aligned packed array followed by one exact mask array.
  // Only the next member's start may need up to two bytes of padding.
  start = ((*used_ + 3U) & ~3U);
  stride = (member_->width >> 2);
  quads = (stride * member_->height);
  bytes = (quads * (sizeof(*packed) + sizeof(*masks)));
  if((start > capacity_) || (bytes > (capacity_ - start)) ||
     !_nibble_init_sprite_cursors(member_, 0U, cursor))
    return 0;
  packed = (u32 *)(pool_ + start);
  masks = (u16 *)(packed + quads);
  for(y = 0; y < member_->height; y++)
    {
      memset(words, 0, (stride * sizeof(*words)));
      for(n = 0; n < member_->layer_count; n++)
        {
          row = cursor[n].row;
          _nibble_collect_terrain_row(row, 0U, member_->width, cursor[n].high_group, words);
          cursor[n].row = (row + (((u32)row[0] + 2U) * 4U));
        }
      for(n = 0; n < stride; n++, packed++, masks++)
        {
          *packed = words[n].packed;
          *masks = (u16)words[n].mask;
        }
    }
  // Publish only after complete immutable preparation.
  entry_->member = member_->bytes;
  entry_->packed = (packed - quads);
  entry_->masks = (masks - quads);
  *used_ = (start + bytes);
  return 1;
}


static
const NativeNibbleSpriteEntry *
_nibble_prepare_sprite(NativeNibbleSpriteCache *cache_, const IndexedCelMember *member_)
{
  unsigned long member_offset;
  NativeNibbleSpriteEntry *entry;

  if(cache_->entry_count >= NativeNibble_SPRITE_CACHE_SLOTS)
    return NULL;
  member_offset = ((unsigned long)member_->bytes - (unsigned long)cache_->bank->bytes);
  if((member_offset >= cache_->bank->size) || (member_->size > (cache_->bank->size - member_offset)))
    return NULL;
  entry = &cache_->entries[cache_->entry_count];
  if(!native_nibble_pack_member(entry, member_, cache_->pool, cache_->capacity_bytes,
                                &cache_->used_bytes))
    return NULL;
  cache_->entry_count++;
  return entry;
}


const NativeNibbleSpriteEntry *
native_actor_prepare(NativeNibbleSpriteCache *cache_, const IndexedCelMember *member_)
{
  u32 n;

  if((cache_ == NULL) || (cache_->bank == NULL) ||
     (member_ == NULL) || (member_->bytes == NULL))
    return NULL;
  if((cache_->bank->bytes == NULL) || (cache_->bank->generation != cache_->generation))
    {
      native_nibble_detach_sprite_cache(cache_);
      return NULL;
    }
  for(n = 0; n < cache_->entry_count; n++)
    {
      if(cache_->entries[n].member == member_->bytes)
        return &cache_->entries[n];
    }
  return _nibble_prepare_sprite(cache_, member_);
}


#if !defined(NATIVE_TERRAIN_SWAP_WORDS)
typedef char NativeSpriteStampLayout[
  (sizeof(u16) == 2U) && (sizeof(u32) == 4U) && (NIBBLE_STRIDE_WORDS == 84U) ? 1 : -1];

extern
void
native_sprite_stamp_armv3(u16       *low_,
                          u16       *high_,
                          const u32 *packed_,
                          const u16 *masks_,
                          u32        stride_,
                          u32        quads_,
                          u32        rows_);


extern
void
native_sprite_stamp_shift_armv3(u16       *low_,
                                u16       *high_,
                                const u32 *packed_,
                                const u16 *masks_,
                                u32        stride_,
                                u32        quads_,
                                u32        rows_,
                                u32        shift_);


// The geometry gate has bounded both crops. Check the private preparation
// layout and rule out feedback into any input the scalar loop reloads.
static
int
_nibble_can_stamp_packed_armv3(const NativeNibble            *state_,
                               const IndexedCelMember        *member_,
                               const NativeNibbleSpriteEntry *entry_,
                               u32                            stride_)
{
  unsigned long packed = (unsigned long)entry_->packed;
  u32 count;
  u32 color_bytes;
  u32 bytes;

  if((stride_ == 0U) || (stride_ > NIBBLE_SPRITE_ROW_QUADS) ||
     ((member_->width & (NIBBLE_WORD_PIXELS - 1U)) != 0U) ||
     (entry_->packed == NULL) ||
     (((packed | (unsigned long)state_->shadow | (unsigned long)state_->high) & 3UL) != 0UL))
    return 0;
  count = (stride_ * member_->height);
  color_bytes = (count * sizeof(u32));
  bytes = (color_bytes + (count * sizeof(u16)));
  return ((packed <= (~0UL - bytes)) &&
          ((unsigned long)entry_->masks == (packed + color_bytes)) &&
          _nibble_ranges_disjoint(state_->shadow, (NativeNibble_SHADOW_WORDS * sizeof(u16)),
                                   state_->high, NativeNibble_HIGH_BYTES) &&
          _nibble_literal_source_is_disjoint(state_, state_, sizeof(*state_)) &&
          _nibble_literal_source_is_disjoint(state_, entry_, sizeof(*entry_)) &&
          _nibble_literal_source_is_disjoint(state_, entry_->packed, bytes));
}
#endif


static
int
_nibble_try_stamp_packed(NativeNibble *state_, const IndexedCelMember *member_,
                         const NativeNibbleBlit *blit_, NativeNibbleSpriteCache *cache_,
                         const NativeNibbleSpriteEntry *prepared)
{
  NibbleTerrainCursor cursor[IndexedCel_GROUPS];
  NibbleTerrainWord words[NIBBLE_SPRITE_ROW_QUADS];
  const u32 *packed_row = NULL;
  const u16 *mask_row = NULL;
  const u8 *row;
  u16 *low_plane;
  u16 *high_plane;
  s32 physical_x;
  s32 top;
  s32 bottom;
  u32 source_y;
  u32 right;
  u32 member_quads = 0;
  u32 source_quad = 0;
  u32 address;
  u32 shift;
  u32 quads;
  u32 n;
  u32 y;
  u32 low;
  u32 high;
  u32 mask;
  u32 low_fill;
  u32 high_fill;
  u32 carry_low;
  u32 carry_high;
  u32 carry_mask;
  int masked;

  if(!_nibble_is_ready(state_) || (state_->high == NULL) ||
     state_->history_only || state_->background || (state_->terrain != NativeNibbleTerrain_NORMAL) ||
     (state_->phase > 3U) || ((prepared == NULL) && (state_->clip_width != 336U)) ||
     (member_ == NULL) || (member_->bytes == NULL) || (member_->bytes == state_->cache_owner) ||
     (member_->layer_count == 0U) || (member_->layer_count > IndexedCel_GROUPS) ||
     (blit_ == NULL) || (blit_->repeat_x != 1U) ||
     (blit_->width == 0U) || (blit_->width > NIBBLE_SPRITE_ROW_PIXELS) ||
     (((blit_->source_x | blit_->width) & 3U) != 0U) ||
     (blit_->source_x > member_->width) || (blit_->width > (member_->width - blit_->source_x)) ||
     (blit_->source_y > member_->height) || (blit_->rows > (member_->height - blit_->source_y)) ||
     (blit_->rows == 0U) || (blit_->y < -65535) || (blit_->y > 65535) ||
     (blit_->x < -3) || (blit_->x >= 336) ||
     ((blit_->material > 15U) && (blit_->material != NativeNibbleMaterial_HURT)))
    return 0;
  physical_x = (blit_->x + (s32)state_->phase);
  if((physical_x < 0) || (((u32)physical_x + blit_->width) > state_->clip_width))
    return 0;
  masked = ((member_->flags & IndexedCel_MEMBER_MASKED) != 0U);
  shift = (((u32)physical_x & 3U) * 4U);
  if(masked && (shift != 0U))
    return 0;
  // Level has already validated this immutable member and published its record.
  // A wholly clipped stamp has no plane reads, writes, or rows left to decode.
  if((blit_->y >= NIBBLE_VIEW_ROWS) || (blit_->y <= -(s32)blit_->rows))
    return 1;
  top = ((blit_->y < 0) ? 0 : blit_->y);
  bottom = (blit_->y + (s32)blit_->rows);
  if(bottom > NIBBLE_VIEW_ROWS)
    bottom = NIBBLE_VIEW_ROWS;
  // No u16 wrap, partial HIGH4 page or replicated destination is permitted.
  if(((u32)state_->page_origin + (((u32)bottom - 1U) * NIBBLE_STRIDE_WORDS) +
      (((u32)physical_x + blit_->width - 1U) >> 2)) >= NativeNibble_HIGH_WORDS)
    return 0;

  // The canonical bind already checked every row and packet, as well as
  // disjoint layer coverage. Finish all optional setup before writing so a
  // miss still lets the public layer-order walker expose its original prefix.
  source_y = (blit_->source_y + (u32)(top - blit_->y));
  if(prepared == NULL)
    prepared = native_actor_prepare(cache_, member_);
  if(prepared != NULL)
    {
      member_quads = (member_->width >> 2);
      source_quad = ((source_y * member_quads) + (blit_->source_x >> 2));
    }
  else if(!_nibble_init_sprite_cursors(member_, source_y, cursor))
    return 0;

  quads = (blit_->width >> 2);
  address = ((u32)state_->page_origin + ((u32)top * NIBBLE_STRIDE_WORDS) +
             ((u32)physical_x >> 2));
#if !defined(NATIVE_TERRAIN_SWAP_WORDS)
  if((prepared != NULL) && (shift != 0U) && (blit_->material == 0U) &&
     (quads >= (2U + (address & 1U))) &&
     _nibble_can_stamp_packed_armv3(state_, member_, prepared, member_quads))
    {
      native_sprite_stamp_shift_armv3((state_->shadow + address),
                                      (state_->high + address),
                                      (prepared->packed + source_quad),
                                      (prepared->masks + source_quad),
                                      member_quads,
                                      quads,
                                      (u32)(bottom - top),
                                      shift);
      return 1;
    }
#endif

  if((prepared != NULL) && (shift == 0U) && (blit_->material == 0U))
    {
#if !defined(NATIVE_TERRAIN_SWAP_WORDS)
      if((quads != 0U) &&
         _nibble_can_stamp_packed_armv3(state_, member_, prepared, member_quads))
        {
          native_sprite_stamp_armv3((state_->shadow + address),
                                    (state_->high + address),
                                    (prepared->packed + source_quad),
                                    (prepared->masks + source_quad),
                                    member_quads,
                                    quads,
                                    (u32)(bottom - top));
          return 1;
        }
#endif
      // Cached colors are zero outside coverage, even for partial quads.
      // The LOW4 store takes only the low half of the packed word.
      for(; top < bottom; top++, address += NIBBLE_STRIDE_WORDS)
        {
          packed_row = (prepared->packed + source_quad);
          mask_row = (prepared->masks + source_quad);
          source_quad += member_quads;
          low_plane = (state_->shadow + address);
          high_plane = (state_->high + address);
          for(n = 0; n < quads; n++)
            {
              mask = mask_row[n];
              if(mask == 0U)
                continue;
              low = packed_row[n];
              high = (low >> 16);
              if(mask != 0xffffU)
                {
                  low |= (low_plane[n] & ~mask);
                  high |= (high_plane[n] & ~mask);
                }
              low_plane[n] = (u16)low;
              high_plane[n] = (u16)high;
            }
        }
      return 1;
    }

  low_fill = (((blit_->material == NativeNibbleMaterial_HURT) && !masked) ?
              0U : ((blit_->material & 15U) * 0x1111U));
  high_fill = ((blit_->material == NativeNibbleMaterial_HURT) ?
               (masked ? 0x3333U : 0x2222U) : 0U);
  right = (blit_->source_x + blit_->width);
  for(; top < bottom; top++, address += NIBBLE_STRIDE_WORDS)
    {
      if(prepared != NULL)
        {
          packed_row = (prepared->packed + source_quad);
          mask_row = (prepared->masks + source_quad);
          source_quad += member_quads;
        }
      else
        {
          memset(words, 0, (quads * sizeof(*words)));
          for(n = 0; n < member_->layer_count; n++)
            {
              row = cursor[n].row;
              _nibble_collect_terrain_row(row, blit_->source_x, right, cursor[n].high_group, words);
              cursor[n].row = (row + (((u32)row[0] + 2U) * 4U));
            }
        }
      low_plane = (state_->shadow + address);
      high_plane = (state_->high + address);
      carry_low = carry_high = carry_mask = 0;
      for(n = 0; n < quads; n++)
        {
          mask = (mask_row ? mask_row[n] : words[n].mask);
          if((mask | carry_mask) == 0U)
            continue;
          // Coverage, not either color nibble, selects the material lanes.
          if(low_fill != 0U)
            {
              low = (low_fill & mask);
              high = (high_fill & mask);
            }
          else
            {
              // Plain hurt keeps the source LOW4 and replaces only HIGH4.
              low = ((packed_row != NULL) ? packed_row[n] : words[n].packed);
              high = ((high_fill != 0U) ? (high_fill & mask) : (low >> 16));
              low &= 0xffffU;
            }

          if(shift != 0U)
            {
              y = ((mask << shift) | carry_mask);
              carry_mask = (y >> 16);
              mask = (y & 0xffffU);
              y = ((low << shift) | carry_low);
              carry_low = (y >> 16);
              low = (y & 0xffffU);
              y = ((high << shift) | carry_high);
              carry_high = (y >> 16);
              high = (y & 0xffffU);
            }
          if(mask == 0xffffU)
            {
              low_plane[n] = (u16)low;
              high_plane[n] = (u16)high;
            }
          else if(mask != 0U)
            {
              low_plane[n] = (u16)((low_plane[n] & ~mask) | low);
              high_plane[n] = (u16)((high_plane[n] & ~mask) | high);
            }
        }
      if(carry_mask != 0U)
        {
          low_plane[n] = (u16)((low_plane[n] & ~carry_mask) | carry_low);
          high_plane[n] = (u16)((high_plane[n] & ~carry_mask) | carry_high);
        }
    }
  return 1;
}


int
native_nibble_try_stamp_sprite(NativeNibble *state_, const IndexedCelMember *member_,
                               const NativeNibbleBlit *blit_, NativeNibbleSpriteCache *cache_)
{
  return _nibble_try_stamp_packed(state_, member_, blit_, cache_, NULL);
}


int
native_nibble_try_stamp_world_glyph(NativeNibble *state_, const IndexedCelMember *member_,
                                    const NativeNibbleBlit *blit_,
                                    const NativeNibbleSpriteEntry *prepared_)
{
  if((member_ == NULL) || (prepared_ == NULL) || (prepared_->member != member_->bytes) ||
     (member_->flags != 0U))
    return 0;
  return _nibble_try_stamp_packed(state_, member_, blit_, NULL, prepared_);
}


// Admitted replay raw words are 0x0ad4..0x7c58, below signed wrap.
// The inclusive seam lets the third replica of raw 0x4590 touch BB08.
// A strip spans less than 0x3abc; no two distinct raw words can alias
// after normalization and replication, even across that seam.
static
void
_nibble_write_terrain_word(NativeNibble *state_, u32 raw_, u32 low_, u32 high_, u32 mask_,
                           u8 capture_)
{
  u16 *low = state_->shadow;
  u16 *high = state_->high;
  u32 page;

  if(mask_ == 0U)
    return;
  if(raw_ > 0x4590U)
    raw_ -= 0x3abcU;
  if(capture_ && (state_->reuse_eligible != 0U) && (state_->reuse_words != NULL))
    {
      state_->reuse_words[raw_] = (u16)low_;
      state_->reuse_high[raw_] = (u16)high_;
    }
  if(mask_ == 0xffffU)
    {
      low[raw_] = (u16)low_;
      high[raw_] = (u16)high_;
      low[raw_ + 0x3abcU] = (u16)low_;
      high[raw_ + 0x3abcU] = (u16)high_;
      low[raw_ + (2U * 0x3abcU)] = (u16)low_;
      high[raw_ + (2U * 0x3abcU)] = (u16)high_;
      return;
    }
  for(page = 0; page < 3U; page++, raw_ += 0x3abcU)
    {
      low[raw_] = (u16)((low[raw_] & ~mask_) | low_);
      high[raw_] = (u16)((high[raw_] & ~mask_) | high_);
    }
}


static const u16 g_NIBBLE_TERRAIN_MASKS[16] =
  {
    0x0000U, 0x000fU, 0x00f0U, 0x00ffU, 0x0f00U, 0x0f0fU, 0x0ff0U, 0x0fffU,
    0xf000U, 0xf00fU, 0xf0f0U, 0xf0ffU, 0xff00U, 0xff0fU, 0xfff0U, 0xffffU
  };


static
u32
_nibble_terrain_coverage(const NativeTerrainTile *tile_, u32 row_)
{
  const u8 *bytes;

  if(tile_->coverage == NULL)
    return (tile_->words != NULL) ? 0xffffffffU : 0U;
  bytes = (tile_->coverage + row_ * NativeTerrain_ROW_MASK_BYTES);
  return ((u32)bytes[0] | ((u32)bytes[1] << 8) |
          ((u32)bytes[2] << 16) | ((u32)bytes[3] << 24));
}




#if !defined(NATIVE_TERRAIN_SWAP_WORDS)
// The leaves consume the stock wire directly; no endian or row staging.
typedef char NativeTerrainColumnLayout[
  (sizeof(u16) == 2U) && (NIBBLE_STRIDE_WORDS * sizeof(u16) == 168U) &&
  (NativeTerrain_ROW_WORDS * sizeof(u32) == 32U) &&
  (NativeTerrain_WORD_BYTES == 1024U) ? 1 : -1];
extern void native_terrain_column_armv3(u16 *low_, u16 *high_, const u32 *packed_, u32 wet_);
extern void native_terrain_column_span_armv3(u16 *low_, u16 *high_, const u32 *packed_,
                                             u32 wet_, u32 rows_);

static
int
_nibble_try_terrain_column(NativeNibble *state_, const NativeNibbleBlit *blit_,
                           u32 raw_, const NativeTerrainTile *tile_)
{
  const u8 *coverage;
  const u32 *packed;
  u32 rows = blit_->rows;
  u32 dry_rows;
  u32 wet_word;
  u32 last;
  u32 lanes;
  u32 n;
  s32 top;
  int wet;

  if((tile_->words == NULL) || (rows == 0U) || (rows > 32U) ||
     ((blit_->source_y + rows) > 32U) ||
     ((blit_->x != 0) && (blit_->x != 320)) || (blit_->y < 0))
    return 0;

  // Keep the complete crop within one physical segment. Normalize only after
  // proving its actual extent, including the third-replica lower boundary.
  if((raw_ < 0x0ad4U) ||
     (raw_ > (0x7c58U - ((rows - 1U) * NIBBLE_STRIDE_WORDS))))
    return 0;
  last = (raw_ + ((rows - 1U) * NIBBLE_STRIDE_WORDS));
  if((raw_ <= 0x4590U) && (last > 0x4590U))
    return 0;

  // begin latched signed16 camera Y. Split the inclusive COLUMN water regime
  // only when the boundary lies inside this source crop.
  top = (state_->camera_y + blit_->y);
  wet = (top >= state_->water_y);
  if(top > (32767 - (s32)(rows - 1U)))
    return 0;

  if(tile_->coverage != NULL)
    {
      coverage = (tile_->coverage + (blit_->source_y * NativeTerrain_ROW_MASK_BYTES) +
                  (blit_->source_x >> 3));
      lanes = (15U << (blit_->source_x & 7U));
      for(n = 0; n < rows; n++)
        if((coverage[n * NativeTerrain_ROW_MASK_BYTES] & lanes) != lanes)
          return 0;
    }
  packed = (tile_->words + (blit_->source_y * NativeTerrain_ROW_WORDS) +
            (blit_->source_x >> 2));
  if(raw_ > 0x4590U)
    raw_ -= 0x3abcU;
  dry_rows = (wet ? 0U : ((((top + (s32)rows) - 1) < state_->water_y) ?
                          rows : (u32)(state_->water_y - top)));
  if((dry_rows == 0U) || (dry_rows == rows))
    {
      wet_word = ((dry_rows == 0U) ? 0x88880000U : 0U);
      if(rows == 32U)
        native_terrain_column_armv3(state_->shadow + raw_,
                                    state_->high + raw_,
                                    packed,
                                    wet_word);
      else
        native_terrain_column_span_armv3(state_->shadow + raw_,
                                         state_->high + raw_,
                                         packed,
                                         wet_word,
                                         rows);
    }
  else
    {
      native_terrain_column_span_armv3(state_->shadow + raw_,
                                       state_->high + raw_,
                                       packed,
                                       0U,
                                       dry_rows);
      raw_ += (dry_rows * NIBBLE_STRIDE_WORDS);
      packed += (dry_rows * NativeTerrain_ROW_WORDS);
      native_terrain_column_span_armv3(state_->shadow + raw_,
                                       state_->high + raw_,
                                       packed,
                                       0x88880000U,
                                       (rows - dry_rows));
    }
  _nibble_prof_inc(g_CLASS_FASTLEAF);
  return 1;
}


// The leaf writes only complete word-aligned pairs; low three control bits
// are the positive pair count, and the remaining bits are the HIGH wet mask.
extern void native_terrain_pair_armv3(u16 *low_, u16 *high_, const u32 *packed_, u32 control_);
extern void native_terrain_pair_xor_armv3(u16 *low_, u16 *high_, const u32 *packed_, u32 control_);

static
int
_nibble_try_terrain_row_pairs(NativeNibble *state_, const u32 *packed_,
                               u32 raw_, u32 quads_, u32 coverage_, u32 wet_, int xor_)
{
  u32 head = (raw_ & 1U);
  u32 word;

  // The admitted crop has 1..8 quads. Prove every source lane is written
  // before using full stores (also makes an underpaint row unobservable).
  // Two or more complete pairs amortize the leaf call.
  if((quads_ < (4U + head)) || ((~coverage_ << ((8U - quads_) * 4U)) != 0U))
    return 0;
  // Raw words are 0x0ad4..0x7c58. Reject the entire seam cell, and normalize
  // once elsewhere. The even replica stride preserves alignment and parity.
  if(raw_ > 0x4590U)
    raw_ -= 0x3abcU;
  else if((raw_ + quads_) > 0x4591U)
    return 0;
  if(head != 0U)
    {
      word = *packed_++;
      _nibble_write_terrain_word(state_, raw_++, (word & 0xffffU),
                                  (xor_ ? ((word >> 16) ^ wet_) : ((word >> 16) | wet_)),
                                  0xffffU, 1U);
      quads_--;
    }
  if(xor_)
    native_terrain_pair_xor_armv3(state_->shadow + raw_, state_->high + raw_, packed_,
                                  ((wet_ << 16) | wet_ | (quads_ >> 1)));
  else
    native_terrain_pair_armv3(state_->shadow + raw_, state_->high + raw_, packed_,
                              ((wet_ << 16) | wet_ | (quads_ >> 1)));
  if((quads_ & 1U) != 0U)
    {
      // In particular, raw 4590 (third replica BB08) must remain scalar.
      quads_--;
      word = packed_[quads_];
      _nibble_write_terrain_word(state_, raw_ + quads_, (word & 0xffffU),
                                  (xor_ ? ((word >> 16) ^ wet_) : ((word >> 16) | wet_)),
                                  0xffffU, 1U);
    }
  return 1;
}
#endif

int
native_nibble_terrain_strip_source_disjoint(const NativeNibble *state_,
                                            const void *source_, unsigned long bytes_)
{
  return ((source_ != NULL) && (bytes_ != 0UL) &&
          _nibble_literal_source_is_disjoint(state_, source_, bytes_));
}


static
u32
_nibble_terrain_packed_base(u32 index_)
{
  return (((index_ & 15U) | ((index_ >> 4) << 16)) * 0x1111U);
}


// A backed column owns all four lanes. Read only its coverage byte and
// compose the full word without the generic strip's per-quad dispatch.
static
void
_nibble_stamp_backed_column(NativeNibble            *state_,
                            const NativeTerrainTile *tile_,
                            const NativeNibbleBlit   *blit_,
                            u32                       raw_,
                            u32                       base_,
                            const u8                 *base_rows_)
{
  const u8 *coverage = tile_->coverage;
  const u32 *source = tile_->words;
  u32 lane_shift = (blit_->source_x & 4U);
  s32 world_y = (state_->camera_y + blit_->y);
  s32 wet_boundary = (s16)state_->water_y;
  u32 y;

  if(coverage != NULL)
    coverage += ((blit_->source_y * NativeTerrain_ROW_MASK_BYTES) + (blit_->source_x >> 3));
  if(source != NULL)
    source += ((blit_->source_y * NativeTerrain_ROW_WORDS) + (blit_->source_x >> 2));

  // Interior reuse: the previous frame committed both planes per normalized
  // physical word. A pure horizontal camera shift (camera_x delta, whole
  // camera quads) maps the current word to the cached word at the same screen
  // row shifted by the camera-quad delta. Only a fully covered interior column
  // skips re-projection; partial columns fall through to the exact loop.
  if((state_->reuse_eligible == 0U) || (state_->reuse_words == NULL))
    _nibble_prof_inc(g_BF_INELIG);
  else if(state_->reuse_valid == 0U)
    _nibble_prof_inc(g_BF_INVALID);
  else if(state_->reuse_origin != state_->page_origin)
    _nibble_prof_inc(g_BF_ORIGIN);
  else if(state_->reuse_camera_y != state_->camera_y)
    _nibble_prof_inc(g_BF_CAMXY);
  else if(state_->reuse_water_y != state_->water_y)
    _nibble_prof_inc(g_BF_WATER);
  else if((source == NULL) || (coverage == NULL))
    _nibble_prof_inc(g_BF_NOSRC);
  if((state_->reuse_eligible != 0U) && (state_->reuse_valid != 0U) &&
     (state_->reuse_camera_y == state_->camera_y) &&
     (state_->reuse_water_y == state_->water_y) &&
     (state_->reuse_words != NULL) && (source != NULL) && (coverage != NULL))
    {
      s32 camera_delta = (state_->reuse_camera_x - state_->camera_x);
      s32 page_drift = (s32)state_->page_origin - (s32)state_->reuse_origin;
      s32 normalized_base = (s32)raw_;
      s32 cached_base;
      u32 shift_quads;
      u32 full = 0xffffffffU;
      u32 n;

      // The VGA ring is circular with period 0x3abc; reduce the raw page-origin
      // difference to the shortest signed distance so a wrap reads as the small
      // scroll it actually is.
      while(page_drift > 0x1dce)
        page_drift -= 0x3abc;
      while(page_drift < -0x1dce)
        page_drift += 0x3abc;

      if(normalized_base > 0x4590)
        normalized_base -= 0x3abc;
      shift_quads = (u32)(camera_delta >> 2);
      // The VGA ring advances one physical word per camera quarter-pixel of
      // horizontal scroll, so the commit-time page_origin drifted by the
      // camera's own scroll. Require the drift to be exactly that horizontal
      // scroll (no half-toggle / vertical wrap) and fold it out of the index;
      // any other drift falls through to the exact loop.
      cached_base = normalized_base + (s32)shift_quads - page_drift;
      if(((camera_delta & 3) != 0) || (page_drift > 0x1dce) || (page_drift < -0x1dce) ||
         (cached_base < 0) || (cached_base > 0x4590))
        _nibble_prof_inc(g_BF_DELTA);
      if(((camera_delta & 3) == 0) && (page_drift <= 0x1dce) && (page_drift >= -0x1dce) &&
         (cached_base >= 0) && (cached_base <= 0x4590))
        {
          for(n = 0; n < blit_->rows; n++)
            {
              u32 byte = coverage[n * NativeTerrain_ROW_MASK_BYTES];

              full &= g_NIBBLE_TERRAIN_MASKS[(byte >> lane_shift) & 15U];
            }
          if(full != 0xffffU)
            _nibble_prof_inc(g_BF_PARTIAL);
          {
              for(y = 0; y < blit_->rows; y++, raw_ += NIBBLE_STRIDE_WORDS)
                {
                  s32 cached_s = (s32)raw_ + (s32)shift_quads - page_drift;
                  u32 cached;
                  u32 low_word;
                  u32 high_word;
                  u32 page;

                  // Normalize into the single-replica word plane [0, 0x4590];
                  // the drift-compensated index can leave that range by more
                  // than one replica stride on tall columns, so reduce fully.
                  while(cached_s > 0x4590)
                    cached_s -= 0x3abc;
                  while(cached_s < 0)
                    cached_s += 0x3abc;
                  cached = (u32)cached_s;
                  low_word = state_->reuse_words[cached];
                  high_word = state_->reuse_high[cached];
                  for(page = 0; page < 3U; page++, cached += 0x3abcU)
                    {
                      state_->shadow[cached] = (u16)low_word;
                      state_->high[cached] = (u16)high_word;
                    }
                }
              _nibble_prof_inc(g_CLASS_BACKED_HIT);
              return;
          }
        }
    }
  _nibble_prof_inc(g_CLASS_BACKED_FALL);

  for(y = 0; y < blit_->rows; ++y, ++world_y, raw_ += NIBBLE_STRIDE_WORDS)
    {
      u32 mask = (source == NULL) ? 0U : 0xffffU;
      u32 fill = (base_rows_ == NULL) ? base_ : _nibble_terrain_packed_base(base_rows_[y]);
      u32 wet = ((s16)world_y >= wet_boundary) ? 0x8888U : 0U;
      u32 word;

      if(coverage != NULL)
        mask = g_NIBBLE_TERRAIN_MASKS[(coverage[y * NativeTerrain_ROW_MASK_BYTES] >> lane_shift) & 15U];
      word = (mask != 0U) ? NativeTerrain_WORD(source + (y * NativeTerrain_ROW_WORDS)) : 0U;

      word |= (fill & ~(mask | (mask << 16)));
      _nibble_write_terrain_word(state_, raw_, (word & 0xffffU), ((word >> 16) ^ wet), 0xffffU, 1U);
    }
}


// A generic column whose crop is the full physical width (one camera column,
// four quads) can read its fully composited words straight from the reuse
// cache under the same drift-compensated index as the backed column. The
// cached word already carries the water transform and underpaint, so a hit
// skips the per-row water re-evaluation and the per-quad mask dispatch. Any
// partial crop, water/origin/camera change, or unclean drift falls through.
static
int
_nibble_try_terrain_column_reuse(NativeNibble            *state_,
                                 const NativeNibbleBlit   *blit_,
                                 u32                       address_)
{
  s32 camera_delta;
  s32 page_drift;
  s32 normalized_base;
  s32 cached_base;
  s32 cached_s;
  u32 shift_quads;
  u32 y;
  u32 raw_;
  u32 page;

  if((state_->reuse_eligible == 0U) || (state_->reuse_valid == 0U) ||
     (state_->reuse_words == NULL) || (state_->reuse_high == NULL))
    return 0;
  if((state_->reuse_camera_y != state_->camera_y) ||
     (state_->reuse_water_y != state_->water_y) ||
     (state_->reuse_origin != state_->page_origin))
    return 0;
  if((blit_->width != 4U) || (blit_->repeat_x != 1U))
    return 0;

  camera_delta = (state_->reuse_camera_x - state_->camera_x);
  page_drift = (s32)state_->page_origin - (s32)state_->reuse_origin;
  while(page_drift > 0x1dce)
    page_drift -= 0x3abc;
  while(page_drift < -0x1dce)
    page_drift += 0x3abc;
  normalized_base = (s32)address_;
  if(normalized_base > 0x4590)
    normalized_base -= 0x3abc;
  shift_quads = (u32)(camera_delta >> 2);
  cached_base = normalized_base + (s32)shift_quads - page_drift;
  if(((camera_delta & 3) != 0) || (page_drift > 0x1dce) || (page_drift < -0x1dce) ||
     (cached_base < 0) || (cached_base > 0x4590))
    return 0;

  raw_ = address_;
  for(y = 0; y < blit_->rows; y++, raw_ += NIBBLE_STRIDE_WORDS)
    {
      cached_s = (s32)raw_ + (s32)shift_quads - page_drift;
      while(cached_s > 0x4590)
        cached_s -= 0x3abc;
      while(cached_s < 0)
        cached_s += 0x3abc;
      for(page = 0; page < 3U; page++, cached_s += 0x3abc)
        {
          state_->shadow[cached_s] = state_->reuse_words[(u32)cached_s];
          state_->high[cached_s] = state_->reuse_high[(u32)cached_s];
        }
    }
  _nibble_prof_inc(g_CLASS_GENERIC);
  return 1;
}


void
native_nibble_stamp_terrain_strip_tile(NativeNibble *state_, const NativeTerrainTile *tile_,
                                       const NativeNibbleBlit *blit_, u32 base_,
                                       const u8 *base_rows_)
{
  const u32 *packed;
  u32 address;
  u32 first;
  u32 quads;
  u32 base;
  u32 fill;
  u32 y;
  u32 n;
  u32 coverage;
  u32 wet;
  u32 word;
  u32 mask;
  u32 capture;
  int column;
  int initial;
  int backed;

  column = (state_->terrain == NativeNibbleTerrain_COLUMN);
  initial = (state_->terrain == NativeNibbleTerrain_INITIAL);
  assert(column ? (blit_->width == 4U) :
         ((state_->terrain == NativeNibbleTerrain_ROW) || initial));
  assert(column || (blit_->rows == 1U) ||
         (initial ? ((blit_->y >= 0) && (blit_->y < NIBBLE_VIEW_ROWS) &&
                     (blit_->rows <= 2U) &&
                     (blit_->rows <= (u32)(NIBBLE_VIEW_ROWS - blit_->y))) :
          ((blit_->y == NIBBLE_VIEW_ROWS - 1) &&
           ((u32)state_->page_origin + (blit_->rows - 1U) * NIBBLE_STRIDE_WORDS <= 0x4590U))));
  assert((blit_->repeat_x == 1U) && (blit_->material == 0U));
  assert(((blit_->source_x & 3U) == 0U) && (((u32)blit_->x & 3U) == 0U));
  assert((blit_->width != 0U) && ((blit_->width & 3U) == 0U) &&
         ((blit_->source_x + blit_->width) <= 32U));
  assert((blit_->rows != 0U) && ((blit_->source_y + blit_->rows) <= 32U));
  assert(base_ <= NativeNibbleTerrain_NO_BASE);
  if(base_ != NativeNibbleTerrain_NO_BASE)
    base_rows_ = NULL;
  backed = ((base_ != NativeNibbleTerrain_NO_BASE) || (base_rows_ != NULL));
  if((tile_->words == NULL) && !backed)
    return;
  address = ((u32)state_->page_origin + ((u32)blit_->y * NIBBLE_STRIDE_WORDS) +
             ((u32)blit_->x >> 2));
#if !defined(NATIVE_TERRAIN_SWAP_WORDS)
  if(column && _nibble_try_terrain_column(state_, blit_, address, tile_))
    return;
#endif

  first = (blit_->source_x >> 2);
  quads = (blit_->width >> 2);
  base = (base_ == NativeNibbleTerrain_NO_BASE) ? 0U : _nibble_terrain_packed_base(base_);
  if(column && backed)
    {
      _nibble_stamp_backed_column(state_, tile_, blit_, address, base, base_rows_);
      return;
    }
  if(column && !backed && _nibble_try_terrain_column_reuse(state_, blit_, address))
    return;

  // For a downward batch, y advances both the accepted camera origin
  // (one stride) and world Y (one scanline). Do not clip at view row 167.
  for(y = 0; y < blit_->rows; y++, address += NIBBLE_STRIDE_WORDS)
    {
      u32 row = (blit_->source_y + y);

      packed = (tile_->words != NULL) ? (tile_->words + row * NativeTerrain_ROW_WORDS + first) : NULL;
      coverage = (_nibble_terrain_coverage(tile_, row) >> (first * 4U));
      wet = _nibble_terrain_index(state_, 0, blit_->y + (s32)y) ? 0x8888U : 0U;
#if !defined(NATIVE_TERRAIN_SWAP_WORDS)
      if(!column && (packed != NULL) &&
         _nibble_try_terrain_row_pairs(state_, packed, address, quads, coverage, wet, initial))
        {
          _nibble_prof_inc(g_CLASS_ROWPAIRS);
          continue;
        }
#endif
      fill = (base_rows_ == NULL) ? base : _nibble_terrain_packed_base(base_rows_[y]);
      _nibble_prof_inc(g_CLASS_GENERIC);
      // A generic column is one quad (width 4 == 1 word) per row, so its
      // single composited word is cacheable for the next frame's hit.
      capture = (column && (quads == 1U) && (first == 0U)) ? 1U : 0U;
      for(n = 0; n < quads; n++, coverage >>= 4)
        {
          mask = g_NIBBLE_TERRAIN_MASKS[coverage & 15U];
          if((mask == 0U) && !backed)
            continue;
          word = (mask == 0U) ? 0U : NativeTerrain_WORD(packed + n);
          if(backed)
            {
              word |= (fill & ~(mask | (mask << 16)));
              mask = 0xffffU;
            }
          // Underpaint and covered art share the same water transform.
          _nibble_write_terrain_word(state_, address + n, (word & 0xffffU),
                                      (column || initial) ? ((word >> 16) ^ (wet & mask)) :
                                                            ((word >> 16) | (wet & mask)), mask, capture);
        }
    }
}


static
int
_nibble_terrain_source_is_valid(const NativeNibble *state_, const NativeTerrainTile *tile_)
{
  if(tile_->words == NULL)
    return (tile_->coverage == NULL);
  return ((((unsigned long)tile_->words & 3UL) == 0UL) &&
          _nibble_literal_source_is_disjoint(state_, tile_->words, NativeTerrain_WORD_BYTES) &&
          ((tile_->coverage == NULL) ||
           _nibble_literal_source_is_disjoint(state_, tile_->coverage, NativeTerrain_MASK_BYTES)));
}


NativeNibbleStatus
native_nibble_stamp_terrain_tile(NativeNibble *state_, const NativeTerrainTile *tile_,
                                 const NativeNibbleBlit *blit_)
{
  const u32 *packed;
  u32 first;
  u32 end;
  u32 x;
  u32 after;
  u32 quad;
  u32 coverage;
  u32 lanes;
  u32 word;
  u32 mask;
  u32 index;
  u32 shift;
  u32 source_y;
  u32 wet;
  s32 phase;
  s32 left;
  s32 right;
  s32 x_start;
  s32 top;
  s32 bottom;
  int aligned;

  if(!_nibble_is_ready(state_))
    return NativeNibbleStatus_STATE;
  if((tile_ == NULL) || (blit_ == NULL) ||
     (blit_->source_x > 32U) || (blit_->width > (32U - blit_->source_x)) ||
     (blit_->source_y > 32U) || (blit_->rows > (32U - blit_->source_y)) ||
     (blit_->repeat_x == 0U) || (blit_->repeat_x > 336U) ||
     (blit_->x < -65535) || (blit_->x > 65535) ||
     (blit_->y < -65535) || (blit_->y > 65535) ||
     ((blit_->material > 15U) && (blit_->material != NativeNibbleMaterial_HURT)))
    return NativeNibbleStatus_ARG;
  if((blit_->width == 0U) || (blit_->rows == 0U))
    return NativeNibbleStatus_OK;
  if(!_nibble_terrain_source_is_valid(state_, tile_))
    return NativeNibbleStatus_ARG;
  if(tile_->words == NULL)
    return NativeNibbleStatus_OK;

  top = blit_->y;
  bottom = (top + (s32)blit_->rows);
  if(top < 0)
    top = 0;
  if(bottom > NIBBLE_VIEW_ROWS)
    bottom = NIBBLE_VIEW_ROWS;
  if(top >= bottom)
    return NativeNibbleStatus_OK;
  phase = (s32)state_->phase;
  left = (blit_->x + phase);
  right = (left + (s32)(blit_->width * blit_->repeat_x));
  if((left >= (s32)state_->clip_width) || (right <= 0))
    return NativeNibbleStatus_OK;
  // Discard only completely clipped repeated samples. The scalar edge path
  // still clips a partially visible sample at exactly the existing boundary.
  first = blit_->source_x;
  end = (first + blit_->width);
  if(left < 0)
    first += (blit_->repeat_x == 1U) ? (u32)-left : ((u32)-left / blit_->repeat_x);
  if(right > (s32)state_->clip_width)
    {
      u32 clipped = (u32)(right - (s32)state_->clip_width);

      end -= (blit_->repeat_x == 1U) ? clipped : (clipped / blit_->repeat_x);
    }
  x_start = (blit_->x + (s32)((first - blit_->source_x) * blit_->repeat_x));
  aligned = ((blit_->repeat_x == 1U) && (blit_->material == 0U) &&
             (((u32)(x_start + phase - (s32)first) & 3U) == 0U));
  source_y = (blit_->source_y + (u32)(top - blit_->y));
  for(; top < bottom; top++, source_y++)
    {
      if(state_->history_only && !_nibble_has_history_row(state_, top))
        continue;
      packed = (tile_->words + source_y * NativeTerrain_ROW_WORDS);
      coverage = (_nibble_terrain_coverage(tile_, source_y) >> ((first >> 2) * 4U));
      wet = (aligned && _nibble_terrain_index(state_, 0, top)) ? 0x8888U : 0U;
      left = x_start;
      for(x = first; x < end; coverage >>= 4)
        {
          quad = (x >> 2);
          after = ((quad + 1U) * 4U);
          if(after > end)
            after = end;
          lanes = (coverage & 15U);
          if(lanes == 0U)
            {
              left += (s32)((after - x) * blit_->repeat_x);
              x = after;
              continue;
            }
          word = NativeTerrain_WORD(packed + quad);
          if(aligned && ((after - x) == 4U))
            {
              // Same u16 raw address, replication and history mask as four
              // scalar stamps, preserving BB08 even on the inclusive seam.
              u16 address = (u16)((u32)state_->page_origin + (u32)top * NIBBLE_STRIDE_WORDS +
                                  ((u32)(left + phase) >> 2));
              u32 high = (word >> 16);

              mask = g_NIBBLE_TERRAIN_MASKS[lanes];
              high = (state_->terrain == NativeNibbleTerrain_ROW) ? (high | wet) : (high ^ wet);
              _nibble_merge_word(state_, address, (word & 0xffffU), high, mask);
              left += 4;
              x = after;
              continue;
            }
          for(; x < after; x++, left += (s32)blit_->repeat_x)
            {
              if((lanes & (1U << (x & 3U))) == 0U)
                continue;
              shift = ((x & 3U) * 4U);
              index = blit_->material;
              if(index == 0U)
                index = (((word >> shift) & 15U) | ((word >> (shift + 12U)) & 0xf0U));
              else if(index == NativeNibbleMaterial_HURT)
                index = (32U | ((word >> shift) & 15U));
              if(blit_->repeat_x == 1U)
                _nibble_stamp_pixel(state_, left, top, index);
              else
                _nibble_fill_row(state_, left, (left + (s32)blit_->repeat_x), top, index);
            }
        }
    }
  return NativeNibbleStatus_OK;
}


static
int
_nibble_rect_has_history(const NativeNibble *state_,
                          s32 first_, s32 last_, s32 top_, s32 bottom_)
{
  u32 first = (u16)((u32)state_->page_origin +
                    ((u32)top_ * NIBBLE_STRIDE_WORDS) + ((u32)first_ >> 2));
  u32 end = (first + ((u32)(bottom_ - top_ - 1) * NIBBLE_STRIDE_WORDS) +
             (((u32)(last_ - 1) >> 2) - ((u32)first_ >> 2)) + 1U);

  // A bounding interval may over-report row-stride holes, never miss a write.
  if(((first < 0x4590U) && (end > 0x41A0U)) ||
     ((first < 0x804CU) && (end > 0x7C5CU)) ||
     ((first < 0xBB08U) && (end > 0xB718U)))
    return 1;
  if(end > 65536U)
    {
      end -= 65536U;
      return ((end > 0x41A0U) || (end > 0x7C5CU) || (end > 0xB718U));
    }
  return 0;
}


NativeNibbleStatus
native_nibble_fill(NativeNibble *state_, const NativeNibbleRect *rect_)
{
  s32 x;
  s32 y;
  s32 left;
  s32 right;
  s32 top;
  s32 bottom;
  int packed_safe;

  if(!_nibble_is_ready(state_))
    return NativeNibbleStatus_STATE;
  if((rect_ == NULL) || (rect_->width < 0) || (rect_->height < 0) ||
     (rect_->width > 65535) || (rect_->height > 65535) || (rect_->index > 255U) ||
     (rect_->x < -65535) || (rect_->x > 65535) ||
     (rect_->y < -65535) || (rect_->y > 65535))
    return NativeNibbleStatus_ARG;
  left = (rect_->x < -(s32)state_->phase) ? -(s32)state_->phase : rect_->x;
  top = (rect_->y < 0) ? 0 : rect_->y;
  right = (rect_->x + rect_->width);
  bottom = (rect_->y + rect_->height);
  if(right > ((s32)state_->clip_width - (s32)state_->phase))
    right = ((s32)state_->clip_width - (s32)state_->phase);
  if(bottom > NIBBLE_VIEW_ROWS)
    bottom = NIBBLE_VIEW_ROWS;
  if((left >= right) || (top >= bottom) ||
     (state_->history_only &&
      !_nibble_rect_has_history(state_, (left + (s32)state_->phase),
                                (right + (s32)state_->phase), top, bottom)))
    return NativeNibbleStatus_OK;
  packed_safe = _nibble_source_is_disjoint(state_, rect_, sizeof(*rect_));
  for(y = top; y < bottom; y++)
    {
      if(packed_safe)
        _nibble_fill_row(state_, left, right, y, rect_->index);
      else if(!state_->history_only || _nibble_has_history_row(state_, y))
        {
          for(x = left; x < right; x++)
            _nibble_stamp_pixel(state_, x, y, rect_->index);
        }
    }

  return NativeNibbleStatus_OK;
}


NativeNibbleStatus
native_nibble_stamp_pixels(NativeNibble *state_, const NativeNibblePixels *pixels_)
{
  u32 first_row;
  u32 last_row;
  u32 row;
  u32 required;
  s32 first_pixel;
  s32 last_pixel;

  if(!_nibble_is_ready(state_))
    return NativeNibbleStatus_STATE;
  if((pixels_ == NULL) || (pixels_->pixels == NULL) ||
     (pixels_->width == 0) || (pixels_->width > 2048U) ||
     (pixels_->height == 0) || (pixels_->height > 1024U) ||
     (pixels_->stride < pixels_->width) || (pixels_->stride > 65535U) ||
     (pixels_->source_y > pixels_->height) ||
     (pixels_->draw_height > (pixels_->height - pixels_->source_y)) ||
     (pixels_->repeat_x == 0) || (pixels_->repeat_x > 336U) ||
     (pixels_->x < -65535) || (pixels_->x > 65535) ||
     (pixels_->y < -65535) || (pixels_->y > 65535))
    return NativeNibbleStatus_ARG;
  required = (((pixels_->height - 1U) * pixels_->stride) + pixels_->width);
  if(required > pixels_->bytes)
    return NativeNibbleStatus_FORMAT;
  first_row = (pixels_->y < 0) ? (u32)-pixels_->y : 0U;
  last_row = pixels_->draw_height;
  if(((s32)last_row + pixels_->y) > NIBBLE_VIEW_ROWS)
    last_row = (pixels_->y >= NIBBLE_VIEW_ROWS) ? 0U :
               (u32)(NIBBLE_VIEW_ROWS - pixels_->y);
  if(first_row >= last_row)
    return NativeNibbleStatus_OK;
  first_pixel = (pixels_->x + (s32)state_->phase);
  last_pixel = (first_pixel + (s32)(pixels_->width * pixels_->repeat_x));
  if(first_pixel < 0)
    first_pixel = 0;
  if(last_pixel > (s32)state_->clip_width)
    last_pixel = (s32)state_->clip_width;
  if((first_pixel >= last_pixel) ||
     (state_->history_only &&
      !_nibble_rect_has_history(state_, first_pixel, last_pixel,
                                (pixels_->y + (s32)first_row),
                                (pixels_->y + (s32)last_row))))
    return NativeNibbleStatus_OK;
  for(row = first_row; row < last_row; row++)
    _nibble_stamp_pixels_row(state_,
                             pixels_,
                             (pixels_->source_y + row),
                             (pixels_->y + (s32)row));
  return NativeNibbleStatus_OK;
}




NativeNibbleStatus
native_nibble_render(NativeNibble *state_, CCB **out_, const NativeNibbleEffect *effect_)
{
  NibbleEffectClip clip;
  s32 row;

  if(out_ == NULL)
    return NativeNibbleStatus_ARG;
  *out_ = NULL;
  if(!_nibble_is_ready(state_) || (state_->palette == NULL))
    return NativeNibbleStatus_STATE;
  if(state_->history_only)
    return NativeNibbleStatus_STATE;
  if((effect_ == NULL) || (effect_->world_x_quads < -32768) ||
     (effect_->world_x_quads > 32767) || (effect_->queue_y < -32768) ||
     (effect_->queue_y > 32767))
    return NativeNibbleStatus_ARG;
  if(!_nibble_clip_effect(state_, &clip, effect_))
    return NativeNibbleStatus_OK;
  for(row = 0; row < clip.height; row++)
    _nibble_reflect_row(state_, &clip, row);
  _nibble_map_cel(state_, &clip);
  *out_ = &state_->cel;
  return NativeNibbleStatus_OK;
}




static
int
_nibble_has_storage(const NativeNibble *state_)
{
  return ((state_ != NULL) && (state_->shadow != NULL) && (state_->scratch != NULL));
}


static
int
_nibble_is_ready(const NativeNibble *state_)
{
  return (_nibble_has_storage(state_) && state_->seeded && state_->begun);
}


static
void
_nibble_stamp_pixel(NativeNibble *state_, s32 x_, s32 y_, u32 index_)
{
  s32 pixel = (x_ + (s32)state_->phase);
  u16 address;
  u32 shift;
  u32 mask;

  assert(state_->seeded && state_->begun);
  if((pixel < 0) || ((u32)pixel >= state_->clip_width) ||
     (y_ < 0) || (y_ >= NIBBLE_VIEW_ROWS))
    return;
  address = (u16)(((s32)state_->page_origin + (NIBBLE_STRIDE_WORDS * y_)) + (pixel >> 2));
  index_ = _nibble_terrain_index(state_, index_, y_);
  shift = (((u32)pixel & 3U) * 4U);
  mask = ((u32)NIBBLE_PLANE_MASK << shift);
  _nibble_merge_word(state_, address,
                      ((index_ & NIBBLE_PLANE_MASK) << shift),
                      (((index_ >> 4) & NIBBLE_PLANE_MASK) << shift), mask);
}




static
void
_nibble_fill_row(NativeNibble *state_, s32 first_, s32 last_, s32 y_, u32 index_)
{
  _nibble_fill_row_words(state_, first_, last_, y_, index_, 0);
}


// Only the admitted packet caller can bypass physical/history merging.
// Shared clipping and masked fragments retain the generic fill's write order.
static
void
_nibble_fill_row_words(NativeNibble *state_,
                         s32           first_,
                         s32           last_,
                         s32           y_,
                         u32           index_,
                         int           direct_)
{
  s32 pixel = (first_ + (s32)state_->phase);
  s32 last = (last_ + (s32)state_->phase);
  u32 row_address = ((u32)state_->page_origin + ((u32)y_ * NIBBLE_STRIDE_WORDS));
  u32 word;
  u32 high;
  u32 address;
  u32 count;
  u32 shift;
  u32 mask;

  index_ = _nibble_terrain_index(state_, index_, y_);
  word = ((index_ & NIBBLE_PLANE_MASK) * 0x1111U);
  high = (((index_ >> 4) & NIBBLE_PLANE_MASK) * 0x1111U);

  if(pixel < 0)
    pixel = 0;
  if(last > (s32)state_->clip_width)
    last = (s32)state_->clip_width;
  if(pixel >= last)
    return;
  if(state_->history_only && !_nibble_has_gap_span(row_address, (u32)pixel, (u32)last))
    return;
  if(direct_)
    {
      address = (row_address + ((u32)pixel >> 2));
      shift = (((u32)pixel & 3U) * 4U);
      if(shift != 0U)
        {
          count = (NIBBLE_WORD_PIXELS - ((u32)pixel & 3U));
          if(count > (u32)(last - pixel))
            count = (u32)(last - pixel);
          mask = ((0xFFFFU >> (16U - (count * 4U))) << shift);
          _nibble_merge_word(state_, (u16)address, word, high, mask);
          pixel += (s32)count;
          address++;
        }

      if(direct_ == 1)
        {
          while((last - pixel) >= NIBBLE_WORD_PIXELS)
            {
              state_->shadow[address] = (u16)word;
              state_->high[address] = (u16)high;
              pixel += NIBBLE_WORD_PIXELS;
              address++;
            }
        }
      else
        {
          while((last - pixel) >= NIBBLE_WORD_PIXELS)
            {
              if(!_nibble_store_replicated_word(state_, (u16)address, word, high))
                _nibble_merge_word(state_, (u16)address, word, high, 0xFFFFU);
              pixel += NIBBLE_WORD_PIXELS;
              address++;
            }
        }
    }

  while(pixel < last)
    {
      count = (NIBBLE_WORD_PIXELS - ((u32)pixel & 3U));
      if(count > (u32)(last - pixel))
        count = (u32)(last - pixel);
      shift = (((u32)pixel & 3U) * 4U);
      mask = ((0xFFFFU >> (16U - (count * 4U))) << shift);
      address = (u16)(row_address + ((u32)pixel >> 2));
      _nibble_merge_word(state_, (u16)address, word, high, mask);

      pixel += (s32)count;
    }
}


static
int
_nibble_has_gap_span(u32 row_address_, u32 first_, u32 last_)
{
  u32 first = (u16)(row_address_ + (first_ >> 2));
  u32 end = (first + (((last_ - 1U) >> 2) - (first_ >> 2)) + 1U);

  return (((first < 0x4590U) && (end > 0x41A0U)) ||
          ((first < 0x804CU) && (end > 0x7C5CU)) ||
          ((first < 0xBB08U) && (end > 0xB718U)));
}


static
int
_nibble_source_is_disjoint(const NativeNibble *state_, const void *source_, u32 bytes_)
{
  u32 destination = (u32)state_->shadow;
  u32 source = (u32)source_;
  u32 high = (u32)state_->high;
  int disjoint;

  if(source <= destination)
    disjoint = ((destination - source) >= bytes_);
  else
    disjoint = ((source - destination) >= (NativeNibble_SHADOW_WORDS * 2U));
  if(!disjoint || (state_->high == NULL))
    return disjoint;
  if(source <= high)
    return ((high - source) >= bytes_);
  return ((source - high) >= NativeNibble_HIGH_BYTES);
}


static
int
_nibble_clip_effect(const NativeNibble *state_,
                    NibbleEffectClip *clip_,
                    const NativeNibbleEffect *effect_)
{
  // Removing the nonnegative phase makes division exact even in C89; negative
  // presentation cameras must floor to their containing four-pixel word.
  s32 camera_word = ((state_->camera_x - (s32)state_->phase) / NIBBLE_WORD_PIXELS);
  s32 x = (effect_->world_x_quads - camera_word);
  s32 y = (effect_->queue_y - state_->camera_y);
  s32 right_test = (state_->phase == 0) ? 79 : 80;
  s32 right_end = (right_test + 1);

  if((y >= NIBBLE_VIEW_ROWS) || (x > right_test) ||
     ((x + NIBBLE_EFFECT_WORDS) <= 0) || ((y + NativeNibble_SCRATCH_HEIGHT) <= 0))
    return 0;
  clip_->x = x;
  clip_->y = y;
  clip_->width = NIBBLE_EFFECT_WORDS;
  clip_->height = NativeNibble_SCRATCH_HEIGHT;
  clip_->destination = (u16)(((s32)state_->page_origin + x) + (NIBBLE_STRIDE_WORDS * y));
  if(y < 0)
    {
      clip_->height += y;
      clip_->destination = (u16)((s32)state_->page_origin + x);
    }

  // Original y and x deliberately survive clipping for the subsequent tests.
  if((y + clip_->height) >= NIBBLE_VIEW_ROWS)
    clip_->height = (NIBBLE_VIEW_ROWS - y);
  if(x < 0)
    {
      clip_->width += x;
      clip_->destination = (u16)((s32)clip_->destination - x);
    }

  if((x + clip_->width) > right_test)
    clip_->width = (right_end - x);
  return 1;
}


static
void
_nibble_reflect_row(NativeNibble *state_, const NibbleEffectClip *clip_, s32 row_)
{
  const u16 *palette = (state_->palette + 32);
  u16 *pixels = (state_->scratch + (row_ * NativeNibble_SCRATCH_WIDTH));
  u16 destination = (u16)((s32)clip_->destination + (NIBBLE_STRIDE_WORDS * row_));
  u16 source = (u16)((s32)destination - ((NIBBLE_STRIDE_WORDS * 4) * row_));
  u32 word;
  s32 column;
  u32 plane;

  assert((clip_->width > 0) && (clip_->width <= NIBBLE_EFFECT_WORDS));
  for(column = 0; column < clip_->width; column++)
    {
      word = state_->shadow[(u16)(source + column)];
      state_->shadow[(u16)(destination + column)] = (u16)word;
      if((state_->high != NULL) &&
         ((u32)(u16)(destination + column) < NativeNibble_HIGH_WORDS))
        state_->high[(u16)(destination + column)] = 0x2222;
      for(plane = 0; plane < NIBBLE_WORD_PIXELS; plane++)
        {
          *pixels++ = palette[word & NIBBLE_PLANE_MASK];
          word >>= 4;
        }
    }
}


static
void
_nibble_map_cel(NativeNibble *state_, const NibbleEffectClip *clip_)
{
  CCB *cel = &state_->cel;
  s32 x = (clip_->x < 0) ? 0 : clip_->x;
  s32 y = (clip_->y < 0) ? 0 : clip_->y;

  assert((clip_->height > 0) && (clip_->height <= NativeNibble_SCRATCH_HEIGHT));
  cel->ccb_XPos = (((x * NIBBLE_WORD_PIXELS) - (s32)state_->phase) * NIBBLE_FIXED_ONE);
  cel->ccb_YPos = (y * NIBBLE_FIXED_ONE);
  cel->ccb_Width = (clip_->width * NIBBLE_WORD_PIXELS);
  cel->ccb_Height = clip_->height;
  cel->ccb_PRE0 = ((cel->ccb_PRE0 & ~PRE0_VCNT_MASK) |
                   ((u32)(clip_->height - PRE0_VCNT_PREFETCH) << PRE0_VCNT_SHIFT));
  cel->ccb_PRE1 = ((cel->ccb_PRE1 & ~PRE1_TLHPCNT_MASK) |
                   (u32)(cel->ccb_Width - PRE1_TLHPCNT_PREFETCH));
}


static
void
_nibble_stamp_pixels_row(NativeNibble *state_,
                          const NativeNibblePixels *pixels_,
                          u32 source_y_,
                          s32 destination_y_)
{
  const u8 *source = (pixels_->pixels + (source_y_ * pixels_->stride));
  s32 left = -(s32)state_->phase;
  s32 right = ((s32)state_->clip_width - (s32)state_->phase);
  s32 first = pixels_->x;
  s32 last;
  u32 column = 0;
  u32 value;

  if(state_->history_only && !_nibble_has_history_row(state_, destination_y_))
    return;
  if(first < left)
    {
      column = ((u32)(left - first) / pixels_->repeat_x);
      first += (s32)(column * pixels_->repeat_x);
    }

  while((column < pixels_->width) && (first < right))
    {
      last = (first + (s32)pixels_->repeat_x);
      value = source[column];
      if(last > right)
        last = right;
      if(first < left)
        first = left;
      if(value != 0x80U)
        _nibble_fill_row(state_, first, last, destination_y_, value);

      // Preserve the original repeat grid after clipping the first run.
      column++;
      first = (pixels_->x + (s32)(column * pixels_->repeat_x));
    }
}




static
int
_nibble_is_gap_word(u32 address_)
{
  return (((address_ >= 0x41A0U) && (address_ < 0x4590U)) ||
          ((address_ >= 0x7C5CU) && (address_ < 0x804CU)) ||
          ((address_ >= 0xB718U) && (address_ < 0xBB08U)));
}


static
int
_nibble_has_history_row(const NativeNibble *state_, s32 y_)
{
  u32 first;
  u32 end;

  if((y_ < 0) || (y_ >= NIBBLE_VIEW_ROWS))
    return 0;
  first = (u16)((s32)state_->page_origin + (NIBBLE_STRIDE_WORDS * y_));
  end = (first + (state_->clip_width >> 2));
  // A wrapping row can reach at most addresses 0..82 after wrap; none of
  // these fixed physical gap bands is near either end of the 64KiB planes.
  return (((first < 0x4590U) && (end > 0x41A0U)) ||
          ((first < 0x804CU) && (end > 0x7C5CU)) ||
          ((first < 0xBB08U) && (end > 0xB718U)));
}


// Applies one checked water mark after the caller proves readiness.
static
__inline
NativeNibbleStatus
_nibble_water_mark(NativeNibble *state_, u32 address_, int set_)
{
  if((address_ >= NativeNibble_HIGH_WORDS) || ((set_ != 0) && (set_ != 1)))
    return NativeNibbleStatus_ARG;
  if(set_)
    state_->high[address_] |= 0x8888U;
  else
    state_->high[address_] &= 0x7777U;
  return NativeNibbleStatus_OK;
}


NativeNibbleStatus
native_nibble_water_word(NativeNibble *state_, u32 address_, int set_)
{
  if(!_nibble_is_ready(state_) || (state_->high == NULL))
    return NativeNibbleStatus_STATE;
  return _nibble_water_mark(state_, address_, set_);
}


NativeNibbleStatus
native_nibble_index(const NativeNibble *state_, u32 address_, u32 plane_, u32 *index_)
{
  u32 shift;

  if(!_nibble_is_ready(state_) || (state_->high == NULL))
    return NativeNibbleStatus_STATE;
  if((index_ == NULL) || (address_ >= NativeNibble_HIGH_WORDS) || (plane_ >= 4U))
    return NativeNibbleStatus_ARG;
  shift = (plane_ * 4U);
  *index_ = (((state_->shadow[address_] >> shift) & 15U) |
             (((state_->high[address_] >> shift) & 15U) << 4));
  return NativeNibbleStatus_OK;
}


// Subtraction avoids wrapping an end pointer. unsigned long holds pointers on
// both the ARM32 target and the LP64 differential-test host.
static
int
_nibble_ranges_disjoint(const void *first_, unsigned long first_bytes_,
                              const void *second_, unsigned long second_bytes_)
{
  unsigned long first = (unsigned long)first_;
  unsigned long second = (unsigned long)second_;

  if(first <= second)
    return ((second - first) >= first_bytes_);
  return ((first - second) >= second_bytes_);
}


static
int
_nibble_patch_can_batch(const NativeNibble *state_, u32 bytes_)
{
  const void *destination = state_->patch;

  // Feedback through any writable input or state field requires the original
  // per-pixel reads, including its repeated readiness checks.
  return ((state_->phase <= 3U) && (destination != NULL) &&
          _nibble_ranges_disjoint(destination, bytes_, state_, sizeof(*state_)) &&
          _nibble_ranges_disjoint(destination, bytes_,
                                         state_->shadow, (NativeNibble_SHADOW_WORDS * 2U)) &&
          _nibble_ranges_disjoint(destination, bytes_,
                                         state_->high, NativeNibble_HIGH_BYTES) &&
          _nibble_ranges_disjoint(destination, bytes_, state_->palette, 512U));
}


// One checked history fetch serves four ordered u16 palette stores. The
// leading and trailing fragments never read a word outside the requested row.
static
NativeNibbleStatus
_nibble_patch_row(const NativeNibble *state_, u16 *destination_,
                   u16 address_, u32 plane_, u32 width_)
{
  const u16 *palette = state_->palette;
  u32 low;
  u32 high;
  u32 index;

  if(plane_ != 0U)
    {
      if(address_ >= NativeNibble_HIGH_WORDS)
        return NativeNibbleStatus_ARG;
      low = (state_->shadow[address_] >> (plane_ * 4U));
      high = (state_->high[address_] >> (plane_ * 4U));
      do
        {
          index = ((low & 15U) | ((high & 15U) << 4));
          *destination_++ = palette[index];
          low >>= 4;
          high >>= 4;
          width_--;
          plane_++;
        }
      while((plane_ < 4U) && (width_ != 0U));
      address_ = (u16)(address_ + 1U);
    }

  while(width_ >= 4U)
    {
      if(address_ >= NativeNibble_HIGH_WORDS)
        return NativeNibbleStatus_ARG;
      low = state_->shadow[address_];
      high = state_->high[address_];
      destination_[0] = palette[(low & 15U) | ((high & 15U) << 4)];
      destination_[1] = palette[((low >> 4) & 15U) | (high & 0xF0U)];
      destination_[2] = palette[((low >> 8) & 15U) | ((high >> 4) & 0xF0U)];
      destination_[3] = palette[(low >> 12) | ((high >> 8) & 0xF0U)];
      destination_ += 4;
      width_ -= 4U;
      address_ = (u16)(address_ + 1U);
    }

  if(width_ != 0U)
    {
      if(address_ >= NativeNibble_HIGH_WORDS)
        return NativeNibbleStatus_ARG;
      low = state_->shadow[address_];
      high = state_->high[address_];
      do
        {
          index = ((low & 15U) | ((high & 15U) << 4));
          *destination_++ = palette[index];
          low >>= 4;
          high >>= 4;
          width_--;
        }
      while(width_ != 0U);
    }

  return NativeNibbleStatus_OK;
}


// Inspect character representation of our own u32, never reinterpret u16
// palette/history objects. The SDK must fold or hoist this patch-boundary probe.
static
u32
_nibble_pair_first_shift(void)
{
  static const union NibbleByteOrder
    {
      u32 word;
      unsigned char bytes[4];
    } order =
    {
      1U
    };

  return ((order.bytes[0] == 0U) ? 16U : 0U);
}


static
void
_nibble_patch_color(u8 *destination_, u32 color_, u32 first_shift_)
{
  u32 byte_shift = (first_shift_ >> 1);

  destination_[0] = (u8)(color_ >> byte_shift);
  destination_[1] = (u8)(color_ >> (8U - byte_shift));
}


// One admitted physical quad supplies all four colors. Its aligned destination
// pairs are newly stored u32 objects in caller-admitted storage. Fragments use
// only character stores: no old-output RMW and no speculative next-word fetch.
// The two loops intentionally share geometry but not an inner alignment branch.
static
NativeNibbleStatus
_nibble_patch_wide_row(const NativeNibble *state_, u8 *destination_,
                         u16 address_, u32 plane_, u32 width_,
                         const u32 *colors32_, u32 first_shift_)
{
  u32 second_shift = (16U - first_shift_);
  u32 low;
  u32 high;
  u32 color0;
  u32 color1;
  u32 color2;
  u32 color3;

  if(plane_ != 0U)
    {
      if(address_ >= NativeNibble_HIGH_WORDS)
        return NativeNibbleStatus_ARG;
      low = (state_->shadow[address_] >> (plane_ * 4U));
      high = (state_->high[address_] >> (plane_ * 4U));
      do
        {
          color0 = colors32_[(low & 15U) | ((high & 15U) << 4)];
          _nibble_patch_color(destination_, color0, first_shift_);
          destination_ += 2;
          low >>= 4;
          high >>= 4;
          width_--;
          plane_++;
        }
      while((plane_ < 4U) && (width_ != 0U));
      address_ = (u16)(address_ + 1U);
    }

  if(((unsigned long)destination_ & 3UL) == 0UL)
    {
      while(width_ >= 4U)
        {
          if(address_ >= NativeNibble_HIGH_WORDS)
            return NativeNibbleStatus_ARG;
          low = state_->shadow[address_];
          high = state_->high[address_];
          color0 = colors32_[(low & 15U) | ((high & 15U) << 4)];
          color1 = colors32_[((low >> 4) & 15U) | (high & 0xF0U)];
          color2 = colors32_[((low >> 8) & 15U) | ((high >> 4) & 0xF0U)];
          color3 = colors32_[(low >> 12) | ((high >> 8) & 0xF0U)];
          ((u32 *)destination_)[0] = ((color0 << first_shift_) | (color1 << second_shift));
          ((u32 *)destination_)[1] = ((color2 << first_shift_) | (color3 << second_shift));
          destination_ += 8;
          width_ -= 4U;
          address_ = (u16)(address_ + 1U);
        }
    }
  else
    {
      while(width_ >= 4U)
        {
          if(address_ >= NativeNibble_HIGH_WORDS)
            return NativeNibbleStatus_ARG;
          low = state_->shadow[address_];
          high = state_->high[address_];
          color0 = colors32_[(low & 15U) | ((high & 15U) << 4)];
          color1 = colors32_[((low >> 4) & 15U) | (high & 0xF0U)];
          color2 = colors32_[((low >> 8) & 15U) | ((high >> 4) & 0xF0U)];
          color3 = colors32_[(low >> 12) | ((high >> 8) & 0xF0U)];
          _nibble_patch_color(destination_, color0, first_shift_);
          ((u32 *)(destination_ + 2))[0] = ((color1 << first_shift_) | (color2 << second_shift));
          _nibble_patch_color((destination_ + 6), color3, first_shift_);
          destination_ += 8;
          width_ -= 4U;
          address_ = (u16)(address_ + 1U);
        }
    }

  if(width_ != 0U)
    {
      if(address_ >= NativeNibble_HIGH_WORDS)
        return NativeNibbleStatus_ARG;
      low = state_->shadow[address_];
      high = state_->high[address_];
      do
        {
          color0 = colors32_[(low & 15U) | ((high & 15U) << 4)];
          _nibble_patch_color(destination_, color0, first_shift_);
          destination_ += 2;
          low >>= 4;
          high >>= 4;
          width_--;
        }
      while(width_ != 0U);
    }

  return NativeNibbleStatus_OK;
}


static
NativeNibbleStatus
_nibble_patch_core(NativeNibble *state_, CCB **out_,
                     s32 x_, s32 y_, u32 width_, u32 rows_, const u32 *colors32_)
{
  u16 *destination;
  u32 row;
  u32 column;
  u32 pixel;
  u32 index;
  u32 stride;
  u32 touched_bytes;
  int batch;
  int wide;
  u32 first_shift = 0;
  u16 address;
  CCB *cel;
  NativeNibbleStatus status;

  if(out_ == NULL)
    return NativeNibbleStatus_ARG;
  *out_ = NULL;
  if(!_nibble_is_ready(state_) || (state_->palette == NULL) || (state_->high == NULL))
    return NativeNibbleStatus_STATE;
  if((x_ < 0) || (x_ >= 320) || (y_ < 0) || (width_ == 0U) || (rows_ == 0U) ||
     (width_ > (320U - (u32)x_)) || ((u32)y_ + rows_ > NIBBLE_VIEW_ROWS))
    return NativeNibbleStatus_ARG;
  stride = ((width_ + 1U) & ~1U);
  if(stride < 4U)
    stride = 4U;
  if(rows_ > (NativeNibble_PATCH_BYTES / (stride * 2U)))
    return NativeNibbleStatus_ARG;
  destination = (u16 *)state_->patch;
  // Include completed-row padding and inter-row holes, but not untouched words
  // following the last row. The validated patch capacity bounds this product.
  touched_bytes = ((((rows_ - 1U) * stride) + width_ +
                     ((stride != width_) ? 1U : 0U)) * 2U);
  batch = _nibble_patch_can_batch(state_, touched_bytes);
  // Do not consume a supplied palette on the generic feedback path. Comparing
  // its range is not a claim about declared type; that is the caller contract.
  wide = ((colors32_ != NULL) && batch &&
          (((unsigned long)state_->patch & 3UL) == 0UL) &&
          _nibble_ranges_disjoint(state_->patch, touched_bytes, colors32_, 1024U));
  if(wide)
    first_shift = _nibble_pair_first_shift();
  for(row = 0; row < rows_; row++)
    {
      if(batch)
        {
          pixel = ((u32)x_ + state_->phase);
          address = (u16)((u32)state_->page_origin +
                          (((u32)y_ + row) * NIBBLE_STRIDE_WORDS) + (pixel >> 2));
          if(wide)
            status = _nibble_patch_wide_row(state_, (u8 *)destination, address,
                                             (pixel & 3U), width_, colors32_, first_shift);
          else
            status = _nibble_patch_row(state_, destination, address, (pixel & 3U), width_);
          if(status != NativeNibbleStatus_OK)
            return status;
        }
      else
        {
          for(column = 0; column < width_; column++)
            {
              pixel = ((u32)x_ + column + state_->phase);
              address = (u16)((u32)state_->page_origin +
                              (((u32)y_ + row) * NIBBLE_STRIDE_WORDS) + (pixel >> 2));
              status = native_nibble_index(state_, address, (pixel & 3U), &index);
              if(status != NativeNibbleStatus_OK)
                return status;
              destination[column] = state_->palette[index];
            }
        }

      if(stride != width_)
        {
          if(wide)
            {
              ((u8 *)destination)[width_ * 2U] = 0;
              ((u8 *)destination)[(width_ * 2U) + 1U] = 0;
            }
          else
            destination[width_] = 0;
        }
      destination += stride;
    }

  cel = &state_->patch_cel;
  cel->ccb_Width = (s32)width_;
  cel->ccb_Height = (s32)rows_;
  cel->ccb_XPos = (x_ * NIBBLE_FIXED_ONE);
  cel->ccb_YPos = (y_ * NIBBLE_FIXED_ONE);
  cel->ccb_PRE0 = ((rows_ - 1U) << PRE0_VCNT_SHIFT) | PRE0_LINEAR | PRE0_BPP_16;
  cel->ccb_PRE1 = ((stride / 2U - PRE1_WOFFSET_PREFETCH) << PRE1_WOFFSET10_SHIFT) |
                   PRE1_TLLSB_PDC0 | (width_ - PRE1_TLHPCNT_PREFETCH);
  *out_ = cel;
  return NativeNibbleStatus_OK;
}


NativeNibbleStatus
native_nibble_patch(NativeNibble *state_, CCB **out_,
                     s32 x_, s32 y_, u32 width_, u32 rows_)
{
  return _nibble_patch_core(state_, out_, x_, y_, width_, rows_, NULL);
}


NativeNibbleStatus
native_nibble_patch_wide(NativeNibble *state_, CCB **out_,
                          s32 x_, s32 y_, u32 width_, u32 rows_,
                          const u32 *colors32_)
{
  return _nibble_patch_core(state_, out_, x_, y_, width_, rows_, colors32_);
}


// The source ring is inclusive at BB08. A word there is real cached source,
// not padding; only the NEXT byte wraps by three native page strides.
static
NativeNibbleStatus
_nibble_restore_words(NativeNibble *state_, u16 source_, u16 destination_, u32 count_)
{
  u32 source = source_;
  u32 destination = destination_;
  u32 low;
  u32 high;

  while(count_ != 0U)
    {
      if(source > 0xBB08U)
        source = (u16)(source - 0xB034U);
      if((source >= NativeNibble_HIGH_WORDS) || (destination >= NativeNibble_HIGH_WORDS))
        return NativeNibbleStatus_FORMAT;
      low = state_->shadow[source];
      high = state_->high[source];
      if(!state_->history_only || _nibble_is_gap_word(destination))
        {
          state_->shadow[destination] = (u16)low;
          state_->high[destination] = (u16)high;
        }
      source = (u16)(source + 1U);
      destination = (u16)(destination + 1U);
      count_--;
    }
  return NativeNibbleStatus_OK;
}


NativeNibbleStatus
native_nibble_restore_modal(NativeNibble *state_, u16 background_, u16 selected_)
{
  u32 first;
  u32 second;
  NativeNibbleStatus status;

  if(!_nibble_is_ready(state_) || (state_->high == NULL) || state_->history_only)
    return NativeNibbleStatus_STATE;
  if((background_ < 0x0AD4U) || (background_ > 0x4590U) ||
     ((selected_ != background_) &&
      (selected_ != (u16)(background_ + 0x3ABCU))))
    return NativeNibbleStatus_ARG;
  first = (0x4590U - background_);
  second = (0x3ABCU - first);
  if(first != 0U)
    {
      status = _nibble_restore_words(state_, (u16)(background_ + 0x7578U),
                                      selected_, (first + 1U));
      if(status != NativeNibbleStatus_OK)
        return status;
    }
  if(second != 0U)
    return _nibble_restore_words(state_, 0x0AD5U,
                                  (u16)(selected_ + first + 1U), second);
  return NativeNibbleStatus_OK;
}

#if !defined(NATIVE_TERRAIN_SWAP_WORDS)
extern void native_restore_planar_armv3(u16 *low_destination_, const u16 *low_source_,
                                       u16 *high_destination_, const u16 *high_source_, u32 width_);
extern void native_restore_rect_armv3(u16       *low_destination_,
                                      const u16 *low_source_,
                                      u16       *high_destination_,
                                      const u16 *high_source_,
                                      u32        width_,
                                      u32        rows_);


// Admit all strided accesses before the first write. A source rectangle
// crossing BB08 or a u16 rollover stays on the ordered row path.
static
int
_nibble_restore_rect(NativeNibble *state_, u32 source_, u32 destination_,
                     u32 width_, u32 rows_)
{
  u32 extent = (((rows_ - 1U) * 84U) + width_);

  if((destination_ + extent) > NativeNibble_HIGH_WORDS)
    return 0;
  if(source_ > 0xbb08U)
    {
      if((source_ + extent) > 0x10000U)
        return 0;
      source_ -= 0xb034U;
    }
  else if((source_ + extent) > NativeNibble_HIGH_WORDS)
    return 0;
  if(((source_ + extent) > destination_) && ((destination_ + extent) > source_))
    return 0;

  native_restore_rect_armv3((state_->shadow + destination_), (state_->shadow + source_),
                            (state_->high + destination_), (state_->high + source_),
                            width_, rows_);
  return 1;
}
#endif


// Producer-owned dry R geometry never crosses one whole replica. Protected
// warm-entry words and the inclusive seam use the canonical copy even if the
// caller's normalized taint mask is empty.
static
int
_nibble_dry_restore_clean(const u32 *taint_, u32 first_, u32 last_)
{
  u32 first;
  u32 last;
  u32 next;
  u32 i;

  if((first_ <= 0x0ad4U) || (last_ >= (0x41a0U + 0x3abcU)))
    return 0;
  if(first_ <= 0x4590U)
    {
      if(last_ >= 0x41a0U)
        return 0;
    }
  else
    {
      first_ -= 0x3abcU;
      last_ -= 0x3abcU;
    }
  first = ((first_ - 0x0ad4U) >> 6);
  last = ((last_ - 0x0ad4U) >> 6);
  for(i = first; i <= last; i = next)
    {
      next = ((i | 31U) + 1U);
      if((taint_[i >> 5] & (~0U << (i & 31U)) &
          ((next <= last) ? ~0U : (~0U >> (31U - (last & 31U))))) != 0U)
        return 0;
    }
  return 1;
}


// The original queue admits rows 0..166 and left quads 0..80. Bound
// the offset before multiplying by ceil(2^22 / 84).
static
s32
_nibble_record_row(u16 origin_, u16 destination_)
{
  u32 diff = (u16)(destination_ - origin_);
  u32 row;

  if(diff >= (NIBBLE_VIEW_ROWS * NIBBLE_STRIDE_WORDS))
    return -1;
  row = ((diff * 49933U) >> 22);
  if((diff - (row * NIBBLE_STRIDE_WORDS)) > 80U)
    return -1;

  return (s32)row;
}


NativeNibbleStatus
native_nibble_restore_record(NativeNibble *state_, NativeNibbleRecordPage *page_,
                              u32 page_index_, u32 record_, s32 camera_y_)
{
  NativeNibbleRecord *record;
  NativeNibbleStatus status;
  s32 world_y;
  s32 height;
  s32 delta;
  s32 start_row;
  u16 background;
  u16 destination;
  u16 source;
  u32 row;
  u32 width;
  int batch;
#if !defined(NATIVE_TERRAIN_SWAP_WORDS)
  int word_aligned;
#endif

  if(!_nibble_is_ready(state_) || (state_->high == NULL))
    return NativeNibbleStatus_STATE;
  if((page_ == NULL) || (page_index_ > 1U) || (record_ >= page_->count) ||
     (page_->count > NativeNibble_RECORD_CAPACITY))
    return NativeNibbleStatus_ARG;
  record = (page_->records + record_);
  if((record->width & 0x80U) == 0U)
    return NativeNibbleStatus_OK;
  width = (record->width & 0x7fU);
  start_row = _nibble_record_row(page_->origin, record->destination);
  if((width > 82U) || (start_row < 0))
    return NativeNibbleStatus_FORMAT;
  world_y = (s16)(page_->camera_y + start_row);
  height = (record->height & NativeNibble_RECORD_HEIGHT_MASK);
  destination = record->destination;
  background = (u16)(destination - (page_index_ * 0x3abcU));
  if(world_y < camera_y_)
    {
      delta = (s16)(camera_y_ - world_y);
      height -= delta;
      background = (u16)(background + (delta * 84));
      destination = (u16)(destination + (delta * 84));
    }
  else if(world_y > (s16)(camera_y_ + 167))
    {
      record->width &= 0x7fU;
      return NativeNibbleStatus_OK;
    }
  else if((s16)(world_y + height) > (s16)(camera_y_ + 167))
    height = (s16)((camera_y_ + 167) - world_y);
  // Original top cropping does NOT fall through to the bottom-crop branch.
  if((height <= 0) || (width == 0U))
    {
      record->width &= 0x7fU;
      return NativeNibbleStatus_OK;
    }
  if((state_->dry_restore_taint != NULL) &&
     _nibble_dry_restore_clean(state_->dry_restore_taint, background,
                             background + ((u32)height - 1U) * 84U + (width - 1U)))
    return NativeNibbleStatus_OK;
  source = (u16)(background + 0x7578U);
  batch = (!state_->history_only &&
           _nibble_ranges_disjoint(state_->shadow, NativeNibble_SHADOW_WORDS * 2U,
                                    state_->high, NativeNibble_HIGH_BYTES) &&
           _nibble_literal_source_is_disjoint(state_, state_, sizeof(*state_)));
#if !defined(NATIVE_TERRAIN_SWAP_WORDS)
  word_aligned = (((unsigned long)state_->shadow | (unsigned long)state_->high) & 3UL) == 0UL;
  if(batch && word_aligned && (height > 1) &&
     _nibble_restore_rect(state_, source, destination, width, (u32)height))
    return NativeNibbleStatus_OK;
#endif
  for(row = 0; row < (u32)height; row++)
    {
      // Normalize only this row's first source; advance the original u16
      // base below. A crossing or bad destination keeps the scalar prefix.
      u32 first = source > 0xBB08U ? source - 0xB034U : source;
      if(batch && first + width <= NativeNibble_HIGH_WORDS &&
         destination + width <= NativeNibble_HIGH_WORDS &&
         (first + width <= destination || destination + width <= first))
        {
#if !defined(NATIVE_TERRAIN_SWAP_WORDS)
          // Record deltas, normalization and the row stride are even, so
          // every source and destination has the same halfword parity.
          if(word_aligned)
            native_restore_planar_armv3(state_->shadow + destination, state_->shadow + first,
                                       state_->high + destination, state_->high + first, width);
          else
            {
              memcpy(state_->shadow + destination, state_->shadow + first, width * 2U);
              memcpy(state_->high + destination, state_->high + first, width * 2U);
            }
#else
          memcpy(state_->shadow + destination, state_->shadow + first, width * 2U);
          memcpy(state_->high + destination, state_->high + first, width * 2U);
#endif
        }
      else
        {
          status = _nibble_restore_words(state_, source, destination, width);
          if(status != NativeNibbleStatus_OK)
            return status;
        }
      source = (u16)(source + 84U);
      destination = (u16)(destination + 84U);
    }
  return NativeNibbleStatus_OK;
}


#if !defined(NATIVE_TERRAIN_SWAP_WORDS)
#define NIBBLE_WATER_PAIR_MASK 0x88888888U

extern
void
native_water_span_armv3(u16 *high_, u32 words_, u32 keep_, u32 mark_);

extern
void
native_water_rect_armv3(u16 *high_, u32 width_, u32 height_);
#endif


NativeNibbleStatus
native_nibble_water_record(NativeNibble *state_, const NativeNibbleRecordPage *page_,
                            u32 record_, s32 water_y_, s32 camera_y_)
{
  const NativeNibbleRecord *record;
  NativeNibbleStatus status;
  s32 world_y;
  s32 height;
  s32 start_row;
  u16 base;
  u16 destination;
  u32 width;
  u32 row;
  u32 column;
  u32 rows;

  if(!_nibble_is_ready(state_) || (state_->high == NULL))
    return NativeNibbleStatus_STATE;
  if((page_ == NULL) || (record_ >= page_->count) ||
     (page_->count > NativeNibble_RECORD_CAPACITY))
    return NativeNibbleStatus_ARG;
  record = (page_->records + record_);
  if((record->width & 0x80U) == 0U)
    return NativeNibbleStatus_OK;
  width = (record->width & 0x7fU);
  start_row = _nibble_record_row(page_->origin, record->destination);
  if((width > 82U) || (start_row < 0))
    return NativeNibbleStatus_FORMAT;
  world_y = (s16)(page_->camera_y + start_row);
  height = (record->height & NativeNibble_RECORD_HEIGHT_MASK);
  if((width == 0U) || ((s16)(camera_y_ + 167) < world_y) ||
     ((s16)(world_y + height) < water_y_))
    return NativeNibbleStatus_OK;
  base = (u16)(record->destination - ((world_y - camera_y_) * 84));
  if((world_y < water_y_) && ((s16)(world_y + height) >= water_y_))
    {
      height = (s16)((world_y + height) - water_y_ - 1);
      world_y = (s16)(water_y_ + 1);
    }
  if(height <= 0)
    return NativeNibbleStatus_OK;
  destination = (u16)(base + ((world_y - camera_y_) * 84));
  width++;
  rows = (u32)(height + 3);
#if !defined(NATIVE_TERRAIN_SWAP_WORDS)
  // Geometry has been consumed. Publish complete rows only when all
  // addresses are valid and writes cannot change the live HIGH4 pointer.
  if((((destination + ((rows - 1U) * NIBBLE_STRIDE_WORDS)) + width) <= NativeNibble_HIGH_WORDS) &&
     _nibble_ranges_disjoint(state_->high, NativeNibble_HIGH_BYTES, state_, sizeof(*state_)))
    {
      native_water_rect_armv3(state_->high + destination, width, rows);
      return NativeNibbleStatus_OK;
    }
#endif

  // Readiness was checked above; each word keeps the public range check.
  for(row = 0; row < rows; row++)
    {
      for(column = 0; column < width; column++)
        {
          status = _nibble_water_mark(state_, (u16)(destination + column), 1);
          if(status != NativeNibbleStatus_OK)
            return status;
        }
      destination = (u16)(destination + 84U);
    }
  return NativeNibbleStatus_OK;
}


enum
  {
    NIBBLE_WATER_ROW_WORDS = 81,
    NIBBLE_WATER_PAGE_WORDS = 0x3abc,
    NIBBLE_WATER_SEAM = 0x4590,
    NIBBLE_WATER_RING_FIRST = 0x0ad4,
    NIBBLE_WATER_SIGNED_END = 0x8000
  };

#if !defined(NATIVE_TERRAIN_SWAP_WORDS)
static
void
_nibble_water_delta_span(u16 *high_, u32 first_, u32 count_, int set_)
{
  u32 third = ((first_ > NIBBLE_WATER_SEAM) ?
               (first_ - NIBBLE_WATER_PAGE_WORDS) :
               (first_ + (2U * NIBBLE_WATER_PAGE_WORDS)));
  u32 keep = (set_ ? ~0U : ~NIBBLE_WATER_PAIR_MASK);
  u32 mark = (set_ ? NIBBLE_WATER_PAIR_MASK : 0U);

  native_water_span_armv3((high_ + first_), count_, keep, mark);
  native_water_span_armv3((high_ + (first_ + NIBBLE_WATER_PAGE_WORDS)), count_, keep, mark);
  native_water_span_armv3((high_ + third), count_, keep, mark);
}


// In this raw interval all replicas are bounded and pairwise disjoint. The
// third starts at BB08 for 4590, then folds to 0AD5 for 4591. Outside this
// interval, or when writes could alias the live HIGH4 pointer, keep the
// scalar write order and its first-error prefix.
static
int
_nibble_water_delta_fast(NativeNibble *state_, u32 first_, int set_)
{
  u32 head = NIBBLE_WATER_ROW_WORDS;
  u32 end = (first_ + NIBBLE_WATER_ROW_WORDS);

  if((first_ < NIBBLE_WATER_RING_FIRST) || (end > NIBBLE_WATER_SIGNED_END) ||
     !_nibble_ranges_disjoint(state_->high, NativeNibble_HIGH_BYTES, state_, sizeof(*state_)))
    return 0;

  if((first_ <= NIBBLE_WATER_SEAM) && (end > (NIBBLE_WATER_SEAM + 1U)))
    head = ((NIBBLE_WATER_SEAM + 1U) - first_);
  _nibble_water_delta_span(state_->high, first_, head, set_);
  if(head != NIBBLE_WATER_ROW_WORDS)
    _nibble_water_delta_span(state_->high, (first_ + head), (NIBBLE_WATER_ROW_WORDS - head), set_);
  return 1;
}
#endif


// The caller has checked readiness and HIGH4 ownership.
static
NativeNibbleStatus
_nibble_water_delta_row(NativeNibble *state_, u16 address_, int set_)
{
  NativeNibbleStatus status;
  u16 address;
  u16 third;
  u32 column;

#if !defined(NATIVE_TERRAIN_SWAP_WORDS)
  if(_nibble_water_delta_fast(state_, address_, set_))
    return NativeNibbleStatus_OK;
#endif

  for(column = 0; column < NIBBLE_WATER_ROW_WORDS; column++)
    {
      address = (u16)(address_ + column);
      status = _nibble_water_mark(state_, address, set_);
      if(status != NativeNibbleStatus_OK)
        return status;
      status = _nibble_water_mark(state_, (u16)(address + NIBBLE_WATER_PAGE_WORDS), set_);
      if(status != NativeNibbleStatus_OK)
        return status;
      third = (((s16)address > NIBBLE_WATER_SEAM) ?
                 (u16)(address - NIBBLE_WATER_PAGE_WORDS) :
                 (u16)(address + (2U * NIBBLE_WATER_PAGE_WORDS)));
      status = _nibble_water_mark(state_, third, set_);
      if(status != NativeNibbleStatus_OK)
        return status;
    }
  return NativeNibbleStatus_OK;
}


NativeNibbleStatus
native_nibble_water_delta(NativeNibble *state_, u16 background_origin_,
                           s32 camera_y_, s32 previous_, s32 current_)
{
  NativeNibbleStatus status;
  s32 previous = (s16)previous_;
  s32 current = (s16)current_;
  u16 destination;

  if(!_nibble_is_ready(state_) || (state_->high == NULL))
    return NativeNibbleStatus_STATE;
  if((background_origin_ < 0x0ad4U) || (background_origin_ > 0x4590U))
    return NativeNibbleStatus_ARG;
  while(current < previous)
    {
      if((camera_y_ <= previous) && (previous <= (s16)(camera_y_ + 167)))
        {
          destination = (u16)(background_origin_ + ((previous - camera_y_) * 84));
          status = _nibble_water_delta_row(state_, destination, 1);
          if(status != NativeNibbleStatus_OK)
            return status;
        }
      previous = (s16)(previous - 1);
    }
  while(current > previous)
    {
      previous = (s16)(previous + 1);
      if((camera_y_ < previous) && (previous <= (s16)(camera_y_ + 167)))
        {
          destination = (u16)(background_origin_ + (((previous - 1) - camera_y_) * 84));
          status = _nibble_water_delta_row(state_, destination, 0);
          if(status != NativeNibbleStatus_OK)
            return status;
        }
    }
  return NativeNibbleStatus_OK;
}


NativeNibbleStatus
native_nibble_seed_cache(NativeNibble *state_, const IndexedCelMember *member_,
                          u32 *x_, u32 *y_, u32 *coverage_, u8 indices_[4])
{
  IndexedCelLayer layer;
  IndexedCelRow row;
  IndexedCelPacket packet;
  IndexedCelStatus status;
  u32 first = 0xffffffffU;
  u32 coverage = 0;
  u32 offset;
  u32 n;
  u32 y;
  u32 x;
  u32 column;
  u32 quarter;
  u32 plane;
  u32 low = 0;
  u32 high = 0;

  if(!_nibble_has_storage(state_) || !state_->seeded || (state_->high == NULL))
    return NativeNibbleStatus_STATE;
  if((member_ == NULL) || (member_->bytes == NULL) || (x_ == NULL) || (y_ == NULL) ||
     (coverage_ == NULL) || (indices_ == NULL) || ((member_->width & 3U) != 0U) ||
     ((member_->flags & IndexedCel_MEMBER_MASKED) == 0U))
    return NativeNibbleStatus_ARG;
  memset(indices_, 254, 4);
  for(n = 0; n < member_->layer_count; n++)
    {
      status = indexed_cel_layer(member_, &layer, n);
      if(status != IndexedCelStatus_OK)
        return NativeNibbleStatus_FORMAT;
      if(!_nibble_source_is_disjoint(state_, layer.pdat, layer.pdat_bytes))
        return NativeNibbleStatus_ARG;
      offset = 0;
      for(y = 0; y < member_->height; y++)
        {
          status = indexed_cel_row_init(&row, layer.pdat + offset,
                                         layer.pdat_bytes - offset, member_->width);
          if(status != IndexedCelStatus_OK)
            return NativeNibbleStatus_FORMAT;
          offset += row.row_bytes;
          while(row.column < row.width)
            {
              column = row.column;
              status = indexed_cel_packet_next(&row, &packet);
              if(status != IndexedCelStatus_OK)
                return NativeNibbleStatus_FORMAT;
              if((packet.kind == IndexedCel_PACKET_SKIP) || (packet.kind == IndexedCel_PACKET_EOL))
                continue;
              for(x = 0; x < packet.count; x++)
                {
                  quarter = ((y * member_->width + column + x) >> 2);
                  if(quarter > first)
                    continue;
                  if(quarter < first)
                    {
                      first = quarter;
                      coverage = 0;
                      memset(indices_, 254, 4);
                    }
                  plane = ((column + x) & 3U);
                  indices_[plane] =
                    (u8)((layer.group * 32U) + indexed_cel_packet_value(&packet, x));
                  coverage |= (1U << plane);
                }
            }
        }
    }
  if(first == 0xffffffffU)
    return NativeNibbleStatus_FORMAT;
  for(plane = 0; plane < 4U; plane++)
    {
      low |= ((u32)(indices_[plane] & 15U) << (plane * 4U));
      high |= ((u32)(indices_[plane] >> 4) << (plane * 4U));
    }
  state_->shadow[0xbb08] = (u16)low;
  state_->high[0xbb08] = (u16)high;
  *x_ = ((first * 4U) % member_->width);
  *y_ = ((first * 4U) / member_->width);
  *coverage_ = coverage;
  return NativeNibbleStatus_OK;
}


NativeNibbleStatus
native_nibble_terrain(NativeNibble *state_, u32 mode_, s32 previous_water_y_)
{
  if(!_nibble_is_ready(state_))
    return NativeNibbleStatus_STATE;
  if((mode_ > NativeNibbleTerrain_TILE_COMMAND) ||
     ((mode_ != NativeNibbleTerrain_NORMAL) &&
      ((state_->page_origin < 0x0ad4U) || (state_->page_origin > 0x4590U))))
    return NativeNibbleStatus_ARG;
  state_->terrain = mode_;
  state_->background = (mode_ != NativeNibbleTerrain_NORMAL);
  state_->water_y = (s16)previous_water_y_;
  return NativeNibbleStatus_OK;
}


static
u32
_nibble_terrain_index(const NativeNibble *state_, u32 index_, s32 row_)
{
  s32 world_y;
  int wet;

  if((state_->terrain == NativeNibbleTerrain_NORMAL) ||
     (state_->terrain == NativeNibbleTerrain_BACKGROUND))
    return index_;
  world_y = (s16)(state_->camera_y + row_);
  wet = (((state_->terrain == NativeNibbleTerrain_INITIAL) ||
           (state_->terrain == NativeNibbleTerrain_COLUMN)) ?
            (world_y >= state_->water_y) : (world_y > state_->water_y));
  if(!wet)
    return index_;
  return ((state_->terrain == NativeNibbleTerrain_ROW) ?
           (index_ | 128U) : (index_ ^ 128U));
}


static
void
_nibble_merge_word(NativeNibble *state_, u16 address_,
                    u32 low_, u32 high_, u32 mask_)
{
  u16 address = address_;
  u32 page;
  u32 pages = (state_->background ? 3U : 1U);
  u16 target;

  if(state_->background && ((s16)address > (s16)0x4590))
    address = (u16)(address - 0x3abcU);
  for(page = 0; page < pages; page++)
    {
      target = (u16)(address + (page * 0x3abcU));
      if(state_->history_only && !_nibble_is_gap_word(target))
        continue;
      if(mask_ == 0xFFFFU)
        {
          state_->shadow[target] = (u16)low_;
          // LOW may alias the state object: reload HIGH only after its store,
          // retaining the original pointer test and LOW-before-HIGH sequence.
          if((state_->high != NULL) && ((u32)target < NativeNibble_HIGH_WORDS))
            state_->high[target] = (u16)high_;
        }
      else
        {
          state_->shadow[target] =
            (u16)((state_->shadow[target] & ~mask_) | (low_ & mask_));
          if((state_->high != NULL) && ((u32)target < NativeNibble_HIGH_WORDS))
            state_->high[target] =
              (u16)((state_->high[target] & ~mask_) | (high_ & mask_));
        }
    }
}


static
void
_nibble_stamp_cache_repeat(NativeNibble *state_, s32 left_, s32 top_,
                            u32 column_, u32 count_, u32 repeat_, u32 index_)
{
  u32 first = state_->cache_x;
  u32 last = (first + 4U);
  u32 end = (column_ + count_);
  u32 pixel;
  u32 value;
  u32 shift;
  s32 x;

  assert((state_->cache_owner != NULL) && (state_->high != NULL));
  if(first < column_)
    first = column_;
  if(last > end)
    last = end;
  x = (left_ + (s32)((first - column_) * repeat_));
  _nibble_fill_row(state_, left_, x, top_, index_);
  for(pixel = first; pixel < last; pixel++)
    {
      value = index_;
      if((state_->cache_coverage & (1U << (pixel - state_->cache_x))) != 0U)
        {
          shift = ((pixel - state_->cache_x) * 4U);
          value = (((state_->shadow[0xbb08] >> shift) & 15U) |
                   (((state_->high[0xbb08] >> shift) & 15U) << 4));
        }

      _nibble_fill_row(state_, x, (x + (s32)repeat_), top_, value);
      x += (s32)repeat_;
    }

  _nibble_fill_row(state_, x, (left_ + (s32)(count_ * repeat_)), top_, index_);
}


NativeNibbleStatus
native_nibble_bind_cache_owner(NativeNibble *state_, const IndexedCelMember *member_)
{
  NativeNibbleStatus status;
  u8 indices[4];
  u32 coverage;
  u32 x;
  u32 y;

  if(!_nibble_has_storage(state_) || !state_->seeded || (state_->high == NULL) ||
     (state_->cache_owner != NULL))
    return NativeNibbleStatus_STATE;
  status = native_nibble_seed_cache(state_, member_, &x, &y, &coverage, indices);
  if(status != NativeNibbleStatus_OK)
    return status;
  state_->cache_owner = member_->bytes;
  state_->cache_x = x;
  state_->cache_y = y;
  state_->cache_coverage = coverage;
  return NativeNibbleStatus_OK;
}


// Keep the 04bc ordered word arithmetic: its clipped geometry is independent of
// coded member dimensions and of special painters such as the fixed 0811 raster.
static
NativeNibbleStatus
_nibble_clip_record(const NativeNibble *state_, NativeNibbleRecord *record_,
                      const NativeNibbleSubmission *submission_)
{
  s32 camera_word = ((state_->camera_x - (s32)state_->phase) / 4);
  s32 x = (s16)(submission_->world_x_quads - camera_word);
  s32 y = (s16)(submission_->world_y - state_->camera_y);
  s32 width = submission_->width_quads;
  s32 height = submission_->height;
  s32 right_test = ((state_->phase == 0U) ? 79 : 80);

  record_->destination = 0;
  record_->width = 0;
  record_->height = 0;
  if((submission_->mode == 0xfdU) || (submission_->mode == 0xfeU))
    return NativeNibbleStatus_OK;
  if(submission_->mode == 0xffU)
    {
      width = 8;
      height = 32;
    }
  else if((submission_->mode != 0U) &&
          ((submission_->source_class == 1U) || (submission_->source_class == 3U)))
    width++;

  if((y >= NIBBLE_VIEW_ROWS) || (x > right_test) ||
     ((s16)(x + width) < 0) || ((s16)(y + height) <= 0))
    return NativeNibbleStatus_OK;
  if(x < 0)
    {
      width += x;
      x = 0;
    }

  if(y < 0)
    {
      height += y;
      y = 0;
    }

  if((x + width) > right_test)
    width = ((right_test + 2) - x);
  if((y + height) >= NIBBLE_VIEW_ROWS)
    height = (NIBBLE_VIEW_ROWS - y);
  if((width <= 0) || (height <= 0))
    return NativeNibbleStatus_OK;
  // Bit7 belongs to persistent eligibility, never silently discard geometry.
  if((width > 82) || (height > NativeNibble_RECORD_HEIGHT_MASK))
    return NativeNibbleStatus_FORMAT;
  record_->destination = (u16)((state_->page_origin + (y * 84)) + x);
  record_->width = (u8)((u32)width | NativeNibble_RECORD_VALID);
  record_->height = (u8)height;
  if(((submission_->queue_flags & 0x80U) != 0U) ||
     (submission_->source_class == 3U) || (submission_->mode >= 0xfdU))
    record_->height |= NativeNibble_RECORD_SKIP_FOREGROUND;
  return NativeNibbleStatus_OK;
}


NativeNibbleStatus
native_nibble_publish_record(NativeNibble *state_, NativeNibbleRecordPage *page_,
                              const NativeNibbleSubmission *submission_)
{
  NativeNibbleRecord record;
  NativeNibbleStatus status;

  if(!_nibble_is_ready(state_))
    return NativeNibbleStatus_STATE;
  if((page_ == NULL) || (submission_ == NULL) ||
     (state_->page_origin < 0x0ad4U) || (state_->page_origin > 0x804cU))
    return NativeNibbleStatus_ARG;
  if(page_->count >= NativeNibble_RECORD_CAPACITY)
    return NativeNibbleStatus_CAPACITY;
  if((page_->count != 0U) &&
     ((page_->origin != state_->page_origin) || (page_->camera_y != state_->camera_y)))
    return NativeNibbleStatus_STATE;
  status = _nibble_clip_record(state_, &record, submission_);
  if(status != NativeNibbleStatus_OK)
    return status;
  assert(page_->count < NativeNibble_RECORD_CAPACITY);
  if(page_->count == 0U)
    {
      page_->origin = state_->page_origin;
      page_->camera_y = (s16)state_->camera_y;
    }

  page_->records[page_->count] = record;
  page_->count++;
  return NativeNibbleStatus_OK;
}


static
void
_nibble_foreground_pixel(NativeNibble *state_, u32 address_, u32 plane_,
                           u32 source_, NativeNibbleForegroundOp op_)
{
  u32 shift = (plane_ * 4U);
  u32 mask = (15U << shift);
  u32 index = source_;
  u32 destination;

  assert((address_ < NativeNibble_HIGH_WORDS) && (plane_ < 4U));
  if(op_ == NativeNibbleForegroundOp_DEST_AND8F)
    {
      state_->high[address_] &= (u16)~(7U << shift);
      return;
    }

  if((source_ == 127U) && (op_ != NativeNibbleForegroundOp_COPY_OPAQUE))
    return;
  if(op_ == NativeNibbleForegroundOp_ORB_DEST_GE127)
    {
      destination = (((state_->shadow[address_] >> shift) & 15U) |
                     (((state_->high[address_] >> shift) & 15U) << 4));
      if(destination < 127U)
        return;
    }

  if((op_ == NativeNibbleForegroundOp_HIGHBIT_GATE) && (source_ >= 128U))
    index = (128U | ((state_->shadow[address_] >> shift) & 15U));
  state_->shadow[address_] =
    (u16)((state_->shadow[address_] & ~mask) | ((index & 15U) << shift));
  state_->high[address_] =
    (u16)((state_->high[address_] & ~mask) | ((index >> 4) << shift));
}


static
void
_nibble_foreground_base(NativeNibble *state_, const NativeNibbleForeground *rect_)
{
  u32 row;
  u32 word;
  u32 plane;
  u32 address;

  for(row = 0; row < rect_->height; row++)
    {
      for(word = 0; word < rect_->width_quads; word++)
        {
          address = ((rect_->destination + (row * 84U)) + word);
          for(plane = 0; plane < 4U; plane++)
            _nibble_foreground_pixel(state_, address, plane, 127U, rect_->op);
        }
    }
}


static
NativeNibbleStatus
_nibble_foreground_layer(NativeNibble *state_, const IndexedCelMember *member_,
                           const IndexedCelLayer *layer_, const NativeNibbleForeground *rect_)
{
  IndexedCelRow row;
  IndexedCelPacket packet;
  IndexedCelStatus status;
  u32 offset = 0;
  u32 y;
  u32 x;
  u32 first;
  u32 end;
  u32 column;
  u32 index;
  u32 destination;

  for(y = 0; y < (u32)(rect_->source_y + rect_->height); y++)
    {
      status = indexed_cel_row_init(&row,
                                   (layer_->pdat + offset),
                                   (layer_->pdat_bytes - offset),
                                   member_->width);
      if(status != IndexedCelStatus_OK)
        return NativeNibbleStatus_FORMAT;
      offset += row.row_bytes;
      if(y < rect_->source_y)
        continue;
      destination = (rect_->destination + ((y - rect_->source_y) * 84U));
      while(row.column < row.width)
        {
          column = row.column;
          status = indexed_cel_packet_next(&row, &packet);
          if(status != IndexedCelStatus_OK)
            return NativeNibbleStatus_FORMAT;
          if((packet.kind == IndexedCel_PACKET_SKIP) || (packet.kind == IndexedCel_PACKET_EOL))
            continue;
          first = column;
          end = (column + packet.count);
          if(first < rect_->source_x)
            first = rect_->source_x;
          if(end > (u32)(rect_->source_x + (rect_->width_quads * 4U)))
            end = (rect_->source_x + (rect_->width_quads * 4U));
          for(x = first; x < end; x++)
            {
              index = ((layer_->group * 32U) +
                       indexed_cel_packet_value(&packet, (x - column)));
              _nibble_foreground_pixel(state_,
                                       (destination + ((x - rect_->source_x) >> 2)),
                                       ((x - rect_->source_x) & 3U),
                                       index,
                                       rect_->op);
            }
        }
    }

  return NativeNibbleStatus_OK;
}


static
NativeNibbleStatus
_nibble_foreground_destination(const NativeNibble *state_, const NativeNibbleForeground *rect_)
{
  if(!_nibble_is_ready(state_) || (state_->high == NULL) || state_->history_only)
    return NativeNibbleStatus_STATE;
  if((rect_ == NULL) || ((u32)rect_->op > NativeNibbleForegroundOp_ORB_DEST_GE127) ||
     (rect_->width_quads > 8U) || (rect_->height > 32U) ||
     ((rect_->source_x & 3U) != 0U) ||
     ((rect_->source_x + (rect_->width_quads * 4U)) > 32U) ||
     ((rect_->source_y + rect_->height) > 32U))
    return NativeNibbleStatus_ARG;
  // The last selected word may be BB08 itself. Do not wrap or replicate.
  if((rect_->width_quads != 0U) && (rect_->height != 0U) &&
     ((rect_->destination + (rect_->height - 1U) * NIBBLE_STRIDE_WORDS +
       rect_->width_quads) > NativeNibble_HIGH_WORDS))
    return NativeNibbleStatus_ARG;
  return NativeNibbleStatus_OK;
}


static
u32
_nibble_foreground_orb_lanes(u32 low_, u32 high_)
{
  u32 different = ((low_ ^ 0xffffU) | (high_ ^ 0x7777U));

  // Without bit 7, only the exact destination index 127 passes. Collapse
  // each nibble's difference to its low bit, then admit every wet nibble.
  different |= (different >> 2);
  different |= (different >> 1);
  return (((~different & 0x1111U) | ((high_ & 0x8888U) >> 3)) * 15U);
}


NativeNibbleStatus
native_nibble_foreground_member(NativeNibble *state_, const IndexedCelMember *member_,
                                 const NativeNibbleForeground *rect_)
{
  IndexedCelLayer layer;
  NativeNibbleStatus status;
  u32 n;

  status = _nibble_foreground_destination(state_, rect_);
  if(status != NativeNibbleStatus_OK)
    return status;
  if((rect_->width_quads == 0U) || (rect_->height == 0U))
    return NativeNibbleStatus_OK;
  if(rect_->op == NativeNibbleForegroundOp_DEST_AND8F)
    {
      _nibble_foreground_base(state_, rect_);
      return NativeNibbleStatus_OK;
    }

  if((member_ == NULL) || (member_->bytes == NULL) ||
     (member_->width != 32U) || (member_->height != 32U))
    return NativeNibbleStatus_ARG;
  if(rect_->op == NativeNibbleForegroundOp_COPY_OPAQUE)
    _nibble_foreground_base(state_, rect_);
  for(n = 0; n < member_->layer_count; n++)
    {
      if(indexed_cel_layer(member_, &layer, n) != IndexedCelStatus_OK)
        return NativeNibbleStatus_FORMAT;
      if(!_nibble_source_is_disjoint(state_, layer.pdat, layer.pdat_bytes))
        return NativeNibbleStatus_ARG;
      status = _nibble_foreground_layer(state_, member_, &layer, rect_);
      if(status != NativeNibbleStatus_OK)
        return status;
    }

  return NativeNibbleStatus_OK;
}


NativeNibbleStatus
native_nibble_foreground_terrain_tile(NativeNibble *state_, const NativeTerrainTile *tile_,
                                      const NativeNibbleForeground *rect_)
{
  const u32 *packed;
  u16 *low_plane;
  u16 *high_plane;
  u32 address;
  u32 source_y;
  u32 end_y;
  u32 source_quad;
  u32 quad;
  u32 coverage;
  u32 word;
  u32 low;
  u32 high;
  u32 mask;
  u32 low_mask;
  u32 gate;
  int opaque;
  int highbit;
  int orb;
  NativeNibbleStatus status;

  status = _nibble_foreground_destination(state_, rect_);
  if(status != NativeNibbleStatus_OK)
    return status;
  if((rect_->width_quads == 0U) || (rect_->height == 0U))
    return NativeNibbleStatus_OK;
  address = rect_->destination;
  if(rect_->op == NativeNibbleForegroundOp_DEST_AND8F)
    {
      for(source_y = 0; source_y < rect_->height; source_y++, address += NIBBLE_STRIDE_WORDS)
        {
          high_plane = (state_->high + address);
          for(quad = 0; quad < rect_->width_quads; quad++)
            high_plane[quad] &= 0x8888U;
        }
      return NativeNibbleStatus_OK;
    }
  if((tile_ == NULL) || !_nibble_terrain_source_is_valid(state_, tile_))
    return NativeNibbleStatus_ARG;

  opaque = (rect_->op == NativeNibbleForegroundOp_COPY_OPAQUE);
  if((tile_->words == NULL) && !opaque)
    return NativeNibbleStatus_OK;
  highbit = (rect_->op == NativeNibbleForegroundOp_HIGHBIT_GATE);
  orb = (rect_->op == NativeNibbleForegroundOp_ORB_DEST_GE127);
  source_y = rect_->source_y;
  end_y = (source_y + rect_->height);
  source_quad = (rect_->source_x >> 2);
  for(; source_y < end_y; source_y++, address += NIBBLE_STRIDE_WORDS)
    {
      packed = (tile_->words != NULL) ?
                (tile_->words + source_y * NativeTerrain_ROW_WORDS + source_quad) : NULL;
      coverage = (_nibble_terrain_coverage(tile_, source_y) >> (source_quad * 4U));
      low_plane = (state_->shadow + address);
      high_plane = (state_->high + address);
      for(quad = 0; quad < rect_->width_quads; quad++, coverage >>= 4)
        {
          mask = g_NIBBLE_TERRAIN_MASKS[coverage & 15U];
          if((mask == 0U) && !opaque)
            continue;
          word = (mask == 0U) ? 0U : NativeTerrain_WORD(packed + quad);
          low = (word & 0xffffU);
          high = (word >> 16);
          if(opaque)
            {
              // Uncovered lanes have zero packed bits; only those become 127.
              low_plane[quad] = (u16)(low | (0xffffU ^ mask));
              high_plane[quad] = (u16)(high | (0x7777U & ~mask));
              continue;
            }
          // The binder proved covered source values are never 127. The ORB
          // gate is instead on the complete *destination* before this copy.
          if(orb)
            {
              mask &= _nibble_foreground_orb_lanes(low_plane[quad], high_plane[quad]);
              if(mask == 0U)
                continue;
            }
          low_mask = mask;
          if(highbit)
            {
              gate = (((high & 0x8888U) >> 3) * 15U);
              low_mask &= ~gate;
              high = ((high & ~gate) | (gate & 0x8888U));
            }
          if(low_mask == 0xffffU)
            low_plane[quad] = (u16)low;
          else if(low_mask != 0U)
            low_plane[quad] = (u16)((low_plane[quad] & ~low_mask) | (low & low_mask));
          if(mask == 0xffffU)
            high_plane[quad] = (u16)high;
          else
            high_plane[quad] = (u16)((high_plane[quad] & ~mask) | (high & mask));
        }
    }
  return NativeNibbleStatus_OK;
}
