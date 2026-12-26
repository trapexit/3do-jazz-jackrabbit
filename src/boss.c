// Owns native guardian phases reconstructed from FILE0001.EXE segment 8.
// Original code is reference evidence only; this is native C89 scene state.
#include "boss.h"

#include "audio.h"
#include "bullets.h"
#include "level.h"
#include "menu.h"
#include "native_actor.h"
#include "pickup.h"
#include "player.h"

#include "blockfile.h"
#include "debug.h"
#include "mem.h"

#include "assert.h"
#include "stdio.h"
#include "string.h"

#define GUARDIAN_SNAKE_ORDER_UNSET ~0U
#define GUARDIAN_LIMIT 48U
#define GUARDIAN_RECORD_BYTES 28U
#define GUARDIAN_ALLOWANCE_OFFSET 26U
// Source logical captures, independent of indexed layer and CCB clone counts.
#define GUARDIAN_DRAW_LIMIT 1728U
#define GUARDIAN_DRAW_RECORD_BYTES 12U
#define GUARDIAN_STATIONARY_EFFECTS 16U
#define GUARDIAN_MOVING_EFFECTS 8U
#define GUARDIAN_EFFECTS (GUARDIAN_STATIONARY_EFFECTS + GUARDIAN_MOVING_EFFECTS)
#define GUARDIAN_ANIMATION_LINKS (GUARDIAN_ACCESSORY_LIMIT + 1U)
#define GUARDIAN_EFFECT_DRAW_LIMIT (GUARDIAN_EFFECTS * GUARDIAN_ANIMATION_LINKS)
#define GUARDIAN_DRAW_STORAGE_ALIGNMENT 16U
#define GUARDIAN_ACCESSORY_LIMIT 9U
#define GUARDIAN_PARTICLES 32U
#define GUARDIAN_DEATH_TICKS 126U
#define GUARDIAN_GEOMETRY_INVALID_KEY (~0U)

typedef enum GuardianWoundSource
  {
    GuardianWoundSource_PROJECTILE,
    GuardianWoundSource_BLAST,
    GuardianWoundSource_CONTACT
  } GuardianWoundSource;

// Positions are pixels; DOS's quarter-pixel horizontal counters are converted
// at the arithmetic boundary. Byte counters retain their original wrapping.
typedef struct Guardian
{
  const u8 *_definition;
  s32 _x;
  s32 _y;
  s32 _home_x;
  s32 _home_y;
  s32 _left;
  s32 _top;
  s32 _width;
  s32 _height;
  // Relative artwork geometry survives motion; the key uses decoded u8 frame.
  // Twelve extra bytes per resident guardian cost 576 bytes at full capacity.
  s32 _geometry_x;
  s32 _geometry_y;
  u32 _geometry_key;
  s32 _target_x;
  s32 _velocity_y;
  s32 _facing;
  u32 _hits;
  u32 _strength;
  u32 _phase;
  u32 _counter;
  u32 _cycle;
  u32 _frame;
  u32 _animation;
  u32 _frame_age;
  u32 _fire_counter;
  u32 _quota;
  u32 _bullet;
  u32 _cell;
  u32 _active;
  u32 _dying;
  u32 _parent;
  u32 _child;
  u32 _shells;
  u32 _alternate;
  u32 _mouth;
  u32 _cannon;
  u32 _shock;
  u32 _radius;
  u32 _native_slot;
  u32 _bound;
  u32 _tombstone;
  u32 _spent;
  u32 _contact_frame;
} Guardian;

typedef struct GuardianParticle
{
  s32 _angle;
  s32 _radius;
  s32 _age;
} GuardianParticle;

// Native seg9:0883 has sixteen stationary animations; 03a6 has eight
// moving pieces. Saturation drops a visual effect, never a gameplay actor.
typedef struct GuardianEffect
{
  s32 _x;
  s32 _y;
  s32 _dx;
  s32 _dy;
  u32 _animation;
  u32 _frame;
  u32 _mode;
  u32 _active;
  u32 _sprite;
  u32 _white;
} GuardianEffect;

typedef struct GuardianDraw
{
  s32 x;
  s32 y;
  u16 sprite;
  u8 role;
  u8 flags;
} GuardianDraw;

typedef struct GuardianDrawRange
{
  u16 first;
  u16 count;
} GuardianDrawRange;

typedef struct GuardianHealth
{
  s32 remaining;
  u8 native_slot;
  u8 active;
} GuardianHealth;

// Borrowed only after Level reserves the aligned view for this level.
static GuardianDraw *g_NATIVE_DRAW;
static GuardianDrawRange g_NATIVE_RANGES[GUARDIAN_LIMIT];
static GuardianDrawRange g_EFFECT_RANGE;
static GuardianHealth g_HEALTH;
static u32 g_NATIVE_DRAW_LIMIT;
static u32 g_NATIVE_DRAW_COUNT;
static int g_CAPTURE_NATIVE;
static u32 g_DRAW_ROLE;
static u32 g_DRAW_FLAGS;
static int g_GATE;

static GuardianEffect g_EFFECTS[GUARDIAN_EFFECTS];

static u8 *g_BLOB;
static u32 g_BLOB_BYTES;
static const u8 *g_TEMPLATE_TYPES;
static Guardian g_GUARDIANS[GUARDIAN_LIMIT];
static GuardianParticle g_PARTICLES[GUARDIAN_PARTICLES];
static u32 g_COUNT;
static u32 g_TICK;
// Original DS:e190 is one signed word, not one countdown per guardian.
// Only a lethal friendly shot initializes126; scene/actor clears do not reset it.
static s16 g_GUARDIAN_DEATH_COUNT;
static s32 g_CAMERA_Y;
// Native DS:3dba/3dbc/3dbe is shared movement48 output, not a child-parent
// pointer. Final46 reads the last published target: zero before any Shell48.
static s32 g_SHELL_TARGET_X;
static s32 g_SHELL_TARGET_Y;
static s32 g_SHELL_TARGET_FACING;
// The snake's teleport/walk order is template state: it survives leaving view.
static u32 g_SNAKE_ORDER;

static void _panic(const char *reason_);
static u32 _read_u16(const u8 *bytes_);
static const u8 *_definition(u32 type_);
static void _normalize_templates(const u8 *types_, u32 count_);
static void _admit_guardian(Guardian *guardian_, u32 slot_);
static void _spawn_children(Guardian *parent_, u32 count_, s32 x_, s32 y_,
                              u32 type_, s32 facing_);
// Returns the dispatched loose companion's entry phase; early exits/other movements return0.
static
u32
_step(Guardian *guardian_, s32 player_x_, s32 player_y_);
static void _med(Guardian *guardian_);
static void _jumper(Guardian *guardian_, s32 player_x_);
static void _final(Guardian *guardian_, s32 player_x_, s32 player_y_);
static void _final_leap(Guardian *guardian_);
static void _shell(Guardian *guardian_, s32 player_x_);
static void _switcher(Guardian *guardian_);
static void _charger(Guardian *guardian_, s32 player_x_);
static void _snake(Guardian *guardian_, s32 player_x_);
static void _deck(Guardian *guardian_);
static void _queen(Guardian *guardian_, s32 player_x_, s32 player_y_);
static void _homing_child(Guardian *guardian_, s32 player_x_, s32 player_y_);
static void _thrown_child(Guardian *guardian_);
static u32 _contact_animation(const Guardian *guardian_);
static u32 _contact_frame(const Guardian *guardian_);
static void _orbit_child(Guardian *guardian_);
static void _final_child(Guardian *guardian_);
static void _child_crack(Guardian *guardian_);
static void _child_approach(Guardian *guardian_);
static void _child_orbit(Guardian *guardian_);
static void _child_kill(Guardian *guardian_, GuardianWoundSource source_);
static void _child_contact_effect(const Guardian *guardian_);
static void _retire_child(Guardian *guardian_);
static void _standard(Guardian *guardian_, s32 player_x_);
static int _shoot(Guardian *guardian_);
static void _geometry(Guardian *guardian_);
static int _overlaps(const Guardian *guardian_, const ProjectileRect *shot_);
static int _wound(Guardian *guardian_, u32 damage_, GuardianWoundSource source_);
static void _death(Guardian *guardian_);
static void _finish_death(Guardian *guardian_);
static void _effect(u32 animation_, s32 x_, s32 y_, s32 dx_, s32 dy_, int moving_, int persistent_);
static void _effects_step(void);
static void _set_tile(s32 x_, s32 y_, u32 tile_);
static u32 _tile(s32 x_, s32 y_);
static
void
_draw_final_child(const Guardian *guardian_, u32 phase_);
static void _draw_guardian(IndexedCelList *list_, const Guardian *guardian_, s32 camera_x_, s32 camera_y_);
static void _draw_deck(IndexedCelList *list_, const Guardian *guardian_, s32 camera_x_, s32 camera_y_);
static void _draw_queen(IndexedCelList *list_, const Guardian *guardian_, s32 camera_x_, s32 camera_y_);
static void _draw_animation(IndexedCelList *list_, u32 animation_, u32 frame_, s32 x_, s32 y_);
static void _draw_sprite(IndexedCelList *list_, u32 sprite_, s32 x_, s32 y_);
static void _capture_sprite(u32 sprite_, s32 x_, s32 y_);
static void _render_range(Item bitmap_, const GuardianDrawRange *range_, s32 camera_x_, s32 camera_y_, u32 queue_flags_);
static s32 _abs(s32 value_);


static
int
_native_solid(s32 x_, s32 y_)
{
  // The fixed ARM compiler preserves signed high bits for the native quarter-X.
  return !native_mask_passable((u16)(x_ >> 2), (u16)y_);
}

void
BossInit(const u8 *p_, const u8 *end_)
{
  const u8 *types;
  const u8 *definition;
  u32 type_count;
  u32 cell;
  u32 type;
  u32 cells;
  u32 required;

  BossShutdown();
  if((p_ == NULL) || (end_ < p_) || ((end_ - p_) < 6))
    _panic("invalid EVN1 range");
  if(memcmp(p_, "EVN1", 4) != 0)
    _panic("missing EVN1");
  type_count = _read_u16(p_ + 4);
  if((type_count > 128U) || ((u32)(end_ - p_) < (6U + (type_count * 16U))))
    _panic("truncated EVN1");
  types = (p_ + 6);
  g_TEMPLATE_TYPES = types;
  g_SNAKE_ORDER = GUARDIAN_SNAKE_ORDER_UNSET;
  cells = ((u32)gLevel.lw * gLevel.lh);
  g_BLOB = (u8 *)GameLoadFile("Jazz/guardians.bin", &g_BLOB_BYTES, MEMTYPE_DRAM);
  if((g_BLOB == NULL) || (g_BLOB_BYTES < 5U))
    _panic("required guardians.bin missing");
  if(memcmp(g_BLOB, "GDN3", 4) != 0)
    _panic("required GDN3 format");
  if(g_BLOB_BYTES != (5U + ((u32)g_BLOB[4] * GUARDIAN_RECORD_BYTES)))
    _panic("invalid GDN3 size");
  _normalize_templates(types, type_count);

  for(cell = 0; cell < cells; cell++)
    {
      type = (gLevel.grid[(cell * 2U) + 1U] & 127U);
      if((type == 0U) || (type >= type_count))
        continue;
      if(types[(type * 16U) + 8U] != 8U)
        continue;
      required = types[(type * 16U) + 4U];
      if(!LevelDifficultyAllows(required))
        continue;
      definition = _definition(type);
      if(definition == NULL)
        _panic("placed guardian has no GDN3 record");
    }
}


u32
BossNativeDrawStorageBytes(void)
{
  u32 bytes = (g_NATIVE_DRAW_LIMIT * GUARDIAN_DRAW_RECORD_BYTES);
  u32 alignment_mask = (GUARDIAN_DRAW_STORAGE_ALIGNMENT - 1U);

  assert(g_BLOB != NULL);
  return ((bytes + alignment_mask) & ~alignment_mask);
}


void
BossPrepareNativeDrawStorage(void)
{
  assert((g_NATIVE_DRAW == NULL) && (g_NATIVE_DRAW_COUNT == 0U) && !g_CAPTURE_NATIVE);
  if(sizeof(GuardianDraw) != GUARDIAN_DRAW_RECORD_BYTES)
    _panic("native guardian snapshot record layout");
  g_NATIVE_DRAW = (GuardianDraw *)LevelBorrowNativeBossDrawStorage(BossNativeDrawStorageBytes());
  if((g_NATIVE_DRAW == NULL) ||
     (((u32)g_NATIVE_DRAW & (GUARDIAN_DRAW_STORAGE_ALIGNMENT - 1U)) != 0U))
    _panic("native guardian snapshot storage alignment");
}


void
BossShutdown(void)
{
  if(g_BLOB != NULL)
    UnloadFile(g_BLOB);
  g_BLOB = NULL;
  g_BLOB_BYTES = 0;
  g_TEMPLATE_TYPES = NULL;
  // Invalidate before Level may reuse its atlas; the borrowed payload is not freed.
  g_NATIVE_DRAW = NULL;
  g_NATIVE_DRAW_LIMIT = GUARDIAN_EFFECT_DRAW_LIMIT;
  g_COUNT = 0;
  g_TICK = 0;
  g_NATIVE_DRAW_COUNT = 0;
  g_CAPTURE_NATIVE = 0;
  g_GATE = 0;
  BossSetCamera(0, 0);
  memset(g_GUARDIANS, 0, sizeof(g_GUARDIANS));
  memset(g_PARTICLES, 0, sizeof(g_PARTICLES));
  memset(g_EFFECTS, 0, sizeof(g_EFFECTS));
  memset(g_NATIVE_RANGES, 0, sizeof(g_NATIVE_RANGES));
  memset(&g_EFFECT_RANGE, 0, sizeof(g_EFFECT_RANGE));
  memset(&g_HEALTH, 0, sizeof(g_HEALTH));
}

void
BossClearNativeActors(void)
{
  u32 i;

  for(i = 0; i < g_COUNT; i++)
    {
      g_GUARDIANS[i]._tombstone = 0;
      if(g_GUARDIANS[i]._bound &&
         (g_GUARDIANS[i]._native_slot == (GUARDIAN_LIMIT - 1U)))
        continue;
      g_GUARDIANS[i]._bound = 0;
      g_GUARDIANS[i]._active = 0;
    }
}



void
BossSetCamera(s32 x_, s32 y_)
{
  (void)x_;
  g_CAMERA_Y = y_;
}


void
BossBeginNativeTick(u32 tick_, int gate_)
{
  g_TICK = tick_;
  g_GATE = (gate_ != 0);
  g_NATIVE_DRAW_COUNT = 0;
  memset(g_NATIVE_RANGES, 0, sizeof(g_NATIVE_RANGES));
  memset(&g_EFFECT_RANGE, 0, sizeof(g_EFFECT_RANGE));
  memset(&g_HEALTH, 0, sizeof(g_HEALTH));
}


void
BossEndNativeTick(void)
{
  g_TICK = EventNativeTick();
  g_GATE = EventNativeAccelerationGate();
  g_EFFECT_RANGE.first = (u16)g_NATIVE_DRAW_COUNT;
  g_CAPTURE_NATIVE = 1;
  _effects_step();
  g_CAPTURE_NATIVE = 0;
  g_EFFECT_RANGE.count = (u16)(g_NATIVE_DRAW_COUNT - g_EFFECT_RANGE.first);
}


int
BossAdmitNative(u32 cell_, u32 slot_)
{
  const u8 *definition;
  Guardian *guardian;
  u32 type;

  assert((slot_ < GUARDIAN_LIMIT) &&
         (cell_ < ((u32)gLevel.lw * gLevel.lh)));
  type = (gLevel.grid[(cell_ * 2U) + 1U] & 127U);
  if((g_TEMPLATE_TYPES == NULL) ||
     (g_TEMPLATE_TYPES[(type * 16U) + 8U] != 8U))
    return 0;
  definition = _definition(type);
  if(definition == NULL)
    _panic("admitted guardian has no GDN3 record");
  if(slot_ >= g_COUNT)
    g_COUNT = (slot_ + 1U);
  guardian = &g_GUARDIANS[slot_];
  guardian->_definition = definition;
  guardian->_cell = cell_;
  _admit_guardian(guardian, slot_);
  return (int)(slot_ + 1U);
}


void
BossStepNative(u32 index_, u32 slot_, s32 player_x_, s32 player_y_)
{
  Guardian *guardian;
  u32 range;
  s32 midpoint;
  GuardianDrawRange *draw_range;
  u32 phase;

  assert((index_ < g_COUNT) && (slot_ < GUARDIAN_LIMIT));
  guardian = &g_GUARDIANS[index_];
  assert(guardian->_bound && (guardian->_native_slot == slot_));
  if(!guardian->_active)
    return;
  phase = _step(guardian, player_x_, player_y_);
  if(guardian->_shock)
    {
      --guardian->_shock;
      range = (guardian->_definition[0] == 51U) ? 10U : 20U;
      midpoint = (s32)(range / 2U);
      level_set_shake(0, ((s32)native_actor_random(range) - midpoint));
    }

  // Capture at the actor's paint point, before common contact can change its record.
  draw_range = &g_NATIVE_RANGES[slot_];
  draw_range->first = (u16)g_NATIVE_DRAW_COUNT;
  g_CAPTURE_NATIVE = 1;
  g_DRAW_FLAGS = 0;
  if((phase == 3U) || (phase == 4U))
    _draw_final_child(guardian, phase);
  else
    _draw_guardian(NULL, guardian, 0, 0);
  g_CAPTURE_NATIVE = 0;
  draw_range->count = (u16)(g_NATIVE_DRAW_COUNT - draw_range->first);
}


void
BossContactNative(u32 index_, s32 player_x_, s32 player_y_)
{
  Guardian *guardian;
  u32 movement;
  (void)player_x_;
  (void)player_y_;

  assert(index_ < g_COUNT);
  guardian = &g_GUARDIANS[index_];
  movement = guardian->_definition[0];
  if(guardian->_bound && guardian->_spent && !PlayerIsDying())
    {
      _retire_child(guardian);
      return;
    }

  if(!guardian->_bound || !guardian->_active || guardian->_dying || PlayerIsDying() ||
     (guardian->_strength <= guardian->_hits) ||
     ((movement == 51U) && (guardian->_alternate == 7U)) ||
     !EventNativePlayerContact((u16)_contact_animation(guardian),
                               (u8)_contact_frame(guardian),
                               (s16)(guardian->_x / 4),
                               (s16)guardian->_y))
    return;
  if(guardian->_child && player_can_contact_attack())
    {
      _wound(guardian, 1U, GuardianWoundSource_CONTACT);
      if(!guardian->_active)
        player_finish_contact_attack();
      return;
    }

  PlayerDamage(player_hit_points());
}


void
BossReleaseNative(u32 index_)
{
  Guardian *guardian;

  assert(index_ < g_COUNT);
  guardian = &g_GUARDIANS[index_];
  guardian->_bound = 0;
  guardian->_active = 0;
}


int
BossNativeTombstone(u32 index_)
{
  assert(index_ < g_COUNT);
  return (int)g_GUARDIANS[index_]._tombstone;
}

u32
BossNativeSourceCell(u32 index_)
{
  const Guardian *guardian;
  u32 column;
  u32 row;

  assert(index_ < g_COUNT);
  guardian = &g_GUARDIANS[index_];
  if(!guardian->_child)
    return guardian->_cell;
  column = ((u16)(guardian->_home_x / 4) >> 3);
  row = ((u16)guardian->_home_y >> 5);
  if((column >= gLevel.lw) || (row >= gLevel.lh))
    return ~0U;
  return ((row * gLevel.lw) + column);
}


int
BossNativePosition(u32 index_, s32 *x_, s32 *y_)
{
  const Guardian *guardian;

  assert((x_ != NULL) && (y_ != NULL));
  if(index_ >= g_COUNT)
    return 0;
  guardian = &g_GUARDIANS[index_];
  if(!guardian->_bound || !guardian->_active)
    return 0;
  *x_ = guardian->_x;
  *y_ = guardian->_y;
  return 1;
}


u16
BossSnapshotNative(u32 index_, u32 slot_)
{
  const Guardian *guardian;

  assert((index_ < g_COUNT) && (slot_ < GUARDIAN_LIMIT));
  guardian = &g_GUARDIANS[index_];
  if(!guardian->_child && !guardian->_dying && guardian->_active)
    {
      // Original8:3dc2..3dc7/4370..4375 sign-extends the current HP byte.
      g_HEALTH.remaining = (s32)(s8)(u8)(guardian->_strength - guardian->_hits);
      g_HEALTH.native_slot = (u8)slot_;
      g_HEALTH.active = 1;
    }
  if(guardian->_dying && guardian->_active)
    _finish_death(&g_GUARDIANS[index_]);
  return guardian->_definition[22];
}


int
BossNativeBannerState(s32 *height_, u32 *native_slot_)
{
  assert((height_ != NULL) && (native_slot_ != NULL));
  assert(!g_HEALTH.active || (g_HEALTH.native_slot < GUARDIAN_LIMIT));
  *height_ = g_HEALTH.remaining;
  *native_slot_ = g_HEALTH.native_slot;
  return (g_HEALTH.active && (g_HEALTH.remaining > 0));
}


void
BossDrawNativeSlot(Item bitmap_, u32 slot_, s32 camera_x_, s32 camera_y_, u32 queue_flags_)
{
  assert(slot_ < GUARDIAN_LIMIT);
  _render_range(bitmap_, &g_NATIVE_RANGES[slot_], camera_x_, camera_y_, (queue_flags_ & 128U));
}


void
BossDrawEffects(Item bitmap_, s32 camera_x_, s32 camera_y_)
{
  _render_range(bitmap_, &g_EFFECT_RANGE, camera_x_, camera_y_, 0U);
}


int
BossSpawnTemplate(u32 native_slot_, u32 type_, s32 x_, s32 y_, s32 facing_)
{
  const u8 *definition;
  Guardian *child;

  if((g_BLOB == NULL) || (type_ == 0U) || (type_ >= 122U))
    return 0;
  definition = _definition(type_);
  if((definition == NULL) || (definition[0] != 47U))
    return 0;
  assert(native_slot_ < GUARDIAN_LIMIT);
  if(native_slot_ >= g_COUNT)
    g_COUNT = (native_slot_ + 1U);
  child = &g_GUARDIANS[native_slot_];
  memset(child, 0, sizeof(*child));
  child->_definition = definition;
  child->_geometry_key = GUARDIAN_GEOMETRY_INVALID_KEY;
  child->_home_x = x_;
  child->_home_y = y_;
  child->_x = x_;
  child->_animation = (_read_u16(definition + 8) & 127U);
  child->_y = ((y_ + TILE_SIZE) - EventAnimOffset((u16)child->_animation));
  child->_facing = facing_;
  if(facing_ > 0)
    child->_animation = (_read_u16(definition + 10) & 127U);
  child->_strength = definition[1];
  child->_quota = definition[GUARDIAN_ALLOWANCE_OFFSET];
  child->_bullet = definition[3];
  child->_native_slot = native_slot_;
  child->_bound = 1;
  child->_active = 1;
  child->_child = 1;
  // Construction does not submit art; an earlier slot waits until next traversal.
  _geometry(child);
  return (int)(native_slot_ + 1U);
}


int
BossTemplateActive(u32 pool_index_)
{
  if(pool_index_ >= g_COUNT)
    return 0;
  return (g_GUARDIANS[pool_index_]._active && g_GUARDIANS[pool_index_]._child);
}




int
BossShotNative(u32 index_, const ProjectileRect *shot_, ProjectileHit *hit_)
{
  assert((index_ < g_COUNT) && (shot_ != NULL) && (hit_ != NULL));
  if(!_overlaps(&g_GUARDIANS[index_], shot_))
    return 0;
  return BossWoundNative(index_, 1U, hit_);
}


int
BossWoundNative(u32 index_, u32 damage_, ProjectileHit *hit_)
{
  Guardian *guardian;
  GuardianWoundSource source;

  assert((index_ < g_COUNT) && (damage_ > 0U) && (hit_ != NULL));
  guardian = &g_GUARDIANS[index_];
  if(!guardian->_bound || !guardian->_active)
    return 0;
  source = (damage_ == 1U) ? GuardianWoundSource_PROJECTILE : GuardianWoundSource_BLAST;
  if(!_wound(guardian, damage_, source))
    return 0;
  hit_->movement = guardian->_definition[0];
  hit_->play_impact = (guardian->_child && guardian->_active &&
                      (guardian->_strength > guardian->_hits) &&
                      (EventMultiB(guardian->_definition[22]) == 0));
  return 1;
}


int
BossTargetNative(u32 index_, s32 bird_x_, s32 bird_y_, int facing_)
{
  const Guardian *guardian;
  u32 modifier;

  assert(index_ < g_COUNT);
  guardian = &g_GUARDIANS[index_];
  modifier = 8U;
  if(guardian->_child)
    {
      modifier = 0U;
      if(guardian->_definition[0] == 51U)
        modifier = guardian->_alternate;
    }

  if(!guardian->_bound || !guardian->_active || guardian->_dying ||
     (guardian->_definition[0] == 60U) ||
     ((modifier != 0U) && (modifier != 8U) && (modifier != 21U)))
    return 0;
  return ((guardian->_y > (bird_y_ - 16)) &&
          (guardian->_y < (bird_y_ + 48)) &&
          ((facing_ > 0) ? ((bird_x_ / 4) < (guardian->_x / 4))
                         : ((bird_x_ / 4) > (guardian->_x / 4))));
}


void
BossSpawnEffect(u32 animation_, s32 x_, s32 y_, u32 flags_)
{
  u32 i;
  s32 dx;
  s32 dy;

  if((animation_ & 128U) == 0U)
    {
      _effect(((animation_ & 127U) | (flags_ & 128U)), x_, y_, 0, 0, 0, 0);
      return;
    }

  for(i = 0; i < 6U; i++)
    {
      dx = ((1 - (s32)(i % 3U)) * 4);
      dy = (3 - (s32)native_actor_random(6U));
      _effect((animation_ & 127U), x_, y_, dx, dy, 1, 0);
    }
}


void
BossSpawnMovingEffect(u32 animation_, s32 x_, s32 y_, s32 dx_, s32 dy_)
{
  _effect((animation_ & 127U), x_, y_, dx_, dy_, 1, 0);
}


void
BossSpawnContactEffect(u32 sprite_, s32 x_, s32 y_, s32 dx_)
{
  _effect((sprite_ + 256U), x_, y_, dx_, -1, 1, 1);
}




static
void
_panic(const char *reason_)
{
  kprintf("guardian: %s\n", reason_);
  for(;;)
    {
    }
}


static
u32
_read_u16(const u8 *bytes_)
{
  return (((u32)bytes_[0] << 8) | bytes_[1]);
}


static
const u8 *
_definition(u32 type_)
{
  const u8 *record;
  u32 i;

  for(i = 0; i < g_BLOB[4]; i++)
    {
      record = (g_BLOB + 5U + (i * GUARDIAN_RECORD_BYTES));
      if((_read_u16(record + 20) == (u32)LevelCurrentIndex()) && (record[22] == type_))
        return record;
    }

  return NULL;
}


static
void
_normalize_templates(const u8 *types_, u32 count_)
{
  u8 *record;
  u32 modifier;
  u32 difficulty = (u32)MenuChosenDifficulty();
  u32 i;

  for(i = 0; i < g_BLOB[4]; i++)
    {
      record = (g_BLOB + 5U + (i * GUARDIAN_RECORD_BYTES));
      if(_read_u16(record + 20) != (u32)LevelCurrentIndex())
        continue;
      if(record[22] >= count_)
        _panic("guardian template exceeds EVN1 table");
      // Placed guardians and dynamic children both require a matching record.
      g_NATIVE_DRAW_LIMIT = GUARDIAN_DRAW_LIMIT;
      modifier = types_[((u32)record[22] * 16U) + 8U];
      if((modifier == 8U) && (difficulty != 0U))
        record[1] = (u8)(record[1] + ((difficulty + 1U) * 10U));
      else if((modifier == 0U) && (difficulty == 3U) && ((s8)record[1] > 0))
        ++record[1];
      if((record[6] == 0U) && (modifier != 32U) &&
         (record[0] != 37U) && (record[0] != 38U))
        record[6] = 255U;
    }
}




static
void
_admit_guardian(Guardian *guardian_, u32 slot_)
{
  const u8 *definition = guardian_->_definition;
  u32 cell = guardian_->_cell;

  memset(guardian_, 0, sizeof(*guardian_));
  guardian_->_definition = definition;
  guardian_->_cell = cell;
  guardian_->_geometry_key = GUARDIAN_GEOMETRY_INVALID_KEY;
  guardian_->_home_x = ((s32)(cell % gLevel.lw) * TILE_SIZE);
  guardian_->_home_y = ((s32)(cell / gLevel.lw) * TILE_SIZE);
  guardian_->_x = guardian_->_home_x;
  guardian_->_animation = (_read_u16(definition + 8) & 127U);
  guardian_->_y = ((guardian_->_home_y + TILE_SIZE) -
                  EventAnimOffset((u16)guardian_->_animation));
  guardian_->_facing = (s8)definition[6];
  if(guardian_->_facing == 0)
    guardian_->_facing = -1;
  guardian_->_strength = definition[1];
  guardian_->_quota = definition[GUARDIAN_ALLOWANCE_OFFSET];
  guardian_->_bullet = definition[3];
  guardian_->_active = 1;
  guardian_->_bound = 1;
  guardian_->_native_slot = slot_;
  guardian_->_frame = native_actor_random(31U);
  if(definition[0] == 59U)
    {
      if(g_SNAKE_ORDER == GUARDIAN_SNAKE_ORDER_UNSET)
        g_SNAKE_ORDER = ((u32)EventMultiA(definition[22]) |
                         ((u32)EventMultiB(definition[22]) << 1));
      guardian_->_contact_frame = guardian_->_frame;
    }
  if(definition[0] == 41U)
    guardian_->_counter = (u32)EventPieceSize(definition[22]);
  _geometry(guardian_);
}


static
void
_spawn_children(Guardian *parent_, u32 count_, s32 x_, s32 y_,
                  u32 type_, s32 facing_)
{
  Guardian *child;
  const u8 *definition = _definition(type_);
  u32 i;
  u32 slot;
  int native_slot;

  if(definition == NULL)
    _panic("missing native guardian companion template");
  for(i = 0; i < count_; i++)
    {
      native_slot = EventRegisterBossChild();
      if(native_slot == 0)
        return;
      slot = (u32)(native_slot - 1);
      if(slot >= g_COUNT)
        g_COUNT = (slot + 1U);

      child = &g_GUARDIANS[slot];
      memset(child, 0, sizeof(*child));
      child->_geometry_key = GUARDIAN_GEOMETRY_INVALID_KEY;
      child->_definition = definition;
      child->_x = x_;
      child->_y = y_;
      child->_home_x = x_;
      child->_home_y = y_;
      child->_facing = facing_ ? facing_ : (s8)definition[6];
      if(child->_facing == 0)
        child->_facing = -1;
      child->_strength = definition[1];
      child->_quota = definition[GUARDIAN_ALLOWANCE_OFFSET];
      child->_bullet = definition[3];
      child->_active = 1;
      child->_child = 1;
      child->_native_slot = slot;
      child->_bound = 1;
      if(definition[0] == 51U)
        child->_cycle = slot;
      child->_parent = (u32)(parent_ - g_GUARDIANS);
      child->_alternate = ((i * 256U) / count_);
      child->_animation = (_read_u16(definition + 8) & 127U);
      child->_y = ((child->_y + TILE_SIZE) - EventAnimOffset((u16)child->_animation));
    }
}


static
u32
_step(Guardian *guardian_, s32 player_x_, s32 player_y_)
{
  u32 movement = guardian_->_definition[0];
  u32 divisor = ((u32)guardian_->_definition[23] + 1U);
  u32 length;
  u32 paint_phase = 0;

  assert(guardian_->_bound);

  if(guardian_->_dying)
    {
      _death(guardian_);
      return 0;
    }

  // Original8:47c3/4819 selects right for zero as well as positive direction.
  guardian_->_animation = (_read_u16(guardian_->_definition +
                         ((guardian_->_facing >= 0) ? 10 : 8)) & 127U);
  if(_shoot(guardian_))
    {
      _geometry(guardian_);
      return 0;
    }

  if((movement == 0U) || (movement == 3U) || (movement == 41U) ||
     (movement == 44U) || (movement == 47U) || (movement == 49U) ||
     (movement == 51U) || (movement == 61U))
    {
      guardian_->_frame_age = ((guardian_->_frame_age + 1U) & 255U);
      if(guardian_->_frame_age >= divisor)
        {
          guardian_->_frame_age = 0;
          guardian_->_frame = ((guardian_->_frame + 1U) & 255U);
        }
    }

  if((movement != 59U) && (movement != 60U) && (movement != 62U))
    {
      // Original8:47ea..47f4/483c..4846 normalizes record7 before the callback.
      length = (u32)EventAnimLength((u16)guardian_->_animation);
      if(length != 0U)
        guardian_->_frame %= length;
    }

  switch(movement)
    {
    case 0:
    case 3:
      _standard(guardian_, (player_x_ - 16));
      break;
    case 41:
      _med(guardian_);
      break;
    case 44:
      _jumper(guardian_, (player_x_ - 16));
      break;
    case 46:
      _final(guardian_, (player_x_ - PLAYER_BODY_HALF_WIDTH),
             (player_y_ - PLAYER_BODY_HEIGHT));
      break;
    case 47:
      _thrown_child(guardian_);
      break;
    case 48:
      _shell(guardian_, (player_x_ - 16));
      break;
    case 49:
      _switcher(guardian_);
      break;
    case 51:
      paint_phase = guardian_->_phase;
      _final_child(guardian_);
      break;
    case 52:
      _charger(guardian_, (player_x_ - 16));
      break;
    case 59:
      _snake(guardian_, (player_x_ - 16));
      break;
    case 60:
      _deck(guardian_);
      break;
    case 61:
      _homing_child(guardian_, (player_x_ - PLAYER_BODY_HALF_WIDTH),
                    (player_y_ - PLAYER_BODY_HEIGHT));
      break;
    case 62:
      _queen(guardian_, (player_x_ - PLAYER_BODY_HALF_WIDTH),
             (player_y_ - PLAYER_BODY_HEIGHT));
      break;
    case 63:
      _orbit_child(guardian_);
      break;
    default:
      _panic("unsupported movement in original guardian metadata");
      break;
    }

  _geometry(guardian_);
  return paint_phase;
}



static
void
_med(Guardian *guardian_)
{
  u32 type = guardian_->_definition[22];
  s32 probe_x;
  const u8 *info;
  EventFrameRef piece;
  u32 i;
  s32 x;
  s32 y;
  s32 dx;
  s32 dy;

  // DOS 8:118b: local byte counter drives an eight, not global elapsed-time hover.
  if((guardian_->_strength - guardian_->_hits) > (guardian_->_strength / 2U))
    {
      guardian_->_x = (guardian_->_home_x +
                      (native_actor_wave((u16)((guardian_->_counter * 4U) + 255U),
                                         (u16)EventMultiA(type)) * 4));
      guardian_->_y = (guardian_->_home_y +
                      native_actor_wave((u16)(guardian_->_counter * 8U),
                                        (u16)EventMultiB(type)));
      guardian_->_counter = ((guardian_->_counter + 1U) & 255U);
      guardian_->_facing = (guardian_->_counter < 128U) ? -1 : 1;
      return;
    }

  if(!guardian_->_alternate)
    {
      guardian_->_alternate = 1;
      if((_read_u16(guardian_->_definition + 12) & 127U) !=
         (_read_u16(guardian_->_definition + 8) & 127U))
        {
          info = EventAnimInfo((u16)(_read_u16(guardian_->_definition +
                               ((guardian_->_facing > 0) ? 10 : 8)) & 127U));
          if((info != NULL) && info[2])
            _effect(info[2], (guardian_->_x + ((s32)(s8)info[3] * 4)),
                    (guardian_->_y + (s8)info[4]), (guardian_->_facing * 4), 1, 1, 1);
        }
    }
  guardian_->_animation = (_read_u16(guardian_->_definition +
                         ((guardian_->_facing > 0) ? 14 : 12)) & 127U);
  if(guardian_->_phase == 0U)
    {
      guardian_->_x += (guardian_->_facing * 4);
      probe_x = (guardian_->_facing < 0) ? guardian_->_x : (guardian_->_x + guardian_->_width);
      if(_native_solid(probe_x, (guardian_->_y + 10)))
        guardian_->_facing = -guardian_->_facing;
      guardian_->_fire_counter = 0;
      guardian_->_y += guardian_->_velocity_y;
      if(((g_TICK & 3U) == 0U) && (guardian_->_velocity_y < 7))
        guardian_->_velocity_y++;
      if(guardian_->_y > 417)
        {
          probe_x = ((guardian_->_x / 4) + ((guardian_->_facing < 0) ? 7 : 13));
          if(_tile((probe_x / 8), 14) != 5U)
            guardian_->_phase = 1;
          guardian_->_velocity_y = -7;
        }

      return;
    }

  guardian_->_phase++;
  guardian_->_fire_counter = 0;
  if(guardian_->_phase < 21U)
    guardian_->_y += ((g_TICK & 3U) < 2U) ? -1 : 1;
  else
    {
      probe_x = ((guardian_->_x / 4) + ((guardian_->_facing < 0) ? 7 : 13));
      _set_tile((probe_x / 8), 14, 5U);
      for(i = 0; i < 8U; i++)
        {
          x = ((probe_x + (s32)native_actor_random(5U)) * 4);
          y = ((guardian_->_y + 30) + (s32)native_actor_random(20U));
          dx = (((s32)native_actor_random(4U) - 1) * 4);
          dy = ((s32)native_actor_random(16U) - 8);
          if(EventAnimFrame(44U, (u8)i, &piece))
            _effect((256U + piece.sprite), x, y, dx, dy, 1, 1);
        }
      guardian_->_phase = 0;
      guardian_->_y -= 8;
    }
}


static
void
_jumper(Guardian *guardian_, s32 player_x_)
{
  s32 angle;
  s32 old_x;
  s32 probe;

  // DOS 8:1554: three approach eights followed by targeted cross-arena leaps.
  if(guardian_->_phase < 3U)
    {
      angle = (s32)((guardian_->_counter * 4U) + 256U);
      guardian_->_facing = (native_actor_wave((u16)(angle + 255), 128U) > 0) ? 1 : -1;
      guardian_->_x = (guardian_->_home_x +
                      (native_actor_wave((u16)angle, 80U) * 4));
      guardian_->_y = ((guardian_->_home_y + 20) -
                      native_actor_wave((u16)((guardian_->_counter * 8U) + 768U), 40U));
      guardian_->_counter = ((guardian_->_counter + 1U) & 255U);
      if((guardian_->_counter & 127U) == 0U)
        guardian_->_phase++;
      guardian_->_fire_counter = 0;
      return;
    }

  if(guardian_->_phase == 3U)
    {
      guardian_->_phase = 4;
      guardian_->_counter = 0;
    }

  if(guardian_->_counter == 0U)
    {
      if((guardian_->_phase == 4U) || (guardian_->_phase == 5U))
        guardian_->_target_x = (((player_x_ + 16) / 32) * 32);
      else if(guardian_->_phase == 10U)
        guardian_->_target_x = ((s32)native_actor_random(40U) * 32);
    }

  if((guardian_->_phase != 4U) && (guardian_->_phase != 5U) && (guardian_->_phase != 10U))
    {
      guardian_->_facing = (player_x_ < guardian_->_x) ? -1 : 1;
      if(guardian_->_fire_counter == 0U)
        guardian_->_phase++;
      return;
    }

  guardian_->_fire_counter = 1;
  old_x = guardian_->_x;
  guardian_->_x -= ((((guardian_->_x - guardian_->_target_x) / 4) *
                     (s32)guardian_->_counter) / 128) * 4;
  guardian_->_facing = (guardian_->_x < old_x) ? -1 : 1;
  probe = (guardian_->_x + ((guardian_->_facing < 0) ? 0 : 56));
  if(_native_solid(probe, (guardian_->_y + 20)) &&
     _native_solid(probe, (guardian_->_y + 40)))
    guardian_->_counter = 128;
  else
    guardian_->_counter++;
  if(guardian_->_counter < 128U)
    return;
  guardian_->_counter = 0;
  guardian_->_phase++;
  if(guardian_->_phase > 10U)
    guardian_->_phase = 0;
  if(guardian_->_phase == 6U)
    guardian_->_fire_counter = (guardian_->_definition[4] - 1U);
}


static
void
_final(Guardian *guardian_, s32 player_x_, s32 player_y_)
{
  s32 speed;
  s32 target;

  // DOS 8:17db: run, tall leap, short leap, directional wind, return.
  guardian_->_frame_age = 0;
  guardian_->_animation = 0;
  switch(guardian_->_phase)
    {
    case 0:
      if(guardian_->_counter == 0U)
        {
          guardian_->_counter = 1;
          guardian_->_x = guardian_->_home_x;
          guardian_->_y = (guardian_->_home_y + 32 - EventAnimOffset(1U));
          guardian_->_facing = -1;
        }

      guardian_->_x -= 4;
      guardian_->_animation = 1;
      if((g_TICK % 5U) == 0U)
        guardian_->_frame = ((guardian_->_frame + 1U) & 255U);
      if(guardian_->_x < 160)
        {
          guardian_->_counter = 0;
          guardian_->_phase = 1;
        }

      break;
    case 1:
    case 2:
      _final_leap(guardian_);

      guardian_->_counter++;
      if(guardian_->_counter > 200U)
        {
          guardian_->_counter = 0;
          guardian_->_phase++;
        }

      break;
    case 3:
      if(guardian_->_counter < 4U)
        level_set_shake(0, ((s32)native_actor_random(20U) - 10));
      guardian_->_y = (guardian_->_home_y + 32 - EventAnimOffset(1U));
      guardian_->_facing = ((guardian_->_x + 32) < player_x_) ? 1 : -1;
      guardian_->_animation = (guardian_->_facing > 0) ? 17U : 16U;
      guardian_->_frame = 0;
      if(player_y_ > (guardian_->_home_y - 32))
        {
          speed = player_horizontal_speed();
          target = ((guardian_->_facing > 0) ? -(2 * FIX_SCALE) : (2 * FIX_SCALE));
          if((guardian_->_facing > 0) || (player_x_ < guardian_->_x))
            {
              // 8:1a99..1b00 drags the speed one pixel per tick toward two.
              if(speed < target)
                speed += FIX_SCALE;
              else if(speed > target)
                speed -= FIX_SCALE;
              player_set_horizontal_speed(speed);
            }
        }

      guardian_->_counter++;
      if(guardian_->_counter > 200U)
        {
          guardian_->_counter = 0;
          guardian_->_phase = 4;
        }

      break;
    case 4:
      guardian_->_x += 4;
      guardian_->_facing = 1;
      guardian_->_animation = 2;
      if((g_TICK % 5U) == 0U)
        guardian_->_frame = ((guardian_->_frame + 1U) & 255U);
      if(guardian_->_x >= guardian_->_home_x)
        {
          guardian_->_counter = 0;
          guardian_->_phase = 0;
        }

      break;
    default:
      _panic("invalid native final-guardian phase");
      break;
    }
}


static
void
_final_leap(Guardian *guardian_)
{
  int tall = (guardian_->_phase == 1U);

  if(guardian_->_counter == 0U)
    {
      guardian_->_velocity_y = tall ? -9 : -3;
      if(tall)
        guardian_->_facing = -1;
    }

  if(!tall || (guardian_->_facing < 0))
    {
      guardian_->_y += guardian_->_velocity_y;
      if(tall && (guardian_->_x > 0))
        guardian_->_x -= 4;
      else if(!tall && (guardian_->_x < 320))
        guardian_->_x += 4;
      if((guardian_->_counter & 3U) == 0U)
        guardian_->_velocity_y++;
      guardian_->_animation = (!tall && (guardian_->_velocity_y >= 0)) ? 13U : 12U;
      guardian_->_frame = (guardian_->_velocity_y < 0) ? 0U : 1U;
    }

  if(tall && (guardian_->_x == 0) &&
     _native_solid(0, (guardian_->_y + EventAnimOffset(12U))))
    {
      if(guardian_->_facing < 0)
        guardian_->_shock = 5;
      guardian_->_facing = 1;
      guardian_->_animation = 4;
      guardian_->_frame = 0;
    }
  else
    guardian_->_fire_counter = 0;
  if(!tall && (guardian_->_y > (guardian_->_home_y - 100)) &&
     _native_solid(guardian_->_x, (guardian_->_y + EventAnimOffset(13U))))
    {
      guardian_->_counter = 200;
      guardian_->_shock = 4;
    }
}


static
void
_shell(Guardian *guardian_, s32 player_x_)
{
  const u8 *spawn_art;
  u32 animation;
  s32 difference;
  u32 entry = guardian_->_phase;

  // DOS 8:1f2f: five outer shells, charge/return/rest, then exposed patrol.
  guardian_->_fire_counter = 0;
  player_x_ &= ~3;
  switch(guardian_->_phase)
    {
    case 0:
      guardian_->_shells = 5;
      guardian_->_phase = 1;
      break;
    case 1:
      if(guardian_->_counter == 0U)
        {
          guardian_->_counter = 1;
          guardian_->_target_x = player_x_;
          if((player_x_ > (guardian_->_home_x - 64)) && (player_x_ < guardian_->_home_x))
            guardian_->_target_x = (guardian_->_home_x - 64);
          else if((player_x_ >= guardian_->_home_x) && (player_x_ < (guardian_->_home_x + 128)))
            guardian_->_target_x = (guardian_->_home_x + 128);
          guardian_->_x = guardian_->_home_x;
          guardian_->_y = (guardian_->_home_y + 32 - EventAnimOffset(1U));
        }

      difference = (guardian_->_target_x - guardian_->_x);
      if(difference != 0)
        {
          guardian_->_facing = (difference < 0) ? -1 : 1;
          guardian_->_x += (guardian_->_facing * 4);
          if(guardian_->_shells)
            guardian_->_animation = (_read_u16(guardian_->_definition +
                                   ((guardian_->_facing > 0) ? 18 : 16)) & 127U);
        }

      if(_abs(difference) <= 4)
        {
          guardian_->_phase = 2;
          guardian_->_counter = 0;
        }

      break;
    case 2:
      if(guardian_->_shells)
        {
          // 8:1f33/1f71 clears the temporary art index on entry and
          // dispatches directly to phase 2. 8:213d..217e uses AINF row 0,
          // a +20 Y bias and authored LEVEL0.022 type 1 raw direction 1.
          spawn_art = EventAnimInfo(0);
          if(spawn_art == NULL)
            _panic("missing native Shell spawn animation");
          guardian_->_shells--;
          _spawn_children(guardian_, 1U,
                          (s16)(u16)((guardian_->_x / 4) + (s8)spawn_art[0]) * 4,
                          (s16)(u16)(guardian_->_y + 20 + (s8)spawn_art[1]),
                          4U, 1);
          guardian_->_phase = 3;
        }
      else
        guardian_->_phase = 5;
      break;
    case 3:
      difference = (guardian_->_home_x - guardian_->_x);
      guardian_->_facing = (difference < 0) ? -1 : 1;
      if(difference != 0)
        guardian_->_x += (guardian_->_facing * 4);
      if(guardian_->_x == guardian_->_home_x)
        {
          guardian_->_counter = 0;
          guardian_->_phase = 4;
        }

      break;
    case 4:
      guardian_->_frame = 1;
      guardian_->_counter++;
      if(guardian_->_counter > 200U)
        {
          guardian_->_counter = 0;
          guardian_->_phase = 1;
        }

      break;
    case 5:
      guardian_->_x += (guardian_->_facing * 4);
      if(guardian_->_x < 96)
        guardian_->_facing = 1;
      else if(guardian_->_x > (guardian_->_home_x + 64))
        guardian_->_facing = -1;
      break;
    default:
      _panic("invalid native shell-guardian phase");
      break;
    }

  if(((entry == 1U) || (entry == 3U) || (entry == 5U)) && ((g_TICK % 5U) == 0U))
    guardian_->_frame = ((guardian_->_frame + 1U) & 255U);
  animation = (_read_u16(guardian_->_definition +
               ((guardian_->_facing > 0) ? 10 : 8)) & 127U);
  if((guardian_->_phase != 1U) || !guardian_->_shells)
    guardian_->_animation = animation;
  g_SHELL_TARGET_X = guardian_->_x;
  g_SHELL_TARGET_Y = guardian_->_y;
  g_SHELL_TARGET_FACING = guardian_->_facing;
}


static
void
_switcher(Guardian *guardian_)
{
  s32 probe;
  u32 speed = _read_u16(guardian_->_definition + 24);

  // DOS 8:2364 alternates the real BULT rows 4 and 9 on each firing cycle.
  if(guardian_->_fire_counter == 0U)
    {
      guardian_->_bullet = (guardian_->_bullet == 4U) ? 9U : 4U;
      guardian_->_alternate = 1;
    }

  guardian_->_cycle++;
  if(guardian_->_cycle < speed)
    return;
  guardian_->_cycle = 0;
  probe = (guardian_->_x + ((guardian_->_facing < 0) ? -4 : guardian_->_width));
  if((guardian_->_x < 8) ||
     _native_solid(probe, ((guardian_->_y + 2) + (guardian_->_height / 2))))
    guardian_->_facing = (guardian_->_facing < 0) ? 1 : -1;
  else
    guardian_->_x += (guardian_->_facing < 0) ? -4 : 4;
}


static
void
_charger(Guardian *guardian_, s32 player_x_)
{
  u32 entry = guardian_->_phase;

  // DOS 8:2481: depart, select Jazz's lane, sinusoidal leap, return home.
  switch(guardian_->_phase)
    {
    case 0:
      if(guardian_->_counter == 0U)
        {
          guardian_->_counter = 1;
          guardian_->_x = guardian_->_home_x;
          guardian_->_y = (guardian_->_home_y + 32 - EventAnimOffset(1U));
          guardian_->_facing = (player_x_ < guardian_->_x) ? -1 : 1;
        }

      guardian_->_x += (guardian_->_facing * 4);
      // 8:2532 looks twenty native units ahead on the home row.
      if((guardian_->_facing < 0) ? (guardian_->_x < 96) :
         _native_solid((guardian_->_x + 80), guardian_->_home_y))
        {
          guardian_->_counter = 0;
          guardian_->_phase = 1;
        }

      break;
    case 1:
      guardian_->_target_x = ((player_x_ / 32) * 32);
      guardian_->_facing = (guardian_->_target_x < ((guardian_->_x / 32) * 32)) ? -1 : 1;
      guardian_->_phase = 3;
      break;
    case 2:
      guardian_->_y = (guardian_->_home_y + 32 - EventAnimOffset(1U));
      if(guardian_->_x > guardian_->_home_x)
        {
          guardian_->_facing = -1;
          guardian_->_x -= 4;
        }
      else if(guardian_->_x < guardian_->_home_x)
        {
          guardian_->_facing = 1;
          guardian_->_x += 4;
        }
      else
        {
          guardian_->_counter = 0;
          guardian_->_phase = 0;
        }

      break;
    case 3:
      guardian_->_fire_counter = 0;
      if((guardian_->_facing < 0) && (guardian_->_x > 96))
        guardian_->_x -= 4;
      else if((guardian_->_facing > 0) && (guardian_->_x < 512))
        guardian_->_x += 4;
      guardian_->_counter++;
      guardian_->_y = (guardian_->_home_y + 32 - EventAnimOffset(1U) -
                      native_actor_wave((u16)(guardian_->_counter * 8U), 120U));
      if(guardian_->_counter == 62U)
        guardian_->_shock = 5;
      if(guardian_->_counter > 63U)
        {
          guardian_->_counter = 0;
          guardian_->_phase = 2;
        }

      break;
    default:
      _panic("invalid native charging-guardian phase");
      break;
    }

  guardian_->_animation = (_read_u16(guardian_->_definition +
                         ((guardian_->_facing > 0) ? 10 : 8)) & 127U);
  if((entry != 1U) && ((g_TICK & ((entry == 3U) ? 15U : 3U)) == 0U))
    guardian_->_frame = ((guardian_->_frame + 1U) & 255U);
}


static
void
_snake(Guardian *guardian_, s32 player_x_)
{
  u32 animate = ((g_TICK & 3U) == 0U);
  u32 animation;
  int aimed = ((MenuChosenDifficulty() > 1) && !player_is_ducking());

  player_x_ &= ~3;

  // DOS 8:279e: teleports alternate with walking between the two ends;
  // the spit-open states use dedicated 126/127 animations and original BULT.
  if((guardian_->_phase == 0U) || (guardian_->_phase == 4U))
    {
      if(guardian_->_counter == 0U)
        {
          guardian_->_counter = 1;
          guardian_->_frame = 0;
          if(guardian_->_phase == 0U)
            {
              guardian_->_x = guardian_->_home_x;
              guardian_->_y = (guardian_->_home_y - 12);
            }

          guardian_->_facing = (guardian_->_phase == 0U) ? -1 : 1;
        }

      if(guardian_->_mouth == 0U)
        {
          guardian_->_animation = (guardian_->_phase == 0U) ? 5U : 6U;
          if(animate)
            guardian_->_frame++;
          if(guardian_->_frame == 3U)
            {
              guardian_->_mouth = 32;
              guardian_->_frame = 0;
              guardian_->_animation = (guardian_->_phase == 0U) ? 126U : 127U;
            }
          else if(guardian_->_frame >= 6U)
            {
              if(guardian_->_phase == 0U)
                {
                  guardian_->_phase = (g_SNAKE_ORDER & 2U) ? 1U : 3U;
                  g_SNAKE_ORDER ^= 2U;
                }
              else
                {
                  guardian_->_phase = (g_SNAKE_ORDER & 1U) ? 7U : 5U;
                  g_SNAKE_ORDER ^= 1U;
                }
              guardian_->_counter = 0;
              guardian_->_frame = 5;
            }
        }
      else
        {
          // 8:281c..2833 and8:2aa7..2abe turn only toward an upright Jazz.
          if(guardian_->_phase == 0U)
            guardian_->_facing = (aimed && (player_x_ > guardian_->_x)) ? 1 : -1;
          else
            guardian_->_facing = (aimed && (player_x_ < guardian_->_x)) ? -1 : 1;
          guardian_->_animation = (guardian_->_facing > 0) ? 127U : 126U;
          guardian_->_mouth--;
          guardian_->_frame = guardian_->_mouth ? (g_TICK & 1U) : 4U;
          if((g_TICK & 7U) == 0U)
            {
              _effect((guardian_->_facing > 0) ? 124U : 125U,
                      (guardian_->_x + ((guardian_->_facing > 0) ? 24 : 8)),
                      (guardian_->_y + 16), 0, 0, 1, 0);
              bullets_spawn_enemy(guardian_->_definition[3],
                                  (guardian_->_x + ((guardian_->_facing > 0) ? 24 : 0)),
                                  (guardian_->_y + 22), guardian_->_facing);
            }
        }

      return;
    }

  if((guardian_->_phase == 3U) || (guardian_->_phase == 7U))
    {
      guardian_->_facing = (guardian_->_phase == 3U) ? -1 : 1;
      guardian_->_animation = (guardian_->_phase == 3U) ? 1U : 2U;
      guardian_->_x += (guardian_->_facing * 4);
      if(animate)
        guardian_->_frame++;
      if(((guardian_->_phase == 3U) && (guardian_->_x == 64)) ||
         ((guardian_->_phase == 7U) && (guardian_->_x == guardian_->_home_x)))
        {
          guardian_->_counter = 0;
          guardian_->_phase = (guardian_->_phase == 3U) ? 4U : 0U;
        }

      return;
    }

  animation = ((guardian_->_phase == 1U) || (guardian_->_phase == 5U)) ? 3U : 4U;
  if(guardian_->_counter == 0U)
    {
      guardian_->_counter = 1;
      guardian_->_frame = 0;
      if(guardian_->_phase == 2U)
        guardian_->_x = 64;
      else if(guardian_->_phase == 6U)
        guardian_->_x = guardian_->_home_x;
    }

  guardian_->_animation = animation;
  if(animate)
    guardian_->_frame++;
  if(guardian_->_frame < (u32)EventAnimLength((u16)animation))
    return;
  guardian_->_frame--;
  guardian_->_counter = 0;
  if(guardian_->_phase == 1U)
    guardian_->_phase = 2;
  else if(guardian_->_phase == 2U)
    guardian_->_phase = 4;
  else if(guardian_->_phase == 5U)
    guardian_->_phase = 6;
  else
    guardian_->_phase = 0;
}


static
void
_deck(Guardian *guardian_)
{
  u32 i;
  u32 children = 0;

  // DOS 8:2e8e: hit thirds remove separate machine components.
  guardian_->_phase = ((guardian_->_strength - guardian_->_hits) >
                     ((guardian_->_strength * 2U) / 3U)) ? 0U :
                     (((guardian_->_strength - guardian_->_hits) >
                      (guardian_->_strength / 3U)) ? 1U : 2U);
  guardian_->_x = (guardian_->_phase == 1U) ? 596 :
                  ((guardian_->_phase == 0U) ? 512 : 520);
  guardian_->_y = 224;
  guardian_->_animation = (29U + guardian_->_phase);
  guardian_->_frame = 0;
  if((guardian_->_phase > 0U) && (_tile(16, 7) == 163U))
    _set_tile(16, 7, 160U);
  if((guardian_->_phase > 1U) && (_tile(18, 7) == 165U))
    _set_tile(18, 7, 162U);
  if(((g_TICK & 63U) >> 3) == 4U)
    {
      for(i = 0; i < g_COUNT; i++)
        {
          if(g_GUARDIANS[i]._active && g_GUARDIANS[i]._child &&
             (g_GUARDIANS[i]._definition[0] == 61U))
            children++;
        }

      if(children == 0U)
        _spawn_children(guardian_, 3U, 672, 190, 116U, 0);
    }

  if(guardian_->_mouth == 0U)
    {
      if(((g_TICK & 63U) == 0U) && (native_actor_random(4U) == 0U))
        guardian_->_mouth = 1;
    }
  else
    {
      guardian_->_mouth++;
      if(guardian_->_mouth > 96U)
        guardian_->_mouth = 0;
    }

  if(EventNativeVisualFlash(guardian_->_native_slot) && (guardian_->_cannon == 0U))
    guardian_->_cannon = 1;
  if(guardian_->_cannon)
    {
      guardian_->_cannon++;
      if(guardian_->_cannon > 15U)
        guardian_->_cannon = 0;
    }
}


static
void
_queen(Guardian *guardian_, s32 player_x_, s32 player_y_)
{
  GuardianParticle *particle;
  s32 strength;
  s32 water = (gLevel.waterY / FIX_SCALE);
  u32 i;

  // DOS 8:3481: sine patrol followed by a 1024-tick contraction/suction cycle.
  if(!guardian_->_cycle)
    {
      _spawn_children(guardian_, ((u32)MenuChosenDifficulty() + 3U),
                      guardian_->_x, guardian_->_y, 116U, 0);
      guardian_->_cycle = 1;
      guardian_->_radius = 8;
    }

  if(guardian_->_phase == 0U)
    {
      guardian_->_x = (guardian_->_home_x + native_actor_wave((u16)g_TICK, 160U));
      guardian_->_mouth = (u32)(native_actor_wave((u16)g_TICK, 20U) + 60);
      guardian_->_counter++;
      if(guardian_->_counter > 255U)
        {
          guardian_->_phase = 1;
          guardian_->_counter = 0;
          guardian_->_radius = 192;
          for(i = 0; i < GUARDIAN_PARTICLES; i++)
            {
              g_PARTICLES[i]._angle = (s32)((i * 128U) + native_actor_random(80U));
              g_PARTICLES[i]._radius = (s32)(native_actor_random(12U) + 14U);
              g_PARTICLES[i]._age = (((s32)i * 2) - 100);
            }
        }
    }
  else
    {
      if(guardian_->_counter < 900U)
        {
          if(guardian_->_radius > 16U)
            guardian_->_radius--;
        }
      else if(guardian_->_radius < 192U)
        guardian_->_radius++;
      guardian_->_mouth = (u32)(native_actor_wave((u16)g_TICK, 20U) + 60);
      strength = (14 - (s32)(guardian_->_radius >> 4));
      if((strength > 8) && (_abs(player_x_ - guardian_->_x) < 120) && (player_y_ > water))
        player_shift_horizontal((player_x_ < guardian_->_x) ? 1 : -1);
      for(i = 0; i < GUARDIAN_PARTICLES; i++)
        {
          particle = &g_PARTICLES[i];
          if((guardian_->_counter >= 900U) && (particle->_age >= 63))
            continue;
          particle->_angle -= strength;
          particle->_age++;
          if((particle->_age > 63) && (guardian_->_counter < 900U))
            particle->_age = 0;
        }

      guardian_->_counter++;
      if(guardian_->_counter > 1023U)
        {
          guardian_->_phase = 0;
          guardian_->_counter = 0;
          guardian_->_radius = 8;
        }
    }

  if((guardian_->_y + 34) > water)
    guardian_->_y--;
  else if((guardian_->_y + 36) < water)
    guardian_->_y++;
  guardian_->_frame = (g_TICK >> 3);
}


static
void
_homing_child(Guardian *guardian_, s32 player_x_, s32 player_y_)
{
  s32 difference_x;
  s32 difference_y;
  s32 desired_x;
  s32 desired_y;
  s32 step;

  if(g_GUARDIANS[guardian_->_parent]._dying ||
     !g_GUARDIANS[guardian_->_parent]._active)
    {
      guardian_->_active = 0;
      return;
    }

  // DOS 8:31f0: shrinking orbit around Jazz, with difficulty-dependent pursuit.
  if(guardian_->_cycle == 0U)
    {
      difference_x = (player_x_ - guardian_->_x);
      difference_y = (player_y_ - guardian_->_y);
      guardian_->_radius = (u32)((difference_y < difference_x) ?
                          (_abs(difference_x) + (_abs(difference_y) / 2)) :
                          (_abs(difference_y) + (_abs(difference_x) / 2)));
      guardian_->_radius += native_actor_random(100U);
      guardian_->_counter = ((native_actor_random(64U) + 192U) & 255U);
      guardian_->_cycle = 1;
    }

  desired_x = (player_x_ - native_actor_wave((u16)(guardian_->_counter * 8U),
                                            (u16)(guardian_->_radius >> 2)));
  desired_y = ((player_y_ + 10) -
               native_actor_wave((u16)((guardian_->_counter * 4U) + 255U),
                                 (u16)(guardian_->_radius / 3U)));
  difference_x = (desired_x - guardian_->_x);
  if(difference_x != 0)
    {
      guardian_->_facing = (difference_x < 0) ? -1 : 1;
      step = (MenuChosenDifficulty() < 2) ? 1 : 2;
      if(_native_solid((guardian_->_x + (guardian_->_facing * 2)), guardian_->_y))
        step = 1;
      if(_abs(difference_x) < step)
        step = _abs(difference_x);
      guardian_->_x += (step * guardian_->_facing);
    }

  if(desired_y < guardian_->_y)
    guardian_->_y--;
  else if(desired_y > guardian_->_y)
    guardian_->_y++;
  guardian_->_counter = ((guardian_->_counter + 1U) & 255U);
  if(guardian_->_radius > 160U)
    guardian_->_radius--;
  guardian_->_animation = (_read_u16(guardian_->_definition +
                         ((guardian_->_facing > 0) ? 10 : 8)) & 127U);
}


static
void
_orbit_child(Guardian *guardian_)
{
  const Guardian *parent = &g_GUARDIANS[guardian_->_parent];
  u32 angle;

  // DOS 8:3a3c: native tentacles follow the queen's changing mouth radius.
  if(parent->_dying || !parent->_active)
    {
      guardian_->_strength = 0;
      guardian_->_counter += (g_TICK & 1U);
      if(!_native_solid(guardian_->_x, (guardian_->_y + 10)))
        guardian_->_y += (s32)guardian_->_counter;
      if(native_actor_random(10U) < 3U)
        _effect(18U, (guardian_->_x + 8), (guardian_->_y - 20), 0, 0, 1, 2);
      if((guardian_->_y > ((s32)gLevel.lh * TILE_SIZE)) ||
         _native_solid(guardian_->_x, (guardian_->_y + 10)))
        guardian_->_active = 0;
      return;
    }

  angle = (u32)(((s32)(guardian_->_alternate * 4U)) +
               (((s32)g_TICK * parent->_facing) * (MenuChosenDifficulty() + 2)));
  guardian_->_x = ((parent->_x + 14) +
                  native_actor_wave((u16)angle, (u16)parent->_mouth));
  guardian_->_y = ((parent->_y + 14) +
                  native_actor_wave((u16)(angle + 255U), (u16)parent->_mouth));
  guardian_->_animation = (_read_u16(guardian_->_definition + 8) & 127U);
  guardian_->_frame = 0;
}


// Contact and shots test the plain facing pair (record5/6), whatever is drawn.
static
u32
_contact_animation(const Guardian *guardian_)
{
  u32 field = (guardian_->_facing >= 0) ? 10U : 8U;

  if(guardian_->_definition[0] == 60U)
    return guardian_->_animation;
  if((guardian_->_definition[0] == 41U) && guardian_->_alternate)
    field += 4U;
  return (_read_u16(guardian_->_definition + field) & 127U);
}


static
u32
_contact_frame(const Guardian *guardian_)
{
  int length;

  if(guardian_->_definition[0] != 59U)
    return guardian_->_frame;
  // The snake draws from template state and never advances record7.
  length = EventAnimLength((u16)_contact_animation(guardian_));
  return ((length > 0) ? (guardian_->_contact_frame % (u32)length) :
                         guardian_->_contact_frame);
}


static
void
_thrown_child(Guardian *guardian_)
{
  EventFrameRef frame;
  const u8 *info = EventAnimInfo((u16)guardian_->_animation);
  s32 x = (guardian_->_x / 4);
  s32 probe;

  // DOS 8:5a98: walk one native unit a tick, end at a wall, and fall by four.
  if((info == NULL) ||
     !EventRawAnimFrame((u16)guardian_->_animation, (u8)guardian_->_frame, &frame))
    _panic("missing thrown piece animation");
  if(guardian_->_facing < 0)
    // The original indexes this offset by sprite number, not by frame.
    probe = (x - (s8)info[26U + frame.sprite] - 1);
  else
    probe = (x + (guardian_->_width / 4) + 1);
  if(_native_solid((probe * 4), guardian_->_y))
    guardian_->_active = 0;
  else
    guardian_->_x += (guardian_->_facing < 0) ? -4 : 4;
  if(!_native_solid(guardian_->_x,
                    (guardian_->_y + EventAnimOffset((u16)guardian_->_animation) + 4)))
    guardian_->_y += 4;
}


static
void
_final_child(Guardian *guardian_)
{
  // Original8:1bc2 serves movement51. Only movement48 writes the shared target.
  guardian_->_alternate = 0;
  switch(guardian_->_phase)
    {
    case 0:
      if((g_TICK & 3U) == 0U)
        guardian_->_velocity_y = ((guardian_->_velocity_y + 1) & 255);
      guardian_->_y += guardian_->_velocity_y;
      guardian_->_frame = 0;
      if(_native_solid((guardian_->_x + 12),
                        (guardian_->_y + EventAnimOffset((u16)guardian_->_animation))))
        {
          guardian_->_phase = 1;
          guardian_->_counter = 0;
          guardian_->_shock = 4;
        }

      break;
    case 1:
      guardian_->_alternate = 7;
      guardian_->_counter++;
      if(guardian_->_counter < 180U)
        guardian_->_frame = (guardian_->_counter / 60U);
      else
        {
          guardian_->_phase = 2;
          guardian_->_counter = 0;
        }

      break;
    case 2:
      guardian_->_alternate = 7;
      _child_crack(guardian_);
      guardian_->_phase = 3;
      guardian_->_counter = 1;
      break;
    case 3:
      _child_approach(guardian_);
      guardian_->_counter++;
      if(guardian_->_counter > 128U)
        {
          guardian_->_counter = 0;
          guardian_->_phase = 4;
        }

      break;
    case 4:
      _child_orbit(guardian_);
      break;
    default:
      _panic("invalid native loose-companion phase");
      break;
    }
}


static
void
_child_crack(Guardian *guardian_)
{
  EventFrameRef frame;
  s32 x;
  s32 y;
  s32 dx;
  s32 dy;
  u32 i;

  for(i = 0; i < 6U; i++)
    {
      // Keep the four native random calls ordered even when effects are full.
      x = (guardian_->_x + ((s32)native_actor_random(5U) * 4));
      y = (guardian_->_y + (s32)native_actor_random(20U));
      dx = (((s32)native_actor_random(4U) - 1) * 4);
      dy = ((s32)native_actor_random(16U) - 8);
      // Original8:1cf3..1d11 reads all six physical sprite slots, not frame modulo length.
      if(EventRawAnimFrame((u16)guardian_->_animation, (u8)i, &frame))
        _effect(((u32)frame.sprite + 256U), x, y, dx, dy, 1, 1);
    }
}


static
void
_child_approach(Guardian *guardian_)
{
  if(guardian_->_y < g_SHELL_TARGET_Y)
    guardian_->_y++;
  else if(guardian_->_y > g_SHELL_TARGET_Y)
    guardian_->_y--;
  guardian_->_facing = (guardian_->_x < g_SHELL_TARGET_X) ? 1 :
                      ((guardian_->_x > g_SHELL_TARGET_X) ? -1 : 0);
  if(guardian_->_y < (g_SHELL_TARGET_Y + 64))
    guardian_->_x += (guardian_->_facing * 4);
}


static
void
_child_orbit(Guardian *guardian_)
{
  s32 angle = ((-(s32)(g_TICK * 8U)) + ((s32)(guardian_->_cycle % 5U) * 205));

  guardian_->_x = ((g_SHELL_TARGET_X + 16) +
                  (native_actor_wave((u16)angle, 16U) * 4));
  guardian_->_y = ((g_SHELL_TARGET_Y + 24) +
                  native_actor_wave((u16)(angle + 255), 45U));
}


static
void
_clear_child_home_event(const Guardian *guardian_)
{
  u32 column = ((u16)(guardian_->_home_x / 4) >> 3);
  u32 row = ((u16)guardian_->_home_y >> 5);

  if((column < gLevel.lw) && (row < gLevel.lh))
    gLevel.grid[((((row * gLevel.lw) + column) * 2U) + 1U)] &= 128U;
}


static
void
_child_kill(Guardian *guardian_, GuardianWoundSource source_)
{
  u32 animation;

  if(source_ == GuardianWoundSource_CONTACT)
    _child_contact_effect(guardian_);
  else
    {
      animation = _read_u16(guardian_->_definition +
                           ((guardian_->_facing < 0) ? 12 : 14));
      if(((guardian_->_definition[0] == 51U) && (guardian_->_alternate == 7U)) ||
         (animation == 0U))
        animation = (source_ == GuardianWoundSource_BLAST) ?
                    EventNativeTntAnimation() :
                    bullets_target_death_animation(guardian_->_definition[0]);
      if(animation != 0U)
        BossSpawnEffect(animation, guardian_->_x, guardian_->_y, 0);
    }

  sfx_play_original_world(guardian_->_definition[7], guardian_->_x);
  if((guardian_->_definition[0] == 51U) && (guardian_->_alternate == 7U))
    {
      // Native9:19a9..1a58 and 5:2eef..2f7a clear the home event
      // on the lethal hit, but keep the slot until the contact pass.
      guardian_->_strength = 0;
      guardian_->_hits = 0;
      guardian_->_frame = 0;
      guardian_->_frame_age = 0;
      guardian_->_spent = 1;
      _clear_child_home_event(guardian_);
      return;
    }

  EventAddNativeKill();
  EventAddScore(guardian_->_definition[2]);
  _retire_child(guardian_);
}


static
void
_child_contact_effect(const Guardian *guardian_)
{
  EventFrameRef frame;
  s32 speed = (player_horizontal_speed() / FIX_SCALE);
  s32 dx;

  // Original5:3942..3991 throws the current facing sprite, not the BULT
  // explosion. Horizontal native quarters are converted back only once.
  if(speed == 0)
    dx = -guardian_->_facing;
  else
    dx = ((speed / 4) + ((speed > 0) ? 1 : -1));
  if(EventAnimFrame((u16)guardian_->_animation, (u8)guardian_->_frame, &frame))
    _effect(((u32)frame.sprite + 256U),
            guardian_->_x,
            guardian_->_y,
            (dx * 4),
            -1,
            1,
            1);
}



static
void
_retire_child(Guardian *guardian_)
{
  assert(guardian_->_child && guardian_->_bound);
  guardian_->_active = 0;
  _clear_child_home_event(guardian_);
}


static
void
_standard(Guardian *guardian_, s32 player_x_)
{
  s32 target = (guardian_->_x + (guardian_->_width / 2));
  u32 speed = _read_u16(guardian_->_definition + 24);

  guardian_->_facing = (player_x_ < target) ? -1 : 1;
  if(guardian_->_definition[0] != 3U)
    return;
  guardian_->_cycle++;
  if(guardian_->_cycle < speed)
    return;
  guardian_->_cycle = 0;
  if(((player_x_ + 6) < guardian_->_x) || ((player_x_ - 6) > (guardian_->_x + guardian_->_width)))
    guardian_->_x += (guardian_->_facing * 4);
}


static
int
_shoot(Guardian *guardian_)
{
  const u8 *info;
  u32 animation;
  u32 walking;
  u32 length;
  u32 penultimate;
  u32 period = guardian_->_definition[4];
  u32 divisor = ((u32)guardian_->_definition[23] + 1U);

  if(period == 0U)
    return 0;
  guardian_->_fire_counter = ((guardian_->_fire_counter + 1U) & 255U);
  if(guardian_->_fire_counter < period)
    return 0;
  // Template storage begins at native DS:C54C, so DS:C54D is byte1,
  // the allowance, not period13. Zero template allowance means unlimited.
  if((guardian_->_child ?
        EventNativeAllowance(guardian_->_native_slot) :
        guardian_->_definition[GUARDIAN_ALLOWANCE_OFFSET]) &&
     (guardian_->_quota == 0U))
    return 0;
  guardian_->_quota = ((guardian_->_quota - 1U) & 255U);
  animation = (_read_u16(guardian_->_definition +
               ((guardian_->_facing > 0) ? 18 : 16)) & 127U);
  walking = (_read_u16(guardian_->_definition +
             ((guardian_->_facing > 0) ? 10 : 8)) & 127U);
  if((guardian_->_definition[0] == 49U) && (guardian_->_bullet == 4U) &&
     guardian_->_alternate)
    // 8:23bc..23e9: the plain shot takes its firing pair from template24/25.
    animation = (u32)((guardian_->_facing > 0) ? EventPieces(guardian_->_definition[22]) :
                                               EventPieceSize(guardian_->_definition[22]));
  if(guardian_->_fire_counter == period)
    guardian_->_frame = 0;

  guardian_->_animation = animation;
  length = (u32)EventAnimLength((u16)animation);
  if(animation != walking)
    {
      guardian_->_frame_age = ((guardian_->_frame_age + 1U) & 255U);
      if(guardian_->_frame_age >= divisor)
        {
          guardian_->_frame_age = 0;
          guardian_->_frame++;
        }

      if(guardian_->_frame >= length)
        {
          guardian_->_fire_counter = 0;
          guardian_->_frame = 0;
          guardian_->_animation = walking;
          return 0;
        }
    }

  penultimate = (length > 1U) ? (length - 2U) : 0U;
  if((animation == walking) || (guardian_->_frame == penultimate))
    {
      info = EventAnimInfo((u16)animation);
      if(info != NULL)
        bullets_spawn_enemy(guardian_->_bullet,
                            (guardian_->_x + ((s32)(s8)info[0] * 4)),
                            (guardian_->_y + (s8)info[1]),
                            guardian_->_facing);
      if(animation != walking)
        guardian_->_frame = ((guardian_->_frame + 1U) & 255U);
    }

  if(animation == walking)
    {
      guardian_->_fire_counter = 0;
      return 0;
    }

  return 1;
}


static
void
_geometry(Guardian *guardian_)
{
  Rect frame;
  u32 key = ((u32)(u16)guardian_->_animation | ((u32)(u8)guardian_->_frame << 16));

  // Keep the existing end-of-step geometry boundary: phase/facing/shooting
  // changes have selected their artwork, and relocation only changes origin.
  if(guardian_->_geometry_key == key)
    {
      guardian_->_left = (guardian_->_x + guardian_->_geometry_x);
      guardian_->_top = (guardian_->_y + guardian_->_geometry_y);
      return;
    }

  // Failed lookups retain native zero dimensions, never poison an earlier key.
  guardian_->_geometry_key = GUARDIAN_GEOMETRY_INVALID_KEY;
  guardian_->_width = 0;
  guardian_->_height = 0;
  if(!EventNativeFrameRect((u16)guardian_->_animation, (u8)guardian_->_frame, &frame))
    return;
  guardian_->_geometry_x = (frame.rect_XLeft * 4);
  guardian_->_geometry_y = frame.rect_YTop;
  guardian_->_geometry_key = key;
  guardian_->_left = (guardian_->_x + guardian_->_geometry_x);
  guardian_->_top = (guardian_->_y + guardian_->_geometry_y);
  guardian_->_width = ((frame.rect_XRight - frame.rect_XLeft) * 4);
  guardian_->_height = (frame.rect_YBottom - frame.rect_YTop);
}


static
int
_overlaps(const Guardian *guardian_, const ProjectileRect *shot_)
{
  const u8 *info;
  Rect frame;
  s32 x = (s16)(guardian_->_x / 4);
  s32 y = (s16)guardian_->_y;
  u16 animation = (u16)_contact_animation(guardian_);
  u8 contact_frame = (u8)_contact_frame(guardian_);
  u32 depth;

  if(!guardian_->_active || !guardian_->_bound)
    return 0;
  for(depth = 0; depth <= GUARDIAN_ACCESSORY_LIMIT; depth++)
    {
      if(EventNativeFrameRect(animation, contact_frame, &frame))
        {
          frame.rect_XLeft = (s16)(frame.rect_XLeft + x);
          frame.rect_XRight = (s16)(frame.rect_XRight + x);
          frame.rect_YTop = (s16)(frame.rect_YTop + y);
          frame.rect_YBottom = (s16)(frame.rect_YBottom + y);
          if(((s16)(shot_->x + shot_->width) >= frame.rect_XLeft) &&
             (frame.rect_XRight > (s16)shot_->x) &&
             ((s16)(shot_->y + shot_->height) > frame.rect_YTop) &&
             (frame.rect_YBottom > (s16)shot_->y))
            return 1;
        }

      if(animation == 128U)
        return 0;
      info = EventAnimInfo(animation);
      if((info == NULL) || (info[2] == 0U))
        return 0;
      animation = info[2];
      x = (s16)(x + (s8)info[3]);
      y = (s16)(y + (s8)info[4]);
    }

  return 0;
}


static
int
_wound(Guardian *guardian_, u32 damage_, GuardianWoundSource source_)
{
  if(guardian_->_dying || ((s8)(u8)(guardian_->_strength - guardian_->_hits) <= 0))
    return 0;
  if(damage_ > (guardian_->_strength - guardian_->_hits))
    damage_ = (guardian_->_strength - guardian_->_hits);
  guardian_->_hits += damage_;
  if((source_ != GuardianWoundSource_CONTACT) ||
     (guardian_->_hits >= guardian_->_strength))
    EventNativeWoundFlash(guardian_->_native_slot);
  if((source_ == GuardianWoundSource_BLAST) &&
     (!guardian_->_child || (guardian_->_hits < guardian_->_strength)))
    BossSpawnEffect(EventNativeTntAnimation(), guardian_->_x, guardian_->_y, 0);
  if(guardian_->_hits >= guardian_->_strength)
    {
      if(source_ == GuardianWoundSource_BLAST)
        {
          guardian_->_frame = 0;
          guardian_->_frame_age = 0;
        }
      if(guardian_->_child)
        {
          _child_kill(guardian_, source_);
          return 1;
        }


      guardian_->_dying = 1;
      if(source_ == GuardianWoundSource_PROJECTILE)
        g_GUARDIAN_DEATH_COUNT = GUARDIAN_DEATH_TICKS;
    }

  return 1;
}


static
void
_death(Guardian *guardian_)
{
  u32 movement = guardian_->_definition[0];

  if(movement == 60U)
    {
      if(_tile(20, 6) == 156U)
        {
          _set_tile(20, 5, 110U);
          _set_tile(21, 5, 54U);
          _set_tile(19, 6, 170U);
          _set_tile(20, 6, 171U);
          _set_tile(21, 6, 172U);
          _set_tile(17, 7, 161U);
          player_relocate(560, 288);
        }

      if(g_GUARDIAN_DEATH_COUNT > 90)
        {
          s32 x;
          s32 y;

          x = (608 + ((s32)native_actor_random(16U) * 4));
          y = (192 + (s32)native_actor_random(32U));
          _effect(8U, x, y, 0, 0, 0, 0);
          x = (608 + ((s32)native_actor_random(16U) * 4));
          y = (192 + (s32)native_actor_random(32U));
          _effect(121U, x, y, 0, 0, 0, 0);
        }

      if(g_GUARDIAN_DEATH_COUNT > 80)
        guardian_->_x = 608;
      else
        guardian_->_x -= 4;
    }
  else if(!_native_solid((guardian_->_x + (guardian_->_width / 2)),
                         (guardian_->_y + guardian_->_height)))
    guardian_->_y += (s32)(g_TICK & 1U);
  if((movement != 60U) && (g_TICK & 4U) &&
     (LevelNativeCompletionPhase() == 0))
    {
      s32 x = (guardian_->_x - 12 +
               ((s32)native_actor_random((u32)(guardian_->_width / 4)) * 4));
      s32 y = (guardian_->_y - 8 + (s32)native_actor_random((u32)guardian_->_height));
      u32 kind = native_actor_random(3U);
      s32 shake_x = ((s32)native_actor_random(8U) - 4);
      s32 shake_y = ((s32)native_actor_random(8U) - 4);

      level_set_shake(shake_x, shake_y);
      if(kind == 0U)
        _effect((EventMiscAnim(2) | 128U), x, y, 0, 0, 0, 0);
      else if(kind == 1U)
        {
          s32 dx = ((2 - (s32)native_actor_random(5U)) * 4);
          s32 dy = (3 - (s32)native_actor_random(10U));

          _effect(EventMiscAnim(3), x, y, dx, dy, 1, 0);
        }
      else
        _effect(250U, (x + 12), (y + 8), 0, 0, 0, 0);
    }
}


// The original queued this actor's art before decrementing the shared word.
// This is the actor-pass capture stage, never a presentation-time mutation.
static
void
_finish_death(Guardian *guardian_)
{
  u32 movement = guardian_->_definition[0];

  if((movement == 60U) ? ((g_TICK & 3U) != 0U) : !g_GATE)
    return;
  g_GUARDIAN_DEATH_COUNT = (s16)(u16)(g_GUARDIAN_DEATH_COUNT - 1);
  if(g_GUARDIAN_DEATH_COUNT != 0)
    return;
  if(movement != 60U)
    {
      g_EFFECTS[16]._active = 0;
      g_EFFECTS[17]._active = 0;
      _effect((_read_u16(guardian_->_definition +
               ((guardian_->_facing < 0) ? 8 : 10)) & 127U),
              guardian_->_x, guardian_->_y, 0, -10, 1, 4);
    }

  guardian_->_active = 0;
  guardian_->_tombstone = guardian_->_child ? 0U : 2U;
  if(!guardian_->_child)
    {
      EventClearNativeActors();
      g_GUARDIAN_DEATH_COUNT = -10;
      EventAddNativeKill();
      guardian_->_tombstone = 2;
      gLevel.grid[(guardian_->_cell * 2U) + 1U] &= 128U;
      EventAddScore(guardian_->_definition[2]);
      // Original8:3f8c/4123 plays only after the death countdown and score.
      sfx_play_original_world(guardian_->_definition[7], guardian_->_x);
      if(movement == 60U)
        {
          s32 camera_x;
          s32 camera_y;

          LevelCameraPosition(&camera_x, &camera_y);
          LevelBeginNativeCompletion((camera_x + 148), (camera_y + 100));
        }
      else
        LevelBeginNativeCompletion(guardian_->_x, guardian_->_y);
    }
}

static
void
_effect(u32 animation_, s32 x_, s32 y_, s32 dx_, s32 dy_, int moving_, int persistent_)
{
  u32 i;
  u32 first = moving_ ? GUARDIAN_STATIONARY_EFFECTS : 0U;
  u32 end = moving_ ? GUARDIAN_EFFECTS : GUARDIAN_STATIONARY_EFFECTS;
  GuardianEffect *effect;

  // Native effect byte6 is the occupancy sentinel, not a separate active flag.
  if((animation_ < 256U) && ((animation_ & 127U) == 0U) &&
     (moving_ || ((animation_ & 128U) == 0U)))
    return;

  for(i = first; i < end; i++)
    {
      effect = &g_EFFECTS[i];
      if(effect->_active)
        continue;
      effect->_x = x_;
      effect->_y = y_;
      effect->_dx = ((s32)(s8)(dx_ / 4) * 4);
      effect->_dy = (s8)dy_;
      effect->_sprite = (animation_ >= 256U);
      effect->_white = ((animation_ < 256U) && ((animation_ & 128U) != 0U));
      effect->_animation = effect->_sprite ? (animation_ - 256U) : (animation_ & 127U);
      effect->_frame = 0;
      effect->_mode = effect->_sprite ? 1U :
                      ((persistent_ == 1) ? 3U : (u32)persistent_);
      // Original9:032c uses the raw sprite byte itself as occupancy: zero stays free.
      effect->_active = (animation_ != 256U);
      return;
    }
}


static
void
_effects_step(void)
{
  GuardianEffect *effect;
  s32 sprite_x;
  s32 sprite_y;
  u32 i;
  u32 mode;
  u32 advance;
  s32 maximum;

  g_DRAW_ROLE = 0;
  for(i = 0; i < GUARDIAN_EFFECTS; i++)
    {
      effect = &g_EFFECTS[i];
      if(!effect->_active)
        continue;
      if(i < GUARDIAN_STATIONARY_EFFECTS)
        {
          if(!g_GATE && effect->_white)
            continue;
          g_DRAW_FLAGS = effect->_white ? 128U : 0U;
          _draw_animation(NULL, effect->_animation, effect->_frame,
                          effect->_x, effect->_y);
          if(g_GATE)
            {
              effect->_frame = ((effect->_frame + 1U) & 255U);
              if(effect->_frame >= (u32)EventAnimLength((u16)effect->_animation))
                effect->_active = 0;
            }

          continue;
        }

      mode = effect->_mode;
      if((mode == 4U) && !g_GATE)
        continue;
      if(mode != 2U)
        effect->_x += effect->_dx;
      effect->_y += (mode == 2U) ? -effect->_dy : effect->_dy;
      maximum = (mode == 3U) ? 4 : 6;
      if(effect->_dy < maximum)
        {
          advance = ((mode == 1U) || (mode == 4U)) ? 1U :
                    (u32)((g_TICK & 3U) == 0U);
          effect->_dy = (s8)(effect->_dy + (s32)advance);
        }

      if(((mode == 2U) && ((effect->_y + 10) < g_CAMERA_Y)) ||
         ((mode != 2U) && (effect->_y > (g_CAMERA_Y + GAME_VIEW_H))))
        {
          effect->_active = 0;
          continue;
        }

      g_DRAW_FLAGS = ((mode == 1U) && g_GATE) ? 0U : 128U;
      if(effect->_sprite)
        {
          //9:02f3 queues a raw sprite origin, not a loader-adjusted AINF origin.
          if(EventSpriteOffset((u16)effect->_animation, &sprite_x, &sprite_y))
            _draw_sprite(NULL, effect->_animation,
                         (effect->_x - sprite_x), (effect->_y - sprite_y));
        }
      else
        _draw_animation(NULL, effect->_animation, effect->_frame,
                        effect->_x, effect->_y);
      advance = (mode == 3U) ? 1U :
                (((mode == 0U) || (mode == 2U)) ? (u32)g_GATE : 0U);
      effect->_frame = ((effect->_frame + advance) & 255U);
      if((mode == 0U) && g_GATE &&
         (effect->_frame >= (u32)EventAnimLength((u16)effect->_animation)))
        effect->_active = 0;
    }
}





static
void
_set_tile(s32 x_, s32 y_, u32 tile_)
{
  if((x_ < 0) || (y_ < 0) || (x_ >= gLevel.lw) || (y_ >= gLevel.lh))
    return;
  LevelNativeReplaceBlockTile((u32)(y_ * gLevel.lw + x_), (u8)tile_);
}


static
u32
_tile(s32 x_, s32 y_)
{
  if((x_ < 0) || (y_ < 0) || (x_ >= gLevel.lw) || (y_ >= gLevel.lh))
    return 0;
  return gLevel.grid[((y_ * gLevel.lw) + x_) * 2];
}


// Original8:1da9..1f06 passes visual overrides to4:3892, never record22/7.
// The entry phase keeps both transition ticks on their actual source paint path.
static
void
_draw_final_child(const Guardian *guardian_,
                  u32             phase_)
{
  u32 animation;

  if(phase_ == 3U)
    animation = (guardian_->_facing < 0) ? 42U : 43U;
  else if(g_SHELL_TARGET_FACING == 0)
    animation = (guardian_->_y > (g_SHELL_TARGET_Y + 24)) ? 42U : 43U;
  else
    animation = (g_SHELL_TARGET_FACING < 0) ? 42U : 43U;
  g_DRAW_ROLE = EventNativeVisualFlash(guardian_->_native_slot);
  _draw_animation(NULL, animation, (g_TICK >> 2), guardian_->_x, guardian_->_y);
}


static
void
_draw_guardian(IndexedCelList *list_, const Guardian *guardian_, s32 camera_x_, s32 camera_y_)
{
  u32 animation;

  g_DRAW_ROLE = EventNativeVisualFlash(guardian_->_native_slot);
  if(guardian_->_definition[0] == 60U)
    {
      _draw_deck(list_, guardian_, camera_x_, camera_y_);
      return;
    }

  if((guardian_->_definition[0] == 62U) && !guardian_->_dying)
    _draw_queen(list_, guardian_, camera_x_, camera_y_);
  if(guardian_->_dying && ((g_TICK & 4U) == 0U))
    return;
  animation = guardian_->_animation;
  // 8:5b42/5b6c draw thrown pieces from the alternate pair; contact does not.
  if((guardian_->_definition[0] == 47U) && !guardian_->_dying)
    animation = (_read_u16(guardian_->_definition +
                          ((guardian_->_facing < 0) ? 16 : 18)) & 127U);
  _draw_animation(list_, animation, guardian_->_frame,
                  (guardian_->_x - camera_x_), (guardian_->_y - camera_y_));
}


static
void
_draw_deck(IndexedCelList *list_, const Guardian *guardian_, s32 camera_x_, s32 camera_y_)
{
  u32 animation;
  u32 frame;
  EventFrameRef cannon;

  memset(&cannon, 0, sizeof(cannon));
  EventAnimFrame(4U, 0U, &cannon);

  if(guardian_->_dying)
    {
      if(g_GUARDIAN_DEATH_COUNT > 80)
        _draw_sprite(list_, 240U,
                     (608 + ((s32)cannon.ox * 4) - camera_x_),
                     (140 + cannon.oy - camera_y_));
      else if(guardian_->_x >= -40)
        _draw_animation(list_, 6U, (g_TICK >> 2),
                        (guardian_->_x - camera_x_), (140 - camera_y_));
      if((guardian_->_x <= 496) && (guardian_->_x > -80))
        _draw_animation(list_, 5U, (g_TICK >> 2),
                        (guardian_->_x + 48 - camera_x_), (131 - camera_y_));
      else if(guardian_->_x > 496)
        _draw_animation(list_, 1U, 0U, (544 - camera_x_), (131 - camera_y_));
      return;
    }

  _draw_animation(list_, guardian_->_animation, 0U,
                  (guardian_->_x - camera_x_), (guardian_->_y - camera_y_));
  _draw_animation(list_, 3U, ((g_TICK & 63U) >> 3),
                  (656 - camera_x_), (176 - camera_y_));
  animation = guardian_->_mouth ? 2U : 1U;
  frame = guardian_->_mouth ? ((guardian_->_mouth - 1U) >> 3) : 0U;
  _draw_animation(list_, animation, frame, (544 - camera_x_), (131 - camera_y_));
  if(guardian_->_cannon == 0U)
    _draw_animation(list_, 4U, (g_TICK >> 3), (608 - camera_x_), (140 - camera_y_));
  else
    _draw_sprite(list_, 240U,
                 (608 + ((s32)cannon.ox * 4) - camera_x_),
                 (140 + cannon.oy - camera_y_));
}


static
void
_draw_queen(IndexedCelList *list_, const Guardian *guardian_, s32 camera_x_, s32 camera_y_)
{
  const GuardianParticle *particle;
  s32 x;
  s32 y;
  s32 radius;
  u32 i;
  u32 frame;

  frame = (guardian_->_phase == 0U) ? (g_TICK / 12U) :
          (g_TICK / (guardian_->_radius >> 4));
  _draw_animation(list_, 4U, frame,
                  (guardian_->_x + 11 - camera_x_), (guardian_->_y + 46 - camera_y_));
  if((guardian_->_phase == 0U) || (GameGetDetail() == 2))
    return;
  for(i = 0; i < GUARDIAN_PARTICLES; i++)
    {
      particle = &g_PARTICLES[i];
      if((guardian_->_counter >= 900U) && (particle->_age >= 63))
        continue;
      radius = (particle->_radius - (particle->_age >> 3));
      x = ((guardian_->_x + 19) +
           native_actor_wave((u16)(particle->_angle * 2), (u16)radius));
      y = (guardian_->_y + 116 - particle->_age);
      _draw_animation(list_, 2U, 0U, (x - camera_x_), (y - camera_y_));
    }
}


static
void
_draw_animation(IndexedCelList *list_, u32 animation_, u32 frame_, s32 x_, s32 y_)
{
  EventFrameRef frame;
  Rect bounds;
  s32 sprite_x;
  s32 sprite_y;
  const u8 *info;
  u32 depth;
  u32 length;
  u8 phase;

  for(depth = 0; depth < GUARDIAN_ANIMATION_LINKS; depth++)
    {
      length = (u32)EventAnimLength((u16)animation_);
      if(length == 0U)
        return;
      info = EventAnimInfo((u16)animation_);
      if(info == NULL)
        return;
      // Original4:379c..37a4 takes the word-frame remainder before narrowing.
      phase = (u8)(frame_ % length);
      if(EventRawAnimFrame((u16)animation_, phase, &frame) &&
         EventNativeFrameRect((u16)animation_, phase, &bounds) &&
         EventSpriteOffset(frame.sprite, &sprite_x, &sprite_y))
        _draw_sprite(list_, frame.sprite,
                     ((x_ + (bounds.rect_XLeft * 4)) - sprite_x),
                     ((y_ + bounds.rect_YTop) - sprite_y));
      animation_ = (info[2] & 127U);
      if(animation_ == 0U)
        return;
      x_ += ((s32)(s8)info[3] * 4);
      y_ += (s32)(s8)info[4];
    }
}


static
void
_draw_sprite(IndexedCelList *list_, u32 sprite_, s32 x_, s32 y_)
{
  s32 offset_x;
  s32 offset_y;

  if(g_CAPTURE_NATIVE)
    {
      _capture_sprite(sprite_, x_, y_);
      return;
    }

  if(!EventSpriteOffset((u16)sprite_, &offset_x, &offset_y))
    return;
  assert(list_ != NULL);
  LevelAppendQueuedSprite(list_,
                          (u16)sprite_,
                          (x_ + offset_x),
                          (y_ + offset_y),
                          (g_DRAW_FLAGS & 128U),
                          g_DRAW_ROLE,
                          0);
}


static
void
_capture_sprite(u32 sprite_, s32 x_, s32 y_)
{
  GuardianDraw *draw;

  assert(g_CAPTURE_NATIVE && (g_NATIVE_DRAW != NULL));
  if(g_NATIVE_DRAW == NULL)
    _panic("native guardian snapshot storage not bound");
  if(g_NATIVE_DRAW_COUNT >= g_NATIVE_DRAW_LIMIT)
    _panic("original guardian snapshot capacity exceeded");
  draw = &g_NATIVE_DRAW[g_NATIVE_DRAW_COUNT++];
  draw->sprite = (u16)sprite_;
  draw->x = x_;
  draw->y = y_;
  draw->role = (u8)g_DRAW_ROLE;
  draw->flags = (u8)g_DRAW_FLAGS;
}


static
void
_render_range(Item bitmap_, const GuardianDrawRange *range_, s32 camera_x_, s32 camera_y_,
               u32 queue_flags_)
{
  IndexedCelList list;
  const GuardianDraw *draw;
  u32 pass;
  u32 i;
  int indexed;
  int deferred;

  assert(range_ != NULL);
  if(range_->count == 0U)
    return;
  assert((g_NATIVE_DRAW != NULL) &&
         (((u32)range_->first + range_->count) <= g_NATIVE_DRAW_COUNT));
  indexed = LevelNativeNibbleActive();
  // Slot priority is already ordered by the registry; only effects mix both queues.
  deferred = (indexed && (range_ == &g_EFFECT_RANGE));
  LevelBeginIndexedList(&list, bitmap_);
  for(pass = 0; pass <= (u32)deferred; pass++)
    {
      for(i = range_->first; i < ((u32)range_->first + range_->count); i++)
        {
          draw = &g_NATIVE_DRAW[i];
          if(deferred && ((u32)((draw->flags & 128U) != 0U) != pass))
            continue;
          g_DRAW_ROLE = draw->role;
          g_DRAW_FLAGS = ((draw->flags | queue_flags_) & 128U);
          _draw_sprite(&list, draw->sprite,
                       (draw->x - camera_x_), (draw->y - camera_y_));
        }
    }

  LevelEndIndexedList(&list);
}






static
s32
_abs(s32 value_)
{
  return (value_ < 0) ? -value_ : value_;
}
