// Real-asset hostile proof; fixture branches are separate translation units.
// Allowance fixtures vary only metadata, then use production constructors/ticks.
// Campaign retains real projectile geometry and guardian observations.
#if defined(JAZZ_SMOKE_BOSS_FIXTURE) || defined(JAZZ_SMOKE_BULLET_FIXTURE)
#include "boss.h"
#include "bullets.h"
#include "level.h"
#include "player.h"
#endif

typedef struct HgActor
{
  s32 x;
  s32 y;
  s32 left;
  s32 top;
  s32 width;
  s32 height;
  s32 home_x;
  s32 home_y;
  u32 cell;
  u32 type;
  u32 movement;
  s32 facing;
  u32 points;
  u32 health;
  u32 hits;
  u32 strength;
  u32 active;
  u32 started;
  u32 child;
  u32 dying;
  u32 phase;
  u32 alternate;
  s32 death;
  u32 bullet_period;
  u32 quota;
  u32 fire_counter;
} HgActor;

typedef struct HgShot
{
  s32 x;
  s32 y;
  s32 dx;
  s32 dy;
  int active;
  int definition;
  int hostile;
  u32 sprite;
} HgShot;

typedef struct
{
  const u8 *definition;
  u32 generation;
  u32 cell;
  u32 native_cell;
  u32 slot;
  int index;
} HgGuardianIdentity;

int hg_boss_read(int index_, HgActor *actor_);
const u8 *hg_boss_identity(int index_, u32 *native_slot_);
int hg_boss_capacity(void);
int hg_shot_read(int index_, HgShot *shot_);
int hg_boss_check_allowance(int index_, u32 allowance_);
int hg_boss_check_child_allowance(int index_, u32 allowance_);
int hg_bullet_read(int index_, HgShot *shot_);
int hg_effect_count(void);
int hg_effect_frame(u32 animation_, s32 x_, s32 y_, u32 *frame_);
int hg_projectile_rect(ProjectileRect *out_, s32 xq_, s32 y_);
int hg_pending_tile_count(u32 tile_, s32 home_x_, s32 home_y_);

#if defined(JAZZ_SMOKE_BOSS_FIXTURE)
#include "boss.c"

#ifndef JAZZ_SMOKE_CAMPAIGN
int
hg_boss_capacity(void)
{
  return (int)GUARDIAN_LIMIT;
}


int
hg_effect_count(void)
{
  int count = 0;
  u32 i;

  for(i = 0; i < 24U; i++)
    count += (g_EFFECTS[i]._active != 0U);
  return count;
}


int
hg_effect_frame(u32 animation_, s32 x_, s32 y_, u32 *frame_)
{
  u32 i;

  for(i = 0; i < 16U; i++)
    {
      if(g_EFFECTS[i]._active && (g_EFFECTS[i]._animation == animation_) &&
         (g_EFFECTS[i]._x == x_) && (g_EFFECTS[i]._y == y_))
        {
          *frame_ = g_EFFECTS[i]._frame;
          return 1;
        }
    }

  return 0;
}
#endif


int
hg_boss_read(int index_, HgActor *actor_)
{
  const Guardian *guardian;
  Rect contact;

  if((index_ < 0) || ((u32)index_ >= GUARDIAN_LIMIT) || (actor_ == NULL))
    return 0;
  guardian = &g_GUARDIANS[index_];
  if(guardian->_definition == NULL)
    return 0;
  memset(actor_, 0, sizeof(*actor_));
  actor_->x = guardian->_x;
  actor_->y = guardian->_y;
  // Shots test the plain facing pose, which can differ from the drawn one.
  if(EventNativeFrameRect((u16)_contact_animation(guardian),
                          (u8)_contact_frame(guardian), &contact))
    {
      actor_->left = (guardian->_x + (contact.rect_XLeft * 4));
      actor_->top = (guardian->_y + contact.rect_YTop);
      actor_->width = ((contact.rect_XRight - contact.rect_XLeft) * 4);
      actor_->height = (contact.rect_YBottom - contact.rect_YTop);
    }
  actor_->home_x = guardian->_child ? guardian->_home_x :
                   ((s32)(guardian->_cell % gLevel.lw) * TILE_SIZE);
  actor_->home_y = guardian->_child ? guardian->_home_y :
                   ((s32)(guardian->_cell / gLevel.lw) * TILE_SIZE);
  actor_->cell = guardian->_cell;
  actor_->type = guardian->_definition[22];
  actor_->movement = guardian->_definition[0];
  actor_->facing = guardian->_facing;
  actor_->points = guardian->_definition[2];
  actor_->health = (guardian->_strength - guardian->_hits);
  actor_->hits = guardian->_hits;
  actor_->strength = guardian->_strength;
  actor_->active = guardian->_active;
  actor_->started = guardian->_bound;
  actor_->child = guardian->_child;
  actor_->dying = guardian->_dying;
  actor_->phase = guardian->_phase;
  actor_->alternate = guardian->_alternate;
  actor_->death = g_GUARDIAN_DEATH_COUNT;
  actor_->bullet_period = guardian->_definition[4];
  actor_->quota = guardian->_quota;
  actor_->fire_counter = guardian->_fire_counter;
  return 1;
}


const u8 *
hg_boss_identity(int index_, u32 *native_slot_)
{
  const Guardian *guardian;

  if((index_ < 0) || ((u32)index_ >= GUARDIAN_LIMIT) ||
     (native_slot_ == NULL))
    return NULL;
  guardian = &g_GUARDIANS[index_];
  *native_slot_ = guardian->_native_slot;
  return guardian->_definition;
}


#ifndef JAZZ_SMOKE_CAMPAIGN
// FILE0001 8:4420 increments the byte clock; 8:443f gates at period,
// and 8:446d decrements allowance on every eligible call, not each shot.
static
int
_hg_allowance_cadence(Guardian *guardian_, u32 allowance_)
{
  enum
    {
      ALLOWANCE_ELIGIBLE_CALLS = 512,
      ALLOWANCE_OUTER_LIMIT = (ALLOWANCE_ELIGIBLE_CALLS * 256)
    };
  u32 start = g_TICK;
  u32 eligible = 0;
  u32 exhausted_ticks = 0;
  u32 step;

  for(step = 0; step < ALLOWANCE_OUTER_LIMIT; step++)
    {
      u32 tick = g_TICK;
      u32 before = guardian_->_quota;
      u32 counter = ((guardian_->_fire_counter + 1U) & 255U);
      u32 expected = before;

      EventUpdate(-10000, -10000);
      BulletsUpdate();
      // Guardian clocks publish at END, after the native WORLD consumers.
      LevelEndNativeTick();
      if((EventNativeSteps() != 1U) || (g_TICK != ((tick + 1U) & 65535U)))
        return 0;

      if((counter >= guardian_->_definition[4]) &&
         ((allowance_ == 0U) || (before != 0U)))
        {
          if((eligible == 0U) && (((g_TICK - start) & 65535U) != guardian_->_definition[4]))
            return 0;
          expected = ((before - 1U) & 255U);
          eligible++;
        }

      if(guardian_->_quota != expected)
        return 0;
      if((allowance_ != 0U) && (before == 0U))
        exhausted_ticks++;
      if((allowance_ == 0U) && (eligible >= ALLOWANCE_ELIGIBLE_CALLS))
        return 1;
      if((allowance_ != 0U) && (exhausted_ticks >= ALLOWANCE_ELIGIBLE_CALLS))
        return (eligible == allowance_);
    }

  return 0;
}


int
hg_boss_check_allowance(int index_, u32 allowance_)
{
  Guardian *guardian;
  u8 *definition;
  u32 saved;
  int result;

  if((index_ < 0) || ((u32)index_ >= GUARDIAN_LIMIT) || (allowance_ > 255U))
    return 0;
  guardian = &g_GUARDIANS[index_];
  definition = (u8 *)guardian->_definition;
  if((definition == NULL) || !guardian->_bound || guardian->_child ||
     (definition[0] != 0U) || (definition[4] == 0U))
    return 0;
  saved = definition[GUARDIAN_ALLOWANCE_OFFSET];
  if((allowance_ == 0U) && (saved != 0U))
    return 0;
  definition[GUARDIAN_ALLOWANCE_OFFSET] = (u8)allowance_;
  _admit_guardian(guardian, guardian->_native_slot);
  BossSetCamera(guardian->_home_x, guardian->_home_y);
  result = ((guardian->_quota == allowance_) &&
            _hg_allowance_cadence(guardian, allowance_));
  definition[GUARDIAN_ALLOWANCE_OFFSET] = (u8)saved;
  return result;
}


int
hg_boss_check_child_allowance(int index_, u32 allowance_)
{
  u8 *definition;
  u32 saved;
  u8 occupied[GUARDIAN_LIMIT];
  u32 slot = GUARDIAN_LIMIT;
  u32 i;
  int result;

  if((index_ < 0) || ((u32)index_ >= GUARDIAN_LIMIT) || (allowance_ > 255U) ||
     !g_GUARDIANS[index_]._bound || (g_GUARDIANS[index_]._definition == NULL))
    return 0;
  definition = (u8 *)_definition(116U);
  if((definition == NULL) || (definition[4] != 0U))
    return 0;
  saved = definition[GUARDIAN_ALLOWANCE_OFFSET];
  if((allowance_ == 0U) && (saved != 0U))
    return 0;
  definition[GUARDIAN_ALLOWANCE_OFFSET] = (u8)allowance_;
  for(i = 0; i < GUARDIAN_LIMIT; ++i)
    occupied[i] = (g_GUARDIANS[i]._bound && g_GUARDIANS[i]._active);
  _spawn_children(&g_GUARDIANS[index_], 1U, 0, 0, 116U, 0);
  for(i = 0; i < GUARDIAN_LIMIT; ++i)
    {
      if(!occupied[i] && g_GUARDIANS[i]._bound && g_GUARDIANS[i]._active &&
         g_GUARDIANS[i]._child && (g_GUARDIANS[i]._definition == definition) &&
         (g_GUARDIANS[i]._parent == (u32)index_))
        {
          slot = i;
          break;
        }
    }
  EventUpdate(-10000, -10000);
  BulletsUpdate();
  if(EventNativeSteps() != 0U)
    LevelEndNativeTick();
  EventUpdate(-10000, -10000);
  BulletsUpdate();
  if(EventNativeSteps() != 0U)
    LevelEndNativeTick();
  result = ((slot < GUARDIAN_LIMIT) &&
            g_GUARDIANS[slot]._child &&
            (g_GUARDIANS[slot]._definition == definition) &&
            (g_GUARDIANS[slot]._quota == allowance_));
  definition[GUARDIAN_ALLOWANCE_OFFSET] = (u8)saved;
  return result;
}
#endif



#elif defined(JAZZ_SMOKE_BULLET_FIXTURE)
#include "bullets.c"

int
hg_projectile_rect(ProjectileRect *out_, s32 xq_, s32 y_)
{
  const u8 *record = _definition(0U);
  u16 sprite;

  if((out_ == NULL) || (record == NULL))
    return 0;
  sprite = record[1];
  out_->x = xq_;
  out_->y = y_;
  out_->width = (u16)_width(sprite);
  out_->height = (u16)EventSpriteHeight(sprite);
  out_->sprite = sprite;
  out_->impact_width = (u16)_width(0);
  out_->dx = (s8)record[5];
  return 1;
}


int
hg_pending_tile_count(u32 tile_, s32 home_x_, s32 home_y_)
{
  u32 i;
  int count = 0;

  if(g_BULLET_PENDING_DRAW_COUNT != g_BULLET_DRAW_COUNT)
    return -1;
  for(i = 0; i < g_BULLET_PENDING_DRAW_COUNT; ++i)
    {
      if((g_BULLET_DRAW[i].kind == BULLET_DRAW_TILE) &&
         (g_BULLET_DRAW[i].sprite == tile_) &&
         (g_BULLET_DRAW[i].x == (u16)(home_x_ / 4)) &&
         (g_BULLET_DRAW[i].y == (u16)home_y_))
        ++count;
    }
  return count;
}

#ifndef JAZZ_SMOKE_CAMPAIGN
#include "weapon_smoke.inc"

static
void
_hg_read_bullet(const Bullet *bullet_, HgShot *shot_)
{
  shot_->x = ((s16)bullet_->x * BULLET_QUARTER_PIXELS);
  shot_->y = (s16)bullet_->y;
  shot_->dx = (bullet_->dx * BULLET_QUARTER_PIXELS);
  shot_->dy = bullet_->dy;
  shot_->active = (bullet_->sprite != 0);
  shot_->definition = (bullet_->record == NULL) ? -1 :
                      (int)((bullet_->record - g_DEFINITIONS) /
                            BULLET_RECORD_BYTES);
  shot_->hostile = ((bullet_->kind & BULLET_FRIENDLY) == 0);
  shot_->sprite = bullet_->sprite;
}


int
hg_shot_read(int index_, HgShot *shot_)
{
  if((index_ < 0) || (index_ >= MAX_BULLETS) || (shot_ == NULL))
    return 0;
  _hg_read_bullet(&g_BULLETS[index_], shot_);
  return 1;
}


int
hg_bullet_read(int index_, HgShot *shot_)
{
  if((index_ < 0) || (index_ >= MAX_BULLETS) || (shot_ == NULL))
    return 0;
  _hg_read_bullet(&g_BULLETS[index_], shot_);
  return 1;
}
#endif

#else

// Ordinary observations read the actual shared slot, never a parallel owner.
static
int
hg_native_read(int index_, HgActor *actor_)
{
  NativeActor native;
  Rect bounds;
  u16 animation;

  if((index_ < 0) || (actor_ == NULL) ||
     !EventReadNative((u32)index_, &native))
    return 0;
  animation = native.record[((s8)native.record[8] < 0) ? 5 : 6];
  if(!EventNativeFrameRect(animation, native.record[7], &bounds))
    return 0;
  memset(actor_, 0, sizeof(*actor_));
  actor_->x = ((s32)native.x * 4);
  actor_->y = native.y;
  actor_->left = (((s32)native.x + bounds.rect_XLeft) * 4);
  actor_->top = ((s32)native.y + bounds.rect_YTop);
  actor_->width = ((bounds.rect_XRight - bounds.rect_XLeft) * 4);
  actor_->height = (bounds.rect_YBottom - bounds.rect_YTop);
  actor_->home_x = ((s32)native.cell_x * TILE_SIZE);
  actor_->home_y = ((s32)native.cell_y * TILE_SIZE);
  actor_->cell = (((u32)native.cell_y * gLevel.lw) + native.cell_x);
  actor_->type = g_EVENT_TEMPLATE_TYPE[index_];
  actor_->movement = native.record[4];
  actor_->points = native.record[11];
  actor_->health = native.record[9];
  actor_->strength = sTypes[actor_->type].strength;
  actor_->active = 1;
  actor_->started = 1;
  actor_->phase = native.record[27];
  actor_->bullet_period = native.record[13];
  return 1;
}


static
int
_hg_projectile_hit(s32 x_, s32 y_, ProjectileHit *hit_)
{
  ProjectileRect rectangle;

  rectangle.x = (x_ / 4);
  rectangle.y = y_;
  rectangle.width = 1;
  rectangle.height = 1;
  rectangle.sprite = 254;
  rectangle.impact_width = 0;
  rectangle.dx = 0;
  return EventProjectileHit(&rectangle, 1, hit_);
}

enum
{
  HgLimit_WALKER_LEVEL = 34,
  HgLimit_WALKER_COUNT = 183,
  HgLimit_SHOOTER_LEVEL = 11,
  HgLimit_BLOCK_LEVEL = 19,
  HgLimit_BLOCK_CACHE_LEVEL = 29,
  HgLimit_FALLING_LEVEL_FIRST = 23,
  HgLimit_FALLING_LEVEL_LAST = 24,
  HgLimit_FALLING_TYPE_FIRST = 28,
  HgLimit_FALLING_TYPE_LAST = 31,
  HgLimit_FALLING_COUNT_FIRST = 24,
  HgLimit_FALLING_COUNT_LAST = 13,
  HgLimit_FALLING_DELAY = 60,
  HgLimit_FALLING_SPEED = 6,
  HgLimit_CONTACT_LEVEL = 4,
  HgLimit_CONTACT_LEFT_COLUMN = 126,
  HgLimit_CONTACT_ROW = 9,
  HgLimit_CONTACT_LEFT_TYPE = 27,
  HgLimit_CONTACT_RIGHT_TYPE = 28,
  HgLimit_CONTACT_SOUND = 29,
  HgLimit_CONTACT_SAMPLE_X_PX = 4,
  HgLimit_CONTACT_SAMPLE_Y_PX = 13,
  HgLimit_CONTACT_REPEAT_TICKS = 32,
  HgLimit_SHOOT_WAIT_STEPS = 1200,
  HgLimit_DEATH_WAIT_STEPS = 700,
  HgLimit_ACTIVE_VIEW_INTERVAL = 100,
  HgLimit_ACTIVE_VIEW_STEPS = 6,
  HgLimit_SCORE_SCALE = 10,
  HgLimit_SAFE_OFFSET_X_PX = 96,
  HgLimit_SAFE_OFFSET_Y_PX = 80,
  HgLimit_PLACEMENT_SETTLE_STEPS = 24,
  HgLimit_PLAYER_BOX_HALF_PX = 14,
  HgLimit_IMPACT_WAIT_STEPS = 63,
  HgLimit_SHOT_PATH_PX = 256,
  HgLimit_SHOT_DEFINITION = 4,
  HgLimit_STATIONARY_SPRITE = 50,
  HgLimit_PERSIST_NATIVE_TICKS = 64,
  HgLimit_HOSTILE_LEFT_QUARTERS = 20,
  HgLimit_HOSTILE_RIGHT_QUARTERS = 99,
  HgLimit_HOSTILE_ABOVE_PIXELS = 60,
  HgLimit_HOSTILE_BELOW_PIXELS = 227
};


#ifdef JAZZ_SMOKE_MECHANICS
static
void
_hg_present(void)
{
  LevelDraw();
  _present();
}
#endif


// Diagnostic relocation starts a fresh native camera track, then lets it settle.
static
void
_hg_place(s32 x_, s32 y_)
{
  int step;

  player_relocate(x_, y_);
  gGame.padButtons = 0;
  _level_reset_camera();
  for(step = 0; step < HgLimit_PLACEMENT_SETTLE_STEPS; step++)
    LevelStep();
}


#ifdef JAZZ_SMOKE_MECHANICS
static
void
_hg_open(int level_)
{
  MenuRestoreSelection(MenuChosenEpisode(), 0);
  player_begin_run();
  gGame.state = GS_LEVEL;
  gGame.padButtons = 0;
  _require(LevelEnter(level_) >= 0, "hostile real scene assets");
}


static
int
_hg_live_shot(HgShot *shot_)
{
  int i;

  for(i = 0; i < MAX_BULLETS; i++)
    {
      _require(hg_shot_read(i, shot_), "hostile shot snapshot");
      if(shot_->active && shot_->hostile)
        return 1;
    }

  return 0;
}


// Original9:1fd5..219f retires raw0 only for camera, player or terrain contact.
// A stationary shot has no age cutoff; test those real survival preconditions.
static
void
_hg_require_stationary_survival(const HgShot *shot_)
{
  IndexedCelMember member;
  s32 camera_x;
  s32 camera_y;
  s32 x = (shot_->x / EVENT_QUARTER_PIXELS);

  LevelCameraPosition(&camera_x, &camera_y);
  camera_x /= EVENT_QUARTER_PIXELS;
  _require((shot_->definition == HgLimit_SHOT_DEFINITION) && shot_->hostile &&
           (shot_->dx == 0) && (shot_->dy == 0),
           "persistence retains the actual stationary hostile BULT4 path");
  _require((shot_->y >= 0) &&
           ((shot_->y + HgLimit_HOSTILE_ABOVE_PIXELS) >= camera_y) &&
           (shot_->y <= (camera_y + HgLimit_HOSTILE_BELOW_PIXELS)) &&
           ((x + HgLimit_HOSTILE_LEFT_QUARTERS) >= camera_x) &&
           (x <= (camera_x + HgLimit_HOSTILE_RIGHT_QUARTERS)),
           "stationary persistence target remains inside the actual Source hostile camera bounds");
  _require(EventSpriteMember(HgLimit_STATIONARY_SPRITE, &member) == IndexedCelStatus_OK,
           "stationary original BULT4 sprite supplies its real collision extent");
  _require(!EventNativePlayerOverlap(x,
                                    shot_->y,
                                    (member.width / EVENT_QUARTER_PIXELS),
                                    EventSpriteHeight(HgLimit_STATIONARY_SPRITE)) &&
           native_mask_passable((u16)x, (u16)shot_->y),
           "stationary persistence target has neither player contact nor Source zero-velocity terrain contact");
}


static
void
_hg_check_projectile_persistence(void)
{
  HgShot before;
  HgShot after;
  s32 camera_x;
  s32 camera_y;
  s32 x;
  s32 y;
  int ticks = 0;
  int step;

  _wa_open(Wa_NATIVE_RAW1_LEVEL);
  _wa_prepare_stationary();
  // The clear pocket is distant from spawn. Reuse real camera follow/admission
  // before constructing the shot, rather than falsely treating native culling
  // of an off-camera relocation as a projectile age limit.
  _hg_place(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  BulletsShutdown();
  x = FIXTOI(sPlayer.x);
  y = (FIXTOI(sPlayer.y) + 24);
  _require(bullets_spawn_enemy(4U, x, y, 1) == 1,
           "actual LEVEL2.000 BULT4 is a stationary raw0 shot");
  _require(hg_shot_read(0, &before) && before.active &&
           (before.dx == 0) && (before.dy == 0), "stationary original shot admitted");
  _hg_require_stationary_survival(&before);
  for(step = 0; (ticks < HgLimit_PERSIST_NATIVE_TICKS) &&
       (step < HgLimit_PERSIST_NATIVE_TICKS); step++)
    {
      _wa_input(0);
      _require(EventNativeSteps() == 1U, "each persistence call admits one full native frame");
      ticks += (int)EventNativeSteps();
      _require(hg_shot_read(0, &after) && after.active &&
               (after.x == before.x) && (after.y == before.y),
               "original raw0 occupancy persists beyond invented63-step lifetime");
      _hg_require_stationary_survival(&after);
    }

  _require(ticks == HgLimit_PERSIST_NATIVE_TICKS, "persistence observes all64 actual native ticks");
  BulletsShutdown();
  LevelCameraPosition(&camera_x, &camera_y);
  _require(bullets_spawn_enemy(4U, ((camera_x / 4) + 100) * 4, y, 1) == 1,
           "same original constructor admits an outside-camera shot before traversal");
  _wa_input(0);
  _require((EventNativeSteps() == 1U) && hg_shot_read(0, &after) && !after.active &&
           (hg_effect_count() == 0),
           "native camera culling retires occupancy without an impact effect");
  LevelExit();
}


// Stationary physics alone does not admit an off-camera projectile.
static
void
_hg_prepare_projectile_contact(void)
{
  u32 generation = LevelGeneration();

  _require((gGame.state == GS_LEVEL) && (LevelCurrentIndex() == HgLimit_SHOOTER_LEVEL) &&
           (gLevel.blob != NULL) && g_NATIVE_HISTORY_BOUND &&
           !GameIsPaused() && !LevelLoadPending(),
           "hostile contact starts in the actual loaded native WORLD owner");
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  _wa_prepare_stationary();
  _hg_place(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  _require((gGame.state == GS_LEVEL) && (LevelGeneration() == generation) &&
           (g_NATIVE_LAST_PAINT_TICK == EventNativeTick()) &&
           _wa_is_clear(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y)),
           "hostile contact retains its clear pocket after real camera follow and complete paint");
}


static
void
_hg_require_hostile_geometry(const HgShot *shot_, int overlaps_)
{
  IndexedCelMember member;
  s32 camera_x;
  s32 camera_y;
  s32 x;
  u32 width;
  u32 height;

  assert((shot_ != NULL) && ((overlaps_ == 0) || (overlaps_ == 1)));
  _require(shot_->active && shot_->hostile &&
           (EventSpriteMember((u16)shot_->sprite, &member) == IndexedCelStatus_OK),
           "hostile query retains its actual admitted BULT sprite");
  width = (member.width / EVENT_QUARTER_PIXELS);
  height = EventSpriteHeight((u16)shot_->sprite);
  x = (shot_->x / EVENT_QUARTER_PIXELS);
  LevelCameraPosition(&camera_x, &camera_y);
  _require((shot_->y >= 0) &&
           ((shot_->y + HgLimit_HOSTILE_ABOVE_PIXELS) >= camera_y) &&
           (shot_->y <= (camera_y + HgLimit_HOSTILE_BELOW_PIXELS)) &&
           ((x + HgLimit_HOSTILE_LEFT_QUARTERS) >= (camera_x / EVENT_QUARTER_PIXELS)) &&
           (x <= ((camera_x / EVENT_QUARTER_PIXELS) + HgLimit_HOSTILE_RIGHT_QUARTERS)),
           "stored hostile origin passes actual Source culling before player lookup");
  _require((shot_->x >= camera_x) &&
           ((shot_->x + member.width) <= (camera_x + GAME_SCREEN_W)) &&
           (shot_->y >= camera_y) &&
           ((shot_->y + height) <= (camera_y + GAME_VIEW_H)),
           "actual projectile art and SHGT height lie within the native visible viewport");
  _require((shot_->dx > 0) && (shot_->dy == 0) &&
           native_mask_passable((u16)(x + width), (u16)shot_->y),
           "real rightward hostile terrain corner is clear without replacing its mask");
  _require(EventNativePlayerOverlap(x, shot_->y, width, height) == overlaps_,
           "actual stored-origin sprite rectangle has the required current player-chain overlap");
  if(overlaps_)
    _require(!PlayerIsDying() && !player_is_restoring() &&
             !g_HURT_THIS_FRAME && !g_HURT_STUN && (sInvuln == 0) &&
             !player_is_invincible() && !player_has_bird() &&
             (player_shield_hits() == 0) && !level_is_fading(),
             "real contact reaches an unprotected player before the native damage consumer");
}


static
void
_hg_seed_player_contact(void)
{
  Rect bounds;
  u16 animation;
  u8 frame;
  s32 x;
  s32 y;

  _require(player_native_current_pose(&animation, &frame, &x, &y) &&
           EventNativeFrameRect(animation, frame, &bounds) &&
           ((bounds.rect_XRight - bounds.rect_XLeft) > 1) &&
           (bounds.rect_YBottom > bounds.rect_YTop),
           "hostile contact selects the current original player artwork, not a body approximation");
  x += (bounds.rect_XLeft + ((bounds.rect_XRight - bounds.rect_XLeft) / 2));
  y += (bounds.rect_YTop + ((bounds.rect_YBottom - bounds.rect_YTop) / 2));
  _require(bullets_spawn_enemy(HgLimit_SHOT_DEFINITION,
                               (x * EVENT_QUARTER_PIXELS),
                               y,
                               1) == 1,
           "actual BULT4 constructor admits one contact shot at the Source pose");
}


static
void
_hg_check_projectile_query_order(void)
{
  HgShot before;
  HgShot after;
  IndexedCelMember member;
  s32 effect_x = 0;
  s32 effect_y = 0;
  u32 frame;
  u32 expected = 0;
  u32 length = (u32)EventAnimLength(9);
  int energy = player_energy();
  int ticks = 0;
  int step;
  int gate;

  _require(wa_projectile_fixture_query_seed(), "real player chain supplies a DX2 boundary");
  for(step = 0; (ticks < 2) && (step < 8); step++)
    {
      EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
      _require(EventNativeSteps() == 1U, "each query call admits one complete native tick");
      _require(hg_shot_read(0, &before) && before.active, "query-order pre-motion shot");
      _hg_require_hostile_geometry(&before, ticks);
      _require(wa_projectile_fixture_query_tick(ticks, 0U),
               "current-origin query precedes full motion and preserves consumed draw snapshot");
      if(ticks == 0)
        _require(player_energy() == energy, "future-only rectangle cannot damage on first tick");
      else
        {
          _require(player_energy() == (energy - player_hit_points()),
                   "next tick stored-origin overlap inflicts one actual damage chunk");
          _require(EventSpriteMember(51, &member) == IndexedCelStatus_OK,
                   "actual forward DEF1 sprite");
          effect_x = (before.x + (((member.width / 4) / 2) * 4));
          effect_y = (before.y + (s32)(EventSpriteHeight(51) / 2U));
          _require(hg_effect_frame(9U, effect_x, effect_y, &frame) && (frame == 0U),
                   "impact owns an independent frame0 at current raw sprite center");
          _require(wa_projectile_fixture_reuse() && hg_shot_read(0, &after) && after.active &&
                   hg_effect_frame(9U, effect_x, effect_y, &frame),
                   "consumed projectile slot is immediately reusable without moving its effect");
        }

      gate = EventNativeAccelerationGate();
      LevelEndNativeTick();
      if(ticks == 1)
        expected = (u32)(gate != 0);
      ++ticks;
    }

  _require(ticks == 2, "query-order discriminator executes both complete native ticks");
  for(step = 0; (expected < length) && (step < 64); step++)
    {
      _require(hg_effect_frame(9U, effect_x, effect_y, &frame) && (frame == expected),
               "independent impact raw frame follows e200, not five-step shot finish");
      EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
      BulletsUpdate();
      if(EventNativeSteps() != 0U)
        {
          expected += (u32)(EventNativeAccelerationGate() != 0);
          LevelEndNativeTick();
        }
    }

  _require((expected == length) && !hg_effect_frame(9U, effect_x, effect_y, &frame),
           "independent impact retires at its actual raw animation length");
}


static
void
_hg_check_production_shots(void)
{
  HgShot shot;
  int energy;
  u32 tick;
  int step;

  _hg_check_projectile_persistence();
  _hg_open(HgLimit_SHOOTER_LEVEL);
  _hg_prepare_projectile_contact();
  BulletsShutdown();
  _require(player_hit_points() == 8, "original hostile damage chunk is exactly8");
  energy = player_energy();
  _hg_seed_player_contact();
  tick = EventNativeTick();
  // Observe the actual POST-camera origin/pose before9:1442, without skipping PRE or WORLD.
  PlayerUpdate(&sPlayer, &gLevel, 0);
  EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  _require((EventNativeSteps() == 1U) &&
           (EventNativeTick() == (u16)(tick + 1U)) && (player_energy() == energy) &&
           hg_shot_read(0, &shot),
           "real PRE and actor pass precede the isolated hostile projectile wound");
  _hg_require_hostile_geometry(&shot, 1);
  BulletsUpdate();
  LevelEndNativeTick();
  for(step = 1; step < 3; step++)
    _wa_input(0);

  _require(player_energy() == (energy - player_hit_points()),
           "production hostile path inflicts exactly one native damage chunk");
  _require(hg_shot_read(0, &shot) && !shot.active && (hg_effect_count() > 0),
           "production hostile hit consumes shot and starts impact animation");
  _wa_wait(HgLimit_IMPACT_WAIT_STEPS);
  _require(hg_shot_read(0, &shot) && !shot.active && (hg_effect_count() == 0),
           "production hostile impact animation retires");
  LevelExit();
  _hg_open(HgLimit_SHOOTER_LEVEL);
  _hg_prepare_projectile_contact();
  _hg_check_projectile_query_order();
  LevelExit();
  kprintf("SMOKE production hostile persistence/culling/damage PASS\n");
}


static
void
_hg_enemy_steps(int steps_)
{
  int i;

  for(i = 0; i < steps_; i++)
    {
      EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
      BulletsUpdate();
      if(EventNativeSteps() != 0U)
        LevelEndNativeTick();
    }
}


static
void
_hg_check_population(void)
{
  HgActor actor;
  u32 cell;
  u32 cells = ((u32)gLevel.lw * gLevel.lh);
  int type;
  int slot;
  int count = 0;

  for(cell = 0; cell < cells; cell++)
    {
      type = (gLevel.grid[((cell * 2U) + 1U)] & 127U);
      if((type <= 0) || (type >= sTypeCount) || !EventAllowed(type))
        continue;
      if((sTypes[type].strength == 0) || (sTypes[type].modifier == 8) ||
         (sTypes[type].modifier == 6))
        continue;
      if((sTypes[type].movement != 2) && (sTypes[type].movement != 4))
        continue;
      slot = _smoke_admit_cell((int)(cell % gLevel.lw), (int)(cell / gLevel.lw));
      _require((slot >= 0) && hg_native_read(slot, &actor),
               "authored walker enters the production camera admission window");

      _require((slot < MAX_EVENT_CHILDREN) && (actor.type == (u32)type),
               "every authored walker admits through actual grid scan at controlled camera");
      _require(((sizeof(g_EVENT_TEMPLATE_TYPE) / sizeof(g_EVENT_TEMPLATE_TYPE[0])) == MAX_EVENT_CHILDREN) &&
               ((gLevel.grid[((cell * 2U) + 1U)] & 127U) == (u32)type),
               "admission preserves complete JLV placement and bounded live owner");
      count++;
    }

  _require(count == HgLimit_WALKER_COUNT, "complete authored183 walker grid census and admission");
}


static
int
_hg_find_cell(u32 cell_)
{
  int slot;

  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    {
      if(((g_EVENT_CHILD_OWNER[slot] == 4) || (g_EVENT_CHILD_OWNER[slot] == 6)) &&
         (g_EVENT_NATIVE_CELL[slot] == cell_))
        return slot;
    }

  return -1;
}


static
int
_hg_admit_at(int column_, int row_)
{
  int slot;

  slot = _smoke_admit_cell(column_, row_);
  _require(slot >= 0, "actual grid placement obtains one native48 slot");
  return slot;
}


static
void
_hg_check_far_walker(void)
{
  HgActor before;
  ProjectileHit hit;
  NativeActor retired;
  u32 cell = ((62U * gLevel.lw) + 126U);
  int score;
  int index;

  LevelExit();
  _hg_open(HgLimit_WALKER_LEVEL);
  _require(_hg_find_cell(cell) < 0, "far authored walker is not an eager live resident");
  index = _hg_admit_at(126, 62);
  _require(hg_native_read(index, &before), "far walker admitted snapshot");
  score = EventScore();
  hit.sound_x = (before.left + (before.width / 2));
  _require(_hg_projectile_hit(hit.sound_x, (before.top + (before.height / 2)), &hit),
           "far walker rectangle wound uses global48 dispatcher");
  _require(!EventReadNative((u32)index, &retired) &&
           ((gLevel.grid[((cell * 2U) + 1U)] & 127U) == 0U),
           "lethal placed walker releases native slot and tombstones actual grid");
  score += ((int)before.points * HgLimit_SCORE_SCALE);
  _require(EventScore() == score, "far walker exact kill score");
  _require(!_hg_projectile_hit(hit.sound_x, (before.top + (before.height / 2)), &hit),
           "retired walker rejects repeated rectangle wound");
  _hg_present();
  _hg_enemy_steps(HgLimit_DEATH_WAIT_STEPS);
  _hg_place((gLevel.startX * TILE_SIZE), ((gLevel.startY + 1) * TILE_SIZE));
  _smoke_admit_cell((int)(cell % gLevel.lw), (int)(cell / gLevel.lw));
  _require((_hg_find_cell(cell) < 0) && (EventScore() == score),
           "permanent grid tombstone prevents reentry and repeated score");
  kprintf("SMOKE hostiles authored-walkers=183 far-cell=126,62 score=%d\n", score);
}


// Drive one complete native consumer pass per ordinary call.
static
void
_hg_event_native_step(s32 px_, s32 py_)
{
  u32 tick = g_EVENT_NATIVE_TICK;

  EventUpdate(px_, py_);
  BulletsUpdate();
  LevelEndNativeTick();
  _require((EventNativeSteps() == 1U) && (g_EVENT_NATIVE_TICK == (tick + 1U)),
           "event consumer advances exactly one native tick per call");
}


static
void
_hg_contact_native_step(s32 px_, s32 py_)
{
  EventPlayerEnvironment environment;
  u32 tick = g_EVENT_NATIVE_TICK;
  u16 left = ((u16)(px_ - PLAYER_BODY_HALF_WIDTH) / EVENT_QUARTER_PIXELS);
  u16 top = (u16)(py_ - PLAYER_BODY_HEIGHT);
  int airborne;

  airborne = (native_mask_passable((u16)(left + 3U), (u16)(top + 31U)) &&
              native_mask_passable((u16)(left + 5U), (u16)(top + 31U)) &&
              !EventNativePlayerSupported());
  EventNativePlayerEnvironment(px_, py_, airborne, &environment);
  EventUpdate(px_, py_);
  BulletsUpdate();
  LevelEndNativeTick();
  _require((EventNativeSteps() == 1U) && (g_EVENT_NATIVE_TICK == (tick + 1U)),
           "PRE environment and POST event stages complete exactly one native tick");
}


// Actual level0004.jlv adjacent tube templates differ, despite sharing sound29.
// Pointer identity proves selection where audio alone cannot distinguish them.
static
void
_hg_contact_boundaries(void)
{
  s32 boundary_x = (((HgLimit_CONTACT_LEFT_COLUMN + 1) * TILE_SIZE) +
                    HgLimit_CONTACT_SAMPLE_X_PX);
  s32 boundary_y = ((HgLimit_CONTACT_ROW * TILE_SIZE) + HgLimit_CONTACT_SAMPLE_Y_PX);
  s32 px;
  int offset;
  int type;

  for(offset = -1; offset <= 0; offset++)
    {
      px = (boundary_x + offset);
      type = ((offset < 0) ? HgLimit_CONTACT_LEFT_TYPE : HgLimit_CONTACT_RIGHT_TYPE);
      player_relocate(px, (boundary_y + (TILE_SIZE / 2)));
      _hg_contact_native_step(px, FIXTOI(sPlayer.y));
      _require((_sample_contact_type(px, (boundary_y + (TILE_SIZE / 2)), 0) == &sTypes[type]) &&
               g_EVENT_CONTACT_ACTIVE, "native sample selects exact template, not first overlap");
    }

  px = (boundary_x - 1);
  _require((_sample_contact_type(px, (boundary_y - 1), 0) == NULL) &&
           (_sample_contact_type(px, boundary_y, 0) == &sTypes[HgLimit_CONTACT_LEFT_TYPE]) &&
           (_sample_contact_type(px, ((boundary_y + TILE_SIZE) - 1), 0) ==
            &sTypes[HgLimit_CONTACT_LEFT_TYPE]) &&
           (_sample_contact_type(px, (boundary_y + TILE_SIZE), 0) == NULL),
           "native top+19 sample includes exact row boundaries, not player feet");
}


static
void
_hg_contact_cadence(void)
{
  s32 px = ((HgLimit_CONTACT_LEFT_COLUMN * TILE_SIZE) + (TILE_SIZE / 2));
  s32 py = ((HgLimit_CONTACT_ROW * TILE_SIZE) +
            (HgLimit_CONTACT_SAMPLE_Y_PX + (TILE_SIZE / 2)));
  u32 start;
  u32 repeat;
  u32 pre_tick;
  int step;

  _hg_contact_native_step(-10000, -10000);
  _require(!g_EVENT_CONTACT_ACTIVE, "nonsampled overlap episode releases continuous latch");
  player_relocate(px, py);
  _hg_contact_native_step(px, py);
  start = g_EVENT_CONTACT_START_TICK;
  _require(g_EVENT_CONTACT_ACTIVE && (g_EVENT_CONTACT_LAST_TICK == start),
           "actual sampled tube plays on entry");
  repeat = (start + HgLimit_CONTACT_REPEAT_TICKS);
  for(step = 0; (step < HgLimit_CONTACT_REPEAT_TICKS) && (g_EVENT_NATIVE_TICK <= repeat); step++)
    {
      pre_tick = g_EVENT_NATIVE_TICK;
      _hg_contact_native_step(px, py);
      _require((g_EVENT_CONTACT_START_TICK == start) &&
               (g_EVENT_CONTACT_LAST_TICK == ((pre_tick < repeat) ? start : repeat)),
               "continuous tube retains entry phase until the native modulo32 replay");
    }

  _require((g_EVENT_NATIVE_TICK == (repeat + 1U)) && (g_EVENT_CONTACT_LAST_TICK == repeat),
           "actual tube repeats exactly at original modulo32 PRE phase before the POST tick increment");
}


static
void
_hg_check_contact_sample(void)
{
  u32 cell;
  int i;

  _hg_open(HgLimit_CONTACT_LEVEL);
  cell = ((HgLimit_CONTACT_ROW * gLevel.lw) + HgLimit_CONTACT_LEFT_COLUMN);
  _require(((gLevel.grid[((cell * 2U) + 1U)] & 127U) == HgLimit_CONTACT_LEFT_TYPE) &&
           ((gLevel.grid[(((cell + 1U) * 2U) + 1U)] & 127U) == HgLimit_CONTACT_RIGHT_TYPE) &&
           (sTypes[HgLimit_CONTACT_LEFT_TYPE].movement == 38) &&
           (sTypes[HgLimit_CONTACT_RIGHT_TYPE].movement == 38) &&
           (sTypes[HgLimit_CONTACT_LEFT_TYPE].sound == HgLimit_CONTACT_SOUND) &&
           (sTypes[HgLimit_CONTACT_RIGHT_TYPE].sound == HgLimit_CONTACT_SOUND),
           "actual adjacent 126,9/127,9 tube grid and unmodified native templates");
  _hg_contact_boundaries();
  for(i = 0; i < MAX_EVENT_CHILDREN; i++)
    _require(((g_EVENT_CHILD_OWNER[i] != 1) && (g_EVENT_CHILD_OWNER[i] != 4)) ||
             ((g_EVENT_ACTORS[i].record[4] != 37) &&
              (g_EVENT_ACTORS[i].record[4] != 38)),
             "tube37/38 samples grid directly without occupying any native slot");
  _hg_contact_boundaries();
  _hg_contact_cadence();
  LevelExit();
  kprintf("SMOKE native sampled-grid adjacent tubes XY boundaries no-live-owner modulo32 PASS\n");
}


static
void
_hg_check_falling_rider(int index_)
{
  enum
    {
      FALLING_NATIVE_TOP_TO_SURFACE_PX = 29,
      FALLING_CONTACT_RIGHT_INSET_QUARTERS = 2,
      FALLING_PROXIMITY_RIGHT_QUARTERS = 4,
      FALLING_PLACED_OWNER = 4
    };
  NativeActor *actor = &g_EVENT_ACTORS[index_];
  Rect bounds;
  s32 home_y = actor->y;
  s32 x = (((actor->x * 4) + PLAYER_BODY_HALF_WIDTH) + 17);
  s32 top;
  s32 bottom;
  s32 native_x;
  s32 native_top;
  s32 release_x;
  s32 release_y;
  u16 animation;
  u8 frame;
  int step;

  _require(EventNativeRawFrameRect(actor->record[5], actor->record[7], &bounds),
           "actual falling-platform surface metadata");
  top = (actor->y + bounds.rect_YTop);
  bottom = ((top - FALLING_NATIVE_TOP_TO_SURFACE_PX) + PLAYER_BODY_HEIGHT);
  player_relocate(x, bottom);
  _require(player_native_current_pose(&animation, &frame, &native_x, &native_top) &&
           (native_x >= ((s32)actor->x + 4)) &&
           ((native_x + 6) > ((s32)actor->x + bounds.rect_XLeft)) &&
           (native_x < (((s32)actor->x + bounds.rect_XRight) - 2)) &&
           (native_top == (top - FALLING_NATIVE_TOP_TO_SURFACE_PX)),
           "real platform artwork supports a rider outside strict origin alignment");
  _hg_event_native_step(x, bottom);
  _require((g_EVENT_RIDER_INDEX == index_) && sPlayer.onGround,
           "production carry acquires actual falling-platform rider");
  for(step = 0; step < (HgLimit_FALLING_DELAY + (HgLimit_FALLING_SPEED * 2)); step++)
    {
      _hg_event_native_step(x, FIXTOI(sPlayer.y));
      _require((g_EVENT_RIDER_INDEX == index_) &&
               (sPlayer.y == ITOFIX((bottom + actor->y) - home_y)),
               "ridden exception advances and vertically carries outside alignment");
    }

  _require(actor->record[24] == HgLimit_FALLING_SPEED,
           "ridden actual platform reaches native terminal falling speed");
  release_x = (((((s32)actor->x + bounds.rect_XRight) -
                 FALLING_CONTACT_RIGHT_INSET_QUARTERS) * EVENT_QUARTER_PIXELS) +
               PLAYER_BODY_HALF_WIDTH);
  release_y = actor->y;
  player_relocate(release_x, FIXTOI(sPlayer.y));
  _require(player_native_current_pose(&animation, &frame, &native_x, &native_top) &&
           (native_x == (((s32)actor->x + bounds.rect_XRight) -
                         FALLING_CONTACT_RIGHT_INSET_QUARTERS)) &&
           (native_x >= ((s32)actor->x + FALLING_PROXIMITY_RIGHT_QUARTERS)) &&
           (g_EVENT_CHILD_OWNER[index_] == FALLING_PLACED_OWNER) &&
           !_native_outside(actor) && !PlayerIsDying() &&
           (LevelNativeCompletionPhase() < 2),
           "actual live rider departure is strict raw-art equality outside falling proximity");
  _hg_event_native_step(release_x, FIXTOI(sPlayer.y));
  _require((g_EVENT_CHILD_OWNER[index_] == FALLING_PLACED_OWNER) &&
           (g_EVENT_RIDER_INDEX != index_) && (actor->record[23] == HgLimit_FALLING_DELAY) &&
           (actor->record[24] == HgLimit_FALLING_SPEED) &&
           (actor->y == (release_y + HgLimit_FALLING_SPEED)),
           "leaving raw artwork releases prior rider after one final falling step");
  _hg_event_native_step(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  _require((g_EVENT_CHILD_OWNER[index_] == FALLING_PLACED_OWNER) &&
           (g_EVENT_RIDER_INDEX != index_) && (actor->record[23] == 0) &&
           (actor->record[24] == HgLimit_FALLING_SPEED) &&
           (actor->y == (release_y + HgLimit_FALLING_SPEED)),
           "following outside WORLD rearms delay without more falling or lost velocity");
}


static
void
_hg_check_falling_placement(int index_)
{
  NativeActor *actor = &g_EVENT_ACTORS[index_];
  s32 origin_x = ((actor->x * 4) + PLAYER_BODY_HALF_WIDTH);
  s32 y = actor->y;
  s32 bottom = (y - (2 * TILE_SIZE));
  u32 speed = actor->record[24];
  int half;
  int step;

  player_relocate((origin_x + 16), bottom);
  _hg_event_native_step((origin_x + 16), bottom);
  _require((actor->record[23] == 0) && (actor->y == y),
           "outside alignment rearms real falling platform");
  for(step = 0; step < HgLimit_FALLING_DELAY; step++)
    {
      player_relocate(origin_x, bottom);
      _hg_event_native_step(origin_x, bottom);
      _require((actor->record[23] == (step + 1)) &&
               (actor->y == y) && (actor->record[24] == speed),
               "real LV009 delay counts without early falling or speed reset");
    }

  for(step = 0; step < (HgLimit_FALLING_SPEED * 2); step++)
    {
      // Original8:597e consumes the gate before5:8cbf publishes its inverse.
      half = g_EVENT_NATIVE_HALF;
      player_relocate(origin_x, bottom);
      _hg_event_native_step(origin_x, bottom);
      if(half && (speed < HgLimit_FALLING_SPEED))
        ++speed;
      y += speed;
      _require((g_EVENT_NATIVE_HALF == (half ^ 1)) &&
               (actor->record[23] == HgLimit_FALLING_DELAY) &&
               (actor->record[24] == speed) && (actor->y == y),
               "real falling consumer uses native gated acceleration and threshold plateau");
    }

  player_relocate((origin_x + 16), bottom);
  _hg_event_native_step((origin_x + 16), bottom);
  _require((actor->record[23] == 0) &&
           (actor->record[24] == HgLimit_FALLING_SPEED) && (actor->y == y),
           "strict right boundary rearms without discarding falling speed");
  player_relocate((origin_x - TILE_SIZE), bottom);
  _hg_event_native_step((origin_x - TILE_SIZE), bottom);
  _require((actor->record[23] == 0) && (actor->y == y),
           "strict left boundary is not alignment");
  for(step = 0; step < HgLimit_FALLING_DELAY; step++)
    {
      player_relocate(origin_x, bottom);
      _hg_event_native_step(origin_x, bottom);
    }

  player_relocate(origin_x, bottom);
  _hg_event_native_step(origin_x, bottom);
  _require((actor->record[24] == HgLimit_FALLING_SPEED) &&
           (actor->y == (y + HgLimit_FALLING_SPEED)),
           "real platform resumes retained terminal speed after complete rearm");
}


static
void
_hg_check_falling_platforms(void)
{
  const EventTypeRec *type;
  int level;
  int index;
  int count;
  int expected_type;
  int expected_count;
  u32 cell;

  for(level = HgLimit_FALLING_LEVEL_FIRST; level <= HgLimit_FALLING_LEVEL_LAST; level++)
    {
      _hg_open(level);
      expected_type = ((level == HgLimit_FALLING_LEVEL_FIRST) ?
                       HgLimit_FALLING_TYPE_FIRST : HgLimit_FALLING_TYPE_LAST);
      expected_count = ((level == HgLimit_FALLING_LEVEL_FIRST) ?
                        HgLimit_FALLING_COUNT_FIRST : HgLimit_FALLING_COUNT_LAST);
      count = 0;
      for(cell = 0; cell < ((u32)gLevel.lw * gLevel.lh); cell++)
        {
          type = &sTypes[gLevel.grid[((cell * 2U) + 1U)] & 127U];
          if(type->movement != 39)
            continue;
          _require(((gLevel.grid[((cell * 2U) + 1U)] & 127U) == expected_type) &&
                   (type->modifier == 6) && (type->multiA == HgLimit_FALLING_DELAY) &&
                   (type->multiB == 0) && (type->pieceSize == 0) && (type->sound == 0),
                   "actual LV009 movement39 template and complete authored placement");
          index = _hg_admit_at((int)(cell % gLevel.lw), (int)(cell / gLevel.lw));
          // Restore constructor state by actual retirement/reentry, not writes.
          _native_release(index, 0);
          _native_admit_cell((s32)(cell % gLevel.lw), (s32)(cell / gLevel.lw));
          index = _hg_find_cell(cell);
          _require((index >= 0) && (g_EVENT_ACTORS[index].record[23] == 0) &&
                   (g_EVENT_ACTORS[index].record[24] == 0),
                   "native constructor resets per-admission delay and velocity bytes");
          if(count == 0)
            {
              _hg_check_falling_rider(index);
              _native_release(index, 0);
              _native_admit_cell((s32)(cell % gLevel.lw), (s32)(cell / gLevel.lw));
              index = _hg_find_cell(cell);
            }

          player_relocate(-10000, -10000);
          _hg_check_falling_placement(index);
          count++;
        }

      _require(count == expected_count, "all37 original LV009 grid placements exercised");

      LevelExit();
    }

  kprintf("SMOKE LV009 movement39 all37 actual placements delay/gate/rearm/persistent-speed PASS\n");
}


static
void
_hg_check_block_cache(void)
{
  u32 cells[17];
  u32 cell;
  u32 type;
  u32 spare = 0;
  int count = 0;
  int slot;
  NativeActor actor;

  // LEVEL1.011 has42 blocks; the three-hit wound scene has only11.
  _hg_open(HgLimit_BLOCK_CACHE_LEVEL);
  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    {
      if(g_EVENT_CHILD_OWNER[slot] != 0)
        _native_release(slot, 0);
    }

  for(cell = 0; cell < ((u32)gLevel.lw * gLevel.lh); cell++)
    {
      type = (gLevel.grid[((cell * 2U) + 1U)] & 127U);
      if((type >= 122U) || !EventAllowed((int)type))
        continue;
      if(sTypes[type].movement == 21)
        {
          if(count < 17)
            cells[count] = cell;
          count++;
        }
      else if((sTypes[type].modifier != 8) &&
              (sTypes[type].movement != 25) && (sTypes[type].movement != 28) &&
              (sTypes[type].movement != 37) && (sTypes[type].movement != 38) &&
              (sTypes[type].movement != 40) && (sTypes[type].movement != 45))
        spare = cell;
    }

  _require((count == 42) && (spare != 0),
           "all42 authored blocks remain in grid independently of16 cache owners");
  for(slot = 0; slot < 16; slot++)
    {
      _native_admit_cell((s32)(cells[slot] % gLevel.lw), (s32)(cells[slot] / gLevel.lw));
      _require((g_EVENT_CHILD_OWNER[slot] == 4) &&
               (g_EVENT_ACTORS[slot].record[27] == slot) &&
               (g_EVENT_BLOCK_OWNERS[slot] != 0),
               "each placed block reserves one real16-entry cache and native48 slot");
    }

  _native_admit_cell((s32)(spare % gLevel.lw), (s32)(spare / gLevel.lw));
  _require((g_EVENT_CHILD_OWNER[16] == 4) && _native_cell_active(spare),
           "ordinary placed slot16 supplies original exhausted-cache victim");
  _native_admit_cell((s32)(cells[16] % gLevel.lw), (s32)(cells[16] / gLevel.lw));
  type = (gLevel.grid[(cells[16] * 2U) + 1U] & 127U);
  _require((g_EVENT_CHILD_OWNER[16] == 0) && !EventReadNative(16U, &actor) &&
           _native_cell_active(spare) && !_native_cell_active(cells[16]) &&
           (g_EVENT_CHILD_OWNER[17] == 4) && EventReadNative(17U, &actor) &&
           (actor.record[4] == 21) && (g_EVENT_TEMPLATE_TYPE[17] == type),
           "full block cache clears flag16, not attempted slot17, and drops only the request claim");
  LevelExit();
}


static
void
_hg_check_blocks(void)
{
  ProjectileHit hit;
  u32 cell;
  int type;
  u16 damaged_tile;
  int score;
  int i;
  s32 x = ((101 * TILE_SIZE) + (TILE_SIZE / 2));
  s32 y = ((58 * TILE_SIZE) + (TILE_SIZE / 2));

  _hg_open(HgLimit_BLOCK_LEVEL);
  _hg_admit_at(101, 58);
  cell = (((58U * gLevel.lw) + 101U) * 2U);
  type = (gLevel.grid[(cell + 1U)] & 127U);
  _require((sTypes[type].movement == 21) && (sTypes[type].strength == 3),
           "original three-hit destructible block");
  score = EventScore();
  hit.sound_x = x;
  for(i = 0; i < 2; i++)
    _require(_hg_projectile_hit(x, y, &hit), "block nonfatal rectangle wound");
  _require((gLevel.grid[cell] != (u8)EventMultiA(type)) && (EventScore() == score),
           "nonfatal block wounds preserve tile and score");
  _require(_hg_projectile_hit(x, y, &hit), "block final rectangle wound");
  _require(gLevel.grid[cell] == (u8)EventMultiA(type), "block exact replacement tile");
  score += (sTypes[type].points * HgLimit_SCORE_SCALE);
  _require((EventScore() == score) && !_hg_projectile_hit(x, y, &hit),
           "block once-only points and hit");
  LevelExit();
  _hg_open(HgLimit_BLOCK_LEVEL);
  _hg_admit_at(101, 58);
  type = (gLevel.grid[(cell + 1U)] & 127U);
  score = EventScore();
  damaged_tile = (u8)EventMultiB(type);
  _require(EventDetonate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y)) > 0,
           "TNT wounds occupied native blocks without radius filter");
  _require((gLevel.grid[cell] != (u8)EventMultiA(type)) && (EventScore() == score),
           "one TNT blast is two wounds, not three");
  _require((damaged_tile == 0U) && (hg_pending_tile_count(damaged_tile,
               (101 * TILE_SIZE), (58 * TILE_SIZE)) == 0),
           "authored zero damaged art queues no TNT tile command at the authored home origin");
  _require(_hg_projectile_hit(x, y, &hit), "rectangle wound finishes TNT-damaged block");
  _require((gLevel.grid[cell] == (u8)EventMultiA(type)) &&
           (EventScore() == (score + (sTypes[type].points * HgLimit_SCORE_SCALE))) &&
           (hg_pending_tile_count((u8)EventMultiA(type),
               (101 * TILE_SIZE), (58 * TILE_SIZE)) == 1),
           "TNT damage retained and block tile replaced once with one raw replacement command");
  _hg_place(x, (y - TILE_SIZE));
  _hg_present();
  kprintf("SMOKE hostiles block-cell=101,58 replacement=%d TNT-dispatch two-wounds PASS\n",
          EventMultiA(type));
  LevelExit();
}


static
void
_hg_check_friendly_query_order(void)
{
  HgActor before;
  HgActor after;
  int index;
  int ticks = 0;
  int step;
  int score;
  int energy;

  _hg_open(HgLimit_BLOCK_LEVEL);
  index = _hg_admit_at(101, 58);
  _require(hg_native_read(index, &before) && (before.movement == 21U) &&
           (before.health == 3U), "original stationary three-hit block for shot timing");
  score = EventScore();
  energy = player_energy();
  // Admission starts a fresh camera track above this frame.
  // Put the real body one cell above its current frame, then settle naturally:
  // the146px horizontal follow gap needs at most19 native passes at8px/pass.
  player_relocate((before.left + (before.width / 2)), (before.top - TILE_SIZE));
  for(step = 0; step < HgLimit_PLACEMENT_SETTLE_STEPS; step++)
    _smoke_native_event_tick();
  for(step = 0; (ticks < 2) && (step < 8); step++)
    {
      EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
      _require((EventNativeSteps() == 1U) && (EventNativeCameraDeltaX() == 0),
               "friendly query executes one complete native frame with a settled camera");
      if(ticks == 0)
        {
          _require(hg_native_read(index, &after) &&
                   (after.cell == before.cell) && (after.type == before.type) &&
                   (after.movement == 21U) && (after.health == 3U) &&
                   (after.left == before.left) && (after.top == before.top) &&
                   (after.width == before.width) && (after.height == before.height) &&
                   (EventScore() == score) && (player_energy() == energy) &&
                   (FIXTOI(sPlayer.x) == (after.left + (after.width / 2))) &&
                   (FIXTOI(sPlayer.y) == (after.top - TILE_SIZE)) &&
                   wa_projectile_fixture_friendly_seed(after.left, after.top,
                     (after.left + after.width), (after.top + after.height)),
                   "settled visible three-hit block edge supplies a current-miss and fractional-candidate-hit boundary");
        }
      _require(wa_projectile_fixture_query_tick(ticks,
                 (u32)((ticks != 0) && ((u8)EventMultiB(before.type) != 0U))),
               "friendly stored-origin query defers its first wound until the next native tick");
      _require(hg_native_read(index, &after) &&
               (after.health == (before.health - (u32)ticks)) && (EventScore() == score),
               "one full-motion boundary crossing wounds the real target once, not early");
      LevelEndNativeTick();
      ++ticks;
    }

  _require(ticks == 2, "friendly temporal discriminator retains both full native ticks");
  EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  _require(EventNativeSteps() == 1U, "ordered block impacts run on a complete native pass");
  _require(wa_projectile_fixture_block_pair((before.left + 4), before.top,
               before.home_x, before.home_y, (u8)EventMultiB(before.type),
               (u8)EventMultiA(before.type)),
           "two real shots preserve optional damaged art between shots and final replacement after consumption and slot reuse");
  _require((gLevel.grid[(before.cell * 2U)] == (u8)EventMultiA(before.type)) &&
           (EventScore() == (score + (sTypes[before.type].points * HgLimit_SCORE_SCALE))),
           "both remaining block wounds retire the actual cache owner and award points once");
  LevelEndNativeTick();
  _hg_present();
  LevelExit();
}


static
void
_hg_check_enemy_contact(int index_)
{
  HgActor actor;
  int energy = player_energy();

  _require(hg_native_read(index_, &actor), "contact actor snapshot");
  player_relocate((actor.left + (actor.width / 2)),
                  (actor.top + (actor.height / 2) + HgLimit_PLAYER_BOX_HALF_PX));
  _hg_event_native_step(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  _require(player_energy() == (energy - player_hit_points()),
           "real walker contact directly applies one native damage chunk");
  _require(hg_native_read(index_, &actor), "walker remains present after body damage");
  player_relocate((actor.left + (actor.width / 2)),
                  (actor.top + (actor.height / 2) + HgLimit_PLAYER_BOX_HALF_PX));
  _hg_event_native_step(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  _require(player_energy() == (energy - player_hit_points()),
           "repeated real body contact cannot replay damage during native hurt protection");
}


static
void
_hg_protected_overlap(int index_, HgActor *after_)
{
  HgActor before;

  _require(hg_native_read(index_, &before), "protected-contact actual hostile snapshot");
  player_relocate((before.left + (before.width / 2)),
                  (before.top + (before.height / 2) + HgLimit_PLAYER_BOX_HALF_PX));
  _hg_event_native_step(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  if(!hg_native_read(index_, after_))
    memset(after_, 0, sizeof(*after_));
}


static
void
_hg_check_shield_body(int index_)
{
  HgActor before;
  HgActor after;
  int energy;
  int step;

  _hg_open(HgLimit_SHOOTER_LEVEL);
  index_ = _hg_admit_at(34, 31);
  _require(hg_native_read(index_, &before) && (before.health > 1U),
           "real shield-contact fixture has multiple original hit points");
  PlayerSetShield(4);
  energy = player_energy();
  _hg_protected_overlap(index_, &after);
  _require((after.health == (before.health - 1U)) && (player_shield_hits() == 4) &&
           (player_energy() == energy) && player_can_contact_attack(),
           "nonlethal shield body wound preserves charge and hero energy");
  for(step = 1; step < (int)before.health; step++)
    _hg_protected_overlap(index_, &after);
  _require(!after.active && (after.health == 0) && (player_shield_hits() == 3) &&
           (player_energy() == energy) && player_can_contact_attack(),
           "only lethal real hostile body hit consumes one shield charge");
  LevelExit();
}


static
void
_hg_check_blocked_body(int index_, int timed_star_)
{
  HgActor before;
  HgActor after;
  int energy;

  _hg_open(HgLimit_SHOOTER_LEVEL);
  index_ = _hg_admit_at(34, 31);
  if(timed_star_)
    player_set_invincible(60);
  else
    PlayerDamage(1);
  PlayerSetShield(4);
  energy = PlayerEnergyPct();
  _require(!player_can_contact_attack(), "timed protection blocks body attack admission");
  _require(hg_native_read(index_, &before), "timed-protection pre-contact strength");
  _hg_protected_overlap(index_, &after);
  _require((after.health == before.health) && (player_shield_hits() == 4) &&
           (PlayerEnergyPct() == energy),
           "timed star/hurt invulnerability preserves hostile strength and shield charge");
  LevelExit();
}


static
void
_hg_check_shooter(void)
{
  HgActor actor;
  HgActor wounded;
  HgShot shot;
  ProjectileHit hit;
  int index;
  int step;
  int energy;
  int shot_seen = 0;

  _hg_open(HgLimit_SHOOTER_LEVEL);
  index = _hg_admit_at(34, 31);
  _require(hg_native_read(index, &actor), "original shooter cell34,31 admitted");
  for(step = 0; step < HgLimit_SHOOT_WAIT_STEPS; step++)
    {
      EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
      BulletsUpdate();
      if(EventNativeSteps() != 0U)
        LevelEndNativeTick();
      shot_seen = _hg_live_shot(&shot);
      if(shot_seen)
        break;
      if((step % HgLimit_ACTIVE_VIEW_INTERVAL) == 0)
        _hg_present();
    }

  _require(shot_seen && (shot.definition == 4), "walker shoots actual BULT definition 4");
  energy = PlayerEnergyPct();
  player_relocate(shot.x, (shot.y + HgLimit_PLAYER_BOX_HALF_PX));
  _hg_event_native_step(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  _require(PlayerEnergyPct() < energy, "real hostile projectile damages relocated hero");
  _require(hg_native_read(index, &actor), "shooter pre-wound state");
  hit.sound_x = (actor.left + (actor.width / 2));
  _require(_hg_projectile_hit((actor.left + (actor.width / 2)),
                              (actor.top + (actor.height / 2)), &hit),
           "shooter first natural rectangle wound");
  _require(hg_native_read(index, &wounded) && (wounded.health == (actor.health - 1U)),
           "nonfatal shooter wound retained");
  _hg_place((gLevel.startX * TILE_SIZE), ((gLevel.startY + 1) * TILE_SIZE));
  _hg_place((actor.home_x + HgLimit_SAFE_OFFSET_X_PX), (actor.home_y + TILE_SIZE));
  index = _hg_admit_at(34, 31);
  _require(hg_native_read(index, &actor) && (actor.health == actor.strength),
           "temporary native retirement reconstructs original strength on reentry");
  _hg_present();
  kprintf("SMOKE hostiles shooter-cell=34,31 BULT=4 shoot-back damage PASS\n");
  LevelExit();
  _hg_open(HgLimit_SHOOTER_LEVEL);
  index = _hg_admit_at(34, 31);
  _hg_check_enemy_contact(index);
  kprintf("SMOKE hostiles walker contact damage PASS\n");
  LevelExit();
  _hg_check_shield_body(index);
  _hg_check_blocked_body(index, 1);
  _hg_check_blocked_body(index, 0);
}


// LEVEL0.020 has a single placed event: type 2 at (6,8). DOS 8:2364
// alternates BULT4 (ordinary shot) and BULT9 (raw4 -> template 119).
static
void
_hg_check_switcher_fire(void)
{
  HgActor parent;
  HgShot shot;
  NativeActor child;
  NativeActor next;
  const u8 *muzzle;
  int parent_slot;
  int slot;
  int frame;
  int shot_frame = 0;

  _hg_open(46);
  parent_slot = _hg_admit_at(6, 8);
  _require((g_EVENT_CHILD_OWNER[parent_slot] == 6) &&
           hg_boss_read(g_EVENT_CHILD_INDEX[parent_slot], &parent) &&
           !parent.child && (parent.type == 2) && (parent.movement == 49),
           "LEVEL0.020 admits the placed type2 switcher at 6,8");

  for(frame = 1; frame <= 180; ++frame)
    {
      _require(hg_boss_read(g_EVENT_CHILD_INDEX[parent_slot], &parent) &&
               parent.active && parent.started, "switcher remains live through firing");
      _smoke_native_event_tick();
      if(!shot_frame && _hg_live_shot(&shot) && (shot.definition == 4) &&
         (shot.sprite == ((shot.dx < 0) ? 27U : 26U)))
        shot_frame = frame;

      for(slot = 0; slot < MAX_EVENT_CHILDREN; ++slot)
        if((g_EVENT_CHILD_OWNER[slot] == 1) && (g_EVENT_TEMPLATE_TYPE[slot] == 119) &&
           EventReadNative(slot, &child))
          break;
      if(slot < MAX_EVENT_CHILDREN)
        break;
    }

  _require(shot_frame && (shot_frame < frame) && (frame <= 180),
           "switcher fires a real hostile BULT4 before its BULT9 template child");
  muzzle = EventAnimInfo((parent.facing < 0) ? sTypes[2].shootL : sTypes[2].shootR);
  _require(muzzle && (child.record[4] == 50) && ((s8)child.record[8] == parent.facing) &&
           (child.home_x == ((parent.x / 4) + (s8)muzzle[0])) &&
           (child.home_y == (parent.y + (s8)muzzle[1])),
           "owner1 template119 launches from the placed switcher's firing pose");
  _smoke_native_event_tick();
  _require((g_EVENT_CHILD_OWNER[slot] == 1) && (g_EVENT_TEMPLATE_TYPE[slot] == 119) &&
           EventReadNative(slot, &next) && (next.record[4] == 50) &&
           (next.home_x == child.home_x) && (next.home_y == child.home_y) &&
           (next.x != child.x) && (next.y < child.y) &&
           (g_EVENT_SUBMISSIONS[slot].active == 1) &&
           (g_EVENT_SUBMISSIONS[slot].x == next.x) && (g_EVENT_SUBMISSIONS[slot].y == next.y),
           "the same bouncing child advances upward and publishes its moved pose next WORLD");
  kprintf("SMOKE switcher 6,8 BULT4=%d BULT9=%d owner1 slot=%d\n", shot_frame, frame, slot);
  kprintf("SMOKE switcher next WORLD dxq=%d dy=%d PASS\n",
          (int)next.x - child.x, (int)next.y - child.y);
  LevelExit();
}
#endif


// Pin the admitted owner before controlled positioning can advance WORLD.
static
int
_hg_capture_guardian(int index_, const HgActor *actor_,
                     HgGuardianIdentity *identity_)
{
  const u8 *definition;
  u32 slot = 0;
  int valid;

  definition = hg_boss_identity(index_, &slot);
  valid = (definition != NULL) && (slot < 48U) &&
          actor_->active && actor_->started &&
          ((g_EVENT_CHILD_OWNER[slot] == 3U) ||
           (g_EVENT_CHILD_OWNER[slot] == 6U)) &&
          (g_EVENT_CHILD_INDEX[slot] == (u32)index_) &&
          (actor_->child || (g_EVENT_NATIVE_CELL[slot] == actor_->cell));
  _require(valid, "guardian original live identity is owned by the real shared slot");
  if(!valid)
    return 0;
  identity_->definition = definition;
  identity_->generation = LevelGeneration();
  identity_->cell = actor_->cell;
  identity_->native_cell = g_EVENT_NATIVE_CELL[slot];
  identity_->slot = slot;
  identity_->index = index_;
  return 1;
}


// Inactive snapshots are permitted only for explicitly checked natural death.
static
int
_hg_guardian_read(const HgGuardianIdentity *identity_, HgActor *actor_,
                  int allow_inactive_)
{
  const u8 *definition;
  u32 slot = 0;
  int valid;

  definition = hg_boss_identity(identity_->index, &slot);
  valid = (LevelGeneration() == identity_->generation) &&
          (definition == identity_->definition) &&
          (slot == identity_->slot) && (slot < 48U) &&
          hg_boss_read(identity_->index, actor_) &&
          (actor_->cell == identity_->cell);
  if(valid && actor_->active)
    valid = actor_->started &&
            ((g_EVENT_CHILD_OWNER[slot] == 3U) ||
             (g_EVENT_CHILD_OWNER[slot] == 6U)) &&
            (g_EVENT_CHILD_INDEX[slot] == (u32)identity_->index) &&
            (g_EVENT_NATIVE_CELL[slot] == identity_->native_cell);
  else if(valid && !allow_inactive_)
    valid = 0;
  _require(valid, "guardian retains original generation cell index slot and definition");
  return valid;
}


static
int
_hg_admit_guardian(int movement_, HgGuardianIdentity *identity_)
{
  HgActor actor;
  u32 cell;
  u32 type;
  int slot;
  int valid;

  for(cell = 0; cell < ((u32)gLevel.lw * gLevel.lh); ++cell)
    {
      type = (gLevel.grid[(cell * 2U) + 1U] & 127U);
      if(!EventAllowed((int)type) || (sTypes[type].modifier != 8) ||
         (sTypes[type].movement != movement_))
        continue;
      slot = _smoke_admit_cell((int)(cell % gLevel.lw), (int)(cell / gLevel.lw));
      valid = (slot >= 0) && hg_boss_read(slot, &actor) && !actor.child &&
              (actor.cell == cell) && (actor.movement == (u32)movement_);
      _require(valid, "authored guardian occupies its real admitted native48 source slot");
      if(!valid || !_hg_capture_guardian(slot, &actor, identity_))
        return -1;
      _hg_place((actor.home_x - HgLimit_SAFE_OFFSET_X_PX),
                (actor.home_y + HgLimit_SAFE_OFFSET_Y_PX));
      slot = _smoke_find_cell_actor((int)(cell % gLevel.lw), (int)(cell / gLevel.lw));
      valid = (slot == identity_->index) &&
              _hg_guardian_read(identity_, &actor, 0);
      _require(valid, "guardian remains the same authored source after controlled positioning");
      if(!valid)
        return -1;
      return slot;
    }
  _require(0, "requested guardian family exists in the complete authored grid");
  return -1;
}


static
void
_hg_guardian_step(void)
{
  EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  BulletsUpdate();
  if(EventNativeSteps() != 0U)
    LevelEndNativeTick();
}


// Move only the real observer, never the guardian or WORLD clocks.
static
int
_hg_guardian_observe(const HgActor *actor_, int force_)
{
  int valid;

  if(actor_->dying || (LevelNativeCompletionPhase() != 0))
    return 1;
  if(!force_ &&
     !EventNativeChildOutside((actor_->x - TILE_SIZE), (actor_->y - TILE_SIZE)) &&
     !EventNativeChildOutside((actor_->x + TILE_SIZE), (actor_->y + TILE_SIZE)))
    return 1;
  valid = (actor_->width > 0) && (actor_->height > 0);
  _require(valid, "guardian current artwork defines a real safe observer pose");
  if(!valid)
    return 0;
  player_relocate((actor_->x - HgLimit_SAFE_OFFSET_X_PX),
                  (actor_->top + actor_->height + PLAYER_BODY_HEIGHT + TILE_SIZE));
  gGame.padButtons = 0;
  _level_reset_camera();
  valid = !EventNativeChildOutside(actor_->x, actor_->y);
  _require(valid, "guardian current-pose observer fits the real native retirement bounds");
  return valid;
}


static
int
_hg_guardian_live_step(const HgGuardianIdentity *identity_, HgActor *actor_)
{
  if(!_hg_guardian_read(identity_, actor_, 0) ||
     !_hg_guardian_observe(actor_, 0))
    return 0;
  _hg_guardian_step();
  return _hg_guardian_read(identity_, actor_, 0);
}


static
int
_hg_point_is_owned(int index_, s32 x_, s32 y_)
{
  HgActor other;
  int i;
  int target = -1;

  for(i = 0; i < MAX_EVENT_CHILDREN; i++)
    {
      if(((g_EVENT_CHILD_OWNER[i] == 3) || (g_EVENT_CHILD_OWNER[i] == 6)) &&
         (g_EVENT_CHILD_INDEX[i] == (u32)index_))
        target = i;
    }

  if(target < 0)
    return 0;

  for(i = 0; i < target; i++)
    {
      if((g_EVENT_CHILD_OWNER[i] == 3) || (g_EVENT_CHILD_OWNER[i] == 6))
        {
          if(!hg_boss_read(g_EVENT_CHILD_INDEX[i], &other))
            return 0;
        }
      else if(!hg_native_read(i, &other))
        continue;
      if(!other.active || !other.started || other.dying || (other.strength == 0U))
        continue;
      if((x_ >= other.left) && (x_ <= (other.left + other.width)) &&
         (y_ >= other.top) && (y_ <= (other.top + other.height)))
        return 0;
    }

  return 1;
}


static
int
_hg_find_hit_point(int index_, const HgActor *actor_, s32 *x_, s32 *y_)
{
  int column;
  int row;

  if((actor_->width <= 0) || (actor_->height <= 0))
    return 0;
  for(row = 0; row < 3; row++)
    {
      for(column = 0; column < 3; column++)
        {
          *x_ = (actor_->left + 1 + (((actor_->width - 2) * column) / 2));
          *y_ = (actor_->top + 1 + (((actor_->height - 2) * row) / 2));
          if(_hg_point_is_owned(index_, *x_, *y_))
            return 1;
        }
    }

  return 0;
}


static
int
_hg_wound_guardian(const HgGuardianIdentity *identity_)
{
  HgActor before;
  HgActor after;
  ProjectileHit hit;
  s32 x = 0;
  s32 y = 0;
  int step;
  int exposed = 0;
  int valid;

  for(step = 0; step < HgLimit_SHOOT_WAIT_STEPS; step++)
    {
      valid = _hg_guardian_read(identity_, &before, 0);
      _require(valid, "guardian pre-hit snapshot");
      if(!valid)
        return 0;
      valid = !before.dying && (LevelNativeCompletionPhase() == 0);
      _require(valid, "guardian natural wounds precede death and completion");
      if(!valid || !_hg_guardian_observe(&before, 0))
        return 0;
      exposed = _hg_find_hit_point(identity_->index, &before, &x, &y);
      if(exposed)
        break;
      if(!_hg_guardian_live_step(identity_, &before))
        return 0;
    }

  _require(exposed, "guardian naturally vulnerable non-overlapping sprite hit geometry");
  if(!exposed)
    return 0;
  hit.sound_x = x;
  valid = _hg_projectile_hit(x, y, &hit);
  _require(valid, "guardian natural rectangle wound");
  if(!valid)
    return 0;
  valid = _hg_guardian_read(identity_, &after, 1) &&
          (after.hits == (before.hits + 1U));
  _require(valid, "guardian point wound belongs to target, no state injection");
  if(!valid)
    return 0;
  valid = after.active || (after.child && (after.hits >= after.strength));
  _require(valid, "guardian wound retains ownership until natural companion death");
  if(!valid || (after.active && !_hg_guardian_observe(&after, 0)))
    return 0;
  _hg_guardian_step();
  if(!_hg_guardian_read(identity_, &after, 1))
    return 0;
  valid = after.active || (after.child && (after.hits >= after.strength));
  _require(valid, "guardian post-wound step preserves live identity or natural companion death");
  return valid;
}


#ifdef JAZZ_SMOKE_MECHANICS
static
int
_hg_check_shell_cracking(const HgGuardianIdentity *identity_)
{
  HgActor before;
  HgActor after;
  ProjectileHit hit;
  int step;
  int pose;
  s32 x;
  s32 y;
  int valid;

  for(step = 0; step < HgLimit_SHOOT_WAIT_STEPS; step++)
    {
      valid = _hg_guardian_live_step(identity_, &before);
      _require(valid, "loose shell falling snapshot");
      if(!valid)
        return 0;
      if((before.phase == 1U) && (before.alternate == 0U))
        break;
    }

  _require(step < HgLimit_SHOOT_WAIT_STEPS, "loose shell naturally lands and cracks");
  if(step >= HgLimit_SHOOT_WAIT_STEPS)
    return 0;
  // Original8:1bde/1c1f lands with modifier 0; the next pass at
  // 8:1c38 writes 7. Original9:171c/182f checks positive HP and
  // decrements it after overlap in either pose. Modifier 7 changes the
  // lethal branch, not nonlethal projectile eligibility.
  for(pose = 0; pose < 2; pose++)
    {
      valid = _hg_find_hit_point(identity_->index, &before, &x, &y);
      _require(valid && (before.health > 1U), "live shell offers a nonlethal unambiguous hit");
      hit.sound_x = x;
      valid = _hg_projectile_hit(x, y, &hit) && (hit.movement == 51U) &&
              _hg_guardian_read(identity_, &after, 0) &&
              (after.hits == before.hits + 1U) && (after.phase == 1U);
      _require(valid, "landed and cracking shell take original nonlethal point wounds");
      if(pose == 0)
        {
          valid = _hg_guardian_live_step(identity_, &before) &&
                  (before.phase == 1U) && (before.alternate == 7U);
          _require(valid, "loose shell executes first cracking pass");
        }
    }
  for(step = 0; step < HgLimit_SHOOT_WAIT_STEPS; step++)
    {
      valid = _hg_guardian_live_step(identity_, &after);
      _require(valid, "loose shell cracking snapshot");
      if(!valid)
        return 0;
      if((after.phase == 3U) && (after.alternate == 0U))
        break;
    }

  _require(step < HgLimit_SHOOT_WAIT_STEPS, "loose shell emerges into vulnerable companion");
  if(step >= HgLimit_SHOOT_WAIT_STEPS)
    return 0;
  _hg_present();
  return 1;
}


static
int
_hg_check_child(int movement_)
{
  HgActor actor;
  HgActor before;
  HgActor after;
  HgGuardianIdentity identity;
  int index;
  int step;
  int score = EventScore();
  int found = -1;
  int valid;

  for(step = 0; step < HgLimit_SHOOT_WAIT_STEPS; step++)
    {
      _hg_guardian_step();
      for(index = 0; index < hg_boss_capacity(); index++)
        {
          if(hg_boss_read(index, &actor) && actor.child && actor.active &&
             (actor.movement == (u32)movement_))
            found = index;
        }

      if(found >= 0)
        break;
    }

  _require(found >= 0, "real guardian companion spawned from GDN3 template");
  if(found < 0)
    return 0;
  valid = hg_boss_read(found, &before);
  _require(valid, "spawned companion state");
  if(!valid || !_hg_capture_guardian(found, &before, &identity))
    return 0;
  if(movement_ == 47)
    _require(before.type == 12U, "Final46 BULT4 raw4 uses the authored template 12");
  for(step = 0; step < HgLimit_SHOOT_WAIT_STEPS; step++)
    {
      valid = _hg_guardian_live_step(&identity, &after);
      _require(valid, "moving companion state");
      if(!valid)
        return 0;
      if(after.active && ((after.x != before.x) || (after.y != before.y)))
        break;
    }

  _require(step < HgLimit_SHOOT_WAIT_STEPS, "spawned guardian companion moves");
  if(step >= HgLimit_SHOOT_WAIT_STEPS)
    return 0;
  _hg_present();
  if((movement_ == 51) && !_hg_check_shell_cracking(&identity))
    return 0;
  if(movement_ == 47)
    {
      // The piece keeps pace inside its guardian's box and may end at a wall;
      // the events diagnostic covers its wounds, points and retirement.
      kprintf("SMOKE guardians companion movement=47 active motion PASS\n");
      return 1;
    }

  for(step = 0; (step < HgLimit_SHOOT_WAIT_STEPS) && after.active; step++)
    {
      if(!_hg_wound_guardian(&identity))
        return 0;
      valid = _hg_guardian_read(&identity, &after, 1);
      _require(valid, "companion natural wound snapshot");
      if(!valid)
        return 0;
    }

  _require(!after.active && (after.hits >= after.strength),
           "guardian companion dies only after natural point wounds");
  _require((EventScore() == (score + ((int)before.points * HgLimit_SCORE_SCALE))) &&
           (LevelNativeCompletionPhase() == 0),
           "companion death awards only its authored points, never completes the level");
  kprintf("SMOKE guardians companion movement=%d active motion natural death PASS\n", movement_);
  return 1;
}


static
int
_hg_guardian_active(const HgGuardianIdentity *identity_, int movement_, int expect_shots_)
{
  HgActor before;
  HgActor after;
  HgActor launch;
  HgShot shot;
  int step;
  int moved = 0;
  int shot_seen = 0;
  int shell_witnessed = 0;
  int valid;

  valid = _hg_guardian_read(identity_, &before, 0);
  _require(valid && before.started, "guardian camera activation");
  if(!valid)
    return 0;
  _require(before.movement == (u32)movement_, "guardian original GDN3 family");
  if(before.movement != (u32)movement_)
    return 0;
  for(step = 0; step < HgLimit_SHOOT_WAIT_STEPS; step++)
    {
      if((movement_ == 48) && !shell_witnessed &&
         !_hg_guardian_read(identity_, &launch, 0))
        return 0;
      valid = _hg_guardian_live_step(identity_, &after);
      _require(valid, "guardian active snapshot");
      if(!valid)
        return 0;
      // Observe the WORLD pass that creates the companion. The later
      // companion checks start after this movement interval has finished.
      if((movement_ == 48) && !shell_witnessed &&
         (launch.phase == 2U) && (after.phase == 3U))
        {
          HgActor child;
          const u8 *spawn_art = EventAnimInfo(0);
          int index;

          _require(spawn_art && (s8)spawn_art[0] == 0 && (s8)spawn_art[1] == 0,
                   "authored Shell spawn AINF row 0");
          for(index = 0; index < hg_boss_capacity(); index++)
            {
              if(hg_boss_read(index, &child) && child.child && child.active &&
                 (child.movement == 51U))
                {
                  shell_witnessed = 1;
                  break;
                }
            }
          _require(shell_witnessed && child.type == 4U && child.facing == 1 &&
                   child.home_x == launch.x && child.home_y == launch.y + 20 &&
                   child.home_y == 208,
                   "Shell companion uses retail phase-2 raw spawn origin and direction");
          kprintf("SMOKE Shell first raw home=%d,%d facing=%d\n",
                   child.home_x, child.home_y, child.facing);
        }
      moved |= ((after.x != before.x) || (after.y != before.y));
      shot_seen |= _hg_live_shot(&shot);
      if((step % HgLimit_ACTIVE_VIEW_INTERVAL) == 0)
        _hg_present();
      if((step >= HgLimit_ACTIVE_VIEW_STEPS) &&
         ((movement_ == 0) || (movement_ == 60) || moved) &&
         ((movement_ != 48) || shell_witnessed) &&
         (!expect_shots_ || shot_seen))
        break;
    }

  _require((movement_ == 0) || (movement_ == 60) || moved, "native guardian family moves");
  _require(!expect_shots_ || shot_seen, "native guardian family shoots real BULT projectiles");
  _require((movement_ != 48) || shell_witnessed, "guardian reaches first Shell release");
  if(!((movement_ == 0) || (movement_ == 60) || moved) ||
     (expect_shots_ && !shot_seen))
    return 0;
  kprintf("SMOKE guardians level=%d movement=%d moved=%d controlled-position\n",
          LevelCurrentIndex(), movement_, moved);
  kprintf("SMOKE guardians shot=%d\n", shot_seen);
  return 1;
}


static
int
_hg_guardian_death(const HgGuardianIdentity *identity_)
{
  HgActor actor;
  ProjectileHit hit;
  u32 cell;
  u32 points;
  int index_ = identity_->index;
  int score = EventScore();
  int step;
  u32 generation = LevelGeneration();
  u32 age;
  s32 camera_x = 0;
  s32 camera_y = 0;
  s32 target_x;
  s32 target_y;
  int phase;
  int reason = g_COMPLETION_REASON;
  u8 next_level = g_COMPLETION_NEXT_LEVEL;
  u8 next_world = g_COMPLETION_NEXT_WORLD;
  int valid;

  valid = _hg_guardian_read(identity_, &actor, 0);
  _require(valid, "guardian strength snapshot");
  if(!valid)
    return 0;
  cell = actor.cell;
  points = actor.points;
  for(step = 0; (step < HgLimit_SHOOT_WAIT_STEPS) && !actor.dying; step++)
    {
      if(!_hg_wound_guardian(identity_))
        return 0;
      valid = _hg_guardian_read(identity_, &actor, 0);
      _require(valid, "guardian death entry snapshot");
      if(!valid)
        return 0;
    }

  _require(actor.dying && actor.active && (actor.hits >= actor.strength),
           "guardian enters native death only after natural wounds");
  _require((EventScore() == score) && ((gLevel.grid[((cell * 2U) + 1U)] & 127U) != 0U),
           "guardian score/completion delayed until death sequence ends");
  _require(LevelNativeCompletionPhase() == 0, "guardian death has not begun camera completion early");
  step = (int)actor.hits;
  hit.sound_x = (actor.left + (actor.width / 2));
  _hg_projectile_hit((actor.left + (actor.width / 2)),
                     (actor.top + (actor.height / 2)), &hit);
  _require(hg_boss_read(index_, &actor) && (actor.hits == (u32)step) && actor.dying,
           "dying guardian rejects repeated wound even when companions overlap");
  for(step = 0; (step < HgLimit_DEATH_WAIT_STEPS) && actor.active; step++)
    {
      LevelCameraPosition(&camera_x, &camera_y);
      _hg_guardian_step();
      _require(hg_boss_read(index_, &actor), "guardian death countdown snapshot");
      if((step % HgLimit_ACTIVE_VIEW_INTERVAL) == 0)
        _hg_present();
    }

  _require(!actor.active && ((gLevel.grid[((cell * 2U) + 1U)] & 127U) == 0U),
           "guardian death finishes and clears real event cell");
  score += ((int)points * HgLimit_SCORE_SCALE);
  _require(EventScore() == score, "guardian exact once-only kill score");
  _require((LevelNativeCompletionPhase() != 0) && (LevelGeneration() == generation),
           "guardian terminal death begins real completion without an immediate scene transition");
  target_x = (actor.movement == 60U) ? camera_x : ((actor.x > 148) ? (actor.x - 148) : 0);
  target_y = (actor.movement == 60U) ? camera_y : ((actor.y > 100) ? (actor.y - 100) : 0);
  _require((g_COMPLETION_CAMERA_X == target_x) && (g_COMPLETION_CAMERA_Y == target_y),
           "guardian completion retains its exact source camera target, including Deck exception");
  for(step = 0; step < HgLimit_ACTIVE_VIEW_STEPS; step++)
    {
      phase = LevelNativeCompletionPhase();
      age = g_COMPLETION_AGE;
      _hg_guardian_step();
      _require((LevelNativeCompletionPhase() >= phase) &&
               ((phase != 2) || (g_COMPLETION_AGE >= age)) &&
               (g_COMPLETION_CAMERA_X == target_x) && (g_COMPLETION_CAMERA_Y == target_y) &&
               (g_COMPLETION_NEXT_LEVEL == next_level) &&
               (g_COMPLETION_NEXT_WORLD == next_world) && (g_COMPLETION_REASON == reason) &&
               (LevelGeneration() == generation),
               "dead guardian cannot reset completion progress, target, or authored next route");
    }

  _require((EventScore() == score) && (LevelNativeCompletionPhase() != 0),
           "dead guardian neither rescores nor starts a second completion episode");
  return 1;
}

// Pure queries use the actual previous pass count; relocation/reset does no WORLD.
static
int
_hg_check_native_range_camera(const HgGuardianIdentity *identity_)
{
  static const s16 expected[5][4] =
    {
      {320, 400, 320, 512}, {160, 240, 192, 384},
      {80, 160, 160, 320}, {48, 128, 128, 288}, {32, 104, 96, 288}
    };
  HgActor actor;
  u32 count = g_EVENT_NATIVE_ACTIVE_COUNT;
  u32 tick = EventNativeTick();
  int tier = 0;
  int fine;
  int window;
  int valid;
  s32 camera_x;
  s32 camera_y;
  s16 left;
  s16 right;
  s16 top;
  s16 bottom;
  u32 modifier;

  if(!_hg_guardian_read(identity_, &actor, 0))
    return 0;
  if((s16)(u16)count > 30)
    tier = 4;
  else if((s16)(u16)count > 20)
    tier = 3;
  else if((s16)(u16)count > 10)
    tier = 2;
  else if((s16)(u16)count > 5)
    tier = 1;
  for(fine = 0; fine < 4; fine++)
    {
      player_relocate((2048 + fine + PLAYER_BODY_HALF_WIDTH),
                      (256 + PLAYER_BODY_HEIGHT + 78));
      gGame.padButtons = 0;
      _level_reset_camera();
      LevelCameraPosition(&camera_x, &camera_y);
      valid = (camera_x == (2048 + fine)) && (camera_y == 256);
      _require(valid, "range probe uses real camera fine zero through three");
      if(!valid)
        return 0;
      for(window = 0; window < 2; window++)
        {
          modifier = window ? 6U : 0U;
          left = window ? 120 : expected[tier][0];
          right = window ? 200 : expected[tier][1];
          top = window ? 192 : expected[tier][2];
          bottom = window ? 384 : expected[tier][3];
          valid = !_native_range_outside((s16)(512 - left), 256, modifier) &&
                  _native_range_outside((s16)(511 - left), 256, modifier);
          _require(valid, "native quarter left endpoint survives every camera fine value");
          if(!valid)
            return 0;
          valid = !_native_range_outside((s16)(512 + right), 256, modifier) &&
                  _native_range_outside((s16)(513 + right), 256, modifier);
          _require(valid, "native quarter right endpoint retires only beyond inclusive edge");
          if(!valid)
            return 0;
          valid = !_native_range_outside(512, (s16)(256 - top), modifier) &&
                  _native_range_outside(512, (s16)(255 - top), modifier) &&
                  !_native_range_outside(512, (s16)(256 + bottom), modifier) &&
                  _native_range_outside(512, (s16)(257 + bottom), modifier);
          _require(valid, "native signed vertical endpoints remain inclusive");
          if(!valid)
            return 0;
        }
      valid = !EventNativeChildOutside(((512 - expected[tier][0]) * 4), 256) &&
              EventNativeChildOutside(((511 - expected[tier][0]) * 4), 256);
      _require(valid, "public child geometry uses native quarter not full pixel camera");
      if(!valid)
        return 0;
    }
  valid = (g_EVENT_NATIVE_ACTIVE_COUNT == count) && (EventNativeTick() == tick) &&
          _hg_guardian_read(identity_, &actor, 0);
  _require(valid, "range queries preserve real prior load count clocks and guardian owner");
  if(!valid || !_hg_guardian_observe(&actor, 1))
    return 0;
  kprintf("SMOKE native range fine=0..3 generic-tier=%d modifier6 WORLD=0 prior-count=%lu PASS\n",
          tier, (unsigned long)count);
  return 1;
}


// Deliberately ONE WORLD while away, unlike zero-WORLD observer refreshes.
static
int
_hg_check_guardian_range_exemption(const HgGuardianIdentity *identity_)
{
  HgActor before;
  HgActor after;
  u32 tick;
  int valid;

  if(!_hg_guardian_read(identity_, &before, 0))
    return 0;
  valid = (LevelCurrentIndex() == 48) && (gLevel.nativeEnvironment[1] == 3U) &&
          (before.movement == 52U) && (sTypes[before.type].modifier == 8) &&
          !before.child && !before.dying &&
          (g_EVENT_CHILD_OWNER[identity_->slot] == 6U);
  _require(valid, "range exemption uses actual authored mode3 movement52 modifier8 guardian");
  if(!valid)
    return 0;
  player_relocate(PLAYER_BODY_HALF_WIDTH,
                  (before.top + before.height + PLAYER_BODY_HEIGHT + TILE_SIZE));
  gGame.padButtons = 0;
  _level_reset_camera();
  valid = EventNativeChildOutside(before.x, before.y);
  _require(valid, "real observer camera deliberately leaves living guardian outside geometry");
  if(!valid)
    return 0;
  tick = EventNativeTick();
  _hg_guardian_step();
  valid = ((u16)(EventNativeTick() - tick) == 1U) &&
          _hg_guardian_read(identity_, &after, 0) && !after.dying &&
          (after.hits == before.hits) && EventNativeChildOutside(after.x, after.y);
  _require(valid, "one real outside WORLD retains same active bound mode3 guardian without wounds");
  if(!valid || !_hg_guardian_observe(&after, 1))
    return 0;
  valid = ((u16)(EventNativeTick() - tick) == 1U) &&
          _hg_guardian_read(identity_, &after, 0);
  _require(valid, "restoring current pose observer adds zero WORLD and preserves guardian identity");
  kprintf("SMOKE guardian mode3 outside regression WORLD=1 observer-refresh-WORLD=0\n");
  return valid;
}



static
void
_hg_check_guardian(int level_, int movement_, int expect_shots_, int child_movement_)
{
  HgActor actor;
  HgGuardianIdentity identity;
  int index;
  int wound;

  _hg_open(level_);
  index = _hg_admit_guardian(movement_, &identity);
  if(index < 0)
    return;
  if((level_ == 48) &&
     (!_hg_check_native_range_camera(&identity) ||
      !_hg_check_guardian_range_exemption(&identity)))
    return;
  if(!_hg_guardian_active(&identity, movement_, expect_shots_) ||
     !_hg_guardian_read(&identity, &actor, 0) ||
     !_hg_guardian_observe(&actor, 1))
    return;
  if((child_movement_ != 0) && !_hg_check_child(child_movement_))
    return;
  if(movement_ == 60)
    {
      for(wound = 0; wound < 8; wound++)
        {
          if(!_hg_wound_guardian(&identity))
            return;
        }
      if(!_hg_guardian_read(&identity, &actor, 0))
        return;
      _require((actor.phase == 1U) && (actor.x == 596),
               "Deck first-third wounds remove component and change native position");
      _hg_present();
      for(wound = 0; wound < 8; wound++)
        {
          if(!_hg_wound_guardian(&identity))
            return;
        }
      if(!_hg_guardian_read(&identity, &actor, 0))
        return;
      _require((actor.phase == 2U) && (actor.x == 520),
               "Deck second-third wounds change final native component position");
      _require((gLevel.grid[(((7U * gLevel.lw) + 16U) * 2U)] == 160U) &&
               (gLevel.grid[(((7U * gLevel.lw) + 18U) * 2U)] == 162U),
               "Deck natural wounds replace both actual machine tiles");
      _hg_present();
    }

  if(!_hg_guardian_death(&identity))
    return;
  kprintf("SMOKE guardians level=%d movement=%d death completion score-once PASS\n", level_, movement_);
  LevelExit();
}


// Freeze only after the real Start frame, preserving its actual guardian clocks.
static
void
_hg_check_guardian_pause(int index_)
{
  HgActor before;
  HgActor after;
  u32 tick;

  _smoke_request_pause(0);
  tick = EventNativeTick();
  _require(hg_boss_read(index_, &before), "paused guardian retains its actual source owner");
  EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  BulletsUpdate();
  _require((EventNativeSteps() == 0U) && (EventNativeTick() == tick) &&
           hg_boss_read(index_, &after) && (memcmp(&before, &after, sizeof(before)) == 0),
           "actual paused event consumer freezes guardian allowance, firing counter and actor state");
  gGame.padPressed = ControlStart;
  _advance_game();
  gGame.padButtons = 0;
  gGame.padPressed = 0;
}


// Original modifier-8 records all use unlimited allowance. The finite variants
// change only this metadata byte; counters and actors come from real spawns.
static
void
_hg_check_guardian_allowances(void)
{
  HgGuardianIdentity identity;
  int i;
  int index;

  _hg_open(41);
  index = _hg_admit_guardian(0, &identity);
  if(index < 0)
    return;
  _hg_check_guardian_pause(index);
  _require(hg_boss_check_allowance(index, 0U),
           "original zero allowance remains unlimited past two byte-counter wraps");
  LevelExit();
  _hg_open(41);
  index = _hg_admit_guardian(0, &identity);
  if(index < 0)
    return;
  _hg_check_guardian_pause(index);
  _require(hg_boss_check_allowance(index, 3U),
           "finite allowance consumes eligible native calls and remains exhausted");
  LevelExit();
  for(i = 73; i <= 74; i++)
    {
      _hg_open(i);
      index = _hg_admit_guardian((i == 73) ? 60 : 62, &identity);
      if(index < 0)
        return;
      _require(hg_boss_check_child_allowance(index, 0U),
               "original nonshooting companion inherits unlimited template allowance");
      _require(hg_boss_check_child_allowance(index, 3U),
               "finite nonshooting companion inherits template allowance");
      LevelExit();
    }

  kprintf("SMOKE guardian GDN3 unlimited/finite cadence and child-template allowance PASS\n");
}




static
void
_check_hostiles_guardians(void)
{
  int difficulty = MenuChosenDifficulty();

  _hg_check_production_shots();
  _hg_check_guardian_allowances();
  _hg_check_falling_platforms();
  _hg_check_contact_sample();
  _hg_open(HgLimit_WALKER_LEVEL);
  _hg_check_population();
  _hg_check_far_walker();
  LevelExit();
  _hg_check_block_cache();
  _hg_check_blocks();
  _hg_check_friendly_query_order();
  _hg_check_shooter();
  _hg_check_switcher_fire();
  _hg_check_guardian(3, 3, 0, 0);
  _hg_check_guardian(41, 0, 1, 0);
  _hg_check_guardian(42, 0, 1, 0);
  _hg_check_guardian(44, 41, 1, 0);
  _hg_check_guardian(45, 44, 1, 0);
  _hg_check_guardian(46, 49, 1, 0);
  _hg_check_guardian(47, 0, 0, 0);
  _hg_check_guardian(48, 52, 1, 0);
  _hg_check_guardian(49, 48, 0, 51);
  _hg_check_guardian(50, 46, 0, 47);
  _hg_check_guardian(72, 59, 1, 0);
  _hg_check_guardian(73, 60, 0, 61);
  _hg_check_guardian(74, 62, 0, 63);
  MenuRestoreSelection(MenuChosenEpisode(), difficulty);
  kprintf("SMOKE LIMIT guardians: stationary movement-0 has no locomotion; Shell resets firing timer; "
          "Final46 BULT4, Deck and Queen attack through companions, not projectile slots. "
          "Completion latches tested; campaign route tested separately. Controlled relocation, not traversal.\n");
  kprintf("SMOKE hostiles/guardians PASS\n");
}
#endif
#endif
