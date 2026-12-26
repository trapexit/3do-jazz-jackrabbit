// Use the resident level's real terrain, hero, font and HUD owners on the stock display pump.
// A controlled open grid makes every pixel left behind by a prior WORLD glyph visible.
enum
  {
    WorldDelivery_LEVEL = 0,
    WorldDelivery_WET_LEVEL = 35,
    WorldDelivery_WET_CAMERA_Y = 1212,
    WorldDelivery_INITIAL_WET_LEVEL = 71,
    WorldDelivery_LEFT_PHASE = 1,
    WorldDelivery_AUTHORED_SHORE_INDEX = 82,
    WorldDelivery_CENTERED_SURFACE_Y = 100,
    WorldDelivery_TIDE_STEP = 2,
    WorldDelivery_HAZARD_INDEX = 31,
    WorldDelivery_WET_BIT = 128,
    WorldDelivery_OPEN_TILE = 0,
    WorldDelivery_HERO_X = 96,
    WorldDelivery_HERO_BOTTOM = 144,
    WorldDelivery_GLYPH_Y = 24,
    WorldDelivery_TALLY_START_Y = 40,
    WorldDelivery_GLYPH_END_Y = 64,
    WorldDelivery_GLYPH_HIDDEN_Y = -20,
    WorldDelivery_VISIBLE_BYTES = (GAME_SCREEN_H * GAME_SCREEN_W * sizeof(u16)),
    WorldDelivery_PAINTER_LEVEL = 11,
    // A raw21 replacement command's actor home; FC starts 4 pixels left.
    WorldDelivery_TILE_X = 224,
    WorldDelivery_TILE_Y = 32,
    WorldDelivery_TILE_SIZE = 32
  };

typedef struct WorldDeliveryHold
  {
    Game game;
    Player player;
    s32 camera_x;
    s32 camera_y;
    u32 level_frames;
    u32 tick;
    u32 palette_progress;
    u32 record_hash;
    u32 record_page;
    u16 page_origin;
  } WorldDeliveryHold;


static
u32
_world_delivery_record_hash(void)
{
  const u8 *bytes = (const u8 *)g_NATIVE_RECORD_PAGES;
  u32 hash = 2166136261U;
  size_t i;

  for(i = 0; i < NativeNibble_RECORD_OWNER_BYTES; i++)
    hash = ((hash ^ bytes[i]) * 16777619U);
  return hash;
}


static
void
_world_delivery_snapshot(WorldDeliveryHold *hold_)
{
  memcpy(&hold_->game, &gGame, sizeof(gGame));
  memcpy(&hold_->player, &sPlayer, sizeof(sPlayer));
  LevelCameraPosition(&hold_->camera_x, &hold_->camera_y);
  hold_->level_frames = sLevelFrames;
  hold_->tick = EventNativeTick();
  hold_->palette_progress = g_TILE_PALETTE.progress;
  hold_->record_hash = _world_delivery_record_hash();
  hold_->record_page = g_NATIVE_RECORD_PAGE;
  hold_->page_origin = EventNativePageOrigin();
}


static
void
_world_delivery_check_hold(const WorldDeliveryHold *hold_)
{
  s32 camera_x;
  s32 camera_y;

  LevelCameraPosition(&camera_x, &camera_y);
  _require((memcmp(&hold_->game, &gGame, sizeof(gGame)) == 0) &&
           (memcmp(&hold_->player, &sPlayer, sizeof(sPlayer)) == 0) &&
           (hold_->level_frames == sLevelFrames) && (hold_->tick == EventNativeTick()) &&
           (hold_->palette_progress == g_TILE_PALETTE.progress),
           "held WORLD preserves simulation, player, input and palette clocks");
  _require((hold_->camera_x == camera_x) && (hold_->camera_y == camera_y) &&
           (hold_->page_origin == EventNativePageOrigin()) &&
           (hold_->record_page == g_NATIVE_RECORD_PAGE) &&
           (hold_->record_hash == _world_delivery_record_hash()),
           "held WORLD preserves camera, selected ring and both R pages");
}


static
u32
_world_delivery_ink(const u16 *pixels_, s32 first_y_, s32 end_y_)
{
  s32 y;
  s32 x;
  u32 ink = 0;
  u32 pair;
  u16 base;

  for(y = first_y_; y < end_y_; y++)
    {
      base = ((y < GAME_VIEW_H) ?
              LevelNativePaletteColor(_level_background_index((sCamY + y))) : 0);
      // Native LRFORM interleaves the two adjacent scanlines within each word.
      pair = (u32)(((y & ~1) * GAME_SCREEN_W) + (y & 1));
      for(x = 0; x < GAME_SCREEN_W; x++)
        if((pixels_[pair + (2U * (u32)x)] & 0x7fffU) != base)
          ink++;
    }

  return ink;
}


static
void
_world_delivery_load(void)
{
  NativeTerrainTile tile;
  u32 step;

  player_begin_run();
  LevelResetRunScore();
  _require(_level_prepare_assets(WorldDelivery_LEVEL) >= 0,
           "WORLD delivery loads native level, hero and panel owners");
  _require(g_NATIVE_HW_READY && !g_PAINTER_LEASE && !gLevel.hasWater,
           "WORLD delivery fixture admits the ordinary dry hardware path");
  _require(native_terrain_get(&g_TILE_BANK, g_TILE_SOURCE[WorldDelivery_OPEN_TILE], &tile) &&
           (tile.words == NULL) && (tile.coverage == NULL),
           "WORLD delivery fixture uses the real all-key terrain member");
  // Isolate the hero and text without changing the loaded WORLD's R policy.
  memset(gLevel.grid, WorldDelivery_OPEN_TILE, ((size_t)gLevel.lw * gLevel.lh * 2U));
  EventClearNativeActors();
  gLevel.skyOrbFlag = 0;
  _level_rebase_camera(0, 0);
  player_relocate(WorldDelivery_HERO_X, WorldDelivery_HERO_BOTTOM);
  for(step = 0; step <= g_TILE_PALETTE.duration; step++)
    NativePaletteStep(&g_TILE_PALETTE, 1);
}


static
const
u16 *
_world_delivery_draw(void)
{
  const Bitmap *bitmap = gGame.sc.sc_Bitmaps[gGame.sc.sc_curScreen];

  _present_scene();
  return (const u16 *)bitmap->bm_Buffer;
}


static
const
u16 *
_world_delivery_paint(s32 message_y_, int hardware_)
{
  g_MESSAGE_Y = message_y_;
  _level_paint_native_frame();
  _require((g_NATIVE_HW_FRAME != 0) == hardware_, "WORLD delivery uses requested paint path");
  return _world_delivery_draw();
}


static
void
_world_delivery_held(const u16 *fresh_)
{
  WorldDeliveryHold before;
  const u16 *held;

  _require(_present_frame() >= 0, "WORLD delivery rotates to a distinct stock back bitmap");
  _world_delivery_snapshot(&before);
  held = _world_delivery_draw();
  _require((held != fresh_) && (memcmp(fresh_, held, WorldDelivery_VISIBLE_BYTES) == 0),
           "held WORLD preserves exact hero, message, terrain and HUD pixels on the next bitmap");
  _world_delivery_check_hold(&before);
}


static
u16
_world_delivery_pixel(const u16 *pixels_, s32 x_, s32 y_)
{
  return (pixels_[(((u32)y_ & ~1U) * GAME_SCREEN_W) + ((u32)y_ & 1U) + (2U * (u32)x_)] & 0x7fffU);
}


static
void
_world_delivery_check_index(const u16 *pixels_, s32 x_, s32 y_, u32 expected_)
{
  u32 column = ((u32)x_ + ((u32)sCamX & 3U));
  u32 word = (EventNativePageOrigin() + (84U * (u32)y_) + (column / 4U));
  u32 index;

  _require((native_nibble_index(&g_NATIVE_NIBBLE, word, (column & 3U), &index) ==
            NativeNibbleStatus_OK) && (index == expected_) &&
           (_world_delivery_pixel(pixels_, x_, y_) == LevelNativePaletteColor(expected_)),
           "WORLD water writes the expected index and presents its RGB555 color");
}


// Change the tide without repainting terrain. Returning to the same camera and
// waterline must not resurrect the wet COLUMN lanes cleared by the intervening pass.
static
void
_world_delivery_shore_round_trip(s32 surface_, u32 shore_index_)
{
  const u16 *pixels;
  s32 base = gLevel.water_base;
  s32 x;
  u32 retained;
  u32 word = (EventNativePageOrigin() +
              (84U * (u32)(surface_ + WorldDelivery_TIDE_STEP)));

  _require(native_nibble_index(&g_NATIVE_NIBBLE, word, WorldDelivery_LEFT_PHASE,
                                &retained) == NativeNibbleStatus_OK &&
           ((retained & WorldDelivery_WET_BIT) != 0),
           "WORLD71 future surface starts wet");
  gLevel.water_base += ITOFIX(WorldDelivery_TIDE_STEP);
  LevelCommitWaterSurface();
  _require(FIXTOI(gLevel.waterY) == (sCamY + surface_ + WorldDelivery_TIDE_STEP),
           "WORLD71 tide recedes by two rows at the same tick");
  _level_native_water_overlay();
  g_NATIVE_PHYSICAL_PRESENTATION_DIRTY = 1;
  pixels = _world_delivery_draw();
  _world_delivery_check_index(pixels, 0, (surface_ + 1), shore_index_);
  _world_delivery_check_index(pixels, 0, (surface_ + WorldDelivery_TIDE_STEP), retained);

  gLevel.water_base = base;
  LevelCommitWaterSurface();
  _require(FIXTOI(gLevel.waterY) == (sCamY + surface_),
           "WORLD71 returns to the original surface");
  _level_native_water_overlay();
  g_NATIVE_PHYSICAL_PRESENTATION_DIRTY = 1;
  pixels = _world_delivery_draw();
  for(x = 0; x < 4; x++)
    {
      _world_delivery_check_index(pixels, x, surface_, shore_index_);
      _world_delivery_check_index(pixels, x, (surface_ + 1),
                                   (shore_index_ | WorldDelivery_WET_BIT));
    }

  kprintf("SMOKE WORLD71 waterline round trip does not restore wet COLUMN lanes\n");
}


// Reproduce the COLUMN write of a left camera edge after a dry surface has
// been established. At phase 1 the repainted quad occupies three screen pixels.
static
void
_world_delivery_wet_left_edge(s32 surface_, u32 shore_index_)
{
  const u16 *pixels;
  s32 x;
  s32 y;
  u32 expected;

  _require((sCamX == WorldDelivery_LEFT_PHASE) &&
           (g_NATIVE_CAMERA_WATER_Y == (sCamY + surface_)),
           "WORLD71 edge uses the previous surface and a three-pixel visible quad");
  _level_terrain_span(_level_background_origin(), (sCamX & ~3), sCamY, 0, 0, 4,
                      GAME_VIEW_H, NativeNibbleTerrain_COLUMN, g_NATIVE_CAMERA_WATER_Y, 1);
  _require(native_nibble_begin(&g_NATIVE_NIBBLE, EventNativePageOrigin(), sCamX, sCamY) ==
           NativeNibbleStatus_OK, "WORLD71 resumes selected-page presentation after the column");
  _require(native_nibble_terrain(&g_NATIVE_NIBBLE, NativeNibbleTerrain_NORMAL, 0) ==
           NativeNibbleStatus_OK, "WORLD71 resumes selected-page write policy");
  g_NATIVE_PHYSICAL_PRESENTATION_DIRTY = 1;
  pixels = _world_delivery_draw();
  for(y = (surface_ - 1); y <= (surface_ + 1); y++)
    {
      for(x = 0; x < 4; x++)
        {
          expected = shore_index_;
          if((y > surface_) || ((y == surface_) && (x < 3)))
            expected |= WorldDelivery_WET_BIT;
          _world_delivery_check_index(pixels, x, y, expected);
        }
    }

  kprintf("SMOKE WORLD71 three visible COLUMN lanes wet the inclusive surface\n");
  _world_delivery_shore_round_trip(surface_, shore_index_);
}


// Only the moved WORLD35 case needs replacement art. WORLD71 exercises the
// authored shoreline, whose first five source pixels are index 82 here.
static
void
_world_delivery_open_water(void)
{
  NativeTerrainTile tile;
  u32 cell;
  u32 cells;
  u32 slot;

  for(slot = 0; slot < 240U; slot++)
    {
      if(native_terrain_get(&g_TILE_BANK, g_TILE_SOURCE[slot], &tile) &&
         (tile.words == NULL) && (tile.coverage == NULL))
        break;
    }

  _require(slot < 240U, "wet WORLD has a real uncovered tile");
  cells = ((u32)gLevel.lw * gLevel.lh);
  for(cell = 0; cell < cells; cell++)
    {
      gLevel.grid[cell * 2U] = (u8)slot;
      gLevel.grid[(cell * 2U) + 1U] = WorldDelivery_WET_BIT;
    }
}


static
void
_world_delivery_wet_handoff_at(int level_, s32 camera_y_, int initial_, int rise_)
{
  const u16 *pixels;
  s32 surface;
  s32 y;
  u32 step;
  u32 shore_index = (initial_ ? WorldDelivery_AUTHORED_SHORE_INDEX : WorldDelivery_HAZARD_INDEX);
  u32 expected;
  u32 boundary;

  player_begin_run();
  LevelResetRunScore();
  _require(_level_prepare_assets(level_) >= 0,
           "wet WORLD delivery loads authored water and tile owners");
  // The shoreline checks read the first physical page.
  EventSetNativeAccelerationGate(0);
  _require(g_NATIVE_HW_READY && !g_PAINTER_LEASE && gLevel.hasWater,
           "wet WORLD delivery starts with ordinary hardware");
  if(!initial_)
    _world_delivery_open_water();

  EventClearNativeActors();
  gLevel.skyOrbFlag = 0;
  if(initial_)
    {
      LevelCommitWaterSurface();
      camera_y_ = (FIXTOI(gLevel.waterY) - WorldDelivery_CENTERED_SURFACE_Y);
    }
  _level_rebase_camera((initial_ ? WorldDelivery_LEFT_PHASE : 0), camera_y_);
  player_relocate(WorldDelivery_HERO_X, (sCamY + WorldDelivery_HERO_BOTTOM));
  if(!initial_)
    {
      gLevel.water_base = ITOFIX(((sCamY + (GAME_VIEW_H / 2)) - WATER_SURFACE_OFFSET_PIXELS));
      LevelCommitWaterSurface();
    }
  surface = (FIXTOI(gLevel.waterY) - sCamY);
  _require((surface > 0) && ((surface + 1) < GAME_VIEW_H),
           "live surface and next row are inside the handoff view");
  if(initial_)
    {
      _require(sCamY >= (FIXTOI(g_WATER_INITIAL_BASE) - NativeHw_VIEW_ROWS),
               "WORLD71 handoff uses an INITIAL terrain seed");
      _level_seed_native_terrain(0);
    }
  else
    _require(sCamY < (FIXTOI(g_WATER_INITIAL_BASE) - GAME_VIEW_H),
             "WORLD35 live surface crosses a view that cold-seeds dry");
  for(step = 0; step <= g_TILE_PALETTE.duration; step++)
    NativePaletteStep(&g_TILE_PALETTE, 1);

  // The cold INITIAL seed wets equality; rising water leaves the new
  // surface dry. WORLD35 instead starts with a dry BACKGROUND seed.
  if(rise_)
    {
      s32 base = gLevel.water_base;

      gLevel.water_base += ITOFIX(WorldDelivery_TIDE_STEP);
      (void)_world_delivery_paint(WorldDelivery_GLYPH_HIDDEN_Y, 1);
      gLevel.water_base = base;
    }
  boundary = (shore_index | ((initial_ && !rise_) ? WorldDelivery_WET_BIT : 0U));
  pixels = _world_delivery_paint(WorldDelivery_GLYPH_HIDDEN_Y, 1);
  _require((_world_delivery_pixel(pixels, 0, surface) == LevelNativePaletteColor(boundary)) &&
           (_world_delivery_pixel(pixels, 0, (surface + 1)) ==
            LevelNativePaletteColor((shore_index | WorldDelivery_WET_BIT))),
           "ordinary hardware delivers the authored surface and submerged row");
  g_COMPLETION_PHASE = 2;
  pixels = _world_delivery_paint(WorldDelivery_GLYPH_HIDDEN_Y, 0);
  for(y = surface; y <= (surface + 1); y++)
    {
      expected = ((y == surface) ? boundary : (shore_index | WorldDelivery_WET_BIT));
      _world_delivery_check_index(pixels, 0, y, expected);
    }

  if(initial_)
    {
      if(!rise_)
        _world_delivery_shore_round_trip(surface, shore_index);
      _world_delivery_wet_left_edge(surface, shore_index);
    }

  LevelExit();
}


// Every pixel of the FC square is the hazard fill under an all-key tile;
// the columns beside it keep the open background.
static
void
_world_delivery_check_tile_command(const u16 *pixels_, const char *label_)
{
  s32 left = (WorldDelivery_TILE_X - 4);
  s32 x;
  s32 y;
  u32 index;
  u16 base;

  for(y = WorldDelivery_TILE_Y; y < (WorldDelivery_TILE_Y + WorldDelivery_TILE_SIZE); y++)
    {
      base = LevelNativePaletteColor(_level_background_index((sCamY + y)));
      _require((_world_delivery_pixel(pixels_, (left - 1), y) == base) &&
               (_world_delivery_pixel(pixels_, (left + WorldDelivery_TILE_SIZE), y) == base),
               label_);
      for(x = left; x < (left + WorldDelivery_TILE_SIZE); x++)
        _require((native_nibble_index(&g_NATIVE_NIBBLE,
                                      (EventNativePageOrigin() + (84U * (u32)y) + ((u32)x / 4U)),
                                      ((u32)x & 3U), &index) == NativeNibbleStatus_OK) &&
                 (index == WorldDelivery_HAZARD_INDEX) &&
                 (_world_delivery_pixel(pixels_, x, y) ==
                  LevelNativePaletteColor(WorldDelivery_HAZARD_INDEX)),
                 label_);
    }
}


// An ordinary hardware WORLD frame cannot show an FC repaint: that paint and
// every later one that still sees the replicated square stay indexed.
static
void
_world_delivery_tile_command(void)
{
  const u16 *pixels;

  _world_delivery_load();
  _require(!g_LEVEL_DESTINATION_FOREGROUND && (sCamX == 0) && (sCamY == 0),
           "FC fixture starts on an ordinary dry hardware view");
  (void)_world_delivery_paint(WorldDelivery_GLYPH_HIDDEN_Y, 1);
  BulletsAppendNativeTile(WorldDelivery_OPEN_TILE, WorldDelivery_TILE_X, WorldDelivery_TILE_Y);
  pixels = _world_delivery_paint(WorldDelivery_GLYPH_HIDDEN_Y, 0);
  _world_delivery_check_tile_command(pixels, "visible FC routes its WORLD paint to the indexed square");
  // The next simulation step retires the settled command list.
  BulletsShutdown();
  pixels = _world_delivery_paint(WorldDelivery_GLYPH_HIDDEN_Y, 0);
  _world_delivery_check_tile_command(pixels, "the FC square stays indexed while it remains in view");
  LevelExit();
}


// Pause demotes the dry painter for its pending image; the first paint after
// it re-admits the lease, and the held software image equals that hardware.
static
void
_world_delivery_painter_pause(void)
{
  const u16 *fresh;
  int detail = GameGetDetail();
  u32 step;

  GameSetDetail(0);
  player_begin_run();
  LevelResetRunScore();
  _require(_level_prepare_assets(WorldDelivery_PAINTER_LEVEL) >= 0,
           "painter WORLD delivery loads its native owners");
  if((gGame.sc.sc_DisplayType == DI_TYPE_NTSC) ||
     (gGame.sc.sc_DisplayType == DI_TYPE_PAL1))
    {
      _require(g_PAINTER_LEASE && g_PAINTER_ACTIVE, "supported painter WORLD admits its dry lease");
      EventClearNativeActors();
      memset(gLevel.grid, WorldDelivery_OPEN_TILE, ((size_t)gLevel.lw * gLevel.lh * 2U));
      memset(g_PAINTER_CACHE_REFS, 0, sizeof(g_PAINTER_CACHE_REFS));
      gLevel.skyOrbFlag = 0;
      _level_rebase_camera(0, 0);
      player_relocate(WorldDelivery_HERO_X, WorldDelivery_HERO_BOTTOM);
      for(step = 0; step <= g_TILE_PALETTE.duration; step++)
        NativePaletteStep(&g_TILE_PALETTE, 1);
      // The controlled grid replaces the authored view before any paint.
      _level_seed_native_terrain(0);
      (void)_world_delivery_paint(WorldDelivery_GLYPH_HIDDEN_Y, 1);
      _require(g_PAINTER_ACTIVE, "painter WORLD paints through its lease");
      g_NATIVE_PAUSE_PENDING = 1;
      g_NATIVE_PAUSE_REQUEST_GENERATION = LevelGeneration();
      _require(GameNativePausePending(), "painter fixture requests the native pause image");
      (void)_world_delivery_paint(WorldDelivery_GLYPH_HIDDEN_Y, 0);
      _require(!g_PAINTER_ACTIVE, "pending pause demotes the painter");
      (void)_world_delivery_paint(WorldDelivery_GLYPH_HIDDEN_Y, 0);
      _require(!g_PAINTER_ACTIVE, "painter stays demoted while the pause is pending");
      g_LEVEL_DRAW_GROUP = gGame.sc.sc_ScreenGroup;
      g_LEVEL_DRAW_SLOT = gGame.sc.sc_curScreen;
      g_NATIVE_PAUSE_PENDING = 0;
      fresh = _world_delivery_paint(WorldDelivery_GLYPH_HIDDEN_Y, 1);
      _require(g_PAINTER_ACTIVE && g_PAINTER_LEASE, "resumed paint re-admits the painter");
      _world_delivery_held(fresh);
    }

  LevelExit();
  GameSetDetail(detail);
}


static
void
_native_world_delivery_smoke(void)
{
  const u16 *fresh;

  _world_delivery_load();
  g_MESSAGE_Y = WorldDelivery_GLYPH_Y;
  LevelStep();
  _require(g_NATIVE_HW_FRAME && (g_NATIVE_RECORD_PAGES[g_NATIVE_RECORD_PAGE].count != 0U),
           "first ordinary WORLD paint has a hardware packet and real R records");
  fresh = _world_delivery_draw();
  _require(_world_delivery_ink(fresh, WorldDelivery_GLYPH_Y, WorldDelivery_GLYPH_END_Y) != 0U,
           "ordinary WORLD draws the live message over open terrain");
  _require(_world_delivery_ink(fresh, WorldDelivery_GLYPH_END_Y, GAME_VIEW_H) != 0U,
           "ordinary WORLD draws the current hero outside the message band");
  _require(_world_delivery_ink(fresh, GAME_VIEW_H, GAME_SCREEN_H) != 0U,
           "ordinary WORLD draws a visible HUD");
  _world_delivery_held(fresh);
  _require(_present_frame() >= 0, "WORLD delivery rotates before the next logical paint");
  fresh = _world_delivery_paint(WorldDelivery_GLYPH_HIDDEN_Y, 1);
  _require(_world_delivery_ink(fresh, WorldDelivery_GLYPH_Y, WorldDelivery_GLYPH_END_Y) == 0U,
           "fresh ordinary hardware paint restores open terrain instead of replaying the message");
  fresh = _world_delivery_paint(WorldDelivery_GLYPH_Y, 1);
  _require(_world_delivery_ink(fresh, WorldDelivery_GLYPH_Y, WorldDelivery_TALLY_START_Y) != 0U,
           "immediately preceding hardware paint publishes a live message before tally");
  g_COMPLETION_PHASE = 2;
  fresh = _world_delivery_paint(WorldDelivery_GLYPH_HIDDEN_Y, 0);
  _require(_world_delivery_ink(fresh, WorldDelivery_GLYPH_Y, WorldDelivery_TALLY_START_Y) == 0U,
           "indexed tally handoff does not resurrect the prior hardware message");
  _require(_world_delivery_ink(fresh, WorldDelivery_TALLY_START_Y, WorldDelivery_GLYPH_END_Y) != 0U,
           "late tally glyphs remain visible on the indexed path");
  LevelExit();
  _world_delivery_wet_handoff_at(WorldDelivery_WET_LEVEL, WorldDelivery_WET_CAMERA_Y, 0, 0);
  _world_delivery_wet_handoff_at(WorldDelivery_INITIAL_WET_LEVEL, 0, 1, 0);
  _world_delivery_wet_handoff_at(WorldDelivery_INITIAL_WET_LEVEL, 0, 1, 1);
  _world_delivery_tile_command();
  _world_delivery_painter_pause();
  kprintf("SMOKE world delivery complete\n");
}
