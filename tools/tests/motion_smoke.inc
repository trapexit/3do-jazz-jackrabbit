// Original map fixtures exercise motion bounds, platform riding/jumps and alternate exits.

// Isolated event/water fixtures select a viewport without advancing either clock.
// Integrated actor placement uses _hg_place's reset and real LevelStep settling.
static
void
_motion_view(s32 x_, s32 y_)
{
  sCamX = (x_ - (GAME_SCREEN_W / 2));
  sCamY = (y_ - (GAME_VIEW_H / 2));
  LevelClampCamera();
}


static
void
_motion_event_ticks(s32 x_, s32 y_, u32 ticks_)
{
  u32 start = g_EVENT_NATIVE_TICK;
  player_relocate(((x_ < PLAYER_BODY_HALF_WIDTH) ? PLAYER_BODY_HALF_WIDTH : x_),
                  ((y_ < PLAYER_BODY_HEIGHT) ? PLAYER_BODY_HEIGHT : y_));

  while((g_EVENT_NATIVE_TICK - start) < ticks_)
    {
      LevelAdvanceWater();
      EventUpdate(x_, y_);
      BulletsUpdate();
      if(EventNativeSteps() != 0U)
        {
          LevelEndNativeTick();
          LevelCommitWaterSurface();
        }
    }
}


static
int
_motion_find(int movement_)
{
  u32 cell;
  u32 type;

  for(cell = 0; cell < ((u32)gLevel.lw * gLevel.lh); cell++)
    {
      type = (gLevel.grid[(cell * 2U) + 1U] & 127U);
      if((type != 0U) && EventAllowed((int)type) &&
         (sTypes[type].movement == movement_))
        return _wa_admit_cell(cell);
    }

  _require(0, "required original motion actor exists in complete authored grid");
  return -1;
}


static
s32
_motion_surface(int index_, s32 *center_)
{
  NativeActor actor;
  Rect frame;

  _require(EventReadNative((u32)index_, &actor), "original platform has a live native copy");
  _require(EventNativeFrameRect(_native_animation(index_), 0, &frame),
           "original platform raw artwork bounds resolve");
  *center_ = (((actor.x + frame.rect_XLeft) * EVENT_QUARTER_PIXELS) +
              (((frame.rect_XRight - frame.rect_XLeft) * EVENT_QUARTER_PIXELS) / 2));
  return (actor.y + frame.rect_YTop);
}


static
void
_check_circle_motion(void)
{
  enum
    {
      CIRCLE_DRAW_INTERVAL = 100,
      NATIVE_ORBIT_TICKS = 1024,
      NATIVE_MAX_SINE_STEP_Q15 = 201,
      NATIVE_COORD_ERROR_PIXELS = 3
    };
  int index;
  int i;
  int radius;
  int radius_error;
  s32 dx;
  s32 dy;
  s32 center_y;
  s32 squared;
  int left = 0;
  int right = 0;
  NativeActor actor;
  NativeActor origin;
  Rect raw_frame;
  IndexedCelMember member;
  s32 observer_x;
  s32 observer_y;
  u32 start_tick;
  u32 orbit_ticks;

  _wa_open(56);
  index = _motion_find(29);
  _require(EventReadNative((u32)index, &origin), "circular native actor admitted");
  radius = (origin.record[25] * (origin.record[24] + 1));
  // Native cosine uses phase+255, not256. Bound its one-sample displacement,
  // two integer-coordinate floors and the extra negative-X pixel bias.
  radius_error = (NATIVE_COORD_ERROR_PIXELS +
                  ((((radius * 2) * NATIVE_MAX_SINE_STEP_Q15) + 65535) >> 16));
  center_y = origin.home_y;
  observer_x = ((origin.home_x * EVENT_QUARTER_PIXELS) + GAME_SCREEN_W);
  observer_y = (center_y + (PLAYER_BODY_HEIGHT / 2));
  // Wave motion publishes fine0..3 as the raw LEFT contact frame.
  for(i = 0; i < EVENT_QUARTER_PIXELS; i++)
    _require((EventNativeRawFrameRect(origin.record[5], (u8)i, &raw_frame) == 1) &&
             (((origin.home_x +
                ((radius + EVENT_QUARTER_PIXELS - 1) / EVENT_QUARTER_PIXELS) +
                raw_frame.rect_XRight) * EVENT_QUARTER_PIXELS) <=
               (observer_x - PLAYER_BODY_HALF_WIDTH)),
             "all actual raw circle head frames remain left of the observer body");
  for(i = 22; i <= 23; i++)
    _require((EventSpriteMember(origin.record[i], &member) == IndexedCelStatus_OK) &&
             (((origin.home_x * EVENT_QUARTER_PIXELS) +
                (origin.record[24] * origin.record[25]) + member.width) <=
               (observer_x - PLAYER_BODY_HALF_WIDTH)),
             "actual authored circle pieces remain left of the observer body");
  player_relocate(observer_x, observer_y);
  _level_reset_camera();
  for(i = 0; i < HgLimit_PLACEMENT_SETTLE_STEPS; i++)
    _smoke_native_event_tick();
  _require(EventReadNative((u32)index, &actor) &&
           (actor.cell_x == origin.cell_x) && (actor.cell_y == origin.cell_y) &&
           (actor.home_x == origin.home_x) && (actor.home_y == origin.home_y) &&
           (actor.record[20] == origin.record[20]) && (actor.record[4] == 29U) &&
           (actor.record[10] == 6U) &&
           (actor.record[24] == origin.record[24]) &&
           (actor.record[25] == origin.record[25]) &&
           (EventNativeCameraDeltaX() == 0) &&
           (FIXTOI(sPlayer.x) == observer_x) && (FIXTOI(sPlayer.y) == observer_y),
           "natural observer settling retains the same authored circular platform");
  start_tick = g_EVENT_NATIVE_TICK;
  // Native8:0987 multiplies tick by signed template magnitude+1, not speedDiv.
  orbit_ticks = NATIVE_ORBIT_TICKS;
  for(i = 0; (g_EVENT_NATIVE_TICK - start_tick) < orbit_ticks; i++)
    {
      EventUpdate(0, 0);
      BulletsUpdate();
      if(EventNativeSteps() != 0U)
        LevelEndNativeTick();
      _require(EventReadNative((u32)index, &actor) &&
               (actor.cell_x == origin.cell_x) && (actor.cell_y == origin.cell_y) &&
               (actor.home_x == origin.home_x) && (actor.home_y == origin.home_y) &&
               (actor.record[20] == origin.record[20]) && (actor.record[4] == 29U) &&
               (actor.record[10] == 6U) &&
               (actor.record[24] == origin.record[24]) &&
               (actor.record[25] == origin.record[25]),
               "same authored circular native copy remains in range");
      dx = (((actor.x * EVENT_QUARTER_PIXELS) + actor.record[7]) -
            (origin.home_x * EVENT_QUARTER_PIXELS));
      dy = ((s32)actor.y - center_y);
      squared = ((dx * dx) + (dy * dy));
      _require((squared >= ((radius - radius_error) * (radius - radius_error))) &&
               (squared <= ((radius + radius_error) * (radius + radius_error))),
               "real circular chain stays on its decoded radius");
      left |= (dx < 0);
      right |= (dx > 0);
      if((i % CIRCLE_DRAW_INTERVAL) == 0)
        _wa_present();
    }

  _require(left && right, "real circular platform traverses both sides of its anchor");
  kprintf("SMOKE native circular chain radius=%d complete orbit PASS\n", radius);
  LevelExit();
}


static
void
_check_platform_jump(void)
{
  int index;
  s32 x;
  s32 top;
  s32 actor_x;
  s32 rider_x;
  s32 before;
  u8 actor_fine;

  _wa_open(6);
  index = _motion_find(30);
  top = _motion_surface(index, &x);
  _hg_place(x, (top + 3));
  top = _motion_surface(index, &x);
  PlayerInit(&sPlayer, gLevel.startX, gLevel.startY);
  player_relocate(x, (top + 3));
  // Contact latches the rider after WORLD. Only the following pass can
  // use that latch to carry the player by the pendulum's displacement.
  _motion_event_ticks(x, (top + 3), 1);
  _require(g_EVENT_RIDER_INDEX == index, "real pendulum contact owns the rider before carry");
  actor_x = g_EVENT_ACTORS[index].x;
  actor_fine = g_EVENT_ACTORS[index].record[28];
  rider_x = sPlayer.x;
  _hg_guardian_step();
  top = _motion_surface(index, &x);
  _require(sPlayer.onGround && (FIXTOI(sPlayer.y) == (top + 3)),
           "native platform top-29 means public bottom three pixels below artwork top");
  // The coarse displacement wraps as a native quarter-coordinate word.
  actor_x = (s16)(u16)(g_EVENT_ACTORS[index].x - actor_x);
  actor_x = (s16)(u16)((actor_x * EVENT_QUARTER_PIXELS) +
                      ((s32)g_EVENT_ACTORS[index].record[28] - actor_fine));
  _require(sPlayer.x == (rider_x + ITOFIX(actor_x)),
           "real pendulum carries the rider by its actual coarse and fine horizontal displacement");
  _wa_present();
  before = sPlayer.y;
  _wa_input(ControlA);
  _wa_input(ControlA);
  _require((sPlayer.dy < 0) && (sPlayer.y < before), "rider jumps from real pendulum");
  EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  BulletsUpdate();
  if(EventNativeSteps() != 0U)
    LevelEndNativeTick();
  _require((sPlayer.dy < 0) && !sPlayer.onGround, "moving pendulum cannot recapture upward jump");
  _wa_present();
  LevelExit();
  kprintf("SMOKE native pendulum rider carry/jump PASS\n");
}


static
void
_check_vertical_motion(void)
{
  u32 cell;
  u32 type;
  int index = -1;
  s32 x;
  s32 y;
  s32 top;
  s32 bottom;
  u32 divisor;
  NativeActor actor;

  _wa_open(70);
  for(cell = 0; cell < ((u32)gLevel.lw * gLevel.lh); cell++)
    {
      type = (gLevel.grid[(cell * 2U) + 1U] & 127U);
      if((type == 0U) || !EventAllowed((int)type) || (sTypes[type].movement != 15))
        continue;
      x = (((cell % gLevel.lw) * TILE_SIZE) + 12);
      top = ((((cell / gLevel.lw) + 1U) * TILE_SIZE) -
             EventAnimOffset(sTypes[type].animL));
      bottom = (top + EventAnimOffset(sTypes[type].animL));
      if(LevelIsSolid(&gLevel, x, (top - 1)) &&
         !LevelIsSolid(&gLevel, x, (bottom + 1)) &&
         !LevelIsSolid(&gLevel, x, (bottom + 2)))
        {
          index = _wa_admit_cell(cell);
          break;
        }
    }

  _require(index >= 0, "real vertical pursuer starts under a masked ceiling");
  _require(EventReadNative((u32)index, &actor), "vertical pursuer native state resolves");
  x = (actor.x * EVENT_QUARTER_PIXELS);
  y = actor.y;
  _motion_view(x, y);
  divisor = ((u32)actor.record[15] + 1U);
  _motion_event_ticks((x - 64), (y - 100), divisor);
  _require(EventReadNative((u32)index, &actor) &&
           ((actor.x * EVENT_QUARTER_PIXELS) == x) && (actor.y == y),
           "real movement15 cannot pursue through source ceiling masks");
  _motion_event_ticks((x + 64), (y + 100), (2U * divisor));
  _require(EventReadNative((u32)index, &actor) &&
           ((actor.x * EVENT_QUARTER_PIXELS) == x) && (actor.y == (y + 2)),
           "real movement15 descends vertically at original byte counter cadence");
  _motion_event_ticks((x - 64), (y - 100), divisor);
  _require(EventReadNative((u32)index, &actor) &&
           ((actor.x * EVENT_QUARTER_PIXELS) == x) && (actor.y == (y + 1)),
           "real movement15 reverses pursuit without horizontal drift");
  _motion_event_ticks((x - 64), (y - 100), (2U * divisor));
  _require(EventReadNative((u32)index, &actor) && (actor.y == (y + 1)),
           "real vertical pursuer stops at its decoded ceiling");
  _motion_view(x, y);
  _wa_present();
  LevelExit();
  kprintf("SMOKE native vertical pursuit PASS\n");
}


static
void
_check_secret_route(void)
{
  int index;
  int destination;
  int step;
  u32 generation;
  NativeActor actor;
  Rect frame;
  ProjectileRect projectile;
  ProjectileHit hit;

  _wa_open(2);
  index = _wa_find_modifier(41);
  destination = kLevelTable[LevelCurrentIndex()].secret_index;
  _require((destination >= 0) &&
           (destination != kLevelTable[LevelCurrentIndex()].next_index),
           "alternate exit has a distinct original filename destination");
  generation = LevelGeneration();
  // LEVEL1.000 event35 at (157,50) is an authored one-hit secret switch.
  _wa_touch(index);
  _require(EventReadNative((u32)index, &actor) &&
           (actor.cell_x == 157U) && (actor.cell_y == 50U) &&
           (actor.record[9] == 1U) && (actor.record[10] == 41U) &&
           !level_is_fading() &&
           EventNativeFrameRect(_native_animation(index), actor.record[7], &frame),
           "positive-health secret switch does not trigger on contact");
  _smoke_projectile_rect(&projectile, (actor.x + frame.rect_XLeft),
                         (actor.y + frame.rect_YTop));
  hit.sound_x = ((actor.x + frame.rect_XLeft) * EVENT_QUARTER_PIXELS);
  _require(EventProjectileHit(&projectile, 1, &hit) &&
           EventReadNative((u32)index, &actor) && (actor.record[9] == 157U) &&
           !level_is_fading(), "real artwork wound arms the secret switch before contact");
  _wa_touch(index);
  _require((g_COMPLETION_REASON == 5) && level_is_fading() &&
           (LevelGeneration() == generation),
           "native secret contact starts reason5 fading, not ordinary completion tally or an immediate load");
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  for(step = 0; (step < 256) && (gGame.state == GS_LEVEL) &&
       !g_ENTRY_PENDING; step++)
    LevelStep();
  _require((step < 256) && (gGame.state == GS_LEVEL) && g_ENTRY_PENDING &&
           (sAfterBonus == destination) && (LevelGeneration() == generation),
           "real secret transition finishes native fading and queues its authored destination");
  LevelExit();
  _require(LevelEnter(LevelTakeEntryIndex()) >= 0,
           "the production deferred-entry consumer loads the queued secret destination");
  _require(LevelCurrentIndex() == destination,
           "secret advance consumes the authored filename route rather than the ordinary next level");
  _wa_present();
  LevelExit();
  kprintf("SMOKE alternate exit level2 -> secret level3 PASS\n");
}


static
void
_check_water_motion(void)
{
  enum { WATER_SINE_TURN_UNITS = 1024 };
  int index;
  int i;
  int trigger = -1;
  s32 home;
  s32 center;
  s32 surface;
  s32 low;
  s32 initial_surface;
  s32 high;
  s32 previous;
  s32 target;
  u32 start;
  u32 period;
  u32 travel_ticks;
  NativeActor actor;
  ProjectileRect projectile;
  ProjectileHit hit;
  Rect frame;
  u32 float_cell;
  u32 float_type;
  u16 float_home_x;
  u16 float_home_y;
  s32 observer_x;
  s32 observer_y;
  s32 previous_target;
  s32 native_target;
  s32 expected;
  u32 trigger_cell = 0;

  _wa_open(35);
  index = _motion_find(27);
  _require(EventReadNative((u32)index, &actor), "floating platform native state");
  home = actor.y;
  float_cell = ((actor.cell_y * gLevel.lw) + actor.cell_x);
  float_type = g_EVENT_TEMPLATE_TYPE[index];
  float_home_x = actor.home_x;
  float_home_y = actor.home_y;
  center = (FIXTOI(g_WATER_INITIAL_BASE) + WATER_SURFACE_OFFSET_PIXELS);
  _require(gLevel.hasWater &&
           (FIXTOI(gLevel.waterY) == FIXTOI(g_WATER_INITIAL_BASE)),
           "original wet world starts at its raw decoded surface before the first late wave");
  _motion_view((actor.x * EVENT_QUARTER_PIXELS), center);
  start = g_EVENT_NATIVE_TICK;
  while(g_EVENT_NATIVE_TICK == start)
    {
      LevelAdvanceWater();
      native_target = (FIXTOI(gLevel.waterY) - EventAnimOffset(_native_animation(index)));
      expected = home;
      if(native_target > home)
        expected++;
      if(native_target < home)
        expected--;
      EventUpdate(0, 0);
      BulletsUpdate();
      if(EventNativeSteps() != 0U)
        {
          LevelEndNativeTick();
          LevelCommitWaterSurface();
        }
    }

  // The real step snapshots the approach before its legitimate range retirement.
  // Edge admission may reuse the slot, so query the original cell's lifecycle.
  _require((g_EVENT_SUBMISSIONS[index].active == 1U) &&
           (g_EVENT_SUBMISSIONS[index].movement == 27U) &&
           (g_EVENT_SUBMISSIONS[index].type == float_type) &&
           (g_EVENT_SUBMISSIONS[index].home_x == float_home_x) &&
           (g_EVENT_SUBMISSIONS[index].home_y == float_home_y) &&
           (g_EVENT_SUBMISSIONS[index].x == actor.x) &&
           (g_EVENT_SUBMISSIONS[index].y == expected) &&
           !_native_cell_active(float_cell) && (_wa_native_cell(float_cell) < 0),
           "real floating platform snapshots its one-pixel visible-water approach before range retirement");
  index = _wa_admit_cell(float_cell);
  _require(EventReadNative((u32)index, &actor) &&
           (actor.cell_x == (float_cell % gLevel.lw)) &&
           (actor.cell_y == (float_cell / gLevel.lw)) &&
           (actor.home_x == float_home_x) && (actor.home_y == float_home_y) &&
           (g_EVENT_TEMPLATE_TYPE[index] == float_type) && (actor.record[4] == 27U),
           "same authored float reenters before the explicit off-screen snapshot");
  _motion_view((actor.x * EVENT_QUARTER_PIXELS), 0);
  _motion_event_ticks(0, 0, 1);
  _require((g_EVENT_SUBMISSIONS[index].active == 1U) &&
           (g_EVENT_SUBMISSIONS[index].movement == 27U) &&
           (g_EVENT_SUBMISSIONS[index].type == float_type) &&
           (g_EVENT_SUBMISSIONS[index].home_x == float_home_x) &&
           (g_EVENT_SUBMISSIONS[index].home_y == float_home_y) &&
           (g_EVENT_SUBMISSIONS[index].y ==
            ((actor.home_y + TILE_SIZE) -
             EventAnimOffset(g_EVENT_SUBMISSIONS[index].animation))),
           "off-screen water pins the settled floating platform to its native home");
  index = _wa_admit_cell(float_cell);
  observer_x = ((float_home_x * EVENT_QUARTER_PIXELS) + GAME_SCREEN_W);
  observer_y = (float_home_y + (PLAYER_BODY_HEIGHT / 2));
  player_relocate(observer_x, observer_y);
  _level_reset_camera();
  // Readmission advances native ticks without a water commit. Restore the real
  // complete boundary before choosing a wave phase; leave the float near home.
  for(i = 0; i < HgLimit_PLACEMENT_SETTLE_STEPS; i++)
    {
      LevelAdvanceWater();
      _smoke_native_event_tick();
      LevelCommitWaterSurface();
    }
  _require(EventReadNative((u32)index, &actor) &&
           (actor.cell_x == (float_cell % gLevel.lw)) &&
           (actor.cell_y == (float_cell / gLevel.lw)) &&
           (actor.home_x == float_home_x) && (actor.home_y == float_home_y) &&
           (g_EVENT_TEMPLATE_TYPE[index] == float_type) && (actor.record[4] == 27U) &&
           (actor.record[10] == 6U) &&
           (EventNativeRawFrameRect(actor.record[5], actor.record[7], &frame) == 1) &&
           (((actor.x + frame.rect_XRight) * EVENT_QUARTER_PIXELS) <=
             (observer_x - PLAYER_BODY_HALF_WIDTH)) &&
           (EventNativeCameraDeltaX() == 0) &&
           (FIXTOI(sPlayer.x) == observer_x) && (FIXTOI(sPlayer.y) == observer_y),
           "natural water boundaries retain the same authored float and safe observer before phase sampling");
  low = FIXTOI(gLevel.waterY);
  initial_surface = low;
  high = low;
  start = EventNativeTick();
  period = (WATER_SINE_TURN_UNITS / WATER_WAVE_ANGLE_PER_TICK);
  while((u16)(EventNativeTick() - start) < period)
    {
      LevelAdvanceWater();
      EventUpdate(0, 0);
      BulletsUpdate();
      if(EventNativeSteps() != 0U)
        {
          LevelEndNativeTick();
          LevelCommitWaterSurface();
        }
      surface = FIXTOI(gLevel.waterY);
      _require((surface >= (center - WATER_WAVE_AMPLITUDE_PIXELS)) &&
               (surface < (center + WATER_WAVE_AMPLITUDE_PIXELS)),
               "native signed water wave stays within its original amplitude");
      if(surface < low)
        low = surface;
      if(surface > high)
        high = surface;
    }

  _require((low == (center - WATER_WAVE_AMPLITUDE_PIXELS)) &&
           (high == ((center + WATER_WAVE_AMPLITUDE_PIXELS) - 1)),
           "one native water period reaches both signed Q15 extrema");
  _require(FIXTOI(gLevel.waterY) == initial_surface,
           "native water returns to the same surface after one complete period");
  _wa_present();
  for(i = 0; i < (gLevel.lw * gLevel.lh); i++)
    {
      u32 type = (gLevel.grid[((u32)i * 2U) + 1U] & 127U);
      s32 switch_top;

      if((type == 0U) || !EventAllowed((int)type) || (sTypes[type].modifier != 31))
        continue;
      switch_top = ((((i / gLevel.lw) + 1) * TILE_SIZE) -
                    EventAnimOffset(sTypes[type].animR));
      if(switch_top < FIXTOI(gLevel.water_base))
        {
          trigger_cell = (u32)i;
          trigger = _wa_admit_cell(trigger_cell);
          break;
        }
    }

  _require(trigger >= 0, "real wet-world lowering switch is resident");
  previous = gLevel.water_base;
  _require(EventReadNative((u32)trigger, &actor), "water switch has live native TOP");
  target = ITOFIX(actor.y);
  previous_target = gLevel.waterTarget;
  _require((actor.record[9] == 1U) && (actor.record[10] == 31U) &&
           EventNativeFrameRect(_native_animation(trigger), actor.record[7], &frame),
           "authored lowering switch has one positive hit point and current raw artwork");
  _smoke_projectile_rect(&projectile, (actor.x + frame.rect_XLeft),
                         (actor.y + frame.rect_YTop));
  hit.sound_x = ((actor.x + frame.rect_XLeft) * EVENT_QUARTER_PIXELS);
  _require(EventProjectileHit(&projectile, 1, &hit),
           "one genuine current-artwork projectile wound arms the authored water switch");
  _require(EventReadNative((u32)trigger, &actor) && (actor.record[9] == 157U) &&
           (actor.record[10] == 31U) &&
           (actor.cell_x == (trigger_cell % gLevel.lw)) &&
           (actor.cell_y == (trigger_cell / gLevel.lw)) &&
           (ITOFIX(actor.y) == target) && !EventProjectileHit(&projectile, 1, &hit) &&
           (gLevel.water_base == previous) && (gLevel.waterTarget == previous_target),
           "spent native switch health rejects another wound without moving water before real contact");
  _wa_touch(trigger);
  _require((gLevel.waterTarget == target) && (target < previous) &&
           (gLevel.water_base == previous),
           "real switch selects its artwork top without teleporting the water");
  travel_ticks = (u32)((FIXTOI((previous - target)) + WATER_MOVE_PIXELS - 1) /
                      WATER_MOVE_PIXELS);
  start = EventNativeTick();
  while((u16)(EventNativeTick() - start) < travel_ticks)
    {
      previous = gLevel.water_base;
      LevelAdvanceWater();
      _require((gLevel.water_base <= previous) && (gLevel.water_base >= target) &&
               ((previous - gLevel.water_base) <= ITOFIX(WATER_MOVE_PIXELS)),
               "water approaches the real target at at most two pixels per native tick");
      EventUpdate(0, 0);
      BulletsUpdate();
      if(EventNativeSteps() != 0U)
        {
          LevelEndNativeTick();
          LevelCommitWaterSurface();
        }
    }

  _require(gLevel.water_base == target, "real switch reaches its target exactly without overshoot");
  LevelAdvanceWater();
  EventUpdate(0, 0);
  BulletsUpdate();
  if(EventNativeSteps() != 0U)
    {
      LevelEndNativeTick();
      LevelCommitWaterSurface();
    }
  _require(gLevel.water_base == target, "water remains at its target after arrival");
  LevelExit();
  kprintf("SMOKE native water wave, floating platform and real switch PASS\n");
}


static
void
_check_aimed_shooter(void)
{
  enum
    {
      AIMED_TARGET_OFFSET_X_PX = 80,
      AIMED_TARGET_OFFSET_Y_PX = 160,
      NATIVE_EVENT_STEP_PX = 4
    };
  int index;
  int j;
  int seen = 0;
  int shot_index = -1;
  int energy;
  s32 x;
  s32 y;
  s32 px;
  s32 py;
  u16 anim;
  u32 start;
  u32 wait_ticks;
  HgShot shot;
  HgShot candidate;

  _wa_open(47);
  index = _motion_find(8);
  anim = g_EVENT_ACTORS[index].record[5];
  _require(EventAnimShoot(anim, 0, &x, &y), "original aimed-shooter muzzle resolves");
  // The lower-right open pocket separates the target from the original
  // ground walker and path actor; the old lower-left target took contact hits.
  {
    NativeActor actor;

    _require(EventReadNative((u32)index, &actor), "aimed shooter native muzzle origin");
    px = (((actor.x * EVENT_QUARTER_PIXELS) + x) +
          AIMED_TARGET_OFFSET_X_PX + PLAYER_BODY_HALF_WIDTH);
    py = ((actor.y + y) + AIMED_TARGET_OFFSET_Y_PX);
  }
  energy = player_energy();
  player_set_flying(1);
  _hg_place(px, py);
  BulletsShutdown();
  _require(sTypes[g_EVENT_TEMPLATE_TYPE[index]].bullet == 10, "real aimed-shooter carries original BULT10");
  // One viewport of native drift plus a complete decoded firing period.
  wait_ticks = (u32)(((GAME_SCREEN_W / NATIVE_EVENT_STEP_PX) *
                     ((u32)EventSpeedDiv(g_EVENT_TEMPLATE_TYPE[index]) + 1U)) +
                    sTypes[g_EVENT_TEMPLATE_TYPE[index]].bulletPeriod + 1);
  start = g_EVENT_NATIVE_TICK;
  while(((g_EVENT_NATIVE_TICK - start) < wait_ticks) && !seen)
    {
      // Real actor PRE pass precedes camera, status, contacts, projectiles and effects.
      LevelStep();
      for(j = 0; j < MAX_BULLETS; j++)
        {
          _require(hg_shot_read(j, &candidate), "aimed projectile snapshot");
          if(candidate.active && candidate.hostile && (candidate.definition == 10) &&
             (candidate.y < (py - (PLAYER_BODY_HEIGHT / 2))))
            {
              _require(candidate.dy > 0, "original aimed-shooter fires downward, not an upward RF pair");
              shot = candidate;
              shot_index = j;
              seen = 1;
            }
        }
    }
  _require(seen, "real aimed-shooter aligns and fires original BULT10");
  _require(player_energy() == energy,
           "aimed-shooter placement and alignment do not hurt the target");
  player_relocate(shot.x, (shot.y + (PLAYER_BODY_HEIGHT / 2)));
  _wa_input(0);
  _require(player_energy() == (energy - player_hit_points()),
           "real aimed projectile damages hero by exactly one native chunk");
  _require(hg_shot_read(shot_index, &candidate) && !candidate.active,
           "real aimed projectile is consumed by the production player update");
  _wa_present();
  LevelExit();
  kprintf("SMOKE native aimed-shooter alignment and BULT10 damage PASS\n");
}


enum
  {
    MOTION_FLOOR_SCAN_PX = 4,
    MOTION_FLOOR_RUNWAY_PX = 128,
    MOTION_ACCEL_OUTER_STEPS = 32,
    MOTION_FALL_SPEED_PX = 5,
    MOTION_RUN_MAX_PX = 6,
    MOTION_JUMP_IMPULSE_PX = 11,
    MOTION_GRAVITY_INTERVAL_TICKS = 2,
    MOTION_JUMP_ASCENT_TICKS = (MOTION_JUMP_IMPULSE_PX * MOTION_GRAVITY_INTERVAL_TICKS),
    MOTION_FALL_SWEEP_PX = (MOTION_FALL_SPEED_PX + 1),
    MOTION_FLOOR_CLEAR_PX = (PLAYER_BODY_HEIGHT +
                           (MOTION_JUMP_ASCENT_TICKS * MOTION_FALL_SWEEP_PX))
  };


static
int
_motion_has_runway(s32 x_, s32 y_)
{
  int dx;
  int dy;

  for(dx = -PLAYER_BODY_HALF_WIDTH;
      dx <= (MOTION_FLOOR_RUNWAY_PX + PLAYER_BODY_HALF_WIDTH);
      dx += MOTION_FLOOR_SCAN_PX)
    {
      if(!LevelIsSolid(&gLevel, (x_ + dx), y_))
        return 0;
      for(dy = 1; dy <= MOTION_FLOOR_CLEAR_PX; dy++)
        {
          if(LevelIsSolid(&gLevel, (x_ + dx), (y_ - dy)))
            return 0;
        }
    }

  return 1;
}


static
void
_motion_find_floor(s32 *x_, s32 *y_)
{
  s32 x;
  s32 y;

  for(y = TILE_SIZE; y < ((gLevel.lh - 1) * TILE_SIZE); y += MOTION_FLOOR_SCAN_PX)
    {
      for(x = TILE_SIZE; x < ((gLevel.lw - 5) * TILE_SIZE); x += MOTION_FLOOR_SCAN_PX)
        {
          if(_motion_has_runway(x, y))
            {
              *x_ = x;
              *y_ = (y + 1);
              return;
            }
        }
    }

  _require(0, "original masks provide a flat native player runway");
}


// An explicit placement must leave the entire native 32px body outside masks.
static
int
_motion_body_clear(s32 x_, s32 y_)
{
  int dx;
  int dy;

  for(dy = 1; dy <= PLAYER_BODY_HEIGHT; dy += TILE_GRAN)
    {
      for(dx = -PLAYER_BODY_HALF_WIDTH; dx <= PLAYER_BODY_HALF_WIDTH; dx += TILE_GRAN)
        {
          if(LevelIsSolid(&gLevel, (x_ + dx), (y_ - dy)))
            return 0;
        }
    }

  return 1;
}


static
void
_motion_check_wall(int direction_)
{
  s32 x;
  s32 y;
  s32 before;
  s32 quarter;
  s32 side = ((direction_ < 0) ? 1 : 8);
  int found = 0;

  // 5:876f probes native columns1/8 at rows8/18 before every one-pixel push.
  for(y = TILE_SIZE; (y < ((gLevel.lh - 1) * TILE_SIZE)) && !found;
      y += MOTION_FLOOR_SCAN_PX)
    {
      for(x = TILE_SIZE; x < ((gLevel.lw - 1) * TILE_SIZE); x += EVENT_QUARTER_PIXELS)
        {
          quarter = ((x - PLAYER_BODY_HALF_WIDTH) / EVENT_QUARTER_PIXELS);
          if(!native_mask_passable((u16)(quarter + side), (u16)(y - 24)) &&
             !native_mask_passable((u16)(quarter + side), (u16)(y - 14)) &&
             native_mask_passable((u16)(quarter + (9 - side)), (u16)(y - 24)) &&
             native_mask_passable((u16)(quarter + (9 - side)), (u16)(y - 14)))
            {
              found = 1;
              break;
            }
        }
    }

  _require(found, "original mask provides a native player wall");
  y -= MOTION_FLOOR_SCAN_PX;
  player_relocate(x, y);
  before = sPlayer.x;
  player_carry_native(direction_, 0);
  _require(sPlayer.x == before, "blocked one-pixel displacement never commits penetration");
  player_carry_native((direction_ * TILE_SIZE), 0);
  _require(sPlayer.x == before, "blocked tile-sized displacement never commits first pixel");
  player_carry_native((direction_ * (2 * TILE_SIZE)), 0);
  _require(sPlayer.x == before, "full carrier displacement still rejects its first blocked pixel");
  player_shift_horizontal(direction_);
  _require((sPlayer.x == (before + ITOFIX(direction_))) &&
           (player_native_quarter_x() ==
            (u16)((FIXTOI(before) - PLAYER_BODY_HALF_WIDTH) / 4)),
           "Queen full-pixel pull is unswept and does not prematurely rewrite the actor-pass quarter latch");
  player_relocate(x, y);
  player_carry_native(-direction_, 0);
  _require(sPlayer.x == (before - ITOFIX(direction_)), "wall contact permits moving away");
}


static
void
_motion_reset_floor(s32 x_, s32 y_)
{
  PlayerInit(&sPlayer, gLevel.startX, gLevel.startY);
  player_relocate(x_, y_);
  sPlayer.onGround = 1;
}


static
void
_motion_step_player(u32 buttons_)
{
  PlayerUpdate(&sPlayer, &gLevel, buttons_);
  if(g_EFFECTS_TICK != g_MOTION_TICK)
    player_resolve_native_pose();
  player_step_native_status();
  player_step_native_effects();
}


static
void
_motion_check_native_player_contracts(s32 x_, s32 y_)
{
  s32 before;
  s32 top;
  int direction;
  int step;

  _motion_reset_floor(x_, y_);
  player_carry_native((2 * TILE_SIZE), (-2 * TILE_SIZE));
  _require((sPlayer.x == ITOFIX(x_ + (2 * TILE_SIZE))) &&
           (sPlayer.y == ITOFIX(y_ - (2 * TILE_SIZE))),
           "native carrier applies the complete two-axis displacement beyond the former tile cap");
  // 5:8837 lowers Jazz until a foot probe (columns2/6, row31) closes.
  top = (FIXTOI(sPlayer.y) - PLAYER_BODY_HEIGHT);
  for(step = 0; step < (3 * TILE_SIZE); step++, top++)
    if(!native_mask_passable((u16)(player_native_quarter_x() + 2U), (u16)(top + 31)) ||
       !native_mask_passable((u16)(player_native_quarter_x() + 6U), (u16)(top + 31)))
      break;
  player_carry_native(0, (3 * TILE_SIZE));
  _require((step > 0) && (step < (3 * TILE_SIZE)) &&
           (sPlayer.y == ITOFIX(top + PLAYER_BODY_HEIGHT)),
           "large downward carrier sweeps every crossed floor pixel without tunnelling");
  player_spring_native(-20);
  player_support_platform(y_);
  _require((sPlayer.y == ITOFIX(y_ + 3)) && (sPlayer.dy == 0) &&
           sPlayer.onGround && (g_JUMP_VELOCITY == ITOFIX(-20)),
           "native platform support resolves top-29 without cancelling a spring launch");
  player_spring_native(-20);
  player_support_bridge(y_);
  _require((sPlayer.y == ITOFIX(y_ + 2)) && (sPlayer.dy == 0) &&
           sPlayer.onGround && (g_JUMP_VELOCITY == ITOFIX(-20)),
           "bridge top-30 is genuinely one pixel above platform support");

  native_actor_random_reset(0x12345678U);
  _motion_reset_floor(x_, y_);
  sPlayer.dx = ITOFIX(4);
  _motion_step_player(ControlRight | ControlA);
  _require((g_JUMP_STYLE == 7) && (sPlayer.dy < 0) &&
           (native_actor_random(65535U) == 31231U),
           "high-speed jump consumes exactly one original shared RNG draw and initialization cannot clone or reset it");

  for(direction = -1; direction <= 1; direction += 2)
    {
      _motion_reset_floor((x_ + ((direction > 0) ? 96 : 32)), y_);
      PlayerFullHeal();
      sPlayer.facing = direction;
      PlayerDamage(8);
      _require((sPlayer.dx == ITOFIX(-direction * 4)) &&
               (sPlayer.dy == ITOFIX(-5)) && !player_is_flying() &&
               (player_animation_slot() == ((direction > 0) ? 13 : 12)),
               "native wound stores facing and starts real opposite knockback and hurt animation");
      before = sPlayer.x;
      _motion_step_player(0);
      _require((sPlayer.x == (before - ITOFIX(direction * 4))) &&
               (sPlayer.dy < 0) && g_HURT_STUN,
               "hurt suppresses controls without freezing the actual native movement");
      for(step = 0; (step < 128) && g_HURT_STUN; step++)
        _motion_step_player(0);
      _require((step < 128) && !g_HURT_STUN && sPlayer.onGround &&
               (g_HURT_FLASH >= PlayerLife_HURT_CLEAR),
               "real floor support clears stun before the independent flash threshold expires");
    }

  _motion_reset_floor((x_ + 64), y_);
  PlayerFullHeal();
  PlayerDamage(8);
  before = sPlayer.y;
  player_spring_native(-20);
  _require(!g_HURT_STUN && (sPlayer.y == (before - ITOFIX(4))),
           "native spring immediately lifts four pixels and clears hurt instead of manufacturing a height target");
  _motion_step_player(0);
  _require((sPlayer.dy == ITOFIX(-12)) && (sPlayer.y < (before - ITOFIX(4))),
           "signed spring authority retains its true raw value while native ascent clamps to twelve pixels");

  _motion_reset_floor((x_ + 64), (y_ - 64));
  player_set_flying(1);
  _motion_step_player(ControlUp);
  _require(sPlayer.dy == ITOFIX(-2), "native airboard Up assigns two pixels directly, not ordinary acceleration");
  player_collect_native_mode(23);
  player_set_flying(0);
  before = sPlayer.y;
  _motion_step_player(0);
  // Original 5:819a..81ea sweeps indices 0 through abs(dy), inclusive.
  _require(player_is_flying() && (sPlayer.dy == ITOFIX(-2)) &&
           (sPlayer.y == (before - ITOFIX(3))),
           "mode2222 keeps its velocity and inclusive ascent after ordinary board-off");
  player_collect_native_mode(22);
  _require(player_is_flying(), "base animation restoration does not invent a mode2222 clear");
  _motion_reset_floor(x_, y_);
  PlayerFullHeal();
}


static
s32
_motion_jump_apex(s32 x_, s32 y_, int held_)
{
  s32 apex;
  u32 ticks = 0;

  _motion_reset_floor(x_, y_);
  apex = sPlayer.y;
  // Native -11 jump authority rises by one every other tick while held.
  // Stop at the first apex; do not sample a second auto-jump after landing.
  while(ticks < MOTION_JUMP_ASCENT_TICKS)
    {
      _wa_input((held_ || (ticks == 0)) ? ControlA : 0);
      ticks++;

      if(sPlayer.y < apex)
        apex = sPlayer.y;
      if(ticks == 1)
        _require((sPlayer.y < ITOFIX(y_)) && (sPlayer.dy < 0) && !sPlayer.onGround,
                 "native jump leaves its supporting floor with upward velocity");
      if((ticks > 1) && (sPlayer.dy >= 0))
        break;
    }

  _require((sPlayer.dy >= 0) && (apex < ITOFIX(y_)),
           "native jump reaches its apex within the original impulse/gravity bound");

  return apex;
}


static
void
_check_player_mask_motion(void)
{
  s32 x;
  s32 y;
  s32 before;
  s32 previous_speed;
  s32 first_speed = 0;
  s32 held_apex;
  s32 released_apex;
  int step;

  _wa_open(0);
  _motion_check_wall(1);
  _motion_check_wall(-1);
  _motion_find_floor(&x, &y);
  _motion_check_native_player_contracts(x, y);
  _motion_reset_floor(x, (y - MOTION_FALL_SWEEP_PX));
  sPlayer.onGround = 0;
  sPlayer.dy = ITOFIX(MOTION_FALL_SPEED_PX);
  _wa_wait(1);
  _require((sPlayer.y == ITOFIX(y - 1)) && (sPlayer.dy == 0) && sPlayer.onGround,
           "inclusive downward sweep commits the first blocked top+32 pixel");
  _wa_wait(8);
  _require((sPlayer.y == ITOFIX(y)) && sPlayer.onGround,
           "the distinct PRE top+31 support probe settles exactly one further pixel");
  _motion_reset_floor(x, y);
  previous_speed = 0;
  for(step = 0; step < MOTION_ACCEL_OUTER_STEPS; step++)
    {
      before = sPlayer.x;
      _wa_input(ControlRight);
      _require((sPlayer.y == ITOFIX(y)) && sPlayer.onGround,
               "native ground acceleration keeps the feet on their original masks");
      _require((EventNativeSteps() == 1U) && (sPlayer.dx > 0) &&
               (sPlayer.dx >= previous_speed) &&
               (sPlayer.dx <= ITOFIX(MOTION_RUN_MAX_PX)) &&
               (sPlayer.x == (before + sPlayer.dx)),
               "each ordinary call accelerates and integrates one full native ground tick");
      if(first_speed == 0)
        first_speed = sPlayer.dx;
      previous_speed = sPlayer.dx;
    }

  _require(previous_speed > first_speed,
           "frame-coupled native ground calls retain sustained original acceleration");

  held_apex = _motion_jump_apex(x, y, 1);
  released_apex = _motion_jump_apex(x, y, 0);
  _require(held_apex < released_apex, "holding jump produces a higher native arc than early release");
  LevelExit();
  kprintf("SMOKE player walls/grounding/native acceleration/variable jump PASS\n");
}




// Placement changes no source masks or water state and resets player input.
static
void
_motion_place_surface(s32 x_, s32 y_)
{
  PlayerInit(&sPlayer, gLevel.startX, gLevel.startY);
  player_relocate(x_, y_);
}


static
void
_motion_check_surface_press(s32 x_, s32 y_)
{
  Player before_player;
  s32 before;
  s32 surface_depth = (y_ - FIXTOI(gLevel.waterY));
  u32 tick;
  u32 previous_buttons;

  _motion_place_surface(x_, y_);
  _smoke_request_pause(0);
  previous_buttons = sPrevButtons;
  tick = g_MOTION_TICK;
  memcpy(&before_player, &sPlayer, sizeof(before_player));
  PlayerUpdate(&sPlayer, &gLevel, ControlA);
  _require((memcmp(&sPlayer, &before_player, sizeof(sPlayer)) == 0) &&
           (g_MOTION_TICK == tick) && (sPrevButtons == previous_buttons) &&
           !g_JUMP_EDGE_PENDING && !g_FIRE_EDGE_PENDING && !g_WEAPON_EDGE_PENDING,
           "paused surface input freezes motion and neither consumes nor queues a jump edge");
  gGame.padPressed = ControlStart;
  _advance_game();
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  y_ = (FIXTOI(gLevel.waterY) + surface_depth);
  _motion_place_surface(x_, y_);
  before = sPlayer.y;
  PlayerUpdate(&sPlayer, &gLevel, ControlA);
  _require((sPlayer.dy < 0) && (sPlayer.y < before),
           "first unpaused surface press leaps on its own full native frame");
  _motion_place_surface(x_, y_);
  PlayerUpdate(&sPlayer, &gLevel, 0);
  PlayerUpdate(&sPlayer, &gLevel, ControlA);
  _require(sPlayer.dy < 0, "surface press on an immediate native tick leaps");
  player_relocate(x_, y_);
  sPlayer.dy = 0;
  g_JUMP_VELOCITY = 0;
  PlayerUpdate(&sPlayer, &gLevel, ControlA);
  _require(sPlayer.dy >= 0, "held surface jump does not generate a second edge");
  PlayerUpdate(&sPlayer, &gLevel, 0);
  player_relocate(x_, y_);
  sPlayer.dy = 0;
  g_JUMP_VELOCITY = 0;
  PlayerUpdate(&sPlayer, &gLevel, ControlA);
  _require(sPlayer.dy < 0, "release followed by another surface press permits another leap");
}


static
void
_motion_check_surface_tap(s32 x_, s32 y_)
{
  u32 previous_buttons;
  s32 before_dy;
  s32 surface_depth = (y_ - FIXTOI(gLevel.waterY));

  _motion_place_surface(x_, y_);
  _smoke_request_pause(0);
  previous_buttons = sPrevButtons;
  before_dy = sPlayer.dy;
  PlayerUpdate(&sPlayer, &gLevel, ControlA);
  PlayerUpdate(&sPlayer, &gLevel, 0);
  _require((sPrevButtons == previous_buttons) && !g_JUMP_EDGE_PENDING &&
           (sPlayer.dy == before_dy),
           "a complete paused surface tap neither changes input history nor queues a jump");
  gGame.padPressed = ControlStart;
  _advance_game();
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  PlayerUpdate(&sPlayer, &gLevel, 0);
  _require(sPlayer.dy >= 0, "unpausing cannot replay a tap made entirely while frozen");
  y_ = (FIXTOI(gLevel.waterY) + surface_depth);
  _motion_place_surface(x_, y_);
  PlayerUpdate(&sPlayer, &gLevel, ControlA);
  PlayerUpdate(&sPlayer, &gLevel, 0);
  _require(sPlayer.dy < 0, "short surface tap starts immediately and continues after release");
  player_relocate(x_, y_);
  sPlayer.dy = 0;
  g_JUMP_VELOCITY = 0;
  PlayerUpdate(&sPlayer, &gLevel, 0);
  _require(sPlayer.dy >= 0, "released surface tap is consumed only once");
  PlayerUpdate(&sPlayer, &gLevel, ControlA);
  _require(sPlayer.dy < 0, "new press after a consumed short tap creates a fresh edge");
  _motion_place_surface(x_, (y_ + TILE_SIZE));
  PlayerUpdate(&sPlayer, &gLevel, ControlA);
  _require((sPlayer.dy < 0) && (g_JUMP_VELOCITY >= ITOFIX(-3)),
           "deep-water edge produces the original integer impulse divided by three");
  player_relocate(x_, y_);
  sPlayer.dy = 0;
  g_JUMP_VELOCITY = 0;
  PlayerUpdate(&sPlayer, &gLevel, ControlA);
  _require((sPlayer.dy >= 0) && !g_JUMP_EDGE_PENDING,
           "consumed deep-water stroke is not saved as a new surface edge");
}


static
void
_motion_check_surface_reset(s32 x_, s32 y_)
{
  enum { SURFACE_DEATH_WAIT_STEPS = 256 };
  int step;

  _motion_place_surface(x_, y_);
  PlayerUpdate(&sPlayer, &gLevel, ControlA);
  _motion_place_surface(x_, y_);
  PlayerUpdate(&sPlayer, &gLevel, 0);
  PlayerUpdate(&sPlayer, &gLevel, 0);
  _require(sPlayer.dy >= 0, "player reinitialization discards prior surface-jump input");
  _motion_place_surface(x_, y_);
  PlayerUpdate(&sPlayer, &gLevel, ControlA);
  player_kill();
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  for(step = 0; (step < SURFACE_DEATH_WAIT_STEPS) &&
       (PlayerIsDying() || player_is_restoring()); step++)
    LevelStep();
  _require(!PlayerIsDying() && !player_is_restoring(),
           "surface-edge death test completes both production death and31-tick restoration");
  player_relocate(x_, y_);
  sPlayer.dy = 0;
  PlayerUpdate(&sPlayer, &gLevel, 0);
  PlayerUpdate(&sPlayer, &gLevel, 0);
  _require(sPlayer.dy >= 0, "death and respawn discard prior surface-jump input");
}


static
void
_check_surface_jump_edges(void)
{
  enum { SURFACE_POOL_LEVEL = 70, SURFACE_POOL_RAW_Y = 416,
         SURFACE_FEET_DEPTH_PX = (PLAYER_BODY_HEIGHT + 5) };
  const s32 x = (TILE_SIZE + PLAYER_BODY_HALF_WIDTH);
  s32 y;
  s32 probe_y;

  // LEVEL0.014 starts at W2010, placing the deep body beyond row2047.
  // LEVEL0.038 has a clear authored pool at x48 across its surface wave.
  _wa_open(SURFACE_POOL_LEVEL);
  _require(gLevel.hasWater && (FIXTOI(gLevel.waterY) == SURFACE_POOL_RAW_Y),
           "LEVEL0.038 loads its authored water surface");
  y = (FIXTOI(gLevel.waterY) + SURFACE_FEET_DEPTH_PX);
  // Reserve one tile of ascent and one below the deep placement for the
  // visible wave (up to30 pixels below the initial line after Start).
  for(probe_y = (y - TILE_SIZE); probe_y <= (y + (2 * TILE_SIZE)); probe_y += TILE_SIZE)
    _require(_motion_body_clear(x, probe_y), "real water has unobstructed surface-jump room");
  _motion_check_surface_press(x, y);
  y = (FIXTOI(gLevel.waterY) + SURFACE_FEET_DEPTH_PX);
  _motion_check_surface_tap(x, y);
  y = (FIXTOI(gLevel.waterY) + SURFACE_FEET_DEPTH_PX);
  _motion_check_surface_reset(x, y);
  LevelExit();
  kprintf("SMOKE surface jump paused-input/immediate/held/release/repress/reinit/death PASS\n");
}


static
void
_motion_check_loaded_tail(void)
{
  static const s8 expected_y[12] =
    {
      0, 0, 0, 0, 0, 0, 1, -2, 0, -2, 0, 0
    };
  Rect bounds;
  u8 value;
  u32 offset;
  u32 frame;

  _wa_open(0);
  for(offset = 0; offset < 64U; offset++)
    {
      _require(_native_animation_byte((8192U + offset), &value),
               "complete native synthetic record is readable");
      _require(value == (((offset == 7U) || (offset == 9U)) ? 254U :
                         ((offset == 6U) ? 1U : 0U)),
               "native safety initialization preserves all six source writes");
    }

  _require(!_native_animation_byte(8256U, &value),
           "loaded animation accessor never reads past the actual8256-byte allocation");
  for(frame = 19; frame <= 30; frame++)
    {
      _require(EventNativeRawFrameRect(127, (u8)frame, &bounds) == 1,
               "shipping LEFT127 raw frame survives its cross-record Y read");
      _require(bounds.rect_YTop == expected_y[(frame - 19)],
               "known source tail bytes and declared native safety bytes stay distinct from normalization");
    }

  _require((EventSpriteHeight(254) == 32U) &&
           EventNativeRawFrameRect(128, 0, &bounds) &&
           ((bounds.rect_XRight - bounds.rect_XLeft) == 8) &&
           ((bounds.rect_YBottom - bounds.rect_YTop) == 32),
           "loaded synthetic sprite254 globally retains its original8-quarter by32-pixel geometry");
  LevelExit();
}


static
void
_motion_check_grid_forces(void)
{
  EventTypeRec source_type;
  EventPlayerEnvironment environment;
  s32 x;
  s32 y;
  s32 before;
  int sound_played;
  Player before_player;
  u32 previous_buttons;

  _wa_open(4);
  x = ((26 * TILE_SIZE) + PLAYER_BODY_HALF_WIDTH);
  y = ((7 * TILE_SIZE) + PLAYER_BODY_HEIGHT);
  _require((gLevel.grid[((((7U * gLevel.lw) + 26U) * 2U) + 1U)] & 127U) == 28U,
           "LEVEL0.001 authored tube28 occupies26,7");
  _motion_place_surface(x, y);
  _smoke_request_pause(0);
  sound_played = g_EVENT_CONTACT_PLAYED;
  previous_buttons = sPrevButtons;
  memcpy(&before_player, &sPlayer, sizeof(before_player));
  PlayerUpdate(&sPlayer, &gLevel, ControlC);
  _require((memcmp(&sPlayer, &before_player, sizeof(sPlayer)) == 0) &&
           (BulletCount() == 0) && (g_EVENT_CONTACT_PLAYED == sound_played) &&
           !g_FIRE_EDGE_PENDING && (sPrevButtons == previous_buttons),
           "paused input freezes grid force, contact sound and firing without queuing an edge");
  gGame.padPressed = ControlStart;
  _advance_game();
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  _motion_place_surface(x, y);
  _motion_step_player(ControlC);
  _require((sPlayer.x == ITOFIX(x)) && (sPlayer.y == ITOFIX(y - 13)) &&
           (sPlayer.dx == 0) && (sPlayer.dy == ITOFIX(-12)) &&
           g_NATIVE_ENV_ACTIVE && g_EVENT_CONTACT_ACTIVE && (BulletCount() == 1),
           "first unpaused press fires while the real tube applies signed20 ascent, original12 cap and inclusive13-pixel sweep");
  player_relocate(PLAYER_BODY_HALF_WIDTH, PLAYER_BODY_HEIGHT);
  _require((gLevel.grid[1] & 127U) == 0U, "tube departure uses actual empty source cell0,0");
  _player_sample_environment(&sPlayer);
  _require(!g_NATIVE_ENV_ACTIVE && !g_EVENT_CONTACT_ACTIVE &&
           (sPlayer.dy == ITOFIX(-80)) && g_NATIVE_HEAD_OPEN && !g_JUMP_ACTIVE,
           "leaving negative tube authority loads signed fourfold exit velocity before physics");

  // This valid template edge is absent from the shipped corpus. Keep the grid
  // and all other original template bytes real, and restore the one input byte.
  source_type = sTypes[28];
  sTypes[28].magnitude = 0;
  player_relocate((x + 17), y);
  _player_sample_environment(&sPlayer);
  _require((sPlayer.x == ITOFIX(x + 32)) &&
           (player_native_quarter_x() == (u16)(((x + 32) - 16) / 4)),
           "zero-horizontal native tube rounds full X before synchronizing the quarter latch");
  sTypes[28] = source_type;
  _require(EventNativePlayerEnvironment(x, y, 1, &environment) &&
           (environment.dx == 10) && (environment.dy == -20) &&
           (_player_open_at((x - 16), (y - 32), 3, 31) ==
            _player_open_at(((x - 16) + 8192), ((y - 32) + 2048), 3, 31)),
           "immutable grid force is separate from the original13-bit X and11-bit Y mask wrap");
  LevelExit();

  _wa_open(11);
  x = ((6 * TILE_SIZE) + PLAYER_BODY_HALF_WIDTH);
  y = ((37 * TILE_SIZE) + PLAYER_BODY_HEIGHT);
  _motion_place_surface(x, y);
  _motion_step_player(0);
  _require(g_NATIVE_ENV_ACTIVE && (sPlayer.dx == ITOFIX(1)) &&
           (sPlayer.x == ITOFIX(x + 1)) && (sPlayer.dy == 0),
           "actual supported positive belt accelerates one pixel toward signed2 without fabricated direct motion");
  // At y-12 the probes are still in solid tile131 row 4. At y+1,
  // both feet sample open tile110 while the event probe stays on belt22.
  player_relocate(x, (y + 1));
  _require(_player_probe(3, 31) && _player_probe(5, 31) &&
           !EventNativePlayerSupported() && _sample_contact_type(x, (y + 1), 0) == &sTypes[22],
           "airborne belt control retains the real event but neither foot is supported");
  _player_sample_environment(&sPlayer);
  _require(!g_NATIVE_ENV_ACTIVE,
           "actual belt refuses its force while both PRE foot probes are open");
  LevelExit();

  _wa_open(9);
  x = ((2 * TILE_SIZE) + PLAYER_BODY_HALF_WIDTH);
  y = ((11 * TILE_SIZE) + PLAYER_BODY_HEIGHT);
  _motion_place_surface(x, y);
  before = sPlayer.x;
  _motion_step_player(0);
  _require(g_NATIVE_ENV_ACTIVE && (sPlayer.dx == ITOFIX(-1)) &&
           (sPlayer.x == (before - FIX_SCALE)),
           "actual negative float force accelerates in air instead of requiring belt support");
  LevelExit();
}


static
void
_motion_check_ordinary_pose_probes(void)
{
  s32 before;
  int previous_half;

  _wa_open(0);
  // This checks pose selection, not the separate retained-pose half pass.
  previous_half = EventNativeAccelerationGate();
  EventSetNativeAccelerationGate(1);
  _motion_place_surface(1932, 36);
  _player_sample_environment(&sPlayer);
  sPlayer.dx = FIX_SCALE;
  g_NATIVE_BUTTONS = ControlRight;
  player_resolve_native_pose();
  _require(g_STATUS_AIRBORNE && g_NATIVE_LOW_OPEN && !g_NATIVE_DEEP_OPEN &&
           (player_animation_slot() == PA_RWALK),
           "real shallow mask gap uses PRE40 open distinction rather than approximate onGround fall");
  _motion_place_surface(32, 32);
  _player_sample_environment(&sPlayer);
  sPlayer.dx = FIX_SCALE;
  g_NATIVE_BUTTONS = ControlRight;
  player_resolve_native_pose();
  _require(g_STATUS_AIRBORNE && g_NATIVE_DEEP_OPEN &&
           (player_animation_slot() == PA_RFALL),
           "real fully open PRE31 and40 probes select ordinary airborne fall");
  _motion_place_surface(1924, 36);
  _player_sample_environment(&sPlayer);
  sPlayer.dx = FIX_SCALE;
  g_NATIVE_BUTTONS = ControlRight;
  player_resolve_native_pose();
  _require(!g_STATUS_AIRBORNE && !g_NATIVE_LOW_OPEN && !g_NATIVE_DEEP_OPEN &&
           (player_animation_slot() == PA_RWALK),
           "real closed PRE31 masks independently clear the34 and40 gates");
  _motion_place_surface(324, 36);
  _player_sample_environment(&sPlayer);
  before = sPlayer.y;
  sPlayer.dy = ITOFIX(-4);
  _player_integrate_native(&sPlayer, &gLevel, 1, 0);
  _require(!g_NATIVE_HEAD_OPEN && (sPlayer.y == before) &&
           (sPlayer.dy == 0) && (g_JUMP_VELOCITY == 0),
           "real closed PRE0 head probes stop ascent before its inclusive movement sweep");
  EventSetNativeAccelerationGate(previous_half);
  LevelExit();
}


static
void
_motion_next_player_tick(u32 buttons_)
{
  u32 tick = g_MOTION_TICK;

  _motion_step_player(buttons_);
  _require(g_MOTION_TICK == (tick + 1U), "each player input call advances one full native tick");
}


static
void
_motion_check_native_fire_cadence(void)
{
  u32 tick;
  int i;

  _wa_open(0);
  player_begin_run();
  _motion_place_surface(32, 32);
  player_set_flying(1);
  player_add_weapon_ammo(0, 20);
  player_add_rapid_fire();
  _motion_next_player_tick(ControlC);
  _require((player_weapon_ammo(0) == 19) && (BulletCount() == 1),
           "first native PRE fire spends one real ammo and admits one shared projectile");
  for(i = 1; i <= 15; i++)
    {
      _motion_next_player_tick(ControlC);
      _require(player_weapon_ammo(0) == 19,
               "first rapid pickup cannot repeat at or inside its original15-tick boundary");
    }

  _motion_next_player_tick(ControlC);
  _require((player_weapon_ammo(0) == 18) && (BulletCount() == 2),
           "strictly outside15 ticks admits the next PRE shot, not old63 divided by pickup count");
  _motion_next_player_tick(0);
  _motion_next_player_tick(ControlC);
  _require(player_weapon_ammo(0) == 17,
           "release and repress bypass rapid repeat delay through the independent held latch");
  tick = 65535U;
  g_MOTION_TICK = tick;
  g_STATUS_TICK = tick;
  g_EFFECTS_TICK = tick;
  _motion_next_player_tick(ControlC);
  _require((g_LAST_FIRE_TICK == 65535U) && (player_weapon_ammo(0) == 16),
           "PRE fire records the physical65535 word rather than its POST wrap");
  _motion_next_player_tick(ControlC);
  _require((g_LAST_FIRE_TICK == 0U) && (player_weapon_ammo(0) == 15),
           "zero-extended original cadence comparison admits across the source word wrap");
  LevelExit();
}


static
void
_motion_check_loaded_tnt_shake(void)
{
  s32 camera_x;
  s32 camera_y;
  u32 random;
  u32 tick;
  int tnt_count;

  _wa_open(0);
  _require(gLevel.nativeEnvironment[1] < 3U,
           "loaded shake fixture uses the original ordinary vertical camera mode");
  LevelBeginNativeTnt();
  _smoke_request_pause(0);
  random = g_NATIVE_RANDOM;
  camera_x = sCamX;
  camera_y = sCamY;
  tick = EventNativeTick();
  tnt_count = g_TNT_SHAKE_COUNTER;
  EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  LevelStep();
  _require((EventNativeSteps() == 0U) && (EventNativeTick() == tick) &&
           (g_TNT_SHAKE_COUNTER == tnt_count) && (g_NATIVE_RANDOM == random) &&
           (sCamX == camera_x) && (sCamY == camera_y),
           "paused event and level consumers neither decrement TNT nor sample RNG or move camera");
  gGame.padPressed = ControlStart;
  _advance_game();
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  LevelBeginNativeTnt();
  native_actor_random_reset(0x12345678U);

  // Isolate the real camera stage at a known zero-error target. No actor or
  // constructor is fabricated, and the original shared RNG owner is exercised.
  sCamX = 1024;
  sCamY = 256;
  player_relocate((sCamX + 146 + PLAYER_BODY_HALF_WIDTH),
                  (sCamY + 78 + PLAYER_BODY_HEIGHT));
  sPlayer.dx = 0;
  sPlayer.dy = 0;
  LevelClearNativeCameraOffsets();
  g_CAMERA_Y_HISTORY[0] = 0;
  g_CAMERA_Y_HISTORY[1] = 0;
  g_CAMERA_HISTORY_HEAD = 0;
  g_EVENT_NATIVE_TICK = 0;
  camera_x = sCamX;
  camera_y = sCamY;
  LevelAdvanceNativeCamera();
  _require((g_TNT_SHAKE_COUNTER == 9) && (g_NATIVE_RANDOM == 0x79ffb5beU) &&
           (sCamX == (camera_x + 5)) && (sCamY == camera_y) &&
           (g_CAMERA_IMPULSE_X == 4) && (g_CAMERA_IMPULSE_Y == 0),
           "PRE0 consumes original X5 then Y-1 before camera movement and only then decays each axis");
  g_EVENT_NATIVE_TICK = 1;
  random = g_NATIVE_RANDOM;
  LevelAdvanceNativeCamera();
  _require((g_TNT_SHAKE_COUNTER == 9) && (g_NATIVE_RANDOM == random) &&
           (g_CAMERA_IMPULSE_X == 3) && (g_CAMERA_IMPULSE_Y == 0),
           "PRE1 camera decays prior impulse without resampling or spending another TNT count");

  g_COMPLETION_PHASE = 1;
  g_COMPLETION_CAMERA_X = (sCamX + 100);
  g_COMPLETION_CAMERA_Y = (sCamY + 100);
  g_EVENT_NATIVE_TICK = 4;
  camera_x = sCamX;
  camera_y = sCamY;
  LevelAdvanceNativeCamera();
  _require((g_TNT_SHAKE_COUNTER == 8) && (g_NATIVE_RANDOM == 0xf25cf394U) &&
           (g_CAMERA_IMPULSE_X == 7) && (g_CAMERA_IMPULSE_Y == 8) &&
           (sCamX == (camera_x + 2)) && (sCamY == (camera_y + 2)),
           "completion convergence still samples X7 then Y8 but bypasses phase0 impulse decay");
  g_COMPLETION_PHASE = 2;
  g_EVENT_NATIVE_TICK = 5;
  random = g_NATIVE_RANDOM;
  camera_x = sCamX;
  camera_y = sCamY;
  LevelAdvanceNativeCamera();
  _require((g_TNT_SHAKE_COUNTER == 8) && (g_NATIVE_RANDOM == random) &&
           (g_CAMERA_IMPULSE_X == 7) && (g_CAMERA_IMPULSE_Y == 8) &&
           (sCamX == camera_x) && (sCamY == camera_y),
           "tally camera early return neither consumes nongated TNT nor applies phase0 decay");
  LevelExit();
}


static
void
_check_native_motion(void)
{
  _motion_check_loaded_tnt_shake();
  _motion_check_loaded_tail();
  _motion_check_grid_forces();
  _motion_check_ordinary_pose_probes();
  _motion_check_native_fire_cadence();
  _check_player_mask_motion();
  _check_circle_motion();
  _check_platform_jump();
  _check_vertical_motion();
  _check_water_motion();
  _check_surface_jump_edges();
  _check_aimed_shooter();
  _check_secret_route();
}
