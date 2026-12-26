// Compare omission against the full backdrop on equally seeded real bitmaps.
// Coded6 coverage is the disjoint layer union; RGB555 black is never a key.

static NativePalette g_OPAQUE_PALETTE_SNAPSHOT;

static
void
_opaque_packet_bits(u8 *bytes_, u32 *bit_, u32 value_, u32 count_)
{
  u32 bit;

  for(bit = count_; bit != 0U; bit--)
    {
      if((value_ & (1U << (bit - 1U))) != 0U)
        bytes_[(*bit_ / 8U)] |= (u8)(1U << (7U - (*bit_ % 8U)));
      (*bit_)++;
    }
}


static
void
_opaque_backdrop_check_packets(void)
{
  u32 owner[5];
  u8 packets[32];
  IndexedCelMember member;
  CCB cel;
  u32 variant;
  u32 bit;
  u32 pixel;
  int opaque;
  IndexedCelStatus status;

  memset(owner, 0, sizeof(owner));
  memset(&member, 0, sizeof(member));
  _require(InitCel(&cel, 32, 1, 6, 0) > 0, "opaque coded6 consumer geometry");
  cel.ccb_SourcePtr = (CelData *)packets;
  owner[3] = (u32)&cel;
  owner[4] = (88U + sizeof(packets));
  member.bytes = (const u8 *)owner;
  member.size = sizeof(owner);
  member.width = 32;
  member.height = 1;
  member.layer_count = 1;
  for(variant = 0; variant < 6; variant++)
    {
      memset(packets, 0, sizeof(packets));
      packets[0] = ((sizeof(packets) / 4U) - 2U);
      bit = 8;
      if(variant == 0U)
        {
          _opaque_packet_bits(packets, &bit, 0x5F, 8);
          for(pixel = 0; pixel < 32; pixel++)
            _opaque_packet_bits(packets, &bit, pixel, 6);
        }
      else if(variant == 2U)
        {
          _opaque_packet_bits(packets, &bit, 0xCF, 8);
          _opaque_packet_bits(packets, &bit, 0, 6);
          _opaque_packet_bits(packets, &bit, 0xCF, 8);
          _opaque_packet_bits(packets, &bit, 0, 6);
        }
      else
        {
          _opaque_packet_bits(packets, &bit, (variant == 3U) ? 0x9F :
                               ((variant == 4U) ? 0xDE : 0xDF), 8);
          if(variant != 3U)
            _opaque_packet_bits(packets, &bit, 0, 6);
        }

      _opaque_packet_bits(packets, &bit, 0, 8);
      if(variant == 5U)
        packets[0] = 7;
      opaque = -1;
      status = indexed_cel_opaque(&member, &opaque);
      if(variant == 5U)
        _require(status == IndexedCelStatus_FORMAT, "truncated coded VALUE cannot prove coverage");
      else
        _require((status == IndexedCelStatus_OK) &&
                 (opaque == ((variant < 3U) ? 1 : 0)),
                 "coded6 literal/repeat black opaque; SKIP and earlyEOL remain transparent");
    }
}


typedef struct OpaqueBitmapPair
{
  u16 *target;
  u16 *retired;
  u16 *spill;
  u32 visible_words;
  u32 tail_words;
  u32 target_screen;
} OpaqueBitmapPair;


// The rounded tail is accessed through the second public owner, never by an
// out-of-bounds first-buffer subscript. The exact2048-byte modal lease saves
// both overwritten snapshot prefixes; no new allocation or private path.
static
void
_opaque_bitmap_pair(OpaqueBitmapPair *pair_, const ScreenContext *screen_)
{
  Bitmap *low;
  Bitmap *high;
  u32 visible_bytes;
  u32 index;

  _require(screen_->sc_nScreens >= 2, "opaque comparison owns two public bitmap Items");
  for(index = 0; index < 2; index++)
    _require((screen_->sc_Bitmaps[index] != NULL) &&
             (LookupItem(screen_->sc_BitmapItems[index]) == screen_->sc_Bitmaps[index]) &&
             (screen_->sc_Bitmaps[index]->bm_SysMalloc != 0),
             "opaque bitmap view is bound to its actual public allocated Item");
  pair_->target_screen =
    (((u32)screen_->sc_Bitmaps[0]->bm_Buffer < (u32)screen_->sc_Bitmaps[1]->bm_Buffer) ? 0U : 1U);
  low = screen_->sc_Bitmaps[pair_->target_screen];
  high = screen_->sc_Bitmaps[(1U - pair_->target_screen)];
  _require((low->bm_Width == GAME_SCREEN_W) && (low->bm_Height == GAME_SCREEN_H) &&
           (high->bm_Width == low->bm_Width) && (high->bm_Height == low->bm_Height),
           "opaque comparison retains exact320x200 public physical bitmap geometry");
  visible_bytes = (GAME_SCREEN_W * GAME_SCREEN_H * sizeof(u16));
  _require(((u32)low->bm_Buffer + visible_bytes) == (u32)high->bm_Buffer,
           "rounded LOW tail belongs to explicitly adjacent retired public bitmap owner");
  _require(screen_->sc_NumBitmapBytes == (64512U * sizeof(u16)),
           "opaque comparison retains all64512 physical words, including512-word rounded tail");
  pair_->target = (u16 *)low->bm_Buffer;
  pair_->retired = (u16 *)high->bm_Buffer;
  pair_->visible_words = (visible_bytes / sizeof(u16));
  pair_->tail_words = (64512U - pair_->visible_words);
  _require(LevelModalScreenStorageCapacity() >= 2048U,
           "opaque comparison admits exact2048-byte already-reserved modal spill");
  pair_->spill = (u16 *)LevelBorrowModalScreenStorage(2048U);
  _require((pair_->spill != NULL) && (((u32)pair_->spill & 3U) == 0U) &&
           ((((u32)pair_->spill + 2048U) <= (u32)pair_->target) ||
            ((u32)pair_->spill >= ((u32)pair_->retired + visible_bytes))),
           "modal spill is aligned, exclusive and disjoint from both complete bitmap owners");
}


static
void
_opaque_backdrop_compare(void)
{
  ScreenContext *screen = &gGame.sc;
  OpaqueBitmapPair pair;
  u8 coverage[256];
  u32 saved_screen = screen->sc_curScreen;
  u32 level_tick = sLevelFrames;
  u32 event_tick = EventNativeTick();
  s32 water_y = gLevel.waterY;
  u32 visible_bytes;
  u32 tail_bytes;

  _opaque_bitmap_pair(&pair, screen);
  visible_bytes = (pair.visible_words * sizeof(u16));
  tail_bytes = (pair.tail_words * sizeof(u16));
  memcpy(&g_OPAQUE_PALETTE_SNAPSHOT, &g_TILE_PALETTE, sizeof(g_TILE_PALETTE));
  memcpy(coverage, g_TILE_OPAQUE, sizeof(coverage));
  screen->sc_curScreen = pair.target_screen;
  memset(pair.target, 0x5A, visible_bytes);
  memset(pair.retired, 0x5A, tail_bytes);
  LevelDraw();
  // Save tail before the retired snapshot overwrites its owner.
  memcpy(pair.spill, pair.retired, tail_bytes);
  memcpy(pair.retired, pair.target, visible_bytes);
  memcpy(pair.spill + pair.tail_words, pair.retired, tail_bytes);
  memset(g_TILE_OPAQUE, 0, sizeof(g_TILE_OPAQUE));
  memset(pair.target, 0x5A, visible_bytes);
  memset(pair.retired, 0x5A, tail_bytes);
  LevelDraw();
  memcpy(g_TILE_OPAQUE, coverage, sizeof(coverage));
  _require((memcmp(pair.target, pair.spill + pair.tail_words, tail_bytes) == 0) &&
           (memcmp(pair.target + pair.tail_words, pair.retired + pair.tail_words,
                    visible_bytes - tail_bytes) == 0) &&
           (memcmp(pair.retired, pair.spill, tail_bytes) == 0),
           "opaque omission equals full backdrop over all64512 words with exact2048-byte spill");
  _require((sLevelFrames == level_tick) && (EventNativeTick() == event_tick) &&
           (gLevel.waterY == water_y) &&
           (memcmp(&g_OPAQUE_PALETTE_SNAPSHOT, &g_TILE_PALETTE, sizeof(g_TILE_PALETTE)) == 0),
           "backdrop comparison does not advance simulation or palette clocks");
  screen->sc_curScreen = saved_screen;
}


static
void
_opaque_backdrop_check_transparency(void)
{
  s32 row;
  s32 column;
  s32 right;
  s32 bottom;

  for(row = 0; row < gLevel.lh; row++)
    {
      for(column = 0; column < gLevel.lw; column++)
        {
          if(g_TILE_OPAQUE[gLevel.grid[(((row * gLevel.lw) + column) * 2)]] != 0)
            continue;
          sCamX = ((column * TILE_SIZE) - (GAME_SCREEN_W / 2));
          sCamY = ((row * TILE_SIZE) - (GAME_VIEW_H / 2));
          LevelClampCamera();
          right = (((sCamX + GAME_SCREEN_W) - 1) >> 5);
          bottom = (((sCamY + GAME_VIEW_H) - 1) >> 5);
          _require(!_level_is_opaque_view((sCamX >> 5), (sCamY >> 5), right, bottom),
                   "real transparent terrain retains full background rendering");
          _opaque_backdrop_compare();
          return;
        }
    }

  _require(0, "loaded dense scene contains real transparent terrain coverage");
}


static
void
_check_opaque_backdrop(void)
{
  static const s32 CAMERAS[][2] =
    {
      {3390, 1874},
      {3391, 1875},
      {3392, 1876}
    };
  u32 phase;
  u32 camera;
  s32 right;
  s32 bottom;

  _opaque_backdrop_check_packets();
  gGame.state = GS_LEVEL;
  _require(LevelEnter(19) >= 0, "opaque backdrop real dense scene load");
  for(phase = 0; phase < 3; phase++)
    {
      for(camera = 0; camera < (sizeof(CAMERAS) / sizeof(CAMERAS[0])); camera++)
        {
          sCamX = CAMERAS[camera][0];
          sCamY = CAMERAS[camera][1];
          right = (((sCamX + GAME_SCREEN_W) - 1) >> 5);
          bottom = (((sCamY + GAME_VIEW_H) - 1) >> 5);
          _require(_level_is_opaque_view((sCamX >> 5), (sCamY >> 5), right, bottom),
                   "dense viewport is fully covered including partial edge cells");
          _opaque_backdrop_compare();
        }

      NativePaletteEnvironment(&g_TILE_PALETTE, 1,
                                sCamX, sCamY, (EventNativeTick() + phase + 1U));
    }

  _opaque_backdrop_check_transparency();
  sCamX = -1;
  sCamY = -1;
  _require(!_level_is_opaque_view(-1, -1, 9, 5),
           "world-edge viewport cannot omit an uncovered background");
  _opaque_backdrop_compare();
  LevelExit();
  kprintf("SMOKE opaque backdrop packets, phases, odd origins, transparency and edge native bitmap PASS\n");
}
