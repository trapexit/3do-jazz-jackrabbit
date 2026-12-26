/*
 * Copyright (c) 2026. 3DO port of Jazz Jackrabbit (DOS).
 *
 * Resident original PANEL.000 HUD and FONTS.000 gameplay message CELs.
 * HUD payloads load once; bounded CCB views batch the native panel in painter order.
 */

#include "font.h"

#include "game.h"
#include "level.h"
#include "native_nibble.h"
#include "world_glyph.h"
#include "assert.h"
#include "mem.h"
#include "stdio.h"
#include "string.h"

#define HUD_PANEL_FREQUENCY_BUCKETS 16U
#define HUD_DIGIT_OFFSET(id) ((id) * HUD_DIGIT_WORDS * HUD_DIGIT_ROWS)
#define HUD_WEAPON_OFFSET(weapon) (HUD_DIGIT_OFFSET(HUD_DIGIT_COUNT) + \
                                   ((weapon) * HUD_WEAPON_WORDS * HUD_WEAPON_ROWS))
#define HUD_ENERGY_OFFSET(color) (HUD_WEAPON_OFFSET(HUD_WEAPON_COUNT) + \
                                  ((color) * HUD_ENERGY_ROWS))
#define HUD_ENERGY_WORDS 16U

typedef struct FontPanel
  {
    const u8 *owner;
    u32 owner_bytes;
    const u8 *dictionary;
    const u8 *rows;
    const u8 *map;
  } FontPanel;

static FontPanel g_HUD_PANEL;
static IndexedCelBank g_HUD_BANK;
static IndexedCelList g_HUD_LIST;
static Item g_HUD_BITMAP;

// Queued messages share the proportional glyph walker below, not a composite R.
static
void
_tally_draw_text(Item bmp_, s32 x_, s32 y_, const char *text_, int right_);


static
IndexedCelMember
_hud_member(u32 index_)
{
  IndexedCelMember member;

  if(font_hud_member(&member, index_) != IndexedCelStatus_OK)
    game_asset_panic("Jazz/hud.bin", "required GDB3 original glyph");
  return member;
}


static
void
_hud_append(Item bmp_, u32 index_, s32 x_, s32 y_)
{
  IndexedCelMember member = _hud_member(index_);
  int scoped = (g_HUD_BITMAP != 0);

  if(!scoped)
    font_begin_hud(bmp_);
  assert(g_HUD_BITMAP == bmp_);
  LevelAppendIndexedView(&g_HUD_LIST, &member, x_, y_, 0, member.height, member.width);
  if(!scoped)
    font_end_hud();
}


static
void
_hud_append_view(Item bmp_, u32 index_, s32 x_, s32 y_,
                 u32 source_y_, u32 rows_, u32 width_)
{
  IndexedCelMember member = _hud_member(index_);
  int scoped = (g_HUD_BITMAP != 0);

  if(!scoped)
    font_begin_hud(bmp_);
  assert(g_HUD_BITMAP == bmp_);
  LevelAppendIndexedView(&g_HUD_LIST, &member, x_, y_, source_y_, rows_, width_);
  if(!scoped)
    font_end_hud();
}


static
u32
_font_be16(const u8 *bytes_)
{
  return (((u32)bytes_[0] << 8) | bytes_[1]);
}


static
u32
_font_be32(const u8 *bytes_)
{
  return ((_font_be16(bytes_) << 16) | _font_be16(bytes_ + 2));
}


static
int
_font_has_zero_padding(const u8 *bytes_, u32 count_)
{
  u32 n;

  for(n = 0; n < count_; n++)
    {
      if(bytes_[n] != 0U)
        return 0;
    }

  return 1;
}


static
IndexedCelStatus
_font_validate_panel_row(const FontPanel *panel_,
                         u32              first_,
                         u32              end_,
                         u32              dictionaries_)
{
  u32 position = first_;
  u32 column;
  u32 identity;

  for(column = 0; column < HUD_PANEL_WORDS; column++)
    {
      if(position >= end_)
        return IndexedCelStatus_FORMAT;
      identity = panel_->map[position++];
      if(identity >= 128U)
        {
          if(position >= end_)
            return IndexedCelStatus_FORMAT;
          identity = (((identity & 127U) << 8) | panel_->map[position++]);
          if(identity < 128U)
            return IndexedCelStatus_FORMAT;
        }

      if(identity >= dictionaries_)
        return IndexedCelStatus_FORMAT;
    }

  return ((position == end_) ? IndexedCelStatus_OK : IndexedCelStatus_FORMAT);
}


// Sixteen frequency counters are fixed64-byte metadata scratch, not a row or
// decoded panel buffer. Canonical admission never acquires another file owner.
static
void
_font_count_panel_identities(const FontPanel *panel_,
                             u32             map_bytes_,
                             u32             first_,
                             u32            *counts_)
{
  const u8 *map = panel_->map;
  const u8 *end = (map + map_bytes_);
  u32 identity;

  memset(counts_, 0, (HUD_PANEL_FREQUENCY_BUCKETS * sizeof(*counts_)));
  while(map < end)
    {
      identity = *map++;
      if(identity >= 128U)
        identity = (((identity & 127U) << 8) | *map++);
      if((identity >= first_) && ((identity - first_) < HUD_PANEL_FREQUENCY_BUCKETS))
        counts_[identity - first_]++;
    }
}


static
int
_font_has_unique_panel_pair(const FontPanel *panel_, u32 identity_, u32 pair_)
{
  u32 previous;

  for(previous = 0; previous < identity_; previous++)
    {
      if(_font_be32(panel_->dictionary + (previous * 4U)) == pair_)
        return 0;
    }

  return 1;
}


static
IndexedCelStatus
_font_validate_panel_dictionary(const FontPanel *panel_, u32 dictionaries_, u32 map_bytes_)
{
  u32 counts[HUD_PANEL_FREQUENCY_BUCKETS];
  u32 first;
  u32 identity;
  u32 count;
  u32 pair;
  u32 previous_count = (HUD_PANEL_WORDS * HUD_PANEL_ROWS);
  u32 previous_pair = 0;

  for(first = 0; first < dictionaries_; first += HUD_PANEL_FREQUENCY_BUCKETS)
    {
      _font_count_panel_identities(panel_, map_bytes_, first, counts);
      for(identity = first;
          (identity < dictionaries_) && ((identity - first) < HUD_PANEL_FREQUENCY_BUCKETS);
          identity++)
        {
          pair = _font_be32(panel_->dictionary + (identity * 4U));
          count = counts[identity - first];
          if((count == 0U) || (count > previous_count) ||
             ((identity != 0U) && (count == previous_count) && (pair <= previous_pair)) ||
             !_font_has_unique_panel_pair(panel_, identity, pair))
            return IndexedCelStatus_FORMAT;
          previous_count = count;
          previous_pair = pair;
        }
    }

  return IndexedCelStatus_OK;
}


static
IndexedCelStatus
_font_preflight_panel(FontPanel *out_, const u8 *bytes_, u32 size_)
{
  u32 dictionaries;
  u32 map_bytes;
  u32 map_offset;
  u32 first = 0;
  u32 end;
  u32 row;
  IndexedCelStatus status;

  if((size_ < HUD_PANEL_HEADER_BYTES) || (memcmp(bytes_, "QPN3", 4) != 0) ||
     (_font_be16(bytes_ + 4) != HUD_PANEL_WIDTH) ||
     (_font_be16(bytes_ + 6) != HUD_PANEL_ROWS) ||
     (_font_be16(bytes_ + 10) != HUD_PANEL_ROWS))
    return IndexedCelStatus_FORMAT;
  dictionaries = _font_be16(bytes_ + 8);
  map_bytes = _font_be32(bytes_ + 12);
  if((dictionaries == 0U) || (dictionaries > (HUD_PANEL_WORDS * HUD_PANEL_ROWS)) ||
     (map_bytes < (HUD_PANEL_WORDS * HUD_PANEL_ROWS)) ||
     (map_bytes > (HUD_PANEL_WORDS * HUD_PANEL_ROWS * 2U)))
    return IndexedCelStatus_FORMAT;
  map_offset = (HUD_PANEL_HEADER_BYTES + (dictionaries * 4U) + (HUD_PANEL_ROWS * 2U));
  if((map_offset > size_) || (map_bytes > (size_ - map_offset)) ||
     (size_ != ((map_offset + map_bytes + 3U) & ~3U)))
    return IndexedCelStatus_FORMAT;
  if(!_font_has_zero_padding((bytes_ + map_offset + map_bytes),
                             (size_ - map_offset - map_bytes)))
    return IndexedCelStatus_FORMAT;
  out_->dictionary = (bytes_ + HUD_PANEL_HEADER_BYTES);
  out_->rows = (out_->dictionary + (dictionaries * 4U));
  out_->map = (bytes_ + map_offset);
  for(row = 0; row < HUD_PANEL_ROWS; row++)
    {
      if(_font_be16(out_->rows + (row * 2U)) != first)
        return IndexedCelStatus_FORMAT;
      end = map_bytes;
      if((row + 1U) < HUD_PANEL_ROWS)
        end = _font_be16(out_->rows + ((row + 1U) * 2U));
      if((end <= first) || (end > map_bytes))
        return IndexedCelStatus_FORMAT;
      status = _font_validate_panel_row(out_, first, end, dictionaries);
      if(status != IndexedCelStatus_OK)
        return status;
      first = end;
    }

  return _font_validate_panel_dictionary(out_, dictionaries, map_bytes);
}


static
int
_font_has_glyph_geometry(const IndexedCelMember *member_, u32 identity_)
{
  if(identity_ < HUD_WEAPON_FIRST)
    return ((member_->width == (HUD_DIGIT_WORDS * 4U)) &&
            (member_->height == HUD_DIGIT_ROWS));
  if(identity_ < HUD_PAUSE_INDEX)
    return ((member_->width == (HUD_WEAPON_WORDS * 4U)) &&
            (member_->height == HUD_WEAPON_ROWS));
  if((identity_ >= HUD_ENERGY_FIRST) && (identity_ < HUD_NATIVE_PANEL_INDEX))
    return ((member_->width == 1U) && (member_->height == HUD_ENERGY_ROWS));
  if((identity_ >= HUD_NATIVE_CACHE_TEXT_FIRST) && (identity_ < HUD_NATIVE_TALLY_FIRST))
    return ((member_->width == 8U) && (member_->height == 8U));
  return 1;
}


static
IndexedCelStatus
_font_preflight_glyphs(const u8 *bytes_, u32 size_)
{
  IndexedCelMember member;
  const u8 *record;
  u32 ordinal;
  u32 identity;
  u32 offset;
  u32 size;
  u32 previous = (8U + (HUD_GLYPH_MEMBER_COUNT * 8U));

  if((size_ < previous) || (memcmp(bytes_, "GDB3", 4) != 0) ||
     (_font_be16(bytes_ + 4) != HUD_GLYPH_MEMBER_COUNT) ||
     (_font_be16(bytes_ + 6) != 0U))
    return IndexedCelStatus_FORMAT;
  for(ordinal = 0; ordinal < HUD_GLYPH_MEMBER_COUNT; ordinal++)
    {
      record = (bytes_ + 8U + (ordinal * 8U));
      offset = _font_be32(record);
      size = _font_be32(record + 4);
      if((offset != previous) || (offset > size_) || (size < 8U) ||
         ((size & 3U) != 0U) || (size > (size_ - offset)))
        return IndexedCelStatus_FORMAT;
      identity = ordinal;
      if(identity >= HUD_NATIVE_PANEL_INDEX)
        identity++;
      member.width = (u16)_font_be16(bytes_ + offset);
      member.height = (u16)_font_be16(bytes_ + offset + 2U);
      if(!_font_has_glyph_geometry(&member, identity))
        return IndexedCelStatus_FORMAT;
      previous = (offset + size);
    }

  return ((previous == size_) ? IndexedCelStatus_OK : IndexedCelStatus_FORMAT);
}


// unsigned long holds pointers on both the ARM32 target and LP64 host.
// Subtract addresses rather than forming potentially overflowing end pointers.
static
int
_font_ranges_disjoint(const void    *first_,
                      unsigned long first_bytes_,
                      const void    *second_,
                      unsigned long second_bytes_)
{
  unsigned long first = (unsigned long)first_;
  unsigned long second = (unsigned long)second_;

  if(first <= second)
    return ((second - first) >= first_bytes_);
  return ((first - second) >= second_bytes_);
}


Err
FontInit(void)
{
  u32 size;
  u8 *owner;

  if(g_HUD_BANK.bytes == NULL)
    {
      owner = (u8 *)GameLoadFile("Jazz/hud.bin", &size, MEMTYPE_VRAM);
      if(font_hud_bind(owner, size) != IndexedCelStatus_OK)
        game_asset_panic("Jazz/hud.bin", "HDB3 glyph and QPN3 panel admission");
    }
  return 0;
}


IndexedCelStatus
font_hud_bind(void *bytes_, u32 size_)
{
  u8 *bytes = (u8 *)bytes_;
  IndexedCelBank glyphs;
  FontPanel panel;
  IndexedCelStatus status;
  u32 glyph_bytes;
  u32 panel_offset;
  u32 panel_bytes;
  u32 glyph_end;

  if(g_HUD_BANK.bytes != NULL)
    return IndexedCelStatus_STATE;
  if((bytes == NULL) || (((unsigned long)bytes & 3U) != 0U))
    return IndexedCelStatus_ARG;
  if((size_ < HUD_BANK_HEADER_BYTES) || (size_ > HUD_BANK_CAPACITY) ||
     (memcmp(bytes, "HDB3", 4) != 0) ||
     (_font_be16(bytes + 4) != HUD_NATIVE_MEMBER_COUNT) ||
     (_font_be16(bytes + 6) != HUD_NATIVE_PANEL_INDEX) ||
     (_font_be32(bytes + 8) != HUD_BANK_HEADER_BYTES) ||
     (_font_be32(bytes + 24) != 0U) || (_font_be32(bytes + 28) != 0U))
    return IndexedCelStatus_FORMAT;
  glyph_bytes = _font_be32(bytes + 12);
  panel_offset = _font_be32(bytes + 16);
  panel_bytes = _font_be32(bytes + 20);
  if((glyph_bytes == 0U) || (glyph_bytes > (size_ - HUD_BANK_HEADER_BYTES)))
    return IndexedCelStatus_FORMAT;
  glyph_end = (HUD_BANK_HEADER_BYTES + glyph_bytes);
  if((panel_offset != ((glyph_end + 3U) & ~3U)) || (panel_offset > size_) ||
     (panel_bytes != (size_ - panel_offset)))
    return IndexedCelStatus_FORMAT;
  if(!_font_has_zero_padding((bytes + glyph_end), (panel_offset - glyph_end)))
    return IndexedCelStatus_FORMAT;
  status = _font_preflight_panel(&panel, (bytes + panel_offset), panel_bytes);
  if(status != IndexedCelStatus_OK)
    return status;
  status = _font_preflight_glyphs((bytes + HUD_BANK_HEADER_BYTES), glyph_bytes);
  if(status != IndexedCelStatus_OK)
    return status;
  status = indexed_cel_bind(&glyphs,
                            (bytes + HUD_BANK_HEADER_BYTES),
                            glyph_bytes,
                            "GDB3",
                            HUD_GLYPH_MEMBER_COUNT);
  if(status != IndexedCelStatus_OK)
    return status;
  panel.owner = bytes;
  panel.owner_bytes = size_;
  g_HUD_PANEL = panel;
  g_HUD_BANK = glyphs;
  return IndexedCelStatus_OK;
}


IndexedCelStatus
font_hud_member(IndexedCelMember *out_, u32 member_)
{
  if(out_ == NULL)
    return IndexedCelStatus_ARG;
  memset(out_, 0, sizeof(*out_));
  if(g_HUD_BANK.bytes == NULL)
    return IndexedCelStatus_STATE;
  if(member_ >= HUD_NATIVE_MEMBER_COUNT)
    return IndexedCelStatus_ARG;
  if(member_ == HUD_NATIVE_PANEL_INDEX)
    return IndexedCelStatus_ABSENT;
  if(member_ > HUD_NATIVE_PANEL_INDEX)
    member_--;
  return indexed_cel_member(&g_HUD_BANK, out_, member_);
}


const IndexedCelBank *
font_world_glyph_bank(void)
{
  return &g_HUD_BANK;
}


// Each plane follows the original IDs, without the pause/message members.
static
u32
_hud_overlay_offset(u32 identity_)
{
  if(identity_ < HUD_WEAPON_FIRST)
    return HUD_DIGIT_OFFSET(identity_);
  if(identity_ < HUD_PAUSE_INDEX)
    return HUD_WEAPON_OFFSET(identity_ - HUD_WEAPON_FIRST);
  return HUD_ENERGY_OFFSET(identity_ - HUD_ENERGY_FIRST);
}


static
int
_font_decode_overlay(const IndexedCelMember *member_, u16 *low_, u16 *high_)
{
  IndexedCelLayer layer;
  IndexedCelRow row;
  IndexedCelPacket packet;
  u32 pitch = ((member_->width + 3U) >> 2);
  u32 covered = 0;
  u32 n;
  u32 offset;
  u32 y;
  u32 x;
  u32 pixel;
  u32 index;
  u32 word;
  u32 shift;

  // The immutable GDB3 bind already proved disjoint layers. Counting coded
  // pixels while decoding proves there are no holes, even when index zero
  // is covered. Never treat a zero nibble or packet padding as coverage.
  for(n = 0; n < member_->layer_count; n++)
    {
      if(indexed_cel_layer(member_, &layer, n) != IndexedCelStatus_OK)
        return 0;
      offset = 0;
      for(y = 0; y < member_->height; y++)
        {
          if(indexed_cel_row_init(&row, (layer.pdat + offset),
                                  (layer.pdat_bytes - offset), member_->width) != IndexedCelStatus_OK)
            return 0;
          offset += row.row_bytes;
          while(row.column < row.width)
            {
              x = row.column;
              if(indexed_cel_packet_next(&row, &packet) != IndexedCelStatus_OK)
                return 0;
              if((packet.kind == IndexedCel_PACKET_SKIP) ||
                 (packet.kind == IndexedCel_PACKET_EOL))
                continue;
              covered += packet.count;
              for(pixel = 0; pixel < packet.count; pixel++, x++)
                {
                  index = ((layer.group * 32U) +
                           indexed_cel_packet_value(&packet,
                             ((packet.kind == IndexedCel_PACKET_REPEAT) ? 0 : pixel)));
                  word = ((y * pitch) + (x >> 2));
                  shift = ((x & 3U) * 4U);
                  low_[word] |= (u16)((index & 15U) << shift);
                  high_[word] |= (u16)((index >> 4) << shift);
                }
            }
        }
      if(offset != layer.pdat_bytes)
        return 0;
    }
  return (covered == ((u32)member_->width * member_->height));
}


int
font_decode_hud_overlays(FontHudWords *out_, u16 *words_,
                         const struct NativeNibble *history_,
                         const IndexedCelBank *sprites_)
{
  IndexedCelMember member;
  u16 *high_words;
  u32 identity;
  u32 first;
  u32 row;

  if((g_HUD_BANK.bytes == NULL) || (words_ == NULL) ||
     (history_->shadow == NULL) || (history_->high == NULL) ||
     (((unsigned long)words_ & 3U) != 0U))
    return 0;
  // The Level's LOW4 includes its scratch owner; HIGH4 is an earlier atlas
  // slice. Original glyph members must not be submitted as sprites or read
  // back through the live BB08 cache alias.
  if(!_font_ranges_disjoint(words_, HUD_OVERLAY_BYTES, g_HUD_PANEL.owner,
                            g_HUD_PANEL.owner_bytes) ||
     !_font_ranges_disjoint(words_, HUD_OVERLAY_BYTES, history_->shadow,
                            NativeNibble_STORAGE_BYTES) ||
     !_font_ranges_disjoint(words_, HUD_OVERLAY_BYTES, history_->high,
                            NativeNibble_HIGH_BYTES) ||
     !_font_ranges_disjoint(history_->shadow, NativeNibble_STORAGE_BYTES,
                            history_->high, NativeNibble_HIGH_BYTES) ||
     !_font_ranges_disjoint(g_HUD_PANEL.owner, g_HUD_PANEL.owner_bytes,
                            history_->shadow, NativeNibble_STORAGE_BYTES) ||
     !_font_ranges_disjoint(g_HUD_PANEL.owner, g_HUD_PANEL.owner_bytes,
                            history_->high, NativeNibble_HIGH_BYTES) ||
     ((sprites_->bytes != NULL) &&
      (!_font_ranges_disjoint(g_HUD_PANEL.owner, g_HUD_PANEL.owner_bytes,
                             sprites_->bytes, sprites_->size) ||
       !_font_ranges_disjoint(words_, HUD_OVERLAY_BYTES, sprites_->bytes, sprites_->size))) ||
     ((history_->cache_owner != NULL) &&
      !_font_ranges_disjoint(g_HUD_PANEL.owner, g_HUD_PANEL.owner_bytes,
                             history_->cache_owner, 1U)))
    return 0;
  high_words = (words_ + HUD_OVERLAY_PLANE_WORDS);
  memset(words_, 0, HUD_OVERLAY_BYTES);
  for(identity = 0; identity < HUD_NATIVE_PANEL_INDEX; identity++)
    {
      if((identity >= HUD_PAUSE_INDEX) && (identity < HUD_ENERGY_FIRST))
        continue;
      first = _hud_overlay_offset(identity);
      if((font_hud_member(&member, identity) != IndexedCelStatus_OK) ||
         !_font_has_glyph_geometry(&member, identity) ||
         !_font_decode_overlay(&member, (words_ + first), (high_words + first)))
        return 0;
      // X repetition of the actual lane zero, independently for every row.
      if(identity >= HUD_ENERGY_FIRST)
        for(row = first; row < (first + HUD_ENERGY_ROWS); row++)
          {
            words_[row] = (u16)(words_[row] * 0x1111U);
            high_words[row] = (u16)(high_words[row] * 0x1111U);
          }
    }
  out_->low = history_->shadow;
  out_->high = history_->high;
  out_->glyphs = words_;
  return 1;
}


IndexedCelStatus
font_panel_copy(u16 *low_, u16 *high_, u32 capacity_words_,
                 u32 stride_words_, u32 visible_words_)
{
  const u8 *map;
  const u8 *pair;
  u32 row;
  u32 column;
  u32 identity;
  unsigned long bytes;

  if(g_HUD_BANK.bytes == NULL)
    return IndexedCelStatus_STATE;
  if((low_ == NULL) || (high_ == NULL) ||
     ((((unsigned long)low_ | (unsigned long)high_) & 1U) != 0U) ||
     (visible_words_ == 0U) || (visible_words_ > HUD_PANEL_WORDS) ||
     (stride_words_ < visible_words_) || (capacity_words_ < visible_words_) ||
     (capacity_words_ > 0x7fffffffU))
    return IndexedCelStatus_ARG;
  if(stride_words_ > ((capacity_words_ - visible_words_) / (HUD_PANEL_ROWS - 1U)))
    return IndexedCelStatus_ARG;
  bytes = ((unsigned long)capacity_words_ * sizeof(*low_));
  if(!_font_ranges_disjoint(low_, bytes, high_, bytes) ||
     !_font_ranges_disjoint(low_, bytes, g_HUD_PANEL.owner, g_HUD_PANEL.owner_bytes) ||
     !_font_ranges_disjoint(high_, bytes, g_HUD_PANEL.owner, g_HUD_PANEL.owner_bytes) ||
     !_font_ranges_disjoint(low_, bytes, &g_HUD_PANEL, sizeof(g_HUD_PANEL)) ||
     !_font_ranges_disjoint(high_, bytes, &g_HUD_PANEL, sizeof(g_HUD_PANEL)) ||
     !_font_ranges_disjoint(low_, bytes, &g_HUD_BANK, sizeof(g_HUD_BANK)) ||
     !_font_ranges_disjoint(high_, bytes, &g_HUD_BANK, sizeof(g_HUD_BANK)))
    return IndexedCelStatus_ARG;
  // All84 IDs/row were admitted before publication. Prefix copies read exactly
  // visible_words IDs, but the next row always starts at its immutable offset.
  // Portable BE loads produce numeric plane words, not host-byte-normalized data.
  assert(g_HUD_PANEL.owner != NULL);
  for(row = 0; row < HUD_PANEL_ROWS; row++)
    {
      map = (g_HUD_PANEL.map + _font_be16(g_HUD_PANEL.rows + (row * 2U)));
      for(column = 0; column < visible_words_; column++)
        {
          identity = *map++;
          if(identity >= 128U)
            identity = (((identity & 127U) << 8) | *map++);
          pair = (g_HUD_PANEL.dictionary + (identity * 4U));
          low_[column] = (u16)_font_be16(pair);
          high_[column] = (u16)_font_be16(pair + 2);
        }

      if((row + 1U) < HUD_PANEL_ROWS)
        {
          low_ += stride_words_;
          high_ += stride_words_;
        }
    }

  return IndexedCelStatus_OK;
}


void
font_begin_hud(Item bmp_)
{
  assert(g_HUD_BANK.bytes != NULL);
  assert(bmp_ > 0);
  assert(g_HUD_BITMAP == 0);
  g_HUD_BITMAP = bmp_;
  LevelBeginIndexedList(&g_HUD_LIST, bmp_);
}


int
font_hud_active(void)
{
  return (g_HUD_BITMAP > 0);
}


void
font_end_hud(void)
{
  assert(g_HUD_BITMAP > 0);
  LevelEndIndexedList(&g_HUD_LIST);
  g_HUD_BITMAP = 0;
}


static
u32
_hud_overlay_target(s32 x_, s32 y_)
{
  return (((u32)(y_ - GAME_VIEW_H) * HUD_PANEL_WORDS) + ((u32)x_ >> 2));
}


static
void
_hud_store_digit(const FontHudWords *words_, u32 identity_, u32 target_)
{
  const u16 *source_low = (words_->glyphs + HUD_DIGIT_OFFSET(identity_));
  const u16 *source_high = (source_low + HUD_OVERLAY_PLANE_WORDS);
  u16 *low = (words_->low + target_);
  u16 *high = (words_->high + target_);
  u32 row;

  for(row = 0; row < HUD_DIGIT_ROWS; row++)
    {
      low[0] = source_low[0];
      low[1] = source_low[1];
      high[0] = source_high[0];
      high[1] = source_high[1];
      source_low += HUD_DIGIT_WORDS;
      source_high += HUD_DIGIT_WORDS;
      low += HUD_PANEL_WORDS;
      high += HUD_PANEL_WORDS;
    }
}


static
void
_hud_store_weapon_rows(const FontHudWords *words_, u32 weapon_, u32 target_,
                        u32 source_row_, u32 rows_)
{
  const u16 *source_low = (words_->glyphs + HUD_WEAPON_OFFSET(weapon_) +
                           (source_row_ * HUD_WEAPON_WORDS));
  const u16 *source_high = (source_low + HUD_OVERLAY_PLANE_WORDS);
  u16 *low = (words_->low + target_);
  u16 *high = (words_->high + target_);
  u32 row;

  for(row = 0; row < rows_; row++)
    {
      memcpy(low, source_low, (HUD_WEAPON_WORDS * sizeof(*low)));
      memcpy(high, source_high, (HUD_WEAPON_WORDS * sizeof(*high)));
      source_low += HUD_WEAPON_WORDS;
      source_high += HUD_WEAPON_WORDS;
      low += HUD_PANEL_WORDS;
      high += HUD_PANEL_WORDS;
    }
}


static
void
_hud_store_energy(const FontHudWords *words_, u32 target_, u32 width_, u32 palette_)
{
  const u16 *back = (words_->glyphs + HUD_ENERGY_OFFSET(0));
  const u16 *front = (words_->glyphs + HUD_ENERGY_OFFSET(palette_));
  u16 *low = (words_->low + target_);
  u16 *high = (words_->high + target_);
  u32 full = (width_ >> 2);
  u32 mask = ((1U << ((width_ & 3U) * 4U)) - 1U);
  u32 row;
  u32 quad;
  u32 back_low;
  u32 back_high;
  u32 front_low;
  u32 front_high;

  // Every row writes all16 words. At most one word combines the two
  // opaque glyphs; with a zero mask that word is wholly background.
  for(row = 0; row < HUD_ENERGY_ROWS; row++)
    {
      back_low = back[row];
      back_high = back[HUD_OVERLAY_PLANE_WORDS + row];
      front_low = front[row];
      front_high = front[HUD_OVERLAY_PLANE_WORDS + row];
      for(quad = 0; quad < full; quad++)
        {
          low[quad] = (u16)front_low;
          high[quad] = (u16)front_high;
        }
      low[quad] = (u16)((front_low & mask) | (back_low & ~mask));
      high[quad] = (u16)((front_high & mask) | (back_high & ~mask));
      for(quad++; quad < HUD_ENERGY_WORDS; quad++)
        {
          low[quad] = (u16)back_low;
          high[quad] = (u16)back_high;
        }
      low += HUD_PANEL_WORDS;
      high += HUD_PANEL_WORDS;
    }
}


static
void
_hud_draw_digits(Item bmp_, s32 x_, s32 y_, const u8 *identities_, int count_,
                  const FontHudWords *words_)
{
  int index;
  u32 target;

  if(words_ != NULL)
    {
      target = _hud_overlay_target(x_, y_);
      for(index = 0; index < count_; index++, target += HUD_DIGIT_WORDS)
        _hud_store_digit(words_, identities_[index], target);
      return;
    }

  for(index = 0; index < count_; index++)
    _hud_append(bmp_, identities_[index], (x_ + (index * 8)), y_);
}


void
font_draw_hud_number(Item bmp_, s32 x_, s32 y_, u32 value_, int digits_,
                      const FontHudWords *words_)
{
  int index;
  u8 digits[HUD_WEAPON_ROWS];

  assert((digits_ > 0) && (digits_ <= HUD_WEAPON_ROWS));
  for(index = (digits_ - 1); index >= 0; index--)
    {
      digits[index] = (u8)((value_ % 10U) + 1U);
      value_ /= 10U;
    }

  _hud_draw_digits(bmp_, x_, y_, digits, digits_, words_);
}


void
font_draw_hud_ammo(Item bmp_, s32 panel_y_, int ammo_, const FontHudWords *words_)
{
  static const u8 infinite_ammo[3] = {11, 12, 0};
  s32 y = (panel_y_ + 20);

  assert(bmp_ > 0);

  if(ammo_ >= 0)
    {
      font_draw_hud_number(bmp_, 224, y, (u32)ammo_, 3, words_);
      return;
    }

  _hud_draw_digits(bmp_, 224, y, infinite_ammo, 3, words_);
}


void
font_draw_hud_weapon(Item bmp_, s32 panel_y_, const u16 *rows_, u32 head_,
                      const FontHudWords *words_)
{
  u32 row;
  u32 ring = head_;
  u32 identity;
  u32 weapon;
  u32 source_row;
  s32 y = (panel_y_ + 3);
  u32 target = (words_ ? _hud_overlay_target(248, y) : 0);

  assert((rows_ != NULL) && (head_ < HUD_WEAPON_ROWS));
  identity = rows_[head_];
  weapon = (identity >> HUD_WEAPON_ID_SHIFT);
  assert(weapon < HUD_WEAPON_COUNT);
  if((identity & HUD_WEAPON_ROW_MASK) == 0U)
    {
      if(words_ != NULL)
        _hud_store_weapon_rows(words_, weapon, target, 0, HUD_WEAPON_ROWS);
      else
        _hud_append(bmp_, (HUD_WEAPON_FIRST + weapon), 248, y);
      return;
    }

  for(row = 0; row < HUD_WEAPON_ROWS; row++)
    {
      identity = rows_[ring];
      weapon = (identity >> HUD_WEAPON_ID_SHIFT);
      source_row = (identity & HUD_WEAPON_ROW_MASK);
      assert((weapon < HUD_WEAPON_COUNT) && (source_row < HUD_WEAPON_ROWS));
      if(words_ != NULL)
        {
          _hud_store_weapon_rows(words_, weapon, target, source_row, 1);
          target += HUD_PANEL_WORDS;
        }
      else
        _hud_append_view(bmp_, (HUD_WEAPON_FIRST + weapon), 248,
                         (y + (s32)row), source_row, 1, (HUD_WEAPON_WORDS * 4U));
      ring++;
      if(ring == HUD_WEAPON_ROWS)
        ring = 0;
    }
}


void
font_draw_hud_energy(Item bmp_, s32 panel_y_, int width_, int color_,
                      const FontHudWords *words_)
{
  int palette;
  s32 y = (panel_y_ + 20);

  assert((width_ >= 0) && (width_ <= 63));
  palette = 0;
  if(color_ == 24)
    palette = 1;
  else if(color_ == 17)
    palette = 2;
  else if(color_ == 80)
    palette = 3;
  else if((color_ >= 32) && (color_ <= 47))
    palette = (4 + (color_ - 32));

  if(words_ != NULL)
    {
      _hud_store_energy(words_, _hud_overlay_target(20, y), (u32)width_, (u32)palette);
      return;
    }

  _hud_append_view(bmp_, HUD_ENERGY_FIRST, 20, y, 0, HUD_ENERGY_ROWS,
                   (HUD_ENERGY_WORDS * 4U));
  if(width_ != 0)
    _hud_append_view(bmp_, (u32)(HUD_ENERGY_FIRST + palette), 20,
                     y, 0, HUD_ENERGY_ROWS, (u32)width_);
}


void
font_draw_pause(Item bmp_)
{
  assert(g_HUD_BITMAP == 0);
  font_begin_hud(bmp_);
  _tally_draw_text(bmp_, 112, 30, "PAUSE", 0);
  font_end_hud();
}


void
font_draw_demo(Item bmp_)
{
  assert(g_HUD_BITMAP == 0);
  font_begin_hud(bmp_);
  _tally_draw_text(bmp_, 124, 10, "DEMO", 0);
  font_end_hud();
}


void
font_draw_game_message(FontGameMessage *out_, Item bmp_, int message_, s32 y_)
{
  static const char *const messages[HUD_MESSAGE_COUNT] =
    {
      "GET READY",
      "TIME UP"
    };

  assert(out_ != NULL);
  assert((message_ >= 0) && (message_ < HUD_MESSAGE_COUNT));
  assert(g_HUD_BITMAP == 0);
  out_->packed = _hud_member((u32)(HUD_MESSAGE_FIRST + message_));
  // Native5:2534 centers once, then publishes one queue entry per nonspace.
  out_->x = ((40 - (out_->packed.width >> 3)) * 4);
  font_begin_hud(bmp_);
  _tally_draw_text(bmp_, out_->x, y_, messages[message_], 0);
  font_end_hud();
}


static
int
_tally_glyph(u8 character_)
{
  if((character_ >= 'A') && (character_ <= 'Z'))
    return (character_ - 'A');
  if((character_ >= 'a') && (character_ <= 'z'))
    return (character_ - 'a');
  if((character_ >= '0') && (character_ <= '9'))
    return ((character_ - '0') + 26);
  return ((character_ == '%') ? 36 : -1);
}


static
void
_tally_draw_text(Item bmp_, s32 x_, s32 y_, const char *text_, int right_)
{
  IndexedCelMember member;
  s32 width;
  int glyph;
  int index = (right_ ? ((int)strlen(text_) - 1) : 0);
  int step = (right_ ? -1 : 1);

  assert(g_HUD_BITMAP == bmp_);

  while((index >= 0) && (text_[index] != 0))
    {
      glyph = _tally_glyph((u8)text_[index]);
      width = 16;
      if(glyph >= 0)
        {
          member = _hud_member((u32)(HUD_NATIVE_TALLY_FIRST + glyph));
          width = member.width;
        }
      if(right_)
        x_ -= width;
      if(glyph >= 0)
        LevelAppendWorldGlyph(&g_HUD_LIST, &member, x_, y_, (u32)glyph);

      if(!right_)
        x_ += width;
      index += step;
    }
}


static
void
_tally_draw_labels(Item bmp_, s32 camera_x_)
{
  static const char *const labels[5] =
    {
      "Time ",
      "enemies",
      "items",
      "perfect",
      "score"
    };
  static const s32 rows[5] =
    {
      40,
      60,
      80,
      100,
      140
    };
  s32 x = ((((camera_x_ + 10) / 4) * 4) - (camera_x_ & ~3));
  u32 index;

  for(index = 0; index < 5; index++)
    _tally_draw_text(bmp_, x, rows[index], labels[index], 0);
}


static
void
_tally_draw_values(Item bmp_, s32 camera_x_, const NativeTallyView *view_)
{
  char number[32];
  s32 right = ((((camera_x_ + 286) / 4) * 4) - (camera_x_ & ~3));
  s32 percent_right = ((((camera_x_ + 310) / 4) * 4) - (camera_x_ & ~3));

  sprintf(number, "%d", (int)((view_->phase == 3) ? 0 : view_->time));
  _tally_draw_text(bmp_, right, 44, number, 1);
  sprintf(number, "%d%%", (int)view_->enemies);
  _tally_draw_text(bmp_, percent_right, 64, number, 1);
  sprintf(number, "%d%%", (int)view_->items);
  _tally_draw_text(bmp_, percent_right, 84, number, 1);
  sprintf(number, "%d", (int)((view_->phase == 3) ? 0 : view_->perfect));
  _tally_draw_text(bmp_, right, 104, number, 1);
  if(view_->score == 0)
    strcpy(number, "0");
  else
    sprintf(number, "%6d0", (int)view_->score);
  _tally_draw_text(bmp_, right, 144, number, 1);
}


void
font_draw_native_tally_values(Item bmp_, s32 camera_x_, const NativeTallyView *view_)
{
  assert((view_ != NULL) && ((view_->phase == 2) || (view_->phase == 3)));
  font_begin_hud(bmp_);
  _tally_draw_values(bmp_, camera_x_, view_);
  font_end_hud();
}


void
font_draw_native_tally_labels(Item bmp_, s32 camera_x_, const NativeTallyView *view_)
{
  assert((view_ != NULL) && ((view_->phase == 2) || (view_->phase == 3)));
  font_begin_hud(bmp_);
  _tally_draw_labels(bmp_, camera_x_);
  font_end_hud();
}
