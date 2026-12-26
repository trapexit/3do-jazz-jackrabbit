// Real-asset regression driver: controlled positions, production rules and I/O.
// Included modules expose private checkpoints without shipping diagnostic hooks.
#ifdef JAZZ_SMOKE_BONUS
#error Use target_bonus_smoke.c for the Bonus diagnostic slice.
#endif
#ifdef JAZZ_SMOKE_MECHANICS
#if (defined(JAZZ_SMOKE_MECHANICS_SYSTEM) + defined(JAZZ_SMOKE_MECHANICS_COMBAT) + \
     defined(JAZZ_SMOKE_MECHANICS_MOTION)) != 1
#error JAZZ_SMOKE_MECHANICS requires exactly one subsystem macro.
#endif
#ifdef JAZZ_SMOKE_MECHANICS_MOTION
#if (defined(JAZZ_SMOKE_MECHANICS_MOTION_PLAYER) + \
     defined(JAZZ_SMOKE_MECHANICS_MOTION_ACTORS)) != 1
#error Motion diagnostics require exactly one fixture-group macro.
#endif
#endif

#endif
#include "string.h"
#include "save_record_smoke.inc"
#define main jazz_application_main
#include "../../src/main.c"
#undef main
#ifdef JAZZ_SMOKE_MECHANICS
#include "../../src/native_actor.c"
#include "../../src/player.c"

// Passive checkpoints bracket real restore/PRE motion without shipping hooks.
typedef struct SmokeRestoreObservation
  {
    u32 restore_count;
    s32 restored_x;
    s32 restored_y;
    u32 restored_quarter_x;
    u32 motion_count;
    u32 update_calls;
    s32 before_x;
    s32 before_y;
    s32 before_dx;
    s32 before_dy;
    u32 before_tick;
    s32 after_x;
    s32 after_y;
    s32 after_dx;
    s32 after_dy;
    u32 after_tick;
  } SmokeRestoreObservation;

static SmokeRestoreObservation g_SMOKE_RESTORE;


static
void
_smoke_restore_checkpoint(void)
{
  player_restore_checkpoint();
  g_SMOKE_RESTORE.restored_x = g_PLAYER->x;
  g_SMOKE_RESTORE.restored_y = g_PLAYER->y;
  g_SMOKE_RESTORE.restored_quarter_x = player_native_quarter_x();
  g_SMOKE_RESTORE.restore_count++;
}


static
void
_smoke_restore_player_update(Player *player_, Level *level_, u32 buttons_)
{
  int observe = (g_SMOKE_RESTORE.motion_count != g_SMOKE_RESTORE.restore_count);

  if(observe)
    {
      g_SMOKE_RESTORE.before_x = player_->x;
      g_SMOKE_RESTORE.before_y = player_->y;
      g_SMOKE_RESTORE.before_dx = player_->dx;
      g_SMOKE_RESTORE.before_dy = player_->dy;
      g_SMOKE_RESTORE.before_tick = g_MOTION_TICK;
    }

  PlayerUpdate(player_, level_, buttons_);
  g_SMOKE_RESTORE.update_calls++;
  if(observe)
    {
      g_SMOKE_RESTORE.after_x = player_->x;
      g_SMOKE_RESTORE.after_y = player_->y;
      g_SMOKE_RESTORE.after_dx = player_->dx;
      g_SMOKE_RESTORE.after_dy = player_->dy;
      g_SMOKE_RESTORE.after_tick = g_MOTION_TICK;
      g_SMOKE_RESTORE.motion_count = g_SMOKE_RESTORE.restore_count;
    }
}

#define player_restore_checkpoint _smoke_restore_checkpoint
#define PlayerUpdate _smoke_restore_player_update
#endif
#include "../../src/level.c"
#ifdef JAZZ_SMOKE_MECHANICS
#undef PlayerUpdate
#undef player_restore_checkpoint
#else
#include "../../src/bonus.c"
#endif
#include "../../src/pickup.c"

#ifndef JAZZ_SMOKE_MECHANICS
static int g_SMOKE_SCORE;
#endif
static void _require(int condition_, const char *label_);
#ifdef JAZZ_SMOKE_MECHANICS
static void _smoke_request_pause(u32 buttons_);
static u32 g_SMOKE_PRESENTS;
#endif


#ifndef JAZZ_SMOKE_MECHANICS
enum
  {
    SMOKE_SETTINGS_VERSION_OFFSET = 4,
    SMOKE_SETTINGS_LEGACY_VERSION = 2,
    SMOKE_EPISODE_DEFAULT_SCORE = 10000,
    SMOKE_ENVELOPE_HEADER_BYTES = 20,
    SMOKE_SETTINGS_BANK_BYTES = (SMOKE_SETTINGS_RECORD_BYTES +
                                 SMOKE_ENVELOPE_HEADER_BYTES),
    SMOKE_GAME_BANK_BYTES = (SMOKE_GAME_RECORD_BYTES +
                             SMOKE_ENVELOPE_HEADER_BYTES)
  };


typedef struct SmokeBonusClock
{
  u32 phase;
  u32 pit_phase;
  u32 pit_fraction;
  u32 ticks;
  s16 seconds;
  u16 frame;
  u8 counter;
  u8 finish;
} SmokeBonusClock;

typedef struct SmokeBonusCheckpoint
{
  NativeBonusState native;
  BonusNativeHistory history;
  u16 palette[256];
  u32 native_phase;
  u32 dac_hash;
  u32 event_hash;
  u32 history_hash;
  u16 quality;
  u16 quality_edges;
  int over;
} SmokeBonusCheckpoint;
#endif

static
void
_present(void)
{
  _require(_present_frame() >= 0, "frame presentation");
#ifdef JAZZ_SMOKE_MECHANICS_SYSTEM
  g_SMOKE_PRESENTS++;
#endif
}


static
void
_require(int condition_, const char *label_)
{
  if(condition_)
    return;
  for(;;)
    {
      kprintf("JAZZ SMOKE FAIL: %s\n", label_);
      WaitVBL(sVblIOReq, 60);
    }
}

int hg_projectile_rect(ProjectileRect *out_, s32 xq_, s32 y_);

static
void
_smoke_projectile_rect(ProjectileRect *out_, s32 xq_, s32 y_)
{
  _require(hg_projectile_rect(out_, xq_, y_),
           "actual BULT0 right sprite supplies full native projectile rectangle");
}


static
void
_smoke_native_event_tick(void)
{
  EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  BulletsUpdate();
  _require(EventNativeSteps() == 1,
           "one admitted event frame advances exactly one native tick");
  LevelEndNativeTick();
}


static
int
_smoke_find_cell_actor(int column_, int row_)
{
  u32 cell = ((u32)row_ * gLevel.lw + (u32)column_);
  int slot;

  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    if(((g_EVENT_CHILD_OWNER[slot] == 4) || (g_EVENT_CHILD_OWNER[slot] == 6)) &&
       (g_EVENT_NATIVE_CELL[slot] == cell))
      return slot;
  return -1;
}


static
int
_smoke_admit_cell(int column_, int row_)
{
  // Real relocation/admission, not a duplicate all-world resident array.
  // Park above the selected cell while the old viewport's actors retire.
  player_relocate(((column_ * TILE_SIZE) + PLAYER_BODY_HALF_WIDTH),
                  (((row_ + 1) * TILE_SIZE) - (3 * TILE_SIZE)));
  sPlayer.dx = 0;
  sPlayer.dy = 0;
  _level_reset_camera();
  // Preserve the accepted camera baseline until EventUpdate accounts for the move.
  _smoke_native_event_tick();
  EventAdmitNativeWindow();
  return _smoke_find_cell_actor(column_, row_);
}


static
int
_smoke_modifier_cell(int modifier_)
{
  u32 cell;
  int type;

  for(cell = 0; cell < ((u32)gLevel.lw * gLevel.lh); cell++)
    {
      type = (gLevel.grid[(cell * 2U) + 1U] & 127);
      if((type > 0) && (type < 122) && (type < sTypeCount) &&
         (sTypes[type].modifier == modifier_) &&
         LevelDifficultyAllows(sTypes[type].difficulty))
        return (int)cell;
    }
  return -1;
}

#include "bonus_smoke.inc"

#ifdef JAZZ_SMOKE_CAMPAIGN_RASTER
#include "opaque_backdrop_smoke.inc"
#include "collision_bounds_smoke.inc"
#endif



#ifndef JAZZ_SMOKE_MECHANICS
static
void
_draw_frames(GameState state_)
{
  int i;

  for(i = 0; i < 60; i++)
    {
      if(state_ == GS_LEVEL)
        {
          LevelStep();
          LevelDraw();
        }
      else if(state_ == GS_BONUS)
        {
          BonusSim();
          BonusDraw();
        }
      else if(state_ == GS_NAMEENTRY)
        NameEntryUpdate();
      else if(state_ == GS_HISCORES)
        HiscoreMenuUpdate();
      _present();
    }
}
#endif


static
void
_touch_pickup(int index_)
{
  NativeActor actor;
  Rect target;
  Rect hero;
  const u8 *info;
  u16 animation;
  u16 hero_animation;
  u8 hero_frame;
  s32 target_x;
  s32 target_y;
  s32 hero_x;
  s32 hero_y;
  int link;
  int found = 0;

  _require(EventReadNative((u32)index_, &actor),
           "controlled pickup contact uses an occupied native slot");
  animation = actor.record[((s8)actor.record[8] < 0) ? 5 : 6];
  target_x = (s16)actor.x;
  target_y = (s16)actor.y;
  for(link = 0; link <= 9; link++)
    {
      if(EventNativeFrameRect(animation, actor.record[7], &target) &&
         (target.rect_XRight > target.rect_XLeft) &&
         (target.rect_YBottom > target.rect_YTop))
        {
          found = 1;
          break;
        }

      info = EventAnimInfo(animation);
      if((info == NULL) || (info[2] == 0))
        break;
      target_x += (s8)info[3];
      target_y += (s8)info[4];
      animation = info[2];
    }

  _require(found && player_native_pose(&hero_animation, &hero_frame, &hero_x, &hero_y) &&
           EventNativeFrameRect(hero_animation, hero_frame, &hero),
           "controlled contact resolves actual target links and primary player frame");
  player_relocate((((target_x +
                    ((target.rect_XLeft + target.rect_XRight -
                      hero.rect_XLeft - hero.rect_XRight) / 2)) * 4) +
                  PLAYER_BODY_HALF_WIDTH),
                  (target_y +
                   ((target.rect_YTop + target.rect_YBottom -
                     hero.rect_YTop - hero.rect_YBottom) / 2) +
                   PLAYER_BODY_HEIGHT));
  sPlayer.dx = 0;
  sPlayer.dy = 0;
  _smoke_native_event_tick();
}


#ifndef JAZZ_SMOKE_MECHANICS
static
void
_check_distant_pickup(int level_, int x_, int y_)
{
  int found;
  int score;
  int before;

  _require(LevelEnter(level_) >= 0, "authored distant pickup level load");
  _require((gLevel.grid[(((u32)y_ * gLevel.lw + x_) * 2U) + 1U] & 127U) != 0U,
           "distant pickup remains in the complete mutable source grid");
  _require(_smoke_find_cell_actor(x_, y_) < 0,
           "distant source is not falsely resident outside the native window");
  found = _smoke_admit_cell(x_, y_);
  _require(found >= 0, "distant source admits through the actual native window");
  before = EventScore();
  _touch_pickup(found);
  score = EventScore();
  _require((score - before) == 30, "far pickup adds exact DOS score scale");
  _smoke_native_event_tick();
  _require(EventScore() == score, "far source cell cannot be recollected");
  kprintf("SMOKE residency level=%d count=%d score=%d\n", level_, g_EVENT_GRID_COUNT, score);
  LevelExit();
}




static
u32
_bonus_steps_to_tick(void)
{
  u32 remaining = (SmokeBonus_PHASE_UNITS - g_BONUS_NATIVE_PHASE);

  _require(g_BONUS_NATIVE_PHASE < SmokeBonus_PHASE_UNITS,
           "bonus native clock has a normalized phase");
  return ((remaining + (SmokeBonus_PHASE_PER_STEP - 1)) / SmokeBonus_PHASE_PER_STEP);
}


static
u32
_bonus_bytes_hash(const void *bytes_, u32 size_)
{
  const u8 *bytes = (const u8 *)bytes_;
  u32 hash = 2166136261U;
  u32 i;

  if(bytes == NULL)
    return 0;
  for(i = 0; i < size_; i++)
    hash = ((hash ^ bytes[i]) * 16777619U);
  return hash;
}


static
void
_capture_bonus(SmokeBonusCheckpoint *checkpoint_)
{
  memcpy(checkpoint_->palette, sPal, sizeof(checkpoint_->palette));
  memcpy(&checkpoint_->native, &g_BONUS_NATIVE_STATE, sizeof(checkpoint_->native));
  checkpoint_->native_phase = g_BONUS_NATIVE_PHASE;
  checkpoint_->dac_hash = _bonus_bytes_hash(&g_BONUS_DAC, sizeof(g_BONUS_DAC));
  checkpoint_->quality = g_BONUS_NATIVE_QUALITY;
  checkpoint_->quality_edges = g_BONUS_QUALITY_EDGES;
  checkpoint_->event_hash = ((_bonus_bytes_hash(sEventMap, sizeof(sEventMap)) ^
                              _bonus_bytes_hash(sEvents, sizeof(sEvents))) ^
                             _bonus_bytes_hash(g_BONUS_NATIVE_STATE.hole_event, 16));
  checkpoint_->history_hash = _bonus_bytes_hash(g_BONUS_NATIVE_HISTORY.words,
                                                NativeHistory_BYTES);
  memcpy(&checkpoint_->history, &g_BONUS_NATIVE_HISTORY, sizeof(checkpoint_->history));
  checkpoint_->over = sOver;
}


static
void
_require_bonus_unchanged(const SmokeBonusCheckpoint *checkpoint_)
{
  _require((memcmp(&g_BONUS_NATIVE_STATE, &checkpoint_->native,
                   sizeof(checkpoint_->native)) == 0) &&
           (g_BONUS_NATIVE_PHASE == checkpoint_->native_phase) &&
           (_bonus_bytes_hash(&g_BONUS_DAC, sizeof(g_BONUS_DAC)) == checkpoint_->dac_hash) &&
           (g_BONUS_NATIVE_QUALITY == checkpoint_->quality) &&
           (g_BONUS_QUALITY_EDGES == checkpoint_->quality_edges) &&
           (((_bonus_bytes_hash(sEventMap, sizeof(sEventMap)) ^
              _bonus_bytes_hash(sEvents, sizeof(sEvents))) ^
             _bonus_bytes_hash(g_BONUS_NATIVE_STATE.hole_event, 16)) == checkpoint_->event_hash) &&
           (_bonus_bytes_hash(g_BONUS_NATIVE_HISTORY.words, NativeHistory_BYTES) ==
            checkpoint_->history_hash) &&
           (memcmp(&g_BONUS_NATIVE_HISTORY, &checkpoint_->history,
                   sizeof(checkpoint_->history)) == 0) &&
           (sOver == checkpoint_->over) &&
           (memcmp(sPal, checkpoint_->palette, sizeof(sPal)) == 0),
           "bonus suspension preserves native motion PIT poses events history and palette");
}


static
void
_set_next_fixed_time(void)
{
  u32 useconds = (g_SIM_CLOCK.useconds + SIM_CLOCK_STEP_USEC);

  g_CLOCK_SAMPLE.tv_sec = (g_SIM_CLOCK.seconds +
                          (useconds / SIM_CLOCK_USEC_PER_SECOND));
  g_CLOCK_SAMPLE.tv_usec = (useconds % SIM_CLOCK_USEC_PER_SECOND);
}


static
void
_check_bonus_suspend(u32 button_)
{
  SmokeBonusCheckpoint checkpoint;
  u32 step;

  _capture_bonus(&checkpoint);
  gGame.padPressed = button_;
  _advance_game();
  gGame.padPressed = 0;
  _require((gGame.state == GS_BONUS) &&
           ((button_ == ControlStart) ? g_PAUSED : BonusIsQuitPending()),
           "bonus pause or quit opens without leaving the resident scene");
  for(step = 0; step < SmokeBonus_HOLD_STEPS; step++)
    {
      _set_next_fixed_time();
      _advance_game();
      if(button_ == ControlX)
        BonusSim();

      _present_scene();
      _present();
      _require_bonus_unchanged(&checkpoint);
    }

  gGame.padPressed = ((button_ == ControlStart) ? ControlStart : ControlB);
  _advance_game();
  gGame.padPressed = 0;
  _require(!g_PAUSED && !BonusIsQuitPending() && (gGame.state == GS_BONUS),
           "bonus pause resumes and quit cancellation retains the scene");
  // A second wall-clock query is a different instant; only the rebased phase may change.
  _require((g_BONUS_NATIVE_STATE.pit_phase < SmokeBonus_PIT_DIVISOR) &&
           (g_BONUS_NATIVE_STATE.pit_fraction < SmokeBonus_PHASE_UNITS),
           "resumed bonus receives a normalized shared hardware PIT phase");
  checkpoint.native.pit_phase = g_BONUS_NATIVE_STATE.pit_phase;
  checkpoint.native.pit_fraction = g_BONUS_NATIVE_STATE.pit_fraction;
  _require_bonus_unchanged(&checkpoint);
  _require(g_SIM_CLOCK.phase == 0, "bonus return discards suspended elapsed time");
  _advance_game();
  _require_bonus_unchanged(&checkpoint);
}


static
void
_bonus_native_tick(void)
{
  u32 steps = _bonus_steps_to_tick();
  u32 step;
  u16 frame = g_BONUS_NATIVE_STATE.frame;

  for(step = 0; step < steps; step++)
    BonusSim();
  _require(g_BONUS_NATIVE_STATE.frame == (u16)(frame + 1U),
           "logical carry advances exactly one original Bonus frame");
}


static
const u8 *
_bonus_event_props(u16 index_)
{
  u8 event = sEventMap[index_];

  if(event < BEVENTS)
    return (sEvents + (event * 16U));
  _require((index_ == 0x403fU) && (g_BONUS_NATIVE_STATE.hole_event != NULL),
           "retained high-ID map cell resolves to its native mutable MAIN alias");
  return g_BONUS_NATIVE_STATE.hole_event;
}


static
void
_bonus_place_at_event(u16 index_)
{
  NativeBonusState *state = &g_BONUS_NATIVE_STATE;
  NativeBonusProjection projection;

  // Native census/probes add four tiles; physical maps already include the4040 relocation.
  state->pos_x = (((((u32)(index_ & 255U) << 16) + 0x8000U) -
                   SmokeBonus_EVENT_BIAS) & SmokeBonus_POSITION_MASK);
  state->pos_y = (((((u32)(index_ >> 8) << 16) + 0x8000U) -
                   SmokeBonus_EVENT_BIAS) & SmokeBonus_POSITION_MASK);
  state->tile_x = (u16)(state->pos_x >> 16);
  state->tile_y = (u16)(state->pos_y >> 16);
  state->angle = 0;
  state->speed = 0;
  state->turn_speed = 0;
  state->roll_ticks = 0;
  state->zoom = 600;
  state->zoom_velocity = 20;
  state->y_offset = 0;
  _require(bonus_native_state_project(state,
                                      &projection,
                                      (u16)(state->tile_x << 5),
                                      (u16)(state->tile_y << 5)) &&
           (projection.x == 160) && (projection.y == 161) && (projection.depth == 100),
           "physical event fixture uses original centered native pickup projection");
}


static
void
_win_bonus(void)
{
  int i;
  int lives = PlayerLives();

  for(i = 0; (i < (BLW * BLH)) &&
             (g_BONUS_NATIVE_STATE.finish_counter == 0); i++)
    {
      const u8 *props;

      if(sEventMap[i] == 0)
        continue;
      props = _bonus_event_props((u16)i);
      if((props[7] == BEV_GEM) && (props[4] <= g_BONUS_NATIVE_STATE.difficulty))
        {
          u16 gems = g_BONUS_NATIVE_STATE.gems;

          _bonus_place_at_event((u16)i);
          _bonus_native_tick();
          _require((g_BONUS_NATIVE_STATE.gems == (gems + 1U)) && (sEventMap[i] == 0),
                   "real native gem projection consumes the selected physical map cell once");
          BonusDraw();
          _present();
        }
    }

  _require((g_BONUS_NATIVE_STATE.gems >= g_BONUS_NATIVE_STATE.target_gems) &&
           (g_BONUS_NATIVE_STATE.result == 0) &&
           (g_BONUS_NATIVE_STATE.finish_counter == 1),
           "native gem quota begins the original success sequence");
  _require(PlayerLives() == (lives + 1), "native success grants one immediate bonus life");
  for(i = 1; i < (SmokeBonus_FINISH_FRAMES - 1); i++)
    {
      _require(gGame.state == GS_BONUS, "success remains resident throughout native spin");
      _bonus_native_tick();
    }
  {
    u16 frame = g_BONUS_NATIVE_STATE.frame;
    u32 world_frames = sLevelFrames;

    // Offer genuine generic catch-up debt at the actual final Bonus spin.
    // Its scene change must break before another old-scene update or any WORLD.
    gGame.padButtons = 0;
    gGame.padPressed = 0;
    _reset_sim_clock();
    WaitVBL(sVblIOReq, 12);
    _sample_sim_time();
    _advance_game();
    _require((gGame.state != GS_BONUS) &&
             (g_BONUS_NATIVE_STATE.frame == (u16)(frame + 1U)) &&
             (sLevelFrames == world_frames),
             "actual Bonus exit stops generic catch-up before advancing its destination world");
  }


  _require(sOver == 1, "real bonus gem quota wins");
  _require(PlayerLives() == (lives + 1), "bonus grants extra life");
}


static
void
_confirm_planet_advance(void)
{
  _require(StateEnter() >= 0, "queued planet approach load");
  _draw_frames(GS_PLANET);
  gGame.padPressed = ControlA;
  PlanetUpdate();
  gGame.padPressed = 0;
  PlanetUpdate();
  _require(gGame.state == GS_LEVEL, "planet confirmation resumes queued advance");
  StateExitFor(GS_PLANET);
}


static
void
_smoke_touch_cell(int cell_, int modifier_)
{
  int slot = _smoke_admit_cell((cell_ % gLevel.lw), (cell_ / gLevel.lw));
  NativeActor actor;
  Rect frame;
  ProjectileRect projectile;
  ProjectileHit hit;

  _require((slot >= 0) && EventReadNative((u32)slot, &actor) &&
           (actor.record[10] == modifier_),
           "authored interaction enters the real native admission window");
  if(modifier_ == 27)
    {
      // These route exits are one-hit signs, not touch-only pickups.
      _require((actor.record[9] == 1U) &&
               EventNativeFrameRect(_native_animation(slot), actor.record[7], &frame),
               "authored campaign exit supplies a one-hit native target");
      _smoke_projectile_rect(&projectile, (actor.x + frame.rect_XLeft),
                             (actor.y + frame.rect_YTop));
      hit.sound_x = ((actor.x + frame.rect_XLeft) * EVENT_QUARTER_PIXELS);
      _require(EventProjectileHit(&projectile, 1, &hit) &&
               EventReadNative((u32)slot, &actor) && (actor.record[9] == 157U) &&
               (LevelNativeCompletionPhase() == 0),
               "actual projectile arms this exit before completion contact");
    }
  _touch_pickup(slot);
}


static
void
_smoke_finish_native_completion(void)
{
  s32 denominator;
  s32 enemies = 0;
  s32 items = 0;
  s32 remaining = _level_time_left();
  s32 time = ((remaining > 540) ? 1000 : ((remaining / 60) * 100));
  s32 perfect = 0;
  s32 paid_time = 0;
  s32 paid_perfect = 0;
  s32 gap_x;
  s32 gap_y;
  s32 expected_score;
  u32 native_bound;
  u32 calls = 0;
  u32 ticks = 0;
  u32 tick;
  int difficulty = MenuChosenDifficulty();
  int phase;
  int painted_phase = -1;

  _require((LevelNativeCompletionPhase() != 0) && (g_COMPLETION_AGE <= 1U),
           "completion observer snapshots the actual entry, not delayed arrival");
  if(difficulty > 2)
    difficulty = 2;
  denominator = gLevel.nativeEnemies[difficulty];
  if(denominator < 0)
    denominator = 100;
  if((EventNativeKills() != 0) && (denominator > 0))
    enemies = ((u16)(EventNativeKills() * 100U) / denominator);
  denominator = gLevel.nativeItems;
  if(denominator > 0)
    items = ((s16)(EventNativeItems() * 100U) / denominator);
  if(enemies >= 100)
    {
      enemies = 100;
      perfect += 1000;
    }
  if(items >= 100)
    {
      items = 100;
      perfect += 1000;
    }

  // Deck60 can enter phase2 and run the carried cadence in its producer pass.
  if((g_COMPLETION_AGE == 1U) && (g_COMPLETION_CADENCE == 0U))
    {
      if(time > 0)
        paid_time = ((time > 50) ? 10 : 1);
      if(perfect > 0)
        paid_perfect = ((perfect > 50) ? 10 : 1);
    }
  _require((g_COMPLETION_ENEMIES == enemies) && (g_COMPLETION_ITEMS == items) &&
           (g_COMPLETION_TIME == (time - paid_time)) &&
           (g_COMPLETION_PERFECT == (perfect - paid_perfect)),
           "entry tally independently follows original signed counts and native score units");
  expected_score = (LevelRunScore() +
                    (10 * (((time > 0) ? time : 0) + perfect -
                           paid_time - paid_perfect)));
  gap_x = (g_COMPLETION_CAMERA_X - sCamX);
  gap_y = (s16)(g_COMPLETION_CAMERA_Y - sCamY);
  if(gap_x < 0)
    gap_x = -gap_x;
  if(gap_y < 0)
    gap_y = -gap_y;
  _require((g_COMPLETION_CAMERA_X <= 7853) && (g_COMPLETION_CAMERA_Y <= 1882),
           "selected authored completion target is reachable under original camera limits");
  // <=2px/axis, pre-move arrival, <=738 native tally passes, then25 fade passes.
  native_bound = ((u32)(((gap_x > gap_y) ? gap_x : gap_y) + 1) / 2U) + 1U;
  native_bound += (738U + 25U);
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  while((gGame.state == GS_LEVEL) && !LevelLoadPending() &&
        (ticks <= native_bound) && (calls <= (native_bound * 2U)))
    {
      phase = LevelNativeCompletionPhase();
      if(phase != painted_phase)
        {
          tick = EventNativeTick();
          LevelDraw();
          _require((EventNativeTick() == tick) &&
                   (LevelNativeCompletionPhase() == phase),
                   "real completion painter never advances native simulation");
          _present();
          painted_phase = phase;
        }
      tick = EventNativeTick();
      LevelSim();
      ticks += (u16)(EventNativeTick() - tick);
      calls++;
    }
  _require((ticks <= native_bound) && (calls <= (native_bound * 2U)) &&
           ((gGame.state != GS_LEVEL) || LevelLoadPending()),
           "original camera, tally and fade finish within their source-derived native bound");
  _require(LevelRunScore() == expected_score,
           "complete tally banks exactly the primary-derived native time and perfect pools");
}


static
int
_smoke_play_authored_end_scene(GameState previous_)
{
  int frame;

  if(gGame.state != GS_ENDSCREEN)
    return 0;
  StateExitFor(previous_);
  _require(StateEnter() >= 0, "actual authored postrun scene loads");
  for(frame = 0; (frame < 240) && (gGame.state == GS_ENDSCREEN); frame++)
    {
      _sample_sim_time();
      gGame.padPressed = ((frame & 1) != 0) ? ControlX : 0;
      EndScreenUpdate();
      _present();
    }
  gGame.padPressed = 0;
  _require(gGame.state != GS_ENDSCREEN, "authored scene completes before its native route resumes");
  StateExitFor(GS_ENDSCREEN);
  return 1;
}


static
void
_check_diamond(void)
{
  int cell;
  int exited;
  int banked;
  int lives;
  u32 steps;
  u32 step;

  player_begin_run();
  LevelResetRunScore();
  gGame.state = GS_LEVEL;
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  _require(LevelEnter(5) >= 0, "Diamond level load");
  cell = _smoke_modifier_cell(37);
  _require(cell >= 0, "actual Diamond source remains in full mutable grid");
  _smoke_touch_cell(cell, 37);
  cell = _smoke_modifier_cell(27);
  _require(cell >= 0, "actual normal exit source remains available after Diamond");
  _smoke_touch_cell(cell, 27);
  _smoke_finish_native_completion();
  exited = _smoke_play_authored_end_scene(GS_LEVEL);
  _require(gGame.state == GS_BONUS, "Diamond plays its authored scene before the actual bonus route");
  banked = LevelRunScore();
  if(!exited)
    StateExitFor(GS_LEVEL);
  _require(StateEnter() >= 0, "queued bonus load");
  _require(sMap == 0, "episode-specific queued bonus map");
  g_RESIDENT_GAME = GS_BONUS;
  g_PAUSED = 0;
  _reset_sim_clock();
  for(step = 0; step < 64U; step++)
    _bonus_native_tick();
  _require(g_BONUS_NATIVE_STATE.intro_ticks == 0,
           "native entry completes all64 input-frozen introductory frames");
  steps = _bonus_steps_to_tick();
  gGame.padButtons = (ControlUp | ControlB);
  gGame.padPressed = ControlB;
  for(step = 0; step < steps; step++)
    {
      BonusSim();
      gGame.padPressed = 0;
    }

  BonusDraw();
  _require((gGame.state == GS_BONUS) && (g_BONUS_NATIVE_STATE.speed > 0) &&
           (g_BONUS_NATIVE_STATE.roll_ticks == 59), "B starts native roll rather than cancels");
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  _check_bonus_suspend(ControlStart);
  _check_bonus_suspend(ControlX);
  _draw_frames(GS_BONUS);
  _win_bonus();
  _require((gGame.state == GS_ENDSCREEN) && (g_ENDING_STAGE == 4) &&
           (strcmp(g_ENDING_PREFIX, "Jazz/bonus") == 0),
           "winning the queued bonus opens its original BONUS.0SC before the destination");
  lives = PlayerLives();
  _smoke_play_authored_end_scene(GS_BONUS);
  _require(gGame.state == GS_PLANET, "cross-world bonus resumes through planet approach");
  _confirm_planet_advance();
  _require(StateEnter() >= 0, "resume level load");
  _require(sLevelIndex == 6, "resume exact interrupted advance");
  _require((LevelRunScore() == banked) && (PlayerLives() == lives), "resume preserves score and bonus life");
  _draw_frames(GS_LEVEL);
  StateExitFor(GS_LEVEL);
  g_RESIDENT_GAME = -1;
  kprintf("SMOKE Diamond -> bonus map0 -> level6, lives=%d score=%d\n", lives, banked);
}


static
void
_check_palette_colors(u32 updates_, int animate_, int timeout_)
{
  u32 i;
  u32 start;
  u32 source, rotates, factor, channel, c, expected;
  rotates = animate_ && updates_ > 32 ? updates_ - 32 : 0;

  for(i = 0; i < 256; i++)
    {
      source = i;
      factor = (updates_ == 0 ? 0 : (updates_ <= 32 ? (updates_ - 1) * 8 : 248));
      if(rotates && (((i >= 112) && (i < 128)) || (i >= 192)))
        {
          start = (i & ~15U);
          source = ((start + 1) +
                    ((((i - start) + rotates) - 1) % SmokeBonus_ALIAS_TICKS));
          factor = 256;
        }
      expected = 0;
      for(channel = 0; channel < 3; ++channel) {
          c = g_BONUS_DAC.asset.rgb6[source][channel];
          c = timeout_ ? c - ((c * 248) >> 8) : (c * factor) >> 8;
          expected = (expected << 5) | (c >> 1);
      }
      _require(sPal[i] == expected, "original full RGB6 fade and partial DAC writer sequence");
    }
}




static
int
_bonus_has_inert_census(u16 index_)
{
  u32 cell;
  u32 row;
  u32 col;
  u8 terrain = (sTiles[((u16)(sGrid[index_] << 10) + 528U)] >> 4);

  if((terrain == 7U) || (terrain >= 12U))
    return 0;
  for(row = 0; row < 8U; row++)
    {
      for(col = 0; col < 8U; col++)
        {
          cell = (u16)((index_ - 0x0404U) + (row * 256U) + col);
          if(sEventMap[cell] != 0)
            return 0;
        }
    }

  return 1;
}


static
void
_bonus_place_inert(void)
{
  u32 tile;

  for(tile = 0x0808U; tile < 0xF8F8U; tile++)
    if(((tile & 255U) >= 8U) && ((tile & 255U) < 248U) &&
       _bonus_has_inert_census((u16)tile))
      break;

  _require(tile < 0xF8F8U, "timeout uses an inert native terrain and complete real actor census");
  _bonus_place_at_event((u16)tile);
}


static
void
_advance_bonus_clock_reference(SmokeBonusClock *clock_)
{
  u32 fraction = (clock_->pit_fraction +
                  (SIM_CLOCK_STEP_USEC * (SmokeBonus_PIT_HZ % SmokeBonus_PHASE_UNITS)));
  u32 phase = (clock_->phase + SmokeBonus_PHASE_PER_STEP);
  u32 ticks = (phase / SmokeBonus_PHASE_UNITS);

  clock_->pit_fraction = (fraction % SmokeBonus_PHASE_UNITS);
  clock_->pit_phase += ((SIM_CLOCK_STEP_USEC *
                         (SmokeBonus_PIT_HZ / SmokeBonus_PHASE_UNITS)) +
                        (fraction / SmokeBonus_PHASE_UNITS));
  while(clock_->pit_phase >= SmokeBonus_PIT_DIVISOR)
    {
      clock_->pit_phase -= SmokeBonus_PIT_DIVISOR;
      clock_->counter--;
      if(clock_->counter == 0)
        {
          clock_->counter = SmokeBonus_PIT_SECOND;
          clock_->seconds--;
        }
    }

  clock_->phase = (phase % SmokeBonus_PHASE_UNITS);
  clock_->ticks += ticks;
  clock_->frame = (u16)(clock_->frame + ticks);
  if(ticks != 0)
    {
      if(clock_->finish != 0)
        clock_->finish++;
      else if(clock_->seconds <= 0)
        clock_->finish = 1;
    }
}


static
void
_check_bonus_timeout_step(SmokeBonusClock *clock_)
{
  const NativeBonusState *state = &g_BONUS_NATIVE_STATE;

  _advance_bonus_clock_reference(clock_);
  BonusSim();
  _require((state->frame == clock_->frame) && (state->page == (clock_->frame & 1U)) &&
           (g_BONUS_NATIVE_PHASE == clock_->phase) &&
           (state->pit_phase == clock_->pit_phase) &&
           (state->pit_fraction == clock_->pit_fraction) &&
           (state->pit_counter == clock_->counter) && (state->time_seconds == clock_->seconds),
           "standalone uses incoming PIT phase69-IRQ seconds and unconditional59.713 carry");
  _require((state->finish_counter == clock_->finish) &&
           ((clock_->finish == 0) || (state->result == 3)),
           "native timeout starts only on the first frame observing expired PIT time");
  _require((clock_->finish == SmokeBonus_FINISH_FRAMES) ?
           ((gGame.state == GS_MENU) && (sOver == -1)) :
           ((gGame.state == GS_BONUS) && (sOver == 0)),
           "standalone routes only after all61 native terminal frames");
}


static
void
_check_bonus_timeout(void)
{
  SmokeBonusCheckpoint checkpoint;
  SmokeBonusClock clock;
  u32 step;
  u32 limit;
  s16 duration = (s16)g_BONUS_NATIVE_HISTORY.params[(sMap * 4)];

  _require((duration > 0) && (g_BONUS_NATIVE_STATE.time_seconds == duration),
           "standalone countdown begins with original BNH1 map seconds");
  clock.phase = g_BONUS_NATIVE_PHASE;
  clock.pit_phase = g_BONUS_NATIVE_STATE.pit_phase;
  clock.pit_fraction = g_BONUS_NATIVE_STATE.pit_fraction;
  clock.counter = SmokeBonus_PIT_SECOND;
  clock.seconds = duration;
  clock.frame = 2;
  clock.finish = 0;
  clock.ticks = 0;
  limit = ((((u32)duration + 3U) * SmokeBonus_PHASE_UNITS) / SIM_CLOCK_STEP_USEC);
  _bonus_place_inert();
  for(step = 0; (step < limit) && (clock.finish < SmokeBonus_FINISH_FRAMES); step++)
    {
      _check_bonus_timeout_step(&clock);
      if(clock.finish == (SmokeBonus_FINISH_FRAMES - 1))
        {
          _capture_bonus(&checkpoint);
          BonusDraw();
          _present();
          _require_bonus_unchanged(&checkpoint);
        }
    }

  _require(clock.finish == SmokeBonus_FINISH_FRAMES, "real native timeout completes within bound");
  _check_palette_colors(clock.ticks, 1, 1);
  kprintf("SMOKE standalone timeout fixed-steps=%lu native-ticks=%lu -> menu\n",
          (unsigned long)step,
          (unsigned long)clock.ticks);
}


static
void
_check_standalone(void)
{
  u32 step;
  int animation = GameGetColorAnimation();

  GameSetColorAnimation(0);
  _enter_standalone_bonus(SmokeBonus_TIMEOUT_MAP);
  _require((g_BONUS_NATIVE_STATE.pit_phase < SmokeBonus_PIT_DIVISOR) &&
           (g_BONUS_NATIVE_STATE.pit_fraction < SmokeBonus_PHASE_UNITS) &&
           (g_BONUS_NATIVE_STATE.pit_counter == SmokeBonus_PIT_SECOND),
           "standalone entry samples normalized incoming PIT phase and starts69-IRQ seconds");
  _check_bonus_timeout();
  StateExitFor(GS_BONUS);
  g_RESIDENT_GAME = -1;
  _enter_standalone_bonus(SmokeBonus_TIMEOUT_MAP);
  _check_bonus_suspend(ControlX);
  gGame.padPressed = ControlX;
  _advance_game();
  _require(BonusIsQuitPending() && (gGame.state == GS_BONUS),
           "standalone quit requires confirmation");
  gGame.padPressed = ControlA;
  _advance_game();
  gGame.padPressed = 0;
  _require((gGame.state == GS_BONUS) && !BonusIsQuitPending() &&
           (g_BONUS_NATIVE_STATE.result == 8) && (g_BONUS_NATIVE_STATE.finish_counter == 1),
           "confirmed standalone quit arms the original black finish fade");
  for (step = 0; step < 75 && gGame.state == GS_BONUS; ++step) BonusSim();
  _require(gGame.state == GS_MENU && sOver == -1 && !g_BONUS_DAC.duration &&
           g_BONUS_NATIVE_STATE.finish_counter == 61, "quit drains its DAC without extra motion");
  StateExitFor(GS_BONUS);
  g_RESIDENT_GAME = -1;
  GameSetColorAnimation(animation);
}


#if defined(JAZZ_SMOKE_CAMPAIGN_PRELUDE) || defined(JAZZ_SMOKE_CAMPAIGN_ATTRACT)
static
void
_check_bonus_palette_tick(u32 *updates_)
{
  SmokeBonusCheckpoint checkpoint;
  u32 phase = g_BONUS_NATIVE_PHASE;
  u16 frame = g_BONUS_NATIVE_STATE.frame;
  u32 steps = _bonus_steps_to_tick();
  u32 updates = *updates_;
  u32 step;

  for(step = 0; step < steps; step++)
    {
      phase = (phase + SmokeBonus_PHASE_PER_STEP);
      frame = (u16)(frame + (phase / SmokeBonus_PHASE_UNITS));
      *updates_ += (phase / SmokeBonus_PHASE_UNITS);
      phase %= SmokeBonus_PHASE_UNITS;
      BonusSim();
      _require((g_BONUS_NATIVE_STATE.frame == frame) &&
               (g_BONUS_NATIVE_PHASE == phase) && (gGame.state == GS_BONUS),
               "bonus fixed-step elapsed time produces exactly the native clock updates");
      _check_palette_colors(*updates_, 1, 0);
    }

  _require(*updates_ == (updates + 1), "derived boundary advances exactly one native tick");
  _capture_bonus(&checkpoint);
  BonusDraw();
  _present();
  _require_bonus_unchanged(&checkpoint);
}


static
void
_check_bonus_palette_map(int map_)
{
  SmokeBonusCheckpoint checkpoint;
  u16 first_tick[256];
  u32 updates = 0;
  u32 tick;
  u32 step;

  _enter_standalone_bonus(map_);
  _check_palette_colors(0, 1, 0);
  for(tick = 0; tick < 33; ++tick)
    _check_bonus_palette_tick(&updates);
  memcpy(first_tick, sPal, sizeof(first_tick));
  _capture_bonus(&checkpoint);
  for(step = 0; step < SmokeBonus_HOLD_STEPS; step++)
    {
      BonusDraw();
      _present();
      _require_bonus_unchanged(&checkpoint);
    }

  _check_bonus_suspend(ControlStart);
  _check_bonus_suspend(ControlX);
  for(tick = 0; tick < SmokeBonus_ALIAS_TICKS; tick++)
    _check_bonus_palette_tick(&updates);

  _require(memcmp(first_tick, sPal, sizeof(first_tick)) == 0,
           "native forward alias returns to the same colors after exactly fifteen ticks");
  kprintf("SMOKE bonus palette map=%d native-ticks=%lu native-frame=%lu alias period15, render/pause/quit invariant PASS\n",
          map_,
          (unsigned long)updates,
          (unsigned long)g_BONUS_NATIVE_STATE.frame);
  StateExitFor(GS_BONUS);
  g_RESIDENT_GAME = -1;
}


static
void
_check_bonus_disabled_palette(void)
{
  SmokeBonusClock clock;
  SmokeBonusCheckpoint checkpoint;
  u32 step;

  GameSetColorAnimation(2);
  _enter_standalone_bonus(0);
  clock.phase = g_BONUS_NATIVE_PHASE;
  clock.pit_phase = g_BONUS_NATIVE_STATE.pit_phase;
  clock.pit_fraction = g_BONUS_NATIVE_STATE.pit_fraction;
  clock.counter = g_BONUS_NATIVE_STATE.pit_counter;
  clock.seconds = g_BONUS_NATIVE_STATE.time_seconds;
  clock.frame = g_BONUS_NATIVE_STATE.frame;
  clock.finish = 0;
  clock.ticks = 0;
  for(step = 0; step < SmokeBonus_HOLD_STEPS; step++)
    {
      _advance_bonus_clock_reference(&clock);
      BonusSim();
      _require((g_BONUS_NATIVE_PHASE == clock.phase) &&
               (g_BONUS_NATIVE_STATE.frame == clock.frame) &&
               (g_BONUS_NATIVE_STATE.pit_phase == clock.pit_phase) &&
               (g_BONUS_NATIVE_STATE.pit_fraction == clock.pit_fraction) &&
               (g_BONUS_NATIVE_STATE.pit_counter == clock.counter) &&
               (g_BONUS_NATIVE_STATE.time_seconds == clock.seconds),
               "disabled palette animation never suppresses native frames or hardware time");
      _check_palette_colors(clock.ticks, 0, 0);
      _require(g_BONUS_DAC.phase == 0, "disabled animation suppresses only the ramp writer");
    }

  _capture_bonus(&checkpoint);
  BonusDraw();
  _present();
  _require_bonus_unchanged(&checkpoint);
  _check_bonus_suspend(ControlStart);
  _check_bonus_suspend(ControlX);
  StateExitFor(GS_BONUS);
  g_RESIDENT_GAME = -1;
  GameSetColorAnimation(0);
}


static
void
_check_bonus_palettes(void)
{
  static const int maps[] =
    {
      0,
      9,
      12,
      21
    };
  int animation = GameGetColorAnimation();
  int map;

  GameSetColorAnimation(0);
  for(map = 0; map < (int)(sizeof(maps) / sizeof(maps[0])); map++)
    _check_bonus_palette_map(maps[map]);

  _check_bonus_disabled_palette();
  GameSetColorAnimation(animation);
}






static
u16
_bonus_remaining_gems(void)
{
  u32 i;
  u16 count = 0;

  for(i = 0; i < (BLW * BLH); i++)
    if((sEventMap[i] != 0) && (_bonus_event_props((u16)i)[7] == BEV_GEM))
      count++;
  return count;
}


static
void
_check_bonus_demo(void)
{
  int lives = PlayerLives();
  int score = LevelRunScore();
  u32 step;
  u32 limit;
  u32 macro_index;
  u16 frame;
  u16 intro;
  u8 finish;
  int playback;
  u16 remaining;
  u16 initial_gems;

  BonusQueueDemo(BONUS_DEMO_MAP, 1);
  gGame.state = GS_BONUS;
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  _require(StateEnter() >= 0, "attract bonus load");
  _require(BonusIsDemo() && (sMap == BONUS_DEMO_MAP), "attract map and mode");
  kprintf("SMOKE demo-entry map=%u grid=%u event=%u\n",
          sMap, sGrid[0x403fU], sEventMap[0x403fU]);
  kprintf("SMOKE demo-entry frame=%u intro=%u quota=%u\n",
          g_BONUS_NATIVE_STATE.frame, g_BONUS_NATIVE_STATE.intro_ticks,
          g_BONUS_NATIVE_STATE.target_gems);
  _check_trig();
  _smoke_bonus_visible_dac();
  _check_bonus_floor();
  bonus_dac_enter(&g_BONUS_DAC, sPal);
  _publish_bonus_colors(BonusDac_ALL);
  remaining = _bonus_remaining_gems();
  initial_gems = g_BONUS_NATIVE_STATE.gems;
  // Intro freezes replay; other finish results keep reading until the sentinel.
  limit = (((((BONUS_DEMO_MACRO_BYTES * 4U) +
               (64U + SmokeBonus_FINISH_FRAMES)) * SmokeBonus_PHASE_UNITS) +
             (SmokeBonus_PHASE_PER_STEP - 1U)) / SmokeBonus_PHASE_PER_STEP);
  for(step = 0; (step < limit) && (gGame.state == GS_BONUS); step++)
    {
      macro_index = g_BONUS_DEMO_INDEX;
      frame = g_BONUS_NATIVE_STATE.frame;
      intro = g_BONUS_NATIVE_STATE.intro_ticks;
      finish = g_BONUS_NATIVE_STATE.finish_counter;
      playback = sDemoPlayback;
      BonusSim();
      if((g_BONUS_NATIVE_STATE.frame != frame) && (intro == 0U) &&
         playback && ((frame & 3U) == 0U))
        macro_index = ((macro_index + 1U) & (BONUS_DEMO_MACRO_BYTES - 1U));
      _require(g_BONUS_DEMO_INDEX == macro_index,
               "actual enabled replay consumes native quartets through finish and stops at sentinel");
      if((finish == 0U) && (g_BONUS_NATIVE_STATE.finish_counter != 0U))
        {
          kprintf("SMOKE demo-trigger result=%u frame=%u finish=%u\n",
                  g_BONUS_NATIVE_STATE.result, frame, g_BONUS_NATIVE_STATE.finish_counter);
          kprintf("SMOKE demo-trigger cursor=%u last=%u gems=%u\n",
                  g_BONUS_DEMO_INDEX,
                  sDemoMacro[((g_BONUS_DEMO_INDEX - 1U) & (BONUS_DEMO_MACRO_BYTES - 1U))],
                  g_BONUS_NATIVE_STATE.gems);
          kprintf("SMOKE demo-trigger quota=%u remaining=%u time=%d\n",
                  g_BONUS_NATIVE_STATE.target_gems, _bonus_remaining_gems(),
                  g_BONUS_NATIVE_STATE.time_seconds);
        }
      if(playback && !sDemoPlayback)
        kprintf("SMOKE demo-sentinel cursor=%u prior-finish=%u reset-finish=%u\n",
                g_BONUS_DEMO_INDEX, finish, g_BONUS_NATIVE_STATE.finish_counter);
    }

  kprintf("SMOKE demo-end state=%u result=%u finish=%u\n",
          gGame.state, g_BONUS_NATIVE_STATE.result, g_BONUS_NATIVE_STATE.finish_counter);
  kprintf("SMOKE demo-end step=%u limit=%u frame=%u\n",
          step, limit, g_BONUS_NATIVE_STATE.frame);
  kprintf("SMOKE demo-end cursor=%u last=%u intro=%u\n",
          g_BONUS_DEMO_INDEX,
          sDemoMacro[((g_BONUS_DEMO_INDEX - 1U) & (BONUS_DEMO_MACRO_BYTES - 1U))],
          g_BONUS_NATIVE_STATE.intro_ticks);
  kprintf("SMOKE demo-end gems=%u initial=%u quota=%u\n",
          g_BONUS_NATIVE_STATE.gems, initial_gems, g_BONUS_NATIVE_STATE.target_gems);
  kprintf("SMOKE demo-end map-before=%u map-after=%u collected=%u\n",
          remaining, _bonus_remaining_gems(), g_BONUS_NATIVE_STATE.collected_delta);
  kprintf("SMOKE demo-end time=%d PITcounter=%u PITphase=%u\n",
          g_BONUS_NATIVE_STATE.time_seconds, g_BONUS_NATIVE_STATE.pit_counter,
          g_BONUS_NATIVE_STATE.pit_phase);
  kprintf("SMOKE demo-end lives-before=%d lives-after=%d score-before=%d\n",
          lives, PlayerLives(), score);
  kprintf("SMOKE demo-end score-after=%d native-phase=%u PITfraction=%u\n",
          LevelRunScore(), g_BONUS_NATIVE_PHASE, g_BONUS_NATIVE_STATE.pit_fraction);

  _require((gGame.state == GS_MENU) && (g_BONUS_NATIVE_STATE.gems > 0) &&
           (g_BONUS_NATIVE_STATE.result == 1U) &&
           (g_BONUS_NATIVE_STATE.finish_counter == SmokeBonus_FINISH_FRAMES) &&
           ((sDemoMacro[((g_BONUS_DEMO_INDEX - 1U) &
                        (BONUS_DEMO_MACRO_BYTES - 1U))] & 0x80U) != 0) &&
           ((g_BONUS_NATIVE_STATE.gems - initial_gems) ==
            (remaining - _bonus_remaining_gems())),
           "original macro sentinel ends the native route with exact real gem-map consumption");
  _require((PlayerLives() == lives) && (LevelRunScore() == score),
           "demo preserves player rewards");
  StateExitFor(GS_BONUS);
  _require(!BonusIsDemo(), "demo exit releases mode");
  kprintf("SMOKE bonus attract macro route and reward isolation PASS\n");
}


static
u32
_smoke_demo_expected_buttons(u8 macro_)
{
  u32 buttons = 0;

  if((macro_ & 3U) == 0U)
    buttons |= ControlLeft;
  if((macro_ & 3U) == 2U)
    buttons |= ControlRight;
  if(((macro_ >> 2) & 3U) == 0U)
    buttons |= ControlUp;
  if(((macro_ >> 2) & 3U) == 2U)
    buttons |= ControlDown;
  if((macro_ & 0x10U) != 0U)
    buttons |= ControlC;
  if((macro_ & 0x20U) != 0U)
    buttons |= ControlB;
  if((macro_ & 0x40U) != 0U)
    buttons |= ControlA;

  return buttons;
}


static
void
_check_level_demo_decoder(void)
{
  u32 macro;

  for(macro = 0; macro < 256U; macro++)
    _require(_level_demo_buttons((u8)macro) ==
             _smoke_demo_expected_buttons((u8)macro),
             "all normal MACRO direction/action byte combinations match retail5:6d93");

  _require((_level_demo_buttons(0x85U) == 0U) &&
           (_level_demo_buttons(0x75U) == (ControlA | ControlB | ControlC)),
           "sentinel alone is neutral and normal tape actions remain independent");
}


static
void
_check_level_demo_slot(int slot_, int expected_index_, int expected_difficulty_)
{
  enum
    {
      SmokeDemo_PREFIX_FRAMES = 52,
      SmokeDemo_PREFIX_CURSOR = 13,
      SmokeDemo_SENTINEL_CURSOR = (LEVEL_DEMO_TAPE_BYTES - 2),
      SmokeDemo_SENTINEL_FRAME = 4093,
      SmokeDemo_SENTINEL_STEPS = 5,
      SmokeDemo_TERMINAL_CALLS = 14
    };
  u32 expected_cursor;
  u32 macro;
  u32 step;
  int lives;
  int score;

  LevelQueueDemo(slot_);
  _require(LevelIsDemo() && (pending_entry_index() == expected_index_),
           "normal attract queue selects the authenticated LEVEL world/part");
  gGame.state = GS_LEVEL;
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  _require(StateEnter() >= 0, "normal attract production scene and tape load");
  _require(LevelIsDemo() && sDemoPlayback && (sDemoIndex == 0U) &&
           (sDemoMacroBytes == LEVEL_DEMO_TAPE_BYTES) &&
           (sLevelIndex == expected_index_) &&
           (MenuChosenDifficulty() == expected_difficulty_),
           "resident normal demo binds exact tape length, route and authored difficulty");
  lives = PlayerLives();
  score = sRunScore;
  gGame.padButtons = (ControlRight | ControlA | ControlC);

  for(step = 0; step < SmokeDemo_PREFIX_FRAMES; step++)
    {
      expected_cursor = sDemoIndex;
      if(sDemoPlayback && ((sLevelFrames & 3U) == 1U))
        expected_cursor = ((expected_cursor + 1U) & (LEVEL_DEMO_TAPE_BYTES - 1U));
      LevelSim();
      _require(sDemoIndex == expected_cursor,
               "normal playback consumes only native frames with frame%4==1");
      if(sDemoIndex != expected_cursor)
        continue;
      if(((sLevelFrames & 3U) == 2U) && (sDemoIndex != 0U))
        {
          macro = sDemoMacro[sDemoIndex - 1U];
          _require(sDemoPreviousButtons == _smoke_demo_expected_buttons((u8)macro),
                   "live normal replay ignores physical input and applies decoded tape controls");
        }
    }

  _require((sLevelFrames == SmokeDemo_PREFIX_FRAMES) &&
           (sDemoIndex == SmokeDemo_PREFIX_CURSOR) && sDemoPlayback,
           "normal replay prefix reaches the source-derived quartet cursor");

  // The byte-identity suite covers the complete tape. Advance only the terminal
  // cursor here so all three real sentinel paths finish in a bounded diagnostic.
  sDemoIndex = SmokeDemo_SENTINEL_CURSOR;
  sLevelFrames = SmokeDemo_SENTINEL_FRAME;
  for(step = 0; step < SmokeDemo_SENTINEL_STEPS; step++)
    LevelSim();

  _require((sDemoIndex == 0U) && !sDemoPlayback && LevelIsDemo() &&
           (sDemoFinish == (LEVEL_DEMO_TERMINAL_BEGIN + 1U)) &&
           (gGame.state == GS_LEVEL) &&
           ((sDemoMacro[LEVEL_DEMO_TAPE_BYTES - 1U] & 0x80U) != 0U),
           "actual final recording byte stops playback but retains the terminal demo owner");
  for(step = 0; (step < SmokeDemo_TERMINAL_CALLS) && (gGame.state == GS_LEVEL); step++)
    LevelSim();

  _require((step == SmokeDemo_TERMINAL_CALLS) &&
           (sDemoFinish == (LEVEL_DEMO_TERMINAL_END + 1U)) &&
           (gGame.state == GS_MENU),
           "normal sentinel exits after retail e666 increments50 through64");
  StateExitFor(GS_LEVEL);
  g_RESIDENT_GAME = -1;
  _require(!LevelIsDemo() && (PlayerLives() == lives) && (sRunScore == score),
           "normal demo teardown releases its tape without banking rewards");
  kprintf("SMOKE level attract slot=%d index=%d difficulty=%d PASS\n",
          slot_, expected_index_, expected_difficulty_);
}


static
void
_check_level_demo_interrupt(void)
{
  LevelQueueDemo(2);
  gGame.state = GS_LEVEL;
  gGame.padButtons = ControlStart;
  gGame.padPressed = ControlStart;
  _require(StateEnter() >= 0, "normal attract interrupt scene load");
  _advance_game();
  _require((gGame.state == GS_MENU) && (sLevelFrames == 0U),
           "any physical press exits normal attract before pause or simulation");
  StateExitFor(GS_LEVEL);
  g_RESIDENT_GAME = -1;
  gGame.padButtons = 0;
  gGame.padPressed = 0;
}


static
void
_check_level_demo(void)
{
  _check_level_demo_decoder();
  _check_level_demo_slot(2, 0, 1);
  _check_level_demo_slot(3, 4, 1);
  _check_level_demo_slot(4, 2, 1);
  _check_level_demo_interrupt();
  kprintf("SMOKE all normal attract routes, controls and exits PASS\n");
}
#endif


static
void
_collect_level(void)
{
  u32 cell;
  const EventTypeRec *type;
  int event;
  int slot;

  for(cell = 0; cell < ((u32)gLevel.lw * gLevel.lh); cell++)
    {
      event = (gLevel.grid[(cell * 2U) + 1U] & 127);
      if((event <= 0) || (event >= 122) || (event >= sTypeCount))
        continue;
      type = &sTypes[event];
      if(!LevelDifficultyAllows(type->difficulty) || (type->strength != 0) ||
         (type->points == 0) || (type->modifier == 37) ||
         (type->modifier == 27) || (type->modifier == 41) ||
         (type->movement == 2) || (type->movement == 4) ||
         (type->movement == 21) || (type->movement == 25) ||
         (type->movement == 37) || (type->movement == 38) ||
         (type->movement == 40) || (type->movement == 45) ||
         (type->movement == 47))
        continue;
      slot = _smoke_admit_cell((int)(cell % gLevel.lw), (int)(cell / gLevel.lw));
      _require(slot >= 0, "every selected authored pickup admits, not merely first48 rows");
      _touch_pickup(slot);
    }
}
#endif

#ifdef JAZZ_SMOKE_MECHANICS
#include "weapon_smoke.inc"
#endif
#include "hostile_smoke.inc"
#ifdef JAZZ_SMOKE_MECHANICS
/* The firing anchor belongs to the 32-pixel body top used by the player
 * sprite; spawning it from feet coordinates drops shots below the gun. */
static
void
_check_player_muzzle(void)
{
  enum
    {
      MUZZLE_SLOT_RIGHT = 7,
      MUZZLE_ALIGN_TOLERANCE_PX = 1
    };
  HgShot shot;
  ProjectileRect projectile;
  s32 feet_x;
  s32 feet_y;
  s32 expected_x;
  s32 expected_y;
  u16 anim;
  const u8 *info;

  _wa_open(0);
  _wa_prepare_stationary();
  _require(sPlayer.facing > 0, "muzzle regression starts facing right");
  anim = gLevel.slotAnim[MUZZLE_SLOT_RIGHT];
  info = EventAnimInfo(anim);
  _require(info != NULL, "firing slot exposes original signed AINF0/1");
  feet_x = FIXTOI(sPlayer.x);
  feet_y = FIXTOI(sPlayer.y);
  expected_x = (((s32)player_native_quarter_x() + (s8)info[0]) * 4);
  expected_y = ((feet_y - PLAYER_BODY_HEIGHT) + (s8)info[1]);
  _require((expected_x > feet_x) && (expected_y < feet_y),
           "original muzzle anchor sits past the gun above the feet");
  BulletsShutdown();
  _wa_input(ControlC);
  _require(BulletCount() == 1, "muzzle regression fires one real projectile");
  _require(hg_bullet_read(0, &shot) && shot.active && !shot.hostile &&
           (shot.definition == Wa_PROJECTILE_BLASTER),
           "friendly projectile snapshot retains actual BULT0 right-path identity");
  _smoke_projectile_rect(&projectile, 0, 0);
  expected_y -= (s32)(projectile.height / 2U);
  _require(shot.x >= expected_x, "projectile spawns forward of the gun anchor");
  _require((shot.y >= (expected_y - MUZZLE_ALIGN_TOLERANCE_PX)) &&
           (shot.y <= (expected_y + MUZZLE_ALIGN_TOLERANCE_PX)),
           "projectile spawns at the gun muzzle, not below the feet");
  _require(shot.y < feet_y, "projectile spawns above the feet origin");
  _wa_present();
  LevelExit();
  kprintf("SMOKE player muzzle alignment PASS\n");
}
#endif

#ifdef JAZZ_SMOKE_MECHANICS_MOTION_PLAYER
#include "motion_smoke.inc"
#endif
#ifdef JAZZ_SMOKE_MECHANICS_MOTION_ACTORS
#include "bridge_smoke.inc"
#include "native_actor_smoke.inc"
#endif



static
int
_finish_campaign_guardian(void)
{
  HgActor actor;
  HgGuardianIdentity identity;
  int step;
  int cell = _smoke_modifier_cell(8);
  int index;
  int valid;

  _require(cell >= 0, "campaign guardian has an actual authored source cell");
  if(cell < 0)
    return 0;
  index = _smoke_admit_cell((cell % gLevel.lw), (cell / gLevel.lw));
  valid = (index >= 0) && hg_boss_read(index, &actor) && !actor.child &&
          (actor.cell == (u32)cell);
  _require(valid, "campaign guardian uses its actual native48 source slot");
  if(!valid || !_hg_capture_guardian(index, &actor, &identity))
    return 0;
  _hg_place((actor.home_x + HgLimit_SAFE_OFFSET_X_PX),
            (actor.home_y + HgLimit_SAFE_OFFSET_Y_PX));
  if(!_hg_guardian_read(&identity, &actor, 0) ||
     !_hg_guardian_observe(&actor, 1))
    return 0;
  for(step = 0; (step < HgLimit_DEATH_WAIT_STEPS) && !actor.dying; step++)
    {
      if(!_hg_wound_guardian(&identity))
        return 0;
      valid = _hg_guardian_read(&identity, &actor, 0);
      _require(valid, "campaign guardian wound snapshot");
      if(!valid)
        return 0;
    }

  _require(actor.dying, "campaign guardian naturally defeated");
  if(!actor.dying)
    return 0;
  for(step = 0; (step < HgLimit_DEATH_WAIT_STEPS) && actor.active; step++)
    {
      _hg_guardian_step();
      valid = _hg_guardian_read(&identity, &actor, 1);
      _require(valid, "campaign guardian death snapshot");
      if(!valid)
        return 0;
    }

  _require(!actor.active, "campaign guardian death completes");
  return !actor.active;
}



// The existing slow-motion cheat provides a real pending-admission boundary.
static
void
_smoke_queue_pause(void)
{
  _require(!GameIsSlowMotion() && !GameIsPaused(), "pending pause starts in ordinary gameplay");
  GameSetSlowMotion(1);
  gGame.padButtons = ControlStart;
  gGame.padPressed = ControlStart;
  _advance_game();
  GameSetSlowMotion(0);
  _require(!GameIsPaused() && GameNativePausePending(),
           "actual slow-motion frozen presentation retains the requested pause until admission");
  gGame.padPressed = 0;
}


#ifdef JAZZ_SMOKE_MECHANICS
// The unchanged real timer sample cannot suppress an ordinary WORLD frame.
static
void
_smoke_request_pause(u32 buttons_)
{
  _reset_sim_clock();
  gGame.padButtons = (buttons_ | ControlStart);
  gGame.padPressed = gGame.padButtons;
  _advance_game();
  _require(GameIsPaused() && !GameNativePausePending() &&
           (g_PAD_PENDING == 0U),
           "real Start completes its native image and commits pause in the same pump");
  gGame.padPressed = 0;
}



enum
  {
    SmokePause_STALL_FIELDS = 12,
    SmokePause_DRAW_REPEATS = 4,
    SmokePause_ELAPSED_PIT_SECONDS = 3
  };

typedef struct SmokePauseClock
{
  TimeVal sample;
  TimeVal discarded;
  void *receive;
  u32 pit_last;
  u32 pit_cycles;
  u32 pit_fraction;
  u32 countdown;
  u32 irqs;
} SmokePauseClock;

static
u32
_pause_hash_bytes(u32 hash_, const void *bytes_, u32 size_)
{
  const u8 *bytes = (const u8 *)bytes_;
  u32 index;

  assert(bytes != NULL);
  for(index = 0; index < size_; index++)
    hash_ = ((hash_ ^ bytes[index]) * 16777619U);
  return hash_;
}


// Keep real DoIO alive, but route its reply away from the finite clock snapshot.
static
void
_pause_clock_inject(SmokePauseClock *clock_)
{
  assert(clock_ != NULL);
  clock_->sample = g_CLOCK_SAMPLE;
  clock_->receive = g_CLOCK_READ.ioi_Recv.iob_Buffer;
  clock_->pit_last = g_NATIVE_PIT_LAST_USEC;
  clock_->pit_cycles = g_NATIVE_PIT_CYCLES;
  clock_->pit_fraction = g_NATIVE_PIT_FRACTION;
  clock_->countdown = g_NATIVE_COUNTDOWN_UNITS;
  clock_->irqs = g_NATIVE_COUNTDOWN_IRQS;
  g_CLOCK_READ.ioi_Recv.iob_Buffer = &clock_->discarded;
  g_CLOCK_SAMPLE.tv_sec += SmokePause_ELAPSED_PIT_SECONDS;
}


static
void
_pause_clock_restore(const SmokePauseClock *clock_, s32 time_left_)
{
  assert(clock_ != NULL);
  g_CLOCK_READ.ioi_Recv.iob_Buffer = clock_->receive;
  g_CLOCK_SAMPLE = clock_->sample;
  g_NATIVE_PIT_LAST_USEC = clock_->pit_last;
  g_NATIVE_PIT_CYCLES = clock_->pit_cycles;
  g_NATIVE_PIT_FRACTION = clock_->pit_fraction;
  g_NATIVE_COUNTDOWN_UNITS = clock_->countdown;
  g_NATIVE_COUNTDOWN_IRQS = clock_->irqs;
  sLevelDeadline = (clock_->countdown + (u32)time_left_);
  _reset_sim_clock();
}


// One microsecond distinguishes menu edges in its real per-timestamp input cache.
static
void
_pause_menu_edge(u32 button_)
{
  u32 useconds = ((u32)g_CLOCK_SAMPLE.tv_usec + 1U);

  g_CLOCK_SAMPLE.tv_sec += (useconds / SIM_CLOCK_USEC_PER_SECOND);
  g_CLOCK_SAMPLE.tv_usec = (s32)(useconds % SIM_CLOCK_USEC_PER_SECOND);
  _sample_sim_time();
  gGame.padButtons = button_;
  gGame.padPressed = button_;
  _present_scene();
}


static
u32
_pause_world_hash(void)
{
  u32 hash = 2166136261U;
  u32 player_phase = player_animation_phase();
  u32 slot;

  hash = _pause_hash_bytes(hash, g_NATIVE_NIBBLE.shadow, (NativeNibble_SHADOW_WORDS * 2U));
  hash = _pause_hash_bytes(hash, g_NATIVE_NIBBLE.high, (NativeNibble_HIGH_WORDS * 2U));
  hash = _pause_hash_bytes(hash, g_NATIVE_RECORD_PAGES, NativeNibble_RECORD_OWNER_BYTES);
  hash = _pause_hash_bytes(hash, &g_TILE_PALETTE, sizeof(g_TILE_PALETTE));
  hash = _pause_hash_bytes(hash, &sPlayer, sizeof(sPlayer));
  hash = _pause_hash_bytes(hash, &player_phase, sizeof(player_phase));
  hash = _pause_hash_bytes(hash, g_EVENT_TEMPLATE_TYPE, sizeof(g_EVENT_TEMPLATE_TYPE));
  hash = _pause_hash_bytes(hash, g_EVENT_CHILD_OWNER, sizeof(g_EVENT_CHILD_OWNER));
  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    hash = _pause_hash_bytes(hash, &g_EVENT_ACTORS[slot], NATIVE_ACTOR_FIELD_BYTES);
  hash = _pause_hash_bytes(hash, g_EVENT_BRIDGES, sizeof(g_EVENT_BRIDGES));
  hash = _pause_hash_bytes(hash, g_EVENT_SUBMISSIONS, sizeof(g_EVENT_SUBMISSIONS));
  hash = _pause_hash_bytes(hash, &g_EVENT_NATIVE_TICK, sizeof(g_EVENT_NATIVE_TICK));
  hash = _pause_hash_bytes(hash, &g_EVENT_VGA_RING, sizeof(g_EVENT_VGA_RING));
  hash = _pause_hash_bytes(hash, &gLevel.waterY, sizeof(gLevel.waterY));
  hash = _pause_hash_bytes(hash, &gLevel.water_base, sizeof(gLevel.water_base));
  hash = _pause_hash_bytes(hash, &gLevel.waterTarget, sizeof(gLevel.waterTarget));
  hash = _pause_hash_bytes(hash, &g_NATIVE_NIBBLE.page_origin,
                           sizeof(g_NATIVE_NIBBLE.page_origin));
  hash = _pause_hash_bytes(hash, &g_NATIVE_NIBBLE.phase, sizeof(g_NATIVE_NIBBLE.phase));
  hash = _pause_hash_bytes(hash, &g_NATIVE_RECORD_PAGE, sizeof(g_NATIVE_RECORD_PAGE));
  hash = _pause_hash_bytes(hash, &g_NATIVE_LAST_PAINT_TICK, sizeof(g_NATIVE_LAST_PAINT_TICK));
  hash = _pause_hash_bytes(hash, &sLevelFrames, sizeof(sLevelFrames));
  hash = _pause_hash_bytes(hash, &g_HUD_FRAME, sizeof(g_HUD_FRAME));
  hash = _pause_hash_bytes(hash, &g_HUD_COUNTDOWN_DISPLAY, sizeof(g_HUD_COUNTDOWN_DISPLAY));
  hash = _pause_hash_bytes(hash, &g_HUD_COUNTDOWN_DIGIT, sizeof(g_HUD_COUNTDOWN_DIGIT));
  hash = _pause_hash_bytes(hash, &sLevelDeadline, sizeof(sLevelDeadline));
  return hash;
}


// Like the Bonus PIT fixture, retain real DoIO but receive its reply in scratch.
// The injected timestamp exercises the shared PIT, not a forced simulation step.
static
void
_check_pause_countdown_resume(s32 time_left_, int modal_)
{
  SmokePauseClock clock;
  u32 divider = g_NATIVE_PAUSE_DIVIDER;
  GameState active = GS_LEVEL;

  _pause_clock_inject(&clock);
  gGame.padPressed = 0;
  _advance_game();
  _require((GameNativeCountdown() - clock.countdown) >= SmokePause_ELAPSED_PIT_SECONDS,
           "shared PIT countdown continues through artificial elapsed LEVEL pause");
  gGame.padPressed = (modal_ ? ControlX : ControlStart);
  _advance_game();
  gGame.padPressed = 0;
  if(modal_)
    {
      _require((gGame.state == GS_GAMEOPTIONS) && GameIsPaused(),
               "frozen LEVEL X selects actual options before ordinary pause handling");
      _require(_transition_state(&active) >= 0,
               "actual frozen-to-options transition settles the native pause clock");
    }

  _require(!GameIsPaused() && (_level_time_left() == time_left_),
           "actual LEVEL resume restores remaining native time without rewinding shared PIT");
  _require(GameNativeCountdownDivider() == divider,
           "actual modal return restores the saved IRQ divider as well as whole time");
  _require((GameNativeCountdown() - clock.countdown) >= SmokePause_ELAPSED_PIT_SECONDS,
           "LEVEL timer restoration leaves the global countdown monotonic");

  if(modal_)
    {
      _pause_menu_edge(ControlB);
      _require(gGame.state == GS_LEVEL, "actual options cancellation returns to resident LEVEL");
      _require(_transition_state(&active) >= 0, "actual modal close retains the gameplay owner");
      gGame.padPressed = 0;
      _require(!GameIsPaused() && (_level_time_left() == time_left_),
               "modal return does not revive the old pause snapshot or lose frozen countdown time");
    }

  // Release injected time only after exercising the actual resume/close hooks.
  _pause_clock_restore(&clock, time_left_);
}


static
void
_check_pause_frozen_resume(void)
{
  u32 hash = _pause_world_hash();
  u32 frames = sLevelFrames;
  u32 tick = EventNativeTick();
  s32 time_left = _level_time_left();
  int draw;

  gGame.padPressed = 0;
  for(draw = 0; draw < SmokePause_DRAW_REPEATS; draw++)
    {
      _present_scene();
      _present();
      _sample_sim_time();
      _advance_game();
      _require(EventNativeSteps() == 0U, "held paused outer pump publishes zero frame admission");
      _require(GameIsPaused() && (_pause_world_hash() == hash) &&
               (g_SIM_CLOCK.phase == 0U),
               "frozen actual presentation preserves LOW/HIGH/R water native clocks palette actors");
    }

  _check_pause_countdown_resume(time_left, 0);
  _require(!GameIsPaused() && !GameNativePausePending() &&
           (g_SIM_CLOCK.phase == 0U) && (sLevelFrames == frames) &&
           (EventNativeTick() == tick),
           "real Start resume discards paused debt before another native frame");
  _advance_game();
  _require((sLevelFrames == (frames + 1U)) &&
           (EventNativeTick() == (u16)(tick + 1U)) &&
           (g_NATIVE_LAST_PAINT_TICK == EventNativeTick()),
           "first resumed ordinary pump admits exactly one complete image without elapsed debt");
}


static
void
_check_pause_modal_deadline(void)
{
  s32 time_left;

  _smoke_request_pause(0);
  _require(GameIsPaused(), "modal settlement starts from a completed actual native pause frame");
  // Capture the level's remaining time before held fields can advance
  // the shared PIT. The modal must preserve this admission snapshot.
  time_left = _level_time_left();
  gGame.padPressed = 0;
  WaitVBL(sVblIOReq, SmokePause_STALL_FIELDS);
  _sample_sim_time();
  _advance_game();
  _require(GameIsPaused(), "held fields retain the completed native pause");
  _check_pause_countdown_resume(time_left, 1);
}


static
void
_check_pause(void)
{
  u32 updates;
  u32 tick;
  u32 frames;
  s32 x;
  int bullets;

  _wa_find_clear();
  player_set_flying(1);
  GameSetSlowMotion(0);
  BulletsShutdown();
  tick = EventNativeTick();
  frames = sLevelFrames;
  x = sPlayer.x;
  bullets = BulletCount();
  updates = g_SMOKE_RESTORE.update_calls;
  _smoke_request_pause((ControlRight | ControlC));
  _require(GameIsPaused() && !GameNativePausePending() &&
           (EventNativeSteps() == 1U) &&
           (EventNativeTick() == (u16)(tick + 1U)) && (sLevelFrames == (frames + 1U)) &&
           (g_SMOKE_RESTORE.update_calls == (updates + 1U)) &&
           (g_NATIVE_LAST_PAINT_TICK == EventNativeTick()) &&
           (sPlayer.x > x) && (BulletCount() > bullets),
           "zero-elapsed Start consumes simultaneous input in one PRE WORLD END full paint before freeze");
  frames = sLevelFrames;
  tick = EventNativeTick();
  updates = g_SMOKE_RESTORE.update_calls;
  LevelStep();
  _require((sLevelFrames == frames) && (EventNativeTick() == tick) &&
           (g_SMOKE_RESTORE.update_calls == updates),
           "already-paused LevelStep cannot run another PRE WORLD or paint");
  _check_pause_frozen_resume();
}


static
void
_check_pause_generation_cancel(void)
{
  u32 generation = LevelGeneration();

  _smoke_queue_pause();
  LevelExit();
  _require(LevelEnter(0) >= 0, "pause generation cancellation uses a real level replacement");
  _require((LevelGeneration() != generation) && !GameNativePausePending() && !GameIsPaused(),
           "old generation request cannot freeze a replacement LEVEL");
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  _reset_sim_clock();
  _advance_game();
  _require(!g_NATIVE_PAUSE_PENDING && (sLevelFrames == 1U) &&
           (EventNativeTick() == 1U) && (g_NATIVE_LAST_PAINT_TICK == 1U),
           "shell drops stale generation pause and admits exactly one replacement frame");
}


static
void
_check_modal(u32 button_, GameState state_, int pending_)
{
  GameState active = GS_LEVEL;
  SmokePauseClock clock;
  u32 generation = LevelGeneration();
  u32 frames = sLevelFrames;
  u32 tick = EventNativeTick();
  s32 time_left;
  s32 x = sPlayer.x;
  s32 y = sPlayer.y;
  int i;

  g_RESIDENT_GAME = GS_LEVEL;
  if(pending_)
    _smoke_queue_pause();
  else
    _reset_sim_clock();

  gGame.padPressed = button_;
  _advance_game();
  _require(gGame.state == state_, "gameplay shortcut opens the requested modal");
  time_left = _level_time_left();
  _require(_transition_state(&active) >= 0, "gameplay modal assets load");
  _require(!g_NATIVE_PAUSE_PENDING && !GameIsPaused(),
           "actual modal transition cancels the pending source-ordered pause");
  _pause_clock_inject(&clock);
  for(i = 0; i < 12; i++)
    {
      _sample_sim_time();
      _advance_game();
      _present_scene();
      _present();
    }

  _require((GameNativeCountdown() - clock.countdown) >= SmokePause_ELAPSED_PIT_SECONDS,
           "ordinary WORLD modal leaves global PIT running during elapsed presentation time");

  _pause_menu_edge(ControlB);
  _require(gGame.state == GS_LEVEL, "cancelled modal returns to the resident gameplay scene");
  _require(_transition_state(&active) >= 0, "modal resume retains gameplay assets");
  _require((LevelGeneration() == generation) && (sLevelFrames == frames) &&
           (sPlayer.x == x) && (sPlayer.y == y),
           "modal residence and cancellation preserve scene identity physics and elapsed time");
  _require(!GameIsPaused() && !GameNativePausePending() &&
           (_level_time_left() == time_left) &&
           ((GameNativeCountdown() - clock.countdown) >= SmokePause_ELAPSED_PIT_SECONDS),
           "unpaused GAMEOPTIONS/SAVE/LOAD close preserves entry time without global PIT rollback");
  gGame.padPressed = 0;
  _pause_clock_restore(&clock, time_left);
  LevelStep();
  _require((EventNativeTick() == (tick + 1U)) &&
           (g_NATIVE_LAST_PAINT_TICK == EventNativeTick()) &&
           !GameIsPaused() && !GameNativePausePending(),
           "modal return completes fresh native graphics rather than reviving a paused presentation");
}


static
void
_check_modal_forward(GameState child_)
{
  SmokePauseClock clock;
  GameState active;
  u32 generation = LevelGeneration();
  u32 frames = sLevelFrames;
  s32 parent_time;
  s32 child_time;

  _reset_sim_clock();
  gGame.padPressed = ControlX;
  _advance_game();
  parent_time = _level_time_left();
  active = GS_LEVEL;
  _require(_transition_state(&active) >= 0, "sequential WORLD options parent enters");
  _pause_clock_inject(&clock);
  _sample_sim_time();
  // Earlier cases only cancel options; Save is row1, then retained Load is row2.
  _pause_menu_edge(ControlDown);
  _pause_menu_edge(ControlA);
  _require(gGame.state == child_, "actual options cursor forwards to the selected SAVE/LOAD child");

  // Original GAMEOPTIONS has returned before main dispatches this fresh episode.
  StateExitFor(GS_GAMEOPTIONS);
  _require(_level_time_left() == parent_time,
           "parent close settles only its own entry countdown before child dispatch");
  g_CLOCK_SAMPLE.tv_sec++;
  _sample_sim_time();
  child_time = _level_time_left();
  _require(child_time < parent_time, "real shared PIT advances in the interdialog WORLD interval");
  _require(StateEnter() >= 0, "selected child opens as a fresh actual menu episode");
  active = child_;
  g_CLOCK_SAMPLE.tv_sec += SmokePause_ELAPSED_PIT_SECONDS;
  _sample_sim_time();
  _pause_menu_edge(ControlB);
  _require(gGame.state == GS_LEVEL, "SAVE/LOAD cancellation returns directly to WORLD, not options");
  _require(_transition_state(&active) >= 0, "sequential child closes through actual shell dispatch");
  _require((_level_time_left() == child_time) && (child_time < parent_time) &&
           ((GameNativeCountdown() - clock.countdown) > SmokePause_ELAPSED_PIT_SECONDS),
           "child restores its own entry countdown without a later stale parent deadline rollback");
  _require((LevelGeneration() == generation) && (sLevelFrames == frames) &&
           !GameIsPaused() && !GameNativePausePending(),
           "sequential modal episodes retain the gameplay generation without reviving pause");
  gGame.padPressed = 0;
  _pause_clock_restore(&clock, parent_time);
}

// A clear world-space pocket alone does not satisfy original9:1442's cull.
// Reuse the established relocation/follow owner before constructing a probe.
static
void
_smoke_prepare_cadence_probe(void)
{
  u32 generation = LevelGeneration();

  _require((gGame.state == GS_LEVEL) && (g_RESIDENT_GAME == GS_LEVEL) &&
           !GameIsPaused() && !GameIsSlowMotion() && !LevelLoadPending() &&
           (g_PAD_PENDING == 0U),
           "cadence fixture starts in its actual running resident WORLD owner");
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  _wa_prepare_stationary();
  _hg_place(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  _require((gGame.state == GS_LEVEL) && (LevelGeneration() == generation) &&
           _wa_is_clear(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y)),
           "real camera follow settles the clear source pocket without replacing its scene");
}


static
void
_smoke_require_cadence_geometry(const HgShot *shot_)
{
  enum { SmokeFrame_FRIENDLY_ABOVE_PIXELS = 32 };
  ProjectileRect bounds;
  s32 camera_x;
  s32 camera_y;

  _smoke_projectile_rect(&bounds, (shot_->x / EVENT_QUARTER_PIXELS), shot_->y);
  LevelCameraPosition(&camera_x, &camera_y);
  camera_x /= EVENT_QUARTER_PIXELS;
  _require(shot_->active && !shot_->hostile &&
           (shot_->definition == Wa_PROJECTILE_BLASTER) && (shot_->dx != 0) &&
           (shot_->dy == 0),
           "cadence probe retains the real ordinary moving BULT0 path");
  // Match9:1442's current-origin camera cull, including its32-pixel upper allowance.
  _require(((bounds.y + SmokeFrame_FRIENDLY_ABOVE_PIXELS) >= camera_y) &&
           (bounds.y <= (camera_y + GAME_VIEW_H)) && (bounds.x >= camera_x) &&
           (bounds.x <= ((camera_x + (GAME_SCREEN_W / EVENT_QUARTER_PIXELS)) -
                         bounds.width)),
           "cadence projectile stored origin satisfies actual Source friendly camera admission");
  _require(native_mask_passable((u16)((bounds.x + bounds.width) - 1U),
                                 (u16)(bounds.y + 1)),
           "cadence BULT0 leading corner is passable before the real projectile consumer");
}


static
void
_check_frame_coupled_pump(int stalled_)
{
  HgShot before;
  HgShot after;
  u32 frames;
  u32 tick;
  u32 motion;
  u32 updates;
  u32 hud;
  u32 presents;
  int screen;

  _smoke_prepare_cadence_probe();
  BulletsShutdown();
  _require(bullet_fire(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y), 1, 0, 0) &&
           hg_shot_read(0, &before) && before.active,
           "frame-coupled probe uses one genuine original BULT projectile");
  _smoke_require_cadence_geometry(&before);
  if(stalled_)
    {
      WaitVBL(sVblIOReq, SmokePause_STALL_FIELDS);
      _sample_sim_time();
    }
  else
    _reset_sim_clock();
  frames = sLevelFrames;
  tick = EventNativeTick();
  motion = g_MOTION_TICK;
  updates = g_SMOKE_RESTORE.update_calls;
  hud = g_HUD_FRAME;
  presents = g_SMOKE_PRESENTS;
  screen = gGame.sc.sc_curScreen;
  gGame.padButtons = ControlB;
  gGame.padPressed = ControlB;
  _advance_game();
  gGame.padPressed = 0;
  _require((EventNativeSteps() == 1U) &&
           (EventNativeTick() == (u16)(tick + 1U)) && (sLevelFrames == (frames + 1U)) &&
           (g_MOTION_TICK == (motion + 1U)) &&
           (g_SMOKE_RESTORE.update_calls == (updates + 1U)) &&
           (g_HUD_FRAME == (hud + 1U)) && (g_PAD_PENDING == 0U) &&
           (sPrevButtons == ControlB) && !g_WEAPON_EDGE_PENDING &&
           (g_EVENT_PROJECTILE_TICK == EventNativeTick()),
           "unchanged or stalled timer admits one PRE input actor projectile END and HUD frame");
  _smoke_require_cadence_geometry(&before);
  _require(hg_shot_read(0, &after) && after.active &&
           (after.x == (before.x + before.dx +
                        ((EventNativeCameraDeltaX() / EVENT_QUARTER_PIXELS) *
                         EVENT_QUARTER_PIXELS))) &&
           (after.y == (before.y + before.dy)),
           "outer pump advances actual shared projectile exactly once, never seven times");
  _require((g_NATIVE_LAST_PAINT_TICK == EventNativeTick()) &&
           g_NATIVE_PHYSICAL_PRESENTATION_DIRTY && (g_SMOKE_PRESENTS == presents),
           "one admitted native frame finishes full history paint before physical presentation");
  _present_scene();
  _require(!g_NATIVE_PHYSICAL_PRESENTATION_DIRTY &&
           (g_SMOKE_PRESENTS == presents),
           "one actual present_scene converts the completed native history without another world frame");
  _present();
  _require((g_SMOKE_PRESENTS == (presents + 1U)) &&
           (gGame.sc.sc_curScreen == ((screen + 1) % gGame.sc.sc_nScreens)) &&
           (EventNativeTick() == (u16)(tick + 1U)),
           "ordinary outer pump displays exactly one complete native image");
  gGame.padButtons = 0;
  BulletsShutdown();
}


static
void
_check_slow_motion_frames(void)
{
  u32 hash;
  u32 tick;
  u32 frames;
  u32 updates;

  _smoke_prepare_cadence_probe();
  BulletsShutdown();
  GameSetSlowMotion(1);
  tick = EventNativeTick();
  frames = sLevelFrames;
  updates = g_SMOKE_RESTORE.update_calls;
  hash = _pause_world_hash();
  gGame.padButtons = ControlC;
  gGame.padPressed = ControlC;
  _advance_game();
  gGame.padPressed = 0;
  _require((EventNativeSteps() == 0U) && (_pause_world_hash() == hash) &&
           ((g_PAD_PENDING & ControlC) != 0U) && (BulletCount() == 0),
           "explicit slow-motion cheat freezes first world image and retains existing shell pending bits");
  _present_scene();
  _present();
  _advance_game();
  _require((EventNativeSteps() == 1U) &&
           (EventNativeTick() == (u16)(tick + 1U)) &&
           (sLevelFrames == (frames + 1U)) &&
           (g_SMOKE_RESTORE.update_calls == (updates + 1U)) &&
           (g_NATIVE_LAST_PAINT_TICK == EventNativeTick()) &&
           (g_PAD_PENDING == 0U) && g_FIRED_THIS_TICK && (BulletCount() > 0),
           "next slow-motion presentation admits one full image and held-through-admission fire once");
  _present_scene();
  _present();
  hash = _pause_world_hash();
  gGame.padButtons = 0;
  _advance_game();
  _require((EventNativeSteps() == 0U) && (_pause_world_hash() == hash),
           "alternate slow-motion presentation keeps full world and indexed history frozen");
  _present_scene();
  _present();
  GameSetSlowMotion(0);
  BulletsShutdown();
}



static
void
_check_hud_clock_phases(void)
{
  u32 divider = GameNativeCountdownDivider();
  u32 deadline = sLevelDeadline;
  u32 seconds = g_HUD_COUNTDOWN_DISPLAY;
  u32 irqs;
  u32 digit;

  _require(g_HUD_COUNTDOWN_DIGIT == 0U, "new PANEL starts with its original zero glyph");
  sLevelDeadline = GameNativeCountdown() + 478U;
  for(irqs = 0; irqs < 69U; irqs++)
    {
      g_NATIVE_COUNTDOWN_IRQS = irqs;
      _level_step_hud_clock();
      _require((g_HUD_COUNTDOWN_DISPLAY == 478U) &&
               (g_HUD_COUNTDOWN_DIGIT == (9U - (irqs / 7U))),
               "every IRQ selects the original 7:58 divider glyph");
    }

  GameRestoreNativeCountdownDivider(53U);
  _level_step_hud_clock();
  digit = g_HUD_COUNTDOWN_DIGIT;
  _require(digit == 7U, "nonzero IRQ digit precedes the no-write checks");
  GameRestoreNativeCountdownDivider(1U);
  sLevelDeadline = GameNativeCountdown() + 600U;
  g_COMPLETION_PHASE = 1;
  _level_step_hud_clock();
  g_COMPLETION_PHASE = 0;
  _require((g_HUD_COUNTDOWN_DISPLAY == 478U) && (g_HUD_COUNTDOWN_DIGIT == digit),
           "completion preserves all native panel clock cells");
  g_RESTORE_ACTIVE = 1;
  _level_step_hud_clock();
  g_RESTORE_ACTIVE = 0;
  _require((g_HUD_COUNTDOWN_DISPLAY == 478U) && (g_HUD_COUNTDOWN_DIGIT == digit),
           "life restore preserves all native panel clock cells");
  sLevelDeadline = GameNativeCountdown();
  _level_step_hud_clock();
  sLevelDeadline--;
  _level_step_hud_clock();
  _require((g_HUD_COUNTDOWN_DISPLAY == 0U) && (g_HUD_COUNTDOWN_DIGIT == digit),
           "expired whole time does not erase the last actual IRQ digit");
  sLevelDeadline = GameNativeCountdown() + 600U;
  _level_step_hud_clock();
  _require((_level_time_left() == 599) && (g_HUD_COUNTDOWN_DISPLAY == 599U) &&
           (g_HUD_COUNTDOWN_DIGIT == 0U), "HUD caps the same live seconds word at 9:59");
  GameRestoreNativeCountdownDivider(divider);
  sLevelDeadline = deadline;
  g_HUD_COUNTDOWN_DISPLAY = seconds;
  g_HUD_COUNTDOWN_DIGIT = 0;
}


static
void
_check_timing(void)
{
  SmokePauseClock clock;
  s32 duration = (5 - MenuChosenDifficulty()) * 120;

  player_begin_run();
  gGame.state = GS_LEVEL;
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  // Leave the cached shell sample stale across actual level and music loads.
  _pause_clock_inject(&clock);
  _require(LevelEnter(0) >= 0, "clock real level load");
  _require(((GameNativeCountdown() - clock.countdown) >= SmokePause_ELAPSED_PIT_SECONDS) &&
           (_level_time_left() == duration),
           "successful entry samples the PIT after loading without billing that time to WORLD");
  _pause_clock_restore(&clock, duration);
  _check_hud_clock_phases();
  g_RESIDENT_GAME = GS_LEVEL;
  _check_pause();
  _check_pause_modal_deadline();
  _check_pause_generation_cancel();
  _check_modal(ControlX, GS_GAMEOPTIONS, 1);
  _check_modal(ControlLeftShift, GS_LOAD, 1);
  _check_modal(ControlRightShift, GS_SAVE, 1);
  _check_modal(ControlX, GS_GAMEOPTIONS, 0);
  _check_modal(ControlLeftShift, GS_LOAD, 0);
  _check_modal(ControlRightShift, GS_SAVE, 0);
  _check_modal_forward(GS_SAVE);
  _check_modal_forward(GS_LOAD);
  _check_frame_coupled_pump(0);
  _check_frame_coupled_pump(1);
  _check_slow_motion_frames();
  LevelExit();
  g_RESIDENT_GAME = -1;
}
#endif



#ifndef JAZZ_SMOKE_MECHANICS
static
void
_check_record_corruption(const SaveGameSnapshot *snapshot_)
{
  u32 record[(SMOKE_OLD_SETTINGS_BYTES / sizeof(u32))];
  SaveGameSnapshot untouched = *snapshot_;
  SaveGameInfo info;
  SaveData settings = gSave;
  const char *path = "/NVRAM/Jazz Jackrabbit Save 3";
  const char *path_a = "/NVRAM/Jazz Jackrabbit Save 3A";
  const char *path_b = "/NVRAM/Jazz Jackrabbit Save 3B";
  const char *settings_a = SAVE_FILE_NAME "A";
  const char *settings_b = SAVE_FILE_NAME "B";

  DeleteFile((char *)path);
  DeleteFile((char *)path_a);
  DeleteFile((char *)path_b);
  _require(SaveGameWrite(3, "CHECKPOINT 3", snapshot_) == SaveGameStatus_OK,
           "install first campaign journal generation");
  _require(SaveGameWrite(3, "CHECKPOINT 3", snapshot_) == SaveGameStatus_OK,
           "install second campaign journal generation");
  _require(save_read_record(path_a, (u8 *)record, SMOKE_GAME_BANK_BYTES) >= 0,
           "read campaign bank A for corruption");
  ((u8 *)record)[SMOKE_GAME_BANK_BYTES - 1] ^= 1;
  _require(save_write_record(path_a, (u8 *)record, SMOKE_GAME_BANK_BYTES) >= 0,
           "corrupt campaign bank A");
  _require(save_read_record(path_b, (u8 *)record, SMOKE_GAME_BANK_BYTES) >= 0,
           "read campaign bank B for corruption");
  ((u8 *)record)[SMOKE_GAME_BANK_BYTES - 1] ^= 1;
  _smoke_envelope_seal((u8 *)record, SMOKE_GAME_BANK_BYTES);
  _require(save_write_record(path_b, (u8 *)record, SMOKE_GAME_BANK_BYTES) >= 0,
           "corrupt campaign payload under independently valid envelope");
  _require(SaveGameRead(3, &untouched) == SaveGameStatus_CORRUPT,
           "campaign checksum corruption is rejected without a valid fallback");
  _require(memcmp(&untouched, snapshot_, sizeof(untouched)) == 0,
           "failed campaign read leaves destination unchanged");
  _require((SaveGameSlotInfo(3, &info) == SaveGameStatus_CORRUPT) && info.occupied,
           "corrupt campaign remains occupied instead of appearing empty");
  _require(SaveGameWrite(3, "CHECKPOINT 3", snapshot_) == SaveGameStatus_OK,
           "campaign journal recovers after both banks are corrupt");

  memset(record, 0, sizeof(record));
  _require(save_read_protected_record(SAVE_FILE_NAME,
                                     (u8 *)record,
                                     SMOKE_SETTINGS_RECORD_BYTES) >= 0,
           "read current protected settings payload");
  DeleteFile((char *)settings_a);
  DeleteFile((char *)settings_b);
  DeleteFile((char *)SAVE_FILE_NAME);
  _require(save_write_record(SAVE_FILE_NAME,
                            (u8 *)record,
                            SMOKE_OLD_SETTINGS_BYTES) >= 0,
           "write obsolete settings-sized legacy NVRAM image");
  _require(SaveLoad() < 0, "obsolete 256-byte settings record is rejected");
  DeleteFile(SAVE_FILE_NAME);
  gSave = settings;
  _require(SavePersist() >= 0, "restore current settings after obsolete-record rejection");
}


static
void
_check_campaign_generations(const SaveGameSnapshot *snapshot_)
{
  u32 bank[((SMOKE_GAME_BANK_BYTES + (sizeof(u32) - 1U)) / sizeof(u32))];
  u32 legacy[((SMOKE_GAME_RECORD_BYTES + (sizeof(u32) - 1U)) / sizeof(u32))];
  u32 unchanged[((SMOKE_GAME_RECORD_BYTES + (sizeof(u32) - 1U)) / sizeof(u32))];
  SaveGameSnapshot first = *snapshot_;
  SaveGameSnapshot second = *snapshot_;
  SaveGameSnapshot restored;
  SaveGameInfo info;
  const char *path = "/NVRAM/Jazz Jackrabbit Save 2";
  const char *path_a = "/NVRAM/Jazz Jackrabbit Save 2A";
  const char *path_b = "/NVRAM/Jazz Jackrabbit Save 2B";

  second.world_number = (first.world_number + 1U);
  DeleteFile((char *)path);
  DeleteFile((char *)path_a);
  DeleteFile((char *)path_b);
  _require(SaveGameWrite(2, "FIRST", &first) == SaveGameStatus_OK,
           "first campaign write creates bank A");
  _require(SaveGameWrite(2, "SECOND", &second) == SaveGameStatus_OK,
           "second campaign write creates bank B");
  _require(save_read_record(path_a, (u8 *)bank, SMOKE_GAME_BANK_BYTES) >= 0,
           "campaign bank A has its bounded envelope length");
  _require(save_read_record(path_b, (u8 *)bank, SMOKE_GAME_BANK_BYTES) >= 0,
           "campaign bank B has its bounded envelope length");
  ((u8 *)bank)[SMOKE_GAME_BANK_BYTES - 1] ^= 1;
  _require(save_write_record(path_b, (u8 *)bank, SMOKE_GAME_BANK_BYTES) >= 0,
           "corrupt newest campaign bank");
  restored = second;
  _require((SaveGameRead(2, &restored) == SaveGameStatus_OK) &&
           (memcmp(&restored, &first, sizeof(restored)) == 0),
           "newest campaign corruption falls back to older valid payload");
  _require((SaveGameSlotInfo(2, &info) == SaveGameStatus_OK) &&
           (strcmp(info.name, "FIRST") == 0),
           "campaign fallback restores the older generation name");
  _require(SaveGameWrite(2, "SECOND", &second) == SaveGameStatus_OK,
           "campaign write succeeds after newest-bank corruption");
  _require((SaveGameRead(2, &restored) == SaveGameStatus_OK) &&
           (memcmp(&restored, &second, sizeof(restored)) == 0),
           "replacement campaign generation reads back");

  _require(save_read_protected_record(path,
                                     (u8 *)legacy,
                                     SMOKE_GAME_RECORD_BYTES) >= 0,
           "capture campaign payload for legacy fixture");
  DeleteFile((char *)path_a);
  DeleteFile((char *)path_b);
  DeleteFile((char *)path);
  _require(save_write_record(path, (u8 *)legacy, SMOKE_GAME_RECORD_BYTES) >= 0,
           "install legacy campaign record without journal banks");
  _require((SaveGameRead(2, &restored) == SaveGameStatus_OK) &&
           (memcmp(&restored, &second, sizeof(restored)) == 0),
           "legacy campaign remains readable");
  _require(save_read_record(path, (u8 *)unchanged, SMOKE_GAME_RECORD_BYTES) >= 0,
           "read legacy campaign after loading");
  _require(memcmp(legacy, unchanged, sizeof(legacy)) == 0,
           "campaign load never rewrites legacy bytes");
  DeleteFile((char *)path);
  _require(SaveGameWrite(2, "SECOND", &second) == SaveGameStatus_OK,
           "restore protected campaign after legacy fixture");
}


static
void
_check_snapshot_restart(void)
{
  SaveGameSnapshot snapshot;
  SaveGameSnapshot restored;
  SaveGameInfo info;
  s32 checkpoint_x;
  s32 checkpoint_y;
  int slot;
  GameState active;

  MenuRestoreSelection(0, 1);
  player_begin_run();
  LevelResetRunScore();
  gGame.state = GS_LEVEL;
  _require(LevelEnter(SMOKE_SAVE_SCENE) >= 0, "save checkpoint real scene load");
  g_RESIDENT_GAME = GS_LEVEL;
  checkpoint_x = ((gLevel.startX * TILE_SIZE) + PLAYER_BODY_HALF_WIDTH);
  checkpoint_y = ((gLevel.startY + 1) * TILE_SIZE);
  player_set_checkpoint(checkpoint_x, checkpoint_y);
  player_relocate((checkpoint_x + TILE_SIZE), checkpoint_y);
  _require(GameSaveSlot(0, "checkpoint 0") == SaveGameStatus_OK,
           "active scene saves its checkpoint rather than current position");
  _require(SaveGameRead(0, &snapshot) == SaveGameStatus_OK,
           "read actual campaign capture");
  _require((snapshot.checkpoint_x == (u32)checkpoint_x) &&
           (snapshot.checkpoint_y == (u32)checkpoint_y) &&
           (snapshot.level_index == SMOKE_SAVE_SCENE),
           "saved checkpoint and actual scene identity round trip");
  snapshot.world_number = SMOKE_SAVE_WORLD_NUMBER;
  snapshot.bonus_map = SMOKE_SAVE_BONUS_MAP;
  snapshot.cheated = 1;
  snapshot.episode = 2;
  snapshot.difficulty = 2;
  _check_campaign_generations(&snapshot);
  for(slot = 0; slot < SAVE_GAME_SLOTS; slot++)
    {
      _require(SaveGameWrite(slot, "checkpoint", &snapshot) == SaveGameStatus_OK,
               "each native campaign slot writes real NVRAM");
      _require(SaveGameSlotInfo(slot, &info) == SaveGameStatus_OK,
               "each campaign slot lists successfully");
      _require(info.occupied && (strcmp(info.name, "CHECKPOINT") == 0) &&
               (memcmp(&info.snapshot, &snapshot, sizeof(snapshot)) == 0),
               "campaign slot preserves name and all native campaign fields");
    }

  _require(SavePersist() >= 0, "current settings write before storage regression");
  _check_record_corruption(&snapshot);
  EventAddScore(30);
  player_add_weapon_ammo(1, 7);
  player_add_rapid_fire();
  player_set_flying(1);
  PlayerAddLife();
  PlayerDamage(8);
  LevelExit();
  _require(LevelEnter(2) >= 0, "change scene before restoring saved checkpoint");
  active = GS_LEVEL;
  gGame.state = GS_LOAD;
  _require(_transition_state(&active) >= 0, "enter real resident load menu");
  gGame.padPressed = ControlA;
  _sample_sim_time();
  _present_scene();
  _require(gGame.state == GS_LEVEL, "confirmed saved slot leaves the load menu");
  _require(_transition_state(&active) >= 0, "load confirmation restarts the resident scene");
  _require((LevelCurrentIndex() == SMOKE_SAVE_SCENE) &&
           (sPlayer.x == ITOFIX(checkpoint_x)) && (sPlayer.y == ITOFIX(checkpoint_y)),
           "campaign load restarts the actual scene at saved checkpoint");
  _require((player_energy() == 16) && (PlayerLives() == PLAYER_START_LIVES) &&
           (LevelRunScore() == 0) && (player_weapon_type() == -1) &&
           (player_weapon_ammo(1) == 0) && (player_fire_speed() == 0) &&
           !player_is_flying() && (sLevelFrames == 0),
           "checkpoint load resets health lives score ammo abilities and elapsed time");
  _require((MenuChosenEpisode() == (int)snapshot.episode) &&
           (MenuChosenDifficulty() == (int)snapshot.difficulty),
           "campaign load restores episode and difficulty");
  _require(GameSaveSlot(1, "RESTORED") == SaveGameStatus_OK,
           "restored campaign can be saved again");
  _require((SaveGameRead(1, &restored) == SaveGameStatus_OK) &&
           (memcmp(&snapshot, &restored, sizeof(snapshot)) == 0),
           "checkpoint restart retains world counter bonus map cheated flag and scene identity");
  {
    u32 generation = LevelGeneration();

    active = GS_LEVEL;
    _smoke_queue_pause();
    _require(GameLoadSlot(1) == SaveGameStatus_OK,
             "pending-pause load cancellation queues the actual saved checkpoint");
    _require(LevelLoadPending() && !GameNativePausePending() && !GameIsPaused(),
             "real pending checkpoint load invalidates the old native pause request");
    _require(_transition_state(&active) >= 0, "pending-pause checkpoint load replaces the scene");
    _require((LevelGeneration() != generation) && !g_NATIVE_PAUSE_PENDING && !GameIsPaused(),
             "successful checkpoint load never carries a requested pause into its new generation");
  }

  LevelExit();
  g_RESIDENT_GAME = -1;
  MenuRestoreSelection(0, 1);
  kprintf("SMOKE campaign snapshots/checkpoint restart/storage corruption PASS\n");
}




static
void
_check_legacy_episode_settings(void)
{
  SaveData expected = gSave;
  u32 image[(SMOKE_SETTINGS_RECORD_BYTES / sizeof(u32))];
  u32 unchanged[(SMOKE_SETTINGS_RECORD_BYTES / sizeof(u32))];
  const char *path_a = SAVE_FILE_NAME "A";
  const char *path_b = SAVE_FILE_NAME "B";
  int episode;

  _require(save_read_protected_record(SAVE_FILE_NAME,
                                     (u8 *)image,
                                     SMOKE_SETTINGS_RECORD_BYTES) >= 0,
           "read valid settings before legacy semantic migration");
  DeleteFile((char *)path_a);
  DeleteFile((char *)path_b);
  DeleteFile(SAVE_FILE_NAME);
  ((u8 *)image)[SMOKE_SETTINGS_VERSION_OFFSET] = SMOKE_SETTINGS_LEGACY_VERSION;
  _require(save_write_record(SAVE_FILE_NAME,
                            (u8 *)image,
                            SMOKE_SETTINGS_RECORD_BYTES) >= 0,
           "install valid legacy global-ranked record with unchanged checksum payload");
  _require((SaveLoad() >= 0) &&
           (memcmp(&gSave.settings, &expected.settings, sizeof(expected.settings)) == 0),
           "legacy migration preserves every user setting binding detail and color value");
  for(episode = 0; episode < SAVE_HISCORE_SLOTS; episode++)
    _require(SaveHiScore(episode) == SMOKE_EPISODE_DEFAULT_SCORE,
             "unknown legacy ranking identities are not fabricated as episode records");
  _require(save_read_record(SAVE_FILE_NAME,
                           (u8 *)unchanged,
                           SMOKE_SETTINGS_RECORD_BYTES) >= 0,
           "read legacy profile after migration");
  _require(memcmp(image, unchanged, sizeof(image)) == 0,
           "loading legacy settings never persists or rewrites old user bytes");
  DeleteFile(SAVE_FILE_NAME);
  gSave = expected;
  _require(SavePersist() >= 0, "restore protected settings after legacy migration");
}


static
void
_reject_invalid_selection(const SaveData *valid_, int episode_, int difficulty_)
{
  u32 invalid_offset = ((episode_ >= SAVE_HISCORE_SLOTS) ? 12U : 13U);
  u8 invalid_value = ((episode_ >= SAVE_HISCORE_SLOTS) ?
                      (u8)episode_ : (u8)difficulty_);

  gSave = *valid_;

  gSave.settings.episode = (u8)episode_;
  gSave.settings.difficulty = (u8)difficulty_;
  _require(SavePersist() < 0, "out-of-range menu selection is not published");
  _require((SaveLoad() >= 0) && (memcmp(&gSave, valid_, sizeof(gSave)) == 0),
           "rejected menu selection preserves the valid protected settings");

  // The shared envelope adapter does not own settings semantics. Bypass only
  // SavePersist's publisher to retain direct coverage of SaveLoad validation.
  _require(_smoke_write_invalid_setting(invalid_offset, invalid_value) >= 0,
           "install checksummed invalid selection through decoder-only fixture");
  _require((SaveLoad() < 0) &&
           (gSave.settings.episode == 0) && (gSave.settings.difficulty == 1) &&
           (gSave.settings.musicVol == 100) && (gSave.settings.sfxVol == 100),
           "invalid saved selection is rejected before defaults are published");
  gSave = *valid_;
  _require(SavePersist() >= 0, "restore valid settings after decoder rejection");
}


static
void
_check_invalid_publication(const SaveData *valid_)
{
  int field;

  for(field = 0; field < 5; field++)
    {
      gSave = *valid_;
      switch(field)
        {
        case 0:
          gSave.settings.musicVol = 101;
          break;
        case 1:
          gSave.settings.sfxVol = 255;
          break;
        case 2:
          gSave.settings.bindings[0] = SAVE_BINDING_BUTTON_COUNT;
          break;
        case 3:
          gSave.settings.detail = 3;
          break;
        default:
          gSave.settings.colors = 3;
          break;
        }
      _require(SavePersist() < 0, "every bounded invalid setting is rejected before publication");
      _require((SaveLoad() >= 0) && (memcmp(&gSave, valid_, sizeof(gSave)) == 0),
               "rejected invalid setting preserves every valid NVRAM value");
    }
}


static
void
_check_settings_generations(void)
{
  u32 bank[((SMOKE_SETTINGS_BANK_BYTES + (sizeof(u32) - 1U)) / sizeof(u32))];
  SaveData original = gSave;
  SaveData first = gSave;
  SaveData second;
  SaveData expected;
  const char *path_a = SAVE_FILE_NAME "A";
  const char *path_b = SAVE_FILE_NAME "B";

  first.settings.episode = 2;
  first.settings.difficulty = 1;
  second = first;
  second.settings.episode = 5;
  second.settings.difficulty = 3;
  second.settings.musicVol = ((first.settings.musicVol == 100) ? 90 : 100);
  DeleteFile(SAVE_FILE_NAME);
  DeleteFile((char *)path_a);
  DeleteFile((char *)path_b);
  gSave = first;
  _require(SavePersist() >= 0, "first settings write creates bank A");
  gSave = second;
  _require(SavePersist() >= 0, "second settings write creates bank B");
  _require(save_read_record(path_a, (u8 *)bank, SMOKE_SETTINGS_BANK_BYTES) >= 0,
           "settings bank A has its bounded envelope length");
  _require(save_read_record(path_b, (u8 *)bank, SMOKE_SETTINGS_BANK_BYTES) >= 0,
           "settings bank B has its bounded envelope length");
  ((u8 *)bank)[SMOKE_SETTINGS_BANK_BYTES - 1] ^= 1;
  _require(save_write_record(path_b, (u8 *)bank, SMOKE_SETTINGS_BANK_BYTES) >= 0,
           "corrupt newest settings bank");
  _require((SaveLoad() >= 0) && (memcmp(&gSave, &first, sizeof(gSave)) == 0),
           "newest settings corruption falls back to older valid payload");
  gSave = second;
  _require(SavePersist() >= 0, "settings write succeeds after newest-bank corruption");
  _require((SaveLoad() >= 0) && (memcmp(&gSave, &second, sizeof(gSave)) == 0),
           "replacement settings generation reads back");
  _reject_invalid_selection(&second, SAVE_HISCORE_SLOTS, 2);
  _reject_invalid_selection(&second, 2, SAVE_DIFFICULTY_COUNT);
  _check_invalid_publication(&second);

  gSave = second;
  MenuRestoreSelection(1, 1);
  gGame.state = GS_DIFFICULTY;
  _require(DifficultyMenuEnter() >= 0, "open difficulty selection persistence fixture");
  DifficultyMenuUpdate();
  SaveSetDifficulty(2);
  _require(MenuChosenDifficulty() == 1, "menu selection remains on the prior row");
  _require(SavePersist() >= 0, "persist changed difficulty");
  _require((SaveLoad() >= 0) && (gSave.settings.difficulty == 2),
           "selected difficulty survives a settings readback");
  MenuRestoreSelection((int)SaveLastEpisode(), 2);
  DifficultyMenuExit();
  gGame.state = GS_EPISODE;
  _require(EpisodeMenuEnter() >= 0, "open episode selection persistence fixture");
  EpisodeMenuUpdate();
  SaveSetEpisode(2);
  _require(MenuChosenEpisode() == 1, "menu episode selection remains on the prior row");
  _require(SavePersist() >= 0, "persist changed episode");
  _require((SaveLoad() >= 0) && (gSave.settings.episode == 2),
           "selected episode survives a settings readback");
  EpisodeMenuExit();
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  expected = gSave;
  _require(SavePersist() >= 0, "persist normal menu episode and difficulty");
  MenuRestoreSelection(0, 0);
  _require((SaveLoad() >= 0) && (memcmp(&gSave, &expected, sizeof(gSave)) == 0),
           "selected episode and difficulty survive settings readback");
  MenuRestoreSelection((int)SaveLastEpisode(), (int)gSave.settings.difficulty);
  _require((MenuChosenEpisode() == 2) && (MenuChosenDifficulty() == 2),
           "boot selection restoration uses the persisted settings");
  gSave = original;
  MenuRestoreSelection((int)original.settings.episode,
                       (int)original.settings.difficulty);
  _require(SavePersist() >= 0, "restore original protected settings fixture");
}


static
void
_check_episode_records(void)
{
  SaveData previous = gSave;
  SaveData expected;
  int episode;
  int other;
  int score;

  for(episode = 0; episode < SAVE_HISCORE_SLOTS; episode++)
    {
      expected = gSave;
      score = (SaveHiScore(episode) + 1);
      _require(!SaveScoreQualifies(episode, (score - 1)),
               "episode record requires a strict improvement");
      _require(SaveScoreQualifies(episode, score), "each episode qualifies independently");
      SaveSubmitScore(episode, score, "EPISODE");
      for(other = 0; other < SAVE_HISCORE_SLOTS; other++)
        {
          if(other == episode)
            continue;
          _require(memcmp(&gSave.hiscores[other], &expected.hiscores[other],
                          sizeof(gSave.hiscores[other])) == 0,
                   "record replacement never sorts or shifts another episode");
        }

      _require((SaveHiScore(episode) == score) &&
               (strcmp(gSave.hiscores[episode].name, "EPISODE") == 0),
               "the selected episode alone receives the new score and seven-character name");
    }

  expected = gSave;
  _require(SavePersist() >= 0, "all fixed episode records persist");
  _require((SaveLoad() >= 0) && (memcmp(&gSave, &expected, sizeof(gSave)) == 0),
           "version3 roundtrip preserves every fixed episode row and user setting");
  _check_legacy_episode_settings();
  _check_settings_generations();
  gSave = previous;
  _require(SavePersist() >= 0, "restore record fixture baseline");
}



static
void
_check_qualification(void)
{
  static const int route[] = {0, 2, 4, 5, 6, 7, 44};
  int level;
  int cell;
  int exited;
  int frame;
  int previous_record = SaveHiScore(MenuChosenEpisode());

  player_begin_run();
  LevelResetRunScore();
  gGame.state = GS_LEVEL;
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  g_PAD_PENDING = 0;
  g_PAUSED = 0;
  _require(LevelEnter(0) >= 0, "qualifying campaign load");
  _reset_sim_clock();
  for(level = 0; level < (int)(sizeof(route) / sizeof(route[0])); level++)
    {
      _require(sLevelIndex == route[level], "decoded campaign advancement order");
      _collect_level();
      cell = _smoke_modifier_cell(27);
      if(cell >= 0)
        _smoke_touch_cell(cell, 27);
      else if(!_finish_campaign_guardian())
        return;
      _smoke_finish_native_completion();
      g_SMOKE_SCORE = LevelRunScore();
      kprintf("SMOKE campaign level=%d total=%d\n", route[level], g_SMOKE_SCORE);
      exited = 0;
      if((level + 1) < (int)(sizeof(route) / sizeof(route[0])))
        exited = _smoke_play_authored_end_scene(GS_LEVEL);
      if(gGame.state == GS_PLANET)
        {
          if(!exited)
            StateExitFor(GS_LEVEL);
          _confirm_planet_advance();
          _require(StateEnter() >= 0, "cross-world campaign level load");
          _require(LevelRunScore() == g_SMOKE_SCORE,
                   "planet handoff preserves accumulated campaign score");
        }
      else if((gGame.state == GS_LEVEL) && LevelLoadPending())
        {
          if(!exited)
            StateExitFor(GS_LEVEL);
          _require(StateEnter() >= 0, "native queued same-state campaign level load");
          _require(LevelRunScore() == g_SMOKE_SCORE,
                   "same-state owner replacement preserves the complete earned tally");
        }
    }

  _require(gGame.state == GS_ENDSCREEN, "winning run reaches its episode ending before records");
  StateExitFor(GS_LEVEL);
  _require(StateEnter() >= 0, "qualifying run opens its real ending");
  for(frame = 0; (frame < 240) && (gGame.state == GS_ENDSCREEN); frame++)
    {
      _sample_sim_time();
      gGame.padPressed = ((frame & 1) != 0) ? ControlX : 0;
      EndScreenUpdate();
      _present();
    }

  gGame.padPressed = 0;
  _require(gGame.state == ((g_SMOKE_SCORE > previous_record) ?
                          GS_NAMEENTRY : GS_HISCORES),
           "finished ending selects its own episode editor only for a strict improvement");
  StateExitFor(GS_ENDSCREEN);
  _require(StateEnter() >= 0, "earned episode record consumer loads");
  if(gGame.state == GS_HISCORES)
    {
      _draw_frames(GS_HISCORES);
      _require(SaveHiScore(MenuChosenEpisode()) == previous_record,
               "equal or lower replay total leaves the episode record unchanged");
      StateExitFor(GS_HISCORES);
      kprintf("SMOKE replay total=%d retained episode record=%d\n",
              g_SMOKE_SCORE, previous_record);
      return;
    }

  _draw_frames(GS_NAMEENTRY);
  gGame.padPressed = ControlA;
  NameEntryUpdate();
  gGame.padPressed = 0;

  _require(gGame.state == GS_HISCORES, "initials submission shows records without replaying ending");
  _require(SaveHiScore(MenuChosenEpisode()) == g_SMOKE_SCORE,
           "submitted real total replaces only its episode record");
  _require(SaveLoad() >= 0, "NVRAM readback succeeds");
  _require(SaveHiScore(MenuChosenEpisode()) == g_SMOKE_SCORE,
           "NVRAM retains the submitted episode total");
  kprintf("SMOKE qualifying total=%d persisted\n", g_SMOKE_SCORE);
  StateExitFor(GS_NAMEENTRY);
}


#ifdef JAZZ_SMOKE_CAMPAIGN_RGB6
#include "palette_smoke.inc"
#endif


#ifdef JAZZ_SMOKE_CAMPAIGN_RASTER


// HDB3 exposes119 genuine C6 glyphs plus the real opaque panel42 copy API.
static
void
_check_indexed_hud(void)
{
  static const u8 colors[4] = {31, 24, 17, 80};
  static const u16 source_words[][3] =
    {
      {0x0050, 0x2222, 0x0000},
      {0x0051, 0xFFFF, 0x1111},
      {0x0052, 0x0000, 0x2222},
      {0x0053, 0x0000, 0x3333},
      {0x00A4, 0x0000, 0x8888}
    };
  IndexedCelMember member;
  Bitmap *bitmap;
  const u16 *pixels;
  u32 id;
  u32 row;
  u32 index;
  u32 address;
  u32 tick;
  u32 column;
  int saw_nonblack = 0;

  gGame.state = GS_LEVEL;
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  _require(LevelEnter(0) >= 0, "indexed HUD uses actual loaded level palette and clone pool");
  bitmap = gGame.sc.sc_Bitmaps[gGame.sc.sc_curScreen];
  _require((g_NATIVE_NIBBLE.shadow != NULL) && (g_NATIVE_NIBBLE.high != NULL),
           "actual level entry owns both native full-index source planes");
  for(id = 0; id < (sizeof(source_words) / sizeof(source_words[0])); id++)
    _require((g_NATIVE_NIBBLE.shadow[source_words[id][0]] == source_words[id][1]) &&
             (g_NATIVE_NIBBLE.high[source_words[id][0]] == source_words[id][2]),
             "original1:3a68 physical source cells retain02/1f/20/30/80 full indices");
  for(address = 0x0A80; address < 0x0AD4; address++)
    _require((g_NATIVE_NIBBLE.shadow[address] == 0xFFFFU) &&
             (g_NATIVE_NIBBLE.high[address] == 0x1111U),
             "native terminal HUD row is full index31, not full index255 or RGB black");
  _require(HUD_NATIVE_MEMBER_COUNT == 120, "HDB3 retains every original source identity");
  for(id = 0; id < HUD_NATIVE_MEMBER_COUNT; id++)
    {
      if(id == HUD_NATIVE_PANEL_INDEX)
        _require(font_hud_member(&member, id) == IndexedCelStatus_ABSENT,
                 "real QPN3 panel source checked before LevelEnter has no dummy C6 member");
      else
        {
          _require(font_hud_member(&member, id) == IndexedCelStatus_OK,
                   "all119 original glyph IDs remain present, including transparent geometry");
          if(id < HUD_WEAPON_FIRST)
            _require((member.width == 8) && (member.height == 7),
                     "PANEL number symbols retain original eight-pixel pitch and seven rows");
          else if(id < HUD_PAUSE_INDEX)
            _require((member.width == 64) && (member.height == 26),
                     "PANEL weapon source retains all26 raw scroll rows");
          else if((id >= HUD_ENERGY_FIRST) && (id < HUD_NATIVE_PANEL_INDEX))
            _require((member.width == 1) && (member.height == 7),
                     "energy source is one indexed pixel wide, not a baked color overlay");
          else if((id >= HUD_NATIVE_CACHE_TEXT_FIRST) && (id < HUD_NATIVE_TALLY_FIRST))
            _require((member.width == 8) && (member.height == 8),
                     "all40 source cache symbols retain opaque eight-by-eight geometry");
          else
            _require(((member.width & 3U) == 0U) && (member.height != 0U),
                     "FONTS proportional source width retains original four-pixel units");
        }
    }

  memset(bitmap->bm_Buffer, 0x5A,
          ((u32)bitmap->bm_Width * (u32)bitmap->bm_Height * sizeof(u16)));
  pixels = (const u16 *)bitmap->bm_Buffer;
  for(id = 0; id < HUD_ENERGY_COUNT; id++)
    {
      index = ((id < 4U) ? colors[id] : (32U + id - 4U));
      _require(font_hud_member(&member, (HUD_ENERGY_FIRST + id)) == IndexedCelStatus_OK,
               "energy renderer borrows genuine full-index GDB3 source");
      LevelDrawIndexedMember(gGame.sc.sc_BitmapItems[gGame.sc.sc_curScreen],
                              &member, (s32)(id * 3U), 5, 0);
      for(row = 5; row < 12; row++)
        {
          address = (((((row / 2U) * (u32)bitmap->bm_Width) + (id * 3U)) * 2U) +
                      (row & 1U));
          _require(pixels[address] == LevelNativePaletteColor(index),
                   "all20 energy materials including opaque black select original full-index color");
        }
    }

  LevelBeginNativeTnt();
  for(tick = 0; tick < 16; tick++)
    {
      LevelStep();
      _require(EventNativeSteps() == 1U,
               "terminal HUD test advances one actual production PRE/WORLD palette tick");
      LevelDraw();
      if(LevelNativePaletteColor(31) != 0U)
        saw_nonblack = 1;
      for(column = 0; column < GAME_SCREEN_W; column++)
        {
          address = (((99U * (u32)bitmap->bm_Width) + column) * 2U) + 1U;
          _require(pixels[address] == LevelNativePaletteColor(31),
                   "every terminal row199 pixel follows live OUTPUT index31 during actual TNT ticks");
        }
    }

  _require(saw_nonblack, "TNT terminal-row comparison includes genuine nonblack palette31 output");
  LevelExit();
  kprintf("SMOKE HDB3 all120 identities/20 energy rasters/full-index seed/live TNT terminal row PASS\n");
}
#endif
#endif

#ifdef JAZZ_SMOKE_MECHANICS_MOTION_PLAYER
#include "death_smoke.inc"
#endif



int
main(int argc_, char **argv_)
{
  int i;
  int loaded_score;

  (void)argc_;
  (void)argv_;
  memset(&gGame, 0, sizeof(gGame));
  _require(InitControlPad(1) >= 0, "controller init");
  _require(_create_game_display() >= 0, "display init");
  gGame.sc.sc_curScreen = 1;
  sVblIOReq = CreateVBLIOReq();
  _require(sVblIOReq >= 0, "VBL request init");
  _init_sim_time();
  GameReserveScreen();
  LevelReserveAssets();
  EventReserveSprites();
  FontInit();
  _require(SfxInit() >= 0, "sound init");
  _require(MusicInit() >= 0, "music init");
  SaveLoad();
  loaded_score = SaveHiScore(0);
  kprintf("SMOKE boot loaded-score=%d\n", loaded_score);
  _report_boot_snapshot();
  MenuRestoreSelection(0, 1);
#ifdef JAZZ_SMOKE_MECHANICS_SYSTEM
  _check_timing();
  MusicStop();
#elif defined(JAZZ_SMOKE_MECHANICS_COMBAT)
  _check_weapon_abilities();
  _check_hostiles_guardians();
  MusicStop();
#elif defined(JAZZ_SMOKE_MECHANICS_MOTION_PLAYER)
  _check_native_motion();
  _check_death_precedence();
  MusicStop();
#elif defined(JAZZ_SMOKE_MECHANICS_MOTION_ACTORS)
  _check_native_bridges();
  _check_native_actor_vectors();
  MusicStop();

#elif defined(JAZZ_SMOKE_CAMPAIGN_ATTRACT)
  _check_bonus_demo();
  _check_level_demo();
  MusicStop();
#elif defined(JAZZ_SMOKE_CAMPAIGN_PRELUDE)
  _check_bonus_demo();
  _check_distant_pickup(0, 247, 9);
  MenuRestoreSelection(0, 2);
  _check_distant_pickup(19, 111, 62);
  MenuRestoreSelection(0, 1);
  _check_bonus_palettes();
#elif defined(JAZZ_SMOKE_CAMPAIGN_RASTER)
  _check_indexed_hud();
  _check_opaque_backdrop();
  _check_collision_bounds();
#elif defined(JAZZ_SMOKE_CAMPAIGN_REWARDS)
  _check_diamond();
  _check_standalone();
  MusicStop();
#elif defined(JAZZ_SMOKE_CAMPAIGN_STORAGE)
  _check_snapshot_restart();
  _check_episode_records();
  MusicStop();
#elif defined(JAZZ_SMOKE_CAMPAIGN_RGB6)
  _check_deferred_palettes();
  MusicStop();
#else
  _check_qualification();
  gGame.state = GS_HISCORES;
  _require(StateEnter() >= 0, "high-score display load");
  _draw_frames(GS_HISCORES);
#endif
  for(i = 0; i < 3; i++)
    {
#ifdef JAZZ_SMOKE_MECHANICS_SYSTEM
      kprintf("JAZZ SMOKE PASS: clock, pause and native timing\n");
#elif defined(JAZZ_SMOKE_MECHANICS_COMBAT)
      kprintf("JAZZ SMOKE PASS: weapons, hostiles and guardians\n");
#elif defined(JAZZ_SMOKE_MECHANICS_MOTION_PLAYER)
      kprintf("JAZZ SMOKE PASS: native player motion and death precedence\n");
#elif defined(JAZZ_SMOKE_MECHANICS_MOTION_ACTORS)
      kprintf("JAZZ SMOKE PASS: native bridges and actor vectors\n");
#elif defined(JAZZ_SMOKE_CAMPAIGN_ATTRACT)
      kprintf("JAZZ SMOKE PASS: all four authored attract demonstrations\n");
#elif defined(JAZZ_SMOKE_CAMPAIGN_PRELUDE)
      kprintf("JAZZ SMOKE PASS: authored residency and bonus palettes\n");
#elif defined(JAZZ_SMOKE_CAMPAIGN_RGB6)
      kprintf("JAZZ SMOKE PASS: deferred RGB6 palette admission and fades\n");
#elif defined(JAZZ_SMOKE_CAMPAIGN_RASTER)
      kprintf("JAZZ SMOKE PASS: indexed HUD, backdrop and collision bounds\n");
#elif defined(JAZZ_SMOKE_CAMPAIGN_REWARDS)
      kprintf("JAZZ SMOKE PASS: campaign and standalone Bonus rewards\n");
#elif defined(JAZZ_SMOKE_CAMPAIGN_STORAGE)
      kprintf("JAZZ SMOKE PASS: campaign checkpoint restart and fixed episode records\n");
#else
      kprintf("JAZZ SMOKE PASS: transitions, rewards, all pickups, legitimate scoring and NVRAM\n");
#endif
      WaitVBL(sVblIOReq, 1);
    }

  for(;;)
    WaitVBL(sVblIOReq, 60);
}
