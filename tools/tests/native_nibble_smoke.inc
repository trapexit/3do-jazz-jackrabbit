// Independent source-index oracle for LOW4/HIGH4 history and reflection output.
// The atlas is exclusively borrowed before LevelEnter; no extra RAM reservation.

enum
  {
    NibbleFixture_REFERENCE_BYTES = (NativeNibble_SHADOW_WORDS * sizeof(u16)),
    NibbleFixture_EXPECTED_BYTES = (NativeNibble_SCRATCH_WIDTH *
                                    NativeNibble_SCRATCH_HEIGHT * sizeof(u16)),
    NibbleFixture_ATLAS_BYTES = (NibbleFixture_REFERENCE_BYTES +
                                 (2 * NativeNibble_HIGH_BYTES) +
                                 NibbleFixture_EXPECTED_BYTES),
    NibbleFixture_WIDTH = 34,
    NibbleFixture_HEIGHT = 8,
    NibbleFixture_ROW_BYTES = 32,
    NibbleFixture_LAYER_BYTES = (NibbleFixture_HEIGHT * NibbleFixture_ROW_BYTES)
  };

static u16 *g_NIBBLE_REFERENCE;
static u16 *g_NIBBLE_HIGH_REFERENCE;
static u16 *g_NIBBLE_EXPECTED_PIXELS;
static u16 g_NIBBLE_PALETTE[256];
static u32 g_NIBBLE_MEMBER_WORDS[26];
static CCB g_NIBBLE_LAYERS[8];
static u8 g_NIBBLE_PACKETS[8][NibbleFixture_LAYER_BYTES];
static u32 g_NIBBLE_BANK_WORDS[543];
static u32 g_NIBBLE_OWNER_BANK_WORDS[572];
static CCB g_NIBBLE_DRAW_CCBS[16];

// BLOCKS.004 raw RGB6 entries32..47, independently truncated to RGB555.
static const u16 g_NIBBLE_ORIGINAL_RAMP[16] =
  {
    0x7C05, 0x7406, 0x7006, 0x6806,
    0x6006, 0x5807, 0x5406, 0x4C06,
    0x4406, 0x3C06, 0x3806, 0x3005,
    0x2805, 0x2404, 0x1C03, 0x1403
  };

static
void
_nibble_fixture_put32(u8 *out_, u32 value_)
{
  out_[0] = (u8)(value_ >> 24);
  out_[1] = (u8)(value_ >> 16);
  out_[2] = (u8)(value_ >> 8);
  out_[3] = (u8)value_;
}


// MSB-first scalar writer, independent of the production packet reader.
static
void
_nibble_fixture_bits(u8 *bytes_, u32 *bit_, u32 value_, u32 count_)
{
  u32 bit;

  for(bit = count_; bit != 0U; bit--)
    {
      if((value_ & (1U << (bit - 1U))) != 0U)
        bytes_[(*bit_ / 8U)] |= (u8)(1U << (7U - (*bit_ % 8U)));
      (*bit_)++;
    }
}


// One disjoint row per group: all32 indices, a transparent SKIP, opaque local0.
// Borrowed member records deliberately isolate history from bank fixup/admission.
static
void
_nibble_fixture_member(IndexedCelMember *member_)
{
  u8 *record;
  u8 *row;
  u32 group;
  u32 y;
  u32 bit;
  u32 index;

  memset(g_NIBBLE_MEMBER_WORDS, 0, sizeof(g_NIBBLE_MEMBER_WORDS));
  memset(g_NIBBLE_PACKETS, 0, sizeof(g_NIBBLE_PACKETS));
  member_->bytes = (const u8 *)g_NIBBLE_MEMBER_WORDS;
  member_->size = sizeof(g_NIBBLE_MEMBER_WORDS);
  member_->width = NibbleFixture_WIDTH;
  member_->height = NibbleFixture_HEIGHT;
  member_->layer_count = 8;
  member_->flags = 0;
  for(group = 0; group < 8; group++)
    {
      for(y = 0; y < NibbleFixture_HEIGHT; y++)
        {
          row = (g_NIBBLE_PACKETS[group] + (y * NibbleFixture_ROW_BYTES));
          row[0] = ((NibbleFixture_ROW_BYTES / 4) - 2);
          if(y != group)
            continue;
          bit = 8;
          _nibble_fixture_bits(row, &bit, 0x5F, 8);
          for(index = 0; index < 32; index++)
            _nibble_fixture_bits(row, &bit, index, 6);
          _nibble_fixture_bits(row, &bit, 0x80, 8);
          _nibble_fixture_bits(row, &bit, 0xC0, 8);
          _nibble_fixture_bits(row, &bit, 0, 6);
          _nibble_fixture_bits(row, &bit, 0, 8);
        }

      _require(InitCel(&g_NIBBLE_LAYERS[group], NibbleFixture_WIDTH,
                       NibbleFixture_HEIGHT, 6, 0) > 0,
               "coded6 fixture initializes actual consumer geometry");
      g_NIBBLE_LAYERS[group].ccb_Flags |=
        (CCB_PACKED | CCB_BGND | CCB_NOBLK | CCB_CCBPRE | CCB_SPABS | CCB_LAST);
      g_NIBBLE_LAYERS[group].ccb_SourcePtr = (CelData *)g_NIBBLE_PACKETS[group];
      record = ((u8 *)g_NIBBLE_MEMBER_WORDS + 8U + (group * 12U));
      record[1] = (u8)group;
      _nibble_fixture_put32(record + 4, (u32)&g_NIBBLE_LAYERS[group]);
      _nibble_fixture_put32(record + 8, (88U + NibbleFixture_LAYER_BYTES));
    }
}


// Tiny fresh SBK2 wire owner. Admission tests never rebind already-fixed bytes.
static
u8 *
_nibble_fixture_wire(void)
{
  u8 *bank = (u8 *)g_NIBBLE_BANK_WORDS;
  u8 *member = (bank + 2056);
  u8 *cel = (member + 20);
  u32 bit = 8;

  memset(bank, 0, sizeof(g_NIBBLE_BANK_WORDS));
  memcpy(bank, "SBK2", 4);
  bank[4] = 1;
  _nibble_fixture_put32(bank + 8, 2056);
  _nibble_fixture_put32(bank + 12, 116);
  member[1] = 2;
  member[3] = 1;
  member[5] = 1;
  _nibble_fixture_put32(member + 12, 20);
  _nibble_fixture_put32(member + 16, 96);
  memcpy(cel, "CCB ", 4);
  _nibble_fixture_put32(cel + 4, 80);
  _nibble_fixture_put32(cel + 12, 0x47E64630);
  _nibble_fixture_put32(cel + 36, (1U << 20));
  _nibble_fixture_put32(cel + 48, (1U << 16));
  _nibble_fixture_put32(cel + 60, 0x1F001F00);
  _nibble_fixture_put32(cel + 64, 4);
  _nibble_fixture_put32(cel + 68, 0x1001);
  _nibble_fixture_put32(cel + 72, 2);
  _nibble_fixture_put32(cel + 76, 1);
  memcpy(cel + 80, "PDAT", 4);
  _nibble_fixture_put32(cel + 84, 16);
  _nibble_fixture_bits(cel + 88, &bit, 0x41, 8);
  _nibble_fixture_bits(cel + 88, &bit, 0, 6);
  _nibble_fixture_bits(cel + 88, &bit, 31, 6);
  _nibble_fixture_bits(cel + 88, &bit, 0, 8);
  return bank;
}


static
void
_nibble_fixture_admission(void)
{
  IndexedCelBank bank;
  IndexedCelMember member;
  IndexedCelLayer layer;
  CCB clone;
  u8 *bytes;
  u32 group;
  u32 slot;
  u32 variant;

  for(group = 0; group < 8; group++)
    {
      bytes = _nibble_fixture_wire();
      bytes[2065] = (u8)group;
      _require(indexed_cel_bind(&bank, bytes, sizeof(g_NIBBLE_BANK_WORDS), "SBK2", 256) ==
                 IndexedCelStatus_OK, "all eight groups admit fresh exact coded6 banks");
      _require((indexed_cel_member(&bank, &member, 0) == IndexedCelStatus_OK) &&
               (indexed_cel_layer(&member, &layer, 0) == IndexedCelStatus_OK) &&
               (layer.group == group) && (layer.pdat == (bytes + 2164)),
               "admission fixes only metadata and preserves final-owner PDAT address");
      _require(indexed_cel_clone(&clone, &layer, g_NIBBLE_PALETTE + (group * 32U), -3, 11) ==
                 IndexedCelStatus_OK, "coded clone binds stable group without source conversion");
      _require((clone.ccb_Width == 2) && (clone.ccb_Height == 1) &&
               (clone.ccb_NextPtr == NULL) && ((clone.ccb_Flags & CCB_LAST) == 0U),
               "clone retains logical geometry and clears inherited painter links and tail marker");
      _require(indexed_cel_crop(&clone, &layer, 0, 1) == IndexedCelStatus_OK,
               "one-row crop keeps exact retained source geometry");
      _require(indexed_cel_crop(&clone, &layer, 1, 1) == IndexedCelStatus_ARG,
               "cropped source cannot escape logical member height");
      _require(indexed_cel_clone(&clone, &layer, NULL, 0, 0) == IndexedCelStatus_ARG,
               "missing live PLUT is an error, not a fabricated fallback palette");
      _require(indexed_cel_member(&bank, &member, 1) == IndexedCelStatus_ABSENT,
               "absent member is not a fabricated one-pixel transparent substitute");
    }

  for(slot = 0; slot < 256; slot++)
    {
      bytes = _nibble_fixture_wire();
      _nibble_fixture_put32(bytes + 8U + (slot * 8U), 2055);
      _require(indexed_cel_bind(&bank, bytes, sizeof(g_NIBBLE_BANK_WORDS), "SBK2", 256) ==
                 IndexedCelStatus_FORMAT, "every member directory rejects owner underflow");
    }

  for(variant = 0; variant < 9; variant++)
    {
      bytes = _nibble_fixture_wire();
      if(variant == 0U)
        memcpy(bytes, "NIB2", 4);
      else if(variant == 1U)
        bytes[7] = 1;
      else if(variant == 2U)
        bytes[5] = 1;
      else if(variant == 3U)
        bytes[2065] = 8;
      else if(variant == 4U)
        _nibble_fixture_put32(bytes + 2112, 0);
      else if(variant == 5U)
        bytes[2164] = 1;
      else if(variant == 6U)
        bytes[2166] = 0x80;
      else if(variant == 7U)
        _nibble_fixture_put32(bytes + 12, 120);
      else
        bytes[2067] = 1;
      _require(indexed_cel_bind(&bank, bytes, sizeof(g_NIBBLE_BANK_WORDS), "SBK2", 256) ==
                 IndexedCelStatus_FORMAT,
               "legacy/malformed directory/group/HDX/row/Pmode/extent/cache-owner data is rejected");
    }

  bytes = _nibble_fixture_wire();
  bytes[2061] = 0;
  _nibble_fixture_put32(bytes + 12, 8);
  _require(indexed_cel_bind(&bank, bytes, 2064, "SBK2", 256) == IndexedCelStatus_OK,
           "present all-transparent art remains a real geometry-bearing member");
  _require((indexed_cel_member(&bank, &member, 0) == IndexedCelStatus_OK) &&
           (member.width == 2) && (member.height == 1) && (member.layer_count == 0),
           "all-transparent member geometry survives zero coded layers");
}



// Owner metadata is allocator order, not lowest ID or a hardcoded corpus slot.
// Two genuine masked members make that distinction observable at admission.
static
void
_nibble_fixture_cache_owner(void)
{
  IndexedCelBank bank;
  u8 *bytes;
  u8 *owner_bank = (u8 *)g_NIBBLE_OWNER_BANK_WORDS;
  const char *magic;
  u32 bytes_count;
  u32 variant;
  u32 owner;

  bytes = _nibble_fixture_wire();
  _require(indexed_cel_bind(&bank, bytes, sizeof(g_NIBBLE_BANK_WORDS), "SBK2", 256) ==
             IndexedCelStatus_OK, "synthetic bank may explicitly omit a physical cache owner");
  _require(bank.cache_owner == IndexedCel_NO_CACHE_OWNER,
           "missing cache owner is explicit, never silently guessed from a member ID");
  for(variant = 0; variant < 8; variant++)
    {
      bytes = _nibble_fixture_wire();
      memcpy(owner_bank, bytes, sizeof(g_NIBBLE_BANK_WORDS));
      memcpy(owner_bank + 2172, bytes + 2056, 116);
      _nibble_fixture_put32(owner_bank + 8U + (17U * 8U), 2172);
      _nibble_fixture_put32(owner_bank + 12U + (17U * 8U), 116);
      owner_bank[2063] = IndexedCel_MEMBER_MASKED;
      owner_bank[2179] = IndexedCel_MEMBER_MASKED;
      owner_bank[7] = 18;
      magic = "SBK2";
      bytes_count = sizeof(g_NIBBLE_OWNER_BANK_WORDS);
      if(variant == 1U)
        owner_bank[6] = 2;
      else if(variant == 2U)
        owner_bank[7] = 19;
      else if(variant == 3U)
        owner_bank[2179] = 0;
      else if(variant == 4U)
        {
          owner_bank[2177] = 0;
          _nibble_fixture_put32(owner_bank + 12U + (17U * 8U), 8);
          bytes_count = 2180;
        }
      else if(variant == 5U)
        magic = "MDB2";
      else if(variant == 6U)
        magic = "GDB3";
      else if(variant == 7U)
        magic = "TBK2";
      memcpy(owner_bank, magic, 4);
      if(variant == 0U)
        {
          _require(indexed_cel_bind(&bank, owner_bank, sizeof(g_NIBBLE_OWNER_BANK_WORDS),
                                    "SBK2", 256) == IndexedCelStatus_OK,
                   "SBK2 admits explicit Original-allocation owner after lower-ID masked art");
          _require(bank.cache_owner == 17U,
                   "allocator owner follows header metadata, never hardcoded41 or lowest masked ID");
        }
      else
        _require(indexed_cel_bind(&bank, owner_bank, bytes_count, magic, 256) ==
                   IndexedCelStatus_FORMAT,
                 "owner outside bank/absent/unmasked/transparent or on non-SBK bank is rejected");
    }

  for(variant = 0; variant < 2; variant++)
    {
      owner = ((variant == 0U) ? 0U : 255U);
      bytes = _nibble_fixture_wire();
      if(owner != 0U)
        {
          _nibble_fixture_put32(bytes + 8U + (owner * 8U), 2056);
          _nibble_fixture_put32(bytes + 12U + (owner * 8U), 116);
          memset(bytes + 8, 0, 8);
        }

      bytes[2063] = IndexedCel_MEMBER_MASKED;
      bytes[6] = (u8)((owner + 1U) >> 8);
      bytes[7] = (u8)(owner + 1U);
      _require(indexed_cel_bind(&bank, bytes, sizeof(g_NIBBLE_BANK_WORDS), "SBK2", 256) ==
                 IndexedCelStatus_OK,
               "ownerPlusOne accepts both valid wire endpoints without truncation");
      _require(bank.cache_owner == owner,
               "ownerPlusOne decodes exact member0 or member255, not a fixed corpus identity");
    }
}


// The authored source lattice is the hardware oracle, not old RGB555 ABI output.
// The private camera qualifier separately owns rounded tails and modal spill.
static
void
_nibble_fixture_bitmap_reference(u16 *expected_, const Bitmap *bitmap_, s32 x_, s32 y_)
{
  s32 x;
  s32 y;
  u32 row;
  u32 column;
  u32 index;
  u32 word;

  for(row = 0; row < NibbleFixture_HEIGHT; row++)
    {
      y = (y_ + (s32)row);
      if((y < 0) || (y >= bitmap_->bm_Height))
        continue;
      for(column = 0; column < NibbleFixture_WIDTH; column++)
        {
          x = (x_ + (s32)column);
          if((column == 32U) || (x < 0) || (x >= bitmap_->bm_Width))
            continue;
          index = ((row * 32U) + ((column == 33U) ? 0U : column));
          word = (((((u32)y / 2U) * (u32)bitmap_->bm_Width) + (u32)x) * 2U);
          expected_[(word + ((u32)y & 1U))] = g_NIBBLE_PALETTE[index];
        }
    }
}


static
void
_nibble_fixture_raster(void)
{
  static const s32 positions[][2] =
    {
      {-3, -1}, {1, 2}, {318, 166}
    };
  IndexedCelMember member;
  IndexedCelLayer layer;
  Bitmap *bitmap;
  u16 *expected;
  u32 visible_bytes;
  u32 position;
  u32 piece;
  u32 group;
  u32 clone;
  s32 x;
  s32 y;

  bitmap = gGame.sc.sc_Bitmaps[gGame.sc.sc_curScreen];
  visible_bytes = ((u32)bitmap->bm_Width * (u32)bitmap->bm_Height * sizeof(u16));
  _require((bitmap->bm_Width == GAME_SCREEN_W) && ((bitmap->bm_Height & 1) == 0) &&
           ((NibbleFixture_ATLAS_BYTES + visible_bytes) <= LEVEL_ATLAS_CAPACITY_BYTES),
           "hardware oracle borrows only public visible bitmap and free atlas tail");
  expected = (u16 *)(g_LEVEL_ATLAS_OWNER + NibbleFixture_ATLAS_BYTES);
  _nibble_fixture_member(&member);
  for(position = 0; position < (sizeof(positions) / sizeof(positions[0])); position++)
    {
      memset(bitmap->bm_Buffer, 0x5A, visible_bytes);
      memset(expected, 0x5A, visible_bytes);
      for(piece = 0; piece < 2; piece++)
        {
          x = (positions[position][0] + (s32)(piece * 13U));
          y = (positions[position][1] + (s32)(piece * 3U));
          _nibble_fixture_bitmap_reference(expected, bitmap, x, y);
          for(group = 0; group < 8; group++)
            {
              clone = ((piece * 8U) + group);
              _require(indexed_cel_layer(&member, &layer, group) == IndexedCelStatus_OK,
                       "linked raster borrows every source group");
              _require(indexed_cel_clone(&g_NIBBLE_DRAW_CCBS[clone], &layer,
                                         g_NIBBLE_PALETTE + (group * 32U), x, y) ==
                         IndexedCelStatus_OK, "linked raster clones actual source geometry");
              if(clone < 15U)
                {
                  g_NIBBLE_DRAW_CCBS[clone].ccb_Flags &= ~CCB_LAST;
                  g_NIBBLE_DRAW_CCBS[clone].ccb_NextPtr = &g_NIBBLE_DRAW_CCBS[(clone + 1U)];
                }
              else
                g_NIBBLE_DRAW_CCBS[clone].ccb_Flags |= CCB_LAST;
            }
        }

      _require(DrawCels(gGame.sc.sc_BitmapItems[gGame.sc.sc_curScreen],
                        g_NIBBLE_DRAW_CCBS) >= 0,
               "actual coded6 linked-piece hardware submission succeeds");
      _require(memcmp(bitmap->bm_Buffer, expected, visible_bytes) == 0,
               "every visible word equals all256-index/black/SKIP/painter oracle");
      _require(DrawCels(-1, g_NIBBLE_DRAW_CCBS) < 0,
               "invalid bitmap submission is an error, never a fake native pass");
      _require(memcmp(bitmap->bm_Buffer, expected, visible_bytes) == 0,
               "invalid bitmap submission changes no completed raster prefix");
    }
}


static
void
_nibble_fixture_patch_reference(NativeNibble *state_, CCB *patch_)
{
  const u16 *pixels = (const u16 *)patch_->ccb_SourcePtr;
  u32 x;
  u32 y;
  u32 address;
  u32 shift;
  u32 index;

  for(y = 0; y < 4; y++)
    {
      for(x = 0; x < 7; x++)
        {
          address = ((u32)state_->page_origin + (y * 84U) + ((x + state_->phase) / 4U));
          shift = (((x + state_->phase) & 3U) * 4U);
          index = (((g_NIBBLE_REFERENCE[address] >> shift) & 15U) |
                    (((g_NIBBLE_HIGH_REFERENCE[address] >> shift) & 15U) << 4));
          _require(pixels[(y * 8U) + x] == g_NIBBLE_PALETTE[index],
                   "patch output uses independently source-derived full index, not LOW4/RGB matching");
        }

      _require(pixels[(y * 8U) + 7U] == 0, "odd patch row padding is initialized explicitly");
    }
}


static
u16
_nibble_fixture_patch_color(const NativeNibble *state_, u32 address_, u32 plane_)
{
  u32 shift = (plane_ * 4U);
  u32 index = (((state_->shadow[address_] >> shift) & 15U) |
                (((state_->high[address_] >> shift) & 15U) << 4));

  return state_->palette[index];
}


static
void
_nibble_fixture_patch_boundaries(NativeNibble *state_)
{
  NativeNibble saved = *state_;
  CCB unchanged = state_->patch_cel;
  CCB *out;
  u16 *pixels = (u16 *)state_->patch;
  u32 width;
  u32 row;
  u32 column;
  u32 pixel;

  state_->page_origin = 0xBB08;
  state_->phase = 0;
  for(column = 0; column < 12; column++)
    pixels[column] = 0xADAD;
  _require((native_nibble_patch(state_, &out, 0, 0, 5, 1) == NativeNibbleStatus_ARG) &&
             (out == NULL), "BB08 patch emits four valid lanes before rejecting BB09");
  for(column = 0; column < 4; column++)
    _require(pixels[column] == _nibble_fixture_patch_color(state_, 0xBB08, column),
             "failed patch retains every completed BB08 pixel");
  for(column = 4; column < 12; column++)
    _require(pixels[column] == 0xADAD, "failed patch never pads or clears its remaining prefix");
  _require(memcmp(&unchanged, &state_->patch_cel, sizeof(unchanged)) == 0,
           "failed patch publishes neither geometry nor output CCB");
  state_->page_origin = 0x0AD4;
  state_->phase = 3;
  for(width = 1; width <= 2; width++)
    {
      for(column = 0; column < 12; column++)
        pixels[column] = 0xADAD;
      _require(native_nibble_patch(state_, &out, 0, 0, width, 2) == NativeNibbleStatus_OK,
               "one- and two-pixel patches retain their four-word physical stride");
      for(row = 0; row < 2; row++)
        {
          for(column = 0; column < width; column++)
            {
              pixel = (column + 3U);
              _require(pixels[(row * 4U) + column] ==
                         _nibble_fixture_patch_color(state_,
                           (0x0AD4U + (row * 84U) + (pixel / 4U)), (pixel & 3U)),
                       "short patch preserves the leading partial quad and following tail");
            }

          _require(pixels[(row * 4U) + width] == 0,
                   "completed short patch writes exactly its single padding word");
          for(column = (width + 1U); column < 4; column++)
            _require(pixels[(row * 4U) + column] == 0xADAD,
                     "short patch does not clear unused stride words");
        }
      _require(pixels[8] == 0xADAD, "patch leaves its following row untouched");
    }

  *state_ = saved;
}


static
void
_nibble_fixture_patch_aliases(NativeNibble *state_)
{
  NativeNibble saved = *state_;
  u16 low[4];
  u16 high[4];
  u16 palette[4];
  u16 expected[4];
  u16 word;
  u32 column;
  u32 index;
  CCB *out;

  for(column = 0; column < 4; column++)
    {
      low[column] = state_->shadow[0x0AD4U + column];
      high[column] = state_->high[0x0AD4U + column];
      palette[column] = g_NIBBLE_PALETTE[column];
    }

  state_->page_origin = 0x0AD4;
  state_->phase = 0;
  state_->shadow[0x0AD4] = 0x3210;
  state_->high[0x0AD4] = 0;
  word = 0x3210;
  for(column = 0; column < 4; column++)
    {
      expected[column] = g_NIBBLE_PALETTE[(word >> (column * 4U)) & 15U];
      if(column == 0)
        word = expected[column];
    }

  state_->patch = (u8 *)&state_->shadow[0x0AD4];
  _require(native_nibble_patch(state_, &out, 0, 0, 4, 1) == NativeNibbleStatus_OK,
           "LOW alias retains accepted live source feedback");
  for(column = 0; column < 4; column++)
    _require(state_->shadow[0x0AD4U + column] == expected[column],
             "LOW alias rereads its modified quad before every following lane");
  state_->shadow[0x0AD4] = 0x3210;
  word = 0;
  for(column = 0; column < 4; column++)
    {
      index = (((0x3210U >> (column * 4U)) & 15U) |
                (((word >> (column * 4U)) & 15U) << 4));
      expected[column] = g_NIBBLE_PALETTE[index];
      if(column == 0)
        word = expected[column];
    }

  state_->patch = (u8 *)&state_->high[0x0AD4];
  _require(native_nibble_patch(state_, &out, 0, 0, 4, 1) == NativeNibbleStatus_OK,
           "HIGH alias retains accepted live source feedback");
  for(column = 0; column < 4; column++)
    _require(state_->high[0x0AD4U + column] == expected[column],
             "HIGH alias rereads its modified quad before every following lane");
  state_->shadow[0x0AD4] = 0x0010;
  state_->high[0x0AD4] = 0;
  state_->patch = (u8 *)&g_NIBBLE_PALETTE[1];
  _require(native_nibble_patch(state_, &out, 0, 0, 2, 1) == NativeNibbleStatus_OK,
           "palette alias retains accepted per-lane lookup feedback");
  _require((g_NIBBLE_PALETTE[1] == palette[0]) &&
             (g_NIBBLE_PALETTE[2] == palette[0]) && (g_NIBBLE_PALETTE[3] == 0),
           "palette alias sees the preceding lookup write and only its one padding word");
  for(column = 0; column < 4; column++)
    {
      state_->shadow[0x0AD4U + column] = low[column];
      state_->high[0x0AD4U + column] = high[column];
      g_NIBBLE_PALETTE[column] = palette[column];
    }

  *state_ = saved;
  _require((native_nibble_patch(state_, (CCB **)&state_->high, 0, 0, 1, 1) ==
              NativeNibbleStatus_STATE) && (state_->high == NULL),
           "entry output nulling precedes readiness even when output aliases HIGH state");
  *state_ = saved;
}


static
u16
_nibble_fixture_initial_word(u32 address_)
{
  u32 plane;
  u32 word = 0;
  u32 value;

  for(plane = 0; plane < 4; plane++)
    {
      value = (((address_ * (plane + 1U)) + (address_ / 83U)) + (plane * 5U));
      word |= ((value & 15U) << (plane * 4U));
    }

  return (u16)word;
}


static
void
_nibble_fixture_history(NativeNibble *state_)
{
  u32 address;

  for(address = 0; address < NativeNibble_SHADOW_WORDS; address++)
    g_NIBBLE_REFERENCE[address] = _nibble_fixture_initial_word(address);
  memset(g_NIBBLE_HIGH_REFERENCE, 0, NativeNibble_HIGH_BYTES);
  memset(state_->high, 0, NativeNibble_HIGH_BYTES);

  _require(native_nibble_seed(state_, g_NIBBLE_REFERENCE, NativeNibble_SHADOW_WORDS) ==
           NativeNibbleStatus_OK, "nibble fixture seeds every physical plane byte");
}


// Independent reference follows the original plane-major painter. Production
// instead copies whole words row-major and expands immediately into RGB555.
static
int
_nibble_fixture_reference(const NativeNibble *state_,
                           const NativeNibbleEffect *effect_,
                           s32 *width_,
                           s32 *height_,
                           s32 *screen_x_,
                           s32 *screen_y_)
{
  s32 phase = (s32)((u32)state_->camera_x & 3U);
  s32 camera_word = ((state_->camera_x - phase) / 4);
  s32 original_x = (effect_->world_x_quads - camera_word);
  s32 original_y = (effect_->queue_y - state_->camera_y);
  s32 edge = (phase == 0) ? 79 : 80;
  s32 columns = 8;
  s32 rows = 16;
  s32 origin;
  s32 plane;
  s32 row;
  s32 column;
  u32 mask;
  u32 color;
  u16 source;
  u16 destination;

  memset(g_NIBBLE_EXPECTED_PIXELS, 0xAD, NibbleFixture_EXPECTED_BYTES);
  if((original_x > edge) || (original_y >= 167) ||
     (original_x <= -8) || (original_y <= -16))
    return 0;
  origin = (((s32)state_->page_origin + original_x) + (original_y * 84));
  if(original_y < 0)
    {
      rows = (16 + original_y);
      origin = ((s32)state_->page_origin + original_x);
    }

  if((original_y + rows) >= 167)
    rows = (167 - original_y);
  if(original_x < 0)
    {
      columns = (8 + original_x);
      origin -= original_x;
    }

  if((original_x + columns) > edge)
    columns = ((edge + 1) - original_x);
  for(plane = 0; plane < 4; plane++)
    {
      mask = (15U << (plane * 4));
      for(row = 0; row < rows; row++)
        {
          for(column = 0; column < columns; column++)
            {
              destination = (u16)((origin + (row * 84)) + column);
              source = (u16)((origin - (row * 252)) + column);
              g_NIBBLE_REFERENCE[destination] =
                (u16)(((u32)g_NIBBLE_REFERENCE[destination] & ~mask) |
                      ((u32)g_NIBBLE_REFERENCE[source] & mask));
              if((u32)destination < NativeNibble_HIGH_WORDS)
                g_NIBBLE_HIGH_REFERENCE[destination] = 0x2222;
            }
        }
    }

  for(row = 0; row < rows; row++)
    {
      for(column = 0; column < (columns * 4); column++)
        {
          destination = (u16)((origin + (row * 84)) + (column / 4));
          color = ((g_NIBBLE_REFERENCE[destination] >> ((column % 4) * 4)) & 15U);
          g_NIBBLE_EXPECTED_PIXELS[(row * 32) + column] = g_NIBBLE_ORIGINAL_RAMP[color];
        }
    }

  *width_ = (columns * 4);
  *height_ = rows;
  *screen_x_ = ((((original_x < 0) ? 0 : original_x) * 4) - phase);
  *screen_y_ = (original_y < 0) ? 0 : original_y;
  return 1;
}


static
void
_nibble_fixture_compare(NativeNibble *state_, const NativeNibbleEffect *effect_)
{
  CCB *output = NULL;
  s32 width = 0;
  s32 height = 0;
  s32 x = 0;
  s32 y = 0;
  int visible;

  visible = _nibble_fixture_reference(state_, effect_, &width, &height, &x, &y);
  memset(state_->scratch, 0xAD, NibbleFixture_EXPECTED_BYTES);
  _require(native_nibble_render(state_, &output, effect_) == NativeNibbleStatus_OK,
           "nibble painter renders required metadata without fallback");
  _require((output != NULL) == visible, "nibble painter exact native cull");
  _require(memcmp(state_->shadow, g_NIBBLE_REFERENCE, NibbleFixture_REFERENCE_BYTES) == 0,
           "nibble painter entire physical shadow equals independent plane reference");
  _require(memcmp(state_->high, g_NIBBLE_HIGH_REFERENCE, NativeNibble_HIGH_BYTES) == 0,
           "reflection writes HIGH4=2 and retains every untouched physical nibble");
  _require(memcmp(state_->scratch, g_NIBBLE_EXPECTED_PIXELS,
                  NibbleFixture_EXPECTED_BYTES) == 0,
           "nibble painter every RGB555 output and untouched scratch pixel equals reference");
  if(!visible)
    return;
  _require((output->ccb_Width == width) && (output->ccb_Height == height) &&
           (output->ccb_XPos == (x * 65536)) && (output->ccb_YPos == (y * 65536)),
           "nibble painter exact clipped native geometry and camera phase");
  _require(((output->ccb_PRE1 & PRE1_WOFFSET10_MASK) >> PRE1_WOFFSET10_SHIFT) == 14U,
           "clipped nibble output retains 64-byte source rows");
  _require((output->ccb_Flags & (CCB_BGND | CCB_NOBLK | CCB_LAST)) ==
           (CCB_BGND | CCB_NOBLK | CCB_LAST), "nibble RGB555 output is opaque including black");
}


static
void
_nibble_fixture_reference_pixel(const NativeNibble *state_, s32 x_, s32 y_, u32 value_)
{
  s32 p = (x_ + (s32)state_->phase);
  u32 mask;
  u16 address;

  if((p < 0) || ((u32)p >= state_->clip_width) || (y_ < 0) || (y_ >= 167))
    return;
  address = (u16)(((s32)state_->page_origin + (84 * y_)) + (p / 4));
  if(state_->history_only &&
     !(((address >= 0x41a0U) && (address < 0x4590U)) ||
       ((address >= 0x7c5cU) && (address < 0x804cU)) ||
       ((address >= 0xb718U) && (address < 0xbb08U))))
    return;
  mask = (15U << ((p % 4) * 4));
  g_NIBBLE_REFERENCE[address] = (u16)(((u32)g_NIBBLE_REFERENCE[address] & ~mask) |
                                     ((value_ & 15U) << ((p % 4) * 4)));
  if((u32)address < NativeNibble_HIGH_WORDS)
    g_NIBBLE_HIGH_REFERENCE[address] =
      (u16)(((u32)g_NIBBLE_HIGH_REFERENCE[address] & ~mask) |
            (((value_ >> 4) & 15U) << ((p % 4) * 4)));
}


static
void
_nibble_fixture_width(NativeNibble *state_)
{
  NativeNibbleRect rect;
  NativeNibbleEffect effect;
  s32 x;

  rect.x = (320 - (s32)state_->phase);
  rect.y = 164;
  rect.width = 16;
  rect.height = 1;
  rect.index = 11;
  _require(native_nibble_set_width(state_, 336) == NativeNibbleStatus_OK,
           "nibble initial terrain repaint admits full 84-word native stride");
  for(x = rect.x; x < (rect.x + rect.width); x++)
    _nibble_fixture_reference_pixel(state_, x, rect.y, rect.index);
  _require(native_nibble_fill(state_, &rect) == NativeNibbleStatus_OK,
           "nibble initial repaint stamps all twelve extra physical margin pixels");
  _require(memcmp(state_->shadow, g_NIBBLE_REFERENCE, NibbleFixture_REFERENCE_BYTES) == 0,
           "nibble 336-wide physical margin matches independent plane reference");
  // A wide provenance clip must not enlarge movement42's effect rectangle.
  effect.world_x_quads = (((state_->camera_x - (s32)state_->phase) / 4) + 80);
  effect.queue_y = (state_->camera_y + 160);
  _nibble_fixture_compare(state_, &effect);
  _require(native_nibble_set_width(state_, 324) == NativeNibbleStatus_OK,
           "nibble ordinary provenance restores 81-word native clip");
  rect.index = 2;
  for(x = rect.x; x < (rect.x + rect.width); x++)
    _nibble_fixture_reference_pixel(state_, x, rect.y, rect.index);
  _require(native_nibble_fill(state_, &rect) == NativeNibbleStatus_OK,
           "nibble ordinary repaint excludes twelve physical history margin pixels");
  _require(memcmp(state_->shadow, g_NIBBLE_REFERENCE, NibbleFixture_REFERENCE_BYTES) == 0,
           "nibble narrow repaint retains all previously seeded extra margin history");
  _require(native_nibble_set_width(state_, 320) == NativeNibbleStatus_OK,
           "physical HUD copy admits exactly80 native bytes without world margin writes");
  rect.x = (316 - (s32)state_->phase);
  rect.width = 20;
  rect.index = 0xE2;
  for(x = rect.x; x < (rect.x + rect.width); x++)
    _nibble_fixture_reference_pixel(state_, x, rect.y, rect.index);
  _require(native_nibble_fill(state_, &rect) == NativeNibbleStatus_OK,
           "physical HUD clip changes only its four visible rightmost pixels");
  _require((memcmp(state_->shadow, g_NIBBLE_REFERENCE, NibbleFixture_REFERENCE_BYTES) == 0) &&
           (memcmp(state_->high, g_NIBBLE_HIGH_REFERENCE, NativeNibble_HIGH_BYTES) == 0),
           "320-wide copy retains every full-index margin word outside the physical HUD");
  _require(native_nibble_set_width(state_, 321) == NativeNibbleStatus_ARG,
           "nibble rejects widths outside the proved320/324/336 domains");
  _require(native_nibble_set_width(state_, 336) == NativeNibbleStatus_OK,
           "nibble wide setting established before begin reset check");
  _require(native_nibble_begin(state_,
                                state_->page_origin,
                                state_->camera_x,
                                state_->camera_y) == NativeNibbleStatus_OK,
           "nibble next page begin accepts retained physical history");
  _require((state_->clip_width == 324U) &&
           (memcmp(state_->shadow, g_NIBBLE_REFERENCE, NibbleFixture_REFERENCE_BYTES) == 0),
           "nibble begin resets only clip width, not physical margin contents");
}


// Expected indices come from the authored lattice, not the packet reader,
// renderer output or a repinned hash. Column32 alone is transparent.
static
void
_nibble_fixture_member_reference(const NativeNibble *state_,
                                 const IndexedCelMember *member_,
                                 s32 x_, s32 y_, u32 source_y_, u32 rows_,
                                 u32 repeat_x_, u32 material_)
{
  u32 row;
  u32 column;
  u32 repeat;
  u32 index;

  for(row = 0; row < rows_; row++)
    {
      for(column = 0; column < NibbleFixture_WIDTH; column++)
        {
          if(column == 32U)
            continue;
          index = (((source_y_ + row) * 32U) + (column & 31U));
          if(column == 33U)
            index = ((source_y_ + row) * 32U);
          if(material_ == NativeNibbleMaterial_HURT)
            index = ((member_->flags & IndexedCel_MEMBER_MASKED) != 0U) ?
                      53U : (32U | (index & 15U));
          else if(material_ != 0U)
            index = material_;
          for(repeat = 0; repeat < repeat_x_; repeat++)
            _nibble_fixture_reference_pixel(state_,
                                             (x_ + (s32)((column * repeat_x_) + repeat)),
                                             (y_ + (s32)row),
                                             index);
        }
    }
}


static
void
_nibble_fixture_compare_history(const NativeNibble *state_)
{
  _require(memcmp(state_->shadow, g_NIBBLE_REFERENCE, NibbleFixture_REFERENCE_BYTES) == 0,
           "all65536 LOW4 words equal independent source-index painter");
  _require(memcmp(state_->high, g_NIBBLE_HIGH_REFERENCE, NativeNibble_HIGH_BYTES) == 0,
           "allBB09 HIGH4 words equal independent source-index painter");
}


static
void
_nibble_fixture_materials(NativeNibble *state_)
{
  static const s32 positions[][2] =
    {
      {-3, -1}, {-1, 2}, {1, 2}, {318, 166}, {322, 166}, {500, 500}
    };
  IndexedCelMember member;
  u32 material;
  u32 masked;
  u32 position;
  u32 source_y;
  u32 rows;
  u32 repeat;
  CCB originals[8];
  u8 packets[sizeof(g_NIBBLE_PACKETS)];

  _nibble_fixture_member(&member);
  memcpy(originals, g_NIBBLE_LAYERS, sizeof(originals));
  memcpy(packets, g_NIBBLE_PACKETS, sizeof(packets));
  for(masked = 0; masked < 2; masked++)
    {
      member.flags = (u16)masked;
      for(material = 0; material <= 16; material++)
        {
          for(position = 0; position < 6; position++)
            {
              source_y = (position & 1U);
              rows = (member.height - source_y);
              repeat = ((position == 2U) ? 7U : 1U);
              _nibble_fixture_member_reference(state_, &member,
                                                 positions[position][0],
                                                 positions[position][1],
                                                 source_y, rows, repeat,
                                                 (material == 16U) ? 0x35U : material);
              _require(native_nibble_stamp_member(state_, &member,
                                                   positions[position][0],
                                                   positions[position][1],
                                                   source_y, rows, repeat,
                                                   (material == 16U) ? 0x35U : material) ==
                         NativeNibbleStatus_OK,
                       "all256 indices/eightgroups/flat1..15/plain35/masked53 retain coverage");
              _nibble_fixture_compare_history(state_);
            }
        }
    }

  _require((memcmp(originals, g_NIBBLE_LAYERS, sizeof(originals)) == 0) &&
           (memcmp(packets, g_NIBBLE_PACKETS, sizeof(packets)) == 0),
           "materials never mutate resident CCBs or immutable coded6 packet values");
  _require(native_nibble_stamp_member(state_, &member, 0, 0, 0, 8, 1, 16) ==
             NativeNibbleStatus_ARG, "unknown material cannot broaden original material domain");
  _require(native_nibble_stamp_member(state_, &member, 0, 0, 9, 1, 1, 0) ==
             NativeNibbleStatus_ARG, "member source crop cannot escape original geometry");
  _require(native_nibble_stamp_member(state_, &member, 0, 0, 0, 8, 0, 0) ==
             NativeNibbleStatus_ARG, "zero-repeat member cannot fabricate degenerate coverage");
  _nibble_fixture_compare_history(state_);
}


static
void
_nibble_fixture_pixels(NativeNibble *state_)
{
  static const u8 source[20] =
    {
      0, 0x80, 0x81, 0xCC, 0xCC,
      127, 255, 31, 0xCC, 0xCC,
      14, 15, 0x80, 0xCC, 0xCC,
      16, 30, 239, 0xCC, 0xCC
    };
  NativeNibblePixels pixels;
  u32 variant;
  u32 row;
  u32 column;
  u32 repeat;
  u32 value;

  pixels.pixels = source;
  pixels.bytes = sizeof(source);
  pixels.width = 3;
  pixels.height = 4;
  pixels.stride = 5;
  for(variant = 0; variant < 3; variant++)
    {
      pixels.source_y = ((variant == 0U) ? 0U : 1U);
      pixels.draw_height = (4U - pixels.source_y);
      pixels.repeat_x = ((variant == 1U) ? 7U : 1U);
      pixels.x = ((variant == 2U) ? 319 : -1);
      pixels.y = ((variant == 1U) ? 165 : 0);
      for(row = 0; row < pixels.draw_height; row++)
        {
          for(column = 0; column < pixels.width; column++)
            {
              value = source[((pixels.source_y + row) * pixels.stride) + column];
              if(value == 0x80U)
                continue;
              for(repeat = 0; repeat < pixels.repeat_x; repeat++)
                _nibble_fixture_reference_pixel(state_,
                                                 (pixels.x + (s32)((column * pixels.repeat_x) + repeat)),
                                                 (pixels.y + (s32)row), value);
            }
        }

      _require(native_nibble_stamp_pixels(state_, &pixels) == NativeNibbleStatus_OK,
               "raw oracle pixels retain full indices and explicit raw0x80 key");
      _nibble_fixture_compare_history(state_);
    }

  pixels.bytes = 1;
  _require(native_nibble_stamp_pixels(state_, &pixels) == NativeNibbleStatus_FORMAT,
           "raw source crop cannot escape borrowed owner");
  _nibble_fixture_compare_history(state_);
}


static
void
_nibble_fixture_water(NativeNibble *state_)
{
  static const u32 addresses[] =
    {
      0, 0x0AD4, 0x41A0, 0x4590, 0x7C5C, 0x804C, 0xB718, 0xBB08
    };
  u32 address;
  u32 plane;
  u32 value;
  u32 actual;
  u32 entry;
  u32 set;

  for(set = 0; set < 2; set++)
    {
      for(entry = 0; entry < (sizeof(addresses) / sizeof(addresses[0])); entry++)
        {
          address = addresses[entry];
          if(set != 0U)
            g_NIBBLE_HIGH_REFERENCE[address] |= 0x8888U;
          else
            g_NIBBLE_HIGH_REFERENCE[address] &= 0x7777U;
          _require(native_nibble_water_word(state_, address, (int)set) == NativeNibbleStatus_OK,
                   "water changes only index bit7 over all four physical planes");
          for(plane = 0; plane < 4; plane++)
            {
              value = (((g_NIBBLE_REFERENCE[address] >> (plane * 4U)) & 15U) |
                        (((g_NIBBLE_HIGH_REFERENCE[address] >> (plane * 4U)) & 15U) << 4));
              _require((native_nibble_index(state_, address, plane, &actual) ==
                         NativeNibbleStatus_OK) && (actual == value),
                       "water retains independently seeded source-index bits0..6");
            }
        }
    }

  _require(native_nibble_water_word(state_, NativeNibble_HIGH_WORDS, 1) ==
             NativeNibbleStatus_ARG, "water rejects first word beyond provedBB08 envelope");
  _require(native_nibble_index(state_, 0, 4, &value) == NativeNibbleStatus_ARG,
           "index lookup rejects a fifth physical plane");
  _nibble_fixture_compare_history(state_);
}


// BB08 is four independently writable full-index bytes, not one palette-bit
// witness. This proves the history primitive; SBK allocator-owner aliasing is
// separately checked against Original first-needed allocation metadata.
static
void
_nibble_fixture_cache_word(NativeNibble *state_)
{
  NativeNibbleRect rect;
  u32 source;
  u32 plane;
  u32 set;
  u32 expected;
  u32 actual;

  _require(native_nibble_begin(state_, 0xBB08, 3, 0) == NativeNibbleStatus_OK,
           "cache endpoint fixture admits exact physicalBB08 word");
  rect.y = 0;
  rect.width = 1;
  rect.height = 1;
  for(source = 0; source < 256; source++)
    {
      for(plane = 0; plane < 4; plane++)
        {
          rect.x = ((s32)plane - 3);
          rect.index = ((source + (plane * 67U)) & 255U);
          _nibble_fixture_reference_pixel(state_, rect.x, 0, rect.index);
          _require(native_nibble_fill(state_, &rect) == NativeNibbleStatus_OK,
                   "BB08 terrain write retains every bit in all four distinct source bytes");
        }

      for(set = 0; set < 2; set++)
        {
          if(set == 0U)
            g_NIBBLE_HIGH_REFERENCE[0xBB08] |= 0x8888U;
          else
            g_NIBBLE_HIGH_REFERENCE[0xBB08] &= 0x7777U;
          _require(native_nibble_water_word(state_, 0xBB08, (set == 0U)) ==
                     NativeNibbleStatus_OK, "BB08 water sets then clears only each source byte bit7");
          for(plane = 0; plane < 4; plane++)
            {
              expected = ((source + (plane * 67U)) & 127U);
              if(set == 0U)
                expected |= 128U;
              _require((native_nibble_index(state_, 0xBB08, plane, &actual) ==
                         NativeNibbleStatus_OK) && (actual == expected),
                       "all256 inputs on every BB08 plane retain exact independent source identity");
            }
        }
    }

  _nibble_fixture_compare_history(state_);
}


// Hand-computed record vectors follow original page epochs and physical rows.
// They never obtain expected geometry or pixels from a candidate restore call.
typedef struct NibbleRestoreVector
{
  s16 old_camera;
  s16 current_camera;
  u16 origin;
  u16 destination;
  u16 expected_destination;
  u16 expected_source;
  u8 page;
  u8 width;
  u8 height;
  u8 expected_rows;
  u8 remains_valid;
} NibbleRestoreVector;


static
void
_nibble_fixture_record_seed(NativeNibble *state_)
{
  u32 address;
  u16 word;

  _nibble_fixture_history(state_);
  for(address = 0; address < NativeNibble_HIGH_WORDS; address++)
    {
      word = (u16)~_nibble_fixture_initial_word((address + 19U));
      state_->high[address] = word;
      g_NIBBLE_HIGH_REFERENCE[address] = word;
    }

  _require(native_nibble_begin(state_, 0x804C, -3, 999) == NativeNibbleStatus_OK,
           "record fixture live camera/page deliberately differ from every old record epoch");
}


static
void
_nibble_fixture_copy_reference(const NibbleRestoreVector *vector_)
{
  u32 plane;
  u32 row;
  u32 column;
  u32 mask;
  u16 source;
  u16 destination;

  for(plane = 0; plane < 4; plane++)
    {
      mask = (15U << (plane * 4U));
      for(row = 0; row < vector_->expected_rows; row++)
        {
          for(column = 0; column < vector_->width; column++)
            {
              source = (u16)(vector_->expected_source + (row * 84U) + column);
              if(source > 0xBB08U)
                source = (u16)(source - 0xB034U);
              destination = (u16)(vector_->expected_destination + (row * 84U) + column);
              g_NIBBLE_REFERENCE[destination] =
                (u16)(((u32)g_NIBBLE_REFERENCE[destination] & ~mask) |
                      ((u32)g_NIBBLE_REFERENCE[source] & mask));
              g_NIBBLE_HIGH_REFERENCE[destination] =
                (u16)(((u32)g_NIBBLE_HIGH_REFERENCE[destination] & ~mask) |
                      ((u32)g_NIBBLE_HIGH_REFERENCE[source] & mask));
            }
        }
    }
}


static
void
_nibble_fixture_restore_records(NativeNibble *state_, NativeNibbleRecordPage *page_)
{
  // OldY, currentY, oldP, D, clippedD, source, set, Q, H, copiedH, valid.
  static const NibbleRestoreVector vectors[] =
    {
      {100, 103, 0x0AD4, 0x0C7B, 0x0C7B, 0x81F3, 0, 3, 10, 10, 1},
      {100, 108, 0x4590, 0x4737, 0x4833, 0x82EF, 1, 3, 10, 7, 1},
      {260, 100, 0x0AD4, 0x0C7B, 0x0C7B, 0x81F3, 0, 3, 10, 2, 1},
      {295, 100, 0x0AD4, 0x0C7B, 0, 0, 0, 3, 10, 0, 0},
      {100, 120, 0x0AD4, 0x0C7B, 0, 0, 0, 3, 10, 0, 0},
      {100, 100, 0x4590, 0x4590, 0x4590, 0xBB08, 0, 2, 1, 1, 1}
    };
  NativeNibbleRecord saved;
  const NibbleRestoreVector *vector;
  u32 item;

  for(item = 0; item < (sizeof(vectors) / sizeof(vectors[0])); item++)
    {
      vector = &vectors[item];
      _nibble_fixture_record_seed(state_);
      memset(page_, 0, sizeof(*page_));
      page_->camera_y = vector->old_camera;
      page_->origin = vector->origin;
      page_->count = 1;
      page_->records[0].destination = vector->destination;
      page_->records[0].width = (u8)(0x80U | vector->width);
      page_->records[0].height = vector->height;
      saved = page_->records[0];
      _nibble_fixture_copy_reference(vector);
      _require(native_nibble_restore_record(state_, page_, vector->page, 0,
                                             vector->current_camera) == NativeNibbleStatus_OK,
               "old page epoch restores exact full-index rows including BB08 then next-byte wrap");
      if(vector->remains_valid == 0U)
        saved.width &= 0x7FU;
      _require(memcmp(&saved, &page_->records[0], sizeof(saved)) == 0,
               "temporary restore clipping never persists cropped destination or height");
      _nibble_fixture_compare_history(state_);
    }

  page_->count = NativeNibble_RECORD_CAPACITY;
  page_->records[(NativeNibble_RECORD_CAPACITY - 1U)].width = 0;
  _require(native_nibble_restore_record(state_, page_, 1,
                                         (NativeNibble_RECORD_CAPACITY - 1U), 100) ==
             NativeNibbleStatus_OK, "record1856 remains addressable without an invented128-record limit");
  _require(native_nibble_restore_record(state_, page_, 1,
                                         NativeNibble_RECORD_CAPACITY, 100) ==
             NativeNibbleStatus_ARG, "record access cannot exceed the bounded1857-record owner");
  page_->count++;
  _require(native_nibble_restore_record(state_, page_, 0, 0, 100) ==
             NativeNibbleStatus_ARG, "oversized record count is rejected before touching history");
  _nibble_fixture_compare_history(state_);
}


static
void
_nibble_fixture_dry_restore(NativeNibble *state_, NativeNibbleRecordPage *page_)
{
  static const NibbleRestoreVector vectors[] =
    {
      {100, 100, 0x0ad4, 0x0add, 0x0add, 0x8055, 0, 3, 1, 1, 1},
      {100, 100, 0x0ad4, 0x0add, 0x0add, 0x8055, 0, 3, 1, 1, 1},
      {100, 100, 0x41a0, 0x41a0, 0x41a0, 0xb718, 0, 2, 1, 1, 1},
      {100, 100, 0x4590, 0x4590, 0x4590, 0xbb08, 0, 2, 1, 1, 1}
    };
  const NibbleRestoreVector *vector;
  u32 taint[8];
  u32 i;
  u32 q;
  u32 dst;
  u32 src;

  for(i = 0U; i < (sizeof(vectors) / sizeof(vectors[0])); i++)
    {
      _nibble_fixture_record_seed(state_);
      memset(taint, 0, sizeof(taint));
      vector = &vectors[i];
      if(i == 0U)
        {
          for(q = 0U; q < vector->width; q++)
            {
              dst = vector->destination + q;
              src = vector->expected_source + q;
              state_->shadow[dst] = (g_NIBBLE_REFERENCE[dst] = state_->shadow[src]);
              state_->high[dst] = (g_NIBBLE_HIGH_REFERENCE[dst] = state_->high[src]);
            }
        }
      else if(i == 1U)
        taint[0] = 1U;
      memset(page_, 0, sizeof(*page_));
      page_->camera_y = vector->old_camera;
      page_->origin = vector->origin;
      page_->count = 1;
      page_->records[0].destination = vector->destination;
      page_->records[0].width = (u8)(0x80U | vector->width);
      page_->records[0].height = vector->height;
      _nibble_fixture_copy_reference(vector);
      state_->dry_restore_taint = taint;
      _require(native_nibble_restore_record(state_, page_, vector->page, 0,
                                             vector->current_camera) == NativeNibbleStatus_OK,
               "dry restore with dirty, warm retained and seam exceptions");
      state_->dry_restore_taint = NULL;
      _nibble_fixture_compare_history(state_);
    }
}


static
void
_nibble_fixture_water_reference(u16 destination_, u32 width_, u32 rows_)
{
  u32 row;
  u32 column;
  u16 address;

  for(row = 0; row < rows_; row++)
    {
      for(column = 0; column < width_; column++)
        {
          address = (u16)(destination_ + (row * 84U) + column);
          _require(address < NativeNibble_HIGH_WORDS, "authored water vector stays inside HIGH4 owner");
          g_NIBBLE_HIGH_REFERENCE[address] |= 0x8888U;
        }
    }
}


static
void
_nibble_fixture_water_records(NativeNibble *state_, NativeNibbleRecordPage *page_)
{
  // W, oldY, currentY, D, expectedD, expectedRows.
  static const s32 vectors[][6] =
    {
      {102, 100, 100, 0x45E6, 0x468E, 11},
      {102, 100, 90, 0x45E6, 0x468E, 11},
      {102, 100, 100, 0x463A, 0x463A, 13},
      {120, 100, 100, 0x45E6, 0, 0},
      {102, 300, 100, 0x45E6, 0, 0},
      {110, 100, 100, 0x45E6, 0, 0}
    };
  NativeNibbleRecord saved;
  u32 item;

  for(item = 0; item < (sizeof(vectors) / sizeof(vectors[0])); item++)
    {
      _nibble_fixture_record_seed(state_);
      memset(page_, 0, sizeof(*page_));
      page_->camera_y = (s16)vectors[item][1];
      page_->origin = 0x4590;
      page_->count = 1;
      page_->records[0].destination = (u16)vectors[item][3];
      page_->records[0].width = 0x83;
      page_->records[0].height = 10;
      saved = page_->records[0];
      _nibble_fixture_water_reference((u16)vectors[item][4], 4, (u32)vectors[item][5]);
      _require(native_nibble_water_record(state_, page_, 0, vectors[item][0],
                                           vectors[item][2]) == NativeNibbleStatus_OK,
               "water record uses original W+1/H-1 crop and Q+1 by H+3 destination rectangle");
      _require(memcmp(&saved, &page_->records[0], sizeof(saved)) == 0,
               "post-composite water preserves stored dirty geometry and covers source holes too");
      _nibble_fixture_compare_history(state_);
    }
}


// Independent reference writes all four plane bit7 lanes and normalizes the
// third page for EACH byte, including the transition immediately after4590.
static
void
_nibble_fixture_delta_reference(u16 start_, int set_)
{
  u32 column;
  u32 page;
  u16 address;
  u16 destinations[3];

  for(column = 0; column < 81; column++)
    {
      address = (u16)(start_ + column);
      destinations[0] = address;
      destinations[1] = (u16)(address + 0x3ABC);
      destinations[2] = ((s16)address > 0x4590) ?
                          (u16)(address - 0x3ABC) : (u16)(address + 0x7578);
      for(page = 0; page < 3; page++)
        {
          _require(destinations[page] < NativeNibble_HIGH_WORDS,
                   "authored three-page water row remains inside the physical owner");
          if(set_)
            g_NIBBLE_HIGH_REFERENCE[destinations[page]] |= 0x8888U;
          else
            g_NIBBLE_HIGH_REFERENCE[destinations[page]] &= 0x7777U;
        }
    }
}


static
void
_nibble_fixture_water_deltas(NativeNibble *state_)
{
  // BackgroundP, previousW, currentW, set, rowCount, explicit first row starts.
  static const s32 vectors[][8] =
    {
      {0x0AD4, 105, 102, 1, 3, 0x0C78, 0x0C24, 0x0BD0},
      {0x0AD4, 102, 105, 0, 3, 0x0B7C, 0x0BD0, 0x0C24},
      {0x4590, 100, 99, 1, 1, 0x4590, 0, 0},
      {0x4590, 267, 266, 1, 1, 0x7C5C, 0, 0},
      {0x4590, 266, 267, 0, 1, 0x7C08, 0, 0},
      {0x0AD4, 99, 98, 1, 0, 0, 0, 0},
      {0x0AD4, 267, 268, 0, 0, 0, 0, 0}
    };
  u32 item;
  u32 row;

  for(item = 0; item < (sizeof(vectors) / sizeof(vectors[0])); item++)
    {
      _nibble_fixture_record_seed(state_);
      for(row = 0; row < (u32)vectors[item][4]; row++)
        _nibble_fixture_delta_reference((u16)vectors[item][(5U + row)], vectors[item][3]);
      _require(native_nibble_water_delta(state_, (u16)vectors[item][0], 100,
                                          vectors[item][1], vectors[item][2]) ==
                 NativeNibbleStatus_OK,
               "both water directions retain original endpoint inequalities and three-page byte wrapping");
      _nibble_fixture_compare_history(state_);
    }

  _require(native_nibble_water_delta(state_, 0x0AD3, 100, 100, 99) ==
             NativeNibbleStatus_ARG, "water delta rejects a background page outside the original ring");
  _nibble_fixture_compare_history(state_);
}


static
void
_nibble_fixture_records(NativeNibble *state_)
{
  NativeNibbleRecordPage *page;

  _require((sizeof(NativeNibbleRecord) == 4U) &&
           ((2U * sizeof(NativeNibbleRecordPage)) <= NativeNibble_RECORD_OWNER_BYTES) &&
           ((NibbleFixture_ATLAS_BYTES + sizeof(NativeNibbleRecordPage)) <=
            LEVEL_ATLAS_CAPACITY_BYTES),
           "all1857 records use the bounded existing atlas lifetime, not extra stack or RAM");
  page = (NativeNibbleRecordPage *)(g_LEVEL_ATLAS_OWNER + NibbleFixture_ATLAS_BYTES);
  _nibble_fixture_restore_records(state_, page);
  _nibble_fixture_dry_restore(state_, page);
  _nibble_fixture_water_records(state_, page);
  _nibble_fixture_water_deltas(state_);
}


// A malformed second packet exposes only the completed first literal.
static
void
_nibble_fixture_failed_prefix(NativeNibble *state_)
{
  IndexedCelMember member;
  u8 *row;
  u32 bit;
  u32 prefix;
  u32 column;
  u32 value;

  _nibble_fixture_member(&member);
  member.layer_count = 1;
  member.height = 1;
  row = g_NIBBLE_PACKETS[0];
  for(prefix = 1; prefix <= 10; prefix += 3)
    {
      member.width = (u16)(prefix + 1U);
      memset(row, 0, NibbleFixture_ROW_BYTES);
      row[0] = ((NibbleFixture_ROW_BYTES / 4) - 2);
      bit = 8;
      _nibble_fixture_bits(row, &bit, (0x40U | (prefix - 1U)), 8);
      for(column = 0; column < prefix; column++)
        {
          value = ((7U + (column * 9U)) & 31U);
          _nibble_fixture_bits(row, &bit, value, 6);
          _nibble_fixture_reference_pixel(state_, (s32)column, 0, value);
        }

      _nibble_fixture_bits(row, &bit, 0xFF, 8);
      _require(native_nibble_stamp_member(state_, &member, 0, 0, 0, 1, 1, 0) ==
                 NativeNibbleStatus_FORMAT,
               "late packet error preserves scalar, whole-quad and clipped-tail prefixes");
      _nibble_fixture_compare_history(state_);
    }

  _nibble_fixture_member(&member);
}


static
void
_nibble_fixture_cold(NativeNibble *state_)
{
  static const u16 origins[] =
    {
      0x419E, 0x458D, 0x7C59, 0x8049, 0xB716, 0xBB05, 0xFFE0, 0x0B28
    };
  static const u16 pages[] = {0x0AD4, 0x4590, 0x804C};
  IndexedCelMember member;
  NativeNibbleEffect effect;
  NativeNibbleRect rect;
  CCB *output;
  u32 origin;
  u32 phase;
  s32 x;
  s32 y;

  _nibble_fixture_member(&member);
  _nibble_fixture_history(state_);
  _require(native_nibble_set_history_only(state_, 1) == NativeNibbleStatus_OK,
           "cold history writes only three independently proved gap bands");
  for(origin = 0; origin < (sizeof(origins) / sizeof(origins[0])); origin++)
    {
      for(phase = 0; phase < 4; phase++)
        {
          _require(native_nibble_begin(state_, origins[origin], (s32)phase, 0) ==
                     NativeNibbleStatus_OK, "cold begin never clears retained physical history");
          _require(native_nibble_set_width(state_, (phase & 1U) ? 336U : 324U) ==
                     NativeNibbleStatus_OK, "cold filtering retains both original physical row widths");
          rect.x = -3;
          rect.y = -1;
          rect.width = 342;
          rect.height = 169;
          rect.index = (phase + 131U);
          for(y = rect.y; y < (rect.y + rect.height); y++)
            {
              for(x = rect.x; x < (rect.x + rect.width); x++)
                _nibble_fixture_reference_pixel(state_, x, y, rect.index);
            }

          _require(native_nibble_fill(state_, &rect) == NativeNibbleStatus_OK,
                   "cold fill preserves all non-gap physical words");
          _nibble_fixture_member_reference(state_, &member, -1, 0, 0, 8, 7, 0x35);
          _require(native_nibble_stamp_member(state_, &member, -1, 0, 0, 8, 7, 0x35) ==
                     NativeNibbleStatus_OK, "cold material uses original source-index coverage");
          _nibble_fixture_pixels(state_);
          _nibble_fixture_compare_history(state_);
        }
    }
  g_NIBBLE_PACKETS[0][0] = 255;
  _require(native_nibble_stamp_member(state_, &member, 0, -1000, 0, 8, 1, 0) ==
             NativeNibbleStatus_FORMAT,
           "cold offscreen rows still reject an out-of-owner coded6 row extent");
  _nibble_fixture_compare_history(state_);
  _nibble_fixture_member(&member);

  effect.world_x_quads = 1;
  effect.queue_y = 1;
  output = NULL;
  _require((native_nibble_render(state_, &output, &effect) == NativeNibbleStatus_STATE) &&
           (output == NULL), "cold incomplete history cannot fabricate reflection output");
  _require(native_nibble_set_history_only(state_, 0) == NativeNibbleStatus_OK,
           "full painter ownership is explicitly restored");
  rect.x = 0;
  rect.y = 0;
  rect.width = 336;
  rect.height = 167;
  for(origin = 0; origin < (sizeof(pages) / sizeof(pages[0])); origin++)
    {
      rect.index = (origin + 129U);
      _require((native_nibble_begin(state_, pages[origin], 0, 0) == NativeNibbleStatus_OK) &&
               (native_nibble_set_width(state_, 336) == NativeNibbleStatus_OK),
               "authentic three-page initial repaint covers all84 native word columns");
      for(y = 0; y < 167; y++)
        {
          for(x = 0; x < 336; x++)
            _nibble_fixture_reference_pixel(state_, x, y, rect.index);
        }

      _require(native_nibble_fill(state_, &rect) == NativeNibbleStatus_OK,
               "new terrain overwrites every full-index world word while retaining cold gap history");
      _nibble_fixture_compare_history(state_);
    }
}


enum
  {
    NibbleFixture_SOURCE_WIDTH = 32,
    NibbleFixture_SOURCE_HEIGHT = 75,
    NibbleFixture_SOURCE_ROW_BYTES = 64,
    NibbleFixture_SOURCE_KEY = 256
  };

// Authored indices and independently encoded packets share only this input
// owner. Expected pixels always read indices, never decode the packet output.
typedef struct NibbleSourceFixture
{
  IndexedCelMember member;
  u32 records[26];
  CCB layers[8];
  u16 indices[NibbleFixture_SOURCE_WIDTH * NibbleFixture_SOURCE_HEIGHT];
  u8 packets[8][NibbleFixture_SOURCE_HEIGHT * NibbleFixture_SOURCE_ROW_BYTES];
} NibbleSourceFixture;


static
void
_nibble_fixture_source_init(NibbleSourceFixture *source_, u32 width_, u32 height_, u32 flags_)
{
  u32 pixel;

  _require((width_ <= NibbleFixture_SOURCE_WIDTH) &&
           (height_ <= NibbleFixture_SOURCE_HEIGHT), "authored source fits existing atlas scratch");
  memset(source_, 0, sizeof(*source_));
  source_->member.bytes = (const u8 *)source_->records;
  source_->member.size = sizeof(source_->records);
  source_->member.width = (u16)width_;
  source_->member.height = (u16)height_;
  source_->member.flags = (u16)flags_;
  for(pixel = 0; pixel < (width_ * height_); pixel++)
    source_->indices[pixel] = NibbleFixture_SOURCE_KEY;
}


static
void
_nibble_fixture_source_row(NibbleSourceFixture *source_, u32 group_, u32 y_)
{
  u8 *row = (source_->packets[group_] + (y_ * NibbleFixture_SOURCE_ROW_BYTES));
  const u16 *indices = (source_->indices + (y_ * source_->member.width));
  u32 x = 0;
  u32 bit = 8;
  u32 count;
  u32 value;
  u32 kind;
  int covered;

  row[0] = ((NibbleFixture_SOURCE_ROW_BYTES / 4) - 2);
  while(x < source_->member.width)
    {
      value = indices[x];
      covered = ((value < 256U) && ((value / 32U) == group_));
      count = 1;
      while((x + count) < source_->member.width)
        {
          if(covered ? (indices[(x + count)] != value) :
             ((indices[(x + count)] < 256U) &&
              ((indices[(x + count)] / 32U) == group_)))
            break;
          count++;
        }

      kind = 2;
      if(covered)
        kind = ((count > 1U) ? 3U : 1U);
      _nibble_fixture_bits(row, &bit, ((kind << 6) | (count - 1U)), 8);
      if(covered)
        _nibble_fixture_bits(row, &bit, (value & 31U), 6);
      x += count;
    }

  _nibble_fixture_bits(row, &bit, 0, 8);
  _require(bit <= (NibbleFixture_SOURCE_ROW_BYTES * 8U), "authored row fits fixed packet scratch");
}


static
void
_nibble_fixture_source_encode(NibbleSourceFixture *source_)
{
  u32 groups = 0;
  u32 pixel;
  u32 group;
  u32 layer = 0;
  u32 y;
  u8 *record;
  u8 *header = (u8 *)source_->records;

  for(pixel = 0; pixel < ((u32)source_->member.width * source_->member.height); pixel++)
    {
      if(source_->indices[pixel] < 256U)
        groups |= (1U << (source_->indices[pixel] / 32U));
    }

  for(group = 0; group < 8; group++)
    {
      if((groups & (1U << group)) == 0U)
        continue;
      for(y = 0; y < source_->member.height; y++)
        _nibble_fixture_source_row(source_, group, y);
      _require(InitCel(&source_->layers[layer], source_->member.width,
                       source_->member.height, 6, 0) > 0,
               "source fixture retains real coded consumer geometry");
      source_->layers[layer].ccb_Flags |= (CCB_PACKED | CCB_BGND | CCB_NOBLK | CCB_SPABS);
      source_->layers[layer].ccb_SourcePtr = (CelData *)source_->packets[group];
      record = (header + 8U + (layer * 12U));
      record[1] = (u8)group;
      _nibble_fixture_put32(record + 4, (u32)&source_->layers[layer]);
      _nibble_fixture_put32(record + 8,
                            (88U + ((u32)source_->member.height * NibbleFixture_SOURCE_ROW_BYTES)));
      layer++;
    }

  source_->member.layer_count = (u16)layer;
  header[1] = (u8)source_->member.width;
  header[3] = (u8)source_->member.height;
  header[5] = (u8)layer;
  header[7] = (u8)source_->member.flags;
}


static
u32
_nibble_fixture_source_hash(const NibbleSourceFixture *source_)
{
  const u8 *bytes = (const u8 *)source_;
  u32 hash = 2166136261U;
  u32 byte;

  for(byte = 0; byte < sizeof(*source_); byte++)
    hash = ((hash ^ bytes[byte]) * 16777619U);
  return hash;
}


static
void
_nibble_fixture_reference_index_at(u32 address_, u32 plane_, u32 index_)
{
  u32 shift = (plane_ * 4U);
  u32 mask = (15U << shift);

  _require((address_ < NativeNibble_HIGH_WORDS) && (plane_ < 4U),
           "authored physical index fits LOW4/HIGH4 reference owners");
  g_NIBBLE_REFERENCE[address_] =
    (u16)(((u32)g_NIBBLE_REFERENCE[address_] & ~mask) | ((index_ & 15U) << shift));
  g_NIBBLE_HIGH_REFERENCE[address_] =
    (u16)(((u32)g_NIBBLE_HIGH_REFERENCE[address_] & ~mask) | ((index_ >> 4) << shift));
}


static
u32
_nibble_fixture_reference_index_at_read(u32 address_, u32 plane_)
{
  u32 shift = (plane_ * 4U);

  return (((g_NIBBLE_REFERENCE[address_] >> shift) & 15U) |
           (((g_NIBBLE_HIGH_REFERENCE[address_] >> shift) & 15U) << 4));
}


typedef struct NibblePublishVector
{
  s16 camera_x;
  s16 camera_y;
  NativeNibbleSubmission submission;
  NativeNibbleRecord expected;
  NativeNibbleStatus status;
} NibblePublishVector;


static
void
_nibble_fixture_publish_records(NativeNibble *state_, NativeNibbleRecordPage *page_)
{
  // SPRi metadata is authored independently of raster dimensions and dispatch.
  static const NibblePublishVector vectors[] =
    {
      {0, 100, {5, 110, 4, 20, 0, 0, 0}, {0x0E21, 0x84, 20}, NativeNibbleStatus_OK},
      {3, 100, {-2, 98, 5, 10, 0, 0, 0}, {0x0AD4, 0x83, 8}, NativeNibbleStatus_OK},
      {0, 100, {79, 100, 4, 10, 0, 0, 0}, {0x0B23, 0x82, 10}, NativeNibbleStatus_OK},
      {3, 100, {80, 100, 4, 10, 0, 0, 0}, {0x0B24, 0x82, 10}, NativeNibbleStatus_OK},
      {0, 100, {80, 100, 4, 10, 0, 0, 0}, {0, 0, 0}, NativeNibbleStatus_OK},
      {-3, 100, {0, 100, 4, 10, 0, 0, 0}, {0x0AD5, 0x84, 10}, NativeNibbleStatus_OK},
      {0, 100, {5, 110, 4, 20, 0, 0xF9, 1}, {0x0E21, 0x85, 20}, NativeNibbleStatus_OK},
      {0, 100, {5, 110, 4, 20, 0, 0xFA, 1}, {0x0E21, 0x85, 20}, NativeNibbleStatus_OK},
      {3, 100, {79, 110, 4, 20, 0, 1, 3}, {0x0E6B, 0x83, 0x94}, NativeNibbleStatus_OK},
      {0, 100, {5, 110, 4, 20, 0x80, 0, 1}, {0x0E21, 0x84, 0x94}, NativeNibbleStatus_OK},
      {0, 100, {5, 110, 1, 1, 0, 0xFF, 1}, {0x0E21, 0x88, 0xA0}, NativeNibbleStatus_OK},
      {0, 100, {5, 110, 4, 20, 0, 0xFD, 1}, {0, 0, 0}, NativeNibbleStatus_OK},
      {0, 100, {5, 110, 4, 20, 0, 0xFE, 1}, {0, 0, 0}, NativeNibbleStatus_OK},
      {0, 100, {5, 110, 4, 20, 0, 0xFC, 1}, {0x0E21, 0x85, 20}, NativeNibbleStatus_OK},
      {0, 100, {-4, 100, 4, 10, 0, 0, 0}, {0, 0, 0}, NativeNibbleStatus_OK},
      {0, 100, {0, 90, 4, 10, 0, 0, 0}, {0, 0, 0}, NativeNibbleStatus_OK},
      {0, 100, {4, 265, 4, 10, 0, 0, 0}, {0x40FC, 0x84, 2}, NativeNibbleStatus_OK},
      {0, 100, {0, 100, 4, 128, 0, 0, 0}, {0, 0, 0}, NativeNibbleStatus_FORMAT},
      {-3, 100, {32767, 100, 1, 1, 0, 0, 0}, {0, 0, 0}, NativeNibbleStatus_OK},
      {0, 32767, {0, -32768, 1, 1, 0, 0, 0}, {0x0B28, 0x81, 1}, NativeNibbleStatus_OK}
    };
  const NibblePublishVector *vector;
  NibbleRestoreVector restore;
  u32 item;

  for(item = 0; item < (sizeof(vectors) / sizeof(vectors[0])); item++)
    {
      vector = &vectors[item];
      _nibble_fixture_record_seed(state_);
      memset(page_, 0, sizeof(*page_));
      _require(native_nibble_begin(state_, 0x0AD4, vector->camera_x, vector->camera_y) ==
                 NativeNibbleStatus_OK, "publisher admits authored signed camera epoch");
      _require(native_nibble_publish_record(state_, page_, &vector->submission) == vector->status,
               "04bc publication preserves clipping, class, special mode and overflow status");
      _require(page_->count == ((vector->status == NativeNibbleStatus_OK) ? 1U : 0U),
               "each admitted queue slot publishes exactly once, including invalid FD/FE records");
      _require(memcmp(&page_->records[0], &vector->expected, sizeof(vector->expected)) == 0,
               "published destination/width/height bytes equal independent source geometry");
      _nibble_fixture_compare_history(state_);
      if(vector->status == NativeNibbleStatus_OK)
        _require((page_->origin == 0x0AD4) && (page_->camera_y == vector->camera_y),
                 "first publication captures its own old page epoch");
      else
        _require((page_->origin == 0U) && (page_->camera_y == 0),
                 "unrepresentable source geometry leaves the unpublished epoch untouched");
      if((vector->expected.width == 0U) || (vector->camera_y == 32767))
        continue;
      memset(&restore, 0, sizeof(restore));
      restore.expected_destination = vector->expected.destination;
      restore.expected_source = (u16)(vector->expected.destination + 0x7578U);
      restore.width = (u8)(vector->expected.width & 0x7FU);
      restore.expected_rows = (u8)(vector->expected.height & 0x7FU);
      _nibble_fixture_copy_reference(&restore);
      _require(native_nibble_restore_record(state_, page_, 0, 0, vector->camera_y) ==
                 NativeNibbleStatus_OK, "published F9/FA/font/FF records actually drive full-index restore");
      _nibble_fixture_compare_history(state_);
    }
}


static
void
_nibble_fixture_publish_capacity(NativeNibble *state_, NativeNibbleRecordPage *page_)
{
  NativeNibbleRecordPage *snapshot = (page_ + 1);
  NativeNibbleSubmission submission;
  u32 record;

  _nibble_fixture_record_seed(state_);
  memset(page_, 0, sizeof(*page_));
  memset(&submission, 0, sizeof(submission));
  submission.world_x_quads = 1;
  submission.world_y = 101;
  submission.width_quads = 1;
  submission.height = 1;
  _require(native_nibble_begin(state_, 0x0AD4, 0, 100) == NativeNibbleStatus_OK,
           "full record owner begins one source epoch");
  for(record = 0; record < NativeNibble_RECORD_CAPACITY; record++)
    _require(native_nibble_publish_record(state_, page_, &submission) == NativeNibbleStatus_OK,
             "all1857 source queue slots publish without truncation");
  _require((page_->count == NativeNibble_RECORD_CAPACITY) &&
           (page_->records[(NativeNibble_RECORD_CAPACITY - 1U)].destination == 0x0B29) &&
           (page_->records[(NativeNibble_RECORD_CAPACITY - 1U)].width == 0x81) &&
           (page_->records[(NativeNibble_RECORD_CAPACITY - 1U)].height == 1),
           "last admitted source queue slot retains complete geometry");
  memcpy(snapshot, page_, sizeof(*page_));
  _require((native_nibble_publish_record(state_, page_, &submission) == NativeNibbleStatus_CAPACITY) &&
           (memcmp(snapshot, page_, sizeof(*page_)) == 0),
           "record1858 reports CAPACITY without dropping or rewriting any prior record");
  page_->count = 1;
  memcpy(snapshot, page_, sizeof(*page_));
  _require(native_nibble_begin(state_, 0x0AD4, 0, 101) == NativeNibbleStatus_OK,
           "live camera changes independently from old record epoch");
  _require((native_nibble_publish_record(state_, page_, &submission) == NativeNibbleStatus_STATE) &&
           (memcmp(snapshot, page_, sizeof(*page_)) == 0),
           "a changed camera cannot reinterpret or append to an old page generation");
  _require(native_nibble_begin(state_, 0x0AD5, 0, 100) == NativeNibbleStatus_OK,
           "live page origin changes independently from old record epoch");
  _require((native_nibble_publish_record(state_, page_, &submission) == NativeNibbleStatus_STATE) &&
           (memcmp(snapshot, page_, sizeof(*page_)) == 0),
           "a changed physical page cannot silently replace an existing publication epoch");
  memset(page_, 0, sizeof(*page_));
  _require(native_nibble_begin(state_, 0x804C, 0, 100) == NativeNibbleStatus_OK,
           "publisher admits the last actual selected-page origin");
  _require((native_nibble_publish_record(state_, page_, &submission) == NativeNibbleStatus_OK) &&
           (page_->origin == 0x804C) && (page_->records[0].destination == 0x80A1),
           "publication captures the selected page, not an assumed background origin");
  memcpy(snapshot, page_, sizeof(*page_));
  _require(native_nibble_begin(state_, 0x804D, 0, 100) == NativeNibbleStatus_OK,
           "publication origin negative does not invent a seed or page clear");
  _require((native_nibble_publish_record(state_, page_, &submission) == NativeNibbleStatus_ARG) &&
           (memcmp(snapshot, page_, sizeof(*page_)) == 0),
           "publication outside the selected-page ring preserves the entire old page");
  _nibble_fixture_compare_history(state_);
}


static
void
_nibble_fixture_source_reference(const NativeNibble *state_,
                                 const NibbleSourceFixture *source_,
                                 const NativeNibbleBlit *blit_,
                                 int alias_, const u8 *cache_)
{
  u32 row;
  u32 column;
  u32 repeat;
  u32 source_x;
  u32 source_y;
  u32 index;

  for(row = 0; row < blit_->rows; row++)
    {
      source_y = (blit_->source_y + row);
      for(column = 0; column < blit_->width; column++)
        {
          source_x = (blit_->source_x + column);
          index = source_->indices[(source_y * source_->member.width) + source_x];
          if(index == NibbleFixture_SOURCE_KEY)
            continue;
          if(blit_->material == NativeNibbleMaterial_HURT)
            index = ((source_->member.flags & IndexedCel_MEMBER_MASKED) != 0U) ?
                      53U : (32U | (index & 15U));
          else if(blit_->material != 0U)
            index = blit_->material;
          else if(alias_ && (source_y == 1U) && (source_x >= 4U) && (source_x < 8U))
            index = cache_[(source_x - 4U)];
          for(repeat = 0; repeat < blit_->repeat_x; repeat++)
            _nibble_fixture_reference_pixel(state_,
                                             (blit_->x + (s32)((column * blit_->repeat_x) + repeat)),
                                             (blit_->y + (s32)row), index);
        }
    }
}


static
void
_nibble_fixture_cache_terrain(NativeNibble *state_, const u8 *cache_)
{
  NativeNibbleRect rect;
  u32 plane;

  _require(native_nibble_begin(state_, 0x4590, 0, 0) == NativeNibbleStatus_OK,
           "cache mutation uses the actual inclusive background endpoint");
  _require(native_nibble_terrain(state_, NativeNibbleTerrain_BACKGROUND, 0) ==
             NativeNibbleStatus_OK, "ordinary terrain mutation selects all three physical pages");
  rect.y = 0;
  rect.width = 1;
  rect.height = 1;
  for(plane = 0; plane < 4; plane++)
    {
      rect.x = (s32)plane;
      rect.index = cache_[plane];
      _nibble_fixture_reference_index_at(0x4590, plane, cache_[plane]);
      _nibble_fixture_reference_index_at(0x804C, plane, cache_[plane]);
      _nibble_fixture_reference_index_at(0xBB08, plane, cache_[plane]);
      _require(native_nibble_fill(state_, &rect) == NativeNibbleStatus_OK,
               "ordinary covered terrain replaces every full8-bit cache byte, including FE");
    }

  _require(native_nibble_terrain(state_, NativeNibbleTerrain_NORMAL, 0) ==
             NativeNibbleStatus_OK, "sprite consumption does not inherit background replication");
  _require(native_nibble_begin(state_, 0x0AD4, 3, 100) == NativeNibbleStatus_OK,
           "cache consumer uses independently phased destination geometry");
}


static
void
_nibble_fixture_cache_alias(NativeNibble *state_, NibbleSourceFixture *source_)
{
  static const u8 seed[4] = {129, 254, 200, 200};
  IndexedCelMember other;
  NativeNibbleBlit blit;
  u32 identity[26];
  u8 indices[4];
  u8 cache[4];
  u32 x;
  u32 y;
  u32 coverage;
  u32 value;
  u32 plane;
  u32 variant;
  u32 input_hash;

  _nibble_fixture_source_init(source_, 12, 3, IndexedCel_MEMBER_MASKED);
  source_->indices[16] = 129;
  for(x = 18; x < 24; x++)
    source_->indices[x] = 200;
  source_->indices[24] = 7;
  _nibble_fixture_source_encode(source_);
  input_hash = _nibble_fixture_source_hash(source_);
  _nibble_fixture_record_seed(state_);
  _require(native_nibble_seed_cache(state_, &source_->member, &x, &y, &coverage, indices) ==
             NativeNibbleStatus_OK, "masked source cache derives its first nonempty quartet");
  _require((x == 4U) && (y == 1U) && (coverage == 13U) &&
           (memcmp(indices, seed, sizeof(seed)) == 0),
           "first nonempty quartet is not quad0, first row or lowest group's first pixel");
  for(plane = 0; plane < 4; plane++)
    _nibble_fixture_reference_index_at(0xBB08, plane, seed[plane]);
  _nibble_fixture_compare_history(state_);
  _require(native_nibble_bind_cache_owner(state_, &source_->member) == NativeNibbleStatus_OK,
           "cache identity binds the genuine masked source view once");
  _require(native_nibble_bind_cache_owner(state_, &source_->member) == NativeNibbleStatus_STATE,
           "a second bind cannot silently reseed an already mutable cache owner");
  memset(&blit, 0, sizeof(blit));
  blit.x = 11;
  blit.y = 20;
  blit.source_x = 4;
  blit.source_y = 1;
  blit.width = 8;
  blit.rows = 1;
  blit.repeat_x = 1;
  for(value = 0; value < 256; value++)
    {
      for(plane = 0; plane < 4; plane++)
        cache[plane] = (u8)((value + (plane * 67U)) & 255U);
      _nibble_fixture_cache_terrain(state_, cache);
      _nibble_fixture_source_reference(state_, source_, &blit, 1, cache);
      _require(native_nibble_stamp_member_crop(state_, &source_->member, &blit) ==
                 NativeNibbleStatus_OK, "ordinary repeat spans consume CURRENT full-index cache bytes");
      _nibble_fixture_compare_history(state_);
    }

  cache[0] = 254;
  cache[1] = 17;
  cache[2] = 202;
  cache[3] = 128;
  _nibble_fixture_cache_terrain(state_, cache);
  _require(native_nibble_bind_cache_owner(state_, &source_->member) == NativeNibbleStatus_STATE,
           "duplicate bind after terrain mutation cannot restore immutable cache seed colors");
  _nibble_fixture_compare_history(state_);
  memcpy(identity, source_->records, sizeof(identity));
  other = source_->member;
  other.bytes = (const u8 *)identity;
  for(variant = 0; variant < 5; variant++)
    {
      blit.x = 1;
      blit.y = (s32)(10U + variant);
      blit.source_x = 4;
      blit.width = 8;
      blit.repeat_x = 1;
      blit.material = 0;
      if(variant == 0U)
        {
          blit.x = -4;
          blit.y = 166;
          blit.source_x = 6;
          blit.width = 2;
          blit.repeat_x = 3;
        }
      else if(variant == 1U)
        {
          blit.x = 315;
          blit.y = 165;
          blit.source_x = 6;
          blit.width = 6;
          blit.repeat_x = 2;
        }
      else if(variant == 2U)
        blit.material = NativeNibbleMaterial_HURT;
      else if(variant == 3U)
        blit.material = 5;
      _nibble_fixture_source_reference(state_, source_, &blit, (variant != 4U), cache);
      _require(native_nibble_stamp_member_crop(state_,
                                               (variant == 4U) ? &other : &source_->member,
                                               &blit) == NativeNibbleStatus_OK,
               "cropped/repeated cache aliases preserve holes and bypass nonzero materials or other owners");
      _nibble_fixture_compare_history(state_);
    }

  _require(_nibble_fixture_source_hash(source_) == input_hash,
           "mutable cache consumption never patches immutable source packets or metadata");
  _nibble_fixture_history(state_);
  _require(native_nibble_begin(state_, 0x0AD4, 3, 100) == NativeNibbleStatus_OK,
           "a new physical seed reopens normal source consumption");
  blit.material = 0;
  _nibble_fixture_source_reference(state_, source_, &blit, 0, cache);
  _require(native_nibble_stamp_member_crop(state_, &source_->member, &blit) ==
             NativeNibbleStatus_OK, "history seed expires cache identity rather than retaining stale aliases");
  _nibble_fixture_compare_history(state_);
}


static
void
_nibble_fixture_cache_full_quartet(NativeNibble *state_, NibbleSourceFixture *source_)
{
  static const u8 seed[4] = {129, 130, 200, 200};
  static const u8 current[4] = {254, 255, 0, 202};
  NativeNibbleBlit blit;
  u32 plane;
  u32 input_hash;

  _nibble_fixture_source_init(source_, 12, 3, IndexedCel_MEMBER_MASKED);
  for(plane = 0; plane < 4; plane++)
    source_->indices[(16U + plane)] = seed[plane];
  source_->indices[24] = 7;
  _nibble_fixture_source_encode(source_);
  input_hash = _nibble_fixture_source_hash(source_);
  _nibble_fixture_record_seed(state_);
  _require(native_nibble_bind_cache_owner(state_, &source_->member) == NativeNibbleStatus_OK,
           "all four planes of a nonzero source quartet retain immutable coverage");
  for(plane = 0; plane < 4; plane++)
    _nibble_fixture_reference_index_at(0xBB08, plane, seed[plane]);
  _nibble_fixture_cache_terrain(state_, current);
  memset(&blit, 0, sizeof(blit));
  blit.x = 1;
  blit.y = 20;
  blit.source_x = 4;
  blit.source_y = 1;
  blit.width = 4;
  blit.rows = 1;
  blit.repeat_x = 2;
  _nibble_fixture_source_reference(state_, source_, &blit, 1, current);
  _require(native_nibble_stamp_member_crop(state_, &source_->member, &blit) ==
             NativeNibbleStatus_OK, "covered FE/FF/black source mutations remain opaque on every plane");
  _nibble_fixture_compare_history(state_);
  _require(_nibble_fixture_source_hash(source_) == input_hash,
           "full-quartet mutation never patches immutable packet values or coverage");
  _nibble_fixture_history(state_);
}


static
void
_nibble_fixture_source_column(NativeNibble *state_, NibbleSourceFixture *source_)
{
  NativeNibbleBlit blit;
  u32 x;
  u32 y;
  u32 variant;
  u32 input_hash;

  _nibble_fixture_source_init(source_, 32, 75, 0);
  for(y = 0; y < 75; y++)
    {
      for(x = 0; x < 32; x++)
        source_->indices[(y * 32U) + x] = (u16)((x < 12U) ? 17U : 33U);
      for(x = 12; x < 16; x++)
        source_->indices[(y * 32U) + x] = (u16)(128U + y);
    }

  _nibble_fixture_source_encode(source_);
  input_hash = _nibble_fixture_source_hash(source_);
  memset(&blit, 0, sizeof(blit));
  blit.source_x = 12;
  blit.width = 4;
  for(variant = 0; variant < 2; variant++)
    {
      _nibble_fixture_record_seed(state_);
      _require(native_nibble_begin(state_, 0x0AD4, -1, 100) == NativeNibbleStatus_OK,
               "four-pixel column uses signed camera phase and exact source pixel units");
      blit.x = ((variant == 0U) ? 10 : 314);
      blit.y = ((variant == 0U) ? 10 : 160);
      blit.source_y = ((variant == 0U) ? 0U : 72U);
      blit.rows = ((variant == 0U) ? 75U : 3U);
      blit.repeat_x = ((variant == 0U) ? 1U : 3U);
      _nibble_fixture_source_reference(state_, source_, &blit, 0, NULL);
      _require(native_nibble_stamp_member_crop(state_, &source_->member, &blit) ==
                 NativeNibbleStatus_OK,
               "four-pixel COLUMN retains every source index128..202 before integral repeat and clipping");
      _nibble_fixture_compare_history(state_);
    }

  blit.source_x = 31;
  _require(native_nibble_stamp_member_crop(state_, &source_->member, &blit) ==
             NativeNibbleStatus_ARG, "source crop cannot read neighboring row or payload padding");
  blit.source_x = 32;
  blit.width = 0;
  _require(native_nibble_stamp_member_crop(state_, &source_->member, &blit) ==
             NativeNibbleStatus_OK, "valid zero-width crop leaves all physical words untouched");
  _nibble_fixture_compare_history(state_);
  _require(_nibble_fixture_source_hash(source_) == input_hash,
           "COLUMN preserves every immutable source value, packet and padding byte");
}


static
void
_nibble_fixture_foreground_reference(const NibbleSourceFixture *source_,
                                     const NativeNibbleForeground *rect_)
{
  u32 row;
  u32 pixel;
  u32 address;
  u32 plane;
  u32 index;
  u32 destination;

  for(row = 0; row < rect_->height; row++)
    {
      for(pixel = 0; pixel < ((u32)rect_->width_quads * 4U); pixel++)
        {
          address = ((u32)rect_->destination + (row * 84U) + (pixel / 4U));
          plane = (pixel & 3U);
          destination = _nibble_fixture_reference_index_at_read(address, plane);
          if((rect_->op == NativeNibbleForegroundOp_ORB_DEST_GE127) && (destination < 127U))
            continue;
          if(rect_->op == NativeNibbleForegroundOp_DEST_AND8F)
            index = (destination & 143U);
          else
            {
              index = source_->indices[(((rect_->source_y + row) * 32U) +
                                         rect_->source_x + pixel)];
              if(index == NibbleFixture_SOURCE_KEY)
                {
                  if(rect_->op != NativeNibbleForegroundOp_COPY_OPAQUE)
                    continue;
                  index = 127;
                }
              if((rect_->op == NativeNibbleForegroundOp_HIGHBIT_GATE) && (index >= 128U))
                index = (128U | (destination & 15U));
            }

          _nibble_fixture_reference_index_at(address, plane, index);
        }
    }
}


static
void
_nibble_fixture_foreground(NativeNibble *state_, NibbleSourceFixture *source_)
{
  static const u16 colors[8] = {256, 0, 126, 128, 129, 202, 255, 31};
  NativeNibbleForeground rect;
  u32 x;
  u32 y;
  u32 op;
  u32 input_hash;

  _nibble_fixture_source_init(source_, 32, 32, 0);
  for(y = 0; y < 32; y++)
    {
      for(x = 0; x < 32; x++)
        source_->indices[(y * 32U) + x] = colors[(x & 7U)];
    }

  _nibble_fixture_source_encode(source_);
  input_hash = _nibble_fixture_source_hash(source_);
  memset(&rect, 0, sizeof(rect));
  rect.destination = 0x0C00;
  rect.source_x = 4;
  rect.source_y = 7;
  rect.width_quads = 3;
  rect.height = 2;
  for(op = 0; op <= NativeNibbleForegroundOp_HIGHBIT_GATE; op++)
    {
      _nibble_fixture_record_seed(state_);
      _require(native_nibble_begin(state_, 0x0AD4, 3, 200) == NativeNibbleStatus_OK,
               "foreground selected-page address is independent of presentation camera");
      _require(native_nibble_terrain(state_, NativeNibbleTerrain_ROW, -1) == NativeNibbleStatus_OK,
               "foreground must ignore even an active wet three-page terrain policy");
      rect.op = (NativeNibbleForegroundOp)op;
      _nibble_fixture_foreground_reference(source_, &rect);
      _require(native_nibble_foreground_member(state_,
                                               (op == NativeNibbleForegroundOp_DEST_AND8F) ?
                                                 NULL : &source_->member, &rect) ==
                 NativeNibbleStatus_OK,
               "foreground keyed/opaque127/AND8F/highbit gate writes independently expected full indices");
      _nibble_fixture_compare_history(state_);
    }

  rect.destination = 0xBB08;
  rect.source_x = 0;
  rect.source_y = 0;
  rect.width_quads = 1;
  rect.height = 1;
  rect.op = NativeNibbleForegroundOp_COPY_OPAQUE;
  _nibble_fixture_foreground_reference(source_, &rect);
  _require(native_nibble_foreground_member(state_, &source_->member, &rect) ==
             NativeNibbleStatus_OK, "selected foreground endpoint preserves opaque127 and black at BB08");
  _nibble_fixture_compare_history(state_);
  rect.width_quads = 2;
  _require(native_nibble_foreground_member(state_, &source_->member, &rect) ==
             NativeNibbleStatus_ARG, "foreground cannot overwrite beyond inclusive BB08");
  rect.destination = 0x0C00;
  rect.width_quads = 1;
  rect.source_x = 2;
  _require(native_nibble_foreground_member(state_, &source_->member, &rect) ==
             NativeNibbleStatus_ARG, "foreground source column must be pixel-quad aligned");
  rect.source_x = 0;
  _require(native_nibble_foreground_member(state_, NULL, &rect) == NativeNibbleStatus_ARG,
           "only source-free AND8F may omit a nonempty source tile");
  _require(native_nibble_set_history_only(state_, 1) == NativeNibbleStatus_OK,
           "foreground state negative selects intentionally incomplete cold history");
  _require(native_nibble_foreground_member(state_, &source_->member, &rect) ==
             NativeNibbleStatus_STATE, "foreground cannot manufacture destination indices in cold history");
  _require(native_nibble_set_history_only(state_, 0) == NativeNibbleStatus_OK,
           "foreground negative restores full history ownership");
  rect.width_quads = 0;
  _require(native_nibble_foreground_member(state_, NULL, &rect) == NativeNibbleStatus_OK,
           "empty foreground callback changes no physical word");
  _require(native_nibble_terrain(state_, NativeNibbleTerrain_NORMAL, 0) == NativeNibbleStatus_OK,
           "foreground fixture restores ordinary single-page ownership");
  _nibble_fixture_compare_history(state_);
  _require(_nibble_fixture_source_hash(source_) == input_hash,
           "all foreground operations leave source metadata, packets and padding immutable");
}


// Original09d5 paints8 quads by28 rows; its independently published FF dirty
// record remains8 by32. Rotate each discriminator through all four VGA planes.
static
void
_nibble_fixture_orb(NativeNibble *state_, NibbleSourceFixture *source_)
{
  // Source, initial full destination index.256 represents the original127 key.
  static const u16 cases[16][2] =
    {
      {47, 126},
      {47, 127},
      {47, 200},
      {256, 255},
      {47, 15},
      {47, 127},
      {47, 143},
      {47, 255},
      {202, 14},
      {202, 126},
      {202, 142},
      {202, 254},
      {0, 128},
      {255, 128},
      {128, 127},
      {256, 127}
    };
  NativeNibbleForeground rect;
  u32 x;
  u32 y;
  u32 entry;
  u32 address;
  u32 input_hash;

  _nibble_fixture_source_init(source_, 32, 32, 0);
  for(y = 0; y < 32; y++)
    {
      for(x = 0; x < 32; x++)
        source_->indices[(y * 32U) + x] = cases[((x + y) & 15U)][0];
    }

  _nibble_fixture_source_encode(source_);
  input_hash = _nibble_fixture_source_hash(source_);
  _nibble_fixture_record_seed(state_);
  for(y = 0; y < 32; y++)
    {
      for(x = 0; x < 32; x++)
        {
          entry = ((x + y) & 15U);
          address = ((0x0C00U + (y * 84U)) + (x / 4U));
          _nibble_fixture_reference_index_at(address, (x & 3U), cases[entry][1]);
        }
    }

  // These are authored inputs, not a snapshot of candidate-rendered output.
  memcpy(state_->shadow, g_NIBBLE_REFERENCE, NibbleFixture_REFERENCE_BYTES);
  memcpy(state_->high, g_NIBBLE_HIGH_REFERENCE, NativeNibble_HIGH_BYTES);
  _require(native_nibble_begin(state_, 0x0AD4, 3, 200) == NativeNibbleStatus_OK,
           "orb callback uses selected physical geometry, not camera-scaled source coordinates");
  _require(native_nibble_terrain(state_, NativeNibbleTerrain_INITIAL, -1) ==
             NativeNibbleStatus_OK, "orb must ignore active wet background terrain transforms");
  memset(&rect, 0, sizeof(rect));
  rect.destination = 0x0C00;
  rect.width_quads = 8;
  rect.height = 28;
  rect.op = NativeNibbleForegroundOp_ORB_DEST_GE127;
  _nibble_fixture_foreground_reference(source_, &rect);
  _require(native_nibble_foreground_member(state_, &source_->member, &rect) ==
             NativeNibbleStatus_OK,
           "orb gates on full destination127 and source127, retaining complete source indices on all planes");
  _nibble_fixture_compare_history(state_);
  _require(_nibble_fixture_source_hash(source_) == input_hash,
           "orb leaves source packets and rows28..31 immutable while preserving all outside-ROI history");
  rect.op = (NativeNibbleForegroundOp)(NativeNibbleForegroundOp_ORB_DEST_GE127 + 1);
  _require(native_nibble_foreground_member(state_, &source_->member, &rect) ==
             NativeNibbleStatus_ARG, "foreground rejects enum values beyond the additive orb operation");
  _require(native_nibble_terrain(state_, NativeNibbleTerrain_NORMAL, 0) == NativeNibbleStatus_OK,
           "orb fixture restores ordinary single-page ownership");
  _nibble_fixture_compare_history(state_);
}


static
void
_nibble_fixture_stages(NativeNibble *state_)
{
  NativeNibbleRecordPage *page;
  NibbleSourceFixture *source;

  _require((NibbleFixture_ATLAS_BYTES + NativeNibble_RECORD_OWNER_BYTES +
            sizeof(NibbleSourceFixture)) <= LEVEL_ATLAS_CAPACITY_BYTES,
           "publisher, source and physical reference owners fit the existing unloaded atlas");
  page = (NativeNibbleRecordPage *)(g_LEVEL_ATLAS_OWNER + NibbleFixture_ATLAS_BYTES);
  source = (NibbleSourceFixture *)((u8 *)page + NativeNibble_RECORD_OWNER_BYTES);
  _nibble_fixture_publish_records(state_, page);
  _nibble_fixture_publish_capacity(state_, page);
  _nibble_fixture_cache_alias(state_, source);
  _nibble_fixture_cache_full_quartet(state_, source);
  _nibble_fixture_source_column(state_, source);
  _nibble_fixture_foreground(state_, source);
  _nibble_fixture_orb(state_, source);
}


enum
  {
    WorldActorFixture_WIDTH = 32,
    WorldActorFixture_SMALL_HEIGHT = 8,
    WorldActorFixture_TALL_HEIGHT = 64,
    WorldActorFixture_TAIL_HEIGHT = 11,
    WorldActorFixture_TOTAL_HEIGHT =
      (WorldActorFixture_TALL_HEIGHT + WorldActorFixture_TAIL_HEIGHT),
    WorldActorFixture_GROUPS = 8,
    WorldActorFixture_ROW_BYTES = 64,
    WorldActorFixture_MEMBER_HEADER = 104,
    WorldActorFixture_CEL_HEADER = 88,
    WorldActorFixture_BANK_DIRECTORY = 2056,
    WorldActorFixture_SMALL_BYTES =
      (WorldActorFixture_MEMBER_HEADER +
       (WorldActorFixture_GROUPS *
        (WorldActorFixture_CEL_HEADER +
         (WorldActorFixture_SMALL_HEIGHT * WorldActorFixture_ROW_BYTES)))),
    WorldActorFixture_TALL_BYTES =
      (WorldActorFixture_MEMBER_HEADER +
       (WorldActorFixture_GROUPS *
        (WorldActorFixture_CEL_HEADER +
         (WorldActorFixture_TALL_HEIGHT * WorldActorFixture_ROW_BYTES)))),
    WorldActorFixture_TAIL_BYTES =
      (WorldActorFixture_MEMBER_HEADER +
       (WorldActorFixture_GROUPS *
        (WorldActorFixture_CEL_HEADER +
         (WorldActorFixture_TAIL_HEIGHT * WorldActorFixture_ROW_BYTES)))),
    WorldActorFixture_BANK_BYTES =
      (WorldActorFixture_BANK_DIRECTORY + WorldActorFixture_SMALL_BYTES +
       WorldActorFixture_TALL_BYTES + WorldActorFixture_TAIL_BYTES),
    WorldActorFixture_COMMANDS = 16,
    WorldActorFixture_TERRAIN_CELS = 32,
    WorldActorFixture_ACTOR_CELS = 64,
    WorldActorFixture_TERRAIN_BYTES = 1552,
    WorldActorFixture_SCREEN_BYTES = (GAME_SCREEN_W * GAME_SCREEN_H * sizeof(u16)),
    WorldActorFixture_FRAME_CASES = 32,
    WorldActorFixture_STAMP_CASES = 5,
    WorldActorFixture_PANEL_PIXEL = 0x5A,
    WorldActorFixture_TERRAIN_INDEX = 3
  };

typedef struct WorldActorFixture
{
  u8                 bank[WorldActorFixture_BANK_BYTES];
  u16                tall_indices[WorldActorFixture_WIDTH * WorldActorFixture_TOTAL_HEIGHT];
  IndexedCelBank     admitted;
  IndexedCelMember   tall_member;
  IndexedCelMember   tail_member;
  NibbleSourceFixture small;
} WorldActorFixture;

typedef struct WorldActorRaster
{
  NativeTerrainBank  terrain;
  NativeHwCommand   *commands;
  CCB               *terrain_cels;
  CCB               *actor_cels;
  u16               *expected;
  void              *tile_storage;
  u8                *terrain_bytes;
  u8                 background_rows[NativeHw_VIEW_ROWS];
  u8                 grid[2];
  u8                 sources[256];
} WorldActorRaster;

typedef struct WorldActorPlacement
{
  const IndexedCelMember *member;
  const u16              *indices;
  s32                     x;
  s32                     y;
  u32                     source_y;
  u32                     rows;
  u32                     repeat_x;
  u32                     material;
} WorldActorPlacement;

static WorldActorFixture *g_WORLD_ACTOR;
static WorldActorRaster *g_WORLD_RASTER;

// This lattice is the sole pixel authority for packets, RGB555 and cache words.
static
u16
_world_actor_index(u32 x_, u32 y_)
{
  u32 group = (((x_ / 4U) + y_) & 7U);
  u32 local;

  if((x_ != 0U) && (x_ != 31U) && (((x_ + (2U * y_)) % 11U) == 0U))
    return NibbleFixture_SOURCE_KEY;
  if((x_ & 4U) == 0U)
    local = ((x_ + (3U * y_) + (x_ / 4U)) & 31U);
  else
    local = (((5U * y_) + ((x_ / 8U) * 7U)) & 31U);
  return (u16)((group * 32U) + local);
}


// Early EOL, changing literals, repeated values and interior SKIP are authored
// directly from the lattice. Fixed row extents keep every PDAT in its member.
static
void
_world_actor_encode_row(u8 *row_, const u16 *indices_, u32 group_)
{
  u32 bit = 8;
  u32 x = 0;
  u32 count;
  u32 index;
  u32 next;
  u32 value;
  int covered;

  memset(row_, 0, WorldActorFixture_ROW_BYTES);
  row_[0] = ((WorldActorFixture_ROW_BYTES / 4U) - 2U);
  while(x < WorldActorFixture_WIDTH)
    {
      index = indices_[x];
      covered = ((index < NibbleFixture_SOURCE_KEY) && ((index / 32U) == group_));
      if(!covered)
        {
          count = 1;
          while((x + count) < WorldActorFixture_WIDTH)
            {
              next = indices_[x + count];
              if((next < NibbleFixture_SOURCE_KEY) && ((next / 32U) == group_))
                break;
              count++;
            }
          if((x + count) == WorldActorFixture_WIDTH)
            {
              _nibble_fixture_bits(row_, &bit, 0, 8);
              break;
            }
          _nibble_fixture_bits(row_, &bit, 0x80U | (count - 1U), 8);
          x += count;
          continue;
        }

      value = (index & 31U);
      count = 1;
      while((x + count) < WorldActorFixture_WIDTH)
        {
          next = indices_[x + count];
          if((next >= NibbleFixture_SOURCE_KEY) || ((next / 32U) != group_) ||
             ((next & 31U) != value))
            break;
          count++;
        }
      if(count > 1U)
        {
          _nibble_fixture_bits(row_, &bit, 0xC0U | (count - 1U), 8);
          _nibble_fixture_bits(row_, &bit, value, 6);
          x += count;
          continue;
        }

      count = 1;
      while((x + count) < WorldActorFixture_WIDTH)
        {
          next = indices_[x + count];
          if((next >= NibbleFixture_SOURCE_KEY) || ((next / 32U) != group_))
            break;
          if(((x + count + 1U) < WorldActorFixture_WIDTH) &&
             (indices_[x + count + 1U] == next))
            break;
          count++;
        }
      _nibble_fixture_bits(row_, &bit, 0x40U | (count - 1U), 8);
      for(next = 0; next < count; next++)
        _nibble_fixture_bits(row_, &bit, (indices_[x + next] & 31U), 6);
      x += count;
    }
  _require(bit <= (WorldActorFixture_ROW_BYTES * 8U),
           "authored actor packets fit their fixed contiguous PDAT rows");
}


static
u32
_world_actor_member_bytes(u32 height_)
{
  return (WorldActorFixture_MEMBER_HEADER +
          (WorldActorFixture_GROUPS *
           (WorldActorFixture_CEL_HEADER + (height_ * WorldActorFixture_ROW_BYTES))));
}


static
void
_world_actor_write_member(u8 *member_, const u16 *indices_, u32 height_)
{
  u8 *record;
  u8 *cel;
  u32 group;
  u32 y;
  u32 offset;
  u32 layer_bytes = (WorldActorFixture_CEL_HEADER +
                     (height_ * WorldActorFixture_ROW_BYTES));

  member_[1] = WorldActorFixture_WIDTH;
  member_[3] = (u8)height_;
  member_[5] = WorldActorFixture_GROUPS;
  member_[7] = 0;
  for(group = 0; group < WorldActorFixture_GROUPS; group++)
    {
      offset = (WorldActorFixture_MEMBER_HEADER + (group * layer_bytes));
      record = (member_ + 8U + (group * 12U));
      record[1] = (u8)group;
      _nibble_fixture_put32(record + 4, offset);
      _nibble_fixture_put32(record + 8, layer_bytes);
      cel = (member_ + offset);
      memcpy(cel, "CCB ", 4);
      _nibble_fixture_put32(cel + 4, 80);
      _nibble_fixture_put32(cel + 12, 0x47E64630);
      _nibble_fixture_put32(cel + 36, (1U << 20));
      _nibble_fixture_put32(cel + 48, (1U << 16));
      _nibble_fixture_put32(cel + 60, 0x1F001F00);
      _nibble_fixture_put32(cel + 64, (((height_ - 1U) << PRE0_VCNT_SHIFT) | PRE0_BPP_6));
      _nibble_fixture_put32(cel + 68,
                            (((WorldActorFixture_ROW_BYTES / 4U) - 2U) << 16) |
                            0x1000U | (WorldActorFixture_WIDTH - 1U));
      _nibble_fixture_put32(cel + 72, WorldActorFixture_WIDTH);
      _nibble_fixture_put32(cel + 76, height_);
      memcpy(cel + 80, "PDAT", 4);
      _nibble_fixture_put32(cel + 84, (layer_bytes - 80U));
      for(y = 0; y < height_; y++)
        _world_actor_encode_row(cel + WorldActorFixture_CEL_HEADER +
                                (y * WorldActorFixture_ROW_BYTES),
                                indices_ + (y * WorldActorFixture_WIDTH), group);
    }
}


static
void
_world_actor_build_fixture(WorldActorFixture *fixture_)
{
  u8 *bank = fixture_->bank;
  u32 tall_offset = (WorldActorFixture_BANK_DIRECTORY + WorldActorFixture_SMALL_BYTES);
  u32 tail_offset = (WorldActorFixture_BANK_DIRECTORY + WorldActorFixture_SMALL_BYTES +
                     WorldActorFixture_TALL_BYTES);
  IndexedCelStatus status;
  u32 x;
  u32 y;

  memset(fixture_, 0, sizeof(*fixture_));
  _nibble_fixture_source_init(&fixture_->small, WorldActorFixture_WIDTH,
                              WorldActorFixture_SMALL_HEIGHT, 0);
  for(y = 0; y < WorldActorFixture_TOTAL_HEIGHT; y++)
    for(x = 0; x < WorldActorFixture_WIDTH; x++)
      {
        fixture_->tall_indices[(y * WorldActorFixture_WIDTH) + x] =
          _world_actor_index(x, y);
        if(y < WorldActorFixture_SMALL_HEIGHT)
          fixture_->small.indices[(y * WorldActorFixture_WIDTH) + x] =
            _world_actor_index(x, y);
      }

  memset(bank, 0, sizeof(fixture_->bank));
  memcpy(bank, "SBK2", 4);
  bank[4] = 1;
  _nibble_fixture_put32(bank + 8, WorldActorFixture_BANK_DIRECTORY);
  _nibble_fixture_put32(bank + 12, WorldActorFixture_SMALL_BYTES);
  _nibble_fixture_put32(bank + 16, tall_offset);
  _nibble_fixture_put32(bank + 20, WorldActorFixture_TALL_BYTES);
  _nibble_fixture_put32(bank + 24, tail_offset);
  _nibble_fixture_put32(bank + 28, WorldActorFixture_TAIL_BYTES);
  _world_actor_write_member(bank + WorldActorFixture_BANK_DIRECTORY,
                            fixture_->small.indices, WorldActorFixture_SMALL_HEIGHT);
  _world_actor_write_member(bank + tall_offset,
                            fixture_->tall_indices, WorldActorFixture_TALL_HEIGHT);
  _world_actor_write_member(bank + tail_offset,
                            fixture_->tall_indices +
                            (WorldActorFixture_WIDTH * WorldActorFixture_TALL_HEIGHT),
                            WorldActorFixture_TAIL_HEIGHT);
  _require((tail_offset + WorldActorFixture_TAIL_BYTES) == sizeof(fixture_->bank),
           "sparse actor directory exactly owns all three contiguous members");
  status = indexed_cel_bind(&fixture_->admitted, bank, sizeof(fixture_->bank),
                            "SBK2", 256);
  _require(status == IndexedCelStatus_OK,
           "fresh sparse actor SBK2 passes production admission");
  _require(indexed_cel_member(&fixture_->admitted, &fixture_->small.member, 0) ==
           IndexedCelStatus_OK, "small actor borrows admitted contiguous PDAT");
  _require(indexed_cel_member(&fixture_->admitted, &fixture_->tall_member, 1) ==
           IndexedCelStatus_OK, "tall actor borrows admitted contiguous PDAT");
  _require(indexed_cel_member(&fixture_->admitted, &fixture_->tail_member, 2) ==
           IndexedCelStatus_OK, "tall actor tail borrows admitted contiguous PDAT");
  _require((fixture_->small.member.layer_count == 8U) &&
           (fixture_->tall_member.layer_count == 8U) &&
           (fixture_->tail_member.layer_count == 8U),
           "all eight real group PLUT slices retain independent layer coverage");
}


static
void
_world_actor_init_storage(void)
{
  WorldActorRaster *raster;
  u8 *atlas = g_LEVEL_ATLAS_OWNER;
  u8 *cursor = atlas;

  g_WORLD_ACTOR = (WorldActorFixture *)cursor;
  cursor += ((sizeof(WorldActorFixture) + 15U) & ~15U);
  g_WORLD_RASTER = (WorldActorRaster *)cursor;
  raster = g_WORLD_RASTER;
  cursor += ((sizeof(WorldActorRaster) + 15U) & ~15U);
  memset(raster, 0, sizeof(*raster));
  raster->expected = (u16 *)cursor;
  cursor += WorldActorFixture_SCREEN_BYTES;
  raster->tile_storage = cursor;
  cursor += NativeTile8_STORAGE_BYTES;
  raster->terrain_bytes = cursor;
  cursor += WorldActorFixture_TERRAIN_BYTES;
  raster->commands = (NativeHwCommand *)cursor;
  cursor += (WorldActorFixture_COMMANDS * sizeof(NativeHwCommand));
  raster->terrain_cels = (CCB *)cursor;
  cursor += (WorldActorFixture_TERRAIN_CELS * sizeof(CCB));
  raster->actor_cels = (CCB *)cursor;
  cursor += (WorldActorFixture_ACTOR_CELS * sizeof(CCB));
  _require(((u32)(cursor - atlas) <= LEVEL_ATLAS_CAPACITY_BYTES) &&
           (((u32)raster->expected & 3U) == 0U) &&
           (((u32)raster->tile_storage & 3U) == 0U),
           "actor raster owners are aligned and bounded in the unloaded atlas");
}


static
void
_world_actor_init_terrain(WorldActorRaster *raster_)
{
  u8 *bytes = raster_->terrain_bytes;
  u32 word;
  u32 y;

  memset(bytes, 0, WorldActorFixture_TERRAIN_BYTES);
  memcpy(bytes, "PTB1", 4);
  bytes[4] = 1;
  bytes[7] = 1;
  bytes[9] = 1;
  bytes[12] = 2;
  bytes[13] = 0x10;
  memset(bytes + 16, 0xff, 512);
  bytes[16] = 0;
  bytes[17] = 0;
  for(word = 0; word < (NativeTerrain_WORD_BYTES / 4U); word++)
    _nibble_fixture_put32(bytes + 528 + (word * 4U), 0x00003333);
  _require(native_terrain_bind(&raster_->terrain, bytes, WorldActorFixture_TERRAIN_BYTES),
           "one opaque real PTB1 tile prevents an empty hardware terrain plan");
  raster_->grid[0] = 0;
  raster_->grid[1] = 0;
  memset(raster_->sources, 0xff, sizeof(raster_->sources));
  raster_->sources[0] = 0;
  for(y = 0; y < NativeHw_VIEW_ROWS; y++)
    raster_->background_rows[y] = WorldActorFixture_TERRAIN_INDEX;
}


static
void
_world_actor_expected_begin(WorldActorRaster *raster_, u32 water_)
{
  const Bitmap *bitmap = gGame.sc.sc_Bitmaps[1];
  u32 address;
  u32 index;
  u32 x;
  u32 y;

  memset(raster_->expected, WorldActorFixture_PANEL_PIXEL, WorldActorFixture_SCREEN_BYTES);
  for(y = 0; y < NativeHw_VIEW_ROWS; y++)
    {
      index = (WorldActorFixture_TERRAIN_INDEX | ((y >= water_) ? 128U : 0U));
      for(x = 0; x < GAME_SCREEN_W; x++)
        {
          address = (((((y / 2U) * (u32)bitmap->bm_Width) + x) * 2U) + (y & 1U));
          raster_->expected[address] = g_NIBBLE_PALETTE[index];
        }
    }
}


static
void
_world_actor_expected(WorldActorRaster *raster_, const WorldActorPlacement *placement_,
                      u32 water_)
{
  const Bitmap *bitmap = gGame.sc.sc_Bitmaps[1];
  s32 x;
  s32 y;
  u32 address;
  u32 column;
  u32 index;
  u32 row;
  u32 source_x;

  for(row = 0; row < placement_->rows; row++)
    {
      y = (placement_->y + (s32)row);
      if((y < 0) || (y >= NativeHw_VIEW_ROWS))
        continue;
      for(column = 0; column < (placement_->member->width * placement_->repeat_x); column++)
        {
          x = (placement_->x + (s32)column);
          if((x < 0) || (x >= bitmap->bm_Width))
            continue;
          source_x = (column / placement_->repeat_x);
          index = placement_->indices[((placement_->source_y + row) *
                                      placement_->member->width) + source_x];
          if(index == NibbleFixture_SOURCE_KEY)
            continue;
          if(placement_->material != 0U)
            index = placement_->material;
          index |= ((u32)y >= water_) ? 128U : 0U;
          address = ((((((u32)y / 2U) * (u32)bitmap->bm_Width) + (u32)x) * 2U) +
                     ((u32)y & 1U));
          raster_->expected[address] = g_NIBBLE_PALETTE[index];
        }
    }
}


static
void
_world_actor_begin(WorldActorRaster *raster_, u32 water_)
{
  native_hw_begin(&g_NATIVE_HW, gGame.sc.sc_BitmapItems[1], g_NIBBLE_PALETTE,
                  1, raster_->background_rows, 0);
  native_hw_water(&g_NATIVE_HW, (s32)water_);
  _require(g_NATIVE_HW.active && !g_NATIVE_HW.unsupported,
           "stock actor frame binds the actual back bitmap and live palette");
  _world_actor_expected_begin(raster_, water_);
}


static
void
_world_actor_add(WorldActorRaster *raster_, const WorldActorPlacement *placement_, u32 water_)
{
  _require(native_hw_record(&g_NATIVE_HW, placement_->member,
                            placement_->x, placement_->y, placement_->source_y,
                            placement_->rows, placement_->repeat_x, placement_->material, 0) == 1,
           "production actor recording admits bounded real member placement");
  _world_actor_expected(raster_, placement_, water_);
}


static
void
_world_actor_commit(WorldActorRaster *raster_)
{
  Bitmap *bitmap = gGame.sc.sc_Bitmaps[1];
  const u16 *actual = (const u16 *)bitmap->bm_Buffer;
  NativeHwStatus status;
  Err graphics_error = 0;
  u32 address;
  u32 pixels;

  memset(bitmap->bm_Buffer, WorldActorFixture_PANEL_PIXEL, WorldActorFixture_SCREEN_BYTES);
  status = native_hw_draw(&g_NATIVE_HW, gGame.sc.sc_BitmapItems[1], &raster_->terrain,
                          raster_->grid, 1, 1, raster_->sources, 0, 0, &graphics_error);
  if(status != NativeHwStatus_OK)
    kprintf("SMOKE actor draw status=%u error=%d\n", (u32)status, (int)graphics_error);
  _require((status == NativeHwStatus_OK) && (graphics_error >= 0),
           "actual stock DrawCels terrain and actor submissions succeed");
  _require(g_NATIVE_HW.actor_count == 0U, "synchronous actor draw drains the CCB queue");
  for(address = 0; address < (WorldActorFixture_SCREEN_BYTES / sizeof(u16)); address++)
    if(actual[address] != raster_->expected[address])
      {
        pixels = (((u32)actual[address] << 16) | raster_->expected[address]);
        kprintf("SMOKE actor mismatch address=%lu pixels=%08lx\n",
                (unsigned long)address, (unsigned long)pixels);
        _require(0, "full raw LRFORM bitmap equals independent actor/terrain painter");
      }
  _require((bitmap->bm_ClipX == 0) && (bitmap->bm_ClipY == 0) &&
           (bitmap->bm_ClipWidth == GAME_SCREEN_W) &&
           (bitmap->bm_ClipHeight == GAME_SCREEN_H),
           "no-HUD actor frame restores the real full-screen clip");
}


static
void
_world_actor_uncropped_witness(const WorldActorRaster *raster_,
                               const WorldActorFixture *fixture_)
{
  IndexedCelLayer layer;
  const CCB *cel = raster_->actor_cels;

  _require(indexed_cel_layer(&fixture_->small.member, &layer, 0) == IndexedCelStatus_OK,
           "uncropped witness borrows actual first actor layer");
  _require((cel->ccb_SourcePtr == (const CelData *)layer.pdat) &&
           (cel->ccb_Width == 32) && (cel->ccb_Height == 8) &&
           (cel->ccb_XPos == 0) && (cel->ccb_YPos == (20 << 16)),
           "real uncropped actor borrows immutable admitted PDAT without crop copying");
}


static
void
_world_actor_material_composition(WorldActorRaster        *raster_,
                                  const WorldActorFixture *fixture_)
{
  const u32 water = 79;
  WorldActorPlacement placement;

  // Leave visible pixels from both flat colors while the normal sprite overlaps each.
  _world_actor_begin(raster_, water);
  placement.member = &fixture_->small.member;
  placement.indices = fixture_->small.indices;
  placement.x = -3;
  placement.y = 76;
  placement.source_y = 1;
  placement.rows = 6;
  placement.repeat_x = 1;
  placement.material = 5;
  _world_actor_add(raster_, &placement, water);
  placement.x = 16;
  placement.y = 77;
  placement.source_y = 0;
  placement.rows = WorldActorFixture_SMALL_HEIGHT;
  placement.material = 0;
  _world_actor_add(raster_, &placement, water);
  placement.x = 36;
  placement.y = 78;
  placement.source_y = 2;
  placement.rows = 6;
  placement.material = 13;
  _world_actor_add(raster_, &placement, water);
  _world_actor_commit(raster_);
}


static
u32
_world_actor_hardware(WorldActorRaster *raster_, const WorldActorFixture *fixture_)
{
  static const s32 xs[] = {-31, -8, -3, -1, 0, 288, 289, 319};
  static const s32 ys[] = {-3, 76, 165};
  WorldActorPlacement placement;
  u32 before;
  u32 frames = 0;
  u32 pass;
  u32 water;
  u32 x;
  u32 y;

  placement.member = &fixture_->small.member;
  placement.indices = fixture_->small.indices;
  placement.repeat_x = 1;
  placement.material = 0;
  for(y = 0; y < (sizeof(ys) / sizeof(ys[0])); y++)
    for(x = 0; x < (sizeof(xs) / sizeof(xs[0])); x++)
      {
        _world_actor_begin(raster_, 79);
        placement.x = xs[x];
        placement.y = ys[y];
        placement.source_y = 1;
        placement.rows = 6;
        _world_actor_add(raster_, &placement, 79);
        _world_actor_commit(raster_);
        frames++;
      }

  _world_actor_begin(raster_, 79);
  placement.x = 0;
  placement.y = 20;
  placement.source_y = 0;
  placement.rows = 8;
  _world_actor_add(raster_, &placement, 79);
  _world_actor_commit(raster_);
  _world_actor_uncropped_witness(raster_, fixture_);
  frames++;

  _world_actor_begin(raster_, 79);
  placement.member = &fixture_->tall_member;
  placement.indices = fixture_->tall_indices;
  placement.x = -1;
  placement.y = 31;
  placement.rows = WorldActorFixture_TALL_HEIGHT;
  _world_actor_add(raster_, &placement, 79);
  placement.member = &fixture_->tail_member;
  placement.indices = (fixture_->tall_indices +
                       (WorldActorFixture_WIDTH * WorldActorFixture_TALL_HEIGHT));
  placement.y = (31 + WorldActorFixture_TALL_HEIGHT);
  placement.rows = WorldActorFixture_TAIL_HEIGHT;
  _world_actor_add(raster_, &placement, 79);
  _world_actor_commit(raster_);
  frames++;

  _world_actor_begin(raster_, 79);
  placement.member = &fixture_->small.member;
  placement.indices = fixture_->small.indices;
  placement.x = 0;
  placement.y = 74;
  placement.source_y = 0;
  placement.rows = 8;
  _world_actor_add(raster_, &placement, 79);
  placement.x = -8;
  placement.y = 75;
  placement.source_y = 1;
  placement.rows = 6;
  _world_actor_add(raster_, &placement, 79);
  placement.x = 289;
  placement.y = 76;
  placement.source_y = 2;
  _world_actor_add(raster_, &placement, 79);
  placement.x = 288;
  placement.y = 77;
  placement.source_y = 0;
  _world_actor_add(raster_, &placement, 79);
  _world_actor_commit(raster_);
  frames++;

  placement.x = 40;
  placement.y = 74;
  placement.source_y = 1;
  placement.rows = 6;
  for(pass = 0; pass < 2; pass++)
    {
      water = ((pass == 0U) ? NativeHw_VIEW_ROWS : 0U);
      _world_actor_begin(raster_, water);
      _world_actor_add(raster_, &placement, water);
      _world_actor_commit(raster_);
      frames++;
    }

  _world_actor_begin(raster_, 79);
  placement.x = 300;
  placement.y = 20;
  placement.source_y = 0;
  placement.rows = 8;
  placement.repeat_x = 2;
  _world_actor_add(raster_, &placement, 79);
  _world_actor_commit(raster_);
  frames++;

  _world_actor_begin(raster_, 79);
  before = g_NATIVE_HW.command_count;
  _require(native_hw_record(&g_NATIVE_HW, &fixture_->small.member,
                            -32, 20, 0, 8, 1, 0, 0) == 1,
           "wholly left actor is a recording no-op");
  _require(native_hw_record(&g_NATIVE_HW, &fixture_->small.member,
                            320, 20, 0, 8, 1, 0, 0) == 1,
           "wholly right actor is a recording no-op");
  _require(native_hw_record(&g_NATIVE_HW, &fixture_->small.member,
                            20, 167, 0, 8, 1, 0, 0) == 1,
           "panel-only actor is a recording no-op");
  _require(g_NATIVE_HW.command_count == before,
           "off-view actor placements enqueue no mutable CCB command");
  _world_actor_commit(raster_);
  frames++;

  _world_actor_material_composition(raster_, fixture_);
  frames++;
  return frames;
}


static
u32
_world_actor_bank_hash(const WorldActorFixture *fixture_)
{
  const u8 *bytes = fixture_->bank;
  u32 hash = 2166136261U;
  u32 n;

  for(n = 0; n < sizeof(fixture_->bank); n++)
    hash = ((hash ^ bytes[n]) * 16777619U);
  return hash;
}


static
void
_world_actor_check_prepared(const WorldActorFixture *fixture_,
                            const NativeNibbleSpriteEntry *entry_)
{
  u32 expected;
  u32 index;
  u32 lane;
  u32 mask;
  u32 quad;
  u32 shift;
  u32 quads = ((WorldActorFixture_WIDTH / 4U) * WorldActorFixture_SMALL_HEIGHT);
  u32 y;

  _require((entry_ != NULL) && (entry_->member == fixture_->small.member.bytes) &&
           (entry_->packed != NULL) && (entry_->masks != NULL) &&
           (entry_->masks == (const u16 *)(entry_->packed + quads)),
           "cold prepared entry owns exact packed-colors-then-masks layout");
  for(y = 0; y < WorldActorFixture_SMALL_HEIGHT; y++)
    for(quad = 0; quad < (WorldActorFixture_WIDTH / 4U); quad++)
      {
        expected = 0;
        mask = 0;
        for(lane = 0; lane < 4; lane++)
          {
            index = fixture_->small.indices[(y * WorldActorFixture_WIDTH) +
                                            (quad * 4U) + lane];
            if(index == NibbleFixture_SOURCE_KEY)
              continue;
            shift = (lane * 4U);
            expected |= ((index & 15U) << shift);
            expected |= (((index >> 4) & 15U) << (16U + shift));
            mask |= (15U << shift);
          }
        _require((entry_->packed[(y * 8U) + quad] == expected) &&
                 (entry_->masks[(y * 8U) + quad] == mask),
                 "prepared packed color and coverage equal independent authored indices");
      }
}


static
u32
_world_actor_prepared(const WorldActorFixture *fixture_)
{
  static const s32 cases[][6] =
    {
      {0, 3, 8, 1, 24, 4},
      {312, 165, 0, 2, 8, 4},
      {1, 7, 4, 3, 12, 3},
      {8, -2, 0, 1, 32, 6},
      {300, 80, 16, 0, 16, 8}
    };
  const NativeNibbleSpriteEntry *entry;
  const NativeNibbleSpriteEntry *hit;
  NativeNibble state;
  NativeNibbleBlit blit;
  void *storage;
  u8 *cursor;
  u8 *pool;
  u16 *high;
  u32 before_hash;
  u32 case_index;
  u32 stamps = 0;

  cursor = g_LEVEL_ATLAS_OWNER + ((sizeof(WorldActorFixture) + 15U) & ~15U);
  g_NIBBLE_REFERENCE = (u16 *)cursor;
  g_NIBBLE_HIGH_REFERENCE = (u16 *)(cursor + NibbleFixture_REFERENCE_BYTES);
  high = (u16 *)((u8 *)g_NIBBLE_HIGH_REFERENCE + NativeNibble_HIGH_BYTES);
  g_NIBBLE_EXPECTED_PIXELS = (u16 *)((u8 *)high + NativeNibble_HIGH_BYTES);
  pool = ((u8 *)g_NIBBLE_EXPECTED_PIXELS + NibbleFixture_EXPECTED_BYTES);
  pool = g_LEVEL_ATLAS_OWNER + (((u32)(pool - g_LEVEL_ATLAS_OWNER) + 15U) & ~15U);
  _require(((u32)(pool - g_LEVEL_ATLAS_OWNER) + NativeNibble_SPRITE_CACHE_BYTES) <=
             LEVEL_ATLAS_CAPACITY_BYTES,
           "independent history and aligned prepared pool fit beside immutable actor SBK2");
  native_nibble_bind_sprite_cache(&g_NATIVE_SPRITE_CACHE, &fixture_->admitted, pool,
                                  NativeNibble_SPRITE_CACHE_BYTES);
  _require((g_NATIVE_SPRITE_CACHE.pool == pool) &&
           (g_NATIVE_SPRITE_CACHE.used_bytes == 0U),
           "prepared cache binds aligned storage disjoint from the admitted SBK2");
  before_hash = _world_actor_bank_hash(fixture_);
  entry = native_actor_prepare(&g_NATIVE_SPRITE_CACHE, &fixture_->small.member);
  _world_actor_check_prepared(fixture_, entry);
  _require((g_NATIVE_SPRITE_CACHE.used_bytes == 384U) &&
           (g_NATIVE_SPRITE_CACHE.entry_count == 1U),
           "one cold preparation publishes exactly width/4 by height by six bytes");
  hit = native_actor_prepare(&g_NATIVE_SPRITE_CACHE, &fixture_->small.member);
  _require((hit == entry) && (g_NATIVE_SPRITE_CACHE.used_bytes == 384U) &&
           (g_NATIVE_SPRITE_CACHE.entry_count == 1U),
           "identical prepared member hits immutable cache without pool growth");
  _require(_world_actor_bank_hash(fixture_) == before_hash,
           "preparing and hitting cache never mutate admitted source packets");

  storage = GameBorrowScreenStorage(NativeNibble_STORAGE_BYTES);
  _require(native_nibble_init(&state, storage, NativeNibble_STORAGE_BYTES) ==
             NativeNibbleStatus_OK,
           "prepared stamps use actual native history storage");
  _require(native_nibble_bind(&state, high, NativeNibble_HIGH_BYTES, g_NIBBLE_PALETTE) ==
             NativeNibbleStatus_OK,
           "prepared stamps bind independent HIGH4 and RGB555 owners");
  _require(native_nibble_admit_sprite_planes(&state, &fixture_->admitted),
           "prepared actor source is disjoint from real LOW4 and HIGH4 planes");
  _nibble_fixture_history(&state);
  _require(native_nibble_begin(&state, 0x0AD4, 0, 0) == NativeNibbleStatus_OK,
           "prepared stamps begin selected physical page without wrap");
  _require(native_nibble_set_width(&state, 336) == NativeNibbleStatus_OK,
           "prepared stamps exercise full native stride");
  for(case_index = 0; case_index < (sizeof(cases) / sizeof(cases[0])); case_index++)
    {
      memset(&blit, 0, sizeof(blit));
      blit.x = cases[case_index][0];
      blit.y = cases[case_index][1];
      blit.source_x = (u32)cases[case_index][2];
      blit.source_y = (u32)cases[case_index][3];
      blit.width = (u32)cases[case_index][4];
      blit.rows = (u32)cases[case_index][5];
      blit.repeat_x = 1;
      _nibble_fixture_source_reference(&state, &fixture_->small, &blit, 0, NULL);
      _require(native_nibble_try_stamp_sprite(&state, &fixture_->small.member, &blit,
                                              &g_NATIVE_SPRITE_CACHE) == 1,
               "real prepared quartet-aligned stamp accepts aligned and carry paths");
      _nibble_fixture_compare_history(&state);
      stamps++;
    }
  _require(_world_actor_bank_hash(fixture_) == before_hash,
           "actual prepared history stamps retain immutable admitted source bytes");
  native_nibble_deinit(&state);
  native_nibble_detach_sprite_cache(&g_NATIVE_SPRITE_CACHE);
  g_NIBBLE_REFERENCE = NULL;
  g_NIBBLE_HIGH_REFERENCE = NULL;
  g_NIBBLE_EXPECTED_PIXELS = NULL;
  return stamps;
}


static
void
_native_world_actor_smoke(void)
{
  WorldActorFixture *fixture;
  WorldActorRaster *raster;
  u32 bound;
  u32 color;
  u32 frames;
  u32 stamps;

  _require((g_LEVEL_ATLAS_OWNER != NULL) && (g_TILE_BANK.bytes == NULL) &&
           (g_TILE_PALETTE.source == NULL) && (g_NATIVE_NIBBLE.shadow == NULL) &&
           !g_NATIVE_HW_READY && !g_NATIVE_HW_RECORD && !g_NATIVE_HW_RECORD_HUD &&
           !g_NATIVE_HW_FRAME && !g_NATIVE_HW.active,
           "actor oracle exclusively borrows unloaded level and hardware owners");
  _require((gGame.sc.sc_curScreen == 1) && (gGame.sc.sc_Bitmaps[1] != NULL) &&
           (gGame.sc.sc_Bitmaps[1]->bm_Buffer != NULL) &&
           (gGame.sc.sc_Bitmaps[1]->bm_Width == GAME_SCREEN_W) &&
           (gGame.sc.sc_Bitmaps[1]->bm_Height == GAME_SCREEN_H) &&
           (gGame.sc.sc_Bitmaps[1]->bm_ClipX == 0) &&
           (gGame.sc.sc_Bitmaps[1]->bm_ClipY == 0) &&
           (gGame.sc.sc_Bitmaps[1]->bm_ClipWidth == GAME_SCREEN_W) &&
           (gGame.sc.sc_Bitmaps[1]->bm_ClipHeight == GAME_SCREEN_H),
           "actor oracle uses real offscreen stock bitmap item one");
  for(color = 0; color < 256; color++)
    g_NIBBLE_PALETTE[color] = (u16)(((color * 257U) + 1U) & 0x7fffU);

  _world_actor_init_storage();
  fixture = g_WORLD_ACTOR;
  raster = g_WORLD_RASTER;
  _world_actor_build_fixture(fixture);
  _world_actor_init_terrain(raster);
  bound = native_hw_bind(&g_NATIVE_HW, raster->tile_storage, NativeTile8_STORAGE_BYTES,
                         &fixture->admitted, raster->commands, WorldActorFixture_COMMANDS,
                         raster->terrain_cels, WorldActorFixture_TERRAIN_CELS,
                         raster->actor_cels, WorldActorFixture_ACTOR_CELS);
  _require((bound == NativeTile8_STORAGE_BYTES) && (g_PAIR_SURFACE != NULL),
           "actual hardware context binds bounded atlas and distinct CCB arrays");
  native_hw_scratch(&g_NATIVE_HW, g_PAIR_SURFACE);
  frames = _world_actor_hardware(raster, fixture);
  native_hw_detach(&g_NATIVE_HW);
  _require(!g_NATIVE_HW.active && (g_NATIVE_HW.sprite_bank == NULL),
           "hardware fixture detaches before prepared history borrows scratch");
  stamps = _world_actor_prepared(fixture);
  _require((frames == WorldActorFixture_FRAME_CASES) &&
           (stamps == WorldActorFixture_STAMP_CASES),
           "bounded actor and prepared case counters complete deterministically");
  memset(&fixture->small.member, 0, sizeof(fixture->small.member));
  memset(&fixture->tall_member, 0, sizeof(fixture->tall_member));
  memset(&fixture->admitted, 0, sizeof(fixture->admitted));
  g_WORLD_ACTOR = NULL;
  g_WORLD_RASTER = NULL;
  kprintf("SMOKE world actors complete frames=%lu stamps=%lu\n",
          (unsigned long)frames, (unsigned long)stamps);
}


static
void
_native_nibble_smoke(void)
{
  static const s32 cases[][2] =
    {
      {1, 0}, {3, 11}, {-7, 12}, {-1, -15}, {79, 20}, {80, 20},
      {73, 160}, {2, 166}, {-8, 10}, {81, 10}, {3, -16}, {3, 167}
    };
  static const u16 origins[] = {0x0AD4, 0x0001, 0xFC10, 0xFFF9};
  static const s32 cameras[] = {100, 101, 102, 103, -1, -3, -4};
  NativeNibble state;
  NativeNibbleEffect effect;
  CCB *patch;
  Game saved_game;
  u8 saved_player[sizeof(sPlayer)];
  u32 saved_level_frames;
  int saved_pause;
  void *storage;
  u16 *high;
  u32 phase;
  u32 origin;
  u32 item;
  u32 frame;
  u32 color;

  _require((g_LEVEL_ATLAS_OWNER != NULL) &&
           (LEVEL_ATLAS_CAPACITY_BYTES >= NibbleFixture_ATLAS_BYTES) &&
           (g_TILE_PALETTE.source == NULL),
           "exclusive unloaded atlas fits bounded independent LOW4/HIGH4 oracle owners");
  g_NIBBLE_REFERENCE = (u16 *)g_LEVEL_ATLAS_OWNER;
  g_NIBBLE_HIGH_REFERENCE = (u16 *)(g_LEVEL_ATLAS_OWNER + NibbleFixture_REFERENCE_BYTES);
  high = (u16 *)((u8 *)g_NIBBLE_HIGH_REFERENCE + NativeNibble_HIGH_BYTES);
  g_NIBBLE_EXPECTED_PIXELS = (u16 *)((u8 *)high + NativeNibble_HIGH_BYTES);
  memcpy(&saved_game, &gGame, sizeof(gGame));
  memcpy(saved_player, &sPlayer, sizeof(sPlayer));
  saved_level_frames = sLevelFrames;
  saved_pause = g_PAUSED;
  g_PAUSED = 1;
  storage = GameBorrowScreenStorage(NativeNibble_STORAGE_BYTES);
  _require(native_nibble_init(&state, storage, NativeNibble_STORAGE_BYTES) ==
             NativeNibbleStatus_OK, "history retains original140288-byte screen owner");
  for(color = 0; color < 256; color++)
    g_NIBBLE_PALETTE[color] = (u16)((((color & 31U) << 10) |
                                     (((color >> 3) & 31U) << 5)) |
                                    ((color >> 1) & 31U));
  memcpy(g_NIBBLE_PALETTE + 32, g_NIBBLE_ORIGINAL_RAMP, sizeof(g_NIBBLE_ORIGINAL_RAMP));
  g_NIBBLE_PALETTE[0] = 0;
  _require(native_nibble_bind(&state, high, NativeNibble_HIGH_BYTES, g_NIBBLE_PALETTE) ==
             NativeNibbleStatus_OK, "HIGH4 and all256 output colors are separately borrowed");
  _require(native_nibble_begin(&state, 0, 0, 0) == NativeNibbleStatus_STATE,
           "unseeded physical history cannot be invented");
  _nibble_fixture_admission();
  _nibble_fixture_cache_owner();
  _nibble_fixture_raster();
  kprintf("SMOKE nibble stage=grid-entry\n");
  for(phase = 0; phase < (sizeof(cameras) / sizeof(cameras[0])); phase++)
    {
      for(origin = 0; origin < (sizeof(origins) / sizeof(origins[0])); origin++)
        {
          _nibble_fixture_history(&state);
          _require(native_nibble_begin(&state, origins[origin], cameras[phase], 23) ==
                     NativeNibbleStatus_OK, "signed camera retains explicit physical seed");
          for(item = 0; item < (sizeof(cases) / sizeof(cases[0])); item++)
            {
              effect.world_x_quads =
                (((state.camera_x - (s32)state.phase) / 4) + cases[item][0]);
              effect.queue_y = (state.camera_y + cases[item][1]);
              _nibble_fixture_compare(&state, &effect);
            }

          for(frame = 143; frame <= 146; frame++)
            {
              effect.world_x_quads = (((state.camera_x - (s32)state.phase) / 4) + 3);
              effect.queue_y = (state.camera_y + 11);
              _nibble_fixture_compare(&state, &effect);
              _require(native_nibble_begin(&state, origins[origin], cameras[phase], 23) ==
                         NativeNibbleStatus_OK, "paused repeated begin preserves prior prefixes");
            }

          _nibble_fixture_width(&state);
          _nibble_fixture_pixels(&state);
          _nibble_fixture_materials(&state);
          _nibble_fixture_failed_prefix(&state);
          _nibble_fixture_water(&state);
        }
    }

  _require(native_nibble_begin(&state, 0x0AD4, -3, 0) == NativeNibbleStatus_OK,
           "full-index patch uses a proven HIGH4 physical window");
  _require(native_nibble_patch(&state, &patch, 0, 0, 7, 4) == NativeNibbleStatus_OK,
           "odd-width patch renders original full-index destination history");
  _require((patch != NULL) && (patch->ccb_Width == 7) && (patch->ccb_Height == 4),
           "patch preserves exact consumer geometry rather than rounding visible width");
  _nibble_fixture_patch_reference(&state, patch);
  _require((native_nibble_patch(&state, &patch, 321, 0, 1, 1) == NativeNibbleStatus_ARG) &&
           (patch == NULL), "out-of-bitmap patch cannot exploit unsigned width underflow");
  _require(native_nibble_patch(&state, &patch, 0, 166, 7, 2) == NativeNibbleStatus_ARG,
           "patch cannot consume rows outside original167-row viewport");
  _nibble_fixture_compare_history(&state);
  _nibble_fixture_patch_boundaries(&state);
  _nibble_fixture_patch_aliases(&state);
  _nibble_fixture_compare_history(&state);
  _nibble_fixture_cache_word(&state);
  _nibble_fixture_records(&state);
  _nibble_fixture_stages(&state);
  _nibble_fixture_cold(&state);
  _require(memcmp(&gGame, &saved_game, sizeof(gGame)) == 0,
           "indexed primitive draws preserve game and input state");
  _require((g_PAUSED == 1) && (sLevelFrames == saved_level_frames) &&
           (memcmp(&sPlayer, saved_player, sizeof(sPlayer)) == 0),
           "paused primitive draws preserve simulation clocks and player state");
  g_PAUSED = saved_pause;
  _require(native_nibble_reset(&state, 0) == NativeNibbleStatus_OK,
           "only explicit proved clear establishes zero physical history");
  native_nibble_deinit(&state);
  _require((state.shadow == NULL) && (state.high == NULL),
           "deinit releases borrowed views before resident level admission");
  g_NIBBLE_REFERENCE = NULL;
  g_NIBBLE_HIGH_REFERENCE = NULL;
  g_NIBBLE_EXPECTED_PIXELS = NULL;
  kprintf("SMOKE nibble stage=complete\n");
}
