// Exercises public HUD admission before FontInit and genuine published consumers.
// Diagnostic buffers borrow the unloaded atlas; no production owner is replaced.

enum
  {
    HudFixture_ROWS = 32,
    HudFixture_QUADS = 84,
    HudFixture_STRIDE = 88,
    HudFixture_WORDS = (HudFixture_ROWS * HudFixture_STRIDE),
    HudFixture_GUARDED_WORDS = (HudFixture_WORDS + 2),
    HudFixture_UNCOVERED = 256,
    HudFixture_SENTINEL = 0xA55A,
    HudFixture_ROW_PIXELS = 2048
  };

static
u32
_hud_fixture_be16(const u8 *bytes_)
{
  return (((u32)bytes_[0] << 8) | bytes_[1]);
}


static
u32
_hud_fixture_be32(const u8 *bytes_)
{
  return ((_hud_fixture_be16(bytes_) << 16) | _hud_fixture_be16(bytes_ + 2));
}


static
void
_hud_fixture_put32(u8 *bytes_, u32 value_)
{
  bytes_[0] = (u8)(value_ >> 24);
  bytes_[1] = (u8)(value_ >> 16);
  bytes_[2] = (u8)(value_ >> 8);
  bytes_[3] = (u8)value_;
}


// All edits target a fresh copy of the real owner, never already-fixed CCBs.
static
void
_hud_fixture_damage(u8 *bytes_, u32 variant_)
{
  u8 *panel = (bytes_ + _hud_fixture_be32(bytes_ + 16));
  u32 count = _hud_fixture_be16(panel + 8);
  u8 *rows = (panel + 16U + (count * 4U));
  u8 *map = (rows + (HudFixture_ROWS * 2U));

  switch(variant_)
    {
    case 0: memcpy(bytes_, "HDB2", 4); break;
    case 1: bytes_[5] = 119; break;
    case 2: bytes_[7] = 41; break;
    case 3: _hud_fixture_put32(bytes_ + 8, 33); break;
    case 4: _hud_fixture_put32(bytes_ + 12, 0xFFFFFFFFU); break;
    case 5: _hud_fixture_put32(bytes_ + 16, 0xFFFFFFFCU); break;
    case 6: _hud_fixture_put32(bytes_ + 20, 0xFFFFFFFFU); break;
    case 7: bytes_[27] = 1; break;
    case 8: bytes_[31] = 1; break;
    case 9: memcpy(bytes_ + 32, "HDB2", 4); break;
    case 10: bytes_[37] = 120; break;
    case 11: memcpy(panel, "QPN2", 4); break;
    case 12: panel[5] = 64; break;
    case 13: panel[7] = 31; break;
    case 14: panel[8] = 0; panel[9] = 0; break;
    case 15: panel[8] = 0x0A; panel[9] = 0x81; break;
    case 16: panel[11] = 31; break;
    case 17: _hud_fixture_put32(panel + 12, 0xFFFFFFFFU); break;
    case 18: rows[1] = 1; break;
    case 19: rows[2] = 0; rows[3] = 0; break;
    case 20: rows[62] = 255; rows[63] = 255; break;
    case 21: map[0] = 128; map[1] = 0; break;
    case 22: map[0] = 255; map[1] = 255; break;
    case 23: rows[2] = 0; rows[3] = 1; map[0] = 128; break;
    case 25: memcpy(panel + 20, panel + 16, 4); break;
    case 26:
      count = 0;
      while(count < _hud_fixture_be32(panel + 12))
        {
          if(map[count] >= 128U)
            {
              count += 2;
              continue;
            }

          if(map[count] == 0U)
            map[count] = 1;
          count++;
        }

      break;
    default: rows[3]--; break;
    }
}


static
void
_hud_fixture_require_unpublished(void)
{
  IndexedCelMember member;
  u16 low = HudFixture_SENTINEL;
  u16 high = HudFixture_SENTINEL;

  _require(font_hud_member(&member, 0) == IndexedCelStatus_STATE,
           "failed HUD admission never publishes a glyph directory");
  _require(font_panel_copy(&low, &high, 1, 1, 1) == IndexedCelStatus_STATE,
           "failed HUD admission never publishes a panel decoder");
  _require((low == HudFixture_SENTINEL) && (high == HudFixture_SENTINEL),
           "unpublished copy fails before either destination write");
}


//129 used dictionary IDs create exactly three genuine alignment-padding bytes.
// The GDB3 region still contains the copied119 genuine source glyphs.
static
void
_hud_fixture_invalid_padding(u8 *bytes_)
{
  u32 panel_at = _hud_fixture_be32(bytes_ + 16);
  u8 *panel = (bytes_ + panel_at);
  u8 *rows = (panel + 16U + (129U * 4U));
  u8 *map = (rows + (HudFixture_ROWS * 2U));
  u32 position = 0;
  u32 quad;
  u32 row;
  u32 id;
  u32 size;

  memset(panel, 0, 3288);
  memcpy(panel, "QPN3", 4);
  _hud_fixture_put32(panel + 4, ((336U << 16) | HudFixture_ROWS));
  _hud_fixture_put32(panel + 8, ((129U << 16) | HudFixture_ROWS));
  _hud_fixture_put32(panel + 12, 2689);
  for(id = 0; id < 129; id++)
    _hud_fixture_put32((panel + 16U + (id * 4U)), id);
  for(row = 0; row < HudFixture_ROWS; row++)
    {
      rows[(row * 2U)] = (u8)(position >> 8);
      rows[((row * 2U) + 1U)] = (u8)position;
      for(quad = 0; quad < HudFixture_QUADS; quad++)
        {
          id = ((row * HudFixture_QUADS) + quad);
          if(id >= 129U)
            id = 0;
          if(id >= 128U)
            map[position++] = 128;
          map[position++] = (u8)id;
        }
    }

  _require(position == 2689U, "authored native padding fixture has exact map extent");
  _hud_fixture_put32(bytes_ + 20, 3288);
  size = (panel_at + 3288U);
  _require((size + 4U) <= HUD_BANK_CAPACITY, "padding fixture remains within the real owner");
  panel[3287] = 1;
  _require(font_hud_bind(bytes_, size) == IndexedCelStatus_FORMAT,
           "real C admission rejects nonzero final QPN3 alignment padding");
  _hud_fixture_require_unpublished();
  panel[3287] = 0;
  memset(panel + 3288, 0, 4);
  _hud_fixture_put32(bytes_ + 20, 3292);
  _require(font_hud_bind(bytes_, (size + 4U)) == IndexedCelStatus_FORMAT,
           "real C admission rejects excess zero QPN3 padding");
  _hud_fixture_require_unpublished();
}


static
void
_hud_fixture_prepublication(void)
{
  u8 *original;
  u8 *scratch = g_LEVEL_ATLAS_OWNER;
  u32 size;
  u32 variant;
  u32 truncated;

  _require((scratch != NULL) && (g_TILE_PALETTE.source == NULL),
           "HUD malformed owners exclusively borrow the unloaded atlas");
  original = (u8 *)GameLoadFile("Jazz/hud.bin", &size, MEMTYPE_DRAM);
  _require((size <= HUD_BANK_CAPACITY) && (size <= LEVEL_ATLAS_CAPACITY_BYTES),
           "fresh real HDB3 wire fits its existing owner and diagnostic atlas");
  _hud_fixture_require_unpublished();
  _require(font_hud_bind(NULL, size) == IndexedCelStatus_ARG,
           "public HUD binder rejects a missing owner");
  _require(font_hud_bind(scratch + 1, size) == IndexedCelStatus_ARG,
           "public HUD binder rejects an unaligned owner");
  for(variant = 0; variant < 27; variant++)
    {
      memcpy(scratch, original, size);
      _hud_fixture_damage(scratch, variant);
      _require(font_hud_bind(scratch, size) == IndexedCelStatus_FORMAT,
               "real C admission rejects malformed wrapper/dictionary/rows/IDs/geometry");
      _hud_fixture_require_unpublished();
    }

  for(truncated = 0; truncated < 33; truncated++)
    {
      memcpy(scratch, original, size);
      _require(font_hud_bind(scratch, truncated) == IndexedCelStatus_FORMAT,
               "every incomplete HDB3 header fails before publication");
      _hud_fixture_require_unpublished();
    }

  memcpy(scratch, original, size);
  _require(font_hud_bind(scratch, (size - 1U)) == IndexedCelStatus_FORMAT,
           "truncated real owner fails before publication");
  _require(font_hud_bind(scratch, (HUD_BANK_CAPACITY + 1U)) == IndexedCelStatus_FORMAT,
           "oversized owner fails before any out-of-owner read");
  _hud_fixture_require_unpublished();
  memcpy(scratch, original, size);
  _hud_fixture_invalid_padding(scratch);
  UnloadFile(original);
}


// Decode one genuine glyph row through the real retained coded6 packet API.
static
void
_hud_fixture_glyph_row(u16 *pixels_, const IndexedCelMember *member_, u32 *offsets_)
{
  IndexedCelLayer layer;
  IndexedCelRow row;
  IndexedCelPacket packet;
  u32 group;
  u32 column;
  u32 x;

  for(x = 0; x < member_->width; x++)
    pixels_[x] = HudFixture_UNCOVERED;
  for(group = 0; group < member_->layer_count; group++)
    {
      _require(indexed_cel_layer(member_, &layer, group) == IndexedCelStatus_OK,
               "all genuine C6 glyph layers remain accessible");
      _require(indexed_cel_row_init(&row,
                                    (layer.pdat + offsets_[group]),
                                    (layer.pdat_bytes - offsets_[group]),
                                    member_->width) == IndexedCelStatus_OK,
               "genuine C6 row has a bounded packet extent");
      column = 0;
      while(column < member_->width)
        {
          _require(indexed_cel_packet_next(&row, &packet) == IndexedCelStatus_OK,
                   "real C6 packet walker admits every retained glyph pixel");
          if(packet.kind == IndexedCel_PACKET_EOL)
            break;
          for(x = 0; x < packet.count; x++)
            {
              if(packet.kind != IndexedCel_PACKET_SKIP)
                {
                  _require(pixels_[(column + x)] == HudFixture_UNCOVERED,
                           "genuine HUD glyph coverage stays disjoint");
                  pixels_[(column + x)] = (u16)((layer.group * 32U) +
                                               indexed_cel_packet_value(&packet, x));
                }
            }

          column += packet.count;
        }

      offsets_[group] += row.row_bytes;
    }
}


static
void
_hud_fixture_glyph_source(const u8 *source_, u32 id_, u16 *pixels_)
{
  IndexedCelMember member;
  const u8 *record = (source_ + 16U + (id_ * 12U));
  const u8 *indices = (source_ + _hud_fixture_be32(record));
  u32 offsets[8];
  u32 row;
  u32 x;
  u32 expected;
  int keyed = ((id_ == 19U) || (id_ == 20U) || (id_ == 21U) || (id_ >= 83U));

  memset(offsets, 0, sizeof(offsets));
  _require(font_hud_member(&member, id_) == IndexedCelStatus_OK,
           "all119 genuine glyphs map from original IDs, including both sides of42");
  _require((member.width == _hud_fixture_be16(record + 4)) &&
           (member.height == _hud_fixture_be16(record + 6)) &&
           (member.width <= HudFixture_ROW_PIXELS),
           "genuine C6 glyph geometry matches the unchanged HIX2 source");
  for(row = 0; row < member.height; row++)
    {
      _hud_fixture_glyph_row(pixels_, &member, offsets);
      for(x = 0; x < member.width; x++)
        {
          expected = indices[((row * member.width) + x)];
          if(keyed && (expected == 128U))
            expected = HudFixture_UNCOVERED;
          _require(pixels_[x] == expected,
                   "every glyph index and transparent coverage matches original HIX2");
        }
    }
}


static
void
_hud_fixture_panel_source(const u8 *source_, u16 *low_, u16 *high_, u32 visible_)
{
  const u8 *record = (source_ + 16U + (42U * 12U));
  const u8 *indices = (source_ + _hud_fixture_be32(record));
  u32 row;
  u32 quad;
  u32 pixel;
  u32 address;
  u32 value;

  _require((_hud_fixture_be16(record + 4) == 336U) &&
           (_hud_fixture_be16(record + 6) == HudFixture_ROWS),
           "real panel source retains all336 columns and32 rows");
  _require(font_panel_copy((low_ + 1),
                           (high_ + 1),
                           HudFixture_WORDS,
                           HudFixture_STRIDE,
                           visible_) == IndexedCelStatus_OK,
           "real panel API copies full84 seed and80 per-frame prefixes");
  for(row = 0; row < HudFixture_ROWS; row++)
    {
      for(quad = 0; quad < HudFixture_STRIDE; quad++)
        {
          address = (1U + (row * HudFixture_STRIDE) + quad);
          if(quad >= visible_)
            {
              _require((low_[address] == HudFixture_SENTINEL) &&
                       (high_[address] == HudFixture_SENTINEL),
                       "panel copy preserves every row gap and physical right margin");
              continue;
            }

          for(pixel = 0; pixel < 4; pixel++)
            {
              value = (((u32)low_[address] >> (pixel * 4U)) & 15U);
              value |= ((((u32)high_[address] >> (pixel * 4U)) & 15U) << 4);
              _require(value == indices[((row * 336U) + (quad * 4U) + pixel)],
                       "panel42 all10752 opaque indices include zero and sourcepitch320 spill");
            }
        }
    }

  _require((low_[0] == HudFixture_SENTINEL) && (high_[0] == HudFixture_SENTINEL) &&
           (low_[(HudFixture_WORDS + 1U)] == HudFixture_SENTINEL) &&
           (high_[(HudFixture_WORDS + 1U)] == HudFixture_SENTINEL),
           "both real panel outputs preserve leading and trailing owner guards");
}


static
void
_hud_fixture_failed_copy(u16 *low_, u16 *high_)
{
  u32 variant;
  u32 word;
  u32 capacity;
  u32 stride;
  u32 visible;
  u16 *low;
  u16 *high;

  for(variant = 0; variant < 9; variant++)
    {
      capacity = HudFixture_WORDS;
      stride = HudFixture_STRIDE;
      visible = HudFixture_QUADS;
      low = low_;
      high = high_;
      switch(variant)
        {
        case 0: low = NULL; break;
        case 1: high = NULL; break;
        case 2: visible = 0; break;
        case 3: visible = 85; break;
        case 4: stride = 83; break;
        case 5: capacity = ((31U * HudFixture_STRIDE) + 83U); break;
        case 6: stride = 0xFFFFFFFFU; break;
        case 7: capacity = 0xFFFFFFFFU; break;
        default: high = low; break;
        }

      _require(font_panel_copy(low, high, capacity, stride, visible) == IndexedCelStatus_ARG,
               "public panel copy rejects invalid geometry/capacity/alias/overflow");
      for(word = 0; word < HudFixture_GUARDED_WORDS; word++)
        _require((low_[word] == HudFixture_SENTINEL) &&
                 (high_[word] == HudFixture_SENTINEL),
                 "failed public panel copy writes neither output, including all guards");
    }
}


static
void
_hud_fixture_identity(void)
{
  u8 *source;
  u32 size;
  u32 id;
  u32 word;
  u32 visible;
  u16 *low = (u16 *)g_LEVEL_ATLAS_OWNER;
  u16 *high = (low + HudFixture_GUARDED_WORDS);
  u16 *pixels = (high + HudFixture_GUARDED_WORDS);
  IndexedCelMember member;

  _require((g_TILE_PALETTE.source == NULL) &&
           (((2U * HudFixture_GUARDED_WORDS) + HudFixture_ROW_PIXELS) * sizeof(u16) <=
            LEVEL_ATLAS_CAPACITY_BYTES), "HUD source oracle fits the exclusive unloaded atlas");
  source = (u8 *)GameLoadFile("Jazz/native_hud.bin", &size, MEMTYPE_DRAM);
  _require((size == 47256U) && (memcmp(source, "HIX2", 4) == 0) &&
           (_hud_fixture_be32(source + 4) == size) &&
           (_hud_fixture_be16(source + 8) == 120U),
           "native identity oracle is the unchanged all120 HIX2 source");
  for(id = 0; id < HUD_NATIVE_MEMBER_COUNT; id++)
    {
      if(id == HUD_NATIVE_PANEL_INDEX)
        {
          _require(font_hud_member(&member, id) == IndexedCelStatus_ABSENT,
                   "panel42 has no fake glyph substitute");
          for(visible = 80; visible <= HudFixture_QUADS; visible += 4)
            {
              for(word = 0; word < HudFixture_GUARDED_WORDS; word++)
                {
                  low[word] = HudFixture_SENTINEL;
                  high[word] = HudFixture_SENTINEL;
                }

              _hud_fixture_panel_source(source, low, high, visible);
            }
        }
      else
        _hud_fixture_glyph_source(source, id, pixels);
    }

  for(word = 0; word < HudFixture_GUARDED_WORDS; word++)
    {
      low[word] = HudFixture_SENTINEL;
      high[word] = HudFixture_SENTINEL;
    }

  _hud_fixture_failed_copy(low, high);
  _require(font_hud_bind(NULL, 0) == IndexedCelStatus_STATE,
           "successful FontInit publication cannot be replaced by another owner");
  UnloadFile(source);
  kprintf("SMOKE HDB3 original all120=119glyph+1realQPN3 panel full-index identity PASS\n");
}
