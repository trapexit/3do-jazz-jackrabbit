#pragma once

#include "indexed_cel.h"

enum
  {
    INDEXED_BYTE_SHIFT = 3,
    INDEXED_BYTE_BITS = (1U << INDEXED_BYTE_SHIFT),
    INDEXED_CODED_BITS = 6,
    INDEXED_PACKET_COUNT_MASK = ((1U << INDEXED_CODED_BITS) - 1U),
    INDEXED_PACKET_KIND_MASK = ((1U << (INDEXED_BYTE_BITS - INDEXED_CODED_BITS)) - 1U),
    INDEXED_MAX_WIDTH = 2048
  };


// A private projection needs only the bounded size. The public cursor still
// publishes all six fields only after argument and format checks succeed.
static
__inline
IndexedCelStatus
_indexed_row(IndexedCelRow *row_,
             const u8      *bytes_,
             u32            available_,
             u32            width_,
             u32           *size_,
             int            private_)
{
  u32 size;

  if((!private_ && (row_ == NULL)) || (bytes_ == NULL) || (width_ == 0U) ||
     (width_ > INDEXED_MAX_WIDTH))
    return IndexedCelStatus_ARG;
  if(available_ < 8U)
    return IndexedCelStatus_FORMAT;
  size = (((u32)bytes_[0] + 2U) * 4U);
  if((size < 8U) || (size > available_))
    return IndexedCelStatus_FORMAT;
  if(private_)
    {
      *size_ = size;
      return IndexedCelStatus_OK;
    }

  row_->bytes = (bytes_ + 1);
  row_->row_bytes = size;
  row_->bits = ((size - 1U) * 8U);
  row_->bit = 0;
  row_->column = 0;
  row_->width = width_;
  return IndexedCelStatus_OK;
}


// Without publication, a successful private cursor needs only the wire header
// and validated payload length. The public caller instead publishes each field
// at its original point, including the consumed header on FORMAT.
enum { INDEXED_BAD_PACKET = (1U << 30) };

static
__inline
u32
_indexed_packet(const u8         *bytes_,
                u32               bits_,
                u32               bit_,
                u32               remaining_,
                u32               width_,
                IndexedCelRow    *row_,
                IndexedCelPacket *out_,
                int               publish_)
{
  const u8 *cursor;
  u32 shift;
  u32 header;
  u32 kind;
  u32 count;
  u32 length;

  if(publish_)
    {
      out_->bytes = bytes_;
      out_->bit = bit_;
      out_->kind = IndexedCel_PACKET_EOL;
      out_->count = remaining_;
      if(remaining_ == 0U)
        return IndexedCelStatus_OK;
    }

  if((bits_ - bit_) < INDEXED_BYTE_BITS)
    return (publish_ ? IndexedCelStatus_FORMAT : INDEXED_BAD_PACKET);

  // The eight-bit bound covers one byte when aligned and two otherwise.
  cursor = (bytes_ + (bit_ >> INDEXED_BYTE_SHIFT));
  shift = (bit_ & (INDEXED_BYTE_BITS - 1U));
  header = ((u32)cursor[0] << shift);
  if(shift != 0U)
    header |= ((u32)cursor[1] >> (INDEXED_BYTE_BITS - shift));
  bit_ = (bit_ + INDEXED_BYTE_BITS);
  // A rejected count or payload still consumes and exposes its header.
  kind = ((header >> INDEXED_CODED_BITS) & INDEXED_PACKET_KIND_MASK);
  if(publish_)
    {
      row_->bit = bit_;
      out_->kind = kind;
    }

  if(kind == IndexedCel_PACKET_EOL)
    {
      if(publish_)
        row_->column = width_;
      return IndexedCelStatus_OK;
    }

  count = ((header & INDEXED_PACKET_COUNT_MASK) + 1U);
  if(publish_)
    out_->count = count;
  if(count > remaining_)
    return (publish_ ? IndexedCelStatus_FORMAT : INDEXED_BAD_PACKET);
  length = 0U;
  if(kind == IndexedCel_PACKET_LITERAL)
    length = (count * INDEXED_CODED_BITS);
  else if(kind == IndexedCel_PACKET_REPEAT)
    length = INDEXED_CODED_BITS;
  if(length > (bits_ - bit_))
    return (publish_ ? IndexedCelStatus_FORMAT : INDEXED_BAD_PACKET);
  if(publish_)
    {
      out_->bit = bit_;
      row_->bit = (bit_ + length);
      row_->column = ((width_ - remaining_) + count);
      return IndexedCelStatus_OK;
    }

  return ((length << 8) | (header & 255U));
}


static
__inline
u32
_indexed_value_bits(const u8 *bytes_, u32 bit_)
{
  u32 shift;
  u32 value;

  shift = (bit_ & 7U);
  value = ((u32)bytes_[bit_ >> 3] << 8);
  if((shift + 6U) > 8U)
    value |= bytes_[(bit_ >> 3) + 1U];
  return ((value >> (10U - shift)) & 63U);
}
