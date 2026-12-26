// PTB1 terrain is borrowed in place; every logical slot names immutable art.
#include "native_terrain.h"

#include "assert.h"
#include "string.h"

enum
  {
    TERRAIN_SLOTS = 256,
    TERRAIN_SLOT_OFFSET = 16,
    TERRAIN_DATA_OFFSET = TERRAIN_SLOT_OFFSET + TERRAIN_SLOTS * 2,
    TERRAIN_ALL_KEY = 0xfffe,
    TERRAIN_ABSENT = 0xffff
  };

static u32 g_TERRAIN_GENERATION;

static
u32
_terrain_be16(const u8 *bytes_)
{
  return (((u32)bytes_[0] << 8) | bytes_[1]);
}


static
int
_terrain_valid_entry(const u8 *entry_, int mixed_)
{
  const u32 *words = (const u32 *)entry_;
  const u8 *coverage = (entry_ + NativeTerrain_WORD_BYTES);
  u32 any = 0;
  u32 all = 15U;
  u32 n;
  u32 word;
  u32 different;
  u32 lanes;
  u32 mask;

  for(n = 0; n < NativeTerrain_WORD_BYTES / 4U; n++)
    {
      word = NativeTerrain_WORD(words + n);
      // No stored lane is key 127. In a mixed tile a hole has zero bits
      // in both planes, but a covered color zero is not a hole.
      different = (word ^ 0x7777ffffU);
      different |= (different >> 16);
      different |= (different >> 2);
      different |= (different >> 1);
      if((different & 0x1111U) != 0x1111U)
        return 0;
      if(mixed_)
        {
          lanes = ((coverage[n >> 1] >> ((n & 1U) * 4U)) & 15U);
          any |= lanes;
          all &= lanes;
          mask = (((lanes | (lanes << 3) | (lanes << 6) | (lanes << 9)) & 0x1111U) * 15U);
          if((word & ~(mask | (mask << 16))) != 0U)
            return 0;
        }
    }
  return (!mixed_ || ((any != 0U) && (all != 15U)));
}


int
native_terrain_bind(NativeTerrainBank *bank_, const void *bytes_, u32 size_)
{
  const u8 *bytes = (const u8 *)bytes_;
  const u8 *entry;
  u32 seen[((NativeTerrain_AUTHORED_SLOTS + 31) / 32)];
  u32 opaque;
  u32 count;
  u32 slot;
  u32 id;
  int mixed;

  if(bank_ == NULL)
    return 0;
  memset(bank_, 0, sizeof(*bank_));
  if((bytes == NULL) || (((unsigned long)bytes & 3UL) != 0UL) ||
     (size_ < TERRAIN_DATA_OFFSET) || (memcmp(bytes, "PTB1", 4) != 0) ||
     (_terrain_be16(bytes + 4) != TERRAIN_SLOTS) ||
     (_terrain_be16(bytes + 10) != 0U) ||
     (_terrain_be16(bytes + 12) != TERRAIN_DATA_OFFSET) ||
     (_terrain_be16(bytes + 14) != 0U))
    return 0;
  opaque = _terrain_be16(bytes + 6);
  count = _terrain_be16(bytes + 8);
  if((opaque > count) || (count > NativeTerrain_AUTHORED_SLOTS) ||
     (size_ != TERRAIN_DATA_OFFSET + count * NativeTerrain_WORD_BYTES +
               (count - opaque) * NativeTerrain_MASK_BYTES))
    return 0;
  memset(seen, 0, sizeof(seen));
  for(slot = 0; slot < TERRAIN_SLOTS; slot++)
    {
      id = _terrain_be16(bytes + TERRAIN_SLOT_OFFSET + slot * 2U);
      if(id == TERRAIN_ABSENT)
        continue;
      if(slot >= NativeTerrain_AUTHORED_SLOTS)
        return 0;
      if(id == TERRAIN_ALL_KEY)
        continue;
      if(id >= count)
        return 0;
      seen[id >> 5] |= (1U << (id & 31U));
    }
  entry = (bytes + TERRAIN_DATA_OFFSET);
  for(id = 0; id < count; id++)
    {
      mixed = (id >= opaque);
      if(((seen[id >> 5] & (1U << (id & 31U))) == 0U) || !_terrain_valid_entry(entry, mixed))
        return 0;
      entry += (NativeTerrain_WORD_BYTES + (mixed ? NativeTerrain_MASK_BYTES : 0U));
    }
  if(++g_TERRAIN_GENERATION == 0U)
    g_TERRAIN_GENERATION++;
  bank_->bytes = bytes;
  bank_->size = size_;
  bank_->generation = g_TERRAIN_GENERATION;
  bank_->opaque_count = (u16)opaque;
  bank_->entry_count = (u16)count;
  return 1;
}


int
native_terrain_get(const NativeTerrainBank *bank_, u32 slot_, NativeTerrainTile *tile_)
{
  const u8 *bytes;
  const u8 *entry;
  u32 id;
  u32 offset;
  u32 length = NativeTerrain_WORD_BYTES;

  if((bank_ == NULL) || (tile_ == NULL) || (slot_ >= NativeTerrain_AUTHORED_SLOTS) ||
     (bank_->bytes == NULL) || (bank_->generation == 0U) ||
     (bank_->size < TERRAIN_DATA_OFFSET))
    return 0;
  bytes = bank_->bytes;
  id = _terrain_be16(bytes + TERRAIN_SLOT_OFFSET + slot_ * 2U);
  if(id == TERRAIN_ALL_KEY)
    {
      tile_->words = NULL;
      tile_->coverage = NULL;
      return 1;
    }
  if((id >= bank_->entry_count) || (id >= NativeTerrain_AUTHORED_SLOTS))
    return 0;
  offset = (TERRAIN_DATA_OFFSET + id * NativeTerrain_WORD_BYTES);
  if(id >= bank_->opaque_count)
    {
      offset += ((id - bank_->opaque_count) * NativeTerrain_MASK_BYTES);
      length += NativeTerrain_MASK_BYTES;
    }
  if((offset > bank_->size) || (length > bank_->size - offset))
    return 0;
  entry = (bytes + offset);
  tile_->words = (const u32 *)entry;
  tile_->coverage = (length == NativeTerrain_WORD_BYTES) ? NULL : (entry + NativeTerrain_WORD_BYTES);
  return 1;
}


u32
native_terrain_mixed_id(const NativeTerrainBank *bank_, u32 slot_)
{
  u32 id;

  assert((bank_ != NULL) && (bank_->bytes != NULL) && (bank_->generation != 0U));
  assert(slot_ < NativeTerrain_AUTHORED_SLOTS);
  id = _terrain_be16(bank_->bytes + (TERRAIN_SLOT_OFFSET + (slot_ * 2U)));
  return (((id >= bank_->opaque_count) && (id < bank_->entry_count)) ? id : bank_->entry_count);
}


const u32 *
native_terrain_mixed_words(const NativeTerrainBank *bank_, u32 id_)
{
  assert((bank_ != NULL) && (bank_->bytes != NULL) && (bank_->generation != 0U));
  assert((id_ >= bank_->opaque_count) && (id_ < bank_->entry_count));
  return (const u32 *)(bank_->bytes + (TERRAIN_DATA_OFFSET + (id_ * NativeTerrain_WORD_BYTES) +
                                     ((id_ - bank_->opaque_count) * NativeTerrain_MASK_BYTES)));
}
