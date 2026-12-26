// Builds twice with the same current owners/assets and a caller-selected pickup.c.
// Compare every EVENT EXACT line; this diagnostic is not an FPS qualification.
#define main jazz_application_main
#include "main.c"
#undef main
#include "level.c"
#include "bonus.c"
#include "pickup.c"

// Both arms hash the same authored template ID, not obsolete derived view fields.
#ifdef MAX_EVENT_INSTANCES
#define EXACT_SLOT_COUNT (sizeof(sPool) / sizeof(sPool[0]))
#define exact_template_type(slot_) (sPool[(slot_)].type)
#else
#define EXACT_SLOT_COUNT (sizeof(g_EVENT_TEMPLATE_TYPE) / sizeof(g_EVENT_TEMPLATE_TYPE[0]))
#define exact_template_type(slot_) (g_EVENT_TEMPLATE_TYPE[(slot_)])
#endif


enum
  {
    EventExact_HASH_INITIAL = 0x13579BDF,
    EventExact_HASH_MULTIPLIER = 16777619U,
    EventExact_BOUNDARY_COUNT = 8,
    EventExact_CLOCK_STEPS = 420,
    EventExact_PIXELS = (GAME_SCREEN_W * GAME_SCREEN_H * 2),
    EventExact_ANIMATIONS = 128,
    EventExact_ANIMATION_BYTES = 64,
    EventExact_RAW_FRAMES = 19,
    EventExact_EAN_BYTES = 9494
  };

static u32 g_EXACT_QUERY_HASH = EventExact_HASH_INITIAL;
static u32 g_EXACT_TRAVEL_COUNT;

static u32 g_EXACT_AUTHORED_COUNT;


static
void
_exact_require(int condition_, const char *label_)
{
  if(condition_)
    return;
  for(;;)
    {
      kprintf("EVENT EXACT FAIL %s\n", label_);
      WaitVBL(sVblIOReq, 60);
    }
}


static
u32
_exact_mix(u32 hash_, u32 value_)
{
  return ((hash_ ^ value_) * EventExact_HASH_MULTIPLIER);
}


static
u32
_exact_mix_bytes(u32 hash_, const u8 *bytes_, u32 count_)
{
  u32 i;

  for(i = 0; i < count_; i++)
    hash_ = _exact_mix(hash_, bytes_[i]);
  return hash_;
}


static
u32
_exact_event_state(void)
{
  u32 hash = EventExact_HASH_INITIAL;
  u32 byte;
  int i;
  int piece;
  const NativeActor *actor;
  const EventSubmission *draw;
  const EventBridge *bridge;

  // Hash all authored tile/event bytes, including difficulty high bits and
  // permanent low7 tombstones, independently of the48 copied live records.
  hash = _exact_mix(hash, gLevel.lw);
  hash = _exact_mix(hash, gLevel.lh);
  hash = _exact_mix_bytes(hash, gLevel.grid, ((u32)gLevel.lw * gLevel.lh * 2U));
  hash = _exact_mix_bytes(hash, g_EVENT_CELL_ACTIVE, sizeof(g_EVENT_CELL_ACTIVE));
  hash = _exact_mix_bytes(hash, g_EVENT_BLOCK_OWNERS, sizeof(g_EVENT_BLOCK_OWNERS));
  for(i = 0; i < MAX_EVENT_CHILDREN; i++)
    {
      actor = &g_EVENT_ACTORS[i];
      draw = &g_EVENT_SUBMISSIONS[i];
      hash = _exact_mix(hash, g_EVENT_CHILD_OWNER[i]);
      hash = _exact_mix(hash, g_EVENT_CHILD_INDEX[i]);
      hash = _exact_mix(hash, g_EVENT_NATIVE_CELL[i]);
      hash = _exact_mix_bytes(hash, actor->record, sizeof(actor->record));
      hash = _exact_mix(hash, actor->cell_x);
      hash = _exact_mix(hash, actor->cell_y);
      hash = _exact_mix(hash, actor->home_x);
      hash = _exact_mix(hash, actor->home_y);
      hash = _exact_mix(hash, actor->x);
      hash = _exact_mix(hash, actor->y);
      hash = _exact_mix(hash, g_EVENT_RENDER_FLASH[i]);
      hash = _exact_mix(hash, exact_template_type(i));
      hash = _exact_mix(hash, draw->x);
      hash = _exact_mix(hash, draw->y);
      hash = _exact_mix(hash, draw->home_x);
      hash = _exact_mix(hash, draw->home_y);
      hash = _exact_mix(hash, draw->type);
      hash = _exact_mix(hash, draw->animation);
      hash = _exact_mix(hash, draw->frame);
      hash = _exact_mix(hash, draw->fine_x);
      hash = _exact_mix(hash, draw->flags);
      hash = _exact_mix(hash, draw->flash);
      hash = _exact_mix(hash, draw->cursor);
      hash = _exact_mix(hash, draw->movement);
      hash = _exact_mix(hash, draw->bridge);
      hash = _exact_mix(hash, draw->active);
      hash = _exact_mix(hash, draw->angle);
      hash = _exact_mix(hash, draw->pieces);
      hash = _exact_mix(hash, draw->head_only);
      for(piece = 0; piece < EVENT_BRIDGE_PIECES; piece++)
        hash = _exact_mix(hash, g_EVENT_BRIDGE_DRAW_Y[i][piece]);
    }

  for(i = 0; i < EVENT_BRIDGE_OWNERS; i++)
    {
      bridge = &g_EVENT_BRIDGES[i];
      for(piece = 0; piece < EVENT_BRIDGE_PIECES; piece++)
        {
          hash = _exact_mix(hash, bridge->y[piece]);
          hash = _exact_mix(hash, bridge->limit[piece]);
        }

      hash = _exact_mix(hash, bridge->sprite);
      hash = _exact_mix(hash, bridge->last);
      hash = _exact_mix(hash, bridge->pressed);
      hash = _exact_mix(hash, bridge->height);
      hash = _exact_mix(hash, bridge->owner);
    }

  // Raw EVM3 byte27 and every signed PTHS sample stay in the corpus.
  for(i = 0; i < sTypeCount; i++)
    hash = _exact_mix(hash, sTypes[i].stateSeed);
  for(i = 0; i < sPathCount; i++)
    {
      hash = _exact_mix(hash, sPaths[i].count);
      for(byte = 0; byte < ((u32)sPaths[i].count * 2U); byte++)
        hash = _exact_mix(hash, sPaths[i].steps[byte]);
    }

  hash = _exact_mix(hash, g_EVENT_NATIVE_TICK);
  hash = _exact_mix(hash, g_EVENT_NATIVE_STEPS);
  hash = _exact_mix(hash, g_EVENT_NATIVE_HALF);
  hash = _exact_mix(hash, g_EVENT_NATIVE_ACTIVE_COUNT);
  hash = _exact_mix(hash, g_EVENT_SCAN_COLUMN);
  hash = _exact_mix(hash, g_EVENT_SCAN_ROW);
  hash = _exact_mix(hash, g_EVENT_CAMERA_X);
  hash = _exact_mix(hash, g_EVENT_CAMERA_Y);
  hash = _exact_mix(hash, g_EVENT_VGA_RING);
  hash = _exact_mix(hash, g_EVENT_PROJECTILE_TICK);
  hash = _exact_mix(hash, g_EVENT_CONTACT_START_TICK);
  hash = _exact_mix(hash, g_EVENT_CONTACT_LAST_TICK);
  hash = _exact_mix(hash, g_EVENT_CONTACT_ACTIVE);
  hash = _exact_mix(hash, g_EVENT_CONTACT_PLAYED);
  hash = _exact_mix(hash, g_EVENT_RIDER_INDEX);
  hash = _exact_mix(hash, g_EVENT_CARRY_DX);
  hash = _exact_mix(hash, g_EVENT_CARRY_DY);
  hash = _exact_mix(hash, g_EVENT_BRIDGE_SUPPORT);
  hash = _exact_mix(hash, EventNativeTick());
  hash = _exact_mix(hash, gLevel.waterY);
  hash = _exact_mix(hash, gLevel.water_base);
  hash = _exact_mix(hash, gLevel.waterTarget);
  hash = _exact_mix(hash, sCamX);
  hash = _exact_mix(hash, sCamY);
  hash = _exact_mix(hash, sCollected);
  hash = _exact_mix(hash, sDiamondTaken);
  hash = _exact_mix(hash, LevelNativeCompletionPhase());
  hash = _exact_mix(hash, g_COMPLETION_AGE);
  hash = _exact_mix(hash, g_COMPLETION_CADENCE);
  hash = _exact_mix(hash, g_COMPLETION_TIME);
  hash = _exact_mix(hash, g_COMPLETION_PERFECT);
  hash = _exact_mix(hash, g_COMPLETION_ENEMIES);
  hash = _exact_mix(hash, g_COMPLETION_ITEMS);
  hash = _exact_mix(hash, g_COMPLETION_ENEMY_PROGRESS);
  hash = _exact_mix(hash, g_COMPLETION_ITEM_PROGRESS);
  hash = _exact_mix(hash, g_COMPLETION_FADE);
  hash = _exact_mix(hash, g_COMPLETION_REASON);
  hash = _exact_mix(hash, g_COMPLETION_NEXT_LEVEL);
  hash = _exact_mix(hash, g_COMPLETION_NEXT_WORLD);
  hash = _exact_mix(hash, g_RESTORE_TICKS);
  hash = _exact_mix(hash, g_RESTORE_ACTIVE);
  hash = _exact_mix(hash, EventNativeKills());
  hash = _exact_mix(hash, EventNativeItems());
  hash = _exact_mix(hash, g_EXACT_QUERY_HASH);
  return hash;
}


static
u32
_exact_player_state(void)
{
  u32 hash = EventExact_HASH_INITIAL;
  int i;
  u16 animation;
  u8 frame;
  s32 x;
  s32 y;
  int valid;

  hash = _exact_mix(hash, sPlayer.x);
  hash = _exact_mix(hash, sPlayer.y);
  hash = _exact_mix(hash, sPlayer.dx);
  hash = _exact_mix(hash, sPlayer.dy);
  hash = _exact_mix(hash, sPlayer.facing);
  hash = _exact_mix(hash, sPlayer.onGround);
  hash = _exact_mix(hash, sPlayer.anim);
  hash = _exact_mix(hash, PlayerLives());
  hash = _exact_mix(hash, player_energy());
  hash = _exact_mix(hash, player_animation_slot());
  hash = _exact_mix(hash, player_animation_phase());
  hash = _exact_mix(hash, player_is_flying());
  hash = _exact_mix(hash, player_has_bird());
  hash = _exact_mix(hash, player_shield_hits());
  hash = _exact_mix(hash, player_fire_speed());
  hash = _exact_mix(hash, player_native_quarter_x());
  hash = _exact_mix(hash, player_native_mode());
  hash = _exact_mix(hash, player_is_restoring());
  valid = player_native_current_pose(&animation, &frame, &x, &y);
  hash = _exact_mix(hash, (u32)valid);
  if(valid)
    {
      hash = _exact_mix(hash, animation);
      hash = _exact_mix(hash, frame);
      hash = _exact_mix(hash, x);
      hash = _exact_mix(hash, y);
    }
  valid = player_native_draw_pose(&animation, &frame, &x, &y);
  hash = _exact_mix(hash, (u32)valid);
  if(valid)
    {
      hash = _exact_mix(hash, animation);
      hash = _exact_mix(hash, frame);
      hash = _exact_mix(hash, x);
      hash = _exact_mix(hash, y);
    }
  for(i = 0; i < 5; i++)
    hash = _exact_mix(hash, player_weapon_ammo(i));
  return hash;
}


static
void
_exact_checkpoint(int scenario_, int step_)
{
  const u8 *pixels;
  u32 hash = EventExact_HASH_INITIAL;
  int i;

  LevelDraw();
  pixels = (const u8 *)gGame.sc.sc_Bitmaps[gGame.sc.sc_curScreen]->bm_Buffer;
  for(i = 0; i < EventExact_PIXELS; i++)
    hash = _exact_mix(hash, pixels[i]);
  kprintf("EVENT EXACT case=%d step=%d count=%d\n", scenario_, step_, MAX_EVENT_CHILDREN);
  kprintf("EVENT EXACT event=%lu player=%lu pixels=%lu\n",
          (unsigned long)_exact_event_state(),
          (unsigned long)_exact_player_state(),
          (unsigned long)hash);
  _exact_require(_present_frame() >= 0, "presentation");
}


// Decode the retained original19 slots, without using either runtime accessor.
static
int
_exact_reference_frame(u16 animation_, u8 frame_, int raw_, EventFrameRef *out_)
{
  const u8 *record;
  const u8 *offset;
  u8 length;
  u16 sprite;

  if(animation_ == EventExact_ANIMATIONS)
    {
      if(raw_ && (frame_ != 0U))
        return 0;
      out_->sprite = 254U;
      out_->ox = 0;
      out_->oy = 0;
      return 1;
    }

  if((sAnimRaw == NULL) || (animation_ >= EventExact_ANIMATIONS))
    return 0;
  record = (sAnimRaw + (animation_ * EventExact_ANIMATION_BYTES));
  if(!raw_)
    {
      length = record[6];
      if(length == 0U)
        return 0;
      frame_ = (u8)(frame_ % length);
    }

  if(frame_ >= EventExact_RAW_FRAMES)
    return 0;
  sprite = record[7U + frame_];
  out_->ox = (s8)record[26U + frame_];
  out_->oy = (s8)record[45U + frame_];
  if(sprite > g_EVENT_SPRITE_LIMIT)
    sprite = 255U;
  else
    {
      offset = (sSpriteOffsets + (sprite * 4U));
      out_->ox = (s8)(out_->ox + (ReadU16(offset) / EVENT_QUARTER_PIXELS));
      out_->oy = (s8)(out_->oy + ReadU16(offset + 2));
    }

  out_->sprite = sprite;
  return 1;
}


static
int
_exact_reference_rect(u16 animation_, u8 frame_, int raw_, Rect *out_)
{
  EventFrameRef frame;
  IndexedCelMember member;
  IndexedCelStatus status;
  u8 width;

  if(!_exact_reference_frame(animation_, frame_, raw_, &frame))
    return 0;
  if(animation_ == EventExact_ANIMATIONS)
    {
      out_->rect_XLeft = 0;
      out_->rect_XRight = 8;
      out_->rect_YTop = 0;
      out_->rect_YBottom = 32;
      return 1;
    }

  // Normalized sprite255 is unavailable; raw access retains sentinel geometry.
  if(!raw_ && (frame.sprite == 255U))
    return 0;
  status = EventSpriteMember(frame.sprite, &member);
  width = (status == IndexedCelStatus_OK) ?
            (u8)(member.width / EVENT_QUARTER_PIXELS) : 0;
  out_->rect_XLeft = frame.ox;
  out_->rect_YTop = frame.oy;
  out_->rect_XRight = (frame.ox + width);
  out_->rect_YBottom = (frame.oy + g_EVENT_SPRITE_HEIGHTS[frame.sprite]);
  return 1;
}


static
void
_exact_animation_frame(u16 animation_, u8 frame_, int raw_)
{
  EventFrameRef actual;
  EventFrameRef expected;
  Rect actual_rect;
  Rect expected_rect;
  int available;
  int resolved;

  available = _exact_reference_frame(animation_, frame_, raw_, &expected);
  resolved = (raw_ ? EventRawAnimFrame(animation_, frame_, &actual) :
                    EventAnimFrame(animation_, frame_, &actual));
  _exact_require(resolved == available, "original raw/normal frame availability");
  if(available)
    _exact_require((actual.sprite == expected.sprite) &&
                   (actual.ox == expected.ox) && (actual.oy == expected.oy),
                   "original inclusive sprite limit and byte-wrapped loaded offsets");
  available = _exact_reference_rect(animation_, frame_, raw_, &expected_rect);
  resolved = (raw_ ? EventNativeRawFrameRect(animation_, frame_, &actual_rect) :
                    EventNativeFrameRect(animation_, frame_, &actual_rect));
  _exact_require(resolved == available, "original raw/normal geometry availability");
  if(available)
    _exact_require((actual_rect.rect_XLeft == expected_rect.rect_XLeft) &&
                   (actual_rect.rect_XRight == expected_rect.rect_XRight) &&
                   (actual_rect.rect_YTop == expected_rect.rect_YTop) &&
                   (actual_rect.rect_YBottom == expected_rect.rect_YBottom),
                   "loaded offsets appear once and raw SHGT excludes masked extra row");
}


static
void
_exact_animation_headers(void)
{
  const u8 *original;
  const u8 *record;
  u8 *serialized;
  u32 size;
  int animation;

  serialized = (u8 *)GameLoadFile(gLevel.eventAnimPath, &size, MEMTYPE_DRAM);
  _exact_require((size == EventExact_EAN_BYTES) && (memcmp(serialized, "EAN2", 4) == 0) &&
                 (ReadU16(serialized + 6) == EventExact_ANIMATIONS) &&
                 (ReadU16(serialized + 4) == g_EVENT_SPRITE_LIMIT),
                 "EAN2 retains original SPRITES comparison limit and128 records");
  for(animation = 0; animation < EventExact_ANIMATIONS; animation++)
    {
      original = (serialized + 8U + (animation * EventExact_ANIMATION_BYTES));
      record = (sAnimRaw + (animation * EventExact_ANIMATION_BYTES));
      _exact_require((EventAnimInfo((u16)animation) == record) &&
                     (record[5] == ((original[5] == 0U) ? 31U : original[5])) &&
                     (record[6] == ((original[6] > 19U) ? 19U : original[6])) &&
                     (record[2] == ((original[2] > 127U) ? 0U : original[2])),
                     "Original header5 zero becomes31, length caps19 and invalid link clears");
      _exact_require((memcmp(record, original, 2) == 0) &&
                     (memcmp(record + 3, original + 3, 2) == 0) &&
                     (memcmp(record + 7, original + 7, 57) == 0),
                     "all19 raw sprite/OX/OY slots remain original serialized bytes");
    }

  UnloadFile(serialized);
  _exact_require((EventAnimInfo(128) == NULL) && (EventAnimLength(128) == 1) &&
                 (EventAnimFirstSprite(128) == 254U),
                 "coded128 has no serialized header or invented field5");
}


static
void
_exact_animation_queries(int scenario_)
{
  const u8 *record;
  u16 first;
  int animation;
  int frame;

  _exact_animation_headers();
  for(animation = 0; animation < EventExact_ANIMATIONS; animation++)
    {
      record = (sAnimRaw + (animation * EventExact_ANIMATION_BYTES));
      first = ((record[7] > g_EVENT_SPRITE_LIMIT) ? 255U : record[7]);
      _exact_require(EventAnimFirstSprite((u16)animation) == first,
                     "raw first sprite survives zero declared length including0 and255");
      for(frame = 0; frame < EventExact_RAW_FRAMES; frame++)
        _exact_animation_frame((u16)animation, (u8)frame, 1);
      for(frame = 0; frame < 256; frame++)
        _exact_animation_frame((u16)animation, (u8)frame, 0);
    }

  _exact_animation_frame(128, 0, 1);
  for(frame = 0; frame < 256; frame++)
    _exact_animation_frame(128, (u8)frame, 0);
  kprintf("EVENT EXACT animation case=%d raw=%d normal=%d\n",
          scenario_,
          (EventExact_ANIMATIONS * EventExact_RAW_FRAMES),
          ((EventExact_ANIMATIONS + 1) * 256));
}


static
int
_exact_reference_contact(u16 animation_, u8 frame_, s32 x_, s32 y_)
{
  Rect hero;
  Rect target;
  const u8 *info;
  u16 hero_animation;
  u8 hero_frame;
  s32 hero_x;
  s32 hero_y;
  int link;

  if(!player_native_current_pose(&hero_animation, &hero_frame, &hero_x, &hero_y) ||
     !_exact_reference_rect(hero_animation, hero_frame, 0, &hero))
    return 0;
  for(link = 0; link <= 9; link++)
    {
      if(_exact_reference_rect(animation_, frame_, 0, &target) &&
         (((hero_x + hero.rect_XLeft) + 1) < (x_ + target.rect_XRight)) &&
         (((hero_x + hero.rect_XRight) - 1) > (x_ + target.rect_XLeft)) &&
         ((hero_y + hero.rect_YTop) < (y_ + target.rect_YBottom)) &&
         ((hero_y + hero.rect_YBottom) > (y_ + target.rect_YTop)))
        return 1;
      if(animation_ == 128U)
        break;
      if((sAnimRaw == NULL) || (animation_ >= EventExact_ANIMATIONS))
        break;
      info = (sAnimRaw + (animation_ * EventExact_ANIMATION_BYTES));
      if((info[2] == 0U) || (info[2] > 127U))
        break;
      animation_ = info[2];
      x_ = (s16)(x_ + (s8)info[3]);
      y_ = (s16)(y_ + (s8)info[4]);
    }

  return 0;
}


// A blank/invalid head still visits its linked artwork; only header2 ends it.
static
void
_exact_link_query(u16 animation_, u8 frame_, const Rect *hero_)
{
  const u8 *info;
  u16 linked = animation_;
  Rect target;
  s32 offset_x = 0;
  s32 offset_y = 0;
  s32 x;
  s32 y;
  int depth;

  for(depth = 0; depth <= 9; depth++)
    {
      if(_exact_reference_rect(linked, frame_, 0, &target))
        {
          x = (((hero_->rect_XLeft + 1) - target.rect_XLeft) - offset_x);
          y = ((hero_->rect_YTop - target.rect_YTop) - offset_y);
          _exact_require(EventNativePlayerContact(animation_, frame_, x, y) ==
                         _exact_reference_contact(animation_, frame_, x, y),
                         "sprite0 blank and255 absent heads do not terminate header2 links");
        }

      info = (sAnimRaw + (linked * EventExact_ANIMATION_BYTES));
      if((info[2] == 0U) || (info[2] > 127U))
        return;
      offset_x = (s16)(offset_x + (s8)info[3]);
      offset_y = (s16)(offset_y + (s8)info[4]);
      linked = info[2];
    }
}


static
void
_exact_link_queries(void)
{
  const u8 *record;
  EventFrameRef head;
  Rect hero;
  u16 hero_animation;
  u8 hero_frame;
  s32 hero_x;
  s32 hero_y;
  int animation;
  int frame;

  _exact_require(player_native_current_pose(&hero_animation, &hero_frame, &hero_x, &hero_y) &&
                 _exact_reference_rect(hero_animation, hero_frame, 0, &hero),
                 "linked contact corpus has actual primary player artwork");
  hero.rect_XLeft += hero_x;
  hero.rect_YTop += hero_y;
  for(animation = 0; animation < EventExact_ANIMATIONS; animation++)
    {
      record = (sAnimRaw + (animation * EventExact_ANIMATION_BYTES));
      if(record[2] == 0U)
        continue;
      for(frame = 0; frame < 256; frame++)
        {
          if(_exact_reference_frame((u16)animation, (u8)frame, 0, &head) &&
             ((head.sprite == 0U) || (head.sprite == 255U)))
            _exact_link_query((u16)animation, (u8)frame, &hero);
        }
    }
}


static
void
_exact_touch_intervals(void)
{
  NativeActor actor;
  s32 x;
  s32 y;
  int anchor;
  int dx;
  int dy;
  int slot;

  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    {
      if(EventReadNative((u32)slot, &actor))
        break;
    }

  _exact_require(slot < MAX_EVENT_CHILDREN, "native contact corpus has real admitted artwork");
  for(anchor = -4096; anchor <= 8192; anchor += 4096)
    {
      player_relocate(anchor, anchor);
      for(dx = -24; dx <= 24; dx++)
        {
          for(dy = -34; dy <= 34; dy++)
            {
              x = (((anchor - PLAYER_BODY_HALF_WIDTH) / 4) + dx);
              y = ((anchor - PLAYER_BODY_HEIGHT) + dy);
              _exact_require(EventNativePlayerContact(_native_animation(slot),
                                                      actor.record[7],
                                                      x,
                                                      y) ==
                             _exact_reference_contact(_native_animation(slot),
                                                      actor.record[7],
                                                      x,
                                                      y),
                             "native hero insets and linked-target exact touch inequalities");
            }
        }
    }
}


static
u32
_exact_authored_cell(u32 ordinal_)
{
  u32 cell;

  // ordinal_ is reduced modulo the complete count by the caller.
  for(cell = 0;; cell++)
    if(((gLevel.grid[(cell * 2U) + 1U] & 127U) != 0U) && (ordinal_-- == 0U))
      return cell;
}


static
void
_exact_camera_boundary(int step_)
{
  u32 cell = _exact_authored_cell((u32)step_ % g_EXACT_AUTHORED_COUNT);
  s32 x = ((cell % gLevel.lw) * TILE_SIZE);
  s32 y = ((cell / gLevel.lw) * TILE_SIZE);
  s32 bias = ((step_ % 3) - 1);

  sCamX = (x - (GAME_SCREEN_W / 2));
  sCamY = (y - (GAME_VIEW_H / 2));
  switch((step_ / 3) & 3)
    {
      case 0: sCamX = ((x + EVENT_CULL_MARGIN_PX) + bias); break;
      case 1: sCamX = (((x - GAME_SCREEN_W) - EVENT_CULL_MARGIN_PX) + bias); break;
      case 2: sCamY = ((y + EVENT_CULL_MARGIN_PX) + bias); break;
      default: sCamY = (((y - GAME_VIEW_H) - EVENT_CULL_MARGIN_PX) + bias); break;
    }
}


static
void
_exact_geometry_queries(int index_)
{
  NativeActor actor;
  Rect bounds;
  int edge;

  if(!EventReadNative((u32)index_, &actor) ||
     !EventNativeFrameRect(_native_animation(index_), actor.record[7], &bounds))
    return;
  for(edge = -1; edge <= 1; edge++)
    {
      g_EXACT_QUERY_HASH = _exact_mix(g_EXACT_QUERY_HASH,
                                     EventNativePlayerContact(_native_animation(index_),
                                                              actor.record[7],
                                                              (actor.x + bounds.rect_XRight + edge),
                                                              (actor.y + bounds.rect_YTop)));
    }
}


static
void
_exact_step(s32 x_, s32 y_, u32 buttons_)
{
  player_relocate(x_, y_);
  PlayerUpdate(&sPlayer, &gLevel, buttons_);
  LevelAdvanceWater();
  EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  BulletsUpdate();
  if(EventNativeSteps() != 0U)
    LevelEndNativeTick();
}


static
void
_exact_collect_authored(void)
{
  u32 cell;
  u32 type;

  g_EXACT_AUTHORED_COUNT = 0;
  _exact_require((EXACT_SLOT_COUNT == MAX_EVENT_CHILDREN) &&
                 ((sizeof(g_EVENT_ACTORS) / sizeof(g_EVENT_ACTORS[0])) == MAX_EVENT_CHILDREN),
                 "original48 physical actor records and corresponding template IDs");
  _exact_require(((u32)gLevel.lw * gLevel.lh * 2U) == 32768U,
                 "complete original JLV authored grid extent");
  _exact_require((sizeof(g_EVENT_CELL_ACTIVE) == 2048U) &&
                 (sizeof(g_EVENT_BLOCK_OWNERS) == 16U),
                 "original2048 activation bytes and separate16 block owners");
  for(cell = 0; cell < ((u32)gLevel.lw * gLevel.lh); cell++)
    {
      type = (gLevel.grid[(cell * 2U) + 1U] & 127U);
      if(type == 0U)
        continue;
      g_EXACT_AUTHORED_COUNT++;
    }

  _exact_require(g_EXACT_AUTHORED_COUNT > MAX_EVENT_CHILDREN,
                 "authored population is retained independently of live48");
}


static
void
_exact_camera_to(s32 x_, s32 y_)
{
  s32 delta;
  s32 saved_x = sCamX;
  s32 saved_y = sCamY;
  s32 travel_x;
  s32 travel_y;
  u32 steps = 0;

  // Use the owner's bounds without teleporting the actual traversal camera.
  sCamX = x_;
  sCamY = y_;
  LevelClampCamera();
  x_ = sCamX;
  y_ = sCamY;
  sCamX = saved_x;
  sCamY = saved_y;
  if(g_EXACT_TRAVEL_COUNT++ == 0U)
    {
      kprintf("EVENT EXACT travel from=%ld,%ld\n", (long)sCamX, (long)sCamY);
      kprintf("EVENT EXACT travel to=%ld,%ld\n", (long)x_, (long)y_);
    }
  while((sCamX != x_) || (sCamY != y_))
    {
      if(sCamY != y_)
        {
          delta = (y_ - sCamY);
          if(delta > TILE_SIZE)
            delta = TILE_SIZE;
          if(delta < -TILE_SIZE)
            delta = -TILE_SIZE;
          sCamY += delta;
        }
      else
        {
          delta = (x_ - sCamX);
          if(delta > TILE_SIZE)
            delta = TILE_SIZE;
          if(delta < -TILE_SIZE)
            delta = -TILE_SIZE;
          sCamX += delta;
        }

      steps++;
      if(steps > 4096U)
        kprintf("EVENT EXACT travel stuck=%ld,%ld\n", (long)sCamX, (long)sCamY);
      _exact_require(steps <= 4096U, "camera travel converges within bounded grid");
      // EventUpdate also advances player-follow camera. Keep this controlled
      // cull sweep on its requested path across both complete native ticks.
      travel_x = sCamX;
      travel_y = sCamY;
      EventUpdate(-GAME_SCREEN_W, -GAME_SCREEN_H);
      sCamX = travel_x;
      sCamY = travel_y;
      BulletsUpdate();
      if(EventNativeSteps() != 0U)
        LevelEndNativeTick();
      EventUpdate(-GAME_SCREEN_W, -GAME_SCREEN_H);
      sCamX = travel_x;
      sCamY = travel_y;
      BulletsUpdate();
      if(EventNativeSteps() != 0U)
        LevelEndNativeTick();
    }
  if(g_EXACT_TRAVEL_COUNT == 1U)
    kprintf("EVENT EXACT travel steps=%u\n", steps);
}


static
void
_exact_projectile_rect(ProjectileRect *out_, s32 x_, s32 y_)
{
  const u8 *p = (gLevel.grid + ((u32)gLevel.lw * gLevel.lh * 2U));
  const u8 *end = (gLevel.blob + gLevel.blobSize);
  IndexedCelMember member;
  u32 mask_bytes;
  u16 sprite;
  u16 source_slots;

  mask_bytes = (((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]);
  p += (4U + mask_bytes);
  source_slots = _level_u16(p + 4);
  p += (6U + ((u32)source_slots * 2U) + 2U);
  p = _level_player_frames(p, end, source_slots);
  p = _level_event_tail(p, end);
  _exact_require((p != NULL) && ((u32)(end - p) >= (16U + 6U + 20U)),
                 "actual BULT follows full EVM3 and signed PTHS records");
  p += 16;
  _exact_require((memcmp(p, "BULT", 4) == 0) && (_level_u16(p + 4) == 32),
                 "original scene BULT records resolve");
  sprite = p[7];
  _exact_require(EventSpriteMember(sprite, &member) == IndexedCelStatus_OK,
                 "actual forward blaster sprite is resident");
  out_->x = x_;
  out_->y = y_;
  out_->width = (u16)(member.width / EVENT_QUARTER_PIXELS);
  out_->height = g_EVENT_SPRITE_HEIGHTS[sprite];
  out_->sprite = sprite;
  out_->impact_width = (EventSpriteMember(0, &member) == IndexedCelStatus_OK) ?
                        (u16)(member.width / EVENT_QUARTER_PIXELS) : 0U;
  out_->dx = 0;
}




static
void
_exact_scene(int level_, int difficulty_, int scenario_)
{
  s32 x;
  s32 y;
  int i;
  int edge;
  static const s32 X_BOUNDARY[EventExact_BOUNDARY_COUNT] =
    {
      -22, -21, 21, 22, 0, 0, 0, 0
    };
  static const s32 Y_BOUNDARY[EventExact_BOUNDARY_COUNT] =
    {
      -1, -1, -1, -1, -32, -31, 32, 33
    };
  int step;
  ProjectileHit hit;
  ProjectileRect projectile;
  u32 cell;
  int slot;

  MenuRestoreSelection(0, difficulty_);
  player_begin_run();
  LevelResetRunScore();
  _exact_require(LevelEnter(level_) >= 0, "real scene entry");
  _exact_collect_authored();
  _exact_animation_queries(scenario_);
  _exact_touch_intervals();
  _exact_link_queries();
  for(step = 0; step < EventExact_CLOCK_STEPS; step++)
    {
      player_set_invincible(60000);
      // Cross all four exact camera cull edges, and the 3200ms firing period.
      _exact_camera_boundary(step);
      _exact_step((3552 + ((step & 1) ? 1 : -1)), 1984,
                  ((step & 7) < 4) ? (ControlLeft | ControlC) : ControlRight);
      if((step % 31) == 0)
        _exact_checkpoint(scenario_, step);
    }

  // Enumerate every actual authored cell, not just current live copies.
  // Incremental camera travel exercises retirement and re-admission in order.
  player_add_bird();
  cell = 0;
  for(i = 0; i < (int)g_EXACT_AUTHORED_COUNT; i++)
    {
      while((gLevel.grid[(cell * 2U) + 1U] & 127U) == 0U)
        cell++;
      x = (((cell % gLevel.lw) * TILE_SIZE) + (TILE_SIZE / 2));
      y = (((cell / gLevel.lw) + 1U) * TILE_SIZE);
      _exact_camera_to((x - (GAME_SCREEN_W / 2)), (y - (GAME_VIEW_H / 2)));
      for(edge = 0; edge < EventExact_BOUNDARY_COUNT; edge++)
        {
          player_set_invincible(60000);
          _exact_step((x + X_BOUNDARY[edge]), (y + Y_BOUNDARY[edge]), 0);
          g_EXACT_QUERY_HASH = _exact_mix(g_EXACT_QUERY_HASH, EventBirdTarget());
          _exact_projectile_rect(&projectile,
                                 (((x + X_BOUNDARY[edge]) - PLAYER_BODY_HALF_WIDTH) / 4),
                                 ((y + Y_BOUNDARY[edge]) - PLAYER_BODY_HEIGHT));
          memset(&hit, 0, sizeof(hit));
          hit.sound_x = (x + X_BOUNDARY[edge]);
          g_EXACT_QUERY_HASH = _exact_mix(g_EXACT_QUERY_HASH,
                                         EventProjectileHit(&projectile, 1, &hit));
          for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
            _exact_geometry_queries(slot);
        }

      if((i % 32) == 0)
        _exact_checkpoint(scenario_, (EventExact_CLOCK_STEPS + i));
      cell++;
    }

  _exact_checkpoint(scenario_, -1);
  LevelExit();
}


int
main(int argc_, char **argv_)
{
  (void)argc_;
  (void)argv_;
  memset(&gGame, 0, sizeof(gGame));
  _exact_require(InitControlPad(1) >= 0, "controller init");
  _exact_require(_create_game_display() >= 0, "display init");
  gGame.sc.sc_curScreen = 1;
  sVblIOReq = CreateVBLIOReq();
  _exact_require(sVblIOReq >= 0, "VBL init");
  _init_sim_time();
  GameReserveScreen();
  LevelReserveAssets();
  EventReserveSprites();
  FontInit();
  _exact_require(SfxInit() >= 0, "SFX init");
  _exact_require(MusicInit() >= 0, "music init");
  SaveLoad();
  gGame.state = GS_LEVEL;
  _exact_scene(0, 1, 0);
  _exact_scene(19, 2, 1);
  _exact_scene(19, 3, 2);
  kprintf("EVENT EXACT PASS\n");
  for(;;)
    WaitVBL(sVblIOReq, 60);
}
