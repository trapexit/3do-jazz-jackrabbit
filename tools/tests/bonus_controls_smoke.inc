// Included after bonus.c and _require. Every terrain/pickup comes from shipped assets.

// Observe the original slot sequence while still playing every real DSP voice.
static u32 g_SMOKE_BONUS_SOUNDS;

static
void
_smoke_bonus_sound(u32 index_)
{
  g_SMOKE_BONUS_SOUNDS = ((g_SMOKE_BONUS_SOUNDS << 8) | index_);
  sfx_play_original(index_);
}


static
void
_smoke_bonus_reset(void)
{
  NativeBonusState *state = &g_BONUS_NATIVE_STATE;

  g_SMOKE_BONUS_SOUNDS = 0;
  state->frame = 2;
  state->page = 0;
  state->angle = 0;
  state->speed = 0;
  state->turn_speed = 0;
  state->y_offset = 0;
  state->y_velocity = 5;
  state->zoom = 600;
  state->zoom_velocity = 20;
  state->roll_ticks = 0;
  state->intro_ticks = 0;
  state->hit_ticks = 0;
  state->idle_ticks = 0;
  state->pose_frame = 0;
  state->forward_gap = 0;
  state->blocked_keys = 0;
  state->finish_counter = 0;
  state->result = 0;
  state->gems = 0;
  state->target_gems = 99;
  state->time_seconds = 600;
  state->axis_x = 0;
  state->axis_y = 0;
  state->forward_edge = 0;
  state->jump_edge = 0;
  sOver = 0;
  sDemoPlayback = 0;
  g_BONUS_NATIVE_PHASE = 0;
  gGame.padButtons = 0;
  gGame.padPressed = 0;
}


static
void
_smoke_bonus_place(u32 cell_, u32 pixel_)
{
  NativeBonusState *state = &g_BONUS_NATIVE_STATE;
  u32 x = ((((cell_ & 255U) << 16) + ((pixel_ & 31U) << 11)) + 1024U);
  u32 y = ((((cell_ >> 8) << 16) + ((pixel_ >> 5) << 11)) + 1024U);

  state->pos_x = ((x - 0x00040000U) & 0x00ffffffU);
  state->pos_y = ((y - 0x00040000U) & 0x00ffffffU);
  state->tile_x = (u16)(state->pos_x >> 16);
  state->tile_y = (u16)(state->pos_y >> 16);
}


static
void
_smoke_bonus_terrain(int nibble_)
{
  u32 cell;
  u32 pixel;
  u32 tile;

  for(cell = 0; cell < 65536; cell++)
    {
      if(sEventMap[cell] != 0)
        continue;
      tile = (sGrid[cell] & 63U);
      for(pixel = 0; pixel < 1024; pixel++)
        if((sTiles[((tile * 1024) + pixel)] >> 4) == nibble_)
          {
            if((nibble_ == 14) &&
               ((pixel < 128) ||
                ((sTiles[((tile * 1024) + pixel - 32)] >> 4) != 14) ||
                ((sTiles[((tile * 1024) + pixel - 64)] >> 4) != 14) ||
                ((sTiles[((tile * 1024) + pixel - 96)] >> 4) != 14) ||
                ((sTiles[((tile * 1024) + pixel - 128)] >> 4) != 14)))
              continue;
            _smoke_bonus_place(cell, pixel);
            return;
          }
    }

  _require(0, "actual bonus map has requested indexed terrain");
}


static
void
_smoke_bonus_open_ground(void)
{
  u32 cell;
  u32 pixel;
  u32 tile;

  for(cell = 0; cell < 65536; cell++)
    {
      if(sEventMap[cell] != 0)
        continue;
      tile = (sGrid[cell] & 63U);
      for(pixel = 0; pixel < 1024; pixel++)
        if(((sTiles[((tile * 1024) + pixel)] >> 4) == 7) ||
           ((sTiles[((tile * 1024) + pixel)] >> 4) >= 12))
          break;
      if(pixel != 1024)
        continue;
      _smoke_bonus_place(cell, ((16 * 32) + 16));
      return;
    }

  _require(0, "actual bonus map has ordinary open ground");
}


static
void
_smoke_bonus_tick(u32 held_, u32 pressed_)
{
  bonus_native_state_tick(&g_BONUS_NATIVE_STATE, held_, pressed_);
  bonus_native_state_end_frame(&g_BONUS_NATIVE_STATE);
}


static
void
_smoke_bonus_headings(void)
{
  NativeBonusState *state = &g_BONUS_NATIVE_STATE;
  u32 x;
  u32 y;
  s16 dx;
  s16 dy;
  u32 angle;

  for(angle = 0; angle < 512; angle++)
    {
      _smoke_bonus_reset();
      _smoke_bonus_open_ground();
      x = state->pos_x;
      y = state->pos_y;
      state->angle = (u16)angle;
      state->speed = 3;
      dx = (s16)(state->sine[(angle * 2)] / 128);
      dy = (s16)(((s16)-state->sine[(((angle + 128) & 511) * 2)]) / 128);
      _smoke_bonus_tick(ControlUp, 0);
      _require(state->pos_x == ((x + (3 * dx)) & 0x00ffffffU),
               "all512 headings retain native sine truncation and three substeps X");
      _require(state->pos_y == ((y + (3 * dy)) & 0x00ffffffU),
               "all512 headings retain native sine truncation and three substeps Y");
    }
}


static
void
_smoke_bonus_jump(void)
{
  NativeBonusState *state = &g_BONUS_NATIVE_STATE;
  s16 lowest = 0;
  u32 tick;

  _smoke_bonus_reset();
  _smoke_bonus_open_ground();
  state->frame = 3;
  state->page = 1;
  _smoke_bonus_tick(ControlA, ControlA);
  _require((state->zoom == 593) && (state->y_offset == -3) &&
           (state->zoom_velocity == -7) && (state->y_velocity == -3),
           "native launch has exact zoom/altitude/phase at frame3");
  for(tick = 0; tick < 160; tick++)
    {
      _smoke_bonus_tick(0, 0);
      if(state->y_offset < lowest)
        lowest = state->y_offset;
      if((state->zoom_velocity >= 8) && (state->y_offset == 0))
        break;
    }

  _require((lowest < -6) && (tick < 160) && (state->zoom == 600),
           "native jump has sustained altitude and returns to ground zoom");
  _smoke_bonus_tick(ControlA, ControlA);
  _require(state->zoom_velocity < 8, "native landing permits another held-input jump");
}


static
void
_smoke_bonus_pickup_height(void)
{
  NativeBonusState *state = &g_BONUS_NATIVE_STATE;
  u32 cell;
  u8 event;

  _smoke_bonus_reset();
  for(cell = 0; cell < 65536; cell++)
    if((sEventMap[cell] < 16) &&
       (sEvents[((sEventMap[cell] * 16) + 7)] == 2) &&
       (sEvents[((sEventMap[cell] * 16) + 11)] <= 1))
      break;
  _require(cell < 65536, "pickup fixture uses an actual low-height gem");
  event = sEventMap[cell];
  _smoke_bonus_place(cell, ((16 * 32) + 16));
  state->zoom = 529;
  state->zoom_velocity = 0;
  _smoke_bonus_tick(0, 0);
  _require((sEventMap[cell] == event) && (state->gems == 0),
           "native zoom529 cannot collect the real low-height gem");
  _require(g_SMOKE_BONUS_SOUNDS == 0U, "no sound for an airborne gem miss");
  state->zoom = 600;
  state->zoom_velocity = 20;
  _smoke_bonus_tick(0, 0);
  _require((sEventMap[cell] == 0) && (state->gems > 0),
           "same real gem collects at native ground zoom");
  _require(g_SMOKE_BONUS_SOUNDS == 3U, "actual gem plays its descriptor once");
  sEventMap[cell] = event;
}


static
void
_smoke_bonus_contact(u8 event_)
{
  NativeBonusState *state = &g_BONUS_NATIVE_STATE;
  u32 cell;

  _smoke_bonus_reset();
  for(cell = 0; cell < 65536U; cell++)
    {
      if(sEventMap[cell] == event_)
        break;
    }

  _require(cell < 65536U, "actual map zero has the requested contact");
  _smoke_bonus_place(cell, ((16U * 32U) + 16U));
  _smoke_bonus_tick(0, 0);
  if(event_ == 3U)
    {
      _require((state->speed == -5) && (g_SMOKE_BONUS_SOUNDS == 0U),
               "the reflector reverses speed without a launch sound");
    }
  else
    {
      _require((state->result == 2U) && (g_SMOKE_BONUS_SOUNDS == 4U),
               "the exit plays its OW descriptor");
    }

  sEventMap[cell] = event_;
}


static
void
_smoke_bonus_sounds(void)
{
  NativeBonusState *state = &g_BONUS_NATIVE_STATE;

  _smoke_bonus_reset();
  _smoke_bonus_open_ground();
  state->speed = 8;
  _smoke_bonus_tick((ControlDown | ControlA), (ControlDown | ControlA));
  _require(g_SMOKE_BONUS_SOUNDS == 0x0201U, "braking precedes launch in the same frame");
  _smoke_bonus_tick(ControlDown, 0);
  _require(g_SMOKE_BONUS_SOUNDS == 0x0201U, "holding brake does not restart STOP1");
  _smoke_bonus_reset();
  _smoke_bonus_open_ground();
  state->finish_counter = 28;
  state->time_seconds = 0;
  _smoke_bonus_tick(0, 0);
  _require(g_SMOKE_BONUS_SOUNDS == 0U, "timeout spin 29 is silent");
  _smoke_bonus_tick(0, 0);
  _require(g_SMOKE_BONUS_SOUNDS == 4U, "timeout spin 30 plays OW");
  _smoke_bonus_reset();
  _smoke_bonus_terrain(12);
  state->speed = 13;
  state->angle = 128;
  _smoke_bonus_tick(0, 0);
  _require((state->hit_ticks != 0U) && (g_SMOKE_BONUS_SOUNDS == 0U),
           "a wall hit does not play the exit sound");
  _smoke_bonus_contact(3U);
  _smoke_bonus_contact(4U);
}


static
void
_smoke_bonus_roll(void)
{
  NativeBonusState *state = &g_BONUS_NATIVE_STATE;
  u32 poses = 0;
  u32 tick;
  s16 speed;

  _smoke_bonus_reset();
  _smoke_bonus_open_ground();
  state->frame = 3;
  state->page = 1;
  _smoke_bonus_tick(ControlB, ControlB);
  _require((state->roll_ticks == 59) && (state->speed == 1),
           "B consumes the native roll key and immediately accelerates once");
  for(tick = 0; tick < 59; tick++)
    {
      _smoke_bonus_open_ground();
      _smoke_bonus_tick(ControlB | ControlRight, 0);
      if((state->player_sprite >= 34) && (state->player_sprite <= 37))
        poses |= (1U << (state->player_sprite - 34));
    }

  _require((poses == 15) && (state->roll_ticks == 0) && (state->speed > 10),
           "held B does not restart finite roll; all four original poses occur");
  _require((state->turn_speed > 0) && (state->angle != 0),
           "source roll retains ordinary steering");
  speed = state->speed;
  for(tick = 0; tick < 4; tick++)
    {
      _smoke_bonus_open_ground();
      _smoke_bonus_tick(0, 0);
    }

  _require(state->speed < speed, "native quarter-rate ordinary braking resumes");
  _smoke_bonus_reset();
  _smoke_bonus_open_ground();
  _smoke_bonus_tick(ControlUp, ControlUp);
  _smoke_bonus_tick(0, 0);
  _smoke_bonus_tick(ControlUp, ControlUp);
  _require(state->roll_ticks > 0, "two quick actual Up presses start native roll");
}


static
void
_smoke_bonus_terrain_events(void)
{
  NativeBonusState *state = &g_BONUS_NATIVE_STATE;

  // Shipped assets have no class2 water texels; real class3 goop uses that branch.
  _smoke_bonus_reset();
  _smoke_bonus_terrain(14);
  state->speed = 20;
  state->angle = 0;
  _smoke_bonus_tick(0, 0);
  _require(state->speed <= 5, "actual indexed goop enforces native normal speed cap");
  _smoke_bonus_reset();
  _smoke_bonus_terrain(14);
  state->speed = 20;
  state->roll_ticks = 40;
  _smoke_bonus_tick(0, 0);
  _require(state->speed <= 10, "actual goop retains native rolling cap10");
  _smoke_bonus_reset();
  _smoke_bonus_terrain(14);
  state->speed = 20;
  state->zoom = 529;
  state->zoom_velocity = 0;
  state->y_velocity = 0;
  _smoke_bonus_tick(0, 0);
  _require(state->speed == 20, "airborne native zoom avoids the genuine goop speed cap");
  _smoke_bonus_reset();
  _smoke_bonus_terrain(7);
  state->angle = 511;
  _smoke_bonus_tick(0, 0);
  _require((state->angle == 512) && (state->turn_speed > 0),
           "actual spin texel preserves the original unmasked theta512 edge");
  BonusExit();
  _require(BonusEnter(1) >= 0, "load actual map1 bounce-pad binding");
  _smoke_bonus_reset();
  _smoke_bonus_terrain(15);
  _smoke_bonus_tick(0, 0);
  kprintf("SMOKE floor launch zoomv=%d yv=%d jumped=%u\n",
          state->zoom_velocity,
          state->y_velocity,
          state->jumped);
  kprintf("SMOKE floor launch zoom=%d y=%d phase=%d\n",
          state->zoom,
          state->y_offset,
          state->jump_phase);
  // Original3:43f7..442c is a vertical launch; bounced reports actor-type8 reflection.
  _require((state->zoom_velocity == -8) && (state->y_velocity == -4) &&
           state->jumped &&
           (state->zoom == 600) && (state->y_offset == 0) &&
           (state->jump_phase == ((state->frame - 1U) & 7U)),
           "actual bounce texel invokes the original jump constructor and frame phase");
}


static
void
_smoke_bonus_demo_controls(void)
{
  NativeBonusState *state = &g_BONUS_NATIVE_STATE;

  _smoke_bonus_reset();
  _smoke_bonus_open_ground();
  state->frame = 4;
  state->page = 0;
  bonus_native_state_set_macro(state, 0x15);
  _smoke_bonus_tick(0, 0);
  _smoke_bonus_tick(0, 0);
  _require((state->speed == 1) && (state->roll_ticks == 0),
           "actual recorded fire accelerates without becoming keyboard roll");
}


static
void
_smoke_bonus_replay_finish(void)
{
  NativeBonusState *state = &g_BONUS_NATIVE_STATE;
  u8 *saved_map;
  u32 sentinel;
  u32 step;
  u32 cursor;
  u16 gems;
  int lives = PlayerLives();
  int score = LevelRunScore();

  BonusQueueDemo(BONUS_DEMO_MAP, 1);
  gGame.state = GS_BONUS;
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  _require(StateEnter() >= 0, "actual recording owner for terminal replay regression");
  _require(BonusIsDemo() && sDemoPlayback && (g_BONUS_DEMO_INDEX == 0U),
           "demo mode and original playback flag begin together");
  for(sentinel = 0; sentinel < BONUS_DEMO_MACRO_BYTES; sentinel++)
    if((sDemoMacro[sentinel] & 0x80U) != 0U)
      break;
  _require((sentinel > 0U) && (sentinel < BONUS_DEMO_MACRO_BYTES),
           "shipped recording has a real predecessor and terminal byte");

  // Reuse the audited atlas diagnostic tail, never another allocation or raw bank.
  _require((BONUS_NATIVE_SCENE_BYTES + sizeof(sEventMap) + 8328U) < (512U * 1024U),
           "terminal replay snapshot leaves the modal owner untouched");
  saved_map = (((u8 *)g_BONUS_NATIVE_HISTORY.records - 64) + BONUS_NATIVE_SCENE_BYTES);
  memcpy(saved_map, sEventMap, sizeof(sEventMap));
  gems = state->gems;
  state->frame = 4;
  state->page = 0;
  state->intro_ticks = 0;
  state->pit_counter = 1;
  state->time_seconds = 1;
  state->last_hud_seconds = 1;
  g_BONUS_DEMO_INDEX = (sentinel - 1U);
  for(step = 0; (step < 3U) && (state->finish_counter == 0U); step++)
    BonusSim();
  _require((state->result == 3U) && (state->finish_counter == 1U) &&
           (g_BONUS_DEMO_INDEX == sentinel) && sDemoPlayback,
           "actual PIT timeout starts a finish spin without stopping recording playback");
  for(step = 0; (step < 6U) && sDemoPlayback; step++)
    BonusSim();
  _require((state->result == 1U) && (state->finish_counter == 2U) &&
           (g_BONUS_DEMO_INDEX == (sentinel + 1U)) && !sDemoPlayback &&
           BonusIsDemo() && (gGame.state == GS_BONUS),
           "actual sentinel replaces terminal result and restarts finish before clearing playback only");
  cursor = g_BONUS_DEMO_INDEX;
  for(step = 0; (step < 70U) && (gGame.state == GS_BONUS); step++)
    {
      BonusSim();
      _require(!sDemoPlayback && BonusIsDemo() && (g_BONUS_DEMO_INDEX == cursor),
               "sentinel freezes the recording cursor but retains attract ownership");
      _require((state->axis_x == 0) && (state->axis_y == 0) &&
               (state->forward_edge == 0U) && (state->jump_edge == 0U) &&
               (state->roll_ticks == 0),
               "terminal controls clear recorded axes and edges before continuing native physics");
    }

  _require((gGame.state == GS_MENU) && (state->result == 1U) &&
           (state->finish_counter == SmokeBonus_FINISH_FRAMES),
           "restarted native finish completes all original terminal frames");
  _require((state->gems == gems) && (memcmp(sEventMap, saved_map, sizeof(sEventMap)) == 0),
           "terminal replay retains exact real gem count and every event-map byte");
  _require((PlayerLives() == lives) && (LevelRunScore() == score),
           "clearing playback never releases demo reward isolation");
  StateExitFor(GS_BONUS);
  g_RESIDENT_GAME = -1;
  _require(!BonusIsDemo(), "actual exit releases the recording owner");
  kprintf("SMOKE actual replay PIT-terminal sentinel restart ownership map reward PASS\n");
}


static
void
_check_bonus_controls(void)
{
  LevelQueueAdvance(0);
  _require(BonusEnter(0) >= 0, "enter actual Bonus assets for native controls");
  _require(sAfterBonus == LEVEL_NO_BONUS,
           "standalone entry cancels abandoned campaign advance");
  g_BONUS_NATIVE_STATE.play_sound = _smoke_bonus_sound;
  _smoke_bonus_headings();
  _smoke_bonus_jump();
  _smoke_bonus_pickup_height();
  _smoke_bonus_sounds();
  g_BONUS_NATIVE_STATE.play_sound = sfx_play_original;
  _smoke_bonus_roll();
  _smoke_bonus_demo_controls();
  _smoke_bonus_terrain_events();
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  BonusExit();
  kprintf("SMOKE native Bonus headings512 jump pickup roll recorded-input terrain PASS\n");
}
