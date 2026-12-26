// Independent raw-frame oracle for native quarter-X/pixel-Y rectangles.

static
int
_collision_reference_frame(u16 animation_, u8 frame_, Rect *bounds_)
{
  const u8 *record;
  const u8 *offset;
  IndexedCelMember member;
  IndexedCelStatus status;
  u16 sprite;
  u8 index;
  u8 length;

  if(animation_ == 128)
    {
      bounds_->rect_XLeft = 0;
      bounds_->rect_XRight = (TILE_SIZE / EVENT_QUARTER_PIXELS);
      bounds_->rect_YTop = 0;
      bounds_->rect_YBottom = TILE_SIZE;
      return 1;
    }

  if((sAnimRaw == NULL) || (animation_ >= 128U))
    return 0;
  record = (sAnimRaw + (animation_ * 64U));
  length = record[6];
  if(length == 0U)
    return 0;
  if(length > 19U)
    length = 19U;
  index = (u8)(frame_ % length);
  sprite = record[7U + index];
  if(sprite > g_EVENT_SPRITE_LIMIT)
    sprite = 255U;
  if(sprite == 255U)
    return 0;
  offset = (sSpriteOffsets + (sprite * 4U));
  // Original1:1ed3 loads every raw slot in bytes before sign extension.
  bounds_->rect_XLeft = (s8)(record[26U + index] +
                            (ReadU16(offset) / EVENT_QUARTER_PIXELS));
  bounds_->rect_YTop = (s8)(record[45U + index] + ReadU16(offset + 2));
  status = EventSpriteMember(sprite, &member);
  bounds_->rect_XRight = (bounds_->rect_XLeft +
                         ((status == IndexedCelStatus_OK) ?
                          (u8)(member.width / EVENT_QUARTER_PIXELS) : 0));
  bounds_->rect_YBottom = (bounds_->rect_YTop + g_EVENT_SPRITE_HEIGHTS[sprite]);
  return 1;
}


static
int
_collision_reference_area(int index_, const Rect *area_)
{
  NativeActor actor;
  Rect bounds;
  const u8 *info;
  u16 animation;
  s32 x;
  s32 y;
  int link;

  if(!EventReadNative((u32)index_, &actor))
    return 0;
  animation = actor.record[((s8)actor.record[8] < 0) ? 5 : 6];
  x = (s16)actor.x;
  y = (s16)actor.y;
  for(link = 0; link <= 9; link++)
    {
      if(_collision_reference_frame(animation, actor.record[7], &bounds) &&
         (area_->rect_XRight >= (s16)(x + bounds.rect_XLeft)) &&
         ((s16)(x + bounds.rect_XRight) > area_->rect_XLeft) &&
         (area_->rect_YBottom > (s16)(y + bounds.rect_YTop)) &&
         ((s16)(y + bounds.rect_YBottom) > area_->rect_YTop))
        return 1;
      if(animation == 128U)
        return 0;
      if((sAnimRaw == NULL) || (animation >= 128U))
        return 0;
      info = (sAnimRaw + (animation * 64U));
      if((info[2] == 0U) || (info[2] > 127U))
        return 0;
      animation = info[2];
      x = (s16)(x + (s8)info[3]);
      y = (s16)(y + (s8)info[4]);
    }

  return 0;
}


static
int
_collision_resolved_area(int index_, const Rect *area_)
{
  NativeActor actor;
  Rect bounds;
  const u8 *info;
  u16 animation;
  s32 x;
  s32 y;
  int link;

  if(!EventReadNative((u32)index_, &actor))
    return 0;
  animation = _native_animation(index_);
  x = (s16)actor.x;
  y = (s16)actor.y;
  for(link = 0; link <= 9; link++)
    {
      if(EventNativeFrameRect(animation, actor.record[7], &bounds) &&
         (area_->rect_XRight >= (s16)(x + bounds.rect_XLeft)) &&
         ((s16)(x + bounds.rect_XRight) > area_->rect_XLeft) &&
         (area_->rect_YBottom > (s16)(y + bounds.rect_YTop)) &&
         ((s16)(y + bounds.rect_YBottom) > area_->rect_YTop))
        return 1;
      if(animation == 128U)
        return 0;
      info = EventAnimInfo(animation);
      if((info == NULL) || (info[2] == 0))
        return 0;
      animation = info[2];
      x = (s16)(x + (s8)info[3]);
      y = (s16)(y + (s8)info[4]);
    }

  return 0;
}


static
void
_collision_check_event(int index_)
{
  static const s32 X_OFFSETS[] =
    {
      -33,
      -32,
      -31,
      -1,
      0,
      1,
      31,
      32,
      33
    };
  static const s32 OFFSETS[] =
    {
      -129,
      -128,
      -127,
      -1,
      0,
      1,
      127,
      128,
      129
    };
  u32 x;
  u32 y;
  Rect area;
  NativeActor actor;
  Rect expected;
  Rect actual;
  int available;

  _require(EventReadNative((u32)index_, &actor), "collision fixture reads live native slot");
  available = _collision_reference_frame(_native_animation(index_), actor.record[7], &expected);
  _require(EventNativeFrameRect(_native_animation(index_), actor.record[7], &actual) ==
           available, "native current-frame availability matches actual original assets");
  if(available)
    _require((actual.rect_XLeft == expected.rect_XLeft) &&
             (actual.rect_XRight == expected.rect_XRight) &&
             (actual.rect_YTop == expected.rect_YTop) &&
             (actual.rect_YBottom == expected.rect_YBottom),
             "native bounds preserve wrapped SINF offsets and raw DOS sprite height");

  for(x = 0; x < (sizeof(X_OFFSETS) / sizeof(X_OFFSETS[0])); x++)
    {
      for(y = 0; y < (sizeof(OFFSETS) / sizeof(OFFSETS[0])); y++)
        {
          area.rect_XLeft = (actor.x + X_OFFSETS[x]);
          area.rect_XRight = area.rect_XLeft;
          area.rect_YTop = (actor.y + OFFSETS[y]);
          area.rect_YBottom = area.rect_YTop;
          _require(_collision_resolved_area(index_, &area) ==
                   _collision_reference_area(index_, &area),
                   "all native point edges match independently decoded current artwork");
          area.rect_XLeft -= (160 / EVENT_QUARTER_PIXELS);
          area.rect_XRight += (160 / EVENT_QUARTER_PIXELS);
          area.rect_YTop -= 100;
          area.rect_YBottom += 100;
          _require(_collision_resolved_area(index_, &area) ==
                   _collision_reference_area(index_, &area),
                   "all native large-area edges match independently decoded current artwork");
        }
    }
}


static
void
_collision_check_shot(s32 x_, s32 y_)
{
  ProjectileHit hit;
  ProjectileRect projectile;
  NativeActor actor;
  NativeActor wounded;
  Rect area;
  int expected = -1;
  int result;
  int i;
  s8 health = 0;

  memset(&hit, 0, sizeof(hit));
  hit.sound_x = (x_ * EVENT_QUARTER_PIXELS);
  _smoke_projectile_rect(&projectile, x_, y_);
  area.rect_XLeft = projectile.x;
  area.rect_XRight = (projectile.x + projectile.width);
  area.rect_YTop = projectile.y;
  area.rect_YBottom = (projectile.y + projectile.height);
  for(i = 0; i < ((projectile.sprite == 0U) ? 1 : MAX_EVENT_CHILDREN); i++)
    {
      if(EventReadNative((u32)i, &actor) && ((s8)actor.record[9] > 0) &&
         _collision_reference_area(i, &area))
        {
          expected = i;
          health = (s8)actor.record[9];
          break;
        }
    }

  result = EventProjectileHit(&projectile, 1, &hit);
  _require(result == (expected >= 0), "actual sprite rectangle retains native global-slot hit result");
  if(expected < 0)
    return;
  if(health > 1)
    _require(EventReadNative((u32)expected, &wounded) &&
             ((s8)wounded.record[9] == (health - 1)),
             "rectangle wounds the original first eligible global slot despite visual flash");
  else if((actor.record[4] == 7) && (actor.record[23] > 0))
    _require(EventReadNative((u32)expected, &wounded) &&
             (wounded.record[23] == (actor.record[23] - 1U)) &&
             (wounded.record[9] == sTypes[actor.record[20]].strength),
             "native segmented path wound consumes one body and restores normalized template health");
  else
    {
      _require((g_EVENT_ACTORS[expected].record[9] == 157U) &&
               (g_EVENT_ACTORS[expected].record[7] == 0U) &&
               (g_EVENT_ACTORS[expected].record[18] == 0U),
               "fatal native wound writes157 sentinel and clears frame/divider bytes");
      if((actor.record[10] == 0U) || (actor.record[10] == 6U) || (actor.record[4] == 21U))
        _require(!EventReadNative((u32)expected, &wounded),
                 "ordinary0/6 and block21 fatal wounds release their global48 slot immediately");
      else
        _require(EventReadNative((u32)expected, &wounded) && (wounded.record[9] == 157U),
                 "other fatal native modifiers retain their sentinel copy until contact");
    }
}

static
void
_check_collision_bounds(void)
{
  int saved_episode = MenuChosenEpisode();
  int saved_difficulty = MenuChosenDifficulty();
  int pass;
  int i;
  int index;
  u32 cases = 0;
  u32 cell;
  u32 type;
  u32 source_count = 0;
  u32 tested_cells;
  u32 before;
  NativeActor actor;
  Rect frame;

  MenuRestoreSelection(0, 3);
  player_begin_run();
  gGame.state = GS_LEVEL;
  _require(LevelEnter(19) >= 0, "collision union real dense Turbo scene load");
  player_set_invincible(60000);
  for(cell = 0; cell < ((u32)gLevel.lw * gLevel.lh); cell++)
    {
      type = (gLevel.grid[(cell * 2U) + 1U] & 127U);
      _require((type == 0U) ||
               ((sTypes[type].modifier != 8U) && (sTypes[type].movement != 47U)),
               "actual LEVEL1.007 authored census contains no guardian family");
      if((type != 0U) && EventAllowed((int)type) && ((s8)sTypes[type].strength > 0))
        source_count++;
    }

  _require(source_count > MAX_EVENT_CHILDREN,
           "complete dense JLV contains more authored targets than native live capacity");
  for(pass = 0; pass < 4; pass++)
    {
      tested_cells = 0;
      for(cell = 0; cell < ((u32)gLevel.lw * gLevel.lh); cell++)
        {
          type = (gLevel.grid[(cell * 2U) + 1U] & 127U);
          if((type == 0U) || !EventAllowed((int)type) || ((s8)sTypes[type].strength <= 0))
            continue;
          // WORLD follows the player and clamps the camera; never wait for
          // the camera to equal an arbitrary cell-centred coordinate.
          _smoke_admit_cell((int)(cell % gLevel.lw), (int)(cell / gLevel.lw));
          before = cases;
          for(i = 0; i < MAX_EVENT_CHILDREN; i++)
            {
              if(!EventReadNative((u32)i, &actor) || ((s8)actor.record[9] <= 0) ||
                 (g_EVENT_NATIVE_CELL[i] != cell))
                continue;
              index = i;
              _collision_check_event(index);
              if(_collision_reference_frame(_native_animation(index), actor.record[7], &frame))
                _collision_check_shot((actor.x + frame.rect_XLeft), (actor.y + frame.rect_YTop));
              cases++;
            }
          if(cases != before)
            tested_cells++;
        }

      if(pass == 0)
        _require(tested_cells > MAX_EVENT_CHILDREN,
                 "first sweep checks distinct authored targets beyond one native window");
      kprintf("SMOKE collision sweep=%d tested-cells=%lu cumulative-cases=%lu\n",
              pass, (unsigned long)tested_cells, (unsigned long)cases);
      LevelStep();
    }

  _require(cases > 0U, "complete native camera traversal exercises real target geometry");

  _collision_check_shot(-129, -129);
  _collision_check_shot((8192 / EVENT_QUARTER_PIXELS), 2048);
  LevelExit();
  MenuRestoreSelection(saved_episode, saved_difficulty);
  kprintf("SMOKE collision bounds cases=%lu native point/area/rectangle slot priority PASS\n",
          (unsigned long)cases);
}
