/* Copyright (c) 2026. Native Jazz Jackrabbit projectile state. */
// Owns the original shared sixteen shots and their pre-motion draw snapshots.
#include "bullets.h"

#include "audio.h"
#include "boss.h"
#include "level.h"
#include "native_actor.h"
#include "pickup.h"
#include "player.h"

#include "assert.h"
#include "debug.h"
#include "string.h"

enum
  {
    BULLET_BOUNCER = 4,
    BULLET_FRIENDLY = 32,
    BULLET_GRAVITY = 64,
    BULLET_KIND_MASK = 192,
    BULLET_BOUNCE_LIMIT = 16,
    BULLET_QUARTER_PIXELS = 4,
    BULLET_DRAW_SPRITE = 0,
    BULLET_DRAW_TILE = 1,
    BULLET_PRE_DRAW_LIMIT = 48,
    BULLET_DRAW_LIMIT = (BULLET_PRE_DRAW_LIMIT + (MAX_BULLETS * 2))
  };

typedef struct Bullet
  {
    const u8 *record;
    u16 x;
    u16 y;
    s8 dx;
    s8 dy;
    u8 timer;
    u8 bounces;
    u8 sprite;
    u8 kind;
  } Bullet;

typedef struct BulletDraw
  {
    u16 x;
    u16 y;
    u8 sprite;
    u8 kind;
  } BulletDraw;

static Bullet g_BULLETS[MAX_BULLETS];
// TNT queues at most one tile per actor; each shot queues itself and one hit tile.
static BulletDraw g_BULLET_DRAW[BULLET_DRAW_LIMIT];
static const u8 *g_DEFINITIONS;
static u32 g_DEFINITION_BYTES;
static u32 g_BULLET_DRAW_COUNT;
static u32 g_BULLET_PRE_DRAW_COUNT;
static u32 g_BULLET_PENDING_DRAW_COUNT;
static int g_PROJECTILE_PASS;

// Public entry points precede the constructor and native-pass helpers.
static
const u8 *
_definition(u32 definition_);
static
Bullet *
_free_bullet(void);
static
u32
_width(u16 sprite_);
static
void
_start_projectile(Bullet *bullet_, const u8 *record_, u32 direction_,
                  s32 x_, s32 y_, int friendly_, s32 player_dx_);
static
int
_spawn_projectiles(const u8 *record_, s32 x_, s32 y_, int facing_,
                    int friendly_, s32 player_dx_);
static
int
_spawn_random(const u8 *record_, s32 x_, s32 y_, int heading_, int friendly_);
static
int
_aim_enemy_path(const u8 *record_, int direction_, s32 x_, s32 y_,
                 s32 px_, s32 py_, int heading_, int fire_);
static
void
_effect(const Bullet *bullet_, s32 x_, s32 y_);
static
int
_hit_player(s32 x_, s32 y_, u16 sprite_);
static
int
_special_projectile(Bullet *bullet_, u16 *effect_sprite_);
static
int
_outside(const Bullet *bullet_, s32 camera_x_, s32 camera_y_);
static
int
_friendly_projectile(Bullet *bullet_, u16 effect_sprite_,
                      s32 camera_x_, s32 camera_y_);
static
void
_bounce_projectile(Bullet *bullet_);
static
void
_terrain_projectile(Bullet *bullet_, int friendly_, u16 effect_sprite_);
static
int
_hostile_projectile(Bullet *bullet_, s32 camera_x_, s32 camera_y_);
static
int
_step_projectile(Bullet *bullet_, s32 camera_x_, s32 camera_y_);
static
void
_draw_projectile(IndexedCelList *list_, const BulletDraw *draw_,
                 s32 camera_x_, s32 camera_y_);
static
void
_draw_commands(Item bmp_, u32 first_, u32 end_, s32 camera_x_, s32 camera_y_);

void
BulletsSetDefinitions(const u8 *records_, u32 bytes_)
{
  assert((bytes_ % BULLET_RECORD_BYTES) == 0);
  assert((records_ != NULL) || (bytes_ == 0));
  BulletsShutdown();
  g_DEFINITIONS = records_;
  g_DEFINITION_BYTES = bytes_;
}


void
BulletsShutdown(void)
{
  memset(g_BULLETS, 0, sizeof(g_BULLETS));
  g_BULLET_DRAW_COUNT = 0;
  g_BULLET_PRE_DRAW_COUNT = 0;
  g_BULLET_PENDING_DRAW_COUNT = 0;
  g_PROJECTILE_PASS = 0;
}


int
bullet_fire(s32 x_, s32 y_, int facing_, int definition_, s32 player_dx_)
{
  const u8 *record;

  if(definition_ < 0)
    return 0;
  record = _definition((u32)definition_);
  if(record == NULL)
    return 0;
  _spawn_projectiles(record, x_, y_, facing_, 1, player_dx_);
  return 1;
}


int
bullets_spawn_enemy(u32 definition_, s32 x_, s32 y_, s32 facing_)
{
  const u8 *record = _definition(definition_);

  if(record == NULL)
    return 0;
  return _spawn_projectiles(record, x_, y_, (int)facing_, 0, 0);
}


u32
bullets_target_death_animation(u32 movement_)
{
  const u8 *record = _definition(movement_ & 31U);

  return (record == NULL) ? 0U : record[16];
}


int
bullets_aim_enemy(u32 definition_, s32 x_, s32 y_, s32 px_, s32 py_,
                  int heading_, int fire_)
{
  const u8 *record = _definition(definition_);
  int left;
  int right;
  int error;

  assert(record != NULL);
  px_ -= (TILE_SIZE / 2);
  if(y_ > (py_ - PLAYER_BODY_HEIGHT))
    {
      if((x_ / 4) < ((px_ / 4) - 40))
        return 1;
      if((x_ / 4) > ((px_ / 4) + 40))
        return -1;
      return heading_;
    }

  left = _aim_enemy_path(record, 0, x_, y_, px_, py_, heading_, fire_);
  right = _aim_enemy_path(record, 1, x_, y_, px_, py_, heading_, fire_);
  error = (((s16)(u16)((left < 0) ? -left : left) <=
            (s16)(u16)((right < 0) ? -right : right)) ?
           (s16)(u16)-left : (s16)(u16)-right);
  return ((error < -1) ? -1 : ((error > 1) ? 1 : error));
}


void
BulletsAppendNativeTile(u16 tile_, s32 world_x_, s32 world_y_)
{
  BulletDraw *draw;

  assert(tile_ <= 255U);
  assert((world_x_ % BULLET_QUARTER_PIXELS) == 0);
  if(!g_PROJECTILE_PASS)
    {
      // Player TNT runs before actors and9:1442, not in its flash prologue.
      if(g_BULLET_PENDING_DRAW_COUNT == 0)
        g_BULLET_DRAW_COUNT = 0;
      assert(g_BULLET_PENDING_DRAW_COUNT < BULLET_PRE_DRAW_LIMIT);
      ++g_BULLET_PENDING_DRAW_COUNT;
    }
  assert(g_BULLET_DRAW_COUNT < BULLET_DRAW_LIMIT);
  draw = &g_BULLET_DRAW[g_BULLET_DRAW_COUNT++];
  draw->x = (u16)(world_x_ / BULLET_QUARTER_PIXELS);
  draw->y = (u16)world_y_;
  draw->sprite = (u8)tile_;
  draw->kind = BULLET_DRAW_TILE;
}


int
BulletNextNativeTile(u32 *cursor_, s32 *world_x_, s32 *world_y_)
{
  const BulletDraw *draw;

  assert((cursor_ != NULL) && (world_x_ != NULL) && (world_y_ != NULL));
  while(*cursor_ < g_BULLET_DRAW_COUNT)
    {
      draw = &g_BULLET_DRAW[(*cursor_)++];
      if(draw->kind != BULLET_DRAW_TILE)
        continue;
      *world_x_ = ((s16)draw->x * BULLET_QUARTER_PIXELS);
      *world_y_ = (s16)draw->y;
      return 1;
    }

  return 0;
}


int
BulletsUpdate(void)
{
  s32 camera_x;
  s32 camera_y;
  BulletDraw *draw;
  int hits = 0;
  int i;

  if(EventNativeSteps() == 0U)
    return 0;
  assert(EventNativeSteps() == 1U);
  g_BULLET_DRAW_COUNT = g_BULLET_PENDING_DRAW_COUNT;
  g_BULLET_PRE_DRAW_COUNT = g_BULLET_PENDING_DRAW_COUNT;
  g_BULLET_PENDING_DRAW_COUNT = 0;
  g_PROJECTILE_PASS = 1;
  EventBeginProjectilePass();
  LevelCameraPosition(&camera_x, &camera_y);
  camera_x /= BULLET_QUARTER_PIXELS;
  for(i = 0; i < MAX_BULLETS; i++)
    {
      if(g_BULLETS[i].sprite == 0)
        continue;
      assert(g_BULLET_DRAW_COUNT < BULLET_DRAW_LIMIT);
      draw = &g_BULLET_DRAW[g_BULLET_DRAW_COUNT++];
      draw->x = g_BULLETS[i].x;
      draw->y = g_BULLETS[i].y;
      draw->sprite = g_BULLETS[i].sprite;
      draw->kind = BULLET_DRAW_SPRITE;
      hits += _step_projectile(&g_BULLETS[i], camera_x, camera_y);
    }
  g_PROJECTILE_PASS = 0;

  return hits;
}


void
BulletDrawBeforeActors(Item bmp_, s32 cam_x_, s32 cam_y_)
{
  _draw_commands(bmp_, 0, g_BULLET_PRE_DRAW_COUNT, cam_x_, cam_y_);
}


void
BulletDrawAll(Item bmp_, s32 cam_x_, s32 cam_y_)
{
  _draw_commands(bmp_, g_BULLET_PRE_DRAW_COUNT, g_BULLET_DRAW_COUNT,
                   cam_x_, cam_y_);
}


int
BulletCount(void)
{
  int count = 0;
  int i;

  for(i = 0; i < MAX_BULLETS; i++)
    {
      if((g_BULLETS[i].sprite != 0) && (g_BULLETS[i].kind & BULLET_FRIENDLY))
        count++;
    }

  return count;
}


static
const u8 *
_definition(u32 definition_)
{
  if((g_DEFINITIONS == NULL) ||
     (definition_ >= (g_DEFINITION_BYTES / BULLET_RECORD_BYTES)))
    return NULL;
  return (g_DEFINITIONS + (definition_ * BULLET_RECORD_BYTES));
}


static
Bullet *
_free_bullet(void)
{
  int i;

  for(i = 0; i < MAX_BULLETS; i++)
    {
      if(g_BULLETS[i].sprite == 0)
        return &g_BULLETS[i];
    }

  return NULL;
}


static
u32
_width(u16 sprite_)
{
  IndexedCelMember member;

  if(sprite_ == 254U)
    return 8U;
  if(EventSpriteMember(sprite_, &member) != IndexedCelStatus_OK)
    return 0U;
  return ((u32)member.width / BULLET_QUARTER_PIXELS);
}


static
void
_start_projectile(Bullet *bullet_, const u8 *record_, u32 direction_,
                  s32 x_, s32 y_, int friendly_, s32 player_dx_)
{
  s32 inherited;

  assert((bullet_ != NULL) && (direction_ < 4U));
  bullet_->record = record_;
  bullet_->sprite = record_[direction_];
  bullet_->dx = (s8)record_[(4U + direction_)];
  bullet_->dy = (s8)record_[(8U + direction_)];
  bullet_->x = (u16)(x_ / BULLET_QUARTER_PIXELS);
  bullet_->y = (u16)(y_ - (s32)(EventSpriteHeight(bullet_->sprite) / 2U));
  if(bullet_->dx < 0)
    bullet_->x = (u16)(bullet_->x - _width(bullet_->sprite));
  bullet_->kind = (u8)(((record_[(12U + direction_)] & 3U) << 6) |
                      (friendly_ ? BULLET_FRIENDLY : 0));
  bullet_->timer = 0;
  bullet_->bounces = (record_[18] == BULLET_BOUNCER);
  if(bullet_->bounces != 0)
    {
      inherited = friendly_ ? player_dx_ : player_horizontal_speed();
      bullet_->dx = (s8)(u8)(bullet_->dx +
                             (FIXTOI(inherited) / BULLET_QUARTER_PIXELS));
    }
}


//9:0d72 allocates each selected path independently, including a partial RF pair.
static
int
_spawn_projectiles(const u8 *record_, s32 x_, s32 y_, int facing_,
                    int friendly_, s32 player_dx_)
{
  Bullet *bullet;
  int mask;
  int heading;
  int dx;
  int emitted = 0;
  u32 direction;

  mask = (((record_[18] == 0) && (facing_ != 0)) ? 128 : 0);
  if(record_[18] == BULLET_BOUNCER)
    mask = 128;
  heading = ((facing_ < 0) ? mask : 0);
  if((record_[18] == 2) || (record_[18] == 3))
    return _spawn_random(record_, x_, y_, heading, friendly_);
  for(direction = 0; direction < 4U; direction++)
    {
      dx = (s8)record_[(4U + direction)];
      if((record_[direction] == 0) || ((dx != 0) && ((dx & mask) != heading)))
        continue;
      if(record_[(12U + direction)] == 4)
        {
          emitted += EventSpawnTemplate(record_[direction], x_, y_,
                                         ((heading != 0) ? -1 : 1));
          continue;
        }

      bullet = _free_bullet();
      if(bullet == NULL)
        continue;
      _start_projectile(bullet, record_, direction, x_, y_, friendly_, player_dx_);
      emitted++;
    }

  sfx_play_original_at(record_[19], 20);
  return emitted;
}


static
int
_spawn_random(const u8 *record_, s32 x_, s32 y_, int heading_, int friendly_)
{
  Bullet *bullet = _free_bullet();
  u32 direction;
  int magnitude = (s8)record_[8];

  if(bullet == NULL)
    return 0;
  direction = ((native_actor_random(4U) + 1U) & 3U);
  bullet->record = record_;
  bullet->sprite = record_[direction];
  bullet->x = (u16)((x_ / BULLET_QUARTER_PIXELS) -
                    (s32)(_width(bullet->sprite) / 2U));
  bullet->y = (u16)y_;
  bullet->dx = (record_[18] == 3) ? 0 : (s8)(u8)heading_;
  if(magnitude < 0)
    magnitude = -magnitude;
  bullet->dy = (s8)(u8)(-1 - (s32)native_actor_random((u32)magnitude));
  bullet->kind = (u8)(BULLET_GRAVITY | (friendly_ ? BULLET_FRIENDLY : 0));
  bullet->timer = 0;
  bullet->bounces = 0;
  return 1;
}


static
int
_aim_enemy_path(const u8 *record_, int direction_, s32 x_, s32 y_,
                 s32 px_, s32 py_, int heading_, int fire_)
{
  Bullet *bullet;
  s32 dx = (s8)record_[(4 + direction_)];
  s32 dy = (s8)record_[(8 + direction_)];
  s32 crossing;
  s16 product;
  int matches;
  u32 error_word;

  assert(dy != 0);
  //9:0aeb MUL is followed by CWD: only its signed low word reaches IDIV.
  product = (s16)(u16)(((py_ - PLAYER_BODY_HEIGHT) - y_) * dx);
  crossing = (s16)(u16)((x_ / 4) + (product / dy));
  matches = ((record_[18] != 0) || (heading_ == 0) ||
             (heading_ == ((dx < 0) ? -1 : 1)));
  if(fire_ && matches && (record_[direction_] != 0) &&
     (crossing > (px_ / 4)) && (crossing < ((px_ / 4) + 10)))
    {
      bullet = _free_bullet();
      if(bullet != NULL)
        {
          //9:0b69/0c5a retain origin and the free slot's timer/bounce bytes.
          bullet->record = record_;
          bullet->sprite = record_[direction_];
          bullet->dx = (s8)dx;
          bullet->dy = (s8)dy;
          bullet->kind = (u8)((record_[(12 + direction_)] & 3U) << 6);
          bullet->x = (u16)(x_ / BULLET_QUARTER_PIXELS);
          bullet->y = (u16)y_;
        }
    }

  // Original9:0cce/0ce7 sign-extend AX for IDIV. Keep that sign
  // explicit: ARMCC 4.91 can lower the narrowed signed /2 to an LSR.
  error_word = (u16)(crossing - ((px_ / 4) + 4));
  if(error_word & 0x8000U)
    return -(s32)((0x10000U - error_word) >> 1);
  return (int)(error_word >> 1);
}


static
void
_effect(const Bullet *bullet_, s32 x_, s32 y_)
{
  assert(bullet_->record != NULL);
  BossSpawnEffect(bullet_->record[16], (x_ * BULLET_QUARTER_PIXELS), y_, 0);
}


static
int
_hit_player(s32 x_, s32 y_, u16 sprite_)
{
  if(!EventNativePlayerOverlap(x_, y_, _width(sprite_), EventSpriteHeight(sprite_)))
    return 0;
  PlayerDamage(player_hit_points());
  return 1;
}


static
int
_special_projectile(Bullet *bullet_, u16 *effect_sprite_)
{
  u32 height;
  u16 center;

  if((bullet_->kind & BULLET_KIND_MASK) <= BULLET_GRAVITY)
    return 0;
  center = (u16)(bullet_->x + (_width(bullet_->sprite) / 2U));
  height = EventSpriteHeight(bullet_->sprite);
  if(bullet_->timer == 0)
    {
      *effect_sprite_ = EventAnimFirstSprite(bullet_->record[16]);
      if(*effect_sprite_ != 0)
        _hit_player((s16)bullet_->x, (s16)bullet_->y, *effect_sprite_);
      _effect(bullet_, (s16)center,
               (s16)(u16)(bullet_->y + (height / 2U)));
      sfx_play_original_world(bullet_->record[17],
                               ((s16)bullet_->x * BULLET_QUARTER_PIXELS));
      return 0;
    }

  if((EventNativeTick() & 3U) == 0U)
    {
      --bullet_->timer;
      if((bullet_->dy > 0) && (bullet_->dy < 7) &&
         (bullet_->kind & BULLET_GRAVITY))
        ++bullet_->dy;
    }

  if(!native_mask_passable(center, (u16)(bullet_->y + (height / 2U))))
    bullet_->dy = 0;
  if((bullet_->dy > 3) &&
     !native_mask_passable(center, (u16)((bullet_->y + 4U) + (height / 2U))))
    {
      bullet_->dy = 0;
      bullet_->y = (u16)(bullet_->y + 4U);
    }

  bullet_->y = (u16)(bullet_->y + bullet_->dy);
  return 1;
}


static
int
_outside(const Bullet *bullet_, s32 camera_x_, s32 camera_y_)
{
  s32 x = (s16)bullet_->x;
  s32 y = (s16)bullet_->y;

  if(bullet_->kind & BULLET_FRIENDLY)
    return (((y + 32) < camera_y_) || (y > (camera_y_ + 167)) ||
            (x < camera_x_) || (x > ((camera_x_ + 80) - (s32)_width(bullet_->sprite))));
  return ((y < 0) || ((y + 60) < camera_y_) || (y > (camera_y_ + 227)) ||
          ((x + 20) < camera_x_) || (x > (camera_x_ + 99)));
}


static
int
_friendly_projectile(Bullet *bullet_, u16 effect_sprite_,
                      s32 camera_x_, s32 camera_y_)
{
  const u8 *record;
  ProjectileRect rectangle;
  ProjectileHit hit;
  u8 sprite;

  if(_outside(bullet_, camera_x_, camera_y_))
    bullet_->sprite = 0;
  rectangle.x = (s16)bullet_->x;
  rectangle.y = (s16)bullet_->y;
  rectangle.sprite = effect_sprite_ ? effect_sprite_ : bullet_->sprite;
  rectangle.width = (u16)_width(rectangle.sprite);
  rectangle.height = (u16)EventSpriteHeight(rectangle.sprite);
  rectangle.impact_width = (u16)_width(effect_sprite_ ? bullet_->sprite : 0);
  rectangle.dx = bullet_->dx;
  hit.sound_x = (rectangle.x * BULLET_QUARTER_PIXELS);
  //9:1827 frees the shot before wound callbacks; the query uses its copied box.
  sprite = bullet_->sprite;
  if(effect_sprite_ == 0)
    bullet_->sprite = 0;
  if(!EventProjectileHit(&rectangle, 1, &hit))
    {
      bullet_->sprite = sprite;
      return 0;
    }
  if(hit.play_impact)
    {
      record = _definition(hit.movement & 31U);
      assert(record != NULL);
      BossSpawnEffect(record[16],
                        ((rectangle.x + rectangle.impact_width) * BULLET_QUARTER_PIXELS),
                        rectangle.y, 0);
      sfx_play_original_world(record[17], hit.sound_x);
    }

  return 1;
}


static
void
_bounce_projectile(Bullet *bullet_)
{
  u32 width = _width(bullet_->sprite);
  u32 height = EventSpriteHeight(bullet_->sprite);
  int right = native_mask_passable((u16)(bullet_->x + width), bullet_->y);
  int left = native_mask_passable(bullet_->x, bullet_->y);
  int top = native_mask_passable((u16)(bullet_->x + (width / 2U)), bullet_->y);
  int bottom = native_mask_passable((u16)(bullet_->x + (width / 2U)),
                                    (u16)(bullet_->y + height));
  u8 previous = bullet_->bounces;

  if(((bullet_->dy < 0) && !top) || ((bullet_->dy > 0) && !bottom))
    {
      ++bullet_->bounces;
      bullet_->dy = (s8)(u8)-bullet_->dy;
    }

  if(((bullet_->dx < 0) && !left) || ((bullet_->dx > 0) && !right))
    {
      ++bullet_->bounces;
      bullet_->dx = (s8)(u8)-bullet_->dx;
    }

  if(previous != bullet_->bounces)
    sfx_play_original_world(bullet_->record[17],
                             ((s16)bullet_->x * BULLET_QUARTER_PIXELS));
  if(bullet_->bounces > BULLET_BOUNCE_LIMIT)
    {
      _effect(bullet_, (s16)(u16)(bullet_->x + ((bullet_->dx > 0) ? width : 0U)),
                (s16)(u16)(bullet_->y + ((bullet_->dy > 0) ? height : 0U)));
      bullet_->sprite = 0;
    }

  bullet_->x = (u16)(bullet_->x + bullet_->dx);
  bullet_->y = (u16)(bullet_->y + bullet_->dy);
}


static
void
_terrain_projectile(Bullet *bullet_, int friendly_, u16 effect_sprite_)
{
  u16 x;
  u16 y;

  if(bullet_->sprite == 0)
    return;
  x = (u16)(bullet_->x + ((bullet_->dx > 0) ?
             (_width(bullet_->sprite) - (friendly_ ? 1U : 0U)) : (friendly_ ? 1U : 0U)));
  y = (u16)(bullet_->y + ((bullet_->dy > 0) ?
             (EventSpriteHeight(bullet_->sprite) - (friendly_ ? 1U : 0U)) :
             (friendly_ ? 1U : 0U)));
  if(native_mask_passable(x, y))
    return;
  if(effect_sprite_ != 0)
    {
      bullet_->dy = 0;
      return;
    }

  _effect(bullet_, (s16)x, (s16)y);
  sfx_play_original_world(bullet_->record[17], ((s16)x * BULLET_QUARTER_PIXELS));
  bullet_->sprite = 0;
}


static
int
_hostile_projectile(Bullet *bullet_, s32 camera_x_, s32 camera_y_)
{
  int hit = 0;

  if(_outside(bullet_, camera_x_, camera_y_))
    bullet_->sprite = 0;
  if(bullet_->sprite != 0)
    {
      hit = _hit_player((s16)bullet_->x, (s16)bullet_->y, bullet_->sprite);
      if(hit)
        {
          _effect(bullet_,
                    (s16)(u16)(bullet_->x + (_width(bullet_->sprite) / 2U)),
                    (s16)(u16)(bullet_->y + (EventSpriteHeight(bullet_->sprite) / 2U)));
          sfx_play_original(bullet_->record[17]);
          bullet_->sprite = 0;
        }
      else
        _terrain_projectile(bullet_, 0, 0);
    }

  bullet_->x = (u16)(bullet_->x + bullet_->dx);
  bullet_->y = (u16)(bullet_->y + bullet_->dy);
  return hit;
}


static
int
_step_projectile(Bullet *bullet_, s32 camera_x_, s32 camera_y_)
{
  u16 effect_sprite = 0;
  int hits = 0;

  if(_special_projectile(bullet_, &effect_sprite))
    return 0;
  if(bullet_->kind & BULLET_FRIENDLY)
    {
      hits = _friendly_projectile(bullet_, effect_sprite, camera_x_, camera_y_);
      if(bullet_->bounces != 0)
        _bounce_projectile(bullet_);
      else
        {
          _terrain_projectile(bullet_, 1, effect_sprite);
          if(effect_sprite == 0)
            bullet_->x = (u16)((bullet_->x + bullet_->dx) +
                                (EventNativeCameraDeltaX() / BULLET_QUARTER_PIXELS));
          else if(bullet_->timer == 0)
            bullet_->sprite = 0;
          bullet_->y = (u16)(bullet_->y + bullet_->dy);
        }
    }
  else if(!EventNativeStopped())
    hits = _hostile_projectile(bullet_, camera_x_, camera_y_);
  if(EventNativeAccelerationGate() && (bullet_->kind & BULLET_GRAVITY))
    bullet_->dy = (s8)(u8)(bullet_->dy + 1);
  return hits;
}


static
void
_draw_projectile(IndexedCelList *list_, const BulletDraw *draw_,
                 s32 camera_x_, s32 camera_y_)
{
  s32 x = (((s16)draw_->x * BULLET_QUARTER_PIXELS) - camera_x_);
  s32 y = ((s16)draw_->y - camera_y_);

  LevelAppendQueuedSprite(list_, draw_->sprite, x, y, 0U, 0U, 1);
}


static
void
_draw_commands(Item bmp_, u32 first_, u32 end_, s32 camera_x_, s32 camera_y_)
{
  const BulletDraw *draw;
  IndexedCelList list;
  u32 i;

  LevelBeginIndexedList(&list, bmp_);
  for(i = first_; i < end_; ++i)
    {
      draw = &g_BULLET_DRAW[i];
      if(draw->kind == BULLET_DRAW_SPRITE)
        {
          _draw_projectile(&list, draw, camera_x_, camera_y_);
          continue;
        }
      assert(draw->kind == BULLET_DRAW_TILE);
      LevelEndIndexedList(&list);
      LevelDrawNativeTileCommand(bmp_, draw->sprite,
                                   ((s16)draw->x * BULLET_QUARTER_PIXELS),
                                   (s16)draw->y, camera_x_, camera_y_);
      LevelBeginIndexedList(&list, bmp_);
    }
  LevelEndIndexedList(&list);
}
