/*
 * Copyright (c) 2026. 3DO port of Jazz Jackrabbit (DOS).
 *
 * Player motion, campaign inventory and scene-local original abilities.
 * Positions and per-frame velocities use16.16; one admission is one native frame.
 */

#include "player.h"

#include "audio.h"
#include "bullets.h"
#include "level.h"
#include "native_actor.h"
#include "pickup.h"
#include "menu.h"

#include "debug.h"
#include "assert.h"

extern Level gLevel;


enum PlayerPose
  {
    PlayerPose_WALK_RUN_SPEED = 4,
    PlayerPose_FALL_RUN_SPEED = 5,
    PlayerPose_VARIANT_INDEX = 9,
    PlayerPose_VARIANT_FLY = 1,
    PlayerPose_RANDOM_LIMIT = 10,
    PlayerPose_SPIN_LIMIT = 3,
    PlayerPose_DEFAULT_JUMP_STYLE = 8,
    PlayerPose_PUSH_DELAY_TICKS = 52,
    PlayerPose_LPUSH = 14,
    PlayerPose_RPUSH = 15,
    PlayerPose_LFLY_COAST = 16,
    PlayerPose_RFLY_COAST = 17,
    PlayerPose_LLEDGE = 22,
    PlayerPose_RLEDGE = 23,
    PlayerPose_LREVERSE = 32,
    PlayerPose_RREVERSE = 33,
    PlayerPose_LCOAST = 34,
    PlayerPose_RCOAST = 35,
    PlayerPose_RRISE = 36,
    PlayerPose_LRISE = 37,
    PlayerPose_LHURT = 12,
    PlayerPose_RHURT = 13
  };

enum PlayerSound
  {
    PlayerSound_JUMP_OFFSET = 4,
    PlayerSound_PUSH_OFFSET = 8,
    PlayerSound_HURT_OFFSET = 5,
    PlayerSound_BIRD_LOSS_OFFSET = 12,
    PlayerSound_RIGHT_SCREEN_X = 20,
    PlayerSound_LEFT_SCREEN_X = 60
  };

enum PlayerLife
  {
    PlayerLife_DEATH_REFRESH = 120,
    PlayerLife_HURT_PROTECTION = 120,
    PlayerLife_HURT_FLASH = 121,
    PlayerLife_HURT_CLEAR = 60,
    PlayerLife_DEATH_FRAME_MASK = 7,
    PlayerLife_KNOCKBACK_PIXELS = 4,
    PlayerLife_KNOCKBACK_RISE = 5,
    PlayerLife_TOP_LIMIT = 2047,
    PlayerLife_FAST_FEET_SENTINEL = 64000
  };

enum PlayerMode
  {
    PlayerMode_NORMAL = 0,
    PlayerMode_AIRBOARD = 1111,
    PlayerMode_ALTERNATE = 2222
  };

// OriginalDS:03d8 has four identical64-byte periods.
static const u8 g_AIRBOARD_BOB[64] =
  {
    7,7,7,7,7,7,7,6,6,6,6,5,5,5,4,4,
    3,3,3,2,2,1,1,1,1,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,1,1,1,1,2,2,3,3,
    3,4,4,5,5,5,6,6,6,6,7,7,7,7,7,7
  };

// Native water compares the full body TOP, not a mid-body buoyancy surrogate.


// Run-owned inventory survives scene entries; motion and abilities are scene-local.
static int g_AMMO[5];
static int g_WEAPON = -1;
static int g_WEAPON_SELECT_FAILED;
static int g_DUCKING;
static int g_FIRE_SPEED;
static int sEnergy = PLAYER_MAX_ENERGY;
static u32 sPrevButtons;
static int g_JUMP_EDGE_PENDING;
static int g_FIRE_HELD;
static u16 g_NATIVE_MODE;
static int g_JUMP_BOOST;
// DOS e1f0: set by a jump, cleared only by springs, launches and damage.
static int g_JUMP_ACTIVE;
static s32 g_JUMP_VELOCITY;
static u32 g_MOTION_TICK;
static u32 g_ANIMATION_PHASE;
static u32 g_PUSH_TICKS;
static int g_JUMP_STYLE = PlayerPose_DEFAULT_JUMP_STYLE;
static int g_STAR_STEPS;
static int g_BIRD;
static int g_BIRD_FLEE;
static int g_BIRD_FIRE;
static s32 g_BIRD_X;
static s32 g_BIRD_Y;
static s32 g_BIRD_DX;
static s32 g_BIRD_DY;
static s32 g_CHECKPOINT_X;
static s32 g_CHECKPOINT_Y;
static Player *g_PLAYER;
static u32 g_ABILITY_PHASE;

static void _step_weapons(Player *p_, u32 buttons_);
static void _step_bird(Player *p_, Level *lv_);
static void _fall_back_weapon(void);
static void _cycle_weapon(void);
static void _draw_ability(IndexedCelList *list_, u16 anim_, s32 x_, s32 y_,
                          s32 cam_x_, s32 cam_y_, u32 phase_);
static void _draw_orbit(IndexedCelList *list_, s32 cam_x_, s32 cam_y_);
static void _fire_weapon(Player *p_, u32 buttons_);
static int _player_normal_slot(const Player *p_, const Level *lv_, u32 buttons_);
static void _follow_bird(Player *p_, Level *lv_);

static int sShield;
static int sFastFeet;
static int g_BUBBLE_SHIELD;
static int g_HURT_STUN;
static int g_HURT_FACING;
static int g_HURT_THIS_FRAME;
static int g_RESTORING;
static int g_FINAL_DEATH_POSE;
static int g_STATUS_AIRBORNE;
static u16 g_HURT_FLASH;
static int g_HURT_DRAW_FLASH;
static int g_NATIVE_DRAW_BOARD;
static s32 g_NATIVE_DRAW_TOP;
static u16 g_CURRENT_ANIMATION;
static u8 g_CURRENT_FRAME;
static u16 g_NATIVE_QUARTER_X;
static u16 g_NATIVE_DRAW_ANIMATION;
static u8 g_NATIVE_DRAW_FRAME;
static u8 g_NATIVE_DRAW_VALID;
static s32 g_NATIVE_DRAW_LEFT;
static u16 g_DEATH_FRAME;
static u16 g_DEATH_DRAW_FRAME;
static u32 g_STATUS_TICK;
static u32 g_EFFECTS_TICK;
static int g_NATIVE_HEAD_OPEN;
static int g_NATIVE_DEEP_OPEN;
static int g_NATIVE_LOW_OPEN;
static int g_NATIVE_LEFT_LEDGE;
static int g_NATIVE_RIGHT_LEDGE;
static int g_NATIVE_NOCLIP;
static int g_NATIVE_ENV_ACTIVE;
static EventPlayerEnvironment g_NATIVE_ENV;
static u16 g_LAST_FIRE_TICK;
// DS:3646 survives level loads and also phases gravity on the next level.
static u16 g_LAST_JUMP_TICK;
static int g_WEAPON_EDGE_PENDING;
static u32 g_NATIVE_BUTTONS;
static int g_FIRED_THIS_TICK;
static int g_FIRE_EDGE_PENDING;
static int g_NATIVE_SWIM_STROKE;


// Native e202 is refreshed by the death animation; lives change only at its terminal.

static int sLives = PLAYER_START_LIVES;
static int sDying;
static u8 sDieTimer;
static int sInvuln;
static int sGameOver;

static s32 sLastFacing = 1;


/* Controller edges belong to simulation, not redraws of a frozen scene. */
#define PLAYER_JUMP_EDGE(prev, cur) ((((prev) & ControlA) == 0) && \
                                     (((cur) & ControlA) != 0))

static
int
_player_energy_limit(void)
{
  int difficulty = MenuChosenDifficulty();

  return ((difficulty == 0) ? 32 : ((difficulty == 1) ? 24 : 16));
}


static
s32
_player_live_draw_top(void)
{
  s32 top = (FIXTOI(g_PLAYER->y) - PLAYER_BODY_HEIGHT);

  g_NATIVE_DRAW_BOARD = ((g_NATIVE_MODE == PlayerMode_AIRBOARD) &&
                        (!gLevel.hasWater || (ITOFIX(top) < gLevel.waterY)));
  if(g_NATIVE_DRAW_BOARD)
    {
      top -= g_AIRBOARD_BOB[(g_STATUS_TICK & 63U)];
      if(top < 0)
        top = 0;
    }
  return top;
}


static
void
_player_apply_anim_bank(u32 bank_)
{
  const u8 *source;
  u32 i;

  assert(bank_ < PANIM_BANK_COUNT);
  assert(gLevel.playerAnimBanks != NULL);
  assert(gLevel.nSlots == MAX_PANIM_SLOTS);
  source = (gLevel.playerAnimBanks + bank_ * MAX_PANIM_SLOTS * 2U);
  for(i = 0; i < MAX_PANIM_SLOTS; i++)
    gLevel.slotAnim[i] = (u16)(((u16)source[(i * 2U)] << 8) |
                             source[(i * 2U) + 1U]);
}


void
player_begin_run(void)
{
  int i;

  for(i = 0; i < 5; i++)
    g_AMMO[i] = 0;

  g_WEAPON = -1;
  g_FIRE_SPEED = 0;
  g_JUMP_BOOST = 0;
  g_BIRD = 0;
  sEnergy = _player_energy_limit();
  sLives = PLAYER_START_LIVES;
  sShield = 0;
  sFastFeet = 0;
  g_BUBBLE_SHIELD = 0;
  g_NATIVE_MODE = PlayerMode_NORMAL;
}


void PlayerInit(Player *p, s32 tileX, s32 tileY)
{
    p->x = ITOFIX((tileX * TILE_SIZE) + 16);
    p->y = ITOFIX(tileY * TILE_SIZE);
    p->dx = 0;
    p->dy = 0;
    p->facing = 1;
    p->onGround = 0;
    p->anim = PA_RSTAND;
    g_PLAYER = p;
    g_CHECKPOINT_X = p->x;
    g_CHECKPOINT_Y = p->y;
    g_NATIVE_MODE = PlayerMode_NORMAL;
    sShield = 0;
    g_BUBBLE_SHIELD = 0;
    sFastFeet = 0;
    sLastFacing = 1;
    g_JUMP_BOOST = 0;
    g_JUMP_VELOCITY = 0;
    g_MOTION_TICK = 0;
    g_STATUS_TICK = 0;
    g_EFFECTS_TICK = 0;
    g_PUSH_TICKS = 0;
    g_JUMP_STYLE = PlayerPose_DEFAULT_JUMP_STYLE;
    g_STAR_STEPS = 0;
    g_BIRD_FLEE = 0;
    g_BIRD_FIRE = 0;
    g_BIRD_X = p->x;
    g_BIRD_Y = (p->y - (64 * FIX_SCALE));
    g_BIRD_DX = 0;
    g_BIRD_DY = 0;
    g_ABILITY_PHASE = 0;
    g_FIRE_HELD = 0;

    /* Scene entry preserves run-owned inventory, health and lives. */
    sPrevButtons = 0;
    g_JUMP_EDGE_PENDING = 0;
    sDying = 0;
    sDieTimer = 0;
    sInvuln = 0;
    sGameOver = 0;
    g_HURT_STUN = 0;
    g_HURT_FACING = 1;
    g_HURT_THIS_FRAME = 0;
    g_HURT_FLASH = 0;
    g_HURT_DRAW_FLASH = 0;
    g_NATIVE_DRAW_BOARD = 0;
    g_NATIVE_DRAW_TOP = (FIXTOI(p->y) - PLAYER_BODY_HEIGHT);
    g_NATIVE_DRAW_VALID = 0;
    player_commit_native_position();
    g_DEATH_FRAME = 0;
    g_DEATH_DRAW_FRAME = 0;
    g_RESTORING = 0;
    g_FINAL_DEATH_POSE = 0;
    g_STATUS_AIRBORNE = 0;
    g_NATIVE_HEAD_OPEN = 1;
    g_NATIVE_DEEP_OPEN = 1;
    g_NATIVE_LOW_OPEN = 1;
    g_NATIVE_LEFT_LEDGE = 0;
    g_NATIVE_RIGHT_LEDGE = 0;
    g_NATIVE_NOCLIP = 0;
    g_NATIVE_ENV_ACTIVE = 0;
    g_LAST_FIRE_TICK = 0;
    g_WEAPON_EDGE_PENDING = 0;
    g_NATIVE_BUTTONS = 0;
    g_FIRED_THIS_TICK = 0;
    g_FIRE_EDGE_PENDING = 0;
    g_NATIVE_SWIM_STROKE = 0;
    BulletsShutdown();
}

// Native5:4556 resets inventory now, but Level restores the checkpoint31 ticks later.
static
void
_player_begin_restore(Player *p_)
{
    int i;

    for(i = 0; i < 5; i++)
      g_AMMO[i] = 0;
    g_WEAPON = -1;
    g_FIRE_SPEED = 0;
    p_->facing = 1;
    sLastFacing = 1;
    sShield = 0;
    g_BUBBLE_SHIELD = 0;
    sFastFeet = 0;
    sDying = 0;
    sInvuln = 0;
    g_RESTORING = 1;
    sEnergy = _player_energy_limit();
    _player_apply_anim_bank(0);
    if(g_NATIVE_MODE == PlayerMode_AIRBOARD)
      g_NATIVE_MODE = PlayerMode_NORMAL;
    g_JUMP_EDGE_PENDING = 0;
    g_JUMP_BOOST = 0;
    g_PUSH_TICKS = 0;
    g_STAR_STEPS = 0;
    g_BIRD = 0;
    g_BIRD_FLEE = 0;
    g_FIRE_HELD = 0;
    g_FIRE_EDGE_PENDING = 0;
    g_HURT_STUN = 0;
    g_HURT_FLASH = 0;
    g_HURT_THIS_FRAME = 0;
    g_WEAPON_EDGE_PENDING = 0;
    g_NATIVE_ENV_ACTIVE = 0;
    kprintf("player: respawn, %d lives left\n", sLives);
}


void
player_restore_checkpoint(void)
{
  assert((g_PLAYER != NULL) && g_RESTORING);
  g_PLAYER->x = g_CHECKPOINT_X;
  g_PLAYER->y = g_CHECKPOINT_Y;
  player_commit_native_position();
  g_RESTORING = 0;
  sInvuln = PlayerLife_HURT_PROTECTION;
  g_HURT_FLASH = PlayerLife_HURT_FLASH;
}


void
player_restore_teleport(s32 native_left_pixels_, s32 native_top_pixels_)
{
  assert(g_PLAYER != NULL);
  g_PLAYER->x = ITOFIX((native_left_pixels_ + PLAYER_BODY_HALF_WIDTH));
  g_PLAYER->y = ITOFIX((native_top_pixels_ + PLAYER_BODY_HEIGHT));
  player_commit_native_position();
  sInvuln = PlayerLife_HURT_PROTECTION;
  g_STAR_STEPS = 0;
  g_HURT_FLASH = PlayerLife_HURT_FLASH;
}


int
player_is_restoring(void)
{
  return g_RESTORING;
}

static
int
_player_probe(s32 quarter_offset_, s32 y_offset_)
{
  return native_mask_passable((u16)(g_NATIVE_QUARTER_X + quarter_offset_),
                              (u16)((FIXTOI(g_PLAYER->y) - PLAYER_BODY_HEIGHT) +
                                    y_offset_));
}


static
int
_player_grid_122(s32 quarter_offset_, s32 y_offset_)
{
  u16 xq = (u16)(g_NATIVE_QUARTER_X + quarter_offset_);
  u16 y = (u16)((FIXTOI(g_PLAYER->y) - PLAYER_BODY_HEIGHT) + y_offset_);
  u16 offset = (u16)(((xq >> 3) << 7) + ((y >> 5) << 1));
  u32 cell = (offset >> 1);
  u32 column = (cell >> 6);
  u32 row = (cell & 63U);

  if(cell >= ((u32)gLevel.lw * gLevel.lh))
    return 0;
  return ((gLevel.grid[((((row * gLevel.lw) + column) * 2U) + 1U)] & 127U) == 122U);
}


static
void
_player_sample_environment(Player *p_)
{
  EventPlayerEnvironment environment;
  int left = _player_probe(3, 31);
  int right = _player_probe(5, 31);
  int active;
  s32 native_left;

  g_NATIVE_LEFT_LEDGE = (left && _player_probe(3, 40));
  g_NATIVE_RIGHT_LEDGE = (right && _player_probe(5, 40));
  g_STATUS_AIRBORNE = (left && right && !EventNativePlayerSupported());
  g_NATIVE_LOW_OPEN = (g_STATUS_AIRBORNE &&
                       _player_probe(3, 34) && _player_probe(5, 34));
  g_NATIVE_DEEP_OPEN = (g_STATUS_AIRBORNE &&
                        _player_probe(3, 40) && _player_probe(5, 40));
  g_NATIVE_HEAD_OPEN = (_player_probe(5, 0) && _player_probe(3, 0));
  g_NATIVE_NOCLIP = ((FIXTOI(p_->y) > PLAYER_BODY_HEIGHT) &&
                     (_player_grid_122(0, 0) || _player_grid_122(7, 0) ||
                      _player_grid_122(0, 30) || _player_grid_122(7, 30)));
  if(g_NATIVE_NOCLIP)
    g_NATIVE_HEAD_OPEN = 1;
  active = EventNativePlayerEnvironment(FIXTOI(p_->x), FIXTOI(p_->y),
                                        g_STATUS_AIRBORNE, &environment);
  if(!active && g_NATIVE_ENV_ACTIVE && (g_NATIVE_ENV.dy < 0))
    {
      g_NATIVE_HEAD_OPEN = 1;
      g_JUMP_ACTIVE = 0;
      p_->dy = ITOFIX((g_NATIVE_ENV.dy * 4));
    }

  g_NATIVE_ENV_ACTIVE = active;
  if(active)
    {
      g_NATIVE_ENV = environment;
      if(environment.align)
        {
          native_left = ((u16)((FIXTOI(p_->x) - PLAYER_BODY_HALF_WIDTH) + 16) &
                         65504U);
          p_->x = ITOFIX((native_left + PLAYER_BODY_HALF_WIDTH));
          player_commit_native_position();
        }
    }

  p_->onGround = !g_STATUS_AIRBORNE;
}


static
void
_player_apply_environment(Player *p_, u32 buttons_, u32 pre_tick_)
{
  int opposed_x;
  int opposed_y;

  if(!g_NATIVE_ENV_ACTIVE)
    return;
  if(g_NATIVE_ENV.direct)
    {
      p_->dx = ITOFIX(g_NATIVE_ENV.dx);
      p_->dy = ITOFIX(g_NATIVE_ENV.dy);
      return;
    }

  opposed_x = ((g_NATIVE_ENV.dx > 0) ? ((buttons_ & ControlLeft) != 0U) :
                                      ((buttons_ & ControlRight) != 0U));
  opposed_y = ((g_NATIVE_ENV.dy > 0) ? ((buttons_ & ControlUp) != 0U) :
                                      ((buttons_ & ControlDown) != 0U));
  if((g_NATIVE_ENV.dx != 0) &&
     (opposed_x ? ((pre_tick_ & 7U) == 0U) :
      ((g_NATIVE_ENV.dx > 0) ? (p_->dx < ITOFIX(g_NATIVE_ENV.dx)) :
                              (p_->dx > ITOFIX(g_NATIVE_ENV.dx)))))
    p_->dx += ITOFIX((g_NATIVE_ENV.dx > 0) ? 1 : -1);
  if((g_NATIVE_ENV.dy != 0) &&
     (opposed_y ? ((pre_tick_ & 7U) == 0U) :
      ((g_NATIVE_ENV.dy > 0) ? (p_->dy < ITOFIX(g_NATIVE_ENV.dy)) :
                              (p_->dy > ITOFIX(g_NATIVE_ENV.dy)))))
    p_->dy += ITOFIX((g_NATIVE_ENV.dy > 0) ? 1 : -1);
}


static
int
_player_live_animation_slot(void)
{
  if(g_HURT_STUN && (g_NATIVE_MODE == PlayerMode_NORMAL))
    return (g_HURT_FACING < 0) ? PlayerPose_LHURT : PlayerPose_RHURT;
  if(gLevel.hasWater &&
     ((g_PLAYER->y - (PLAYER_BODY_HEIGHT * FIX_SCALE)) > gLevel.waterY))
    return (g_PLAYER->facing < 0) ? 26 : 27;
  if(g_NATIVE_MODE == PlayerMode_AIRBOARD)
    return ((g_HURT_STUN ? g_HURT_FACING : g_PLAYER->facing) < 0) ? 16 : 17;
  return g_PLAYER->anim;
}


void
player_resolve_native_pose(void)
{
  int slot;
  int length;

  assert(g_PLAYER != NULL);
  if(!EventNativeAccelerationGate() && !g_FIRED_THIS_TICK)
    return;
  g_PLAYER->anim = (u8)_player_normal_slot(g_PLAYER, &gLevel, g_NATIVE_BUTTONS);
  slot = _player_live_animation_slot();
  assert((slot >= 0) && ((u32)slot < gLevel.nSlots));
  //5:875f resolves the byte ANIM once, after actors and before carrier/camera.
  g_CURRENT_ANIMATION = (u8)gLevel.slotAnim[slot];
  length = EventAnimLength(g_CURRENT_ANIMATION);
  g_CURRENT_FRAME = ((length > 0) ?
                     (u8)(g_ANIMATION_PHASE % (u32)length) : 0);
}


void
player_end_native_level(void)
{
  //5:8f8a/8f99, including the cold source's initially zero-resolved ANIM.
  g_CURRENT_ANIMATION = 1;
  g_CURRENT_FRAME = 0;
  g_NATIVE_DRAW_VALID = 0;
}


static
void
_player_snapshot_native_draw(void)
{
  u32 phase;
  u32 slot;
  int length;

  g_NATIVE_DRAW_LEFT = (FIXTOI(g_PLAYER->x) - PLAYER_BODY_HALF_WIDTH);
  g_NATIVE_DRAW_TOP = _player_live_draw_top();
  g_NATIVE_DRAW_ANIMATION = g_CURRENT_ANIMATION;
  g_NATIVE_DRAW_FRAME = g_CURRENT_FRAME;
  if(g_RESTORING || g_FINAL_DEATH_POSE || (sDying && !g_HURT_STUN))
    {
      slot = (u32)((g_PLAYER->facing < 0) ? PA_LDIE : PA_RDIE);
      assert(slot < gLevel.nSlots);
      g_NATIVE_DRAW_ANIMATION = gLevel.slotAnim[slot];
      length = EventAnimLength(g_NATIVE_DRAW_ANIMATION);
      phase = ((g_RESTORING || g_FINAL_DEATH_POSE) ?
               ((length > 0) ? (u32)(length - 1) : 0U) : g_DEATH_FRAME);
      if((length > 0) && (phase >= (u32)length))
        phase = (u32)(length - 1);
      g_NATIVE_DRAW_FRAME = (u8)phase;
    }
  g_NATIVE_DRAW_VALID = (EventAnimLength(g_NATIVE_DRAW_ANIMATION) > 0);
}


static
u32
_player_death_length(void)
{
  u32 slot;
  int length;

  assert(g_PLAYER != NULL);
  slot = (u32)((g_PLAYER->facing < 0) ? PA_LDIE : PA_RDIE);
  assert(slot < gLevel.nSlots);
  length = EventAnimLength(gLevel.slotAnim[slot]);
  assert(length > 0);
  return (u32)length;
}




static
void
_player_finish_death(void)
{
  assert(sDying && (sDieTimer == 0));
  sLives = (s16)(u16)(sLives - 1);
  sDying = 0;
  if(sLives < 0)
    {
      g_FINAL_DEATH_POSE = 1;
      g_NATIVE_MODE = PlayerMode_NORMAL;
      sGameOver = 1;
      return;
    }

  _player_begin_restore(g_PLAYER);
}


static
void
_player_death_pose_tick(u32 post_tick_)
{
  if(g_HURT_STUN)
    {
      g_DEATH_FRAME = 0;
      g_DEATH_DRAW_FRAME = 0;
      sDieTimer = PlayerLife_DEATH_REFRESH;
      return;
    }
  //5:4086 draws3630 before5:40af advances it on the POSTtick gate.
  g_DEATH_DRAW_FRAME = g_DEATH_FRAME;

  if((post_tick_ & PlayerLife_DEATH_FRAME_MASK) == 0U)
    g_DEATH_FRAME++;
  sDieTimer = ((g_DEATH_FRAME >= _player_death_length()) ?
               1 : PlayerLife_DEATH_REFRESH);
}


static
void
_player_death_counter_tick(void)
{
  assert(sDying && (sDieTimer > 0));
  sDieTimer--;
  if(g_STATUS_AIRBORNE)
    g_PLAYER->y += FIX_SCALE;
  if(FIXTOI(g_PLAYER->y) > (PlayerLife_TOP_LIMIT + PLAYER_BODY_HEIGHT))
    {
      g_PLAYER->y = ITOFIX((PlayerLife_TOP_LIMIT + PLAYER_BODY_HEIGHT));
      sDieTimer = 0;
    }

  if(sDieTimer == 0)
    _player_finish_death();
}


void
player_step_native_status(void)
{
  static const u8 divisors[16] =
    {5, 5, 5, 4, 4, 4, 3, 3, 3, 2, 2, 2, 2, 1, 1, 1};
  s32 speed;
  int length;

  while(g_STATUS_TICK != g_MOTION_TICK)
    {
      g_STATUS_TICK++;
      //5:3da6 advances the WORD c536 on POSTtick, before every status branch.
      speed = FIXTOI((g_PLAYER->dx < 0) ? -g_PLAYER->dx : g_PLAYER->dx);
      if(speed > 15)
        speed = 15;
      if(((u16)g_STATUS_TICK % divisors[speed]) == 0)
        g_ANIMATION_PHASE = (u16)(g_ANIMATION_PHASE + 1U);
      length = EventAnimLength(g_CURRENT_ANIMATION);
      g_CURRENT_FRAME = ((length > 0) ?
                         (u8)(g_ANIMATION_PHASE % (u32)length) : 0);
      _player_snapshot_native_draw();
      g_HURT_DRAW_FLASH =
        (!sDying && !g_RESTORING && !g_FINAL_DEATH_POSE &&
         (g_HURT_THIS_FRAME || ((g_HURT_FLASH > 0) && !g_HURT_STUN)) &&
         (sEnergy < _player_energy_limit()) && (((u16)g_STATUS_TICK % 6U) >= 3U));
      if(g_RESTORING || g_FINAL_DEATH_POSE)
        continue;
      if(sDying)
        _player_death_pose_tick(g_STATUS_TICK);
      if(g_HURT_FLASH > 0)
        {
          g_HURT_FLASH--;
          if(g_HURT_FLASH < PlayerLife_HURT_CLEAR)
            g_HURT_STUN = 0;
        }

      if((sFastFeet > 0) && (sFastFeet < PlayerLife_FAST_FEET_SENTINEL))
        sFastFeet--;
      g_HURT_THIS_FRAME = 0;
      if(sEnergy < 0)
        {
          sEnergy = 0;
          if(!sDying)
            {
              sDying = 1;
              g_DEATH_FRAME = 0;
              g_DEATH_DRAW_FRAME = 0;
              sDieTimer = PlayerLife_DEATH_REFRESH;
            }
        }

      if(sDying)
        _player_death_counter_tick();
    }
}


void
player_step_native_effects(void)
{
  while(g_EFFECTS_TICK != g_MOTION_TICK)
    {
      g_EFFECTS_TICK++;
      if(sInvuln > 0)
        sInvuln--;
      if(g_STAR_STEPS > 0)
        g_STAR_STEPS--;
      if(sShield > 0)
        g_BUBBLE_SHIELD = 0;
      g_ABILITY_PHASE++;
    }
}


// Original5:76c2 consumes the same10:1941 stream as actors and projectiles.
static
int
_player_jump_style(s32 dx_)
{
  s32 speed = ((dx_ < 0) ? -dx_ : dx_);

  if(sFastFeet > 0)
    return 1;
  if(speed < (PlayerPose_WALK_RUN_SPEED * FIX_SCALE))
    return PlayerPose_DEFAULT_JUMP_STYLE;
  return (int)native_actor_random(PlayerPose_RANDOM_LIMIT);
}


static
int
_player_airborne_slot(const Player *p_)
{
  s32 speed = ((p_->dx < 0) ? -p_->dx : p_->dx);

  // Native 5:8581..85f6 distinguishes jump, random spin, Fast Feet and forced ascent.
  if(p_->dy < 0)
    {
      if(!g_JUMP_ACTIVE)
        return ((p_->facing < 0) ? PlayerPose_LRISE : PlayerPose_RRISE);
      if(g_JUMP_STYLE < PlayerPose_SPIN_LIMIT)
        return ((p_->facing < 0) ? PA_LSPIN : PA_RSPIN);
      if(sFastFeet > 0)
        return ((p_->facing < 0) ? PA_LRUN : PA_RRUN);
      return ((p_->facing < 0) ? PA_LJUMP : PA_RJUMP);
    }

  // Native 5:8624 uses >5, not the grounded walk/run threshold of >=4.
  if(speed > (PlayerPose_FALL_RUN_SPEED * FIX_SCALE))
    return ((p_->facing < 0) ? PA_LRUN : PA_RRUN);
  return ((p_->facing < 0) ? PA_LFALL : PA_RFALL);
}


static
int
_player_walk_slot(const Player *p_, const Level *lv_)
{
  s32 edge;
  s32 top;
  s32 speed = ((p_->dx < 0) ? -p_->dx : p_->dx);
  int slot = ((p_->facing < 0) ? PA_LWALK : PA_RWALK);

  if(speed >= (PlayerPose_WALK_RUN_SPEED * FIX_SCALE))
    return ((p_->facing < 0) ? PA_LRUN : PA_RRUN);
  if(p_->dx != 0)
    return ((p_->facing < 0) ? PA_LWALK : PA_RWALK);

  // Native head-side points use full32-pixel right edge and latched quarters.
  edge = (((FIXTOI(p_->x) - PLAYER_BODY_HALF_WIDTH) & ~3) +
          ((p_->facing < 0) ? 0 : 32));
  top = (FIXTOI(p_->y) - PLAYER_BODY_HEIGHT);
  if(native_mask_passable((u16)(edge / 4), (u16)(top + 8)) &&
     native_mask_passable((u16)(edge / 4), (u16)(top + 18)))
    {
      if(g_PUSH_TICKS > PlayerPose_PUSH_DELAY_TICKS)
        slot = ((p_->facing < 0) ? PlayerPose_LPUSH : PlayerPose_RPUSH);
      g_PUSH_TICKS = (u16)(g_PUSH_TICKS + 1U);
      if((g_PUSH_TICKS & 63U) == PlayerPose_PUSH_DELAY_TICKS)
        sfx_play_original_at(lv_->nativeEnvironment[PlayerSound_PUSH_OFFSET],
                             ((p_->facing > 0) ? PlayerSound_RIGHT_SCREEN_X :
                                                PlayerSound_LEFT_SCREEN_X));
    }

  return slot;
}


static
int
_player_idle_slot(const Player *p_, const Level *lv_)
{
  int ledge = ((p_->facing < 0) ? g_NATIVE_LEFT_LEDGE : g_NATIVE_RIGHT_LEDGE);

  (void)lv_;
  if(EventNativePlayerSupported())
    ledge = ((EventNativePlayerSupportEdge() * p_->facing) > 0);
  if(ledge)
    return ((p_->facing < 0) ? PlayerPose_LLEDGE : PlayerPose_RLEDGE);
  return ((p_->facing < 0) ? PA_LSTAND : PA_RSTAND);
}


// Native 1:1734 loads DS.e478 from LANM's level-animation byte9, not motion state.
static
int
_player_normal_slot(const Player *p_, const Level *lv_, u32 buttons_)
{
  int held = ((buttons_ & (ControlLeft | ControlRight)) != 0U);
  int fly_variant = (lv_->abilityAnim[PlayerPose_VARIANT_INDEX] == PlayerPose_VARIANT_FLY);
  int slot;
  u32 tick = (u16)(g_MOTION_TICK - 1U);

  assert((p_->facing == -1) || (p_->facing == 1));

  if(!held || (buttons_ & ControlC))
    g_PUSH_TICKS = 0;
  if(held && !g_NATIVE_DEEP_OPEN)
    {
      // Native 5:8417/84ed: a reversal follows velocity, not the newly held facing.
      if((p_->facing > 0) && (p_->dx < 0))
        return (fly_variant ? PlayerPose_LFLY_COAST : PlayerPose_LREVERSE);
      if((p_->facing < 0) && (p_->dx > 0))
        return (fly_variant ? PlayerPose_RFLY_COAST : PlayerPose_RREVERSE);
      return _player_walk_slot(p_, lv_);
    }
  if(g_NATIVE_SWIM_STROKE)
    return ((p_->facing < 0) ? 26 : 27);
  if((p_->dx == 0) && (LevelNativePlayerLook() != 0))
    {
      if(LevelNativePlayerLook() < 0)
        return 24;
      if((u16)(g_LAST_FIRE_TICK + 8U) > tick)
        return ((p_->facing < 0) ? 8 : 9);
      return 25;
    }
  if((p_->dy < 0) && g_STATUS_AIRBORNE)
    return _player_airborne_slot(p_);
  if((buttons_ & ControlDown) && !g_STATUS_AIRBORNE)
    return ((p_->facing < 0) ? 8 : 9);
  if(g_STATUS_AIRBORNE && g_NATIVE_DEEP_OPEN)
    return _player_airborne_slot(p_);

  if(p_->dx < 0)
    slot = (fly_variant ? PlayerPose_LFLY_COAST : PlayerPose_LCOAST);
  else if(p_->dx > 0)
    slot = (fly_variant ? PlayerPose_RFLY_COAST : PlayerPose_RCOAST);
  else
    slot = _player_idle_slot(p_, lv_);
  //5:8737 applies firing ONLY after the final idle/coasting branches, never air/walk.
  if((tick > g_LAST_FIRE_TICK) && (tick < (u16)(g_LAST_FIRE_TICK + 8U)))
    slot = ((p_->facing < 0) ? 6 : 7);
  return slot;
}



static
int
_player_coast_step(const Level *lv_, int water_, u32 tick_)
{
  if(water_)
    return ((tick_ & 1U) == 0U);
  if(lv_->abilityAnim[PlayerPose_VARIANT_INDEX] == 1)
    return ((tick_ & 7U) == 0U);
  return ((tick_ & 3U) == 0U);
}


// 5:705f..72bb handles left and then right. Friction applies against any motion
// the held direction does not match, so turning around brakes twice.
static
void
_player_input_horizontal(Player *p_, const Level *lv_, u32 buttons_, u32 tick_)
{
  int water = (lv_->hasWater &&
                ((p_->y - ITOFIX(PLAYER_BODY_HEIGHT)) > lv_->waterY));
  int ice = (lv_->abilityAnim[PlayerPose_VARIANT_INDEX] == 1);
  int held = 0;
  int direction;
  u32 mask;

  if((buttons_ & ControlLeft) && !(buttons_ & ControlRight))
    held = -1;
  if((buttons_ & ControlRight) && !(buttons_ & ControlLeft))
    held = 1;
  for(direction = -1; direction <= 1; direction += 2)
    {
      if(held != direction)
        {
          if(((p_->dx * direction) > 0) && _player_coast_step(lv_, water, tick_))
            p_->dx -= ITOFIX(direction);
          continue;
        }

      p_->facing = direction;
      if((p_->dx == 0) && (water || (sFastFeet == 0)))
        p_->dx = ITOFIX(direction);
      else if(sFastFeet > 0)
        p_->dx += ITOFIX((direction * EventNativeAccelerationGate()));
      else
        {
          mask = (water ? 15U : 7U);
          if(!water && ((p_->dx * direction) < 0))
            mask = (ice ? 3U : 1U);
          if((tick_ & mask) == 0U)
            p_->dx += ITOFIX(direction);
        }
    }
}


static
void
_player_input_jump(Player *p_, const Level *lv_, u32 buttons_, u32 tick_)
{
  s32 top = (FIXTOI(p_->y) - PLAYER_BODY_HEIGHT);
  int water = (lv_->hasWater && (ITOFIX(top) > lv_->waterY));
  int pressed = ((buttons_ & ControlA) != 0U);
  int launch = 0;
  int deep = (water && (ITOFIX((top - 10)) > lv_->waterY));

  if(g_NATIVE_MODE == PlayerMode_AIRBOARD)
    {
      if(buttons_ & ControlDown)
        p_->dy = ITOFIX((sFastFeet > 0) ? 4 : 2);
      else if(!(buttons_ & ControlUp))
        p_->dy = 0;
      if((buttons_ & ControlUp) && g_NATIVE_HEAD_OPEN)
        p_->dy = ITOFIX((sFastFeet > 0) ? -4 : -2);
    }
  else if(buttons_ & ControlDown)
    {
      p_->dy = (g_STATUS_AIRBORNE ? (p_->dy + FIX_SCALE) : 0);
      g_DUCKING = !g_STATUS_AIRBORNE;
    }

  if((p_->dy >= 0) && !water && g_NATIVE_HEAD_OPEN && !g_NATIVE_LOW_OPEN &&
     ((pressed && (g_NATIVE_MODE == PlayerMode_NORMAL)) || g_JUMP_EDGE_PENDING))
    launch = 1;
  else if(deep && g_JUMP_EDGE_PENDING)
    launch = 2;
  else if(water && g_NATIVE_HEAD_OPEN && g_JUMP_EDGE_PENDING)
    launch = 1;
  if(launch)
    {
      g_JUMP_VELOCITY = ITOFIX((-11 - g_JUMP_BOOST));
      if(sFastFeet > 0)
        g_JUMP_VELOCITY -= ITOFIX(2);
      if(!water)
        g_JUMP_VELOCITY -= ITOFIX((FIXTOI((p_->dx < 0) ? -p_->dx : p_->dx) / 2));
      else if(launch == 2)
        g_JUMP_VELOCITY = ITOFIX((FIXTOI(g_JUMP_VELOCITY) / 3));
      g_JUMP_STYLE = (water ? PlayerPose_DEFAULT_JUMP_STYLE :
                              _player_jump_style(p_->dx));
      g_JUMP_ACTIVE = 1;
      g_NATIVE_SWIM_STROKE = (launch == 2);
      if(!water && ((u16)(tick_ - g_LAST_JUMP_TICK) > 7U))
        sfx_play_original(lv_->nativeEnvironment[PlayerSound_JUMP_OFFSET]);
      g_LAST_JUMP_TICK = (u16)tick_;
    }

  // 5:77e1..7847: under water a released jump fades on every fourth tick only.
  if(g_JUMP_ACTIVE && (g_JUMP_VELOCITY < 0) && !pressed &&
     (!water || ((tick_ & 3U) == 0U)))
    g_JUMP_VELOCITY += FIX_SCALE;
  g_JUMP_EDGE_PENDING = 0;
}


// Native motion uses the old side probe, one full DX write, then slope correction.
// Carrier displacement retains its separately defined swept-pixel contract.
static
int
_player_open_at(s32 left_, s32 top_, s32 xq_, s32 y_)
{
  return native_mask_passable((u16)(((u16)left_ >> 2) + xq_),
                              (u16)(top_ + y_));
}


// 5:6b05..6b52 raises the boosted top speed with the difficulty.
static
int
_player_top_speed(void)
{
  int difficulty = MenuChosenDifficulty();

  if(difficulty == 0)
    return 8;
  return ((difficulty == 1) ? 10 : 12);
}


static
void
_player_native_horizontal(Player *p_, int water_)
{
  s32 dx = FIXTOI(p_->dx);
  s32 left = (FIXTOI(p_->x) - PLAYER_BODY_HALF_WIDTH);
  s32 top = (FIXTOI(p_->y) - PLAYER_BODY_HEIGHT);
  s32 side;
  s32 leading;
  s32 speed;
  s32 i;
  s32 limit;

  if(dx == 0)
    return;
  side = ((dx < 0) ? 0 : 8);
  if(((dx < 0) && (left <= 0)) ||
     (!_player_open_at(left, top, side, 6) &&
      !_player_open_at(left, top, side, 18)))
    {
      p_->dx = 0;
      return;
    }

  if(water_)
    limit = ((sFastFeet || g_NATIVE_ENV_ACTIVE) ? 4 : 2);
  else
    limit = ((sFastFeet || g_NATIVE_ENV_ACTIVE) ? _player_top_speed() : 6);
  if(dx < -limit)
    dx = -limit;
  if(dx > limit)
    dx = limit;
  left = (s16)(u16)(left + dx);
  speed = ((dx < 0) ? -dx : dx);
  leading = ((dx < 0) ? 0 : 7);
  if(_player_open_at(left, top, leading, 30))
    {
      if((g_JUMP_VELOCITY >= 0) && (g_NATIVE_MODE == PlayerMode_NORMAL) &&
         !_player_open_at(left, top, ((dx < 0) ? 4 : 3), (32 + speed)))
        {
          for(i = 0; i < speed; i++)
            {
              if(!_player_open_at(left, top, ((dx < 0) ? 3 : 4), 32))
                break;
              top++;
            }
        }
    }
  else
    {
      if((g_NATIVE_MODE != PlayerMode_AIRBOARD) || g_NATIVE_NOCLIP ||
         _player_open_at(left, top, leading, (-speed - 1)))
        top -= speed;
      if(top < 0)
        top = 0;
      if(!sFastFeet && (speed > 5))
        dx = ((dx < 0) ? -5 : 5);
    }

  if(left < 0)
    left = 0;
  if(left > 8160)
    left = 8160;
  p_->x = ITOFIX((left + PLAYER_BODY_HALF_WIDTH));
  p_->y = ITOFIX((top + PLAYER_BODY_HEIGHT));
  p_->dx = ITOFIX(dx);
}


static
void
_player_native_vertical(Player *p_)
{
  s32 dy = FIXTOI(p_->dy);
  s32 left = (FIXTOI(p_->x) - PLAYER_BODY_HALF_WIDTH);
  s32 top = (FIXTOI(p_->y) - PLAYER_BODY_HEIGHT);
  s32 speed = ((dy < 0) ? -dy : dy);
  s32 direction = ((dy < 0) ? -1 : 1);
  s32 i;

  if(dy == 0)
    return;
  if(dy < 0)
    p_->onGround = 0;
  if((dy < 0) && g_NATIVE_NOCLIP)
    top += dy;
  else
    {
      for(i = 0; i <= speed; i++)
        {
          top += direction;
          if(((dy < 0) && (top <= 0)) ||
             (!_player_open_at(left, top, 3, ((dy < 0) ? -1 : 32)) &&
              !_player_open_at(left, top, 6, ((dy < 0) ? -1 : 32))))
            {
              p_->dy = 0;
              if(dy > 0)
                p_->onGround = 1;
              break;
            }
        }
    }

  if(top < -1)
    {
      top = -1;
      p_->dy = 0;
      g_JUMP_VELOCITY = 0;
    }

  p_->y = ITOFIX((top + PLAYER_BODY_HEIGHT));
  if((dy > 0) && (top >= 2016) && !sDying)
    player_kill();
}


static
void
_player_integrate_native(Player *p_, Level *lv_, u32 tick_, u32 buttons_)
{
  s32 limit;
  int water = (lv_->hasWater &&
                ((p_->y - ITOFIX(PLAYER_BODY_HEIGHT)) > lv_->waterY));

  _player_apply_environment(p_, buttons_, tick_);
  _player_native_horizontal(p_, water);
  if(sDying)
    {
      p_->dx = 0;
      p_->dy = 0;
      g_JUMP_VELOCITY = ITOFIX(4);
    }

  if(g_JUMP_VELOCITY < 0)
    {
      if(((tick_ ^ g_LAST_JUMP_TICK) & (water ? 3U : 1U)) == 0U)
        g_JUMP_VELOCITY += FIX_SCALE;
      p_->dy = g_JUMP_VELOCITY;
    }
  else if(water)
    p_->dy = ITOFIX(((buttons_ & ControlDown) ? 1 : 0) +
                    (EventNativeAccelerationGate() * ((sFastFeet > 0) ? 2 : 1)));
  else if((g_NATIVE_MODE == PlayerMode_NORMAL) && (((tick_ ^ g_LAST_JUMP_TICK) & 1U) == 0U))
    p_->dy += FIX_SCALE;
  if(p_->dy < 0)
    {
      limit = ITOFIX(water ? -3 : (g_JUMP_ACTIVE ? -5 : -12));
      if(p_->dy < limit)
        p_->dy = limit;
      if(!g_NATIVE_HEAD_OPEN)
        {
          p_->dy = 0;
          g_JUMP_VELOCITY = 0;
          return;
        }
    }
  else if(p_->dy > 0)
    {
      if(!g_STATUS_AIRBORNE)
        {
          p_->dy = 0;
          g_HURT_STUN = 0;
          return;
        }

      limit = ITOFIX((sFastFeet || g_NATIVE_ENV_ACTIVE) ? 8 : 5);
      if(p_->dy > limit)
        p_->dy = limit;
    }

  // A ceiling stops this step only. The jump impulse survives until the next
  // tick finds the head probes blocked.
  _player_native_vertical(p_);
}


// 5:6d67..6d78 skips all input, the demo tape included, while hurt or dying.
int
player_accepts_input(void)
{
  return (!sDying && !g_HURT_STUN);
}


void
PlayerUpdate(Player *p_, Level *lv_, u32 buttons_)
{
  u32 pre_tick;

  assert((p_ == g_PLAYER) && (lv_ == &gLevel));
  if(GameIsPaused())
    return;

  if(!sDying && !g_HURT_STUN && PLAYER_JUMP_EDGE(sPrevButtons, buttons_))
    g_JUMP_EDGE_PENDING = 1;
  if((buttons_ & ControlB) && !(sPrevButtons & ControlB))
    g_WEAPON_EDGE_PENDING = 1;
  if((buttons_ & ControlC) && !(sPrevButtons & ControlC))
    g_FIRE_EDGE_PENDING = 1;
  pre_tick = (u16)g_MOTION_TICK;
  ++g_MOTION_TICK;
  g_FIRED_THIS_TICK = 0;
  g_NATIVE_SWIM_STROKE = 0;
  g_DUCKING = 0;
  g_NATIVE_BUTTONS = buttons_;
  _player_sample_environment(p_);
  if(player_accepts_input())
    {
      _player_input_horizontal(p_, lv_, buttons_, pre_tick);
      LevelStepNativePlayerLook(!g_STATUS_AIRBORNE, p_->dx, buttons_);
      _player_input_jump(p_, lv_, buttons_, pre_tick);
      _step_weapons(p_, (buttons_ | (g_FIRE_EDGE_PENDING ? ControlC : 0U)));
      g_FIRE_EDGE_PENDING = 0;
    }
  else
    {
      g_JUMP_EDGE_PENDING = 0;
      g_FIRE_EDGE_PENDING = 0;
      g_WEAPON_EDGE_PENDING = 0;
    }
  _player_integrate_native(p_, lv_, pre_tick, buttons_);
  player_commit_native_position();
  _step_bird(p_, lv_);

  sLastFacing = p_->facing;
  sPrevButtons = buttons_;
}

int
player_hit_points(void)
{
  return 8;
}


int
player_energy(void)
{
  return sEnergy;
}


void
player_checkpoint(s32 *pixel_x_, s32 *pixel_y_)
{
  assert(pixel_x_ != NULL);
  assert(pixel_y_ != NULL);
  *pixel_x_ = FIXTOI(g_CHECKPOINT_X);
  *pixel_y_ = FIXTOI(g_CHECKPOINT_Y);
}


void
PlayerDamage(int damage_)
{
  assert(damage_ > 0);
  if(sDying || g_RESTORING || g_HURT_THIS_FRAME || (sInvuln > 0) ||
     (g_STAR_STEPS > 0) || level_is_fading())
    return;
  assert(g_PLAYER != NULL);
  if(sShield == 0)
    {
      g_HURT_THIS_FRAME = 1;
      g_HURT_STUN = 1;
      g_HURT_FACING = g_PLAYER->facing;
      g_PLAYER->dx = ITOFIX((g_HURT_FACING > 0) ?
                            -PlayerLife_KNOCKBACK_PIXELS : PlayerLife_KNOCKBACK_PIXELS);
      g_PLAYER->dy = ITOFIX(-PlayerLife_KNOCKBACK_RISE);
      g_JUMP_VELOCITY = ITOFIX(-PlayerLife_KNOCKBACK_RISE);
      g_JUMP_STYLE = 10;
      g_JUMP_ACTIVE = 0;
      g_JUMP_EDGE_PENDING = 0;
    }

  sInvuln = PlayerLife_HURT_PROTECTION;
  g_HURT_FLASH = PlayerLife_HURT_FLASH;
  if(g_BIRD)
    {
      g_BIRD = 0;
      g_BIRD_FLEE = 1;
      assert(gLevel.nativeEnvironment != NULL);
      sfx_play_original_at(gLevel.nativeEnvironment[PlayerSound_BIRD_LOSS_OFFSET],
                           ((sLastFacing > 0) ? PlayerSound_RIGHT_SCREEN_X :
                                               PlayerSound_LEFT_SCREEN_X));
      return;
    }

  if(g_BUBBLE_SHIELD)
    {
      g_BUBBLE_SHIELD = 0;
      return;
    }

  if(sShield > 0)
    {
      sShield--;
      return;
    }

  // Original9:0198 changes energy here; POST-camera status latches death later.
  sEnergy -= damage_;
  assert(gLevel.nativeEnvironment != NULL);
  sfx_play_original_at(gLevel.nativeEnvironment[PlayerSound_HURT_OFFSET],
                       ((sLastFacing > 0) ? PlayerSound_RIGHT_SCREEN_X :
                                           PlayerSound_LEFT_SCREEN_X));
}


void
player_kill(void)
{
  if(sDying || g_RESTORING || g_FINAL_DEATH_POSE)
    return;
  sDying = 1;
  sDieTimer = PlayerLife_DEATH_REFRESH;
  g_DEATH_FRAME = 0;
  g_DEATH_DRAW_FRAME = 0;
  g_JUMP_EDGE_PENDING = 0;
  kprintf("player: death begins with %d lives\n", sLives);
}

void PlayerHeal(int n)
{
    if (sDying)
        return;
    if (sEnergy >= _player_energy_limit())
        {
            kprintf("player: heal ignored, full\n");
            return;
        }
    sEnergy += n;
    if (sEnergy > _player_energy_limit())
        sEnergy = _player_energy_limit();
    kprintf("player: heal +%d -> %d/%d\n", n, sEnergy, _player_energy_limit());
}

void PlayerFullHeal(void)
{
    if (sDying)
        return;
    sEnergy = _player_energy_limit();
    kprintf("player: full health\n");
}

void PlayerAddLife(void)
{
    sLives = (s16)(u16)(sLives + 1);
    kprintf("player: extra life, %d lives\n", sLives);
}

void
PlayerSetShield(int charges_)
{
  assert((charges_ >= 0) && (charges_ <= 5));
  if(charges_ == 0)
    {
      sShield = 0;
      g_BUBBLE_SHIELD = 0;
    }
  else if(charges_ == 1)
    g_BUBBLE_SHIELD = 1;
  else
    sShield = ((charges_ > 4) ? 4 : charges_);
}

void
player_give_fast_feet_native(u32 ticks_)
{
  assert(ticks_ <= 65535U);
  if(sFastFeet != PlayerLife_FAST_FEET_SENTINEL)
    sFastFeet = (u16)ticks_;
}

int PlayerLives(void)
{
    return sLives;
}

int PlayerIsDying(void)
{
    return sDying;
}

u32
player_death_phase(void)
{
  return g_DEATH_DRAW_FRAME;
}


int
player_native_hurt_flash(void)
{
  return g_HURT_DRAW_FLASH;
}


s32
player_native_draw_top(void)
{
  return g_NATIVE_DRAW_TOP;
}


int
player_native_current_pose(u16 *animation_, u8 *frame_, s32 *xq_, s32 *top_)
{
  if((g_PLAYER == NULL) || (EventAnimLength(g_CURRENT_ANIMATION) == 0))
    return 0;
  *animation_ = g_CURRENT_ANIMATION;
  *frame_ = g_CURRENT_FRAME;
  *xq_ = (s32)g_NATIVE_QUARTER_X;
  *top_ = (FIXTOI(g_PLAYER->y) - PLAYER_BODY_HEIGHT);
  return 1;
}


int
player_native_draw_pose(u16 *animation_, u8 *frame_, s32 *left_, s32 *top_)
{
  if(!g_NATIVE_DRAW_VALID)
    return 0;
  *animation_ = g_NATIVE_DRAW_ANIMATION;
  *frame_ = g_NATIVE_DRAW_FRAME;
  *left_ = g_NATIVE_DRAW_LEFT;
  *top_ = g_NATIVE_DRAW_TOP;
  return 1;
}


u16
player_native_mode(void)
{
  return g_NATIVE_MODE;
}


void
player_body_origin(s32 *center_x_, s32 *bottom_y_)
{
  assert(g_PLAYER != NULL);
  *center_x_ = FIXTOI(g_PLAYER->x);
  *bottom_y_ = FIXTOI(g_PLAYER->y);
}


void
player_commit_native_position(void)
{
  assert(g_PLAYER != NULL);
  g_NATIVE_QUARTER_X =
    ((u16)(FIXTOI(g_PLAYER->x) - PLAYER_BODY_HALF_WIDTH) >> 2);
}


u16
player_native_quarter_x(void)
{
  return g_NATIVE_QUARTER_X;
}

int PlayerTakeGameOver(void)
{
    if (sGameOver)
        {
            sGameOver = 0;
            return 1;
        }
    return 0;
}

int PlayerAmmo(void)
{
    return (g_WEAPON < 0) ? -1 : g_AMMO[g_WEAPON];
}

int PlayerEnergyPct(void)
{
    return ((sEnergy > 0) ? ((sEnergy * 100) / _player_energy_limit()) : 0);
}


void
player_spring_native(s8 launch_)
{
  assert(g_PLAYER != NULL);
  g_PLAYER->y -= (PlayerLife_KNOCKBACK_PIXELS * FIX_SCALE);
  g_HURT_STUN = 0;
  g_JUMP_EDGE_PENDING = 0;
  g_JUMP_ACTIVE = 0;
  g_JUMP_VELOCITY = ITOFIX((s32)launch_);
}

s32 PlayerFacingSign(void)
{
    return sLastFacing;
}


s32
player_horizontal_speed(void)
{
  assert(g_PLAYER != NULL);
  return g_PLAYER->dx;
}


void
player_set_horizontal_speed(s32 dx_fix_)
{
  assert(g_PLAYER != NULL);
  if(!sDying)
    g_PLAYER->dx = dx_fix_;
}


void
player_relocate(s32 pixel_x_, s32 pixel_y_)
{
  assert(g_PLAYER != NULL);
  g_PLAYER->x = (pixel_x_ * FIX_SCALE);
  g_PLAYER->y = (pixel_y_ * FIX_SCALE);
  player_commit_native_position();
}


void
player_shift_horizontal(s32 pixels_)
{
  assert(g_PLAYER != NULL);
  assert((pixels_ >= -TILE_SIZE) && (pixels_ <= TILE_SIZE));
  // Queen8:3770 changes full e184 only; e186 remains latched within actors.
  g_PLAYER->x += ITOFIX(pixels_);
}


static
int
_player_carry_open(s32 quarter_offset_, s32 top_, s32 y_offset_)
{
  return native_mask_passable((u16)(g_NATIVE_QUARTER_X + quarter_offset_),
                              (u16)(top_ + y_offset_));
}


// 5:876f..890a: a platform pushes Jazz one pixel at a time past open probes,
// but lifts him whole and knocks him off when his head meets a ceiling.
void
player_carry_native(s32 dx_pixels_, s32 dy_pixels_)
{
  s32 top;
  s32 i;
  s32 direction = ((dx_pixels_ < 0) ? -1 : 1);
  s32 side = ((dx_pixels_ < 0) ? 1 : 8);

  assert(g_PLAYER != NULL);
  top = (FIXTOI(g_PLAYER->y) - PLAYER_BODY_HEIGHT);
  for(i = (dx_pixels_ * direction); i > 0; i--)
    {
      if(!_player_carry_open(side, top, 8) || !_player_carry_open(side, top, 18))
        break;
      g_PLAYER->x += ITOFIX(direction);
      player_commit_native_position();
    }

  if(dy_pixels_ > 0)
    {
      for(i = 0; (i < dy_pixels_) && (top < PlayerLife_TOP_LIMIT); i++)
        {
          if(!_player_carry_open(2, top, 31) || !_player_carry_open(6, top, 31))
            break;
          top++;
        }
    }
  else if((dy_pixels_ < 0) && (top > 0))
    {
      top += dy_pixels_;
      if(!_player_carry_open(2, top, 3) || !_player_carry_open(6, top, 3))
        {
          g_JUMP_STYLE = 10;
          g_PLAYER->dx = ITOFIX((g_PLAYER->facing > 0) ? -PlayerLife_KNOCKBACK_PIXELS :
                                PlayerLife_KNOCKBACK_PIXELS);
          g_JUMP_VELOCITY = -FIX_SCALE;
          g_JUMP_ACTIVE = 0;
          top += 13;
          sfx_play_original(gLevel.nativeEnvironment[PlayerSound_HURT_OFFSET]);
        }
    }

  g_PLAYER->y = ITOFIX((top + PLAYER_BODY_HEIGHT));
}


// 5:379a..37a0 and 8:0340..0370: support sets the height. Only a bridge also
// stops the fall, and neither cancels a jump in progress.
void
player_support_platform(s32 top_pixels_)
{
  enum { PLATFORM_NATIVE_TOP_TO_SURFACE_PX = 29 };

  assert(g_PLAYER != NULL);
  g_PLAYER->y = ITOFIX(((top_pixels_ - PLATFORM_NATIVE_TOP_TO_SURFACE_PX) +
                        PLAYER_BODY_HEIGHT));
  g_PLAYER->onGround = 1;
}


void
player_support_bridge(s32 piece_y_)
{
  enum { BRIDGE_NATIVE_TOP_TO_PIECE_PX = 30 };

  assert(g_PLAYER != NULL);
  g_PLAYER->y = ITOFIX(((piece_y_ - BRIDGE_NATIVE_TOP_TO_PIECE_PX) +
                        PLAYER_BODY_HEIGHT));
  g_PLAYER->dy = 0;
  g_PLAYER->onGround = 1;
}


u32
player_animation_phase(void)
{
  return g_ANIMATION_PHASE;
}


void
player_add_weapon_ammo(int index_, int count_)
{
  assert((index_ >= 0) && (index_ < 5));
  if(count_ <= 0)
    return;
  //5:3205 takes this snapshot before any of the four normal ammo words changes.
  // TNT's separate handler never auto-selects it.
  if((index_ < 4) && (g_WEAPON < 0) && (g_AMMO[0] == 0) &&
     (g_AMMO[1] == 0) && (g_AMMO[2] == 0) && (g_AMMO[3] == 0))
    g_WEAPON = index_;
  g_AMMO[index_] = (u16)(g_AMMO[index_] + count_);
}


void
player_add_rapid_fire(void)
{
  if(g_FIRE_SPEED < 10)
    g_FIRE_SPEED++;
}


void
player_set_checkpoint(s32 pixel_x_, s32 pixel_y_)
{
  assert(g_PLAYER != NULL);
  g_CHECKPOINT_X = (pixel_x_ * FIX_SCALE);
  g_CHECKPOINT_Y = (pixel_y_ * FIX_SCALE);
}


void
player_set_flying(int enabled_)
{
  if(g_NATIVE_MODE != PlayerMode_ALTERNATE)
    g_NATIVE_MODE = (enabled_ ? PlayerMode_AIRBOARD : PlayerMode_NORMAL);
}


void
player_collect_native_mode(u8 modifier_)
{
  assert((modifier_ >= 22U) && (modifier_ <= 25U));
  _player_apply_anim_bank((u32)(modifier_ - 22U));
  if(modifier_ == 23U)
    g_NATIVE_MODE = PlayerMode_ALTERNATE;
  else if(g_NATIVE_MODE == PlayerMode_AIRBOARD)
    g_NATIVE_MODE = PlayerMode_NORMAL;
}


void
player_set_invincible(int steps_)
{
  g_STAR_STEPS = (u16)((steps_ > 0) ? steps_ : 0);
  sInvuln = 0;
}


void
player_add_jump_boost(void)
{
  g_JUMP_BOOST++;
}


void
player_add_bird(void)
{
  assert(g_PLAYER != NULL);
  if(g_BIRD)
    return;
  g_BIRD = 1;
  g_BIRD_FLEE = 0;
  g_BIRD_FIRE = 0;
  g_BIRD_X = g_PLAYER->x;
  g_BIRD_Y = (g_PLAYER->y - (64 * FIX_SCALE));
  g_BIRD_DX = 0;
  g_BIRD_DY = 0;
}


int
player_is_invincible(void)
{
  return (g_STAR_STEPS > 0);
}


int
player_is_flying(void)
{
  return (g_NATIVE_MODE != PlayerMode_NORMAL);
}


int
player_has_bird(void)
{
  return g_BIRD;
}


int
player_shield_hits(void)
{
  return (sShield + g_BUBBLE_SHIELD);
}


int
player_can_contact_attack(void)
{
  return (!sDying && !g_RESTORING && (sInvuln == 0) &&
          (g_STAR_STEPS == 0) && ((sShield > 0) || g_BUBBLE_SHIELD));
}


void
player_finish_contact_attack(void)
{
  assert(player_can_contact_attack());
  // Original5:3996..39ad consumes protection only after a lethal body hit.
  if(sShield > 0)
    sShield--;
  else
    g_BUBBLE_SHIELD = 0;
}




int
player_weapon_type(void)
{
  return g_WEAPON;
}


int
player_weapon_ammo(int index_)
{
  assert((index_ >= 0) && (index_ < 5));
  return g_AMMO[index_];
}


int
player_fire_speed(void)
{
  return g_FIRE_SPEED;
}


int
player_animation_slot(void)
{
  if((g_PLAYER == NULL) || g_RESTORING || g_FINAL_DEATH_POSE ||
     (sDying && !g_HURT_STUN))
    return -1;
  return _player_live_animation_slot();
}

int
player_native_pose(u16 *animation_, u8 *frame_, s32 *x_, s32 *y_)
{
  int slot = player_animation_slot();
  int length;
  u32 phase;

  if(g_PLAYER == NULL)
    return 0;
  if((sDying && !g_HURT_STUN) || g_RESTORING || g_FINAL_DEATH_POSE)
    slot = ((g_PLAYER->facing < 0) ? PA_LDIE : PA_RDIE);
  if((slot < 0) || ((u32)slot >= gLevel.nSlots))
    return 0;
  *animation_ = gLevel.slotAnim[slot];
  length = EventAnimLength(*animation_);
  if(length == 0)
    return 0;
  phase = (((sDying && !g_HURT_STUN) || g_RESTORING || g_FINAL_DEATH_POSE) ?
           player_death_phase() : player_animation_phase());
  if(((sDying && !g_HURT_STUN) || g_RESTORING || g_FINAL_DEATH_POSE) &&
     (phase >= (u32)length))
    phase = (u32)(length - 1);
  *frame_ = (u8)(phase % (u32)length);
  *x_ = (s32)g_NATIVE_QUARTER_X;
  *y_ = (FIXTOI(g_PLAYER->y) - PLAYER_BODY_HEIGHT);
  return 1;
}


int
player_native_bird(s32 *x_, s32 *y_, int *facing_)
{
  u16 animation;

  if(!g_BIRD || g_BIRD_FLEE || (g_PLAYER == NULL))
    return 0;
  *facing_ = g_PLAYER->facing;
  animation = LevelAbilityAnim((*facing_ > 0) ? 7 : 6);
  *x_ = (FIXTOI(g_BIRD_X) / 4);
  *y_ = (FIXTOI(g_BIRD_Y) - EventAnimOffset(animation));
  return 1;
}



void
player_draw_abilities(Item bmp_, s32 cam_x_, s32 cam_y_)
{
  IndexedCelList list;

  if(g_PLAYER == NULL)
    return;
  LevelBeginIndexedList(&list, bmp_);
  if(g_NATIVE_DRAW_BOARD)
    _draw_ability(&list,
                  LevelAbilityAnim((g_PLAYER->facing < 0) ? 4 : 5),
                  (FIXTOI(g_PLAYER->x) - 16),
                  (g_NATIVE_DRAW_TOP + 29),
                  cam_x_,
                  cam_y_,
                  g_ABILITY_PHASE);
  if(!sDying && (g_BIRD || g_BIRD_FLEE))
    _draw_ability(&list,
                  LevelAbilityAnim(((g_PLAYER->facing > 0) || g_BIRD_FLEE) ? 7 : 6),
                  FIXTOI(g_BIRD_X),
                  FIXTOI(g_BIRD_Y),
                  cam_x_,
                  cam_y_,
                  (g_ABILITY_PHASE / 5));
  if(!sDying)
    _draw_orbit(&list, cam_x_, cam_y_);
  LevelEndIndexedList(&list);
}


static
void
_fall_back_weapon(void)
{
  int index;

  g_WEAPON = -1;
  for(index = 3; index >= 0; index--)
    {
      if(g_AMMO[index] != 0)
        {
          g_WEAPON = index;
          return;
        }
    }
}


static
void
_cycle_weapon(void)
{
  int previous = g_WEAPON;

  do
    {
      g_WEAPON++;
      if(g_WEAPON > 4)
        g_WEAPON = -1;
    }
  while((g_WEAPON >= 0) && (g_AMMO[g_WEAPON] <= 0));
  // 5:789d..78a3: with nothing else to select, the HUD window shows static.
  if(g_WEAPON == previous)
    g_WEAPON_SELECT_FAILED = 1;
}


int
player_is_ducking(void)
{
  return g_DUCKING;
}


void
player_hold_tape_buttons(int jump_, int weapon_)
{
  // The tape writes the joystick levels e231/e232, not the edges a pad gives.
  if(jump_)
    g_JUMP_EDGE_PENDING = 1;
  if(weapon_)
    g_WEAPON_EDGE_PENDING = 1;
}


int
player_take_failed_weapon_select(void)
{
  int failed = g_WEAPON_SELECT_FAILED;

  g_WEAPON_SELECT_FAILED = 0;
  return failed;
}


static
void
_step_weapons(Player *p_, u32 buttons_)
{
  s32 tick = (u16)(g_MOTION_TICK - 1U);
  s32 interval = ((g_FIRE_SPEED >= 10) ? 6 : (16 - g_FIRE_SPEED));

  if(g_WEAPON_EDGE_PENDING)
    {
      _cycle_weapon();
      g_WEAPON_EDGE_PENDING = 0;
    }
  else if((g_WEAPON >= 0) && (g_AMMO[g_WEAPON] == 0))
    _fall_back_weapon();

  if(!(buttons_ & ControlC))
    {
      g_FIRE_HELD = 0;
      return;
    }

  if((g_FIRE_SPEED > 0) &&
     ((tick > ((s32)g_LAST_FIRE_TICK + interval)) ||
      (tick < ((s32)g_LAST_FIRE_TICK - interval))))
    g_FIRE_HELD = 0;
  if(g_FIRE_HELD)
    return;
  g_FIRE_HELD = 1;
  g_LAST_FIRE_TICK = (u16)tick;
  g_FIRED_THIS_TICK = 1;
  // Original consumes a shot attempt before asking the shared16 pool for a slot.
  g_ANIMATION_PHASE = 0;
  g_CURRENT_FRAME = 0;
  _fire_weapon(p_, buttons_);
}


static
void
_step_bird(Player *p_, Level *lv_)
{
  if(!g_BIRD && !g_BIRD_FLEE)
    return;

  if(g_BIRD_FLEE)
    {
      g_BIRD_X += (80 * FIX_SCALE / 64);
      g_BIRD_Y -= (80 * FIX_SCALE / 64);
      if(g_BIRD_Y < (p_->y - (260 * FIX_SCALE)))
        g_BIRD_FLEE = 0;
      return;
    }

  _follow_bird(p_, lv_);

  if(g_BIRD_FIRE > 0)
    g_BIRD_FIRE--;
  if((g_BIRD_FIRE == 0) && EventBirdTarget())
    {
      if(bullet_fire(FIXTOI(g_BIRD_X), FIXTOI(g_BIRD_Y), p_->facing, 30, 0))
        g_BIRD_FIRE = 32;
    }
}


static
void
_draw_ability(IndexedCelList *list_, u16 anim_, s32 x_, s32 y_,
              s32 cam_x_, s32 cam_y_, u32 phase_)
{
  AnimFrameRec frame;

  if(!LevelAnimFrame(anim_, phase_, &frame))
    return;
  // EAN2 frames already include the loader-normalized SINF displacement.
  x_ = ((x_ + (frame.ox * 4)) - cam_x_);
  y_ = (((y_ + frame.oy) - EventAnimOffset(anim_)) - cam_y_);
  LevelAppendQueuedSprite(list_, frame.sprite, x_, y_, 0U, 0U, 1);
}


static
void
_draw_orbit(IndexedCelList *list_, s32 cam_x_, s32 cam_y_)
{
  static const s8 orbit_x[16] =
    {
      20,
      18,
      14,
      8,
      0,
      -8,
      -14,
      -18,
      -20,
      -18,
      -14,
      -8,
      0,
      8,
      14,
      18
    };
  static const s8 orbit_y[16] =
    {
      0,
      8,
      14,
      18,
      20,
      18,
      14,
      8,
      0,
      -8,
      -14,
      -18,
      -20,
      -18,
      -14,
      -8
    };
  u16 anim;
  int phase;
  int count;
  int i;

  count = (g_STAR_STEPS > 0) ? 4 : ((sShield > 0) ? sShield :
                                   (g_BUBBLE_SHIELD ? 2 : 0));
  anim = (g_STAR_STEPS > 0) ? EventMiscAnim(0) :
         LevelAbilityAnim((sShield > 0) ? 3 : 10);
  for(i = 0; i < count; i++)
    {
      phase = (((g_ABILITY_PHASE / 2) + ((i * 16) / count)) & 15);
      _draw_ability(list_,
                    anim,
                    (FIXTOI(g_PLAYER->x) + orbit_x[phase]),
                    ((FIXTOI(g_PLAYER->y) - 20) + orbit_y[phase]),
                    cam_x_,
                    cam_y_,
                    ((g_ABILITY_PHASE / 5) + i));
    }
}


static
void
_fire_weapon(Player *p_, u32 buttons_)
{
  const u8 *info;
  s32 muzzle_x;
  s32 muzzle_y;
  int slot = ((p_->facing < 0) ? 6 : 7);
  int weapon = g_WEAPON;
  int definition = ((weapon == 3) ? gLevel.abilityAnim[2] : (weapon + 1));

  if((buttons_ & ControlDown) && (p_->dx == 0) &&
     !g_STATUS_AIRBORNE && (g_NATIVE_MODE != PlayerMode_AIRBOARD))
    slot += 2;
  assert((u32)slot < gLevel.nSlots);
  info = EventAnimInfo((u8)gLevel.slotAnim[slot]);
  assert(info != NULL);
  //5:7ada..7b92 uses signed AINF0/1, not frame offsets or a fallback muzzle.
  muzzle_x = ((s16)(u16)(g_NATIVE_QUARTER_X + (s8)info[0]) * 4);
  if(weapon >= 0)
    g_AMMO[weapon]--;
  muzzle_y = ((FIXTOI(p_->y) - PLAYER_BODY_HEIGHT) + (s8)info[1]);
  if(weapon == 4)
    {
      EventDetonate(FIXTOI(p_->x), FIXTOI(p_->y));
      _fall_back_weapon();
    }
  else
    bullet_fire(muzzle_x, muzzle_y, p_->facing, definition, p_->dx);
}


static
void
_follow_bird(Player *p_, Level *lv_)
{
  s32 target_y = (p_->y - (64 * FIX_SCALE));

  g_BIRD_DX += (g_BIRD_X < p_->x) ? 6400 : -6400;
  g_BIRD_DY += (g_BIRD_Y < target_y) ? 6400 : -6400;
  if(g_BIRD_DX > 0x14000)
    g_BIRD_DX = 0x14000;
  if(g_BIRD_DX < -0x14000)
    g_BIRD_DX = -0x14000;
  if(g_BIRD_DY > 0x14000)
    g_BIRD_DY = 0x14000;
  if(g_BIRD_DY < -0x14000)
    g_BIRD_DY = -0x14000;
  if((g_BIRD_X < (p_->x - (160 * FIX_SCALE))) ||
     (g_BIRD_X > (p_->x + (160 * FIX_SCALE))))
    g_BIRD_DX = ((p_->x - g_BIRD_X) / 64);
  if((g_BIRD_Y < (p_->y - (100 * FIX_SCALE))) ||
     (g_BIRD_Y > (p_->y + (100 * FIX_SCALE))))
    g_BIRD_DY = ((target_y - g_BIRD_Y) / 64);
  g_BIRD_X += g_BIRD_DX;
  g_BIRD_Y += g_BIRD_DY;
  if(lv_->hasWater && (g_BIRD_Y > (lv_->waterY - (24 * FIX_SCALE))))
    {
      g_BIRD_Y = (lv_->waterY - (24 * FIX_SCALE));
      g_BIRD_DY = 0;
    }
}
