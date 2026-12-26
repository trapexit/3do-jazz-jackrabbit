// Forward-scatter references follow retail6:01df..04db independently of runtime
// inverse lookup. PTB1 terrain indices and SBK2 coded6 bind live RGB6-derived colors.
#include "../../src/environment.h"
#include "../../src/palette.h"

static
void
_environment_ring_reference(u16 *palette_, u32 start_, u32 phase_)
{
  u32 i;

  for(i = 0; i < 32; i++)
    palette_[((start_ - 112) + i)] = (u16)(start_ + ((i + phase_) & 31U));
}


static
void
_environment_reference(u16 *palette_, u32 effect_, u32 x_, u32 y_, u32 tick_)
{
  u32 i;
  u32 j;
  u32 destination;

  for(i = 0; i < 144; i++)
    palette_[i] = (u16)(i + 112);

  if(effect_ == 8)
    {
      for(i = 0; i < 8; i++)
        {
          for(j = 0; j < 8; j++)
            {
              destination = ((((x_ >> 2) + i) & 7U) +
                             ((((y_ >> 2) + j) & 7U) * 8U));
              palette_[(destination + 16)] = (u16)((128 + i) + (j * 8));
            }
        }
    }
  else if(effect_ == 9)
    {
      for(i = 0; i < 32; i++)
        {
          destination = ((((x_ >> 1) + i) + y_) & 31U);
          palette_[(destination + 16)] = (u16)(128 + i);
        }
    }
  else
    _environment_ring_reference(palette_, 128, tick_);

  _environment_ring_reference(palette_, 192, tick_);
  if(effect_ != 8)
    _environment_ring_reference(palette_, 160, tick_);
}


static
void
_environment_transform_cases(void)
{
  u16 source[96];
  u16 actual[144];
  u16 expected[144];
  u32 effect;
  u32 x;
  u32 y;
  u32 tick;
  u32 i;

  for(i = 0; i < 96; i++)
    source[i] = (u16)(128 + i);

  for(effect = 8; effect <= 10; effect++)
    {
      kprintf("SMOKE environment phase=effect-begin effect=%u cases=32768\n", effect);
      for(x = 0; x < 32; x++)
        {
          for(y = 0; y < 32; y++)
            {
              for(tick = 0; tick < 32; tick++)
                {
                  for(i = 0; i < 144; i++)
                    actual[i] = (u16)(112 + i);
                  _environment_reference(expected, effect, x, y, tick);
                  EnvironmentApplyPalette(actual,
                                          source,
                                          EnvironmentPaletteKey(effect, (s32)x, (s32)y, tick));
                  _require(memcmp(actual, expected, sizeof(actual)) == 0,
                           "retail environment forward palette writes match inverse lookup");
                }
            }
        }
      kprintf("SMOKE environment phase=effect-complete effect=%u cases=32768\n", effect);
    }

  _require(EnvironmentPaletteKey(8, -1, -1, 31) ==
           EnvironmentPaletteKey(8, 65535, 65535, 63),
           "camera logical shifts and native32-tick wrap retain unsigned16 semantics");
  _require(EnvironmentPaletteKey(2, 0, 0, 0) == 0,
           "sky palette mode does not acquire an invented tile layer");
}


static NativePalette g_ENVIRONMENT_DRAW_SNAPSHOT;
static u8 g_ENVIRONMENT_SOURCE_SNAPSHOT[NativePalette_FILE_BYTES];

static
u16
_environment_rgb15(const u8 *rgb_)
{
  return (u16)((((u32)(rgb_[0] >> 1) << 10) |
                 ((u32)(rgb_[1] >> 1) << 5)) | (rgb_[2] >> 1));
}


static
void
_environment_member(const IndexedCelMember *member_, const u16 *expected_)
{
  IndexedCelLayer layer;
  IndexedCelRow row;
  IndexedCelPacket packet;
  CCB clone;
  u32 n;
  u32 y;
  u32 offset;
  u32 pixel;
  u32 index;

  for(n = 0; n < member_->layer_count; n++)
    {
      _require(indexed_cel_layer(member_, &layer, n) == IndexedCelStatus_OK,
               "environment borrows every real indexed layer");
      _require(indexed_cel_clone(&clone, &layer, LevelNativePaletteGroup(layer.group),
                                 -3, 11) == IndexedCelStatus_OK,
               "environment clones real consumer geometry without repacking source");
      _require((clone.ccb_Width == member_->width) &&
               (clone.ccb_Height == member_->height) &&
               (clone.ccb_XPos == (-3 * 65536)) && (clone.ccb_YPos == (11 * 65536)) &&
               (clone.ccb_SourcePtr == layer.cel->ccb_SourcePtr),
               "environment clone retains full geometry and source owner identity");
      offset = 0;
      for(y = 0; y < member_->height; y++)
        {
          _require(indexed_cel_row_init(&row, layer.pdat + offset,
                                        layer.pdat_bytes - offset, member_->width) ==
                     IndexedCelStatus_OK, "environment reads bounded coded6 rows");
          offset += row.row_bytes;
          while(row.column < row.width)
            {
              _require(indexed_cel_packet_next(&row, &packet) == IndexedCelStatus_OK,
                       "environment real packet stream remains valid after palette updates");
              if((packet.kind != IndexedCel_PACKET_LITERAL) &&
                 (packet.kind != IndexedCel_PACKET_REPEAT))
                continue;
              for(pixel = 0; pixel < packet.count; pixel++)
                {
                  index = ((layer.group * 32U) + indexed_cel_packet_value(&packet, pixel));
                  if((index >= 128U) && (index < 224U))
                    _require(((const u16 *)clone.ccb_PLUTPtr)[(index & 31U)] ==
                               expected_[(index - 128U)],
                             "real coded pixel selects independently source-derived environment color");
                }
            }
        }
    }
}


static
void
_environment_tile(const NativeTerrainTile *tile_, const NativeNibbleForeground *rect_,
                  const u16 *expected_)
{
  const u8 *source = (const u8 *)tile_->words;
  u32 y;
  u32 quad;
  u32 word;
  u32 address;
  u32 coverage;
  u32 input_low;
  u32 input_high;
  u32 output_low;
  u32 output_high;
  u32 lane;
  u32 shift;
  u32 input;
  u32 output;

  _require(native_nibble_foreground_terrain_tile(&g_NATIVE_NIBBLE, tile_, rect_) ==
             NativeNibbleStatus_OK, "environment expands real PTB1 terrain into physical history");
  for(y = 0; y < 32U; y++)
    {
      for(quad = 0; quad < 8U; quad++)
        {
          word = (y * 8U) + quad;
          address = rect_->destination + (y * 84U) + quad;
          coverage = (source == NULL) ? 0U : 15U;
          if(tile_->coverage != NULL)
            coverage = (u32)tile_->coverage[word / 2U] >> ((word & 1U) * 4U);
          input_low = (source == NULL) ? 0U : _level_u16(source + word * 4U + 2U);
          input_high = (source == NULL) ? 0U : _level_u16(source + word * 4U);
          output_low = g_NATIVE_NIBBLE.shadow[address];
          output_high = g_NATIVE_NIBBLE.high[address];
          for(lane = 0; lane < 4U; lane++)
            {
              shift = lane * 4U;
              input = ((coverage & (1U << lane)) == 0U) ? 127U :
                        (((input_low >> shift) & 15U) | (((input_high >> shift) & 15U) << 4));
              output = (((output_low >> shift) & 15U) | (((output_high >> shift) & 15U) << 4));
              _require(output == input,
                       "real terrain foreground preserves full wire index or restores key127");
              if((input >= 128U) && (input < 224U))
                _require(LevelNativePaletteColor(output) == expected_[input - 128U],
                         "real terrain pixel selects independently source-derived environment color");
            }
        }
    }
}


static
void
_environment_banks(const u16 *expected_)
{
  IndexedCelMember member;
  IndexedCelStatus status;
  NativeTerrainTile tile;
  NativeNibbleForeground rect;
  u16 saved_low[32][8];
  u16 saved_high[32][8];
  u32 y;
  u32 address;
  u32 id;
  int present;
  u32 index;

  rect.destination = EventNativePageOrigin();
  rect.source_x = 0;
  rect.source_y = 0;
  rect.width_quads = 8;
  rect.height = 32;
  rect.op = NativeNibbleForegroundOp_COPY_OPAQUE;
  for(y = 0; y < 32U; y++)
    {
      address = rect.destination + (y * 84U);
      memcpy(saved_low[y], g_NATIVE_NIBBLE.shadow + address, sizeof(saved_low[y]));
      memcpy(saved_high[y], g_NATIVE_NIBBLE.high + address, sizeof(saved_high[y]));
    }
  for(index = 0; index < 256; index++)
    {
      id = _level_u16(g_TILE_BANK.bytes + 16U + (index * 2U));
      present = native_terrain_get(&g_TILE_BANK, index, &tile);
      _require((present != 0) == (id != 0xffffU),
               "environment resolves every present PTB1 slot and rejects absent slots");
      if(present)
        _environment_tile(&tile, &rect, expected_);
      status = EventSpriteMember((u16)index, &member);
      _require((status == IndexedCelStatus_OK) || (status == IndexedCelStatus_ABSENT),
               "environment sprite directory has only valid present or absent members");
      if(status == IndexedCelStatus_OK)
        _environment_member(&member, expected_);
    }
  for(y = 0; y < 32U; y++)
    {
      address = rect.destination + (y * 84U);
      memcpy(g_NATIVE_NIBBLE.shadow + address, saved_low[y], sizeof(saved_low[y]));
      memcpy(g_NATIVE_NIBBLE.high + address, saved_high[y], sizeof(saved_high[y]));
    }
}


static
void
_environment_loaded_case(int level_)
{
  u16 mapping[144];
  u16 expected[96];
  const u8 *source;
  u32 pass;
  u32 index;
  u32 saved_cycle;
  u32 saved_animation;

  kprintf("SMOKE environment phase=level-begin level=%d\n", level_);
  player_begin_run();
  LevelResetRunScore();
  gGame.state = GS_LEVEL;
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  _require(LevelEnter(level_) >= 0, "environment real scene assets");
  // These direct entries have no preceding planet. Retail starts at black,
  // then emits progress 0..31, inclusive, before the environment-only case.
  _require(NativePaletteActive(&g_TILE_PALETTE) && (g_TILE_PALETTE.progress == 0U),
           "direct LevelEnter arms the original nonblocking black restore");
  for(index = 0; index < NativePalette_COLORS; index++)
    _require(LevelNativePaletteColor(index) == 0U, "initial level DAC is black");
  for(pass = 0; pass < 32U; pass++)
    {
      _require(NativePaletteActive(&g_TILE_PALETTE), "entry restore ends no earlier than step31");
      _level_step_exit_palette(0);
    }
  _require(!NativePaletteActive(&g_TILE_PALETTE), "entry restore completes after step31");
  for(index = 0; index < NativePalette_RGB_BYTES; index++)
    _require(g_TILE_PALETTE.output[index] == (((u32)g_TILE_PALETTE.base[index] * 248U) >> 8),
             "original nonblocking endpoint retains the final RGB6 blend");
  source = g_TILE_PALETTE.source;
  memcpy(g_ENVIRONMENT_SOURCE_SNAPSHOT, source, sizeof(g_ENVIRONMENT_SOURCE_SNAPSHOT));
  saved_cycle = g_TILE_PALETTE.cycle_enabled;
  saved_animation = g_TILE_PALETTE.animation_enabled;
  NativePaletteCycle(&g_TILE_PALETTE, 0);
  NativePaletteAnimation(&g_TILE_PALETTE, 1);
  for(pass = 0; pass < 4; pass++)
    {
      _environment_reference(mapping, gLevel.paletteEffect, 132, 260, (pass * 33U));
      for(index = 0; index < 96; index++)
        expected[index] = _environment_rgb15(source + 32U + (mapping[(index + 16U)] * 3U));
      NativePaletteEnvironment(&g_TILE_PALETTE, 1, 132, 260, (pass * 33U));
      _environment_banks(expected);
      memcpy(&g_ENVIRONMENT_DRAW_SNAPSHOT, &g_TILE_PALETTE, sizeof(g_TILE_PALETTE));
      LevelDraw();
      LevelDraw();
      _require(memcmp(&g_ENVIRONMENT_DRAW_SNAPSHOT, &g_TILE_PALETTE,
                      sizeof(g_TILE_PALETTE)) == 0,
               "repeated presentation advances no environment or fade state");
      _require(memcmp(g_ENVIRONMENT_SOURCE_SNAPSHOT, source,
                      sizeof(g_ENVIRONMENT_SOURCE_SNAPSHOT)) == 0,
               "full PAL4 source remains immutable across wraps and draws");
    }

  NativePaletteCycle(&g_TILE_PALETTE, (int)saved_cycle);
  NativePaletteAnimation(&g_TILE_PALETTE, (int)saved_animation);
  LevelExit();
  kprintf("SMOKE environment phase=level-complete level=%d\n", level_);
}


typedef struct EnvironmentRowReference
{
  u16 *low_first;
  u16 *low_tail;
  u16 *high;
  u32 first_words;
} EnvironmentRowReference;


// Two public visible bitmap owners hold independent physical references.
// No rounded-tail access, new allocation or replacement2048-row table is used.
static
void
_environment_row_reference(EnvironmentRowReference *reference_)
{
  Bitmap *first = gGame.sc.sc_Bitmaps[0];
  Bitmap *second = gGame.sc.sc_Bitmaps[1];
  u32 visible_bytes = (GAME_SCREEN_W * GAME_SCREEN_H * sizeof(u16));
  u32 tail_words;
  u32 low = (u32)g_NATIVE_NIBBLE.shadow;
  u32 high = (u32)g_NATIVE_NIBBLE.high;
  u32 bitmap;
  u32 index;

  _require((gGame.sc.sc_nScreens >= 2) && (first != NULL) && (second != NULL) &&
           (first->bm_Width == GAME_SCREEN_W) && (first->bm_Height == GAME_SCREEN_H) &&
           (second->bm_Width == GAME_SCREEN_W) && (second->bm_Height == GAME_SCREEN_H),
           "row oracle borrows two complete320x200 public visible owners");
  _require((low != 0U) && (high != 0U),
           "row oracle requires actual resident native LOW4 and HIGH4 owners");
  for(index = 0; index < 2; index++)
    {
      bitmap = (u32)gGame.sc.sc_Bitmaps[index]->bm_Buffer;
      _require((bitmap != 0U) && ((bitmap & 3U) == 0U) &&
               (LookupItem(gGame.sc.sc_BitmapItems[index]) == gGame.sc.sc_Bitmaps[index]) &&
               (gGame.sc.sc_Bitmaps[index]->bm_SysMalloc != 0) &&
               (((bitmap + visible_bytes) <= low) ||
                (bitmap >= (low + (NativeNibble_SHADOW_WORDS * sizeof(u16))))) &&
               (((bitmap + visible_bytes) <= high) ||
                (bitmap >= (high + NativeNibble_HIGH_BYTES))),
               "reference bitmap Item is allocated, aligned and disjoint from actual LOW4/HIGH4");
    }

  _require((((u32)first->bm_Buffer + visible_bytes) <= (u32)second->bm_Buffer) ||
           (((u32)second->bm_Buffer + visible_bytes) <= (u32)first->bm_Buffer),
           "physical reference bitmap owners do not overlap");
  reference_->low_first = (u16 *)first->bm_Buffer;
  reference_->low_tail = (u16 *)second->bm_Buffer;
  reference_->first_words = (visible_bytes / sizeof(u16));
  tail_words = (NativeNibble_SHADOW_WORDS - reference_->first_words);
  _require(((tail_words * sizeof(u16)) + NativeNibble_HIGH_BYTES) <= visible_bytes,
           "second visible owner fits remaining LOW4 words and complete HIGH4 with padding");
  reference_->high = (reference_->low_tail + tail_words);
}


static
void
_environment_row_capture(const EnvironmentRowReference *reference_)
{
  u32 first_bytes = (reference_->first_words * sizeof(u16));
  u32 tail_bytes = ((NativeNibble_SHADOW_WORDS - reference_->first_words) * sizeof(u16));

  memcpy(reference_->low_first, g_NATIVE_NIBBLE.shadow, first_bytes);
  memcpy(reference_->low_tail, g_NATIVE_NIBBLE.shadow + reference_->first_words, tail_bytes);
  memcpy(reference_->high, g_NATIVE_NIBBLE.high, NativeNibble_HIGH_BYTES);
}


static
void
_environment_row_expect(const EnvironmentRowReference *reference_, u32 address_, u32 index_)
{
  u16 low = (u16)((index_ & 15U) * 0x1111U);
  u16 high = (u16)((index_ >> 4) * 0x1111U);

  _require(address_ < NativeNibble_HIGH_WORDS, "authored row source lies in full-index physical owner");
  if(address_ < reference_->first_words)
    reference_->low_first[address_] = low;
  else
    reference_->low_tail[(address_ - reference_->first_words)] = low;
  reference_->high[address_] = high;
}


static
void
_environment_row_compare(const EnvironmentRowReference *reference_)
{
  u32 first_bytes = (reference_->first_words * sizeof(u16));
  u32 tail_bytes = ((NativeNibble_SHADOW_WORDS - reference_->first_words) * sizeof(u16));

  _require((memcmp(g_NATIVE_NIBBLE.shadow, reference_->low_first, first_bytes) == 0) &&
           (memcmp(g_NATIVE_NIBBLE.shadow + reference_->first_words,
                    reference_->low_tail, tail_bytes) == 0) &&
           (memcmp(g_NATIVE_NIBBLE.high, reference_->high, NativeNibble_HIGH_BYTES) == 0),
           "all65536 LOW4 and BB09 HIGH4 words match independent literal row-source expectations");
}


// Original BLOCKS000/001/038 tile0 is entirely index127. Temporarily selecting
// that genuine member isolates rowfill from opaque artwork without a fake Level.
static
void
_environment_row_source(const EnvironmentRowReference *reference_, s32 world_y_,
                          s32 camera_y_, u32 mode_, u32 expected_)
{
  u32 cell;
  u32 page;
  u32 address;
  u8 saved_tile;
  u8 saved_flags;
  s32 row = (world_y_ - camera_y_);

  _level_rebase_camera(0, camera_y_);
  _require((sCamX == 0) && (sCamY == camera_y_) && (row >= 0) && (row < GAME_VIEW_H),
           "source row uses an accepted camera and reachable native viewport row");
  _require(_level_background_origin() == 0x0AD4,
           "actual full load supplies the original background ring origin");
  cell = ((u32)(world_y_ / TILE_SIZE) * gLevel.lw * 2U);
  saved_tile = gLevel.grid[cell];
  saved_flags = gLevel.grid[(cell + 1U)];
  gLevel.grid[cell] = 0;
  gLevel.grid[(cell + 1U)] = 0;
  _environment_row_capture(reference_);
  address = (0x0AD4U + ((u32)row * 84U));
  for(page = 0; page < 3; page++)
    _environment_row_expect(reference_, (address + (page * 0x3ABCU)), expected_);
  _level_terrain_span(0x0AD4, 0, camera_y_, 0, row, 4, 1, mode_,
                      FIXTOI(gLevel.waterY), 1);
  gLevel.grid[cell] = saved_tile;
  gLevel.grid[(cell + 1U)] = saved_flags;
  _environment_row_compare(reference_);
  _require(native_nibble_begin(&g_NATIVE_NIBBLE, EventNativePageOrigin(), sCamX, sCamY) ==
             NativeNibbleStatus_OK, "source row restores the current selected-page view");
  _require(native_nibble_terrain(&g_NATIVE_NIBBLE, NativeNibbleTerrain_NORMAL, 0) ==
             NativeNibbleStatus_OK, "source row leaves no background write policy selected");
}


static
void
_environment_row_open(EnvironmentRowReference *reference_, int level_, u32 effect_, u32 last_)
{
  NativeTerrainTile key;

  player_begin_run();
  LevelResetRunScore();
  gGame.state = GS_LEVEL;
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  _require(LevelEnter(level_) >= 0, "rowfill fixture loads actual Original-routed level assets");
  _require((gLevel.paletteEffect == effect_) && (g_NATIVE_BACKGROUND_LAST == last_),
           "actual load preserves independently proved effect and process-persistent row2047");
  _require((g_TILE_SOURCE[0] == 0U) &&
           native_terrain_get(&g_TILE_BANK, 0, &key) &&
           (key.words == NULL) && (key.coverage == NULL),
           "Original all127 tile0 remains a present, fully keyed canonical source member");
  _environment_row_reference(reference_);
}


static
void
_environment_sky_rows(EnvironmentRowReference *reference_, int level_)
{
  // Original row-table writes, not values obtained from the computed helper.
  static const s32 rows[][3] =
    {
      {0, 0, 156},
      {1, 0, 156},
      {198, 198, 255},
      {199, 198, 255},
      {200, 200, 156},
      {201, 200, 156},
      {2046, 1881, 179},
      {2047, 1881, 179}
    };
  u32 row;

  _environment_row_open(reference_, level_, 2, 179);
  _require(GameGetDetail() == 2, "LOW detail must retain Original sky source indices");
  for(row = 0; row < (sizeof(rows) / sizeof(rows[0])); row++)
    {
      _require(_level_background_index(rows[row][0]) == (u32)rows[row][2],
               "LOW sky row-source lookup equals independently authored Original examples");
      _environment_row_source(reference_, rows[row][0], rows[row][1],
                                NativeNibbleTerrain_BACKGROUND, (u32)rows[row][2]);
    }

  if(level_ == 0)
    {
      LevelFlashNative(0, 0, 0, 1);
      _level_step_exit_palette(1);
      _level_step_exit_palette(1);
      _require(!NativePaletteActive(&g_TILE_PALETTE) &&
               (LevelNativePaletteColor(156) == 0U) && (LevelNativePaletteColor(127) == 0U),
               "genuine blocking black palette endpoint makes distinct indices share RGB black");
      _environment_row_source(reference_, 0, 0, NativeNibbleTerrain_BACKGROUND, 156);
      _require(_level_background_index(0) == 156U,
               "RGB black never reclassifies sky source index156 as key127");
    }

  LevelExit();
}


static
void
_environment_rowfill_sources(void)
{
  EnvironmentRowReference reference;
  int detail = GameGetDetail();
  int colors = GameGetColorAnimation();
  int level;

  _require((g_TILE_PALETTE.source == NULL) && (g_NATIVE_BACKGROUND_LAST == 0U),
           "cold process row2047 is proven zero before any effect-specific full writer");
  GameSetDetail(2);
  GameSetColorAnimation(0);
  _environment_row_open(&reference, 4, 8, 0);
  _require((_level_background_index(2046) == 127U) &&
           (_level_background_index(2047) == 0U), "07ff-byte clear leaves cold endpoint untouched");
  _environment_row_source(&reference, 2046, 1881, NativeNibbleTerrain_BACKGROUND, 127);
  _environment_row_source(&reference, 2047, 1881, NativeNibbleTerrain_BACKGROUND, 0);
  LevelExit();
  // Real first three route records: LEVEL0.000, LEVEL7.030 and LEVEL1.000.
  for(level = 0; level < 3; level++)
    _environment_sky_rows(&reference, level);
  _environment_row_open(&reference, 4, 8, 179);
  _require((_level_background_index(2046) == 127U) &&
           (_level_background_index(2047) == 179U), "ordinary setup clears2046 but retains prior sky2047");
  _environment_row_source(&reference, 2046, 1881, NativeNibbleTerrain_BACKGROUND, 127);
  _environment_row_source(&reference, 2047, 1881, NativeNibbleTerrain_BACKGROUND, 179);
  LevelExit();
  // LEVEL0.041 has effect11 and raw initialS190. DOS captures with the camera
  // at the level top show one flat color above the water, not the sky rows.
  _environment_row_open(&reference, 74, 11, 127);
  _require(gLevel.hasWater && (FIXTOI(g_WATER_INITIAL_BASE) == 190) &&
           (FIXTOI(gLevel.waterY) == 190) &&
           (_level_background_index(22) == 127U) && (_level_background_index(23) == 127U) &&
           (_level_background_index(2047) == 127U),
           "waterS190 deep-water backdrop is flat source127 through row2047");
  _environment_row_source(&reference, 22, 0, NativeNibbleTerrain_BACKGROUND, 127);
  _environment_row_source(&reference, 23, 0, NativeNibbleTerrain_BACKGROUND, 127);
  _environment_row_source(&reference, 22, 22, NativeNibbleTerrain_ROW, 127);
  _environment_row_source(&reference, 22, 0, NativeNibbleTerrain_COLUMN, 127);
  // At the reachable high camera, INITIAL adds80 to the127 source. The table
  // endpoint remains127; its physical wet result is255, not a replacement key.
  _environment_row_source(&reference, 2047, 1881, NativeNibbleTerrain_INITIAL, 255);
  LevelExit();
  _environment_row_open(&reference, 4, 8, 127);
  _require((_level_background_index(2046) == 127U) &&
           (_level_background_index(2047) == 127U), "ordinary setup retains prior water endpoint127");
  _environment_row_source(&reference, 2046, 1881, NativeNibbleTerrain_BACKGROUND, 127);
  _environment_row_source(&reference, 2047, 1881, NativeNibbleTerrain_BACKGROUND, 127);
  LevelExit();
  GameSetDetail(detail);
  GameSetColorAnimation(colors);
  kprintf("SMOKE Original rowfill LOW/black/deep-water/07ff endpoint and full-index source spans PASS\n");
}


static
void
_check_environment(void)
{
  _environment_transform_cases();
  _environment_rowfill_sources();
  _environment_loaded_case(4);
  _environment_loaded_case(6);
  _environment_loaded_case(9);
  kprintf("SMOKE retail effects8/9/10 state and tile/sprite pixel transforms passed\n");
}
