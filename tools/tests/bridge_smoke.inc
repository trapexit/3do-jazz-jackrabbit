// Hash-bound FILE0001.EXE8:0134..0598 and all35 original movement28 placements.
// Geometry constants use the original segment11 sine bytes at file offset236784,
// not the production helper. Pixel hashes composite original SPRITES/MAINCHAR
// indices (key254) in piece0..last order using original BLOCKS RGB6 >> 1, then
// FNV1a the RGB555 words in screen-row order on a black320x200 canvas.
// The direct-entry endpoint applies (RGB6 * 248) >> 8 before RGB555 packing;
// the blocking restore's final write uses the original RGB6 unchanged.

static void _smoke_request_pause(u32 buttons_);


static
void
_bridge_smoke_resume(void)
{
  u32 tick = EventNativeTick();

  _require(GameIsPaused(), "bridge resume begins in real shell pause");
  gGame.padButtons = ControlStart;
  gGame.padPressed = ControlStart;
  _advance_game();
  _require(!GameIsPaused() && (EventNativeTick() == tick),
           "real Start resumes bridge scene without admitting a WORLD frame");
  gGame.padButtons = 0;
  gGame.padPressed = 0;
}


typedef struct BridgeSmokeMap
  {
    int level;
    int type;
    int pieces;
    int spacing;
    int height;
    int sprite;
    int geometry;
    int placements;
    int cells[6][2];
    u32 rest_pixels;
    u32 bent_pixels;
    u32 entry_rest_pixels;
  } BridgeSmokeMap;

static const BridgeSmokeMap g_BRIDGE_SMOKE_MAPS[] =
  {
    { 0, 27, 20, 2, 10, 38, 0, 3, { { 91, 15 }, { 101, 15 }, { 218, 17 } }, 336155373U, 1920094601U, 3240355869U },
    { 1, 27, 20, 2, 10, 38, 0, 3, { { 91, 15 }, { 101, 15 }, { 218, 17 } }, 336155373U, 1920094601U, 3240355869U },
    { 2, 27, 20, 2, 10, 38, 0, 5, { { 41, 21 }, { 88, 15 }, { 97, 15 }, { 107, 15 }, { 169, 33 } }, 336155373U, 1920094601U, 3240355869U },
    { 39, 1, 24, 2, 11, 26, 1, 3, { { 7, 16 }, { 57, 10 }, { 58, 21 } }, 2454126725U, 2479521509U, 2825099269U },
    { 40, 1, 24, 2, 11, 26, 1, 4, { { 9, 35 }, { 17, 35 }, { 53, 62 }, { 70, 62 } }, 2454126725U, 2479521509U, 2825099269U },
    { 41, 41, 12, 4, 16, 25, 2, 3, { { 30, 29 }, { 37, 29 }, { 79, 21 } }, 1628638397U, 3042102629U, 1367222949U },
    { 42, 41, 12, 4, 16, 25, 2, 3, { { 7, 19 }, { 14, 19 }, { 14, 24 } }, 1628638397U, 3042102629U, 1367222949U },
    { 47, 120, 12, 2, 34, 157, 3, 1, { { 3, 18 } }, 1563310677U, 916867431U, 3987566753U },
    { 56, 6, 20, 2, 10, 34, 0, 6, { { 26, 63 }, { 47, 50 }, { 61, 50 }, { 234, 37 }, { 243, 34 }, { 245, 39 } }, 3530790085U, 1773815545U, 2162145629U },
    { 57, 6, 20, 2, 10, 34, 0, 4, { { 2, 62 }, { 11, 62 }, { 20, 62 }, { 27, 62 } }, 3530790085U, 1773815545U, 2162145629U }
  };

static const s8 g_BRIDGE_SMOKE_LIMITS[4][24] =
  {
    { 0, 1, 3, 4, 5, 7, 8, 8, 9, 9, 9, 9, 9, 8, 7, 6, 5, 4, 2, 1 },
    { 0, 4, 8, 11, 15, 18, 21, 24, 26, 28, 29, 29, 29, 29, 28, 26, 24, 22, 19, 16, 12, 9, 5, 1 },
    { 0, 1, 3, 5, 6, 6, 6, 6, 5, 3, 2, 0 },
    { 0, 2, 4, 5, 7, 7, 7, 7, 6, 4, 2, 0 }
  };

static const s8 g_BRIDGE_SMOKE_BENT[4][24] =
  {
    { 0, 1, 3, 4, 5, 6, 7, 8, 8, 9, 9, 9, 8, 7, 6, 5, 4, 3, 2, 0 },
    { 0, 4, 8, 11, 15, 18, 21, 24, 26, 27, 28, 29, 28, 27, 26, 24, 22, 19, 16, 14, 10, 7, 4, 0 },
    { 0, 1, 3, 4, 5, 6, 6, 5, 4, 3, 2, 0 },
    { 0, 2, 4, 5, 6, 7, 7, 6, 5, 3, 2, 0 }
  };
static
EventBridge *
_bridge_smoke_state(int index_)
{
  NativeActor actor;

  _require(EventReadNative((u32)index_, &actor) && (actor.record[4] == 28),
           "bridge geometry belongs to an occupied ordinary native slot");
  _require(actor.record[27] < EVENT_BRIDGE_OWNERS,
           "bridge byte27 selects one of the original four owners");
  return &g_EVENT_BRIDGES[actor.record[27]];
}


static
s32
_bridge_smoke_top(int index_)
{
  NativeActor actor;

  _require(EventReadNative((u32)index_, &actor), "bridge native TOP resolves");
  return actor.y;
}



static
s32
_bridge_smoke_x(int index_, int piece_)
{
  NativeActor actor;

  _require(EventReadNative((u32)index_, &actor), "bridge native quarter-X resolves");
  return ((actor.x + ((piece_ - 1) * actor.record[24])) * EVENT_QUARTER_PIXELS +
          PLAYER_BODY_HALF_WIDTH);
}


static
void
_bridge_smoke_step(int index_, s32 x_, s32 y_)
{
  g_EVENT_NATIVE_STEPS = 1;
  g_EVENT_BRIDGE_SUPPORT = 0;
  _move_native_bridge(index_, x_, y_);
  _native_snapshot(index_, _native_animation(index_), 0);
}


enum
  {
    BridgeSmoke_STRIDE = 84,
    BridgeSmoke_WORLD_WORDS = (BridgeSmoke_STRIDE * GAME_VIEW_H),
    BridgeSmoke_HUD_WORDS = (BridgeSmoke_STRIDE * (GAME_SCREEN_H - GAME_VIEW_H)),
    BridgeSmoke_SAVE_WORDS = (2 * (BridgeSmoke_WORLD_WORDS + BridgeSmoke_HUD_WORDS))
  };

static
void
_bridge_smoke_canvas(u16 *saved_, u32 origin_, u32 words_, int restore_)
{
  u16 *low = (g_NATIVE_NIBBLE.shadow + origin_);
  u16 *high = (g_NATIVE_NIBBLE.high + origin_);
  u32 bytes = (words_ * sizeof(u16));
  u32 i;

  if(restore_)
    {
      memcpy(low, saved_, bytes);
      memcpy(high, saved_ + words_, bytes);
      return;
    }
  memcpy(saved_, low, bytes);
  memcpy(saved_ + words_, high, bytes);
  // Black is source index31 (LOW4=f, HIGH4=1); index0 is white.
  memset(low, 0xff, bytes);
  for(i = 0; i < words_; i++)
    high[i] = 0x1111U;
}


static
void
_bridge_smoke_pixels(int index_, const BridgeSmokeMap *map_, int bent_, u32 expected_)
{
  const EventSubmission *draw = &g_EVENT_SUBMISSIONS[index_];
  const EventBridge *bridge = _bridge_smoke_state(index_);
  EventBridge before = *bridge;
  EventRender render;
  u32 tick = g_EVENT_NATIVE_TICK;
  Bitmap *bitmap = gGame.sc.sc_Bitmaps[gGame.sc.sc_curScreen];
  const u32 *pixels = (const u32 *)bitmap->bm_Buffer;
  const u8 *record = (sAnimRaw + (sTypes[draw->type].animL * 64U));
  u16 sprite = record[7];
  const u8 *offset = (sSpriteOffsets + (sprite * 4U));
  s32 canvas_x = (16 + ReadU16(offset));
  s32 canvas_y = (32 + ReadU16(offset + 2));
  NativeNibble saved_view = g_NATIVE_NIBBLE;
  NativeNibbleRecordPage *saved_pages = g_NATIVE_RECORD_PAGES;
  u32 saved_page = g_NATIVE_RECORD_PAGE;
  int saved_pass = g_NATIVE_QUEUE_PASS;
  u32 origin = EventNativePageOrigin();
  u32 saved_bytes = ((BridgeSmoke_SAVE_WORDS * sizeof(u16)) +
                     sizeof(NativeNibbleRecordPage));
  u16 *saved;
  u16 *owned = NULL;
  NativeNibbleRecordPage *page;
  Err graphics_error;
  u32 hash = 2166136261U;
  u32 word;
  u32 color;
  int piece;
  int x;
  int y;
  int reported = 0;

  _require((sprite <= g_EVENT_SPRITE_LIMIT) && (sprite == bridge->sprite),
           "bridge canvas uses original snapshot type's raw first sprite");
  _require(!g_NATIVE_FRAME_PAINTING && !g_NATIVE_RECORDING &&
           (origin >= BridgeSmoke_HUD_WORDS) &&
           ((origin + BridgeSmoke_WORLD_WORDS) <= NativeNibble_HIGH_WORDS) &&
           (LevelNativePaletteColor(31) == 0U),
           "bridge canvas owns disjoint world and HUD extents with black index31");
  // Borrow startup-owned hardware scratch outside a frame. Rebuild its encoded
  // panel and auxiliary caches before returning to subsequent level scenes.
  saved = (u16 *)g_PAIR_SURFACE;
  if(saved == NULL)
    {
      // Painter levels have no resident hardware scratch; lease the same
      // bounded VRAM extent only for this isolated draw-only canvas.
      owned = (u16 *)AllocMem(NativeHw_SCRATCH_BYTES, MEMTYPE_VRAM);
      saved = owned;
    }
  _require((saved != NULL) && (saved_bytes <= NativeHw_SCRATCH_BYTES),
           "bridge isolated plane and record storage");
  page = (NativeNibbleRecordPage *)(saved + BridgeSmoke_SAVE_WORDS);
  page->count = 0;
  _bridge_smoke_canvas(saved, origin, BridgeSmoke_WORLD_WORDS, 0);
  _bridge_smoke_canvas(saved + (2 * BridgeSmoke_WORLD_WORDS), 0, BridgeSmoke_HUD_WORDS, 0);
  // Move the probe camera, not the original 8:050b ordered submissions.
  render.bitmap = bitmap->bm.n_Item;
  render.cam_x = (((s16)draw->x * EVENT_QUARTER_PIXELS) - canvas_x);
  render.cam_y = ((s16)draw->y - canvas_y);
  render.role = 0U;
  render.queue_flags = 0U;
  _require((native_nibble_begin(&g_NATIVE_NIBBLE, (u16)origin, render.cam_x, render.cam_y) ==
              NativeNibbleStatus_OK) &&
           (native_nibble_terrain(&g_NATIVE_NIBBLE, NativeNibbleTerrain_NORMAL, 0) ==
              NativeNibbleStatus_OK),
           "bridge snapshot and indexed canvas use the same sprite view");
  g_NATIVE_RECORD_PAGES = page;
  g_NATIVE_RECORD_PAGE = 0;
  g_NATIVE_QUEUE_PASS = (draw->flags & 128U);
  g_NATIVE_FRAME_PAINTING = 1;
  g_NATIVE_RECORDING = 1;
  LevelBeginIndexedList(&render.list, render.bitmap);
  _append_generic_event(&render, index_);
  LevelEndIndexedList(&render.list);
  g_NATIVE_RECORDING = 0;
  g_NATIVE_FRAME_PAINTING = 0;
  g_NATIVE_QUEUE_PASS = saved_pass;
  g_NATIVE_RECORD_PAGE = saved_page;
  g_NATIVE_RECORD_PAGES = saved_pages;
  _require((int)page->count == map_->pieces, "native bridge publishes one record per piece");
  for(piece = 0; piece < map_->pieces; piece++)
    {
      y = (canvas_y + (bent_ ? g_BRIDGE_SMOKE_BENT[map_->geometry][piece] : 0));
      if(!reported &&
         ((page->records[piece].destination !=
           (origin + (y * BridgeSmoke_STRIDE) + (canvas_x / 4) + (piece * map_->spacing))) ||
          ((page->records[piece].width & NativeNibble_RECORD_VALID) == 0U) ||
          ((page->records[piece].height & NativeNibble_RECORD_HEIGHT_MASK) != map_->height)))
        {
          kprintf("BRIDGE REC level=%d piece=%d\n", map_->level, piece);
          kprintf(" got=%u expected=%u\n", (unsigned)page->records[piece].destination,
                  (unsigned)(origin + (y * BridgeSmoke_STRIDE) + (canvas_x / 4) +
                             (piece * map_->spacing)));
          kprintf(" width=%u height=%u\n", (unsigned)page->records[piece].width,
                  (unsigned)page->records[piece].height);
          kprintf(" expected-height=%d bent=%d\n", map_->height, bent_);
          reported = 1;
        }
      _require((page->records[piece].destination ==
                (origin + (y * BridgeSmoke_STRIDE) + (canvas_x / 4) + (piece * map_->spacing))) &&
               ((page->records[piece].width & NativeNibble_RECORD_VALID) != 0U) &&
               ((page->records[piece].height & NativeNibble_RECORD_HEIGHT_MASK) == map_->height),
               "native bridge records retain original piece order and raw height");
    }

  // Exercise actual CEL scanout from the complete isolated indexed canvas.
  memset(bitmap->bm_Buffer, 0xff, (GAME_SCREEN_W * GAME_SCREEN_H * 2));
  _require(SetClipHeight(render.bitmap, GAME_SCREEN_H) >= 0, "bridge display clip");
  _require(_level_present_full_history(&graphics_error, render.bitmap, 0) == NativePresentStatus_OK,
           "bridge indexed canvas presents through the native CEL path");
  _bridge_smoke_canvas(saved, origin, BridgeSmoke_WORLD_WORDS, 1);
  _bridge_smoke_canvas(saved + (2 * BridgeSmoke_WORLD_WORDS), 0, BridgeSmoke_HUD_WORDS, 1);
  g_NATIVE_NIBBLE = saved_view;
  for(y = 0; y < GAME_SCREEN_H; y++)
    {
      for(x = 0; x < GAME_SCREEN_W; x++)
        {
          word = pixels[(((y / 2) * GAME_SCREEN_W) + x)];
          color = (((y & 1) != 0) ? word : (word >> 16));
          hash = ((hash ^ (color & 0x7fffU)) * 16777619U);
        }
    }

  _require(hash == expected_, "native bridge piece painter matches original-source RGB15 canvas");
  _require((memcmp(&before, bridge, sizeof(before)) == 0) && (tick == g_EVENT_NATIVE_TICK),
           "bridge drawing cannot advance deformation or native time");
  if(owned != NULL)
    FreeMem(owned, NativeHw_SCRATCH_BYTES);
  else if(g_NATIVE_HW_READY)
    {
      // Panel encoding stages its planes at the start of the warmed terrain
      // cache, and the canvas overwrote the pair arena and aux orb masks.
      // Retire every packed tile (the epoch change also drops strips and the
      // plan) and the orb cache so later WORLD draws re-encode their sources.
      native_hw_scratch(&g_NATIVE_HW, g_PAIR_SURFACE);
      _require(native_tile8_invalidate(&g_NATIVE_HW.tiles) == NativeTile8Status_OK,
               "bridge scratch restore retires warmed terrain cache");
      g_NATIVE_HW.orb_cache_valid = 0;
    }
}


static
void
_bridge_smoke_edges(int index_)
{
  EventBridge *bridge = _bridge_smoke_state(index_);
  EventBridge rest;
  s32 base = _bridge_smoke_top(index_);
  s32 left = _bridge_smoke_x(index_, 1);
  s32 right = _bridge_smoke_x(index_, bridge->last);
  s32 player_y;

  player_relocate((left - 64), (base - 64));
  _smoke_request_pause(0);
  _require(GameIsPaused(), "bridge snapshot follows real Start pause-entry frame");
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  rest = *bridge;
  PlayerInit(&sPlayer, gLevel.startX, gLevel.startY);
  player_relocate(left, (base + 2));
  player_y = sPlayer.y;
  _require(GameIsPaused(), "direct bridge consumer runs in actual shell pause");
  EventUpdate(left, (base + 2));
  (void)BulletsUpdate();
  LevelEndNativeTick();
  _move_native_bridge(index_, left, (base + 2));
  _require((EventNativeSteps() == 0U) &&
           (memcmp(&rest, bridge, sizeof(rest)) == 0) && (sPlayer.y == player_y),
           "paused zero-native-step bridge update changes neither pieces nor rider");
  _bridge_smoke_resume();
  _bridge_smoke_step(index_, (left - 32), (base + 2));
  _require(!g_EVENT_BRIDGE_SUPPORT, "bridge left strict-width endpoint releases rider");
  _bridge_smoke_step(index_, left, (base + 1));
  _require(!g_EVENT_BRIDGE_SUPPORT, "native bridge foot exactly at piece top is excluded");
  _bridge_smoke_step(index_, left, ((base + bridge->height) + 2));
  _require(!g_EVENT_BRIDGE_SUPPORT, "masked CEL extra row is not native collision height");
  _bridge_smoke_step(index_, left, ((base + bridge->height) + 1));
  _require(g_EVENT_BRIDGE_SUPPORT && (bridge->pressed == 1),
           "native bridge includes its raw-header height endpoint");
  _require(sPlayer.onGround && (sPlayer.dy == 0) &&
           (sPlayer.y == ITOFIX(bridge->y[1] + 2)),
           "native bridge contact snaps player top by minus30 and cancels fall");
  *bridge = rest;
  _bridge_smoke_step(index_, right, (base + 2));
  _require(g_EVENT_BRIDGE_SUPPORT && (bridge->pressed == bridge->last),
           "native bridge rightmost tested piece supports the rider");
  *bridge = rest;
  _bridge_smoke_step(index_, (right + 4), (base + 2));
  _require(!g_EVENT_BRIDGE_SUPPORT, "one quarter beyond final piece releases rider");
  *bridge = rest;
}


static
void
_bridge_smoke_bend(int index_, const BridgeSmokeMap *map_)
{
  EventBridge *bridge = _bridge_smoke_state(index_);
  s32 base = _bridge_smoke_top(index_);
  int center = (bridge->last / 2);
  s32 x = _bridge_smoke_x(index_, center);
  s32 depth;
  int i;

  player_relocate(x, (base + 2));
  for(i = 0; i < 32; i++)
    _bridge_smoke_step(index_, x, FIXTOI(sPlayer.y));
  _require(bridge->pressed == center, "native central load retains its actual piece index");
  for(i = 0; i <= bridge->last; i++)
    _require((bridge->y[i] - base) == g_BRIDGE_SMOKE_BENT[map_->geometry][i],
             "bridge left and asymmetric right sine ramps match original integer geometry");
  _bridge_smoke_pixels(index_, map_, 1, map_->bent_pixels);
  depth = bridge->y[center];
  g_EVENT_NATIVE_HALF = 0;
  _bridge_smoke_step(index_, (x - 1024), (base - 64));
  _require(bridge->y[center] == depth, "bridge release waits for current e200 gate");
  g_EVENT_NATIVE_HALF = 1;
  _bridge_smoke_step(index_, (x - 1024), (base - 64));
  _require(bridge->y[center] == (depth - 1), "bridge release rises exactly one native pixel");
  for(i = 0; i < 32; i++)
    _bridge_smoke_step(index_, (x - 1024), (base - 64));
  _require(bridge->pressed == 0, "unloaded original bridge clears its bending owner");
  for(i = 0; i <= bridge->last; i++)
    _require(bridge->y[i] == base, "released original bridge returns every piece to native top");
}


static
void
_bridge_smoke_jump_pause_death(int index_)
{
  EventBridge *bridge = _bridge_smoke_state(index_);
  s32 base = _bridge_smoke_top(index_);
  s32 x = _bridge_smoke_x(index_, (bridge->last / 2));
  EventBridge before;
  u32 tick;
  s32 y;

  PlayerInit(&sPlayer, gLevel.startX, gLevel.startY);
  player_relocate(x, (base + 2));
  _bridge_smoke_step(index_, x, (base + 2));
  _smoke_request_pause(0);
  _require(GameIsPaused(), "rider snapshot follows real Start pause-entry frame");
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  before = *bridge;
  tick = g_EVENT_NATIVE_TICK;
  EventUpdate(x, FIXTOI(sPlayer.y));
  (void)BulletsUpdate();
  LevelEndNativeTick();
  gGame.padPressed = 0;
  _advance_game();
  LevelDraw();
  LevelDraw();
  _require((EventNativeSteps() == 0U) &&
           (memcmp(&before, bridge, sizeof(before)) == 0) && (tick == g_EVENT_NATIVE_TICK),
           "paused shell preserves native bridge and rider simulation");
  _bridge_smoke_resume();
  y = sPlayer.y;
  _wa_input(ControlA);
  _wa_input(ControlA);
  _require((sPlayer.dy < 0) && (sPlayer.y < y) && !sPlayer.onGround,
           "real bridge rider jumps through production LevelStep");
  _require(!g_EVENT_BRIDGE_SUPPORT, "native bridge does not recapture a departing jump");
  player_relocate(x, (base + 2));
  player_kill();
  y = sPlayer.y;
  _bridge_smoke_step(index_, x, (base + 2));
  _require(!g_EVENT_BRIDGE_SUPPORT && (sPlayer.y == y),
           "native bridge releases dead rider without moving death pose");
}


static
void
_check_native_bridges(void)
{
  const BridgeSmokeMap *map;
  const EventBridge *bridge;
  NativeActor actor;
  s32 base;
  u32 cell;
  u32 type;
  int m;
  int i;
  int index;
  int piece;
  int found;
  int total = 0;

  _require(EVENT_BRIDGE_OWNERS == 4, "native bridge cache has exactly four live owners");
  for(m = 0; m < (int)(sizeof(g_BRIDGE_SMOKE_MAPS) / sizeof(g_BRIDGE_SMOKE_MAPS[0])); m++)
    {
      map = &g_BRIDGE_SMOKE_MAPS[m];
      _wa_open(map->level);
      found = 0;
      for(cell = 0; cell < ((u32)gLevel.lw * gLevel.lh); cell++)
        {
          type = (gLevel.grid[(cell * 2U) + 1U] & 127U);
          if((type != 0U) && (sTypes[type].movement == 28))
            found++;
        }

      _require(found == map->placements, "complete JLV retains every original bridge cell");
      LevelExit();
      for(i = 0; i < map->placements; i++)
        {
          // Each authored cell is visited through real admission, not assigned
          // an invented fifth/sixth bridge cache owner or an eager world slot.
          _wa_open(map->level);
          cell = ((map->cells[i][1] * gLevel.lw) + map->cells[i][0]);
          _require((gLevel.grid[(cell * 2U) + 1U] & 127U) == (u32)map->type,
                   "bridge authored cell and original template identity are retained");
          index = _wa_admit_cell(cell);
          _require(EventReadNative((u32)index, &actor), "authored bridge native copy is live");
          bridge = _bridge_smoke_state(index);
          _require((g_EVENT_TEMPLATE_TYPE[index] == map->type) &&
                   (actor.home_x == (map->cells[i][0] * (TILE_SIZE / 4))) &&
                   (actor.home_y == (map->cells[i][1] * TILE_SIZE)),
                   "native bridge retains original grid-top and quarter-X home coordinates");
          _require((bridge->last == (map->pieces - 1)) && (bridge->height == map->height) &&
                   (bridge->sprite == map->sprite) && (actor.record[24] == map->spacing),
                   "bridge count, spacing, source sprite and raw collision height match original");
          base = actor.y;
          for(piece = 0; piece <= bridge->last; piece++)
            _require((bridge->y[piece] == base) &&
                     ((bridge->limit[piece] - base) == g_BRIDGE_SMOKE_LIMITS[map->geometry][piece]),
                     "initial native bridge piece and sine-deflection limit match primary bytes");
          _native_snapshot(index, _native_animation(index), 0);
          _require(NativePaletteActive(&g_TILE_PALETTE) && (g_TILE_PALETTE.progress == 0),
                   "direct bridge entry has not stepped its black restore");
          _bridge_smoke_pixels(index, map, 0, 952198597U);
          for(piece = 0; piece < 32; piece++)
            _level_step_exit_palette(0);
          _require(!NativePaletteActive(&g_TILE_PALETTE), "nonblocking bridge entry completes");
          _bridge_smoke_pixels(index, map, 0, map->entry_rest_pixels);

          // Exercise authored rest and bent art separately from WORLD's dimmer endpoint.
          NativePaletteRestore(&g_TILE_PALETTE, 31);
          for(piece = 0; piece < 32; piece++)
            _level_step_exit_palette(1);
          _require(!NativePaletteActive(&g_TILE_PALETTE), "blocking bridge art restore completes");
          _bridge_smoke_pixels(index, map, 0, map->rest_pixels);
          _bridge_smoke_edges(index);
          _bridge_smoke_bend(index, map);
          if((map->level == 0) && (i == 0))
            _bridge_smoke_jump_pause_death(index);
          total++;
          LevelExit();
        }
    }

  _require(total == 35, "all35 shipped native bridge placements exercised");
  kprintf("SMOKE native bridges35 geometry/collision/pixels/jump/death/pause PASS\n");
}
