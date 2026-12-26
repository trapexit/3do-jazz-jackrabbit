// Include after bonus.c, bonus_controls_smoke.inc and _require.
// Link bonus_native_history.c/native_history.c; no test-only production entry points.
// Oracle scatters original plane bytes independently into the four compact bands.
static
void
_smoke_bonus_context(void)
{
  NativeBonusContext context;
  NativeBonusContext saved;
  NativeBonusContextView view;
  u8 metadata[NativeBonusContext_SECTION_BYTES + 1];
  u8 *alias;
  u32 index;

  native_bonus_context_init(&context);
  native_bonus_context_get(&context, &view);
  _require((view.grid == 0x9dU) && (view.event == 0U) && (view.hole_event == NULL),
           "first ATTRACT retains original grid9D and RTM-cleared bank4 event0");
  native_bonus_context_episode(&context);
  native_bonus_context_get(&context, &view);
  _require((view.grid == 0xbbU) && (view.event == 0xc0U) &&
           (view.hole_event == context.main96),
           "startup EPISODE cache selects BB/C0 and the BSS MAIN96 owner");
  for(index = 0; index < 16; index++)
    _require(view.hole_event[index] == 0U, "startup MAIN96 is original RTM zero-tail");
  view.hole_event[6] = 11;
  native_bonus_context_episode(&context);
  _require(context.main96[6] == 11U, "episode reload does not reset mutable MAIN96");

  memset(metadata, 0, sizeof(metadata));
  memcpy(metadata, "BHT1", 4);
  metadata[4] = 1;
  metadata[5] = 31;
  metadata[6] = 192;
  metadata[16] = metadata[32] = 255;
  _require(native_bonus_context_world(&context, metadata, 40) == 0,
           "exact BHT1 world trailer installs persistent native owners");
  native_bonus_context_get(&context, &view);
  alias = view.hole_event;
  _require(alias == context.main96, "ordinary C0 and episode C0 have one mutable identity");
  alias[6] = 7;
  native_bonus_context_retain(&context, view.grid, view.event);
  native_bonus_context_episode(&context);
  native_bonus_context_get(&context, &view);
  _require((view.hole_event == alias) && (alias[6] == 7U) && (alias[8] == 255U),
           "WORLD to EPISODE preserves animation mutations in the shared descriptor");
  native_bonus_context_retain(&context, view.grid, 0);
  native_bonus_context_get(&context, &view);
  _require((view.event == 0U) && (view.hole_event == NULL) && (alias[6] == 7U),
           "Bonus collection retains hole zero without discarding MAIN mutations");
  native_bonus_context_episode(&context);
  native_bonus_context_get(&context, &view);
  _require((view.event == 192U) && (view.hole_event[6] == 7U),
           "actual episode writer restores C0 but never recopies its prototype");

  metadata[6] = 18;
  metadata[13] = 28;
  metadata[14] = 28;
  _require(native_bonus_context_world(&context, metadata, 40) == 0,
           "ordinary full-byte18 installs native sixteen-byte alias");
  native_bonus_context_get(&context, &view);
  _require((view.grid == 31U) && (view.event == 18U) &&
           (view.hole_event == context.ordinary) && (view.hole_event[5] == 28U),
           "ordinary alias uses native C54C plus event times16");
  view.hole_event[6] = 9;
  native_bonus_context_retain(&context, view.grid, view.event);
  native_bonus_context_get(&context, &view);
  _require(view.hole_event[6] == 9U, "reentry retains actual descriptor byte6");
  _require(native_bonus_context_world(&context, metadata, 40) == 0,
           "next real world load resets native postload prototypes once");
  _require(context.ordinary[6] == 28U, "world reload restores native animation cursor");
  saved = context;
  for(index = 0; index < sizeof(metadata); index++)
    {
      if(index == NativeBonusContext_SECTION_BYTES)
        continue;
      _require(native_bonus_context_world(&context, metadata, index) < 0,
               "BHT1 rejects missing truncated and trailing extents");
      _require(memcmp(&context, &saved, sizeof(context)) == 0,
               "rejected BHT1 cannot mutate the lifecycle owner");
    }

  metadata[4] = 2;
  _require(native_bonus_context_world(&context, metadata, 40) < 0, "BHT1 version is strict");
  metadata[4] = 1;
  metadata[7] = 1;
  _require(native_bonus_context_world(&context, metadata, 40) < 0, "BHT1 reserved is strict");
  metadata[7] = 0;
  metadata[0] = 'X';
  _require(native_bonus_context_world(&context, metadata, 40) < 0, "BHT1 magic is strict");
  metadata[0] = 'B';
  metadata[6] = 8;
  _require(native_bonus_context_world(&context, metadata, 40) < 0,
           "low event ID cannot carry a nonzero reserved ordinary alias");
  memset((metadata + 8), 0, 16);
  _require(native_bonus_context_world(&context, metadata, 40) == 0,
           "low event ID uses normal Bonus descriptors");
  native_bonus_context_get(&context, &view);
  _require((view.event == 8U) && (view.hole_event == NULL),
           "normal event8 deliberately has no retained MAIN alias");
  metadata[6] = 15;
  _require(native_bonus_context_world(&context, metadata, 40) == 0,
           "normal event15 also uses the actual Bonus descriptor bank");
  native_bonus_context_get(&context, &view);
  _require((view.event == 15U) && (view.hole_event == NULL),
           "normal event15 has no retained MAIN alias");
  metadata[6] = 255;
  _require(native_bonus_context_world(&context, metadata, 40) == 0,
           "full-byte FF uses original cleared post-world descriptor padding");
  native_bonus_context_get(&context, &view);
  _require((view.event == 255U) && (view.hole_event != NULL) &&
           (view.hole_event[6] == 0U),
           "FF is never masked into a low Bonus event ID");
  metadata[8] = 1;
  _require(native_bonus_context_world(&context, metadata, 40) < 0,
           "cleared original padding cannot carry a fabricated descriptor");
  metadata[8] = 0;
  metadata[6] = 192;
  _require(native_bonus_context_world(&context, metadata, 40) < 0,
           "BHT1 cannot encode diverging copies of ordinary and episode MAIN96");
}


static
void
_smoke_bonus_map_context(void)
{
  static const u8 GRID[3] =
    {
      31,
      0xbb,
      0x9d
    };
  static const u8 EVENT[3] =
    {
      255,
      192,
      0
    };
  NativeBonusContextView view;
  NativeBonusContextView saved;
  int saved_map = sMap;
  u32 map;

  saved.grid = sGrid[NativeBonusContext_HOLE_OFFSET];
  saved.event = sEventMap[NativeBonusContext_HOLE_OFFSET];
  saved.hole_event = g_BONUS_NATIVE_STATE.hole_event;
  for(map = 0; map < 30; map++)
    {
      view.grid = GRID[map % 3U];
      view.event = EVENT[map % 3U];
      view.hole_event = NULL;
      _load_bonus_map((int)map, &view);
      _require((sGrid[NativeBonusContext_HOLE_OFFSET] == view.grid) &&
               (sEventMap[NativeBonusContext_HOLE_OFFSET] == view.event),
               "all thirty physical map relocations retain full-byte WORLD EPISODE ATTRACT seeds");
      if(((map + 1U) % 5U) == 0U)
        kprintf("SMOKE native-history relocations=%u/30\n", (map + 1U));
    }

  _load_bonus_map(saved_map, &saved);
}


static
void
_smoke_bonus_graphics_routes(const u16 *saved_words_, const u16 *saved_high_)
{
  NativeBonusContext saved_context = g_NATIVE_BONUS_CONTEXT;
  int saved_mode = g_NATIVE_GRAPHICS_MODE;
  int saved_planet = g_NATIVE_PLANET_PENDING;
  u16 *words = _level_native_history_words();
  u16 *high = LevelNativeHistoryBonusHigh();
  u32 index;

  _require(!g_NATIVE_HISTORY_LIVE && !g_NATIVE_HISTORY_BOUND,
           "Bonus owns compact history while raw gameplay shadow is parked");
  _require(words == (u16 *)GameNativeHistoryStorage(),
           "Bonus borrows the protected compact LOW4 owner, never the reusable front");
  g_NATIVE_GRAPHICS_MODE = 2;
  g_NATIVE_PLANET_PENDING = 0;
  words[0] = 0xface;
  words[NativeHistory_WORDS - 1] = 0xbeef;
  high[0] = 0x19ab;
  high[3023] = 0xe35c;
  LevelNativeHistorySceneEnter(GS_GAMEOPTIONS);
  LevelNativeHistorySceneEnter(GS_SAVE);
  LevelNativeHistorySceneEnter(GS_LOAD);
  LevelNativeHistorySceneEnter(GS_SETUP);
  _require((words[0] == 0xfaceU) && (words[NativeHistory_WORDS - 1] == 0xbeefU) &&
           (high[0] == 0x19abU) && (high[3023] == 0xe35cU) &&
           (g_NATIVE_GRAPHICS_MODE == 2),
           "actual gameplay modal routes preserve physical mode2 history");
  LevelNativeHistorySceneEnter(GS_PLANET);
  LevelNativeHistorySceneEnter(GS_LEVEL);
  LevelNativeHistorySceneEnter(GS_BONUS);
  _require((words[0] == 0xfaceU) && (words[NativeHistory_WORDS - 1] == 0xbeefU) &&
           (high[0] == 0x19abU) && (high[3023] == 0xe35cU),
           "Planet direct3978 restore and following Bonus never invent a mode clear");
  LevelNativeHistorySceneEnter(GS_MENU);
  _require((words[0] == 0xfaceU) && (high[0] == 0x19abU),
           "mode1 menu announcement does not overwrite retained source bits");
  LevelNativeHistorySceneEnter(GS_BONUS);
  for(index = 0; index < NativeHistory_WORDS; index++)
    _require(words[index] == 0U, "real mode1 to mode2 clears every compact physical band");
  for(index = 0; index < 3024U; index++)
    _require(high[index] == 0U, "real mode1 to mode2 clears all three HIGH4 bands");
  _require(memcmp(&g_NATIVE_BONUS_CONTEXT, &saved_context, sizeof(saved_context)) == 0,
           "graphics clears and all route announcements never reset native bank hole owners");
  memcpy(words, saved_words_, NativeHistory_BYTES);
  memcpy(high, saved_high_, 6048);
  g_NATIVE_GRAPHICS_MODE = saved_mode;
  g_NATIVE_PLANET_PENDING = saved_planet;
}


static
void
_smoke_bonus_alias_state(const NativeBonusState *saved_)
{
  NativeBonusContext context;
  NativeBonusContextView view;
  NativeBonusStateInit init;
  u8 metadata[40];
  u32 animation;
  u8 count;

  for(animation = 0; animation < 32; animation++)
    {
      if(sAnims[((animation * 64U) + 6U)] >= 2U)
        break;
    }

  _require(animation < 32U, "real Bonus map has a multi-frame native animation");
  count = sAnims[((animation * 64U) + 6U)];
  memset(metadata, 0, sizeof(metadata));
  memcpy(metadata, "BHT1", 4);
  metadata[4] = 1;
  metadata[5] = 31;
  metadata[6] = 18;
  metadata[13] = (u8)animation;
  metadata[15] = 8;
  native_bonus_context_init(&context);
  _require(native_bonus_context_world(&context, metadata, sizeof(metadata)) == 0,
           "controlled native high-ID entry installs an actual mutable alias");
  native_bonus_context_get(&context, &view);
  sEventMap[NativeBonusContext_HOLE_OFFSET] = view.event;
  memset(&init, 0, sizeof(init));
  init.sine = saved_->sine;
  init.grid = sGrid;
  init.tiles = sTiles;
  init.anims = sAnims;
  init.poses = saved_->poses;
  init.event_map = sEventMap;
  init.events = sEvents;
  init.hole_event = view.hole_event;
  init.play_sound = saved_->play_sound;
  init.start_x = 10;
  init.start_y = 3;
  init.time_seconds = 600;
  init.difficulty = 3;
  bonus_native_state_init(&g_BONUS_NATIVE_STATE, &init);
  _require((g_BONUS_NATIVE_STATE.hole_event == view.hole_event) &&
           (view.hole_event[6] == 1U),
           "actual native preload advances the borrowed high-ID descriptor before projection");
  native_bonus_context_retain(&context, view.grid, view.event);
  bonus_native_state_init(&g_BONUS_NATIVE_STATE, &init);
  _require(view.hole_event[6] == ((count > 2U) ? 2U : 0U),
           "actual native reentry advances the same persistent animation byte again");
  g_BONUS_NATIVE_STATE = *saved_;
}


static s16 g_BONUS_REFERENCE_HORIZON[2];
// Independent source-byte oracle for the three retained HIGH4 bands only.
static u16 *g_BONUS_REFERENCE_HIGH;



static
void
_smoke_bonus_hidden_cache(const BonusNativeHistoryInit *init_, u8 *backup_)
{
  BonusNativeHistory synthetic;
  const u32 *header = (const u32 *)init_->metadata;
  u32 *records = (u32 *)(init_->metadata + header[4]);
  u8 *bank = (u8 *)(init_->metadata + header[5]);
  u8 original[5];
  const u16 *word;
  u32 slot;

  // Isolated synthetic mutation of target-owned metadata, never original files.
  // Borrow the existing reference-grid scratch; no second raw bank is acquired.
  memcpy(backup_, records, (91U * 32U));
  memcpy(original, (bank + 4), sizeof(original));
  for(slot = 0; slot < 91; slot++)
    records[((slot * 8U) + 7U)] = 0;
  records[0] = 1;
  records[1] = 1;
  records[2] = 1;
  records[3] = 1;
  records[4] = 4;
  records[5] = 5;
  records[6] = 0xfc10;
  records[7] = 1;
  bank[4] = 1;
  bank[5] = 2;
  bank[6] = 0x93;
  bank[7] = 0xe4;
  bank[8] = 0xad;
  init_->high[3023] = 0x5ac3;
  // The next atlas scratch region is a guard, not a fourth HIGH4 band.
  init_->high[3024] = 0x6db2;
  _require(bonus_native_history_init(&synthetic, init_) == 0,
           "synthetic one-quartet masked cache retains valid BNH1 ownership");
  word = native_history_const_word(init_->words, 0xfc10);
  _require((word != NULL) && (*word == 0xd432U),
           "raw cache includes deterministic nonzero data in all three uncovered planes");
  _require((init_->high[3023] == 0x5ac3U) && (init_->high[3024] == 0x6db2U),
           "FC10 raw cache upload never indexes beyond the three HIGH4 bands");
  records[6] = 0xb718;
  _require(bonus_native_history_init(&synthetic, init_) == 0,
           "same source cache quartet can be placed in the third retained band");
  _require((init_->high[2016] == 0xae90U) &&
           (*native_history_const_word(init_->words, 0xb718) == 0xd432U),
           "equal LOW4 quartet retains distinct original plane HIGH4 including uncovered planes");
  memcpy((bank + 4), original, sizeof(original));
  memcpy(records, backup_, (91U * 32U));
}


static
void
_smoke_bonus_scaled_zero_key(const BonusNativeHistoryInit *init_,
                             u8 *scratch_,
                             const NativeBonusState *saved_)
{
  BonusNativeHistory synthetic;
  BonusNativeHistoryInit input = *init_;
  const u32 *header = (const u32 *)init_->metadata;
  u32 *record = (u32 *)(init_->metadata + header[4] + (48U * 32U));
  u8 *bank = (u8 *)(init_->metadata + header[5]);
  u32 original[8];
  u8 original_pixel = bank[0];
  const u16 *word;

  // Controlled one-pixel plain source against a known all-index17 ground.
  // The stride128/key0 distinction is proved by original3:0600/0607 ->4:03d0.
  memcpy(original, record, sizeof(original));
  memset(scratch_, 0, 65536);
  memset((scratch_ + 65536), 17, 1024);
  input.grid = scratch_;
  input.tiles = (scratch_ + 65536);
  record[0] = 1;
  record[1] = 1;
  record[2] = 65535;
  record[3] = 1;
  record[4] = 0;
  record[5] = 0;
  record[7] = 2;
  _require(bonus_native_history_init(&synthetic, &input) == 0,
           "synthetic scaled source borrows bounded existing metadata and reference scratch");
  g_BONUS_NATIVE_STATE.actor_count = 1;
  g_BONUS_NATIVE_STATE.page = 1;
  g_BONUS_NATIVE_STATE.zoom = 600;
  g_BONUS_NATIVE_STATE.y_offset = 0;
  g_BONUS_NATIVE_STATE.actors[0].sprite = 48;
  g_BONUS_NATIVE_STATE.actors[0].repeat = 0;
  g_BONUS_NATIVE_STATE.actors[0].projection.x = 0;
  g_BONUS_NATIVE_STATE.actors[0].projection.y = 175;
  g_BONUS_NATIVE_STATE.actors[0].projection.depth = 89;
  bank[0] = 0;
  bonus_native_history_frame(&synthetic, &g_BONUS_NATIVE_STATE, 1);
  word = native_history_const_word(init_->words, 0x7c5c);
  _require((word != NULL) && (*word == 0x1111U),
           "scaled raw source0 leaves the physical ground unchanged");
  _require(init_->high[1008] == 0x1111U,
           "full-index17 ground survives the scaled raw zero source key");
  bank[0] = 128;
  bonus_native_history_frame(&synthetic, &g_BONUS_NATIVE_STATE, 1);
  _require(*word == 0U, "scaled raw source128 is an opaque VALUE, not the transparency key");
  _require(init_->high[1008] == 0x8888U,
           "opaque source128 carries HIGH4 eight rather than reconstituting index0 from LOW4");
  bank[0] = original_pixel;
  memcpy(record, original, sizeof(original));
  g_BONUS_NATIVE_STATE = *saved_;
}


static
void
_bonus_visible_reference_row(u32 *pixels_, u16 sprite_, s32 x_byte_, s32 y_)
{
  const u32 *record = (g_BONUS_NATIVE_HISTORY.records + (sprite_ * 8));
  const u8 *mask = (g_BONUS_NATIVE_HISTORY.bank + record[4]);
  u32 q;
  u32 plane;
  u32 rank = 0;
  u32 address;
  u32 x;
  u32 index;

  for(x = 0; x < GAME_SCREEN_W; x++)
    pixels_[x] = 0x8000;
  for(q = 0; q < record[3]; q++)
    {
      if(mask[q] == 0U)
        continue;
      address = ((u32)x_byte_ + ((94U + (q / record[0])) * 84U) + (q % record[0]));
      if((address / 84U) == (u32)y_)
        {
          for(plane = 0; plane < 4; plane++)
            {
              x = (((address % 84U) * 4U) + plane);
              if(((mask[q] & (1U << plane)) != 0U) && (x < GAME_SCREEN_W))
                {
                  index = g_BONUS_NATIVE_HISTORY.bank[(record[5] + (plane * record[2]) + rank)];
                  pixels_[x] = sPal[index];
                }
            }
        }

      rank++;
    }
}


static
void
_smoke_bonus_visible_order(const NativeBonusState *saved_)
{
  static const s16 DEPTHS[6] =
    {
      -1,
      89,
      90,
      91,
      90,
      32767
    };
  static const u16 EXPECTED[7] =
    {
      0,
      5,
      3,
      2,
      4,
      6,
      1
    };
  static const s16 BYTE_X[3] =
    {
      -1,
      83,
      160
    };
  Bitmap *bitmap = gGame.sc.sc_Bitmaps[gGame.sc.sc_curScreen];
  Item item = gGame.sc.sc_BitmapItems[gGame.sc.sc_curScreen];
  u32 *bits = (u32 *)bitmap->bm_Buffer;
  u32 player[GAME_SCREEN_W];
  u32 actor[GAME_SCREEN_W];
  u16 order[65];
  u32 sprite;
  u32 row;
  u32 x;
  u32 i;
  u32 offset = 0;
  u32 pixel_mask = 0;
  u32 expected_player = 0;
  u32 expected_actor = 0;
  u32 selected = 91;
  s32 depth;

  g_BONUS_NATIVE_STATE.actor_count = 6;
  for(i = 0; i < 6; i++)
    g_BONUS_NATIVE_STATE.actors[i].projection.depth = DEPTHS[i];
  _require(bonus_native_actor_order(&g_BONUS_NATIVE_STATE, order, 65) == 7U,
           "native actor queue includes the depth90 player sentinel");
  _require(memcmp(order, EXPECTED, sizeof(EXPECTED)) == 0,
           "native ordering is unsigned descending and stable across depth90 ties");
  for(sprite = 0; (sprite < 51U) && (selected == 91U); sprite++)
    {
      if(g_BONUS_NATIVE_HISTORY.records[((sprite * 8U) + 7U)] != 1U)
        continue;
      for(row = 94; (row < 170U) && (selected == 91U); row++)
        {
          _bonus_visible_reference_row(player, saved_->player_sprite, 31, (s32)row);
          _bonus_visible_reference_row(actor, (u16)sprite, 31, (s32)row);
          for(x = 0; x < GAME_SCREEN_W; x++)
            {
              if((player[x] != 0x8000U) && (actor[x] != 0x8000U) && (player[x] != actor[x]))
                {
                  selected = sprite;
                  offset = (((row / 2U) * bitmap->bm_Width) + x);
                  pixel_mask = ((row & 1U) ? 0x0000ffffU : 0xffff0000U);
                  expected_player = player[x];
                  expected_actor = actor[x];
                  if((row & 1U) == 0U)
                    {
                      expected_player <<= 16;
                      expected_actor <<= 16;
                    }

                  break;
                }
            }
        }
    }

  _require(selected < 91U, "actual masked sources have contrasting overlapping player pixels");
  g_BONUS_NATIVE_STATE.actor_count = 1;
  g_BONUS_NATIVE_STATE.y_offset = 0;
  g_BONUS_NATIVE_STATE.actors[0].sprite = (u16)selected;
  g_BONUS_NATIVE_STATE.actors[0].repeat = 255;
  g_BONUS_NATIVE_STATE.actors[0].projection.x = 31;
  g_BONUS_NATIVE_STATE.actors[0].projection.y = 94;
  for(depth = 89; depth <= 91; depth++)
    {
      memset(bits, 0, (GAME_SCREEN_W * GAME_SCREEN_H * 2U));
      g_BONUS_NATIVE_STATE.actors[0].projection.depth = (s16)depth;
      _draw_bonus_native_actors(item, bits, bitmap->bm_Width);
      _require((bits[offset] & pixel_mask) == ((depth < 90) ? expected_actor : expected_player),
               "actual RGB pixels place near actors over player and depth90 ties behind player");
    }

  for(i = 0; i < 3; i++)
    {
      memset(bits, 0, (GAME_SCREEN_W * GAME_SCREEN_H * 2U));
      _draw_bonus_native_masked(bits, bitmap->bm_Width, (u16)selected, BYTE_X[i], 94);
      for(row = 0; row < GAME_SCREEN_H; row++)
        {
          _bonus_visible_reference_row(actor, (u16)selected, BYTE_X[i], (s32)row);
          for(x = 0; x < GAME_SCREEN_W; x++)
            {
              offset = (((row / 2U) * bitmap->bm_Width) + x);
              expected_actor = ((actor[x] == 0x8000U) ? 0U : actor[x]);
              if((row & 1U) == 0U)
                expected_player = (bits[offset] >> 16);
              else
                expected_player = (bits[offset] & 65535U);
              _require(expected_player == expected_actor,
                       "original masked byte-X wrapping matches independent full-index bitmap oracle");
            }
        }
    }

  g_BONUS_NATIVE_STATE = *saved_;
}


static
void
_smoke_bonus_hud_snapshot(const NativeBonusState *saved_)
{
  s16 seconds = g_BONUS_NATIVE_HISTORY.last_hud_seconds;
  Item bitmap = gGame.sc.sc_BitmapItems[gGame.sc.sc_curScreen];

  g_BONUS_NATIVE_STATE.displayed_gems = 1;
  g_BONUS_NATIVE_STATE.target_gems = 99;
  g_BONUS_NATIVE_STATE.time_seconds = 240;
  g_BONUS_NATIVE_STATE.last_hud_seconds = 180;
  g_BONUS_NATIVE_HISTORY.last_hud_seconds = 180;
  _draw_bonus_hud(bitmap);
  _require((g_BONUS_TEXT_GLYPHS[6] == 29) &&
           (g_BONUS_TEXT_CELS[6].ccb_XPos == (230 << 16)),
           "actual RGB HUD samples pre-collection three-minute latch at original x230");
  g_BONUS_NATIVE_HISTORY.last_hud_seconds = seconds;
  g_BONUS_NATIVE_STATE = *saved_;
}


static
void
_bonus_reference_pixel(u16 *reference_, u16 address_, u32 plane_, u8 index_)
{
  u32 offset;
  u32 shift = (plane_ * 4U);
  u16 mask = (u16)(15U << shift);

  if((address_ >= 0x41a0U) && (address_ < 0x4590U))
    offset = (address_ - 0x41a0U);
  else if((address_ >= 0x7c5cU) && (address_ < 0x804cU))
    offset = (1008U + address_ - 0x7c5cU);
  else if((address_ >= 0xb718U) && (address_ < 0xbb08U))
    offset = (2016U + address_ - 0xb718U);
  else if(address_ >= 0xfc10U)
    offset = (3024U + address_ - 0xfc10U);
  else
    return;
  reference_[offset] = (u16)((reference_[offset] & ~mask) | ((index_ & 15U) << shift));
  if(offset < 3024U)
    g_BONUS_REFERENCE_HIGH[offset] =
      (u16)((g_BONUS_REFERENCE_HIGH[offset] & ~mask) | ((index_ >> 4) << shift));
}


static
void
_bonus_reference_entry(u16 *reference_)
{
  const u32 *record;
  u32 i;
  u32 slot;
  u32 plane;

  for(i = 0; i < 1008; i++)
    {
      reference_[i] = 0;
      g_BONUS_REFERENCE_HIGH[i] = 0;
    }
  for(slot = 0; slot < 91; slot++)
    {
      record = (g_BONUS_NATIVE_HISTORY.records + (slot * 8));
      if(record[7] != 1)
        continue;
      for(plane = 0; plane < 4; plane++)
        for(i = 0; i < record[2]; i++)
          _bonus_reference_pixel(reference_, (u16)(record[6] + i), plane,
                                  g_BONUS_NATIVE_HISTORY.bank[(record[5] + (plane * record[2]) + i)]);
    }
}


static
void
_bonus_reference_ground(u16 *reference_, const NativeBonusState *state_, u32 quality_, u32 page_)
{
  s32 row;
  s32 ray;
  s32 a = (state_->sine[((state_->angle & 511U) * 2U)] / state_->zoom);
  s32 b = (state_->sine[(((state_->angle + 128U) & 511U) * 2U)] / state_->zoom);
  s32 t;
  s16 sx;
  s16 sy;
  u16 cx;
  u16 dx;
  u16 sample_cx;
  u16 sample_dx;
  u32 q;
  u32 plane;
  u32 fraction;
  u32 anchor_x = ((state_->pos_x >> 11) & 8191U);
  u32 anchor_y = ((state_->pos_y >> 11) & 8191U);
  u32 x;
  u32 y;
  u32 tile;
  u8 index;

  // Independent full84-row scalar oracle, unlike production's protected12-row pass.
  for(row = 199; row >= 116; row--)
    {
      ray = (199 - row);
      t = (66736 / (446 - (5 * ray)));
      sx = (s16)((t * a) >> 8);
      sy = (s16)((t * b) >> 8);
      cx = (u16)((((u32)(t * (s16)(b * (30 - ray))) +
                    (state_->pos_y << 5) + 0x00800000U) >> 8) - (40 * sx));
      dx = (u16)((((u32)(t * (s16)(a * (ray - 30))) +
                    (state_->pos_x << 5) + 0x00800000U) >> 8) - (40 * sy));
      for(q = 0; q < 80; q++)
        {
          for(plane = 0; plane < 4; plane++)
            {
              fraction = ((quality_ == 0) ? 0 : ((quality_ == 1) ? (plane >> 1) : plane));
              sample_cx = (u16)(cx + (fraction * (sx >> ((quality_ == 1) ? 1 : 2))));
              sample_dx = (u16)(dx + (fraction * (sy >> ((quality_ == 1) ? 1 : 2))));
              x = ((anchor_x + (u8)((sample_dx >> 8) - anchor_x)) & 8191U);
              y = ((anchor_y + (u8)((sample_cx >> 8) - anchor_y)) & 8191U);
              tile = (g_BONUS_NATIVE_HISTORY.grid[(((y >> 5) << 8) | (x >> 5))] & 63U);
              index = g_BONUS_NATIVE_HISTORY.tiles[((tile << 10) + ((y & 31U) << 5) + (x & 31U))];
              _bonus_reference_pixel(reference_, (u16)((page_ * 0x4440U) + (row * 84) + q), plane, index);
            }

          cx = (u16)(cx + sx);
          dx = (u16)(dx + sy);
        }
    }
}


static
void
_bonus_reference_mask(u16 *reference_, u32 sprite_, s32 x_, s32 y_, u32 page_)
{
  const u32 *record = (g_BONUS_NATIVE_HISTORY.records + (sprite_ * 8));
  const u8 *mask = (g_BONUS_NATIVE_HISTORY.bank + record[4]);
  u32 q;
  u32 plane;
  u32 rank = 0;

  if(record[7] != 1)
    return;
  for(q = 0; q < record[3]; q++)
    {
      if(mask[q] == 0)
        continue;
      for(plane = 0; plane < 4; plane++)
        if(mask[q] & (1U << plane))
          _bonus_reference_pixel(reference_, (u16)((page_ * 0x4440U) + x_ +
                                  ((y_ + (q / record[0])) * 84) + (q % record[0])), plane,
                                  g_BONUS_NATIVE_HISTORY.bank[(record[5] + (plane * record[2]) + rank)]);
      rank++;
    }
}


static
s16
_bonus_reference_scaled(u16 *reference_, const NativeBonusState *state_, const NativeBonusActor *actor_, u32 page_)
{
  const u32 *record = (g_BONUS_NATIVE_HISTORY.records + (actor_->sprite * 8));
  s32 scale = 0;
  s32 w;
  s32 h;
  s32 bottom = actor_->projection.y;
  u32 x;
  u32 y;
  u32 repeat;
  u32 source_x;
  u32 source_y;
  u8 pixel;

  if(record[7] != 2)
    {
      if(actor_->repeat == 255)
        _bonus_reference_mask(reference_, actor_->sprite, actor_->projection.x, bottom, page_);
      return 32767;
    }
  if(actor_->projection.depth >= 100)
    scale = ((actor_->projection.depth + ((600 - state_->zoom) / 2)) / 16);
  if(scale > 31)
    scale = 31;
  if(scale < 0)
    scale = 0;
  scale = (32 - scale);
  w = (((scale * record[0]) / 10) + 1);
  h = (((scale * record[1]) / 10) + 1);
  if((actor_->projection.x + w) > 336)
    return 32767;
  for(repeat = 0; repeat <= actor_->repeat; repeat++)
    {
      if(bottom > 60)
        {
        for(y = 0; y < (u32)h; y++)
          for(x = 0; x < (u32)w; x++)
            {
              source_x = ((x * ((record[0] * 65536U) / w)) / 65536U);
              source_y = ((y * ((record[1] * 65536U) / h)) / 65536U);
              pixel = g_BONUS_NATIVE_HISTORY.bank[(record[5] + (source_y * record[0]) + source_x)];
              if(pixel == 0)
                continue;
              _bonus_reference_pixel(reference_, (u16)((page_ * 0x4440U) +
                                      ((bottom - h + y) * 84) + (actor_->projection.x >> 2) +
                                      (((actor_->projection.x & 3) + x) >> 2) - ((w - 1) >> 4)),
                                      ((actor_->projection.x + x) & 3U), pixel);
            }

          bottom -= h;
        }
    }
  return (s16)bottom;
}


static
void
_bonus_reference_text(u16 *reference_, const char *text_, s32 x_, s32 y_)
{
  const u32 *record;
  u32 glyph;
  u32 x;
  u32 y;
  u32 plane;
  u32 page;
  u32 stride;
  u8 pixel;
  char ch;

  while(*text_)
    {
      ch = *text_++;
      if((ch >= '0') && (ch <= '9'))
        glyph = (26 + ch - '0');
      else if((ch >= 'A') && (ch <= 'Z'))
        glyph = (ch - 'A');
      else if(ch == ':')
        glyph = 36;
      else if(ch == '!')
        glyph = 37;
      else if(ch == '/')
        glyph = 38;
      else
        {
          x_ += 12;
          continue;
        }

      record = (g_BONUS_NATIVE_HISTORY.records + ((51 + glyph) * 8));
      stride = (record[2] / record[1]);
      for(page = 0; page < 2; page++)
        for(y = 0; y < record[1]; y++)
          for(x = 0; x < (stride * 4); x++)
            {
              plane = (x & 3U);
              pixel = g_BONUS_NATIVE_HISTORY.bank[(record[5] + (plane * record[2]) + (y * stride) + (x / 4))];
              if(pixel != 254)
                _bonus_reference_pixel(reference_, (u16)((page * 0x4440U) + ((y_ + y) * 84) + ((x_ + x) / 4)),
                                        ((x_ + x) & 3U), pixel);
            }

      x_ += record[0];
    }
}


static
void
_bonus_reference_scene(u16 *reference_, const NativeBonusState *state_, u32 page_, u32 horizon_page_)
{
  u32 order[65];
  u32 i;
  u32 j;
  u32 next;
  u32 before;
  u32 depth;
  u32 count = state_->actor_count;
  s16 bottom;
  s16 horizon = (s16)(94 + state_->y_offset);
  s32 row;
  u32 q;
  u32 plane;
  u8 index;

  _bonus_reference_ground(reference_, state_, 1, page_);
  for(row = g_BONUS_REFERENCE_HORIZON[page_]; row < 4; row++)
    for(q = 0; q < 84; q++)
      {
        index = g_BONUS_NATIVE_HISTORY.sky[(((row + 16) * 4) + (q % 4))];
        for(plane = 0; plane < 4; plane++)
          _bonus_reference_pixel(reference_, (u16)((page_ * 0x4440U) + (row * 84) + q), plane, index);
      }
  for(i = 0; i <= count; i++)
    order[i] = i;
  for(i = 1; i <= count; i++)
    {
      next = order[i];
      depth = ((next == count) ? 90 : (u16)state_->actors[next].projection.depth);
      j = i;
      while(j > 0)
        {
          before = ((order[(j - 1)] == count) ? 90 : (u16)state_->actors[order[(j - 1)]].projection.depth);
          if(before >= depth)
            break;
          order[j] = order[(j - 1)];
          j--;
        }

      order[j] = next;
    }

  for(i = 0; i <= count; i++)
    {
      if(order[i] == count)
        _bonus_reference_mask(reference_, state_->player_sprite, 31, (94 + state_->y_offset), page_);
      else
        {
          bottom = _bonus_reference_scaled(reference_, state_, &state_->actors[order[i]], page_);
          if(bottom < horizon)
            horizon = bottom;
        }
    }
  g_BONUS_REFERENCE_HORIZON[horizon_page_] = horizon;
}


static
void
_bonus_reference_grid(u8 *raw_grid_)
{
  enum
    {
      BONUS_SOURCE_MAP_BYTES = (8 + (2 * 65536) + 256 + 2048)
    };
  FILE *file;
  u32 i;

  file = fopen("Jazz/bonusdata.bin", "rb");
  _require(file != NULL, "open source-bound BND2 grid for independent native relocation oracle");
  _require(fseek(file, (16 + (sMap * BONUS_SOURCE_MAP_BYTES)), BONUS_STDIO_BEGIN) == 0,
           "seek actual BND2 grid without relying on production relocation");
  _require(fread(raw_grid_, 1, 65536, file) == 65536,
           "read complete original indexed-grid member");
  _require(fclose(file) == 0, "close source grid member");
  for(i = 0; i < 65535; i++)
    _require(sGrid[((i + 0x4040U) & 65535U)] == raw_grid_[i],
             "all65535 actual source bytes relocate with original flat16bit wrap");
}


static
void
_smoke_bonus_quality_consumers(u16 *reference_, u16 quality_)
{
  Bitmap *bitmap = gGame.sc.sc_Bitmaps[gGame.sc.sc_curScreen];
  const u32 *bits = (const u32 *)bitmap->bm_Buffer;
  const u16 *actual;
  const u16 *expected;
  u32 row;
  u32 q;
  u32 plane;
  u32 color;
  u32 pixel;
  u32 offset;

  _bonus_reference_ground(reference_, &g_BONUS_NATIVE_STATE, quality_, 1);
  BonusDraw();
  for(row = 171; row <= 182; row++)
    {
      for(q = 0; q < 80; q++)
        {
          actual = native_history_const_word(g_BONUS_NATIVE_HISTORY.words,
                                              (u16)(0x4440U + (row * 84U) + q));
          expected = native_history_const_word(reference_,
                                                (u16)(0x4440U + (row * 84U) + q));
          _require((actual != NULL) && (expected != NULL),
                   "quality integration addresses resolve to retained history");
          offset = (u32)(actual - g_BONUS_NATIVE_HISTORY.words);
          if((*actual != *expected) ||
             (g_BONUS_NATIVE_HISTORY.high[offset] != g_BONUS_REFERENCE_HIGH[offset]))
            kprintf("SMOKE Bonus quality=%u row=%u quartet=%u LOW4=%04x/%04x HIGH4=%04x/%04x (actual/oracle)\n",
                    (u32)quality_, row, q, (u32)*actual, (u32)*expected,
                    (u32)g_BONUS_NATIVE_HISTORY.high[offset], (u32)g_BONUS_REFERENCE_HIGH[offset]);
          _require(*actual == *expected,
                   "L-selected native quality reaches actual protected history against independent oracle");
          _require(g_BONUS_NATIVE_HISTORY.high[offset] == g_BONUS_REFERENCE_HIGH[offset],
                   "all quality selectors preserve complete source-index HIGH4 ground");
          for(plane = 0; plane < 4; plane++)
            {
              color = ((*expected >> (plane * 4U)) & 15U);
              color |= (((g_BONUS_REFERENCE_HIGH[offset] >> (plane * 4U)) & 15U) << 4);
              color = sPal[color];
              pixel = bits[(((row / 2U) * bitmap->bm_Width) + (q * 4U) + plane)];
              pixel = ((row & 1U) ? (pixel & 65535U) : (pixel >> 16));
              _require(pixel == color,
                       "same L-selected native quality reaches actual full-index RGB pixels");
            }
        }
    }
}


static
void
_smoke_bonus_quality_tick(u16 *reference_, u32 held_, u32 pressed_, u16 quality_)
{
  memcpy(reference_, g_BONUS_NATIVE_HISTORY.words, NativeHistory_BYTES);
  memcpy(g_BONUS_REFERENCE_HIGH, g_BONUS_NATIVE_HISTORY.high, 6048);
  g_BONUS_NATIVE_PHASE = 999999;
  g_BONUS_NATIVE_STATE.frame = 3;
  g_BONUS_NATIVE_STATE.page = 1;
  gGame.padButtons = held_;
  gGame.padPressed = pressed_;
  BonusStep();
  _require((g_BONUS_NATIVE_QUALITY == quality_) && (g_BONUS_QUALITY_EDGES == 0U),
           "F1-adapted L edge cycles temporary quality without held repetition or profile overwrite");
  _smoke_bonus_quality_consumers(reference_, quality_);
}


static
void
_smoke_bonus_quality_control(const BonusNativeHistoryInit *init_,
                             u16 *reference_,
                             u8 *scratch_,
                             const u8 *event_map_,
                             const NativeBonusState *saved_)
{
  BonusNativeHistory history = g_BONUS_NATIVE_HISTORY;
  BonusNativeHistoryInit input = *init_;
  NativeBonusContextView context;
  u32 phase = g_BONUS_NATIVE_PHASE;
  u32 buttons = gGame.padButtons;
  u32 pressed = gGame.padPressed;
  u16 quality = g_BONUS_NATIVE_QUALITY;
  u16 edges = g_BONUS_QUALITY_EDGES;
  int animation = GameGetColorAnimation();
  int detail = GameGetDetail();
  int over = sOver;
  u32 i;

  LevelNativeBonusContextGet(&context);
  memset(sEventMap, 0, 65536);
  for(i = 0; i < 1024; i++)
    scratch_[(65536U + i)] = (u8)((i & 7U) + 1U);
  input.grid = sEventMap;
  input.tiles = (scratch_ + 65536);
  _require(bonus_native_history_init(&g_BONUS_NATIVE_HISTORY, &input) == 0,
           "controlled quality integration uses actual metadata and bounded existing scratch");
  _smoke_bonus_reset();
  _smoke_bonus_open_ground();
  GameSetColorAnimation(2);
  GameSetDetail(2);
  g_BONUS_NATIVE_QUALITY = 1;
  g_BONUS_QUALITY_EDGES = 0;
  g_BONUS_NATIVE_PHASE = 0;
  gGame.padButtons = ControlLeftShift;
  gGame.padPressed = ControlLeftShift;
  BonusStep();
  _require((g_BONUS_NATIVE_QUALITY == 1U) && (g_BONUS_QUALITY_EDGES == 1U),
           "L edge survives a16ms step with no native frame; presentation retains prior quality");
  _smoke_bonus_quality_tick(reference_, ControlLeftShift, 0, 2);
  GameSetDetail(0);
  _smoke_bonus_quality_tick(reference_, ControlLeftShift, 0, 2);
  _smoke_bonus_quality_tick(reference_, 0, 0, 2);
  _smoke_bonus_quality_tick(reference_, ControlLeftShift, ControlLeftShift, 0);
  GameSetDetail(1);
  _smoke_bonus_quality_tick(reference_, ControlLeftShift, 0, 0);
  _smoke_bonus_quality_tick(reference_, 0, 0, 0);
  _smoke_bonus_quality_tick(reference_, ControlLeftShift, ControlLeftShift, 1);
  g_BONUS_NATIVE_QUALITY = 2;
  g_BONUS_QUALITY_EDGES = 1;
  _load_bonus_native_history(init_->words);
  _init_bonus_native_state(sMap, &context);
  _require((g_BONUS_NATIVE_QUALITY == 1U) && (g_BONUS_QUALITY_EDGES == 0U),
           "actual next Bonus entry restores original default branch and discards temporary F1 quality");
  memcpy(sEventMap, event_map_, 65536);
  g_BONUS_NATIVE_STATE = *saved_;
  g_BONUS_NATIVE_HISTORY = history;
  g_BONUS_NATIVE_PHASE = phase;
  g_BONUS_NATIVE_QUALITY = quality;
  g_BONUS_QUALITY_EDGES = edges;
  gGame.padButtons = buttons;
  gGame.padPressed = pressed;
  sOver = over;
  GameSetDetail(detail);
  GameSetColorAnimation(animation);
}


static
void
_smoke_bonus_clock_snapshot(u32 elapsed_)
{
  u32 useconds = ((u32)g_CLOCK_SAMPLE.tv_usec + elapsed_);

  if(useconds >= SIM_CLOCK_USEC_PER_SECOND)
    {
      useconds -= SIM_CLOCK_USEC_PER_SECOND;
      g_CLOCK_SAMPLE.tv_sec++;
    }

  g_CLOCK_SAMPLE.tv_usec = (s32)useconds;
}


static
void
_smoke_bonus_start_resume(const NativeBonusState *saved_,
                          const u8 *event_map_,
                          u16 *words_)
{
  NativeBonusState expected;
  BonusNativeHistory history = g_BONUS_NATIVE_HISTORY;
  SimClock clock = g_SIM_CLOCK;
  TimeVal sample = g_CLOCK_SAMPLE;
  TimeVal discarded;
  void *receive = g_CLOCK_READ.ioi_Recv.iob_Buffer;
  u32 pit_last = g_NATIVE_PIT_LAST_USEC;
  u32 pit_cycles = g_NATIVE_PIT_CYCLES;
  u32 pit_fraction = g_NATIVE_PIT_FRACTION;
  u32 phase = g_BONUS_NATIVE_PHASE;
  u32 palette_phase = g_BONUS_DAC.phase, fade_progress = g_BONUS_DAC.progress;
  u16 quality = g_BONUS_NATIVE_QUALITY;
  u16 quality_edges = g_BONUS_QUALITY_EDGES;
  u32 pause_started = g_PAUSE_STARTED_USEC;
  u32 pad_pending = g_PAD_PENDING;
  u32 pad_previous = g_PAD_PREVIOUS;
  u32 pad_suppressed = g_PAD_SUPPRESSED;
  u32 buttons = gGame.padButtons;
  u32 pressed = gGame.padPressed;
  u32 slow_phase = g_SLOW_PHASE;
  int pit_valid = g_NATIVE_PIT_VALID;
  int paused = g_PAUSED;
  int pad_mapped = g_PAD_MAPPED;
  int slow_motion = g_SLOW_MOTION;
  int rewarded = g_BONUS_REWARDED;
  int animation = GameGetColorAnimation();

  _require((gGame.state == GS_BONUS) && !BonusIsDemo() && !g_PAUSED,
           "Start/P clock regression begins in actual interactive resident Bonus");
  memcpy(words_, history.words, NativeHistory_BYTES);
  memcpy(g_BONUS_REFERENCE_HIGH, history.high, 6048);
  memset(sEventMap, 0, 65536);
  GameSetColorAnimation(2);
  g_SLOW_MOTION = 0;
  g_PAD_PENDING = 0;
  g_NATIVE_PIT_VALID = 1;
  g_NATIVE_PIT_LAST_USEC = GameTimeUsec();
  g_NATIVE_PIT_CYCLES = 0;
  g_NATIVE_PIT_FRACTION = 0;
  // Real timer DoIO remains active; its reply uses local scratch while this
  // finite fixture supplies normalized private clock snapshots to the shell.
  g_CLOCK_READ.ioi_Recv.iob_Buffer = &discarded;
  g_BONUS_NATIVE_STATE.pit_phase = 0;
  g_BONUS_NATIVE_STATE.pit_fraction = 0;
  g_BONUS_NATIVE_STATE.pit_counter = 2;
  g_BONUS_NATIVE_STATE.time_seconds = 1;
  g_BONUS_NATIVE_STATE.last_hud_seconds = 1;
  g_BONUS_NATIVE_STATE.finish_counter = 0;
  g_BONUS_NATIVE_STATE.result = 0;
  g_BONUS_NATIVE_STATE.frame = 2;
  g_BONUS_NATIVE_STATE.page = 0;
  expected = g_BONUS_NATIVE_STATE;
  gGame.padButtons = ControlStart;
  gGame.padPressed = ControlStart;
  _advance_game();
  _require(g_PAUSED && (memcmp(&expected, &g_BONUS_NATIVE_STATE, sizeof(expected)) == 0),
           "actual Main Start pause neither rebases nor advances frozen Bonus state");
  _smoke_bonus_clock_snapshot(13410);
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  _advance_game();
  BonusDraw();
  BonusDrawPause(83);
  _require((g_NATIVE_PIT_CYCLES == 16000U) && (g_NATIVE_PIT_FRACTION == 543800U) &&
           (memcmp(&expected, &g_BONUS_NATIVE_STATE, sizeof(expected)) == 0) &&
           (memcmp(words_, history.words, NativeHistory_BYTES) == 0) &&
           (memcmp(g_BONUS_REFERENCE_HIGH, history.high, 6048) == 0) &&
           (g_BONUS_NATIVE_PHASE == phase) && (g_BONUS_DAC.phase == palette_phase) &&
           (g_BONUS_DAC.progress == fade_progress) &&
           (g_BONUS_NATIVE_QUALITY == quality) && (g_BONUS_QUALITY_EDGES == quality_edges),
           "shared PIT runs during actual Main paused presentation while Bonus counters/pages freeze");
  gGame.padButtons = ControlStart;
  gGame.padPressed = ControlStart;
  _advance_game();
  _require(!g_PAUSED && (gGame.state == GS_BONUS) &&
           (g_BONUS_NATIVE_STATE.pit_phase == 16000U) &&
           (g_BONUS_NATIVE_STATE.pit_fraction == 543800U) &&
           (g_BONUS_NATIVE_STATE.pit_counter == 2U) &&
           (g_BONUS_NATIVE_STATE.time_seconds == 1) &&
           (g_BONUS_NATIVE_STATE.last_hud_seconds == 1),
           "actual Main Start unpause copies current PIT phase without a countdown tick");
  expected.pit_phase = 16000;
  expected.pit_fraction = 543800;
  _require((memcmp(&expected, &g_BONUS_NATIVE_STATE, sizeof(expected)) == 0) &&
           (g_SIM_CLOCK.phase == 0U),
           "unpause changes only proven continuous phase and discards paused simulation time");
  g_BONUS_NATIVE_PHASE = 999999;
  _smoke_bonus_clock_snapshot(SIM_CLOCK_STEP_USEC);
  _sample_sim_time();
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  _advance_game();
  _require((g_BONUS_NATIVE_STATE.pit_phase == 1001U) &&
           (g_BONUS_NATIVE_STATE.pit_fraction == 423800U) &&
           (g_BONUS_NATIVE_STATE.pit_counter == 69U) &&
           (g_BONUS_NATIVE_STATE.time_seconds == 0) &&
           (g_BONUS_NATIVE_STATE.last_hud_seconds == 0) &&
           (g_BONUS_NATIVE_STATE.result == 3U) &&
           (g_BONUS_NATIVE_STATE.finish_counter == 1U) &&
           (g_BONUS_NATIVE_STATE.frame == 3U),
           "next actual Main16ms step consumes two resumed IRQs and publishes timeout/HUD on that frame");
  g_CLOCK_READ.ioi_Recv.iob_Buffer = receive;
  g_CLOCK_SAMPLE = sample;
  g_SIM_CLOCK = clock;
  g_NATIVE_PIT_LAST_USEC = pit_last;
  g_NATIVE_PIT_CYCLES = pit_cycles;
  g_NATIVE_PIT_FRACTION = pit_fraction;
  g_NATIVE_PIT_VALID = pit_valid;
  memcpy(sEventMap, event_map_, 65536);
  memcpy(history.words, words_, NativeHistory_BYTES);
  memcpy(history.high, g_BONUS_REFERENCE_HIGH, 6048);
  g_BONUS_NATIVE_STATE = *saved_;
  g_BONUS_NATIVE_HISTORY = history;
  g_BONUS_NATIVE_PHASE = phase;
  g_BONUS_REWARDED = rewarded;
  g_BONUS_NATIVE_QUALITY = quality;
  g_BONUS_QUALITY_EDGES = quality_edges;
  g_PAUSED = paused;
  g_PAUSE_STARTED_USEC = pause_started;
  g_PAD_PENDING = pad_pending;
  g_PAD_PREVIOUS = pad_previous;
  g_PAD_SUPPRESSED = pad_suppressed;
  g_PAD_MAPPED = pad_mapped;
  g_SLOW_MOTION = slow_motion;
  g_SLOW_PHASE = slow_phase;
  gGame.padButtons = buttons;
  gGame.padPressed = pressed;
  GameSetColorAnimation(animation);
}


enum
  {
    SMOKE_HISTORY_WORD_BYTES = (3 * 8064) + (3 * 6048),
    SMOKE_HISTORY_MAP_BYTES = 65536 + 256 + 65536 + 1024,
    SMOKE_HISTORY_MAP_OFFSET = BONUS_MASKED_BANK_BYTES + BONUS_CEL_ARENA_BYTES
  };


static
void
_smoke_bonus_native_history(void)
{
  BonusNativeHistory saved_history = g_BONUS_NATIVE_HISTORY;
  BonusNativeHistoryInit init;
  NativeBonusState saved_state = g_BONUS_NATIVE_STATE;
  NativeBonusState state;
  u16 *actual;
  u16 *reference;
  u16 *saved_words;
  u16 *actual_high;
  u16 *reference_high;
  u16 *saved_high;
  u8 *owner = ((u8 *)g_BONUS_NATIVE_HISTORY.records - 64);
  u8 *saved_events;
  u8 *saved_event_map;
  u8 *raw_grid;
  u8 *scratch;
  u32 i;
  u32 quality;
  u32 angle;
  u32 zoom;
  u32 page;
  u32 tick;
  u32 held;
  u32 pressed;
  u32 previous = 0;
  u32 floor_cases = 0;
  s16 last_seconds;
  u16 last_gems;
  char text[24];
  u8 saved_alias[16];
  const u16 headings[] =
    {
      0,
      1,
      127,
      128,
      255,
      256,
      383,
      511
    };
  const u16 zooms[] =
    {
      400,
      401,
      599,
      600
    };
  kprintf("SMOKE native-history phase=enter\n");
  _smoke_bonus_context();
  kprintf("SMOKE native-history phase=context-complete\n");

  // The live scene, CEL, CCB and floor aperture fill the atlas. Word copies
  // use task memory; map copies follow Bonus's masked bank and CEL arena in
  // the released event bank, whose borrow checks the whole extent.
  scratch = (u8 *)AllocMem(SMOKE_HISTORY_WORD_BYTES, MEMTYPE_ANY);
  _require(scratch != NULL, "native Bonus diagnostic scratch allocation");
  _require((u8 *)EventBorrowSpriteStorage(SMOKE_HISTORY_MAP_OFFSET + SMOKE_HISTORY_MAP_BYTES) ==
           g_BONUS_EVENT_OWNER, "native Bonus diagnostic event-bank tail");
  actual = (u16 *)scratch;
  reference = (actual + 4032);
  saved_words = (reference + 4032);
  actual_high = (saved_words + 4032);
  reference_high = (actual_high + 3024);
  saved_high = (reference_high + 3024);
  saved_event_map = (g_BONUS_EVENT_OWNER + SMOKE_HISTORY_MAP_OFFSET);
  g_BONUS_REFERENCE_HIGH = reference_high;
  saved_events = (saved_event_map + 65536);
  raw_grid = (saved_events + 256);
  memcpy(saved_event_map, sEventMap, 65536);
  if(saved_state.hole_event != NULL)
    memcpy(saved_alias, saved_state.hole_event, sizeof(saved_alias));
  memcpy(saved_events, sEvents, 256);
  if(saved_history.words != NULL)
    {
      memcpy(saved_words, saved_history.words, 8064);
      memcpy(saved_high, saved_history.high, 6048);
    }
  _smoke_bonus_graphics_routes(saved_words, saved_high);
  kprintf("SMOKE native-history phase=routes-complete\n");
  kprintf("SMOKE native-history phase=relocations-begin\n");
  _smoke_bonus_map_context();
  _smoke_bonus_alias_state(&saved_state);
  memcpy(sEventMap, saved_event_map, 65536);
  memcpy(sEvents, saved_events, 256);
  kprintf("SMOKE native-history phase=relocations-alias-complete\n");
  for(i = 0; i < 4032; i++)
    actual[i] = reference[i] = (u16)((i * 109U) ^ 0xa57cU);
  for(i = 0; i < 3024; i++)
    actual_high[i] = reference_high[i] = (u16)((i * 31U) ^ 0x8bc5U);
  init.words = actual;
  init.high = actual_high;
  init.metadata = owner;
  init.metadata_bytes = ((const u32 *)owner)[2];
  init.grid = sGrid;
  g_BONUS_REFERENCE_HORIZON[0] = 43;
  g_BONUS_REFERENCE_HORIZON[1] = 43;
  init.tiles = sTiles;
  _smoke_bonus_hidden_cache(&init, raw_grid);
  kprintf("SMOKE native-history phase=raw-cache-complete\n");
  _smoke_bonus_scaled_zero_key(&init, raw_grid, &saved_state);
  kprintf("SMOKE native-history phase=scaled-key-complete\n");
  _smoke_bonus_quality_control(&init,
                               reference,
                               raw_grid,
                               saved_event_map,
                               &saved_state);
  kprintf("SMOKE native-history phase=quality-complete\n");
  _smoke_bonus_start_resume(&saved_state, saved_event_map, reference);
  kprintf("SMOKE native-history phase=PIT-pause-complete\n");
  _bonus_reference_grid(raw_grid);
  kprintf("SMOKE native-history phase=grid-source-complete\n");
  _smoke_bonus_visible_order(&saved_state);
  _smoke_bonus_hud_snapshot(&saved_state);
  kprintf("SMOKE native-history phase=visible-HUD-complete\n");
  for(i = 0; i < 4032; i++)
    actual[i] = reference[i] = (u16)((i * 109U) ^ 0xa57cU);
  for(i = 0; i < 3024; i++)
    actual_high[i] = reference_high[i] = (u16)((i * 31U) ^ 0x8bc5U);
  _require(bonus_native_history_init(&g_BONUS_NATIVE_HISTORY, &init) == 0,
           "actual BNH1 cache admission succeeds");
  _bonus_reference_entry(reference);
  _require((memcmp(actual, reference, 8064) == 0) &&
           (memcmp(actual_high, reference_high, 6048) == 0),
           "all four entry bands match unfiltered original cache plane bytes");
  kprintf("SMOKE native-history phase=entry-cache-complete\n");
  kprintf("SMOKE native-history phase=floor-begin cases=192\n");
  for(quality = 0; quality < 3; quality++)
    for(page = 0; page < 2; page++)
      for(angle = 0; angle < 8; angle++)
        for(zoom = 0; zoom < 4; zoom++)
          {
            state = saved_state;
            state.angle = headings[angle];
            state.zoom = zooms[zoom];
            bonus_native_history_ground(&g_BONUS_NATIVE_HISTORY, &state, (u16)quality, (u16)page);
            _bonus_reference_ground(reference, &state, quality, page);
            _require((memcmp(actual, reference, 8064) == 0) &&
                     (memcmp(actual_high, reference_high, 6048) == 0),
                     "original84-row oracle matches protected ground all qualities/pages/signs/zoom edges");
            floor_cases++;
            if((floor_cases & 31U) == 0U)
              kprintf("SMOKE native-history floor-cases=%u/192\n", floor_cases);
          }
  kprintf("SMOKE native-history phase=floor-complete cases=%u\n", floor_cases);

  state = saved_state;
  bonus_native_history_initial(&g_BONUS_NATIVE_HISTORY, &state);
  text[0] = (char)('0' + (state.time_seconds / 60));
  text[1] = ':';
  text[2] = (char)('0' + ((state.time_seconds % 60) / 10));
  text[3] = (char)('0' + (state.time_seconds % 10));
  text[4] = 0;
  _bonus_reference_text(reference, text, 230, 0);
  _bonus_reference_scene(reference, &state, 0, 1);
  _require((memcmp(actual, reference, 8064) == 0) &&
           (memcmp(actual_high, reference_high, 6048) == 0),
           "initial actors and both native HUD pages match original source bytes");
  kprintf("SMOKE native-history phase=initial-scene-complete\n");
  last_seconds = state.time_seconds;
  last_gems = 1;
  for(tick = 0; tick < 256; tick++)
    {
      held = ((tick < 96) ? ControlUp : ((tick < 160) ? (ControlUp | ControlLeft) : ControlRight));
      if((tick >= 96) && (tick < 136))
        held |= ControlB;
      if((tick >= 176) && (tick < 180))
        held |= ControlA;
      pressed = (held & ~previous);
      previous = held;
      bonus_native_state_clock(&state, 16747);
      bonus_native_state_tick(&state, held, pressed);
      bonus_native_history_frame(&g_BONUS_NATIVE_HISTORY, &state, 1);
      if(state.last_hud_seconds != last_seconds)
        {
          text[0] = (char)('0' + (state.last_hud_seconds / 60));
          text[1] = ':';
          text[2] = (char)('0' + ((state.last_hud_seconds % 60) / 10));
          text[3] = (char)('0' + (state.last_hud_seconds % 10));
          text[4] = 0;
          _bonus_reference_text(reference, text, 230, 0);
          last_seconds = state.last_hud_seconds;
        }

      if(state.displayed_gems != last_gems)
        {
          sprintf(text, "!%02u/%02u", (unsigned int)state.displayed_gems, (unsigned int)state.target_gems);
          _bonus_reference_text(reference, text, 0, 0);
          last_gems = state.displayed_gems;
        }

      _bonus_reference_scene(reference, &state, state.page, state.page);
      _require((memcmp(actual, reference, 8064) == 0) &&
               (memcmp(actual_high, reference_high, 6048) == 0),
               "deterministic held-input frames retain source actor/HUD masks and physical pages");
      bonus_native_state_end_frame(&state);
      if(((tick + 1U) & 31U) == 0U)
        kprintf("SMOKE native-history held-frames=%u/256\n", (tick + 1U));
    }
  bonus_native_history_text(&g_BONUS_NATIVE_HISTORY, "PAUSE", 1, 171);
  _bonus_reference_text(reference, "PAUSE", 1, 171);
  bonus_native_history_text(&g_BONUS_NATIVE_HISTORY, "0!", 3, 200);
  _bonus_reference_text(reference, "0!", 3, 200);
  _require((memcmp(actual, reference, 8064) == 0) &&
           (memcmp(actual_high, reference_high, 6048) == 0),
           "font source254 holes and partial-plane full indices survive physical gap placement");


  g_BONUS_NATIVE_STATE = saved_state;
  memcpy(reference, actual, 8064);
  memcpy(reference_high, actual_high, 6048);
  BonusDraw();
  BonusDraw();
  _require((memcmp(&g_BONUS_NATIVE_STATE, &saved_state, sizeof(saved_state)) == 0) &&
           (memcmp(actual, reference, 8064) == 0) &&
           (memcmp(actual_high, reference_high, 6048) == 0),
           "repeated and paused presentation does not advance native state or history");
  kprintf("SMOKE native-history phase=held-presentation-complete\n");
  if(saved_history.words != NULL)
    {
      memcpy(saved_history.words, saved_words, 8064);
      memcpy(saved_history.high, saved_high, 6048);
    }
  g_BONUS_NATIVE_HISTORY = saved_history;
  g_BONUS_REFERENCE_HIGH = NULL;
  memcpy(sEventMap, saved_event_map, 65536);
  memcpy(sEvents, saved_events, 256);
  if(saved_state.hole_event != NULL)
    memcpy(saved_state.hole_event, saved_alias, sizeof(saved_alias));
  FreeMem(scratch, SMOKE_HISTORY_WORD_BYTES);
  kprintf("SMOKE native Bonus physical history source-cache ground192cases actors HUD held256 pause PASS\n");
}
