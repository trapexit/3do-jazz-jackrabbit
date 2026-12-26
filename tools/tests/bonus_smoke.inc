// Shared Bonus entry/RGB checks and retained boot snapshot check for native diagnostics.
// Include after main.c, level.c, bonus.c and _require; keep one oracle for both drivers.
enum
  {
    SmokeBonus_ALIAS_TICKS = 15,
    SmokeBonus_TIMEOUT_MAP = 11,
    SmokeBonus_PIT_HZ = 1193180,
    SmokeBonus_PIT_DIVISOR = 17045,
    SmokeBonus_PIT_SECOND = 69,
    SmokeBonus_FINISH_FRAMES = 61,
    SmokeBonus_POSITION_MASK = 0xFFFFFF,
    SmokeBonus_EVENT_BIAS = 0x40000,
    SmokeBonus_PHASE_UNITS = SIM_CLOCK_USEC_PER_SECOND,
    SmokeBonus_STEP_MSEC = (SIM_CLOCK_STEP_USEC / 1000U),
    SmokeBonus_PHASE_PER_STEP = (SmokeBonus_STEP_MSEC * GAME_NATIVE_HZ_MILLI),
    SmokeBonus_HOLD_STEPS =
      (((SmokeBonus_ALIAS_TICKS * SmokeBonus_PHASE_UNITS) +
        (SmokeBonus_PHASE_PER_STEP - 1)) / SmokeBonus_PHASE_PER_STEP)
  };


enum
  {
    SMOKE_OLD_SETTINGS_BYTES = 256,
    SMOKE_SAVE_SCENE = 0,
    SMOKE_SAVE_WORLD_NUMBER = 17,
    SMOKE_SAVE_BONUS_MAP = 23
  };


#ifndef JAZZ_SMOKE_MECHANICS
static
void
_check_trig(void)
{
  const s16 *sine = g_BONUS_NATIVE_HISTORY.sine;

  // FILE0001.EXE segment11:0af0, interleaved original signed Q15 words.
  _require(sine == g_BONUS_NATIVE_STATE.sine, "motion uses the native metadata sine owner");
  _require((sine[0] == 0) && (sine[512] == 0), "native Q15 sine half-turn axes");
  _require((sine[256] == 32767) && (sine[768] == -32767),
           "native Q15 sine original quarter-turn cardinals");
  _require((sine[2] == 402) && (sine[254] == 32765) &&
           (sine[258] == 32765) && (sine[510] == 402) && (sine[1022] == -402),
           "native interleaved table retains original near-cardinal Q15 samples");
  kprintf("SMOKE trig native-Q15 cardinal0/256=%d,%d\n", sine[0], sine[256]);
  kprintf("SMOKE trig native-Q15 cardinal512/768=%d,%d\n", sine[512], sine[768]);
}


static
void
_enter_standalone_bonus(int map_)
{
  const u16 *params;

  LevelQueueAdvance(LEVEL_NO_BONUS);
  BonusQueueMap(map_);
  gGame.state = GS_BONUS;
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  g_PAD_PENDING = 0;
  g_PAUSED = 0;
  _require(StateEnter() >= 0, "original per-map standalone bonus load");
  params = (g_BONUS_NATIVE_HISTORY.params + (map_ * 4));
  _require((sMap == map_) && (g_BONUS_NATIVE_STATE.frame == 2) &&
           (g_BONUS_NATIVE_STATE.page == 0) && (g_BONUS_NATIVE_STATE.intro_ticks == 64) &&
           (g_BONUS_NATIVE_PHASE == 0) && !BonusIsQuitPending(),
           "bonus entry consumes native preload frame and resets retrace and quit state");
  _require((g_BONUS_NATIVE_STATE.pos_x ==
            (((((u32)params[2] + 60U) << 16) + 0x8000U) & SmokeBonus_POSITION_MASK)) &&
           (g_BONUS_NATIVE_STATE.pos_y ==
            (((((u32)params[3] + 60U) << 16) + 0x8000U) & SmokeBonus_POSITION_MASK)) &&
           (g_BONUS_NATIVE_STATE.tile_x == (u16)(params[2] + 53U)) &&
           (g_BONUS_NATIVE_STATE.tile_y == (u16)(params[3] + 61U)) &&
           (g_BONUS_NATIVE_STATE.angle == 384) && (g_BONUS_NATIVE_STATE.zoom == 600) &&
           (g_BONUS_NATIVE_STATE.time_seconds == (s16)params[0]) &&
           (g_BONUS_NATIVE_STATE.target_gems == params[1]),
           "native entry retains original parameter positions and displaced preload census");
  g_RESIDENT_GAME = GS_BONUS;
  _reset_sim_clock();
}


static
void
_check_bonus_floor_row(s32 row_, s32 direction_, s16 zoom_, u16 quality_)
{
  NativeBonusState state = g_BONUS_NATIVE_STATE;
  BonusNativeGround ground;
  u32 pixels[GAME_SCREEN_W];
  s32 ray = (199 - row_);
  s32 distance = (66736 / (446 - (5 * ray)));
  s32 a = (state.sine[((direction_ & 511) * 2)] / zoom_);
  s32 b = (state.sine[(((direction_ + 128) & 511) * 2)] / zoom_);
  s16 sx = (s16)((distance * a) >> 8);
  s16 sy = (s16)((distance * b) >> 8);
  u16 cx = (u16)((((u32)(distance * (s16)(b * (30 - ray))) +
                   (state.pos_y << 5) + 0x00800000U) >> 8) - (40 * sx));
  u16 dx = (u16)((((u32)(distance * (s16)(a * (ray - 30))) +
                   (state.pos_x << 5) + 0x00800000U) >> 8) - (40 * sy));
  u32 anchor_x = ((state.pos_x >> 11) & 8191U);
  u32 anchor_y = ((state.pos_y >> 11) & 8191U);
  u32 i;
  u32 fraction;
  u32 x;
  u32 y;
  u32 tile;
  u32 expected;
  u32 shift = ((quality_ == 1U) ? 1U : 2U);
  u16 sample_cx;
  u16 sample_dx;
  u8 index;
#if defined(__CC_NORCROFT)
  u32 samples[BONUS_NATIVE_GROUND_QUARTETS + 2U];
  BonusGroundPairRow pair_row;
  const u8 *aperture;
#endif

  state.angle = (u16)direction_;
  state.zoom = zoom_;
  bonus_native_ground_init(&ground, &g_BONUS_NATIVE_HISTORY, &state, quality_);
  for(i = 0; i < GAME_SCREEN_W; i++)
    pixels[i] = 0xa57c39b2U;
  DrawFloorRow(pixels, &ground, (u32)row_, quality_);
#if defined(__CC_NORCROFT)
  if(quality_ == 1U)
    {
      aperture = _bonus_floor_aperture(&g_BONUS_FLOOR_CEL->aperture, &ground);
      _bonus_pair_row(&ground, &pair_row, (u32)row_);
      _require((aperture != NULL) && _bonus_arm_floor_admitted(&ground, &pair_row),
               "authored row admits the ARM floor CEL source");
      samples[0] = 0xa57c39b2U;
      samples[BONUS_NATIVE_GROUND_QUARTETS + 1U] = 0x39b2a57cU;
      _require(bonus_floor_aperture_row_armv3(&samples[1], &ground, &pair_row,
                                            g_BONUS_FLOOR_HIGH, aperture) ==
               BONUS_ARM_FLOOR_SAMPLED,
               "ARM floor fills the complete CEL source row");
      _require((samples[0] == 0xa57c39b2U) &&
               (samples[BONUS_NATIVE_GROUND_QUARTETS + 1U] == 0x39b2a57cU),
               "ARM floor preserves both source-row guards");
    }
#endif
  for(i = 0; i < GAME_SCREEN_W; i++)
    {
      fraction = ((quality_ == 0U) ? 0U : ((i & 3U) >> ((quality_ == 1U) ? 1U : 0U)));
      sample_cx = (u16)(cx + ((i >> 2) * sx) + (fraction * (sx >> shift)));
      sample_dx = (u16)(dx + ((i >> 2) * sy) + (fraction * (sy >> shift)));
      x = ((anchor_x + (u8)((sample_dx >> 8) - anchor_x)) & 8191U);
      y = ((anchor_y + (u8)((sample_cx >> 8) - anchor_y)) & 8191U);
      tile = (sGrid[(((y >> 5) << 8) | (x >> 5))] & 63U);
      index = sTiles[((tile << 10) + ((y & 31U) << 5) + (x & 31U))];
      expected = ((row_ & 1) ? (0xa57c0000U | sPal[index]) :
                  (((u32)sPal[index] << 16) | 0x39b2U));
      _require(pixels[i] == expected,
               "RGB native floor matches independent Q15 zoom wrapped-window row oracle");
#if defined(__CC_NORCROFT)
      if(quality_ == 1U)
        {
          u32 pair_color = (samples[((i >> 2) + 1U)] >> ((i & 2U) ? 0U : 16U));

          _require((pair_color & 65535U) == sPal[index],
                   "ARM CEL source matches independent Q15 zoom wrapped-window row oracle");
        }
#endif
    }
}


/* Geometry needs distinct real colors, not the black entry DAC. Advance only
 * the optical fixture's palette, never its initial pose or physical pages. */
static void _smoke_bonus_visible_dac(void)
{
  u32 i;
  for (i = 0; i < 33; ++i)
    _publish_bonus_colors(bonus_dac_tick(&g_BONUS_DAC, sPal, 1, 0));
  _require(sPal[15] == 0x7bde, "terminal retail RGB6 white remains visibly distinct");
}

static
void
_check_bonus_floor(void)
{
  static const s32 DIRECTIONS[] =
    {
      0,
      68,
      128,
      256,
      384,
      511,
      512
    };
  u32 i;
  u32 quality;
  u32 zoom;
  s32 row;
  static const s16 ZOOMS[] =
    {
      400,
      401,
      529,
      599,
      600
    };
  BonusNativeGround ground;
  Bitmap *bitmap = gGame.sc.sc_Bitmaps[gGame.sc.sc_curScreen];
  u32 *bits = (u32 *)bitmap->bm_Buffer;
  u32 expected[GAME_SCREEN_W];
  s16 saved_offset = g_BONUS_NATIVE_STATE.y_offset;
  u16 saved_count = g_BONUS_NATIVE_STATE.actor_count;

  for(quality = 0; quality < 3; quality++)
    {
      for(i = 0; i < (sizeof(DIRECTIONS) / sizeof(DIRECTIONS[0])); i++)
        {
          for(zoom = 0; zoom < (sizeof(ZOOMS) / sizeof(ZOOMS[0])); zoom++)
            {
              _check_bonus_floor_row(116, DIRECTIONS[i], ZOOMS[zoom], (u16)quality);
              _check_bonus_floor_row(157, DIRECTIONS[i], ZOOMS[zoom], (u16)quality);
              _check_bonus_floor_row(199, DIRECTIONS[i], ZOOMS[zoom], (u16)quality);
            }
        }

      for(row = 116; row <= 199; row++)
        _check_bonus_floor_row(row, 68, 529, (u16)quality);
    }

  bonus_native_ground_init(&ground,
                           &g_BONUS_NATIVE_HISTORY,
                           &g_BONUS_NATIVE_STATE,
                           g_BONUS_NATIVE_QUALITY);
  memset(expected, 0, sizeof(expected));
  DrawFloorRow(expected, &ground, 199, g_BONUS_NATIVE_QUALITY);
  g_BONUS_NATIVE_STATE.actor_count = 0;
  g_BONUS_NATIVE_STATE.y_offset = -300;
  BonusDraw();
  for(i = 0; i < GAME_SCREEN_W; i++)
    _require((bits[((99U * bitmap->bm_Width) + i)] & 65535U) == (expected[i] & 65535U),
             "actual Bonus presentation retains the original ground writer's final scanline199");
  g_BONUS_NATIVE_STATE.y_offset = saved_offset;
  g_BONUS_NATIVE_STATE.actor_count = saved_count;

  kprintf("SMOKE Bonus RGB all84 rows allqualities zoomedges theta512 LRFORM pairs PASS\n");
}
#endif


static
void
_report_boot_snapshot(void)
{
  SaveGameInfo info;
  SaveGameStatus status = SaveGameSlotInfo(0, &info);

  if(status == SaveGameStatus_OK)
    {
      _require((info.snapshot.level_index == SMOKE_SAVE_SCENE) &&
               (info.snapshot.world_number == SMOKE_SAVE_WORLD_NUMBER) &&
               (info.snapshot.bonus_map == SMOKE_SAVE_BONUS_MAP) &&
               (info.snapshot.cheated == 1),
               "reboot retains independently stored campaign snapshot");
      kprintf("SMOKE boot campaign-snapshot=retained\n");
    }
}
