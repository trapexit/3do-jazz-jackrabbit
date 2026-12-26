// Real-asset player and projectile scenarios; no synthetic BULT records.

enum
  {
    Wa_NATIVE_RAW1_LEVEL = 3
  };

#if defined(JAZZ_SMOKE_BULLET_FIXTURE)
// Private observations use real constructors and the original word/byte units.
int wa_projectile_fixture_start(int definition_, s32 x_, s32 y_, int wrap_);
int wa_projectile_fixture_step(void);
int wa_projectile_fixture_query_seed(void);
int wa_projectile_fixture_query_tick(int hit_, u32 tile_count_);
int wa_projectile_fixture_reuse(void);
int wa_projectile_fixture_special(int mode_, s32 x_, s32 y_);
int wa_projectile_fixture_wall(s32 x_, s32 y_);
int wa_projectile_fixture_friendly_seed(s32 left_, s32 top_, s32 right_, s32 bottom_);
int wa_projectile_fixture_block_pair(s32 x_, s32 y_, s32 home_x_, s32 home_y_,
                                    u16 damaged_, u16 replacement_);

int
wa_projectile_fixture_start(int definition_, s32 x_, s32 y_, int wrap_)
{
  int hostile = -1;
  int i;
  const u8 *record;
  static const u8 initial_dy[] = { 0, 0, 255, 253 };

  if((definition_ < 0) || (definition_ > 3))
    return 0;
  BulletsShutdown();
  if(!bullet_fire(x_, y_, 1, definition_, 0))
    return 0;
  // Keep the real hostile rectangle below the actual player, not a fake target.
  bullets_spawn_enemy((u32)definition_, x_, (y_ + 16), 1);
  record = g_BULLETS[0].record;
  for(i = 0; i < MAX_BULLETS; i++)
    {
      if((g_BULLETS[i].sprite != 0) && !(g_BULLETS[i].kind & BULLET_FRIENDLY))
        {
          hostile = i;
          break;
        }
    }

  if((hostile < 0) || (g_BULLETS[hostile].record != record) ||
     (g_BULLETS[0].dy != (s8)record[9]) ||
     (g_BULLETS[hostile].dy != g_BULLETS[0].dy))
    return 0;
  if(LevelCurrentIndex() == Wa_NATIVE_RAW1_LEVEL)
    {
      if((record[9] != 255) || (record[13] != 1))
        return 0;
    }
  else if((record[9] != initial_dy[definition_]) ||
          (record[13] != (definition_ == 3)))
    return 0;
  if(wrap_)
    {
      for(i = 0; i < MAX_BULLETS; i++)
        {
          if(g_BULLETS[i].sprite != 0)
            g_BULLETS[i].dy = 127;
        }
    }

  return 1;
}


static
int
_wa_fixture_check_bullet(const Bullet *after_, const Bullet *before_)
{
  Bullet expected = *before_;
  s32 camera_x;
  s32 camera_y;
  int friendly = ((before_->kind & BULLET_FRIENDLY) != 0);
  u32 width = _width(before_->sprite);
  u32 height = EventSpriteHeight(before_->sprite);
  u16 x;
  u16 y;

  if((EventNativeSteps() == 0U) || (before_->sprite == 0))
    return (memcmp(after_, before_, sizeof(*after_)) == 0);
  LevelCameraPosition(&camera_x, &camera_y);
  camera_x /= 4;
  if(friendly ?
     ((((s16)expected.y + 32) < camera_y) || ((s16)expected.y > (camera_y + 167)) ||
      ((s16)expected.x < camera_x) || ((s16)expected.x > ((camera_x + 80) - (s32)width))) :
     (((s16)expected.y < 0) || (((s16)expected.y + 60) < camera_y) ||
      ((s16)expected.y > (camera_y + 227)) || (((s16)expected.x + 20) < camera_x) ||
      ((s16)expected.x > (camera_x + 99))))
    expected.sprite = 0;
  if(friendly && (expected.bounces != 0))
    {
      width = _width(expected.sprite);
      height = EventSpriteHeight(expected.sprite);
      x = (u16)(expected.x + (width / 2U));
      if(((expected.dy < 0) && !native_mask_passable(x, expected.y)) ||
         ((expected.dy > 0) && !native_mask_passable(x, (u16)(expected.y + height))))
        {
          expected.dy = (s8)(u8)-expected.dy;
          ++expected.bounces;
        }

      if(((expected.dx < 0) && !native_mask_passable(expected.x, expected.y)) ||
         ((expected.dx > 0) &&
          !native_mask_passable((u16)(expected.x + width), expected.y)))
        {
          expected.dx = (s8)(u8)-expected.dx;
          ++expected.bounces;
        }

      if(expected.bounces > 16)
        expected.sprite = 0;
    }
  else if(expected.sprite != 0)
    {
      x = (u16)(expected.x + ((expected.dx > 0) ?
                 (width - (friendly ? 1U : 0U)) : (friendly ? 1U : 0U)));
      y = (u16)(expected.y + ((expected.dy > 0) ?
                 (height - (friendly ? 1U : 0U)) : (friendly ? 1U : 0U)));
      if(!native_mask_passable(x, y))
        expected.sprite = 0;
    }

  if(friendly || !EventNativeStopped())
    {
      expected.x = (u16)((expected.x + expected.dx) +
                          ((friendly && (expected.bounces == 0)) ?
                           (EventNativeCameraDeltaX() / 4) : 0));
      expected.y = (u16)(expected.y + expected.dy);
    }

  if(EventNativeAccelerationGate() && (expected.kind & BULLET_GRAVITY))
    expected.dy = (s8)(u8)(expected.dy + 1);
  return (memcmp(after_, &expected, sizeof(expected)) == 0);
}


int
wa_projectile_fixture_step(void)
{
  Bullet before[MAX_BULLETS];
  int i;

  memcpy(before, g_BULLETS, sizeof(before));
  BulletsUpdate();
  for(i = 0; i < MAX_BULLETS; i++)
    {
      if(!_wa_fixture_check_bullet(&g_BULLETS[i], &before[i]))
        return 0;
    }

  return 1;
}


// Find a real player-chain boundary: no overlap now, overlap after full DX2.
int
wa_projectile_fixture_query_seed(void)
{
  const u8 *record = _definition(1U);
  Bullet *bullet;
  Rect frame;
  s32 player_x;
  s32 player_y;
  s32 x;
  s32 y;
  u16 animation;
  u8 phase;
  u16 sprite;

  if((record == NULL) ||
     !player_native_current_pose(&animation, &phase, &player_x, &player_y) ||
     !EventNativeFrameRect(animation, phase, &frame))
    return 0;
  sprite = record[1];
  y = (player_y + frame.rect_YTop);
  for(x = ((player_x + frame.rect_XLeft) - (s32)_width(sprite) - 8);
      x < (player_x + frame.rect_XRight); x++)
    {
      if(EventNativePlayerOverlap(x, y, _width(sprite), EventSpriteHeight(sprite)))
        break;
    }

  x -= 2;
  if(EventNativePlayerOverlap(x, y, _width(sprite), EventSpriteHeight(sprite)) ||
     !EventNativePlayerOverlap((x + 2), y, _width(sprite), EventSpriteHeight(sprite)) ||
     !native_mask_passable((u16)(x + _width(sprite)), (u16)y))
    return 0;
  BulletsShutdown();
  bullets_spawn_enemy(1U, (x * 4),
                       (y + (s32)(EventSpriteHeight(sprite) / 2U)), 1);
  bullet = &g_BULLETS[0];
  return ((bullet->sprite == sprite) && (bullet->dx == 2) && (bullet->dy == 0) &&
          ((s16)bullet->x == x) && ((s16)bullet->y == y));
}


int
wa_projectile_fixture_query_tick(int hit_, u32 tile_count_)
{
  Bullet before = g_BULLETS[0];
  int hits;
  u32 draw_count = (1U + tile_count_);

  if((EventNativeSteps() != 1U) || (before.sprite == 0) ||
     (tile_count_ > 1U) ||
     ((tile_count_ != 0U) && (!hit_ || !(before.kind & BULLET_FRIENDLY))))
    return 0;
  hits = BulletsUpdate();
  return ((hits == hit_) && ((g_BULLETS[0].sprite == 0) == hit_) &&
          (g_BULLETS[0].x == (u16)(before.x + before.dx)) &&
          (g_BULLETS[0].y == before.y) && (g_BULLET_DRAW_COUNT == draw_count) &&
          (g_BULLET_DRAW[0].x == before.x) && (g_BULLET_DRAW[0].y == before.y) &&
          (g_BULLET_DRAW[0].sprite == before.sprite) &&
          (g_BULLET_DRAW[0].kind == BULLET_DRAW_SPRITE) &&
          ((tile_count_ == 0U) || (g_BULLET_DRAW[1].kind == BULLET_DRAW_TILE)));
}


int
wa_projectile_fixture_reuse(void)
{
  BulletDraw draw = g_BULLET_DRAW[0];
  s32 x;
  s32 y;

  if(g_BULLETS[0].sprite != 0)
    return 0;
  LevelCameraPosition(&x, &y);
  bullets_spawn_enemy(1U, (x + GAME_SCREEN_W), y, 1);
  return ((g_BULLETS[0].sprite != 0) &&
          (memcmp(&draw, &g_BULLET_DRAW[0], sizeof(draw)) == 0));
}


int
wa_projectile_fixture_special(int mode_, s32 x_, s32 y_)
{
  Bullet before;
  const u8 *record;
  u32 definition = ((mode_ & 1) ? 31U : 5U);
  int effects = hg_effect_count();
  int timer_mode = ((mode_ == 2) || (mode_ == 3));
  s8 dy;
  int i;

  BulletsShutdown();
  if(mode_ == 4)
    {
      record = _definition(7U);
      if((record == NULL) || (record[18] != 2) ||
         (bullets_spawn_enemy(7U, x_, y_, 1) != 1))
        return 0;
      before = g_BULLETS[0];
      if((before.record != record) || (before.x != (u16)((x_ / 4) -
           (s32)(_width(before.sprite) / 2U))) || (before.y != (u16)y_) ||
         (before.dx != 0) || (before.dy >= 0) || (before.dy < -10) ||
         (before.kind != BULLET_GRAVITY) || before.timer || before.bounces)
        return 0;
      for(i = 1; i < MAX_BULLETS; i++)
        {
          if(g_BULLETS[i].record != NULL)
            return 0;
        }

      BulletsUpdate();
      return (g_BULLET_DRAW_COUNT == ((before.sprite != 0) ? 1U : 0U));
    }

  if(bullets_spawn_enemy(definition, x_, y_, ((mode_ & 1) ? 1 : -1)) != 1)
    return 0;
  if(timer_mode)
    {
      g_BULLETS[0].timer = 1;
      g_BULLETS[0].dy = 5;
    }

  before = g_BULLETS[0];
  if((before.kind != ((mode_ & 1) ? 192 : 128)) || (before.sprite == 0))
    return 0;
  dy = before.dy;
  if(timer_mode)
    {
      if(((EventNativeTick() & 3U) == 0U) && (mode_ == 3))
        ++dy;
    }
  else if((mode_ == 1) && EventNativeAccelerationGate())
    ++dy;
  BulletsUpdate();
  return ((g_BULLET_DRAW_COUNT == 1U) && (g_BULLET_DRAW[0].x == before.x) &&
          (g_BULLET_DRAW[0].y == before.y) && (g_BULLETS[0].sprite == before.sprite) &&
          (g_BULLETS[0].x == (u16)(before.x + (timer_mode ? 0 : before.dx))) &&
          (g_BULLETS[0].y == (u16)(before.y + (timer_mode ? dy : before.dy))) &&
          (g_BULLETS[0].dy == dy) &&
          (g_BULLETS[0].timer == (timer_mode ?
           (1 - ((EventNativeTick() & 3U) == 0U)) : 0)) &&
          (hg_effect_count() == (effects + (timer_mode ? 0 : 1))));
}


int
wa_projectile_fixture_wall(s32 x_, s32 y_)
{
  const u8 *record = _definition(0U);
  u16 sprite;
  u16 x = (u16)(x_ / 4);
  u16 y;
  u16 probe_x;
  u16 probe_y;

  if(record == NULL)
    return 0;
  sprite = record[1];
  y = (u16)(y_ - (s32)(EventSpriteHeight(sprite) / 2U));
  probe_x = (u16)(x + ((s8)record[5] > 0 ? (_width(sprite) - 1U) : 1U));
  probe_y = (u16)(y + ((s8)record[9] > 0 ? (EventSpriteHeight(sprite) - 1U) : 1U));
  return (native_mask_passable(x, y) && !native_mask_passable(probe_x, probe_y));
}


int
wa_projectile_fixture_friendly_seed(s32 left_, s32 top_, s32 right_, s32 bottom_)
{
  const u8 *record = _definition(1U);
  s32 x;
  s32 y;
  s32 camera_x;
  s32 camera_y;
  u32 width;
  u16 sprite;
  int direction;

  if((record == NULL) || (EventNativeCameraDeltaX() != 0))
    return 0;
  LevelCameraPosition(&camera_x, &camera_y);
  for(direction = 1; direction >= 0; direction--)
    {
      sprite = record[direction];
      width = _width(sprite);
      x = direction ? (((left_ / 4) - (s32)width) - 1) : ((right_ / 4) + 1);
      for(y = top_; y < bottom_; y++)
        {
          if(native_mask_passable((u16)(x + (direction ? (width - 1U) : 1U)),
                                   (u16)(y + 1)))
            break;
        }

      if(y >= bottom_)
        continue;
      BulletsShutdown();
      bullet_fire(((x + (direction ? 0 : (s32)width)) * 4),
                    (y + (s32)(EventSpriteHeight(sprite) / 2U)),
                    (direction ? 1 : -1), 1, 0);
      return ((g_BULLETS[0].sprite == sprite) && (g_BULLETS[0].dy == 0) &&
              (g_BULLETS[0].dx == (direction ? 2 : -2)) &&
              ((s16)g_BULLETS[0].x == x) && ((s16)g_BULLETS[0].y == y) &&
              !_outside(&g_BULLETS[0], (camera_x / BULLET_QUARTER_PIXELS), camera_y));
    }

  return 0;
}


int
wa_projectile_fixture_block_pair(s32 x_, s32 y_, s32 home_x_, s32 home_y_,
                                u16 damaged_, u16 replacement_)
{
  const u8 *record = _definition(0U);
  BulletDraw saved[4];
  s32 origin_y;
  u32 count = ((damaged_ != 0U) ? 4U : 3U);
  u32 second_shot = ((damaged_ != 0U) ? 2U : 1U);
  u32 i;

  if((record == NULL) || (EventNativeSteps() != 1U))
    return 0;
  origin_y = (y_ + (s32)(EventSpriteHeight(record[1]) / 2U));
  BulletsShutdown();
  for(i = 0; i < 2; ++i)
    bullet_fire(x_, origin_y, 1, 0, 0);
  if((BulletsUpdate() != 2) || (BulletCount() != 0) ||
     (g_BULLET_DRAW_COUNT != count) || (g_BULLET_PRE_DRAW_COUNT != 0))
    return 0;
  for(i = 0; i < count; ++i)
    {
      if((i != 0U) && (i != second_shot))
        {
          if((g_BULLET_DRAW[i].kind != BULLET_DRAW_TILE) ||
             (g_BULLET_DRAW[i].sprite != ((i == 1) ? damaged_ : replacement_)) ||
             (g_BULLET_DRAW[i].x != (u16)(home_x_ / 4)) ||
             (g_BULLET_DRAW[i].y != (u16)home_y_))
            return 0;
        }
      else if((g_BULLET_DRAW[i].kind != BULLET_DRAW_SPRITE) ||
              (g_BULLET_DRAW[i].sprite != record[1]) ||
              (g_BULLET_DRAW[i].x != (u16)(x_ / 4)) ||
              (g_BULLET_DRAW[i].y != (u16)y_))
        return 0;
    }
  memcpy(saved, g_BULLET_DRAW, (count * sizeof(saved[0])));
  bullet_fire((x_ + 64), (origin_y + 32), -1, 0, 0);
  return ((g_BULLETS[0].sprite != 0) &&
          (memcmp(saved, g_BULLET_DRAW, (count * sizeof(saved[0]))) == 0));
}

#else

int wa_projectile_fixture_start(int definition_, s32 x_, s32 y_, int wrap_);
int wa_projectile_fixture_step(void);
int wa_projectile_fixture_query_seed(void);
int wa_projectile_fixture_query_tick(int hit_, u32 tile_count_);
int wa_projectile_fixture_reuse(void);
int wa_projectile_fixture_special(int mode_, s32 x_, s32 y_);
int wa_projectile_fixture_wall(s32 x_, s32 y_);
int wa_projectile_fixture_friendly_seed(s32 left_, s32 top_, s32 right_, s32 bottom_);
int wa_projectile_fixture_block_pair(s32 x_, s32 y_, s32 home_x_, s32 home_y_,
                                    u16 damaged_, u16 replacement_);

enum
  {
    Wa_PRESENT_FRAMES = 24,
    Wa_DEATH_WAIT_LIMIT = 256,
    Wa_HURT_NATIVE_TICKS = 120,
    Wa_RF_FIRST_INTERVAL = 15,
    Wa_RF_SECOND_INTERVAL = 14,
    Wa_SCAN_STEP_PIXELS = 8,
    Wa_CLEAR_RADIUS_PIXELS = 32,
    Wa_CLEAR_TOP_PIXELS = 40,
    Wa_CLEAR_BOTTOM_PIXELS = 24,
    Wa_TARGET_MARGIN_PIXELS = 64,
    Wa_PROJECTILE_BLASTER = 0,
    Wa_PROJECTILE_RF = 2,
    Wa_PROJECTILE_BOUNCER = 3,
    Wa_AMMO_RF = 1,
    Wa_AMMO_TNT = 4,
    Wa_CHECKPOINT_MODIFIER = 10,
    Wa_BOARD_ON_MODIFIER = 35,
    Wa_BOARD_OFF_MODIFIER = 38,
    Wa_BOARD_ON_POINTS = 3,
    Wa_BOARD_INVISIBLE_SPRITE = 255,
    Wa_BOARD_GRAVITY_NATIVE_TICKS = 2,
    Wa_WALL_STEP_PIXELS = 4,
    Wa_NATIVE_CLOCK_UPDATES = 32,
    Wa_NATIVE_TRAJECTORY_UPDATES = 4,
    Wa_ORDINARY_TRAJECTORY_UPDATES = 2,
    Wa_WRAP_PATH_PIXELS = 128,
    Wa_CHECKPOINT_TOP_OFFSET_PIXELS = 40,
    Wa_RESTORE_FALL_LIMIT_PIXELS = 5,
    Wa_RESTORE_LEFT_PROBE_QUARTERS = 3,
    Wa_RESTORE_SUPPORT_RIGHT_QUARTERS = 5,
    Wa_RESTORE_SWEEP_RIGHT_QUARTERS = 6
  };

static
void
_wa_input(u32 buttons_)
{
  gGame.padButtons = buttons_;
  gGame.padPressed = 0;
  PlayerUpdate(&sPlayer, &gLevel, buttons_);
  EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  BulletsUpdate();
  if(EventNativeSteps() != 0U)
    LevelEndNativeTick();
  gGame.padButtons = 0;
  gGame.padPressed = 0;
}


static
void
_wa_wait(int steps_)
{
  int i;

  for(i = 0; i < steps_; i++)
    _wa_input(0);
}


static
void
_wa_wait_native(int ticks_)
{
  u32 start = EventNativeTick();
  int update;

  for(update = 0; (update < (ticks_ * 2)) &&
       ((EventNativeTick() - start) < (u32)ticks_); update++)
    _wa_input(0);
  _require((EventNativeTick() - start) == (u32)ticks_,
           "controlled wait observes the exact original native tick interval");
}


static
void
_wa_present(void)
{
  int i;

  for(i = 0; i < Wa_PRESENT_FRAMES; i++)
    {
      LevelDraw();
      _present();
    }
}


static
s32
_wa_center_x(const NativeActor *actor_)
{
  return (((s16)actor_->x * EVENT_QUARTER_PIXELS) + (TILE_SIZE / 2));
}


static
s32
_wa_bottom_y(const NativeActor *actor_)
{
  u8 animation = actor_->record[((s8)actor_->record[8] < 0) ? 5 : 6];

  return ((s16)actor_->y + EventAnimOffset(animation));
}


static
int
_wa_is_clear(s32 x_, s32 y_)
{
  int x;
  int y;
  int i;
  int column;
  int row;
  u32 cell;
  u32 type;
  s32 home_x;
  s32 home_y;
  NativeActor actor;

  for(y = -Wa_CLEAR_TOP_PIXELS; y <= Wa_CLEAR_BOTTOM_PIXELS;
      y += Wa_SCAN_STEP_PIXELS)
    {
      for(x = -Wa_CLEAR_RADIUS_PIXELS; x <= Wa_CLEAR_RADIUS_PIXELS;
          x += Wa_SCAN_STEP_PIXELS)
        {
          if(LevelIsSolid(&gLevel, (x_ + x), (y_ + y)))
            return 0;
        }
    }

  for(i = 0; i < MAX_EVENT_CHILDREN; i++)
    {
      if(!EventReadNative((u32)i, &actor))
        continue;
      x = _wa_center_x(&actor);
      y = _wa_bottom_y(&actor);
      if((x > (x_ - Wa_TARGET_MARGIN_PIXELS)) && (x < (x_ + Wa_TARGET_MARGIN_PIXELS)) &&
         (y > (y_ - Wa_TARGET_MARGIN_PIXELS)) && (y < (y_ + Wa_TARGET_MARGIN_PIXELS)))
        return 0;
    }

  // Not-yet-admitted cells still own real encounter placements. Do not select
  // an apparently empty off-camera pocket that only the old eager pool exposed.
  for(row = (((y_ - Wa_TARGET_MARGIN_PIXELS) / TILE_SIZE) - 1);
      row <= ((y_ + Wa_TARGET_MARGIN_PIXELS) / TILE_SIZE); row++)
    {
      if((row < 0) || (row >= gLevel.lh))
        continue;
      for(column = (((x_ - Wa_TARGET_MARGIN_PIXELS) / TILE_SIZE) - 1);
          column <= ((x_ + Wa_TARGET_MARGIN_PIXELS) / TILE_SIZE); column++)
        {
          if((column < 0) || (column >= gLevel.lw))
            continue;
          cell = ((row * gLevel.lw) + column);
          type = (gLevel.grid[(cell * 2U) + 1U] & 127U);
          if((type == 0U) || !EventAllowed((int)type))
            continue;
          home_x = ((column * TILE_SIZE) + (TILE_SIZE / 2));
          home_y = ((row + 1) * TILE_SIZE);
          if((home_x > (x_ - Wa_TARGET_MARGIN_PIXELS)) &&
             (home_x < (x_ + Wa_TARGET_MARGIN_PIXELS)) &&
             (home_y > (y_ - Wa_TARGET_MARGIN_PIXELS)) &&
             (home_y < (y_ + Wa_TARGET_MARGIN_PIXELS)))
            return 0;
        }
    }

  return 1;
}


static
void
_wa_find_clear(void)
{
  int x;
  int y;
  s32 px;
  s32 py;

  for(y = 3; y < (gLevel.lh - 3); y++)
    {
      for(x = 3; x < (gLevel.lw - 3); x++)
        {
          px = ((x * TILE_SIZE) + (TILE_SIZE / 2));
          py = (y * TILE_SIZE);
          if(_wa_is_clear(px, py))
            {
              player_relocate(px, py);
              return;
            }
        }
    }

  _require(0, "weapons actual clear mask region exists");
}


static
void
_wa_open(int level_)
{
  player_begin_run();
  LevelResetRunScore();
  gGame.state = GS_LEVEL;
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  _require(LevelEnter(level_) >= 0, "weapons/abilities real scene assets");
}

// Finite commanded viewport setup; real follow and edge admission remain active.
static
void
_wa_camera_to(s32 x_, s32 y_)
{
  s32 target_x;
  s32 target_y;
  s32 delta;

  target_x = sCamX;
  target_y = sCamY;
  sCamX = x_;
  sCamY = y_;
  LevelClampCamera();
  x_ = sCamX;
  y_ = sCamY;
  sCamX = target_x;
  sCamY = target_y;
  while((target_x != x_) || (target_y != y_))
    {
      if(target_y != y_)
        {
          delta = (y_ - target_y);
          if(delta > TILE_SIZE)
            delta = TILE_SIZE;
          if(delta < -TILE_SIZE)
            delta = -TILE_SIZE;
          target_y += delta;
        }
      else
        {
          delta = (x_ - target_x);
          if(delta > TILE_SIZE)
            delta = TILE_SIZE;
          if(delta < -TILE_SIZE)
            delta = -TILE_SIZE;
          target_x += delta;
        }

      sCamX = target_x;
      sCamY = target_y;
      EventUpdate(-GAME_SCREEN_W, -GAME_SCREEN_H);
      BulletsUpdate();
      if(EventNativeSteps() != 0U)
        LevelEndNativeTick();
      EventUpdate(-GAME_SCREEN_W, -GAME_SCREEN_H);
      BulletsUpdate();
      if(EventNativeSteps() != 0U)
        LevelEndNativeTick();
    }
}


static
int
_wa_native_cell(u32 cell_)
{
  NativeActor actor;
  int slot;

  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    {
      if(EventReadNative((u32)slot, &actor) &&
         (g_EVENT_CHILD_OWNER[slot] == 4) &&
         (actor.cell_x == (cell_ % gLevel.lw)) &&
         (actor.cell_y == (cell_ / gLevel.lw)))
        return slot;
    }

  return -1;
}


static
int
_wa_admit_cell(u32 cell_)
{
  s32 x = ((cell_ % gLevel.lw) * TILE_SIZE);
  s32 y = ((cell_ / gLevel.lw) * TILE_SIZE);
  int slot = _wa_native_cell(cell_);

  if(slot >= 0)
    return slot;
  // A round trip releases stale copies before returning to the requested viewport.
  _wa_camera_to((x < ((gLevel.lw * TILE_SIZE) / 2)) ?
                ((gLevel.lw - 1) * TILE_SIZE) : 0,
                (y - (GAME_VIEW_H / 2)));
  _wa_camera_to((x - (GAME_SCREEN_W / 2)), (y - (GAME_VIEW_H / 2)));
  slot = _wa_native_cell(cell_);
  _require(slot >= 0, "authored original cell is admitted through camera reentry");
  return slot;
}



static
void
_wa_prepare_stationary(void)
{
  _wa_find_clear();
  // Public ability setup isolates weapon timing from falls and event contacts.
  player_set_flying(1);
  LevelStep();
  _require(gGame.state == GS_LEVEL, "weapons fixture stays in real level");
}


static
void
_wa_check_native_projectiles(int level_)
{
  int definition;
  int update;
  int observed;
  s32 x;
  s32 y;

  _wa_open(level_);
  _wa_prepare_stationary();
  x = FIXTOI(sPlayer.x);
  y = FIXTOI(sPlayer.y);
  for(definition = 0; definition <= Wa_PROJECTILE_BOUNCER; definition++)
    {
      _smoke_request_pause(0);
      _require(wa_projectile_fixture_start(definition, x, y, 0),
               "ordinary projectile constructors remain genuine during paused consumer probe");
      EventUpdate(x, y);
      _require((EventNativeSteps() == 0U) && wa_projectile_fixture_step(),
               "actual paused admission freezes shared friendly and hostile projectile records");
      gGame.padButtons = ControlStart;
      gGame.padPressed = ControlStart;
      _advance_game();
      gGame.padButtons = 0;
      gGame.padPressed = 0;
      observed = 1;
      for(update = 0; update < Wa_NATIVE_CLOCK_UPDATES; update++)
        {
          if((update % Wa_ORDINARY_TRAJECTORY_UPDATES) == 0)
            _require(wa_projectile_fixture_start(definition, x, y, 0),
                     "ordinary0..3 constructors use actual BULT velocity/kind");
          EventUpdate(x, y);
          _require(EventNativeSteps() == 1U, "ordinary trajectory admits one native frame per call");
          observed |= (EventNativeAccelerationGate() ? 4 : 2);
          _require(wa_projectile_fixture_step(),
                   "shared friendly/hostile slots preserve exact postmove byte DY");
          if(EventNativeSteps() != 0U)
            LevelEndNativeTick();
        }

      _require(observed == 7, "ordinary trajectory covers genuine paused native0 and both e200 gates");
    }

  BulletsShutdown();
  LevelExit();
}


static
int
_wa_wrap_path_is_clear(s32 x_, s32 y_)
{
  int offset;

  for(offset = 0; offset <= Wa_WRAP_PATH_PIXELS; offset += Wa_SCAN_STEP_PIXELS)
    {
      if(!_wa_is_clear(x_, (y_ + offset)))
        return 0;
    }

  return 1;
}


static
void
_wa_find_wrap_path(s32 *x_, s32 *y_)
{
  s32 x;
  s32 y;

  for(y = TILE_SIZE; y < ((gLevel.lh * TILE_SIZE) - Wa_WRAP_PATH_PIXELS);
      y += TILE_SIZE)
    {
      for(x = TILE_SIZE; x < ((gLevel.lw - 1) * TILE_SIZE); x += TILE_SIZE)
        {
          if(_wa_wrap_path_is_clear(x, y))
            {
              *x_ = x;
              *y_ = y;
              return;
            }
        }
    }

  _require(0, "actual mask provides signed-byte projectile wrap path");
}


static
void
_wa_check_projectile_wrap(void)
{
  s32 x;
  s32 y;
  int update;
  int native_steps = 0;

  _wa_open(0);
  _wa_find_wrap_path(&x, &y);
  for(update = 0; update < Wa_NATIVE_CLOCK_UPDATES; update++)
    {
      EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
      if((EventNativeSteps() != 0) && EventNativeAccelerationGate())
        break;
      BulletsUpdate();
      if(EventNativeSteps() != 0U)
        LevelEndNativeTick();
    }

  _require(update < Wa_NATIVE_CLOCK_UPDATES, "wrap fixture reaches actual e200 gate");
  _require(wa_projectile_fixture_start(Wa_PROJECTILE_BOUNCER, x, y, 1),
           "signed-wrap fixture seeds DY only on actual BULT3 constructors");
  for(update = 0; update < Wa_NATIVE_TRAJECTORY_UPDATES; update++)
    {
      _require(wa_projectile_fixture_step(),
               "shared original shots move with +127 then wrapped -128 DY");
      if(EventNativeSteps() != 0U)
        LevelEndNativeTick();
      native_steps += (int)EventNativeSteps();
      if(native_steps == 2)
        break;
      EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
    }

  _require(native_steps == 2, "wrap trajectory observes the next native movement");
  BulletsShutdown();
  LevelExit();
}


static
void
_wa_check_special_projectiles(void)
{
  int mode;
  int phase;
  int update;
  int energy;
  s32 x;
  s32 y;

  _wa_open(0);
  _wa_prepare_stationary();
  x = FIXTOI(sPlayer.x);
  y = (FIXTOI(sPlayer.y) + 12);
  energy = player_energy();
  for(mode = 0; mode < 5; mode++)
    {
      for(phase = 0; phase < 4; phase++)
        {
          for(update = 0; update < Wa_NATIVE_CLOCK_UPDATES; update++)
            {
              EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
              if(EventNativeSteps() != 0U)
                break;
            }

          _require(update < Wa_NATIVE_CLOCK_UPDATES, "special shot reaches a real native tick");
          _require(wa_projectile_fixture_special(mode, x, y),
                   "actual raw2/raw3 timers and single-random constructor preserve original trajectory");
          LevelEndNativeTick();
          _require(player_energy() == energy, "below-player special shot does not query future motion");
        }
    }

  BulletsShutdown();
  LevelExit();
}


static
void
_wa_select(int weapon_)
{
  int i;

  for(i = 0; i < 6; i++)
    {
      if(player_weapon_type() == weapon_)
        return;
      _wa_input(0);
      _wa_input(ControlB);
      _wa_input(0);
    }

  _require(0, "weapon-cycle input reaches available weapon");
}


static
void
_wa_check_blaster_finite(void)
{
  int selected;

  _wa_open(0);
  _wa_prepare_stationary();
  _require(PlayerAmmo() == -1, "fresh blaster has unlimited ammunition");
  _wa_input(ControlC);
  _require(BulletCount() == 1, "real blaster fires one projectile");
  _wa_input(ControlC);
  _require(BulletCount() == 1, "unupgraded held fire is not automatic");
  _wa_input(0);
  _wa_input(ControlC);
  _require(BulletCount() == 2, "released blaster fires again");
  _require(PlayerAmmo() == -1, "blaster firing never consumes inventory");
  _wa_input(0);
  BulletsShutdown();
  player_add_weapon_ammo(0, 2);
  player_add_weapon_ammo(Wa_AMMO_RF, 2);
  _require((player_weapon_type() == 0) && (player_weapon_ammo(Wa_AMMO_RF) == 2),
           "first normal ammo selects toaster while later RF admission preserves that selection");
  _wa_input(ControlB);
  selected = player_weapon_type();
  _require(selected == Wa_AMMO_RF, "actual cycle advances selected toaster to loaded RF");
  _wa_input(ControlB);
  _require(player_weapon_type() == selected, "held cycle input selects only once");
  _wa_select(0);
  _wa_input(ControlC);
  _require(PlayerAmmo() == 1, "finite shot consumes exactly one ammo");
  _wa_input(0);
  _wa_input(ControlC);
  _require(player_weapon_ammo(0) == 0, "last finite shot empties its inventory");
  _require((player_weapon_type() == 0) && (PlayerAmmo() == 0),
           "last finite shot retains its empty selection until the next PRE input pass");
  _wa_wait_native(1);
  _require((player_weapon_type() == Wa_AMMO_RF) && (PlayerAmmo() == 2),
           "next PRE input falls back to the highest loaded normal weapon without spending its ammo");
  _wa_present();
  LevelExit();
}


static
void
_wa_check_rf_pair_reservation(void)
{
  int i;
  int fired;
  s32 x = FIXTOI(sPlayer.x);
  s32 y = (FIXTOI(sPlayer.y) - (TILE_SIZE / 2));

  BulletsShutdown();
  fired = bullet_fire(x, y, 1, Wa_PROJECTILE_RF, 0);
  _require(fired && (BulletCount() == 2), "actual RF BULT spawns projectile pair");
  BulletsShutdown();
  for(i = 0; i < (MAX_BULLETS - 1); i++)
    {
      fired = bullet_fire(x, y, 1, Wa_PROJECTILE_BLASTER, 0);
      _require(fired, "real blaster reserves available projectile slot");
    }

  fired = bullet_fire(x, y, 1, Wa_PROJECTILE_RF, 0);
  _require(fired && (BulletCount() == MAX_BULLETS),
           "native RF independently admits its first path into the last shared slot");
  _require(bullets_spawn_enemy(Wa_PROJECTILE_BLASTER, x, y, 1) == 0,
           "sixteen friendly shots leave no separate hostile pool");
  player_add_weapon_ammo(Wa_AMMO_RF, 1);
  _wa_input(ControlC);
  _require(player_weapon_ammo(Wa_AMMO_RF) == 0,
           "original firing spends finite ammo before full-pool admission");
  _wa_input(0);
  BulletsShutdown();
  for(i = 0; i < (MAX_BULLETS - 1); i++)
    _require(bullets_spawn_enemy(Wa_PROJECTILE_BLASTER, x, (y + TILE_SIZE), 1) == 1,
             "hostile constructors reserve the same original shared slots");
  fired = bullet_fire(x, y, 1, Wa_PROJECTILE_RF, 0);
  _require(fired && (BulletCount() == 1) &&
           (bullets_spawn_enemy(Wa_PROJECTILE_BLASTER, x, y, 1) == 0),
           "fifteen hostile shots leave one RF half, not a second friendly pool");
  BulletsShutdown();
}


static
void
_wa_hold_rf_interval(u16 last_, int interval_, int ammo_)
{
  u32 before;
  s32 pre_tick;
  s32 delta;
  int boundary = 0;
  int update;
  _smoke_request_pause(ControlC);
  before = EventNativeTick();
  _wa_input(ControlC);
  _require((EventNativeSteps() == 0U) && (EventNativeTick() == before) &&
           (g_LAST_FIRE_TICK == last_) && (player_weapon_ammo(Wa_AMMO_RF) == ammo_),
           "actual paused held input cannot advance rapid fire or spend ammunition");
  gGame.padButtons = ControlStart;
  gGame.padPressed = ControlStart;
  _advance_game();
  gGame.padButtons = 0;
  gGame.padPressed = 0;


  for(update = 0; update < ((interval_ + 2) * 2); ++update)
    {
      before = EventNativeTick();
      pre_tick = (u16)before;
      _wa_input(ControlC);
      _require(EventNativeTick() == (before + 1U),
               "held RF observes one shared world native increment");
      delta = (pre_tick - (s32)last_);
      if(delta == interval_)
        boundary = 1;
      if((pre_tick > ((s32)last_ + interval_)) ||
         (pre_tick < ((s32)last_ - interval_)))
        {
          _require(boundary && (delta == (interval_ + 1)) && g_FIRED_THIS_TICK &&
                   (g_LAST_FIRE_TICK == (u16)pre_tick) &&
                   (player_weapon_ammo(Wa_AMMO_RF) == (ammo_ - 1)),
                   "held RF spends exactly one round on the first PRE tick strictly beyond its interval");
          return;
        }
      _require(!g_FIRED_THIS_TICK && (g_LAST_FIRE_TICK == last_) &&
               (player_weapon_ammo(Wa_AMMO_RF) == ammo_),
               "held RF spends nothing through the inclusive native interval boundary");
    }
  _require(0, "held RF reaches its strict native repeat boundary");
}


static
void
_wa_check_rf_cadence(void)
{
  u16 last;

  _wa_open(0);
  _wa_prepare_stationary();
  _wa_check_rf_pair_reservation();
  player_add_weapon_ammo(Wa_AMMO_RF, 5);
  player_add_rapid_fire();
  last = (u16)EventNativeTick();
  _wa_input(ControlC);
  _require(player_weapon_ammo(Wa_AMMO_RF) == 4, "rapid RF initial shot spends one round");
  _require((EventNativeSteps() == 1U) && (g_LAST_FIRE_TICK == last),
           "initial rapid shot latches the actual PRE world native tick");
  _wa_hold_rf_interval(last, Wa_RF_FIRST_INTERVAL, 4);
  _wa_input(0);
  BulletsShutdown();
  player_add_rapid_fire();
  last = (u16)EventNativeTick();
  _wa_input(ControlC);
  _require(player_weapon_ammo(Wa_AMMO_RF) == 2, "second rapid upgrade starts immediately");
  _require((EventNativeSteps() == 1U) && (g_LAST_FIRE_TICK == last),
           "second rapid upgrade latches the next attempted PRE tick");
  _wa_hold_rf_interval(last, Wa_RF_SECOND_INTERVAL, 2);
  _require(player_fire_speed() == 2, "rapid upgrades accumulate in run inventory");
  _wa_present();
  _wa_input(0);
  LevelExit();
}


static
int
_wa_find_wall(s32 *x_, s32 *y_)
{
  s32 x;
  s32 y;

  for(y = TILE_SIZE; y < ((gLevel.lh - 1) * TILE_SIZE); y += Wa_WALL_STEP_PIXELS)
    {
      for(x = TILE_SIZE; x < ((gLevel.lw - 1) * TILE_SIZE); x += Wa_WALL_STEP_PIXELS)
        {
          if(!LevelIsSolid(&gLevel, x, y) &&
             !LevelIsSolid(&gLevel, x, (y - Wa_WALL_STEP_PIXELS)) &&
             LevelIsSolid(&gLevel, (x + Wa_WALL_STEP_PIXELS), y) &&
             LevelIsSolid(&gLevel,
                          (x + Wa_WALL_STEP_PIXELS),
                          (y - Wa_WALL_STEP_PIXELS)) &&
             _wa_is_clear((x - Wa_TARGET_MARGIN_PIXELS), y) &&
             wa_projectile_fixture_wall(((x + Wa_WALL_STEP_PIXELS) - 1), y))
            {
              // The current raw sprite's inset facing corner reaches the mask;
              // collision does not wait for a fractional candidate or next tick.
              *x_ = ((x + Wa_WALL_STEP_PIXELS) - 1);
              *y_ = y;
              return 1;
            }
        }
    }

  return 0;
}


static
void
_wa_check_bounce(void)
{
  s32 x;
  s32 y;
  int fired;

  _wa_open(0);
  _require(_wa_find_wall(&x, &y), "real mask provides observable projectile wall");
  player_relocate((x - TILE_SIZE), (y + (TILE_SIZE / 2)));
  player_set_flying(1);
  _level_reset_camera();
  // Let the real native camera phase account for this relocation in its ring.
  _smoke_request_pause(0);
  fired = bullet_fire(x, y, 1, Wa_PROJECTILE_BLASTER, 0);
  _require(fired, "wall probe uses actual blaster BULT");
  EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  BulletsUpdate();
  if(EventNativeSteps() != 0U)
    LevelEndNativeTick();
  _require((EventNativeSteps() == 0U) && (BulletCount() == 1),
           "actual paused projectile consumer preserves the wall probe without motion");
  gGame.padButtons = ControlStart;
  gGame.padPressed = ControlStart;
  _advance_game();
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  _require(EventNativeSteps() == 1U, "wall probe collides on its first native step");
  _require(BulletsUpdate() == 0, "wall termination is terrain, not a shared48 actor wound");
  if(EventNativeSteps() != 0U)
    LevelEndNativeTick();
  _require(BulletCount() == 0, "blaster terminates on actual solid mask");
  BulletsShutdown();
  fired = bullet_fire(x, y, 1, Wa_PROJECTILE_BOUNCER, 0);
  _require(fired, "wall probe uses actual bouncer BULT");
  EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  BulletsUpdate();
  if(EventNativeSteps() != 0U)
    LevelEndNativeTick();
  EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  BulletsUpdate();
  if(EventNativeSteps() != 0U)
    LevelEndNativeTick();
  _require(BulletCount() == 1, "bouncer remains alive at same solid wall");
  player_relocate((x - TILE_SIZE), (y + (TILE_SIZE / 2)));
  player_set_flying(1);
  LevelStep();
  _wa_present();
  LevelExit();
}


static
int
_wa_find_modifier(int modifier_)
{
  u32 cell;
  u32 type;

  for(cell = 0; cell < ((u32)gLevel.lw * gLevel.lh); cell++)
    {
      type = (gLevel.grid[(cell * 2U) + 1U] & 127U);
      if((type != 0U) && EventAllowed((int)type) &&
         (sTypes[type].modifier == modifier_))
        return _wa_admit_cell(cell);
    }

  _require(0, "required actual ability event exists in the complete authored grid");
  return -1;
}


static
void
_wa_contact_native_tick(void)
{
  do
    {
      LevelAdvanceWater();
      EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
      BulletsUpdate();
      if(EventNativeSteps() != 0U)
        {
          LevelEndNativeTick();
          LevelCommitWaterSurface();
        }
    }
  while(EventNativeSteps() == 0U);
}


static
void
_wa_touch(int index_)
{
  NativeActor actor;
  Rect frame;

  _require(EventReadNative((u32)index_, &actor), "ability contact has a live native actor");
  _require(EventNativeFrameRect(_native_animation(index_), actor.record[7], &frame),
           "ability contact resolves current original artwork");
  player_relocate(((actor.x + frame.rect_XLeft) * EVENT_QUARTER_PIXELS),
                  (actor.y + frame.rect_YTop + PLAYER_BODY_HEIGHT));
  _level_reset_camera();
  _wa_contact_native_tick();
}


//5:3312..3323 saves native left and TOP-40; the port exposes center/bottom.
static
void
_wa_checkpoint_position(const NativeActor *actor_, s32 *x_, s32 *y_)
{
  *x_ = (((s16)actor_->x * EVENT_QUARTER_PIXELS) + PLAYER_BODY_HALF_WIDTH);
  *y_ = (((s16)actor_->y - Wa_CHECKPOINT_TOP_OFFSET_PIXELS) + PLAYER_BODY_HEIGHT);
}


// Independent original inclusive downward sweep, not the player's mover.
static
s32
_wa_restore_fall(s32 x_, s32 bottom_, s32 *dy_)
{
  u16 quarter_x = ((u16)(x_ - PLAYER_BODY_HALF_WIDTH) / EVENT_QUARTER_PIXELS);
  s32 speed = FIXTOI(*dy_);
  s32 step;

  if(speed == 0)
    return bottom_;
  for(step = 0; step <= speed; step++)
    {
      bottom_++;
      if(!native_mask_passable((u16)(quarter_x + Wa_RESTORE_LEFT_PROBE_QUARTERS),
                               (u16)bottom_) &&
         !native_mask_passable((u16)(quarter_x + Wa_RESTORE_SWEEP_RIGHT_QUARTERS),
                               (u16)bottom_))
        {
          *dy_ = 0;
          break;
        }
    }

  return bottom_;
}


static
void
_wa_check_restore_motion(s32 x_, s32 y_, u32 parity_, int supported_)
{
  const SmokeRestoreObservation *motion = &g_SMOKE_RESTORE;
  u16 quarter_x = ((u16)(x_ - PLAYER_BODY_HALF_WIDTH) / EVENT_QUARTER_PIXELS);
  s32 expected_y = y_;
  s32 dy = motion->before_dy;
  int airborne;

  _require((motion->before_x == ITOFIX(x_)) &&
           (motion->before_y == ITOFIX(y_)) && (motion->before_dx == 0) && (dy >= 0),
           "restore reaches PRE motion at the exact saved point with terminal horizontal rest");
  _require(motion->after_tick == (motion->before_tick + 1U),
           "post-restore PRE motion consumes exactly one admitted native frame");
  airborne = (native_mask_passable((u16)(quarter_x + Wa_RESTORE_LEFT_PROBE_QUARTERS),
                                   (u16)(y_ - 1)) &&
              native_mask_passable((u16)(quarter_x + Wa_RESTORE_SUPPORT_RIGHT_QUARTERS),
                                   (u16)(y_ - 1)) &&
              !supported_);
  _require(_sample_contact_type(x_, y_, airborne) == NULL,
           "actual level24 restore points have no authored tube or belt force");
  if((motion->before_tick & 1U) == parity_)
    dy += FIX_SCALE;
  if(!airborne)
    dy = 0;
  if(dy > ITOFIX(Wa_RESTORE_FALL_LIMIT_PIXELS))
    dy = ITOFIX(Wa_RESTORE_FALL_LIMIT_PIXELS);
  expected_y = _wa_restore_fall(x_, y_, &dy);

  _require((motion->after_x == ITOFIX(x_)) &&
           (motion->after_y == ITOFIX(expected_y)) &&
           (motion->after_dx == 0) && (motion->after_dy == dy),
           "first restored PRE motion matches source parity gravity and inclusive mask sweep before actors");
}


static
void
_wa_restore_step(s32 x_, s32 y_)
{
  u32 restore_count = g_SMOKE_RESTORE.restore_count;
  u32 updates = g_SMOKE_RESTORE.update_calls;
  u32 tick = EventNativeTick();
  u32 parity = ((u32)g_LAST_JUMP_TICK & 1U);
  int supported = EventNativePlayerSupported();
  int ordinary = (!gLevel.hasWater && (g_NATIVE_MODE == PlayerMode_NORMAL) &&
                  !sFastFeet && (g_JUMP_VELOCITY >= 0) && !g_NATIVE_ENV_ACTIVE &&
                  !g_HURT_STUN);

  LevelStep();
  if(g_SMOKE_RESTORE.restore_count == restore_count)
    return;
  _require((g_SMOKE_RESTORE.restore_count == (restore_count + 1U)) &&
           (g_SMOKE_RESTORE.motion_count == g_SMOKE_RESTORE.restore_count) &&
           (g_SMOKE_RESTORE.update_calls == (updates + 1U)),
           "actual frame restores once before forwarding its one real PlayerUpdate");
  _require((g_SMOKE_RESTORE.restored_x == ITOFIX(x_)) &&
           (g_SMOKE_RESTORE.restored_y == ITOFIX(y_)) &&
           (g_SMOKE_RESTORE.restored_quarter_x ==
            ((u16)(x_ - PLAYER_BODY_HALF_WIDTH) / EVENT_QUARTER_PIXELS)),
           "END restore writes exact Source saved full and quarter coordinates before physics");
  _require(EventNativeTick() == (u16)(tick + 1U),
           "restored frame still executes the real WORLD actor clock after PRE motion");
  _require(ordinary, "level24 checkpoint restoration resumes ordinary nonascending native motion");
  _wa_check_restore_motion(x_, y_, parity, supported);
}


static
void
_wa_die_respawn(s32 x_, s32 y_)
{
  int lives = PlayerLives();
  u32 restore_count = g_SMOKE_RESTORE.restore_count;
  s32 saved_x;
  s32 saved_y;
  int step;

  player_checkpoint(&saved_x, &saved_y);
  _require((saved_x == x_) && (saved_y == y_),
           "real saved checkpoint matches independent spawn or collected native actor coordinates");

  player_kill();
  player_kill();
  _require(PlayerIsDying() && (PlayerLives() == lives),
           "death latches once without spending a life before its terminal phase");
  _wa_restore_step(x_, y_);
  _wa_present();
  for(step = 0; (PlayerIsDying() || player_is_restoring()) &&
       (step < Wa_DEATH_WAIT_LIMIT); step++)
    {
      gGame.padButtons = 0;
      gGame.padPressed = 0;
      _wa_restore_step(x_, y_);
    }
  _require(!PlayerIsDying() && !player_is_restoring() && (PlayerLives() == (lives - 1)),
           "original death and 31-native-tick restoration complete after spending one life");
  _require(g_SMOKE_RESTORE.restore_count == (restore_count + 1U),
           "one exact restore boundary is observed without suppressing subsequent motion or actors");
  _require(PlayerEnergyPct() == 100, "respawn restores full energy");
}


static
void
_wa_check_checkpoint(void)
{
  int checkpoint;
  int strength;
  int i;
  int ammo;
  int lives;
  s32 spawn_x;
  s32 spawn_y;
  ProjectileHit hit;
  ProjectileRect projectile;
  u32 cell;
  s32 checkpoint_x;
  s32 checkpoint_y;
  NativeActor actor;
  Rect frame;

  _wa_open(24);
  spawn_x = ((gLevel.startX * TILE_SIZE) + PLAYER_BODY_HALF_WIDTH);
  spawn_y = (gLevel.startY * TILE_SIZE);
  _require((sPlayer.x == ITOFIX(spawn_x)) && (sPlayer.y == ITOFIX(spawn_y)),
           "actual scene initialization matches independent source spawn inputs");
  checkpoint = _wa_find_modifier(Wa_CHECKPOINT_MODIFIER);
  _require(EventReadNative((u32)checkpoint, &actor), "checkpoint native source cell");
  cell = ((actor.cell_y * gLevel.lw) + actor.cell_x);
  _wa_checkpoint_position(&actor, &checkpoint_x, &checkpoint_y);
  strength = sTypes[g_EVENT_TEMPLATE_TYPE[checkpoint]].strength;
  _require(strength > 0, "actual checkpoint requires destruction");
  hit.sound_x = _wa_center_x(&actor);
  player_add_weapon_ammo(Wa_AMMO_RF, 7);
  player_add_rapid_fire();
  PlayerAddLife();
  _wa_touch(checkpoint);
  _wa_die_respawn(spawn_x, spawn_y);
  checkpoint = _wa_admit_cell(cell);
  _require(EventReadNative((u32)checkpoint, &actor), "checkpoint reentry reconstructs native copy");
  strength = (s8)actor.record[9];
  _require(EventNativeFrameRect(_native_animation(checkpoint), actor.record[7], &frame),
           "checkpoint damage uses the current original artwork rectangle");
  _smoke_projectile_rect(&projectile,
                         (actor.x + frame.rect_XLeft),
                         (actor.y + frame.rect_YTop));
  for(i = 0; i < strength; i++)
    _require(EventProjectileHit(&projectile, 1, &hit),
             "actual checkpoint accepts consecutive production rectangle wounds");

  _require(!EventProjectileHit(&projectile, 1, &hit),
           "destroyed checkpoint cannot accept another projectile hit");
  _wa_touch(checkpoint);
  _wa_die_respawn(checkpoint_x, checkpoint_y);
  for(i = 0; i < 5; i++)
    _require(player_weapon_ammo(i) == 0, "terminal death clears every original finite ammo slot");
  _require((player_fire_speed() == 0) && (player_weapon_type() == -1),
           "terminal death restores blaster selection and the original firing period");
  player_add_weapon_ammo(Wa_AMMO_RF, 7);
  player_add_rapid_fire();
  ammo = player_weapon_ammo(Wa_AMMO_RF);
  lives = PlayerLives();
  _require((ammo == 7) && (player_fire_speed() == 1) &&
           (player_weapon_type() == Wa_AMMO_RF),
           "new live inventory supplies a nonzero ordinary-level-entry preservation case");
  LevelExit();
  _require(LevelEnter(0) >= 0, "inventory preservation next scene load");
  _require((player_weapon_ammo(Wa_AMMO_RF) == ammo) &&
           (player_fire_speed() == 1) && (PlayerLives() == lives) &&
           (player_weapon_type() == Wa_AMMO_RF),
           "scene entry preserves run inventory and remaining lives");
  LevelExit();
}


static
void
_wa_check_tnt(void)
{
  int checkpoint;
  s32 checkpoint_x;
  s32 checkpoint_y;
  NativeActor actor;

  _wa_open(24);
  checkpoint = _wa_find_modifier(Wa_CHECKPOINT_MODIFIER);
  _require(EventReadNative((u32)checkpoint, &actor), "TNT checkpoint native saved-coordinate source");
  _wa_checkpoint_position(&actor, &checkpoint_x, &checkpoint_y);
  player_relocate(_wa_center_x(&actor), _wa_bottom_y(&actor));
  player_set_flying(1);
  player_add_weapon_ammo(Wa_AMMO_TNT, 2);
  _wa_select(Wa_AMMO_TNT);
  _wa_input(ControlC);
  _require(player_weapon_ammo(Wa_AMMO_TNT) == 1, "TNT blast spends exactly one round");
  _require(player_weapon_type() != Wa_AMMO_TNT, "TNT blast falls back instead of repeating");
  _wa_input(ControlC);
  _require(player_weapon_ammo(Wa_AMMO_TNT) == 1, "held fire cannot spend TNT a second time");
  _wa_input(0);
  _wa_select(Wa_AMMO_TNT);
  _wa_input(ControlC);
  _require(player_weapon_ammo(Wa_AMMO_TNT) == 0, "second selected TNT round is consumed once");
  _require(PlayerAmmo() == -1, "last TNT round falls back to blaster");
  _wa_input(0);
  LevelStep();
  _wa_present();
  _wa_die_respawn(checkpoint_x, checkpoint_y);
  LevelExit();
}


// LEVEL0.002 type19 has HP0 and ANIM125: one raw255 frame, no links.
// Original4:3c2c skips255;5:37d8 bypasses artwork only for negative HP.
// The authored marker remains reusable, but cannot remove flight by contact.
static
void
_wa_check_inert_board_marker(void)
{
  NativeActor actor;
  NativeActor after;
  EventFrameRef frame;
  const u8 *info;
  Rect bounds;
  int off = _wa_find_modifier(Wa_BOARD_OFF_MODIFIER);
  int score = EventScore();
  u16 animation = _native_animation(off);

  _require(EventReadNative((u32)off, &actor) && (g_EVENT_CHILD_OWNER[off] == 4U) &&
           (actor.record[10] == Wa_BOARD_OFF_MODIFIER) && (actor.record[9] == 0),
           "actual AirBoard-off marker is a live zero-health authored native actor");
  info = EventAnimInfo(animation);
  _require((info != NULL) && (info[2] == 0) && (info[6] == 1) &&
           (info[7] == Wa_BOARD_INVISIBLE_SPRITE) &&
           EventAnimFrame(animation, actor.record[7], &frame) &&
           (frame.sprite == Wa_BOARD_INVISIBLE_SPRITE) &&
           !EventNativeFrameRect(animation, actor.record[7], &bounds),
           "authored AirBoard-off raw255 frame has no artwork or linked collision rectangle");
  player_relocate((((s16)actor.x * EVENT_QUARTER_PIXELS) + PLAYER_BODY_HALF_WIDTH),
                  ((s16)actor.y + PLAYER_BODY_HEIGHT));
  _level_reset_camera();
  _require(!EventNativePlayerContact(animation, actor.record[7], actor.x, actor.y),
           "actual primary player pose cannot ordinarily contact the invisible off marker");
  _wa_contact_native_tick();
  _require(EventReadNative((u32)off, &after) && (g_EVENT_CHILD_OWNER[off] == 4U) &&
           (after.cell_x == actor.cell_x) && (after.cell_y == actor.cell_y) &&
           (after.record[10] == Wa_BOARD_OFF_MODIFIER) && (after.record[9] == 0) &&
           player_is_flying() && (EventScore() == score),
           "real native contact leaves the reusable invisible marker flight-and-score neutral");
}


// Original5:45e5..45ef removes AirBoard at terminal death, before delayed restore.
// Do not apply the level24-only ordinary-motion oracle to this flying death.
static
void
_wa_remove_board_on_restore(void)
{
  int lives = PlayerLives();
  int step;
  int terminal = 0;
  s32 saved_x;
  s32 saved_y;
  u32 restores = g_SMOKE_RESTORE.restore_count;

  player_checkpoint(&saved_x, &saved_y);
  _require(player_is_flying() && (lives > 1),
           "actual flying player enters a nonfinal terminal death");
  player_kill();
  player_kill();
  _require(PlayerIsDying() && (PlayerLives() == lives),
           "AirBoard death latches once before terminal life spending");
  for(step = 0; (PlayerIsDying() || player_is_restoring()) &&
       (step < Wa_DEATH_WAIT_LIMIT); step++)
    {
      LevelStep();
      if(player_is_restoring() && !player_is_flying())
        {
          _require((PlayerLives() == (lives - 1)) &&
                   (g_SMOKE_RESTORE.restore_count == restores),
                   "terminal life spending removes AirBoard before delayed position restoration");
          terminal = 1;
        }
    }

  _require(terminal && !PlayerIsDying() && !player_is_restoring() && !player_is_flying() &&
           (PlayerLives() == (lives - 1)) && (PlayerEnergyPct() == 100),
           "genuine terminal death and delayed restoration remove flight and spend one life");
  _require((g_SMOKE_RESTORE.restore_count == (restores + 1U)) &&
           (g_SMOKE_RESTORE.motion_count == g_SMOKE_RESTORE.restore_count) &&
           (g_SMOKE_RESTORE.restored_x == ITOFIX(saved_x)) &&
           (g_SMOKE_RESTORE.restored_y == ITOFIX(saved_y)) &&
           (g_SMOKE_RESTORE.restored_quarter_x ==
            ((u16)(saved_x - PLAYER_BODY_HALF_WIDTH) / EVENT_QUARTER_PIXELS)),
           "AirBoard death forwards real restoration at the exact saved full and quarter coordinates");
}


static
void
_wa_check_removed_board_motion(void)
{
  s32 start_y;
  u32 tick = g_MOTION_TICK;
  int update;

  _wa_find_clear();
  start_y = sPlayer.y;
  // Two actual PRE ticks include a gravity parity even from terminal rest.
  for(update = 0; (update < (Wa_BOARD_GRAVITY_NATIVE_TICKS * 2)) &&
       ((u16)(g_MOTION_TICK - tick) < Wa_BOARD_GRAVITY_NATIVE_TICKS); update++)
    _wa_input(ControlUp);
  _require(((u16)(g_MOTION_TICK - tick) == Wa_BOARD_GRAVITY_NATIVE_TICKS) &&
           !player_is_flying() && (sPlayer.y > start_y),
           "flight removal restores native parity gravity despite held Up input");
}


static
void
_wa_check_airboard(void)
{
  int on;
  int score;
  s32 start_y;

  _wa_open(6);
  on = _wa_find_modifier(Wa_BOARD_ON_MODIFIER);
  score = EventScore();
  _wa_touch(on);
  _require(player_is_flying() && (g_EVENT_CHILD_OWNER[on] == 0U) &&
           (EventScore() == (score + (Wa_BOARD_ON_POINTS * EVENT_SCORE_SCALE))),
           "actual AirBoard pickup enables flight and adds its original three-point award");
  _wa_find_clear();
  LevelStep();
  start_y = sPlayer.y;
  _wa_input(ControlUp);
  _require(sPlayer.y < start_y, "AirBoard Up input ascends without jump");
  _wa_wait(1);
  start_y = sPlayer.y;
  _wa_input(ControlDown);
  _require(sPlayer.y > start_y, "AirBoard Down input descends");
  _wa_wait(1);
  start_y = sPlayer.y;
  _wa_input(0);
  _require(sPlayer.y == start_y, "AirBoard neutral input hovers without gravity");
  _wa_present();
  _wa_check_inert_board_marker();
  _wa_remove_board_on_restore();
  _wa_check_removed_board_motion();
  LevelExit();
}


static
void
_wa_check_protection(void)
{
  int energy;
  int capacity;

  _wa_open(0);
  _wa_prepare_stationary();
  PlayerSetShield(1);
  player_add_bird();
  player_set_invincible(2);
  energy = PlayerEnergyPct();
  capacity = player_energy();
  PlayerDamage(player_hit_points());
  _require((PlayerEnergyPct() == energy) && player_has_bird() &&
           (player_shield_hits() == 1), "star invulnerability precedes shield and bird");
  _wa_wait_native(2);
  _require(!player_is_invincible(), "star expires on simulation clock");
  PlayerDamage(player_hit_points());
  _require((player_shield_hits() == 1) && !player_has_bird() &&
           (PlayerEnergyPct() == energy), "bird absorbs before the retained bubble and energy");
  PlayerDamage(player_hit_points());
  _require((player_shield_hits() == 1) && (PlayerEnergyPct() == energy),
           "native hurt protection blocks immediate damage after bird loss");
  _wa_wait_native(Wa_HURT_NATIVE_TICKS);
  PlayerDamage(player_hit_points());
  _require((player_shield_hits() == 0) && !player_has_bird() &&
           (PlayerEnergyPct() == energy), "bubble absorbs the next admitted native wound");
  PlayerDamage(player_hit_points());
  _require(PlayerEnergyPct() == energy, "bubble hurt protection prevents immediate energy loss");
  _wa_present();
  _wa_wait_native(Wa_HURT_NATIVE_TICKS);
  PlayerDamage(player_hit_points());
  _require(player_energy() == (capacity - player_hit_points()),
           "expired protection permits one native energy damage chunk");
  LevelExit();
}


static
void
_wa_check_difficulty(int difficulty_, int capacity_)
{
  int remaining;
  int lives;

  MenuRestoreSelection(MenuChosenEpisode(), difficulty_);
  _wa_open(0);
  _wa_prepare_stationary();
  lives = PlayerLives();
  _require((player_energy() == capacity_) && (PlayerEnergyPct() == 100),
           "difficulty establishes full native energy capacity");
  for(remaining = (capacity_ - 8); remaining >= 0; remaining -= 8)
    {
      PlayerDamage(8);
      _require((player_energy() == remaining) && !PlayerIsDying() &&
               (PlayerLives() == lives), "zero native energy remains alive");
      _wa_wait_native(Wa_HURT_NATIVE_TICKS);
    }

  PlayerDamage(8);
  _require((player_energy() < 0) && !PlayerIsDying() && (PlayerLives() == lives),
           "a contact-stage negative wound waits for the following native status phase");
  _wa_wait_native(1);
  _require(PlayerIsDying() && (player_energy() == 0) && (PlayerLives() == lives),
           "next native status clamps energy and latches death without spending a life");
  PlayerDamage(8);
  _require((PlayerLives() == lives) && (player_energy() == 0),
           "repeated damage cannot spend a life or wound during death");
  LevelExit();
}


/* Defined after hostile_smoke.inc supplies the real projectile snapshot types. */
static void _check_player_muzzle(void);


static
void
_check_weapon_abilities(void)
{
  int difficulty = MenuChosenDifficulty();
  int episode = MenuChosenEpisode();

  MenuRestoreSelection(0, 1);
  _wa_check_blaster_finite();
  _check_player_muzzle();
  _wa_check_rf_cadence();
  _wa_check_bounce();
  _wa_check_native_projectiles(0);
  _wa_check_native_projectiles(Wa_NATIVE_RAW1_LEVEL);
  _wa_check_projectile_wrap();
  _wa_check_special_projectiles();
  _wa_check_checkpoint();
  _wa_check_tnt();
  _wa_check_airboard();
  _wa_check_protection();
  _wa_check_difficulty(0, 32);
  _wa_check_difficulty(1, 24);
  _wa_check_difficulty(2, 16);
  MenuRestoreSelection(episode, difficulty);
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  player_begin_run();
  LevelResetRunScore();
  kprintf("SMOKE weapons/abilities PASS\n");
}

#endif
