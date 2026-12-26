// Bounded 8-bit coded CEL cache for authored PTB1 terrain.
// All storage belongs to the caller; nothing here allocates or calls the SDK.

#include "native_tile8.h"

#include "assert.h"
#include "string.h"

enum
  {
    TILE8_HEADER_CCB = 0x43434220,   // 'CCB '
    TILE8_HEADER_PDAT = 0x50444154,  // 'PDAT'
    TILE8_CHUNK_CCB = 80,
    TILE8_QUARTET_LANES = 4,
    TILE8_LANE_BITS = 4,
    TILE8_LANE_MASK = ((1U << TILE8_LANE_BITS) - 1U),
    TILE8_DECODE_BAD = (1U << NativeTile8_GROUPS),
    TILE8_HINT_WORD_SHIFT = 10,
    TILE8_HINT_MASK_SHIFT = 7,
    TILE8_HINT_MASK = ((1U << (TILE8_HINT_WORD_SHIFT - TILE8_HINT_MASK_SHIFT)) - 1U),
    TILE8_PACKET_SHIFT = 6,
    TILE8_PACKET_COUNT = (1 << TILE8_PACKET_SHIFT),
    TILE8_PACKET_COUNT_MASK = (TILE8_PACKET_COUNT - 1),
    TILE8_PACKET_EOL = 0,
    TILE8_PACKET_LITERAL = 1,
    TILE8_PACKET_SKIP = 2,
    TILE8_PACKET_REPEAT = 3,
    TILE8_PLAN_COUNT = (TILE8_PACKET_COUNT / 2U),
    TILE8_PLAN_COUNT_MASK = (TILE8_PLAN_COUNT - 1U),
    TILE8_PLAN_HEADER_SCORE = (8 * TILE8_PLAN_COUNT),
    TILE8_PLAN_VALUE_SCORE = (6 * TILE8_PLAN_COUNT),
    TILE8_PLAN_SINGLE_SCORE = (TILE8_PLAN_HEADER_SCORE + TILE8_PLAN_VALUE_SCORE),
    TILE8_PLAN_LITERAL_STEP = (TILE8_PLAN_VALUE_SCORE - 1U),
    TILE8_PLAN_ORIGIN = ((NativeTile8_WIDTH + 1U) * TILE8_PLAN_SINGLE_SCORE),
    // The high tag is outside the ARM wire parser's legal width.
    TILE8_DIRECTORY_MASK = NativeTile8_DIRECTORY_MASK,
    TILE8_DIRECTORY_SHIFT = NativeTile8_DIRECTORY_SHIFT,
    TILE8_DIRECTORY_GROUP_SHIFT = NativeTile8_DIRECTORY_GROUP_SHIFT,
    TILE8_DIRECTORY_TAG = (1U << 30),
    TILE8_PRE0 = (((NativeTile8_HEIGHT - 1U) << 6) | NativeTile8_PRE0_BPP8),
    TILE8_PRE1 = ((((NativeTile8_WIDTH / 4U) - 2U) << 16) |
                 NativeTile8_PRE1_TLLSB_PDC0 | (NativeTile8_WIDTH - 1U))
  };

typedef char Tile8PlanWidth[(NativeTile8_WIDTH <= (u32)TILE8_PLAN_COUNT) ? 1 : -1];
typedef char Tile8HintSlot[(NativeTile8_SLOTS <= NativeTile8_NO_SLOT) ? 1 : -1];
typedef char Tile8DirectoryRange[((sizeof(u32) == 4U) &&
                                  (NativeTile8_SLOT_BYTES <=
                                   ((TILE8_DIRECTORY_MASK + 1U) * 4U))) ? 1 : -1];

// Decoded indices use the otherwise illegal index 127 for uncovered lanes;
// _groups holds only the groups of covered indices in each row.
typedef struct Tile8Raster
  {
    u8 _indices[NativeTile8_HEIGHT][NativeTile8_WIDTH];
    u8 _groups[NativeTile8_HEIGHT];
    u32 _mask;
    int _opaque;
  } Tile8Raster;

static const u8 g_TILE8_OPAQUE_COVERAGE[NativeTerrain_ROW_MASK_BYTES] =
  {
    0xffU,
    0xffU,
    0xffU,
    0xffU
  };

#define TILE8_STAMP_REBASE 0x80000000U

static
u32
_tile8_get16(const u8 *bytes_)
{
  return ((((u32)bytes_[0]) << 8) | bytes_[1]);
}


static
u32
_tile8_get32(const u8 *bytes_)
{
  return ((_tile8_get16(bytes_) << 16) | _tile8_get16(bytes_ + 2));
}


static
void
_tile8_put16(u8 *bytes_, u32 value_)
{
  bytes_[0] = (u8)(value_ >> 8);
  bytes_[1] = (u8)value_;
}


static
void
_tile8_put32(u8 *bytes_, u32 value_)
{
  _tile8_put16(bytes_, (value_ >> 16) & 0xffffU);
  _tile8_put16(bytes_ + 2, value_ & 0xffffU);
}


static
int
_tile8_overlap(const void *left_, u32 left_bytes_, const void *right_,
               u32 right_bytes_)
{
  u32 left = (u32)left_;
  u32 right = (u32)right_;

  if(left <= right)
    return ((right - left) < left_bytes_);
  return ((left - right) < right_bytes_);
}


static
int
_tile8_ready(const NativeTile8 *cache_)
{
  return ((cache_ != NULL) && (cache_->storage != NULL) &&
          (cache_->bytes >= (u32)NativeTile8_STORAGE_BYTES));
}


static
int
_tile8_key_ok(const NativeTile8Key *key_)
{
  if((key_ == NULL) || (key_->generation == 0U))
    return 0;
  if(key_->kind == NativeTile8_KEY_SOURCE)
    return (key_->identity < (u32)NativeTile8_SOURCE_NONE);
  if(key_->kind == NativeTile8_KEY_RASTER)
    return (key_->identity != 0U);
  return 0;
}


// A stored lane can never be key 127, and an uncovered lane must store zero.
// Covered zero is an ordinary color and contributes to the group mask.
static
u32
_tile8_decode_row(const u32 *words_,
                  const u8  *coverage_,
                  u8        *indices_,
                  int        hazard_)
{
  u32 groups = 0U;
  u32 covered = 0U;
  u32 x;

  for(x = 0U; x < NativeTile8_WIDTH; x += TILE8_QUARTET_LANES)
    {
      u32 word = NativeTerrain_WORD(words_);
      u32 lane;

      // One coverage byte supplies two successive quartets.
      if((x & TILE8_QUARTET_LANES) == 0U)
        {
          covered = *coverage_;
          coverage_++;
        }

      for(lane = 0U; lane < TILE8_QUARTET_LANES; lane++)
        {
          u32 index = ((word & TILE8_LANE_MASK) |
                       ((word >> (16U - TILE8_LANE_BITS)) &
                        (TILE8_LANE_MASK << TILE8_LANE_BITS)));

          if((covered & 1U) != 0U)
            {
              if(index == NativeTile8_HOLE)
                return TILE8_DECODE_BAD;
            }
          else
            {
              if(index != 0U)
                return TILE8_DECODE_BAD;
              index = (hazard_ ? (NativeTile8_VALUES - 1U) : NativeTile8_HOLE);
            }
          if(index != NativeTile8_HOLE)
            groups |= (1U << (index / NativeTile8_VALUES));

          indices_[lane] = (u8)index;
          word >>= TILE8_LANE_BITS;
          covered >>= 1;
        }

      indices_ += TILE8_QUARTET_LANES;
      words_++;
    }

  return groups;
}


static
NativeTile8Status
_tile8_decode(const NativeTerrainTile *tile_, Tile8Raster *raster_, int hazard_)
{
  const u32 *words;
  const u8 *coverage;
  u32 mask = 0U;
  u32 y;

  if(tile_ == NULL)
    {
      raster_->_mask = 0U;
      return NativeTile8Status_OK;
    }

  if((tile_->words == NULL) || (((u32)tile_->words & 3U) != 0U))
    return NativeTile8Status_FORMAT;

  words = tile_->words;
  coverage = tile_->coverage;
  raster_->_opaque = (hazard_ || (coverage == NULL));
  for(y = 0U; y < NativeTile8_HEIGHT; y++)
    {
      u32 groups = _tile8_decode_row(words,
                                   ((coverage == NULL) ? g_TILE8_OPAQUE_COVERAGE : coverage),
                                   raster_->_indices[y], hazard_);

      if(groups == TILE8_DECODE_BAD)
        return NativeTile8Status_FORMAT;
      raster_->_groups[y] = (u8)groups;
      mask |= groups;
      words += NativeTile8_ROW_WORDS;
      if(coverage != NULL)
        coverage += NativeTerrain_ROW_MASK_BYTES;
    }

  raster_->_mask = mask;
  return NativeTile8Status_OK;
}


static
void
_tile8_values(const u8 *indices_, u32 base_, u32 range_, u8 *values_)
{
  u32 x;

  for(x = 0U; x < NativeTile8_WIDTH; x++)
    {
      u32 local = (indices_[x] - base_);

      values_[x] = (u8)((local < range_) ? local : NativeTile8_TRANSPARENT);
    }
}


// Minimum-bit partition of a nonempty span bounded by covered pixels. Use the
// fixture's coded6 cost model (literal 8+6n, repeat 14) even though the output
// carries 8-bit values. Ties prefer fewer bits, then more pixels, then the
// lower packet type.
//
// Maximize origin - bits * 32 + count - 1. The count fits in five score bits,
// so ARM can encode the literal extension in one SUB without changing the wire.
// The best literal either extends the best adjacent literal or starts anew.
// Skips and repeats have fixed costs: trimming a prefix of a suffix cannot
// make the suffix cost more, so the longest eligible run wins even on a tie.
static
void
_tile8_plan_span(const u8 *values_, u8 *packets_, u32 count_)
{
  u32 x = count_;
  u32 tail = TILE8_PLAN_ORIGIN;
  u32 literal = TILE8_PLAN_LITERAL_STEP;
  u32 repeat = 0U;
  u32 right = (u32)NativeTile8_TRANSPARENT;

  assert((count_ > 0U) && (count_ <= NativeTile8_WIDTH));
  assert((values_[0] != NativeTile8_TRANSPARENT) &&
         (values_[count_ - 1U] != NativeTile8_TRANSPARENT));

  do
    {
      u32 value;

      x--;
      value = values_[x];
      if(value == NativeTile8_TRANSPARENT)
        {
          u32 last = x;

          // The covered first pixel bounds the scan. No other packet can
          // enter this skip run, so only its first byte needs a plan entry.
          while(values_[x - 1U] == NativeTile8_TRANSPARENT)
            x--;

          packets_[x] = (u8)((TILE8_PACKET_SKIP << TILE8_PACKET_SHIFT) | (last - x));
          tail -= TILE8_PLAN_HEADER_SCORE;
          literal = TILE8_PLAN_LITERAL_STEP;
        }
      else
        {
          u32 one = (tail - TILE8_PLAN_SINGLE_SCORE);
          u32 kind = TILE8_PACKET_LITERAL;
          u32 score;

          // The reset value extends to zero, below every valid literal.
          literal -= TILE8_PLAN_LITERAL_STEP;
          if(literal < one)
            literal = one;
          repeat = (value == right) ? (repeat + 1U) : one;
          // A singleton repeat cannot beat the literal seeded by one.
          score = literal;
          if(repeat > score)
            {
              score = repeat;
              kind = TILE8_PACKET_REPEAT;
            }

          tail = (score & ~((u32)TILE8_PLAN_COUNT_MASK));
          packets_[x] = (u8)((kind << TILE8_PACKET_SHIFT) |
                            (score & TILE8_PLAN_COUNT_MASK));
        }

      right = value;
    }
  while(x != 0U);
}


// Strip trailing holes so they use EOL; leading holes need just one SKIP.
static
u32
_tile8_plan(const u8 *values_, u8 *packets_)
{
  u32 end = (u32)NativeTile8_WIDTH;
  u32 start = 0U;

  while((end > 0U) && (values_[end - 1U] == NativeTile8_TRANSPARENT))
    end--;

  if(end == 0U)
    return 0U;

  while(values_[start] == NativeTile8_TRANSPARENT)
    start++;

  if(start != 0U)
    packets_[0] = (u8)((TILE8_PACKET_SKIP << TILE8_PACKET_SHIFT) | (start - 1U));

  if(values_[start] == values_[(end - 1U)])
    {
      u32 first = values_[start];
      u32 x = (start + 1U);

      while((x < end) && (values_[x] == first))
        x++;

      if(x == end)
        {
          // A singleton ties REPEAT on cost, so keep the lower packet type.
          u32 count = (end - start);
          u32 kind = (count == 1U) ? TILE8_PACKET_LITERAL : TILE8_PACKET_REPEAT;

          packets_[start] = (u8)((kind << TILE8_PACKET_SHIFT) | (count - 1U));
          return end;
        }
    }

  _tile8_plan_span(values_ + start, packets_ + start, end - start);
  return end;
}


// Packet headers and values are all eight bits wide, so the stream stays byte
// aligned after the two-byte row offset. The buffer is NativeTile8_ROW_MAX
// bytes: two header bytes, at most 32 two-byte count-one packets, one EOL.
static
u32
_tile8_row(u8 *row_, const u8 *values_, const u8 *packets_, u32 end_)
{
  u32 x = 0U;
  u32 position = 2U;
  u32 row_bytes;
  u32 offset;

  while(x < end_)
    {
      u32 packet = packets_[x];
      u32 kind = (packet >> TILE8_PACKET_SHIFT);
      u32 count = ((packet & TILE8_PACKET_COUNT_MASK) + 1U);

      row_[position] = (u8)packet;
      position++;
      if(kind == TILE8_PACKET_LITERAL)
        {
          u32 pixel;

          for(pixel = 0U; pixel < count; pixel++)
            {
              row_[position] = values_[x + pixel];
              position++;
            }
        }
      else if(kind == TILE8_PACKET_REPEAT)
        {
          row_[position] = values_[x];
          position++;
        }

      x += count;
    }

  if(end_ < (u32)NativeTile8_WIDTH)
    {
      row_[position] = (u8)TILE8_PACKET_EOL;
      position++;
    }

  row_bytes = ((position < (u32)NativeTile8_ROW_MIN) ?
               (u32)NativeTile8_ROW_MIN : ((position + 3U) & ~3U));
  memset(row_ + position, 0, row_bytes - position);
  offset = (row_bytes >> 2) - 2U;
  row_[0] = (u8)(offset >> 8);
  row_[1] = (u8)offset;
  return row_bytes;
}


// Returns zero on capacity failure, after writing only complete rows.
static
u32
_tile8_emit_rows(const Tile8Raster *raster_, u32 group_, u8 *dest_, u32 capacity_)
{
  u32 bit = (1U << group_);
  u32 base = (group_ * NativeTile8_VALUES);
  // Exclude the hole code from the high end of its group.
  u32 range = (group_ == (NativeTile8_HOLE / NativeTile8_VALUES)) ?
              (NativeTile8_HOLE - base) : NativeTile8_VALUES;
  u32 total = 0U;
  u32 y;
  u8 values[NativeTile8_WIDTH];
  u8 packets[NativeTile8_WIDTH];
  u8 row[NativeTile8_ROW_MAX];

  for(y = 0U; y < NativeTile8_HEIGHT; y++)
    {
      u32 groups = raster_->_groups[y];
      u32 available = (capacity_ - total);
      u32 row_bytes = NativeTile8_ROW_MIN;

      if(available < NativeTile8_ROW_MIN)
        return 0U;
      if((groups & bit) == 0U)
        memset(dest_ + total, 0, NativeTile8_ROW_MIN);
      else
        {
          const u8 *selected = raster_->_indices[y];
          u8 *output = (available >= NativeTile8_ROW_MAX) ? (dest_ + total) : row;
          u32 end;

          // An opaque group-zero-only row is already in packet value space.
          if((groups != 1U) || !raster_->_opaque)
            {
              _tile8_values(selected, base, range, values);
              selected = values;
            }

          end = _tile8_plan(selected, packets);
          row_bytes = _tile8_row(output, selected, packets, end);
          if(row_bytes > available)
            return 0U;
          if(output == row)
            memcpy(dest_ + total, row, row_bytes);
        }

      total += row_bytes;
    }

  return total;
}


// Writes the fixed 32x32 layer header; the emitter fills the PDAT extent.
static
void
_tile8_payload_header(u8 *payload_)
{
  _tile8_put32(payload_ + 0, (u32)TILE8_HEADER_CCB);
  _tile8_put32(payload_ + 4, (u32)TILE8_CHUNK_CCB);
  _tile8_put32(payload_ + 8, 0U);
  _tile8_put32(payload_ + 12, (u32)NativeTile8_CCB_FLAGS);
  _tile8_put32(payload_ + 16, 0U);
  _tile8_put32(payload_ + 20, 0U);
  _tile8_put32(payload_ + 24, 0U);
  _tile8_put32(payload_ + 28, 0U);
  _tile8_put32(payload_ + 32, 0U);
  _tile8_put32(payload_ + 36, (u32)NativeTile8_CCB_HDX);
  _tile8_put32(payload_ + 40, 0U);
  _tile8_put32(payload_ + 44, 0U);
  _tile8_put32(payload_ + 48, (u32)NativeTile8_CCB_VDY);
  _tile8_put32(payload_ + 52, 0U);
  _tile8_put32(payload_ + 56, 0U);
  _tile8_put32(payload_ + 60, (u32)NativeTile8_CCB_PIXC);
  _tile8_put32(payload_ + 64, TILE8_PRE0);
  _tile8_put32(payload_ + 68, TILE8_PRE1);
  _tile8_put32(payload_ + 72, NativeTile8_WIDTH);
  _tile8_put32(payload_ + 76, NativeTile8_HEIGHT);
  _tile8_put32(payload_ + 80, (u32)TILE8_HEADER_PDAT);
  _tile8_put32(payload_ + 84, 0U);
}


static
NativeTile8Status
_tile8_emit(const Tile8Raster *raster_,
            u8                *dest_,
            u32                capacity_,
            u32               *size_,
            u32               *layers_,
            int                wire_)
{
  u32 mask = raster_->_mask;
  u32 layers = 0U;
  u32 group;
  u32 layer;
  u32 total;
  u32 offset;
  u32 size;
  u32 rows;
  u32 header = (wire_ ? NativeTile8_MEMBER_HEADER : sizeof(u32));

  if((dest_ == NULL) || (size_ == NULL) || (layers_ == NULL))
    return NativeTile8Status_ARG;

  if(mask == 0U)
    {
      if(capacity_ < header)
        return NativeTile8Status_CAPACITY;
      if(wire_)
        memset(dest_, 0, header);
      else
        *(u32 *)dest_ = TILE8_DIRECTORY_TAG;
      *size_ = header;
      *layers_ = 0U;
      return NativeTile8Status_OK;
    }

  for(group = 0U; group < (u32)NativeTile8_GROUPS; group++)
    {
      if(((mask >> group) & 1U) != 0U)
        layers++;
    }
  if(wire_)
    {
      total = (header + (layers * NativeTile8_LAYER_RECORD));
      if(total > capacity_)
        return NativeTile8Status_CAPACITY;
      _tile8_put16(dest_ + 0, (u32)NativeTile8_WIDTH);
      _tile8_put16(dest_ + 2, (u32)NativeTile8_HEIGHT);
      _tile8_put16(dest_ + 4, layers);
      _tile8_put16(dest_ + 6, 0U);
    }
  else
    {
      u32 wire_size = (NativeTile8_MEMBER_HEADER +
                       (layers * (NativeTile8_LAYER_RECORD + NativeTile8_PAYLOAD_HEADER)));

      // Preserve the same per-tile admission limit, even though a cache
      // member does not store the wire directory, CCBs or PDAT headers.
      if(wire_size > capacity_)
        return NativeTile8Status_CAPACITY;
      total = (layers * header);
      capacity_ -= (wire_size - total);
    }

  layer = 0U;
  for(group = 0U; group < (u32)NativeTile8_GROUPS; group++)
    {
      if(((mask >> group) & 1U) == 0U)
        continue;
      offset = total;
      if(wire_)
        {
          if((capacity_ - total) < (u32)NativeTile8_PAYLOAD_HEADER)
            return NativeTile8Status_CAPACITY;
          _tile8_payload_header(dest_ + total);
          total += (u32)NativeTile8_PAYLOAD_HEADER;
        }

      rows = _tile8_emit_rows(raster_, group, dest_ + total, capacity_ - total);
      if(rows == 0U)
        return NativeTile8Status_CAPACITY;
      total += rows;

      if(wire_)
        {
          u8 *record = (dest_ + header + (layer * NativeTile8_LAYER_RECORD));

          size = (total - offset);
          _tile8_put32(dest_ + offset + 84, size - (u32)NativeTile8_CCB_CHUNK);
          _tile8_put16(record, group);
          _tile8_put16(record + 2, 0U);
          _tile8_put32(record + 4, offset);
          _tile8_put32(record + 8, size);
        }
      else
        {
          ((u32 *)dest_)[layer] = (TILE8_DIRECTORY_TAG |
                                  (group << TILE8_DIRECTORY_GROUP_SHIFT) |
                                  ((rows >> 2) << TILE8_DIRECTORY_SHIFT) |
                                  (offset >> 2));
        }
      layer++;
    }

  *size_ = total;
  *layers_ = layers;
  return NativeTile8Status_OK;
}


NativeTile8Status
native_tile8_key_source(NativeTile8Key *key_, u32 source_, u32 generation_)
{
  if((key_ == NULL) || (generation_ == 0U) ||
     (source_ >= (u32)NativeTile8_SOURCE_NONE))
    return NativeTile8Status_ARG;
  key_->identity = source_;
  key_->generation = generation_;
  key_->kind = NativeTile8_KEY_SOURCE;
  key_->reserved[0] = 0U;
  key_->reserved[1] = 0U;
  key_->reserved[2] = 0U;
  return NativeTile8Status_OK;
}


NativeTile8Status
native_tile8_key_raster(NativeTile8Key *key_, const NativeTerrainTile *tile_,
                        u32 generation_)
{
  if((key_ == NULL) || (generation_ == 0U) || (tile_ == NULL) ||
     (tile_->words == NULL) || (((u32)tile_->words & 3U) != 0U))
    return NativeTile8Status_ARG;
  key_->identity = (u32)tile_->words;
  key_->generation = generation_;
  key_->kind = NativeTile8_KEY_RASTER;
  key_->reserved[0] = 0U;
  key_->reserved[1] = 0U;
  key_->reserved[2] = 0U;
  return NativeTile8Status_OK;
}


NativeTile8Status
native_tile8_key_select(NativeTile8Key *key_, u32 generation_, u32 source_,
                        const NativeTerrainTile *tile_)
{
  if(source_ > 0xffffU)
    return NativeTile8Status_ARG;
  if(source_ != (u32)NativeTile8_SOURCE_NONE)
    return native_tile8_key_source(key_, source_, generation_);
  return native_tile8_key_raster(key_, tile_, generation_);
}


NativeTile8Status
native_tile8_key_hazard(NativeTile8Key *key_)
{
  if(!_tile8_key_ok(key_) ||
     ((key_->generation & (u32)NativeTile8_HAZARD_GENERATION) != 0U))
    return NativeTile8Status_ARG;
  key_->generation |= (u32)NativeTile8_HAZARD_GENERATION;
  return NativeTile8Status_OK;
}


NativeTile8Status
native_tile8_bind(NativeTile8 *cache_, void *storage_, u32 bytes_)
{
  if((cache_ == NULL) || (storage_ == NULL))
    return NativeTile8Status_ARG;
  if((((u32)storage_) & 3U) != 0U)
    return NativeTile8Status_ARG;
  if(bytes_ < (u32)NativeTile8_STORAGE_BYTES)
    return NativeTile8Status_ARG;
  if(_tile8_overlap(storage_, bytes_, cache_, (u32)sizeof(*cache_)))
    return NativeTile8Status_ARG;

  memset(cache_, 0, sizeof(*cache_));
  cache_->storage = (u8 *)storage_;
  cache_->bytes = bytes_;
  cache_->stamp = 1U;
  return NativeTile8Status_OK;
}


NativeTile8Status
native_tile8_member(const void *member_, u32 bytes_, NativeTile8Cel *cel_)
{
  const u8 *member = (const u8 *)member_;
  const u8 *record;
  const u8 *payload;
  u32 width;
  u32 height;
  u32 layers;
  u32 flags;
  u32 previous;
  u32 previous_group;
  u32 pre0;
  u32 pre1;
  u32 expected0;
  u32 expected1;
  u32 words;
  u32 layer;
  u32 group;
  u32 offset;
  u32 size;

  if((member == NULL) || (cel_ == NULL))
    return NativeTile8Status_ARG;
  if(bytes_ < (u32)NativeTile8_MEMBER_HEADER)
    return NativeTile8Status_FORMAT;

  width = _tile8_get16(member + 0);
  height = _tile8_get16(member + 2);
  layers = _tile8_get16(member + 4);
  flags = _tile8_get16(member + 6);
  if(layers > (u32)NativeTile8_MAX_LAYERS)
    return NativeTile8Status_FORMAT;
  if(((u32)NativeTile8_MEMBER_HEADER +
      (layers * NativeTile8_LAYER_RECORD)) > bytes_)
    return NativeTile8Status_FORMAT;

  pre0 = 0U;
  pre1 = 0U;
  if(layers == 0U)
    {
      if((bytes_ != (u32)NativeTile8_MEMBER_HEADER) || (width != 0U) ||
         (height != 0U) || (flags != 0U))
        return NativeTile8Status_FORMAT;
    }
  else
    {
      if((width == 0U) || (width > (u32)NativeTile8_WIDTH) ||
         (height == 0U) || (height > (u32)NativeTile8_HEIGHT))
        return NativeTile8Status_FORMAT;

      expected0 = (((height - 1U) << 6) | (u32)NativeTile8_PRE0_BPP8);
      words = ((width * 8U) + 31U) >> 5;
      expected1 = (u32)NativeTile8_PRE1_TLLSB_PDC0 | (width - 1U);
      if(words > 2U)
        expected1 |= ((words - 2U) << 16);

      previous = (u32)NativeTile8_MEMBER_HEADER +
                 (layers * NativeTile8_LAYER_RECORD);
      previous_group = 0xffffffffU;
      for(layer = 0U; layer < layers; layer++)
        {
          record = (member + NativeTile8_MEMBER_HEADER +
                    (layer * NativeTile8_LAYER_RECORD));
          group = _tile8_get16(record);
          offset = _tile8_get32(record + 4);
          size = _tile8_get32(record + 8);
          if((group >= (u32)NativeTile8_GROUPS) ||
             (_tile8_get16(record + 2) != 0U))
            return NativeTile8Status_FORMAT;
          if((layer != 0U) && (group <= previous_group))
            return NativeTile8Status_FORMAT;
          if(((offset & 3U) != 0U) || (offset < previous) ||
             (offset > bytes_))
            return NativeTile8Status_FORMAT;
          if((size < (u32)NativeTile8_PAYLOAD_MIN) ||
             (size > (bytes_ - offset)))
            return NativeTile8Status_FORMAT;
          payload = (member + offset);
          if((_tile8_get32(payload + 0) != (u32)TILE8_HEADER_CCB) ||
             (_tile8_get32(payload + 4) != (u32)TILE8_CHUNK_CCB) ||
             (_tile8_get32(payload + 8) != 0U) ||
             (_tile8_get32(payload + 72) != width) ||
             (_tile8_get32(payload + 76) != height) ||
             (_tile8_get32(payload + 80) != (u32)TILE8_HEADER_PDAT) ||
             (_tile8_get32(payload + 84) !=
              (size - (u32)NativeTile8_CCB_CHUNK)))
            return NativeTile8Status_FORMAT;
          pre0 = _tile8_get32(payload + 64);
          pre1 = _tile8_get32(payload + 68);
          if((pre0 != expected0) || (pre1 != expected1))
            return NativeTile8Status_FORMAT;
          previous = offset + size;
          previous_group = group;
        }
      if(previous > bytes_)
        return NativeTile8Status_FORMAT;
    }

  memset(cel_, 0, sizeof(*cel_));
  cel_->member = member;
  cel_->records = (member + NativeTile8_MEMBER_HEADER);
  cel_->bytes = bytes_;
  cel_->pre0 = pre0;
  cel_->pre1 = pre1;
  cel_->width = (u16)width;
  cel_->height = (u16)height;
  cel_->layer_count = (u16)layers;
  cel_->flags = (u16)flags;
  cel_->slot = (u8)NativeTile8_NO_SLOT;
  return NativeTile8Status_OK;
}


static
int
_tile8_rows_fit(const u8 *rows_, u32 bytes_, u32 height_)
{
  u32 cursor = 0U;
  u32 y;

  for(y = 0U; y < height_; y++)
    {
      u32 offset;
      u32 row_bytes;

      if((bytes_ - cursor) < (u32)NativeTile8_ROW_MIN)
        return 0;
      offset = _tile8_get16(rows_ + cursor);
      if((offset & 0xfc00U) != 0U)
        return 0;
      row_bytes = ((offset + 2U) * 4U);
      if(row_bytes > (bytes_ - cursor))
        return 0;
      cursor += row_bytes;
    }

  return (cursor == bytes_);
}


NativeTile8Status
native_tile8_layer(const NativeTile8Cel *cel_, u32 layer_,
                   NativeTile8Layer *out_)
{
  const u8 *record;
  const u8 *payload;
  const u8 *rows;
  u32 group;
  u32 offset;
  u32 size;
  u32 rows_bytes;

  if((cel_ == NULL) || (out_ == NULL) || (cel_->member == NULL))
    return NativeTile8Status_ARG;
  if(layer_ >= (u32)cel_->layer_count)
    return NativeTile8Status_ARG;
  if(cel_->slot == NativeTile8_NO_SLOT)
    {
      if(((u32)NativeTile8_MEMBER_HEADER +
          ((layer_ + 1U) * NativeTile8_LAYER_RECORD)) > cel_->bytes)
        return NativeTile8Status_FORMAT;
      record = (cel_->member + NativeTile8_MEMBER_HEADER +
                (layer_ * NativeTile8_LAYER_RECORD));
      group = _tile8_get16(record);
      offset = _tile8_get32(record + 4);
      size = _tile8_get32(record + 8);
      if((group >= (u32)NativeTile8_GROUPS) ||
         (_tile8_get16(record + 2) != 0U) || ((offset & 3U) != 0U) ||
         (offset < ((u32)NativeTile8_MEMBER_HEADER +
                    ((u32)cel_->layer_count * NativeTile8_LAYER_RECORD))) ||
         (offset > cel_->bytes) || (size < (u32)NativeTile8_PAYLOAD_MIN) ||
         (size > (cel_->bytes - offset)))
        return NativeTile8Status_FORMAT;
      payload = (cel_->member + offset);
      rows = (payload + NativeTile8_PAYLOAD_HEADER);
      rows_bytes = (size - (u32)NativeTile8_PAYLOAD_HEADER);
      if(!_tile8_rows_fit(rows, rows_bytes, cel_->height))
        return NativeTile8Status_FORMAT;
    }
  else
    {
      u32 entry = ((const u32 *)cel_->records)[layer_];

      group = ((entry >> TILE8_DIRECTORY_GROUP_SHIFT) & (NativeTile8_DRY_GROUPS - 1U));
      offset = ((entry & TILE8_DIRECTORY_MASK) << 2);
      size = (((entry >> TILE8_DIRECTORY_SHIFT) & TILE8_DIRECTORY_MASK) << 2);
      payload = (cel_->member + offset);
      rows = payload;
      rows_bytes = size;
    }

  out_->payload = payload;
  out_->rows = rows;
  out_->payload_bytes = size;
  out_->rows_bytes = rows_bytes;
  out_->offset = offset;
  out_->size = size;
  out_->group = (u16)group;
  out_->reserved = 0U;
  return NativeTile8Status_OK;
}


NativeTile8Status
native_tile8_encode(const NativeTerrainTile *tile_, void *member_,
                    u32 capacity_, NativeTile8Cel *cel_)
{
  NativeTile8Status status;
  Tile8Raster raster;
  u32 size;
  u32 layers;

  if((member_ == NULL) || (cel_ == NULL))
    return NativeTile8Status_ARG;
  if((((u32)member_) & 3U) != 0U)
    return NativeTile8Status_ARG;
  status = _tile8_decode(tile_, &raster, 0);
  if(status != NativeTile8Status_OK)
    return status;
  status = _tile8_emit(&raster, (u8 *)member_, capacity_, &size, &layers, 1);
  if(status != NativeTile8Status_OK)
    return status;
  status = native_tile8_member(member_, size, cel_);
  return status;
}


// Source IDs retain their direct index. PTB1 word payloads stride 1,024
// bytes, with another 128 bytes of coverage for masked tiles. The high
// term is consecutive for opaque tiles; the low term mixes masked phases.
static
u32
_tile8_hint_index(const NativeTile8Key *key_)
{
  u32 identity = key_->identity;

  if(key_->kind != NativeTile8_KEY_RASTER)
    return identity;

  return (((identity >> TILE8_HINT_WORD_SHIFT) +
           ((identity >> TILE8_HINT_MASK_SHIFT) & TILE8_HINT_MASK)) &
          ((u32)NativeTile8_SOURCE_HINTS - 1U));
}


static
void
_tile8_clear(NativeTile8 *cache_, u32 slot_)
{
  NativeTile8Entry *entry = &cache_->entries[slot_];

  if(entry->valid != 0U)
    {
      u32 index = _tile8_hint_index(&entry->key);

      if((index < (u32)NativeTile8_SOURCE_HINTS) &&
         (cache_->_source_slots[index] == (slot_ + 1U)))
        cache_->_source_slots[index] = 0U;
    }

  entry->valid = 0U;
  entry->words = NULL;
  entry->coverage = NULL;
  entry->bytes = 0U;
  entry->offset = 0U;
  entry->capacity = 0U;
  entry->stamp = 0U;
  entry->key.identity = 0U;
  entry->key.generation = 0U;
  entry->key.kind = 0U;
  entry->key.reserved[0] = 0U;
  entry->key.reserved[1] = 0U;
  entry->key.reserved[2] = 0U;
}


static
u32
_tile8_find(const NativeTile8 *cache_, const NativeTile8Key *key_)
{
  const NativeTile8Entry *entry;
  u32 index = _tile8_hint_index(key_);
  u32 slot;

  if(index < (u32)NativeTile8_SOURCE_HINTS)
    {
      slot = (cache_->_source_slots[index] - 1U);
      if(slot < (u32)NativeTile8_SLOTS)
        {
          entry = &cache_->entries[slot];
          if((entry->valid != 0U) &&
             (entry->key.kind == key_->kind) &&
             (entry->key.identity == key_->identity) &&
             (entry->key.generation == key_->generation))
            return slot;
        }
    }

  // Colliding keys and older generations can still own live slots.
  for(slot = 0U; slot < (u32)NativeTile8_SLOTS; slot++)
    {
      entry = &cache_->entries[slot];
      if((entry->valid != 0U) &&
         (entry->key.kind == key_->kind) &&
         (entry->key.identity == key_->identity) &&
         (entry->key.generation == key_->generation))
        return slot;
    }
  return (u32)NativeTile8_NO_SLOT;
}


static
void
_tile8_touch(NativeTile8 *cache_, u32 slot_)
{
  u32 slot;

  if(cache_->stamp >= (u32)TILE8_STAMP_REBASE)
    {
      for(slot = 0U; slot < (u32)NativeTile8_SLOTS; slot++)
        {
          if(cache_->entries[slot].valid != 0U)
            cache_->entries[slot].stamp >>= 1;
        }
      cache_->stamp >>= 1;
    }
  cache_->stamp++;
  cache_->entries[slot_].stamp = cache_->stamp;
}


static
void
_tile8_describe(const NativeTile8 *cache_, u32 slot_, NativeTile8Cel *cel_)
{
  const NativeTile8Entry *entry = &cache_->entries[slot_];
  const u8 *member = (cache_->storage + entry->offset);
  u32 layers = entry->layer_count;

  assert(entry->valid != 0U);
  cel_->key = entry->key;
  cel_->member = member;
  cel_->records = member;
  cel_->bytes = entry->bytes;
  cel_->pre0 = (layers != 0U) ? TILE8_PRE0 : 0U;
  cel_->pre1 = (layers != 0U) ? TILE8_PRE1 : 0U;
  cel_->width = (layers != 0U) ? NativeTile8_WIDTH : 0U;
  cel_->height = (layers != 0U) ? NativeTile8_HEIGHT : 0U;
  cel_->layer_count = (u16)layers;
  cel_->flags = 0U;
  cel_->slot = (u8)slot_;
  cel_->reserved[0] = 0U;
  cel_->reserved[1] = 0U;
  cel_->reserved[2] = 0U;
}


static
u32
_tile8_victim(const NativeTile8 *cache_)
{
  u32 slot;
  u32 victim = 0U;
  u32 oldest = 0xffffffffU;

  for(slot = 0U; slot < (u32)NativeTile8_SLOTS; slot++)
    {
      if(cache_->entries[slot].valid == 0U)
        return slot;
    }
  for(slot = 0U; slot < (u32)NativeTile8_SLOTS; slot++)
    {
      if(cache_->entries[slot].stamp < oldest)
        {
          oldest = cache_->entries[slot].stamp;
          victim = slot;
        }
    }
  return victim;
}


// The decode scratch is the storage tail named by NativeTile8_STORAGE_BYTES:
// a 4 KiB stack array overflowed the 8 KiB task stack under deep hardware
// draw chains, and static storage would cost the same DRAM in every build.


static
NativeTile8Status
_tile8_publish(NativeTile8             *cache_,
               const NativeTile8Key    *key_,
               const NativeTerrainTile *tile_,
               const Tile8Raster       *raster_,
               NativeTile8Cel          *cel_,
               int                      keep_,
               u32                      paired_group_)
{
  NativeTile8Status status;
  const u32 *words = (tile_ == NULL) ? NULL : tile_->words;
  const u8 *coverage = (tile_ == NULL) ? NULL : tile_->coverage;
  const u32 limit = ((cache_->bytes - (u32)NativeTile8_SLOT_BYTES) & ~3U);
  u8 *scratch = (cache_->storage + limit);
  u8 *dest;
  u32 slot;
  u32 size = 0U;
  u32 hint_index;
  u32 layers = 0U;
  u32 need;

  status = _tile8_emit(raster_, scratch, NativeTile8_SLOT_BYTES, &size, &layers, 0);
  if(status != NativeTile8Status_OK)
    {
      cache_->rejected++;
      return status;
    }
  need = ((size + 3U) & ~3U);
  if((need == 0U) || (need > limit))
    {
      cache_->rejected++;
      return NativeTile8Status_CAPACITY;
    }
  if(paired_group_ != 0U)
    {
      assert(layers == 1U);
      *(u32 *)scratch |= (paired_group_ << TILE8_DIRECTORY_GROUP_SHIFT);
    }

  // A load-time probe can populate spare space but cannot displace a packet.
  if(cel_ == NULL)
    {
      if(!keep_)
        return NativeTile8Status_OK;
      if(need > (limit - cache_->arena_used))
        return NativeTile8Status_ABSENT;
    }
  if((cache_->arena_used > limit) || (need > (limit - cache_->arena_used)))
    {
      u32 index;
      for(index = 0U; index < (u32)NativeTile8_SLOTS; index++)
        if(cache_->entries[index].valid != 0U)
          _tile8_clear(cache_, index);
      cache_->arena_used = 0U;
      cache_->invalidations++;
    }
  slot = _tile8_victim(cache_);
  if(cache_->entries[slot].valid != 0U)
    {
      if(cel_ == NULL)
        return NativeTile8Status_ABSENT;
      cache_->evictions++;
      _tile8_clear(cache_, slot);
    }
  dest = (cache_->storage + cache_->arena_used);
  if(_tile8_overlap(dest, need, cache_, (u32)sizeof(*cache_)) ||
     ((words != NULL) &&
      _tile8_overlap(dest, need, words, (u32)NativeTile8_WORD_BYTES)) ||
     ((coverage != NULL) &&
      _tile8_overlap(dest, need, coverage, (u32)NativeTile8_MASK_BYTES)))
    {
      cache_->rejected++;
      return NativeTile8Status_ARG;
    }
  memcpy(dest, scratch, size);
  cache_->arena_used += need;
  cache_->entries[slot].key = *key_;
  cache_->entries[slot].words = words;
  cache_->entries[slot].coverage = coverage;
  cache_->entries[slot].bytes = size;
  cache_->entries[slot].offset = (u32)(dest - cache_->storage);
  cache_->entries[slot].capacity = need;
  cache_->entries[slot].layer_count = (u8)layers;
  cache_->entries[slot].valid = 1U;
  hint_index = _tile8_hint_index(key_);
  if(hint_index < (u32)NativeTile8_SOURCE_HINTS)
    cache_->_source_slots[hint_index] = (u8)(slot + 1U);
  _tile8_touch(cache_, slot);
  cache_->inserts++;
  cache_->encoded_bytes += size;
  if(cel_ != NULL)
    _tile8_describe(cache_, slot, cel_);
  return NativeTile8Status_OK;
}


// Group numbers are stable for every borrowed packet in this binding.
static
u32
_tile8_pair_group(NativeTile8 *cache_, u32 first_, u32 second_)
{
  u32 slot;

  for(slot = 0U; slot < cache_->pair_count; slot++)
    {
      if((cache_->pair_bases[slot][0] == first_) && (cache_->pair_bases[slot][1] == second_))
        return (NativeTile8_GROUPS + slot);
    }

  if(slot == NativeTile8_PAIR_GROUPS)
    return 0U;
  cache_->pair_bases[slot][0] = (u8)first_;
  cache_->pair_bases[slot][1] = (u8)second_;
  cache_->pair_count++;
  cache_->pair_dirty = 1U;
  return (NativeTile8_GROUPS + slot);
}


// An opaque tile can be emitted once if all 1,024 indices come from two
// aligned halves of different source PLUTs. Ordinary masked tiles retain
// their original coverage packets; folded hazards are already opaque here.
static
u32
_tile8_pair_raster(NativeTile8 *cache_, Tile8Raster *raster_)
{
  u8 *pixels = (u8 *)raster_->_indices;
  const u32 count = sizeof(raster_->_indices);
  const u32 half_mask = (NativeTile8_HALF_VALUES - 1U);
  u32 rest = (raster_->_mask & (raster_->_mask - 1U));
  u32 first;
  u32 second;
  u32 group;
  u32 i;

  if((rest == 0U) || ((rest & (rest - 1U)) != 0U) || !raster_->_opaque)
    return 0U;
  first = (pixels[0] & ~half_mask);
  for(i = 1U; (i < count) && ((pixels[i] & ~half_mask) == first); i++)
    ;
  assert(i < count);
  second = (pixels[i] & ~half_mask);
  for(i++; i < count; i++)
    {
      u32 base = (pixels[i] & ~half_mask);

      if((base != first) && (base != second))
        return 0U;
    }

  group = _tile8_pair_group(cache_, (first < second) ? first : second,
                            (first < second) ? second : first);
  if(group == 0U)
    return 0U;
  if(first < second)
    first = second;
  for(i = 0U; i < count; i++)
    {
      u32 index = pixels[i];
      u32 half = ((index >= first) ? NativeTile8_HALF_VALUES : 0U);

      pixels[i] = (u8)(half | (index & half_mask));
    }

  memset(raster_->_groups, 1, sizeof(raster_->_groups));
  raster_->_mask = 1U;
  return group;
}


// Keep the fixed decode scratch off the lookup/get hit paths.
static
NativeTile8Status
_tile8_get_miss(NativeTile8             *cache_,
                const NativeTile8Key    *key_,
                const NativeTerrainTile *tile_,
                NativeTile8Cel          *cel_,
                int                      hazard_,
                int                      keep_)
{
  Tile8Raster raster;
  NativeTile8Status status = _tile8_decode(tile_, &raster, hazard_);
  u32 group = 0U;

  if(status != NativeTile8Status_OK)
    {
      cache_->rejected++;
      return status;
    }

  if((cel_ == NULL) && keep_ && cache_->pair_enabled)
    group = _tile8_pair_raster(cache_, &raster);
  return _tile8_publish(cache_, key_, tile_, &raster, cel_, keep_, group);
}


NativeTile8Status
native_tile8_lookup(NativeTile8 *cache_, const NativeTile8Key *key_,
                    NativeTile8Cel *cel_)
{
  u32 slot;

  if(cel_ == NULL)
    return NativeTile8Status_ARG;
  if(!_tile8_ready(cache_))
    return NativeTile8Status_STATE;
  if(!_tile8_key_ok(key_))
    return NativeTile8Status_ARG;
  slot = _tile8_find(cache_, key_);
  if(slot == (u32)NativeTile8_NO_SLOT)
    {
      cache_->misses++;
      return NativeTile8Status_ABSENT;
    }
  cache_->hits++;
  _tile8_touch(cache_, slot);
  _tile8_describe(cache_, slot, cel_);
  return NativeTile8Status_OK;
}


void
native_tile8_touch_slot(NativeTile8 *cache_,
                        u32          slot_)
{
  assert(cache_ != NULL);
  assert(slot_ < NativeTile8_SLOTS);
  assert(cache_->entries[slot_].valid != 0U);
  cache_->hits++;
  _tile8_touch(cache_, slot_);
}


static
NativeTile8Status
_tile8_get(NativeTile8 *cache_, const NativeTile8Key *key_,
           const NativeTerrainTile *tile_, NativeTile8Cel *cel_, int hazard_)
{
  const u32 *words;
  const u8 *coverage;
  u32 slot;

  if(cel_ == NULL)
    return NativeTile8Status_ARG;
  if(!_tile8_ready(cache_))
    return NativeTile8Status_STATE;
  if(!_tile8_key_ok(key_))
    return NativeTile8Status_ARG;
  if(hazard_ &&
     ((key_->generation & (u32)NativeTile8_HAZARD_GENERATION) == 0U))
    return NativeTile8Status_ARG;

  words = (tile_ == NULL) ? NULL : tile_->words;
  coverage = (tile_ == NULL) ? NULL : tile_->coverage;
  if((key_->kind == NativeTile8_KEY_RASTER) &&
     ((words == NULL) || (((u32)words) != key_->identity)))
    return NativeTile8Status_ARG;

  slot = _tile8_find(cache_, key_);
  if((slot != (u32)NativeTile8_NO_SLOT) &&
     (cache_->entries[slot].words == words) &&
     (cache_->entries[slot].coverage == coverage))
    {
      cache_->hits++;
      _tile8_touch(cache_, slot);
      _tile8_describe(cache_, slot, cel_);
      return NativeTile8Status_OK;
    }
  if(slot != (u32)NativeTile8_NO_SLOT)
    {
      cache_->invalidations++;
      _tile8_clear(cache_, slot);
    }
  cache_->misses++;

  return _tile8_get_miss(cache_, key_, tile_, cel_, hazard_, 1);
}


NativeTile8Status
native_tile8_get(NativeTile8 *cache_, const NativeTile8Key *key_,
                 const NativeTerrainTile *tile_, NativeTile8Cel *cel_)
{
  return _tile8_get(cache_, key_, tile_, cel_, 0);
}


NativeTile8Status
native_tile8_get_hazard(NativeTile8 *cache_, const NativeTile8Key *key_,
                        const NativeTerrainTile *tile_, NativeTile8Cel *cel_)
{
  return _tile8_get(cache_, key_, tile_, cel_, 1);
}


NativeTile8Status
native_tile8_preflight(NativeTile8 *cache_, const NativeTerrainTile *tile_,
                       u32 generation_, int hazard_, int keep_)
{
  NativeTile8Key key;
  NativeTile8Status status;

  if(!_tile8_ready(cache_))
    return NativeTile8Status_STATE;
  status = native_tile8_key_raster(&key, tile_, generation_);
  if((status == NativeTile8Status_OK) && hazard_)
    status = native_tile8_key_hazard(&key);
  if(status != NativeTile8Status_OK)
    return status;
  if(keep_ && (_tile8_find(cache_, &key) != NativeTile8_NO_SLOT))
    return NativeTile8Status_OK;
  return _tile8_get_miss(cache_, &key, tile_, NULL, hazard_, keep_);
}


NativeTile8Status
native_tile8_insert(NativeTile8 *cache_, const NativeTile8Key *key_,
                    const NativeTerrainTile *tile_, NativeTile8Cel *cel_)
{
  NativeTile8Status status;
  const u32 *words;
  const u8 *coverage;
  Tile8Raster raster;
  u32 slot;

  if(cel_ == NULL)
    return NativeTile8Status_ARG;
  if(!_tile8_ready(cache_))
    return NativeTile8Status_STATE;
  if(!_tile8_key_ok(key_))
    return NativeTile8Status_ARG;

  words = (tile_ == NULL) ? NULL : tile_->words;
  coverage = (tile_ == NULL) ? NULL : tile_->coverage;
  if((key_->kind == NativeTile8_KEY_RASTER) &&
     ((words == NULL) || (((u32)words) != key_->identity)))
    return NativeTile8Status_ARG;

  status = _tile8_decode(tile_, &raster, 0);
  if(status != NativeTile8Status_OK)
    {
      cache_->rejected++;
      return status;
    }

  slot = _tile8_find(cache_, key_);
  if(slot != (u32)NativeTile8_NO_SLOT)
    {
      if((cache_->entries[slot].words == words) &&
         (cache_->entries[slot].coverage == coverage))
        {
          _tile8_describe(cache_, slot, cel_);
          return NativeTile8Status_OK;
        }
      cache_->invalidations++;
      _tile8_clear(cache_, slot);
    }
  return _tile8_publish(cache_, key_, tile_, &raster, cel_, 1, 0U);
}


NativeTile8Status
native_tile8_invalidate(NativeTile8 *cache_)
{
  u32 slot;

  if(!_tile8_ready(cache_))
    return NativeTile8Status_STATE;
  for(slot = 0U; slot < (u32)NativeTile8_SLOTS; slot++)
    {
      if(cache_->entries[slot].valid != 0U)
        {
          cache_->invalidations++;
          _tile8_clear(cache_, slot);
        }
    }
  cache_->arena_used = 0U;
  return NativeTile8Status_OK;
}


NativeTile8Status
native_tile8_invalidate_key(NativeTile8 *cache_, const NativeTile8Key *key_)
{
  u32 slot;

  if(!_tile8_ready(cache_))
    return NativeTile8Status_STATE;
  if(!_tile8_key_ok(key_))
    return NativeTile8Status_ARG;
  slot = _tile8_find(cache_, key_);
  if(slot == (u32)NativeTile8_NO_SLOT)
    return NativeTile8Status_ABSENT;
  cache_->invalidations++;
  _tile8_clear(cache_, slot);
  return NativeTile8Status_OK;
}


NativeTile8Status
native_tile8_invalidate_generation(NativeTile8 *cache_, u32 generation_)
{
  u32 slot;

  if(!_tile8_ready(cache_))
    return NativeTile8Status_STATE;
  if(generation_ == 0U)
    return NativeTile8Status_ARG;
  for(slot = 0U; slot < (u32)NativeTile8_SLOTS; slot++)
    {
      if((cache_->entries[slot].valid != 0U) &&
         (cache_->entries[slot].key.generation != generation_))
        {
          cache_->invalidations++;
          _tile8_clear(cache_, slot);
        }
    }
  return NativeTile8Status_OK;
}


NativeTile8Status
native_tile8_stats(const NativeTile8 *cache_, NativeTile8Stats *out_)
{
  u32 slot;

  if(out_ == NULL)
    return NativeTile8Status_ARG;
  if(!_tile8_ready(cache_))
    return NativeTile8Status_STATE;
  out_->hits = cache_->hits;
  out_->misses = cache_->misses;
  out_->evictions = cache_->evictions;
  out_->inserts = cache_->inserts;
  out_->invalidations = cache_->invalidations;
  out_->rejected = cache_->rejected;
  out_->encoded_bytes = cache_->encoded_bytes;
  out_->live = 0U;
  for(slot = 0U; slot < (u32)NativeTile8_SLOTS; slot++)
    {
      if(cache_->entries[slot].valid != 0U)
        out_->live++;
    }
  return NativeTile8Status_OK;
}
