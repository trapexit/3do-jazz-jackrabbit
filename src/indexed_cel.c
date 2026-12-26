// Owns bounded indexed CEL bank admission and coded6 packet interpretation.
// All payload storage is borrowed from the caller's final resident owner.

#include "indexed_cel_cursor.h"

#include "celutils.h"
#include "hardware.h"

#include "assert.h"
#include "string.h"

enum
  {
    INDEXED_BANK_HEADER = 8,
    INDEXED_BANK_RECORD = 8,
    INDEXED_MEMBER_HEADER = 8,
    INDEXED_LAYER_RECORD = 12,
    INDEXED_CEL_HEADER = 80,
    INDEXED_PDAT_OFFSET = 88,
    INDEXED_MAX_MEMBERS = 256,
    INDEXED_MAX_HEIGHT = 1024,
    INDEXED_COORD_LIMIT = 65535,
    INDEXED_FIXED_ONE = 65536,
    INDEXED_HDX_ONE = 1048576,
    INDEXED_OPAQUE_PIXC = 0x1f001f00,
    INDEXED_ORB_WIDTH = 32,
    INDEXED_ORB_GROUP = (127 / IndexedCel_COLORS_PER_GROUP),
    INDEXED_ORB_VALUE = (127 % IndexedCel_COLORS_PER_GROUP),
    INDEXED_ORB_RECORD = 3
  };

static u32 g_INDEXED_GENERATION;
static const IndexedCelBank *g_INDEXED_ORB_BANK;
static const u32            *g_INDEXED_ORB_ROWS;
static u32                   g_INDEXED_ORB_GENERATION;
static u32                   g_INDEXED_ORB_END;

static
__inline
u32
_indexed_be16(const u8 *bytes_)
{
  return (((u32)bytes_[0] << 8) | bytes_[1]);
}


static
__inline
u32
_indexed_be32(const u8 *bytes_)
{
#if defined(__CC_NORCROFT)
  // Norcroft's big-endian ARM build emits one LDR for this aligned read.
  // An unaligned LDR rotates the word, so public byte views still decode
  // bytewise when they do not come from an aligned directory.
  if(((u32)bytes_ & 3U) == 0U)
    return *(const u32 *)bytes_;
#endif
  return ((_indexed_be16(bytes_) << 16) | _indexed_be16(bytes_ + 2));
}


IndexedCelStatus
indexed_cel_row_init(IndexedCelRow *row_, const u8 *bytes_,
                      u32 available_, u32 width_)
{
  return _indexed_row(row_, bytes_, available_, width_, NULL, 0);
}


IndexedCelStatus
indexed_cel_packet_next(IndexedCelRow    *row_,
                        IndexedCelPacket *out_)
{
  const u8 *bytes;
  u32 column;
  u32 width;
  u32 bit;
  u32 bits;

  if((row_ == NULL) || (out_ == NULL))
    return IndexedCelStatus_ARG;
  bytes = row_->bytes;
  column = row_->column;
  width = row_->width;
  bit = row_->bit;
  bits = row_->bits;
  if((bytes == NULL) || (column > width) || (bit > bits))
    return IndexedCelStatus_ARG;
  return (IndexedCelStatus)_indexed_packet(bytes,
                                           bits,
                                           bit,
                                           (width - column),
                                           width,
                                           row_,
                                           out_,
                                           1);
}


u32
indexed_cel_packet_value(const IndexedCelPacket *packet_, u32 pixel_)
{
  u32 bit;

  assert((packet_ != NULL) && (packet_->bytes != NULL));
  assert((packet_->kind == IndexedCel_PACKET_LITERAL) ||
         (packet_->kind == IndexedCel_PACKET_REPEAT));
  assert(pixel_ < packet_->count);
  bit = packet_->bit;
  if(packet_->kind == IndexedCel_PACKET_LITERAL)
    bit += (pixel_ * 6U);
  return _indexed_value_bits(packet_->bytes, bit);
}


static
IndexedCelStatus
_indexed_member(const u8 *bytes_, u32 size_, IndexedCelMember *out_)
{
  u32 geometry;
  u32 format;
  u32 width;
  u32 height;
  u32 layers;

  if(size_ < INDEXED_MEMBER_HEADER)
    return IndexedCelStatus_FORMAT;
  geometry = _indexed_be32(bytes_);
  format = _indexed_be32(bytes_ + 4);
  width = (geometry >> 16);
  height = (geometry & 0xffffU);
  layers = (format >> 16);
  out_->bytes = bytes_;
  out_->size = size_;
  out_->width = (u16)width;
  out_->height = (u16)height;
  out_->layer_count = (u16)layers;
  out_->flags = (u16)format;
  if((width == 0U) || (width > INDEXED_MAX_WIDTH) ||
     (height == 0U) || (height > INDEXED_MAX_HEIGHT) ||
     (layers > IndexedCel_GROUPS) || ((format & 0xffffU) > IndexedCel_MEMBER_MASKED) ||
     ((INDEXED_MEMBER_HEADER + (layers * INDEXED_LAYER_RECORD)) > size_))
    return IndexedCelStatus_FORMAT;
  if((layers == 0U) && (size_ != INDEXED_MEMBER_HEADER))
    return IndexedCelStatus_FORMAT;
  return IndexedCelStatus_OK;
}


IndexedCelStatus
indexed_cel_member(const IndexedCelBank *bank_, IndexedCelMember *out_, u32 member_)
{
  const u8 *record;
  u32 offset;
  u32 size;

  if((bank_ == NULL) || (out_ == NULL))
    return IndexedCelStatus_ARG;
  memset(out_, 0, sizeof(*out_));
  if((bank_->bytes == NULL) || (bank_->generation == 0U))
    return IndexedCelStatus_STATE;
  if(member_ >= bank_->members)
    return IndexedCelStatus_ARG;
  record = (bank_->bytes + (INDEXED_BANK_HEADER + (member_ * INDEXED_BANK_RECORD)));
  offset = _indexed_be32(record);
  size = _indexed_be32(record + 4);
  if((offset == 0U) && (size == 0U))
    return IndexedCelStatus_ABSENT;
  if((offset > bank_->size) || (size > (bank_->size - offset)))
    return IndexedCelStatus_FORMAT;
  return _indexed_member((bank_->bytes + offset), size, out_);
}


IndexedCelStatus
indexed_cel_layer(const IndexedCelMember *member_, IndexedCelLayer *out_, u32 layer_)
{
  const u8 *record;
  const CCB *cel;
  u32 size;

  if((member_ == NULL) || (out_ == NULL) || (member_->bytes == NULL) ||
     (layer_ >= member_->layer_count))
    return IndexedCelStatus_ARG;
  record = (member_->bytes + (INDEXED_MEMBER_HEADER + (layer_ * INDEXED_LAYER_RECORD)));
  cel = (const CCB *)_indexed_be32(record + 4);
  size = _indexed_be32(record + 8);
  if((cel == NULL) || (size < (INDEXED_PDAT_OFFSET + 8U)))
    return IndexedCelStatus_STATE;
  out_->cel = cel;
  out_->pdat = (const u8 *)cel->ccb_SourcePtr;
  out_->pdat_bytes = (size - INDEXED_PDAT_OFFSET);
  out_->group = _indexed_be16(record);
  return IndexedCelStatus_OK;
}


static
IndexedCelStatus
_indexed_validate_packets(const u8 *bytes_, u32 size_, u32 width_, u32 height_)
{
  IndexedCelRow row;
  IndexedCelPacket packet;
  IndexedCelStatus status;
  u32 offset = 0;
  u32 y;
  u32 values;
  u32 value;

  for(y = 0; y < height_; y++)
    {
      status = indexed_cel_row_init(&row, (bytes_ + offset), (size_ - offset), width_);
      if(status != IndexedCelStatus_OK)
        return status;
      while(row.column < row.width)
        {
          status = indexed_cel_packet_next(&row, &packet);
          if(status != IndexedCelStatus_OK)
            return status;
          values = 0;
          if(packet.kind == IndexedCel_PACKET_LITERAL)
            values = packet.count;
          else if(packet.kind == IndexedCel_PACKET_REPEAT)
            values = 1;
          for(value = 0; value < values; value++)
            {
              if(indexed_cel_packet_value(&packet, value) >= IndexedCel_COLORS_PER_GROUP)
                return IndexedCelStatus_FORMAT;
            }
        }

      offset += row.row_bytes;
    }

  return (offset == size_) ? IndexedCelStatus_OK : IndexedCelStatus_FORMAT;
}


// Selected immutable members use this validator instead of a second packet walk.
static
IndexedCelStatus
_indexed_orb_packet(u32 *orb_, IndexedCelRow *row_, u32 group_)
{
  IndexedCelPacket packet;
  IndexedCelStatus status;
  u32 first = row_->column;
  u32 span;
  u32 high = 0U;
  u32 values;
  u32 i;

  status = indexed_cel_packet_next(row_, &packet);
  if(status != IndexedCelStatus_OK)
    return status;
  if((packet.kind != IndexedCel_PACKET_LITERAL) && (packet.kind != IndexedCel_PACKET_REPEAT))
    return IndexedCelStatus_OK;
  span = ((0xffffffffU << first) & (0xffffffffU >> (INDEXED_ORB_WIDTH - row_->column)));
  values = ((packet.kind == IndexedCel_PACKET_LITERAL) ? packet.count : 1U);
  for(i = 0U; i < values; i++)
    {
      u32 index = indexed_cel_packet_value(&packet, i);

      if(index >= IndexedCel_COLORS_PER_GROUP)
        return IndexedCelStatus_FORMAT;
      if(index == INDEXED_ORB_VALUE)
        high |= ((packet.kind == IndexedCel_PACKET_REPEAT) ? span : (1U << (first + i)));
    }

  orb_[0] |= span;
  if(group_ >= INDEXED_ORB_GROUP)
    orb_[1] |= ((group_ == INDEXED_ORB_GROUP) ? high : span);
  return IndexedCelStatus_OK;
}


static
IndexedCelStatus
_indexed_validate_orb(const u8 *bytes_, u32 size_, u32 width_, u32 height_, u32 *orb_, u32 group_)
{
  IndexedCelRow row;
  IndexedCelStatus status;
  u32 y;
  u32 offset = 0U;

  for(y = 0U; y < height_; y++, orb_ += 2)
    {
      status = indexed_cel_row_init(&row, (bytes_ + offset), (size_ - offset), width_);
      if(status != IndexedCelStatus_OK)
        return status;
      while(row.column < row.width)
        {
          status = _indexed_orb_packet(orb_, &row, group_);
          if(status != IndexedCelStatus_OK)
            return status;
        }

      offset += row.row_bytes;
    }

  return ((offset == size_) ? IndexedCelStatus_OK : IndexedCelStatus_FORMAT);
}


static
IndexedCelStatus
_indexed_bind_layer(IndexedCelMember *member_, u8 *record_, u32 previous_, u32 *end_, u32 *orb_)
{
  u32 offset = _indexed_be32(record_ + 4);
  u32 size = _indexed_be32(record_ + 8);
  u8 *file;
  CCB *cel;
  IndexedCelStatus status;
  u32 required = (CCB_PACKED | CCB_CCBPRE | CCB_BGND | CCB_NOBLK | CCB_LDPLUT);

  if((_indexed_be16(record_) >= IndexedCel_GROUPS) || (_indexed_be16(record_ + 2) != 0U) ||
     ((offset & 3U) != 0U) || (offset < previous_) || (offset > member_->size) ||
     (size < (INDEXED_PDAT_OFFSET + 8U)) || (size > (member_->size - offset)))
    return IndexedCelStatus_FORMAT;
  file = ((u8 *)member_->bytes + offset);
  if((memcmp(file, "CCB ", 4) != 0) || (_indexed_be32(file + 4) != INDEXED_CEL_HEADER) ||
     (_indexed_be32(file + 8) != 0U) || (memcmp(file + 80, "PDAT", 4) != 0) ||
     (_indexed_be32(file + 84) != (size - INDEXED_CEL_HEADER)))
    return IndexedCelStatus_FORMAT;
  cel = ParseCel(file, size);
  if((cel == NULL) || (cel->ccb_Width != member_->width) ||
     (cel->ccb_Height != member_->height) || ((cel->ccb_Flags & required) != required) ||
     ((cel->ccb_PRE0 & (PRE0_LINEAR | PRE0_BPP_MASK)) != PRE0_BPP_6) ||
     ((cel->ccb_PRE0 & PRE0_VCNT_MASK) != ((member_->height - 1U) << PRE0_VCNT_SHIFT)) ||
     ((cel->ccb_PRE1 & (PRE1_LRFORM | PRE1_TLHPCNT_MASK)) != (member_->width - 1U)) ||
     (cel->ccb_HDX != INDEXED_HDX_ONE) || (cel->ccb_HDY != 0) ||
     (cel->ccb_VDX != 0) || (cel->ccb_VDY != INDEXED_FIXED_ONE) ||
     (cel->ccb_PIXC != INDEXED_OPAQUE_PIXC) ||
     ((const u8 *)cel->ccb_SourcePtr != (file + INDEXED_PDAT_OFFSET)))
    return IndexedCelStatus_FORMAT;
  if(orb_ == NULL)
    status = _indexed_validate_packets((file + INDEXED_PDAT_OFFSET),
                                       (size - INDEXED_PDAT_OFFSET), member_->width, member_->height);
  else
    status = _indexed_validate_orb((file + INDEXED_PDAT_OFFSET), (size - INDEXED_PDAT_OFFSET),
                                    member_->width, member_->height, orb_, _indexed_be16(record_));
  if(status != IndexedCelStatus_OK)
    return status;
  // Only this metadata word becomes a native pointer. Pixel bytes stay in place.
  *((u32 *)(record_ + 4)) = (u32)cel;
  *end_ = (offset + size);
  return IndexedCelStatus_OK;
}


static
IndexedCelStatus
_indexed_disjoint(const IndexedCelMember *member_, int *opaque_)
{
  IndexedCelRow rows[IndexedCel_GROUPS];
  IndexedCelPacket packets[IndexedCel_GROUPS];
  u32 offsets[IndexedCel_GROUPS];
  IndexedCelLayer layer;
  IndexedCelStatus status;
  u32 y;
  u32 n;
  u32 x;
  u32 end;
  u32 opaque;

  if(opaque_ != NULL)
    *opaque_ = 1;
  memset(offsets, 0, sizeof(offsets));
  for(y = 0; y < member_->height; y++)
    {
      for(n = 0; n < member_->layer_count; n++)
        {
          status = indexed_cel_layer(member_, &layer, n);
          if(status != IndexedCelStatus_OK)
            return status;
          status = indexed_cel_row_init(&rows[n], (layer.pdat + offsets[n]),
                                         (layer.pdat_bytes - offsets[n]), member_->width);
          if(status != IndexedCelStatus_OK)
            return status;
          status = indexed_cel_packet_next(&rows[n], &packets[n]);
          if(status != IndexedCelStatus_OK)
            return status;
          offsets[n] += rows[n].row_bytes;
        }

      x = 0;
      while(x < member_->width)
        {
          end = member_->width;
          opaque = 0;
          for(n = 0; n < member_->layer_count; n++)
            {
              if((packets[n].kind == IndexedCel_PACKET_LITERAL) ||
                 (packets[n].kind == IndexedCel_PACKET_REPEAT))
                opaque++;
              if(rows[n].column < end)
                end = rows[n].column;
            }

          if((opaque > 1U) || (end <= x))
            return IndexedCelStatus_FORMAT;
          if((opaque == 0U) && (opaque_ != NULL))
            *opaque_ = 0;
          x = end;
          for(n = 0; (n < member_->layer_count) && (x < member_->width); n++)
            {
              if(rows[n].column == x)
                {
                  status = indexed_cel_packet_next(&rows[n], &packets[n]);
                  if(status != IndexedCelStatus_OK)
                    return status;
                }
            }
        }
    }

  return IndexedCelStatus_OK;
}


IndexedCelStatus
indexed_cel_opaque(const IndexedCelMember *member_, int *opaque_)
{
  if((member_ == NULL) || (member_->bytes == NULL) || (opaque_ == NULL))
    return IndexedCelStatus_ARG;
  return _indexed_disjoint(member_, opaque_);
}


static
int
_indexed_has_bank_identity(const char *magic_, u32 members_)
{
  if((memcmp(magic_, "TBK2", 4) == 0) || (memcmp(magic_, "SBK2", 4) == 0))
    return (members_ == 256U);
  if(memcmp(magic_, "GDB3", 4) == 0)
    return (members_ == 119U);
  return ((memcmp(magic_, "MDB2", 4) == 0) && (members_ == 1U));
}


static
int
_indexed_orb_eligible(const IndexedCelMember *member_)
{
  u32 i;
  const u8 *layer = (member_->bytes + INDEXED_MEMBER_HEADER);

  if((member_->width > INDEXED_ORB_WIDTH) || (member_->layer_count < INDEXED_ORB_GROUP))
    return 0;
  for(i = 0U; i < member_->layer_count; i++, layer += INDEXED_LAYER_RECORD)
    if(_indexed_be16(layer) == INDEXED_ORB_GROUP)
      return 1;
  return 0;
}


static
IndexedCelStatus
_indexed_bind(IndexedCelBank *bank_, void *bytes_, u32 size_,
              const char *magic_, u32 members_, u32 *orb_, u32 orb_words_)
{
  u8 *bytes = (u8 *)bytes_;
  IndexedCelMember member;
  IndexedCelStatus status;
  u8 *record;
  u8 *layer_record;
  u32 first;
  u32 previous;
  u32 end;
  u32 size;
  u32 slot;
  u32 layer;
  u32 group = 0;
  u32 owner;
  int sprites;
  int glyphs;
  u32 *orb_start = orb_;

  if((bank_ == NULL) || (bytes == NULL) || (magic_ == NULL) ||
     (((u32)bytes & 3U) != 0U) || (members_ == 0U) || (members_ > INDEXED_MAX_MEMBERS))
    return IndexedCelStatus_ARG;
  if(bank_ == g_INDEXED_ORB_BANK)
    g_INDEXED_ORB_BANK = NULL;

  memset(bank_, 0, sizeof(*bank_));
  bank_->cache_owner = IndexedCel_NO_CACHE_OWNER;
  if(!_indexed_has_bank_identity(magic_, members_))
    return IndexedCelStatus_FORMAT;
  first = (INDEXED_BANK_HEADER + (members_ * INDEXED_BANK_RECORD));
  if((size_ < first) || (memcmp(bytes, magic_, 4) != 0) ||
     (_indexed_be16(bytes + 4) != members_))
    return IndexedCelStatus_FORMAT;
  sprites = (memcmp(magic_, "SBK2", 4) == 0);
  glyphs = (memcmp(magic_, "GDB3", 4) == 0);
  owner = _indexed_be16(bytes + 6);
  if((owner > members_) || ((!sprites) && (owner != 0U)))
    return IndexedCelStatus_FORMAT;
  previous = first;
  for(slot = 0; slot < members_; slot++)
    {
      u32 *orb_rows = NULL;

      record = (bytes + (INDEXED_BANK_HEADER + (slot * INDEXED_BANK_RECORD)));
      first = _indexed_be32(record);
      size = _indexed_be32(record + 4);
      if((first == 0U) && (size == 0U))
        {
          if(glyphs)
            return IndexedCelStatus_FORMAT;
          continue;
        }

      if((first < previous) || ((first & 3U) != 0U) ||
         (first > size_) || (size > (size_ - first)))
        return IndexedCelStatus_FORMAT;
      // GDB3 is a complete, contiguous119-member glyph bank, not sparse HUD art.
      // All C6 headers and row payloads are word-sized; no gaps need padding.
      if(glyphs && ((first != previous) || ((size & 3U) != 0U)))
        return IndexedCelStatus_FORMAT;
      status = _indexed_member((bytes + first), size, &member);
      if(status != IndexedCelStatus_OK)
        return status;
      if((!sprites && (member.flags != 0U)) ||
         ((memcmp(magic_, "TBK2", 4) == 0) &&
          ((member.width != 32U) || (member.height != 32U))))
        return IndexedCelStatus_FORMAT;

      if((orb_ != NULL) && ((slot + 1U) != owner) && _indexed_orb_eligible(&member))
        {
          u32 words = (INDEXED_ORB_RECORD + (2U * member.height));

          // Keep one terminating word even if the next member does not fit.
          if(words < orb_words_)
            {
              orb_[0] = first;
              orb_[1] = size;
              orb_[2] = words;
              orb_rows = (orb_ + INDEXED_ORB_RECORD);
              memset(orb_rows, 0, ((words - INDEXED_ORB_RECORD) * sizeof(*orb_rows)));
              orb_ += words;
              orb_words_ -= words;
            }
        }

      end = (INDEXED_MEMBER_HEADER + (member.layer_count * INDEXED_LAYER_RECORD));
      for(layer = 0; layer < member.layer_count; layer++)
        {
          layer_record = (bytes + first + INDEXED_MEMBER_HEADER + (layer * INDEXED_LAYER_RECORD));
          if((layer != 0U) && (_indexed_be16(layer_record) <= group))
            return IndexedCelStatus_FORMAT;
          group = _indexed_be16(layer_record);
          if(glyphs && (_indexed_be32(layer_record + 4) != end))
            return IndexedCelStatus_FORMAT;
          status = _indexed_bind_layer(&member, layer_record, end, &end, orb_rows);
          if(status != IndexedCelStatus_OK)
            return status;
        }

      if(end != size)
        return IndexedCelStatus_FORMAT;
      status = _indexed_disjoint(&member, NULL);
      if(status != IndexedCelStatus_OK)
        return status;
      previous = (first + size);
    }

  if(previous != size_)
    return IndexedCelStatus_FORMAT;
  if(owner != 0U)
    {
      record = (bytes + INDEXED_BANK_HEADER + ((owner - 1U) * INDEXED_BANK_RECORD));
      first = _indexed_be32(record);
      size = _indexed_be32(record + 4);
      if((first == 0U) || (size == 0U))
        return IndexedCelStatus_FORMAT;
      status = _indexed_member((bytes + first), size, &member);
      if((status != IndexedCelStatus_OK) || (member.layer_count == 0U) ||
         ((member.flags & IndexedCel_MEMBER_MASKED) == 0U))
        return IndexedCelStatus_FORMAT;
    }
  g_INDEXED_GENERATION++;
  if(g_INDEXED_GENERATION == 0U)
    g_INDEXED_GENERATION++;
  bank_->bytes = bytes;
  bank_->size = size_;
  bank_->members = members_;
  bank_->generation = g_INDEXED_GENERATION;
  bank_->cache_owner = ((owner == 0U) ? IndexedCel_NO_CACHE_OWNER : (owner - 1U));
  if(orb_ != NULL)
    {
      *orb_ = 0U;
      g_INDEXED_ORB_END = (u32)((const u8 *)(orb_ + 1) - bytes);
      g_INDEXED_ORB_ROWS = orb_start;
      g_INDEXED_ORB_GENERATION = bank_->generation;
      g_INDEXED_ORB_BANK = bank_;
    }

  return IndexedCelStatus_OK;
}


IndexedCelStatus
indexed_cel_bind(IndexedCelBank *bank_, void *bytes_, u32 size_,
                 const char *magic_, u32 members_)
{
  return _indexed_bind(bank_, bytes_, size_, magic_, members_, NULL, 0U);
}


IndexedCelStatus
indexed_cel_bind_event(IndexedCelBank *bank_, void *bytes_, u32 size_, u32 capacity_, u32 orb_at_)
{
  u32 *rows = NULL;
  u32 words = 0U;

  if(size_ > capacity_)
    return IndexedCelStatus_ARG;
  if((bytes_ != NULL) && (size_ <= orb_at_) && ((orb_at_ & 3U) == 0U) && (orb_at_ < capacity_))
    {
      words = ((capacity_ - orb_at_) / sizeof(u32));
      if(words != 0U)
        rows = (u32 *)((u8 *)bytes_ + orb_at_);
    }

  return _indexed_bind(bank_, bytes_, size_, "SBK2", INDEXED_MAX_MEMBERS, rows, words);
}


u32
indexed_cel_orb_end(const IndexedCelBank *bank_)
{
  if((bank_ == NULL) || (bank_ != g_INDEXED_ORB_BANK) ||
     (bank_->bytes == NULL) || (bank_->generation != g_INDEXED_ORB_GENERATION))
    return 0U;
  return g_INDEXED_ORB_END;
}


const u32 *
indexed_cel_orb_rows(const IndexedCelBank *bank_, const IndexedCelMember *member_)
{
  const u32 *record;
  const u8 *bytes = member_->bytes;
  u32 offset;

  if((bank_ == NULL) || (bank_ != g_INDEXED_ORB_BANK) ||
     (bank_->bytes == NULL) || (bank_->generation != g_INDEXED_ORB_GENERATION) ||
     (member_->width > INDEXED_ORB_WIDTH) || (member_->layer_count < INDEXED_ORB_GROUP))
    return NULL;
  offset = ((u32)bytes - (u32)bank_->bytes);
  record = g_INDEXED_ORB_ROWS;
  while((record[0] != 0U) && (record[0] < offset))
    record += record[2];

  if((offset == 0U) || (record[0] != offset) || (record[1] != member_->size))
    return NULL;
  if((_indexed_be32(bytes) != (((u32)member_->width << 16U) | member_->height)) ||
     (_indexed_be32(bytes + 4U) != (((u32)member_->layer_count << 16U) | member_->flags)))
    return NULL;
  return (record + INDEXED_ORB_RECORD);
}


IndexedCelStatus
indexed_cel_clone(CCB *out_, const IndexedCelLayer *layer_,
                    const u16 *plut_, s32 x_, s32 y_)
{
  const CCB *source;

  if((out_ == NULL) || (layer_ == NULL) || (layer_->cel == NULL) || (plut_ == NULL) ||
     (((u32)plut_ & 3U) != 0U) || (x_ < -INDEXED_COORD_LIMIT) ||
     (x_ > INDEXED_COORD_LIMIT) || (y_ < -INDEXED_COORD_LIMIT) ||
     (y_ > INDEXED_COORD_LIMIT))
    return IndexedCelStatus_ARG;
  source = layer_->cel;
  // Write the finished CCB directly rather than copy fields just to replace them.
  out_->ccb_Flags = ((source->ccb_Flags & ~(CCB_SKIP | CCB_LAST)) |
                    CCB_SPABS | CCB_NPABS | CCB_PPABS | CCB_LDPLUT);
  out_->ccb_NextPtr = NULL;
  out_->ccb_SourcePtr = source->ccb_SourcePtr;
  out_->ccb_PLUTPtr = (void *)plut_;
  out_->ccb_XPos = (x_ * INDEXED_FIXED_ONE);
  out_->ccb_YPos = (y_ * INDEXED_FIXED_ONE);
  out_->ccb_HDX = source->ccb_HDX;
  out_->ccb_HDY = source->ccb_HDY;
  out_->ccb_VDX = source->ccb_VDX;
  out_->ccb_VDY = source->ccb_VDY;
  out_->ccb_HDDX = source->ccb_HDDX;
  out_->ccb_HDDY = source->ccb_HDDY;
  out_->ccb_PIXC = source->ccb_PIXC;
  out_->ccb_PRE0 = source->ccb_PRE0;
  out_->ccb_PRE1 = source->ccb_PRE1;
  out_->ccb_Width = source->ccb_Width;
  out_->ccb_Height = source->ccb_Height;
  return IndexedCelStatus_OK;
}


IndexedCelStatus
indexed_cel_crop(CCB *out_, const IndexedCelLayer *layer_, u32 source_y_, u32 rows_)
{
  IndexedCelRow row;
  IndexedCelStatus status;
  u32 offset = 0;
  u32 y;

  if((out_ == NULL) || (layer_ == NULL) || (layer_->cel == NULL) ||
     (source_y_ > (u32)layer_->cel->ccb_Height) || (rows_ == 0U) ||
     (rows_ > ((u32)layer_->cel->ccb_Height - source_y_)))
    return IndexedCelStatus_ARG;
  for(y = 0; y < source_y_; y++)
    {
      status = indexed_cel_row_init(&row, (layer_->pdat + offset),
                                     (layer_->pdat_bytes - offset),
                                     (u32)layer_->cel->ccb_Width);
      if(status != IndexedCelStatus_OK)
        return status;
      offset += row.row_bytes;
    }

  out_->ccb_SourcePtr = (CelData *)(layer_->pdat + offset);
  out_->ccb_Height = (s32)rows_;
  out_->ccb_PRE0 = ((out_->ccb_PRE0 & ~PRE0_VCNT_MASK) |
                    ((rows_ - 1U) << PRE0_VCNT_SHIFT));
  return IndexedCelStatus_OK;
}
