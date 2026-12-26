// Real-asset event diagnostics share the production native48 owner.
// The boss fixture includes boss.c; the driver includes pickup.c beforehand.

#if defined(JAZZ_SMOKE_EVENTS)

#if defined(JAZZ_SMOKE_BOSS_FIXTURE)

// FILE0001.EXE SHA256928d2623282f7ddecb61946600dcdcc9e128beecb734233e8d38940992298078.
// Oracle:8:4402..476e precedes46 at8:17db;47/51 share8:1bc2..1f2c.
// TU contract: event_pipeline_smoke.inc selects these checkpoints after
// boss.c in the private boss TU; omit the ordinary boss.o. Its normal
// event driver branch follows _require/_present, level.c and pickup.c.
// Call _check_final_child() before any other Shell48 scene.
// Link real pickup/native_actor/bullets/audio/render owners.
// regenerate guardians.bin with tools/jz_convert.py --guardians before staging.
// Run _check_final_child before any Shell48 scene in that process: its last
// published native target deliberately survives scene shutdown, just as DOS.
// Authored oracle data are retained; explicit quota/time boundary inputs are isolated.

#include "boss.h"
#include "bullets.h"
#include "level.h"
#include "pickup.h"
#include "player.h"

typedef struct FinalChildCheckpoint
{
  s32 x;
  s32 y;
  s32 left;
  s32 top;
  s32 width;
  s32 height;
  s32 home_x;
  s32 home_y;
  s32 target_x;
  s32 target_y;
  s32 target_facing;
  u32 tick;
  u32 phase;
  u32 counter;
  u32 animation;
  u32 frame;
  u32 strength;
  u32 hits;
  u32 modifier;
  u32 active;
  u32 started;
  u32 movement;
  u32 type;
  u32 effects;
  u32 pool_count;
  u32 spent;
  u32 paint_count;
  u32 paint_sprite;
  s32 paint_x;
  s32 paint_y;
  s32 facing;
} FinalChildCheckpoint;

typedef struct FinalFragmentCheckpoint
{
  s32 x;
  s32 y;
  s32 dx;
  s32 dy;
  u32 sprite;
  u32 frame;
  u32 mode;
  u32 active;
  u32 raw_sprite;
} FinalFragmentCheckpoint;

int final_child_checkpoint(u32 slot_, FinalChildCheckpoint *out_);
int final_child_fragment_checkpoint(u32 slot_, FinalFragmentCheckpoint *out_);
int final_child_zero_piece_occupancy(void);
int final_child_find(void);
int final_child_point_hit(u32 slot_);

// boss.c is already included by the single private boss translation unit.

int
final_child_checkpoint(u32 slot_, FinalChildCheckpoint *out_)
{
  const Guardian *actor;
  u32 i;

  if((slot_ >= MAX_EVENT_CHILDREN) || (out_ == NULL))
    return 0;
  actor = &g_GUARDIANS[slot_];
  if(actor->_definition == NULL)
    return 0;
  memset(out_, 0, sizeof(*out_));
  out_->x = actor->_x;
  out_->y = actor->_y;
  out_->left = actor->_left;
  out_->top = actor->_top;
  out_->width = actor->_width;
  out_->height = actor->_height;
  out_->home_x = actor->_home_x;
  out_->home_y = actor->_home_y;
  out_->target_x = g_SHELL_TARGET_X;
  out_->target_y = g_SHELL_TARGET_Y;
  out_->target_facing = g_SHELL_TARGET_FACING;
  out_->tick = g_TICK;
  out_->phase = actor->_phase;
  out_->counter = actor->_counter;
  out_->animation = actor->_animation;
  out_->frame = actor->_frame;
  out_->strength = actor->_strength;
  out_->hits = actor->_hits;
  out_->modifier = actor->_alternate;
  out_->active = actor->_active;
  out_->started = actor->_bound;
  out_->movement = actor->_definition[0];
  out_->type = actor->_definition[22];
  out_->spent = actor->_spent;
  out_->facing = actor->_facing;
  out_->paint_count = g_NATIVE_RANGES[slot_].count;
  if(out_->paint_count != 0U)
    {
      out_->paint_sprite = g_NATIVE_DRAW[g_NATIVE_RANGES[slot_].first].sprite;
      out_->paint_x = g_NATIVE_DRAW[g_NATIVE_RANGES[slot_].first].x;
      out_->paint_y = g_NATIVE_DRAW[g_NATIVE_RANGES[slot_].first].y;
    }

  for(i = 0; i < MAX_EVENT_CHILDREN; i++)
    if(g_GUARDIANS[i]._bound)
      out_->pool_count++;
  for(i = 0; i < 24U; i++)
    {
      if(g_EFFECTS[i]._active)
        out_->effects++;
    }

  return 1;
}


// Root retains the decoded constructor ID separately when Source occupancy clears.
int
final_child_fragment_checkpoint(u32 slot_, FinalFragmentCheckpoint *out_)
{
  const GuardianEffect *fragment;

  if((slot_ >= 8U) || (out_ == NULL))
    return 0;
  fragment = &g_EFFECTS[(16U + slot_)];
  out_->x = fragment->_x;
  out_->y = fragment->_y;
  out_->dx = fragment->_dx;
  out_->dy = fragment->_dy;
  out_->sprite = fragment->_animation;
  out_->frame = fragment->_frame;
  out_->mode = fragment->_mode;
  out_->active = fragment->_active;
  out_->raw_sprite = fragment->_sprite;
  return 1;
}


// Isolated constructor inputs; the caller reloads the scene before natural cases.
int
final_child_zero_piece_occupancy(void)
{
  const GuardianEffect *first = &g_EFFECTS[16];

  if(first->_active || g_EFFECTS[17]._active)
    return 0;
  _effect(256U, 120, 200, 4, -2, 1, 1);
  if(first->_active || !first->_sprite || (first->_animation != 0U) ||
     (first->_x != 120) || (first->_y != 200))
    return 0;
  _effect(511U, 124, 201, 0, -1, 1, 1);
  return (first->_active && first->_sprite && (first->_animation == 255U) &&
          (first->_x == 124) && (first->_y == 201) && !g_EFFECTS[17]._active);
}


int
final_child_find(void)
{
  u32 slot;

  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    {
      if(BossTemplateActive(slot) && (g_GUARDIANS[slot]._definition != NULL) &&
         (g_GUARDIANS[slot]._definition[0] == 47))
        return (int)slot;
    }

  return -1;
}


int
final_child_point_hit(u32 slot_)
{
  const Guardian *child;
  IndexedCelMember cleared;
  ProjectileRect rectangle;
  ProjectileHit hit;

  if(!BossTemplateActive(slot_))
    return 0;
  child = &g_GUARDIANS[slot_];
  rectangle.x = (child->_left / 4);
  rectangle.y = child->_top;
  rectangle.width = 1;
  rectangle.height = 1;
  rectangle.sprite = 254;
  rectangle.impact_width = (EventSpriteMember(0, &cleared) == IndexedCelStatus_OK) ?
                           (u16)(cleared.width / 4) : 0U;
  rectangle.dx = 0;
  hit.sound_x = child->_left;
  return EventProjectileHit(&rectangle, 1, &hit) && (hit.movement == 47U);
}

int
event_fixture_effect_count(void)
{
  u32 i;
  int count = 0;

  for(i = 0; i < 24U; i++)
    count += (int)(g_EFFECTS[i]._active != 0);
  return count;
}




#else


// FILE0001.EXE SHA256928d2623282f7ddecb61946600dcdcc9e128beecb734233e8d38940992298078.
// Oracle:8:4402..476e precedes46 at8:17db;47/51 share8:1bc2..1f2c.
// TU contract: event_pipeline_smoke.inc selects these checkpoints after
// boss.c in the private boss TU; omit the ordinary boss.o. Its normal
// event driver branch follows _require/_present, level.c and pickup.c.
// Call _check_final_child() before any other Shell48 scene.
// Link real pickup/native_actor/bullets/audio/render owners.
// regenerate guardians.bin with tools/jz_convert.py --guardians before staging.
// Run _check_final_child before any Shell48 scene in that process: its last
// published native target deliberately survives scene shutdown, just as DOS.
// Authored oracle data are retained; explicit quota/time boundary inputs are isolated.

#include "../../src/boss.h"
#include "../../src/bullets.h"
#include "../../src/level.h"
#include "../../src/pickup.h"
#include "../../src/player.h"

typedef struct FinalChildCheckpoint
{
  s32 x;
  s32 y;
  s32 left;
  s32 top;
  s32 width;
  s32 height;
  s32 home_x;
  s32 home_y;
  s32 target_x;
  s32 target_y;
  s32 target_facing;
  u32 tick;
  u32 phase;
  u32 counter;
  u32 animation;
  u32 frame;
  u32 strength;
  u32 hits;
  u32 modifier;
  u32 active;
  u32 started;
  u32 movement;
  u32 type;
  u32 effects;
  u32 pool_count;
  u32 spent;
  u32 paint_count;
  u32 paint_sprite;
  s32 paint_x;
  s32 paint_y;
  s32 facing;
} FinalChildCheckpoint;

typedef struct FinalFragmentCheckpoint
{
  s32 x;
  s32 y;
  s32 dx;
  s32 dy;
  u32 sprite;
  u32 frame;
  u32 mode;
  u32 active;
  u32 raw_sprite;
} FinalFragmentCheckpoint;

int final_child_checkpoint(u32 slot_, FinalChildCheckpoint *out_);
int final_child_fragment_checkpoint(u32 slot_, FinalFragmentCheckpoint *out_);
int final_child_zero_piece_occupancy(void);
int final_child_find(void);
int final_child_point_hit(u32 slot_);
int event_fixture_effect_count(void);


enum
  {
    FinalChild_LEVEL = 50,
    FinalChild_TYPE = 12,
    FinalChild_MAX_STEPS = 2400,
    FinalChild_FIRST_SHOT_TICK = 107,
    FinalChild_WALK_TICKS = 24,
    FinalChild_SCORE = 100,
    FinalChild_ANIMATIONS = 128,
    FinalChild_ANIMATION_BYTES = 64,
    FinalChild_LOADED_ANIMATION_BYTES = ((FinalChild_ANIMATIONS + 1) *
                                         FinalChild_ANIMATION_BYTES),
    FinalChild_BYTE_PHASES = 256,
    FinalChild_FRAGMENT_SLOTS = 8
  };

// Full ticks retain the actor -> shared-projectile -> effect ordering.
static
void
_event_smoke_update(s32 player_x_, s32 player_y_)
{
  EventUpdate(player_x_, player_y_);
  (void)BulletsUpdate();
  LevelEndNativeTick();
}


// Start completes one production world/paint before the shell commits pause.
static
void
_event_smoke_pause(void)
{
  u32 tick = EventNativeTick();

  _require((gGame.state == GS_LEVEL) && !GameIsPaused(),
           "event pause begins in running WORLD");
  gGame.padButtons = ControlStart;
  gGame.padPressed = ControlStart;
  _advance_game();
  _require(GameIsPaused() && !GameNativePausePending() &&
           (EventNativeSteps() == 1U) &&
           (EventNativeTick() == (u16)(tick + 1U)),
           "real Start completes exactly one WORLD frame before pausing");
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  _present();
}


static
void
_event_smoke_resume(void)
{
  u32 tick = EventNativeTick();

  _require(GameIsPaused(), "event resume begins in real shell pause");
  gGame.padButtons = ControlStart;
  gGame.padPressed = ControlStart;
  _advance_game();
  _require(!GameIsPaused() && (EventNativeTick() == tick),
           "real Start resumes without admitting a WORLD frame");
  gGame.padButtons = 0;
  gGame.padPressed = 0;
}


static
u16
_event_smoke_impact_width(void)
{
  IndexedCelMember cleared;

  if(EventSpriteMember(0, &cleared) != IndexedCelStatus_OK)
    return 0U;
  return (u16)(cleared.width / EVENT_QUARTER_PIXELS);
}

static int g_FINAL_PARENT_SLOT = -1;


// Decode the physical loaded AINF byte independently of the runtime accessor.
// Zeroing the other58 tail bytes is the declared safety policy, not a DOS heap claim.
static
u8
_final_child_loaded_byte(u32 offset_)
{
  const u8 *record;
  const u8 *origin;
  u32 field = (offset_ % FinalChild_ANIMATION_BYTES);
  u32 sprite;
  u32 frame;
  u32 value;

  _require(offset_ < FinalChild_LOADED_ANIMATION_BYTES, "finite AINF reference extent");
  if(offset_ >= (FinalChild_ANIMATIONS * FinalChild_ANIMATION_BYTES))
    {
      if((field == 7U) || (field == 9U))
        return 254U;
      return (field == 6U) ? 1U : 0U;
    }

  record = (sAnimRaw + (offset_ - field));
  value = record[field];
  if((field >= 7U) && (field < 26U))
    return (value > g_EVENT_SPRITE_LIMIT) ? 255U : (u8)value;
  if(field < 26U)
    return (u8)value;
  frame = (field < 45U) ? (field - 26U) : (field - 45U);
  sprite = record[(7U + frame)];
  if(sprite <= g_EVENT_SPRITE_LIMIT)
    {
      origin = (sSpriteOffsets + (sprite * 4U));
      value += (field < 45U) ? (ReadU16(origin) / EVENT_QUARTER_PIXELS) :
                              ReadU16(origin + 2);
    }

  return (u8)value;
}


static
void
_final_child_raw_rect(u32 animation_, u32 frame_)
{
  u32 base = (animation_ * FinalChild_ANIMATION_BYTES);
  IndexedCelMember member;
  Rect bounds;
  u32 width = 0;
  u32 height;
  u8 sprite;
  s8 x;
  s8 y;
  int available = EventNativeRawFrameRect((u16)animation_, (u8)frame_, &bounds);

  if(((base + 45U) + frame_) >= FinalChild_LOADED_ANIMATION_BYTES)
    {
      _require(!available, "raw AINF triple stops at the complete allocation boundary");
      return;
    }

  sprite = _final_child_loaded_byte(((base + 7U) + frame_));
  x = (s8)_final_child_loaded_byte(((base + 26U) + frame_));
  y = (s8)_final_child_loaded_byte(((base + 45U) + frame_));
  if(sprite == 254U)
    width = 8U;
  else if(EventSpriteMember(sprite, &member) == IndexedCelStatus_OK)
    width = (u8)(member.width / EVENT_QUARTER_PIXELS);
  height = (sprite == 254U) ? 32U : g_EVENT_SPRITE_HEIGHTS[sprite];
  _require(available && (bounds.rect_XLeft == x) && (bounds.rect_YTop == y) &&
           ((bounds.rect_XRight - bounds.rect_XLeft) == (s32)width) &&
           ((bounds.rect_YBottom - bounds.rect_YTop) == (s32)height),
           "every byte phase reads its physical normalized AINF fields including aliases");
}


static
void
_final_child_record_reads(void)
{
  u32 offset;
  u32 animation;
  u32 frame;
  u8 value;

  for(offset = 0; offset < FinalChild_LOADED_ANIMATION_BYTES; offset++)
    _require(_native_animation_byte(offset, &value) &&
             (value == _final_child_loaded_byte(offset)),
             "entire loaded AINF image and all64 safety-tail bytes retain source writes");
  for(animation = 0; animation <= FinalChild_ANIMATIONS; animation++)
    {
      for(frame = 0; frame < FinalChild_BYTE_PHASES; frame++)
        _final_child_raw_rect(animation, frame);
    }

  _require(!_native_animation_byte(FinalChild_LOADED_ANIMATION_BYTES, &value),
           "first byte beyond complete AINF allocation remains unreadable");
  kprintf("SMOKE final child47 AINF raw=%u tail=64 PASS\n",
          ((FinalChild_ANIMATIONS + 1U) * FinalChild_BYTE_PHASES));
}


static
void
_final_child_fragment_snapshot(FinalFragmentCheckpoint *out_)
{
  u32 slot;

  for(slot = 0; slot < FinalChild_FRAGMENT_SLOTS; slot++)
    _require(final_child_fragment_checkpoint(slot, &out_[slot]),
             "all eight physical moving-piece records remain inspectable after retirement");
}


static
void
_final_child_fragments_unchanged(const FinalFragmentCheckpoint *before_)
{
  FinalFragmentCheckpoint after;
  u32 slot;

  for(slot = 0; slot < FinalChild_FRAGMENT_SLOTS; slot++)
    _require(final_child_fragment_checkpoint(slot, &after) &&
             (memcmp(&before_[slot], &after, sizeof(after)) == 0),
             "native step without moving-piece emission preserves every physical record");
}


static
void
_final_child_open(void)
{
  int slot;

  _require(LevelEnter(FinalChild_LEVEL) >= 0, "real final46 scene load");
  sCamX = 512;
  sCamY = 256;
  BossSetCamera(sCamX, sCamY);
  EventAdmitNativeWindow();
  g_FINAL_PARENT_SLOT = -1;
  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    if((g_EVENT_CHILD_OWNER[slot] == 6) &&
       (g_EVENT_NATIVE_CELL[slot] == ((12U * gLevel.lw) + 26U)))
      g_FINAL_PARENT_SLOT = slot;
  _require(g_FINAL_PARENT_SLOT >= 0, "actual final46 placed cell owns its real native48 slot");
}


static
void
_final_child_step(void)
{
  FinalChildCheckpoint parent;

  _event_smoke_update(-10000, -10000);
  _require(final_child_checkpoint((u32)g_FINAL_PARENT_SLOT, &parent), "real final46 checkpoint");
  if(parent.started)
    {
      // Controlled camera relocation only: retain the real native lifetime
      // policy while the zero target's orbit crosses the top-left world edge.
      sCamX = 0;
      sCamY = 0;
      BossSetCamera(sCamX, sCamY);
    }
}


static
int
_final_child_first(void)
{
  FinalChildCheckpoint parent;
  FinalChildCheckpoint child;
  const u8 *muzzle;
  int slot = -1;
  int step;

  _require(final_child_checkpoint((u32)g_FINAL_PARENT_SLOT, &parent) && (parent.movement == 46U) &&
           (parent.home_x == 832) && (parent.home_y == 384),
           "actual cell26,12 maps to native quarter208, not104");
  for(step = 0; step < FinalChild_MAX_STEPS; step++)
    {
      _final_child_step();
      slot = final_child_find();
      if(slot >= 0)
        break;
    }

  _require(slot >= 0, "actual raw4 BULT4 admits movement47 child12");
  _require(final_child_checkpoint((u32)g_FINAL_PARENT_SLOT, &parent) &&
           (parent.tick == FinalChild_FIRST_SHOT_TICK) &&
           (parent.phase == 0U) && (parent.x == 516),
           "native107 penultimate-frame emission precedes final46 phase0 movement");
  _require(final_child_checkpoint((u32)slot, &child) &&
           (child.movement == 47U) && (child.type == 12U) &&
           (child.strength == 4U) && (child.hits == 0U),
           "raw4 copies actual child health without guardian/turbo bonus");
  muzzle = EventAnimInfo(5U);
  _require((muzzle != NULL) &&
           (child.home_x == (parent.x + ((s32)(s8)muzzle[0] * 4))) &&
           (child.home_y == (parent.y + (s8)muzzle[1])),
           "real EAN5 muzzle feeds native child constructor origins");
  _require((child.target_x == 0) && (child.target_y == 0) &&
           (child.target_facing == 0), "final46 never publishes a Shell48 target");
  LevelDraw();
  _present();
  kprintf("SMOKE final raw4 native=%u parent-phase=%u x=%d\n",
          parent.tick,
          parent.phase,
          parent.x);
  kprintf("SMOKE final raw4 child=%d raw=%d,%d PASS\n",
          slot,
          child.home_x,
          child.home_y);
  return slot;
}


static
void
_final_child_kill(int slot_)
{
  int score = EventScore();
  int wound;

  for(wound = 0; wound < 4; wound++)
    _require(final_child_point_hit((u32)slot_), "actual47 four production point wounds");
  _require(!BossTemplateActive((u32)slot_) && (g_EVENT_CHILD_OWNER[slot_] == 0U) &&
           (EventScore() == (score + FinalChild_SCORE)) &&
           (LevelNativeCompletionPhase() == 0),
           "modifier0 child kill scores once, releases slot, never ends guardian scene");
  _require(bullets_target_death_animation(47U) == 0U,
           "actual BULT15 has no death animation; do not fabricate a kill flash");
  _require(!final_child_point_hit((u32)slot_) &&
           (EventScore() == (score + FinalChild_SCORE)), "retired child cannot rescore");
}


// DOS 8:5a98: one native unit a tick along the floor, retired at a wall.
static
void
_final_child_walk(int slot_)
{
  FinalChildCheckpoint before;
  FinalChildCheckpoint after;
  int score = EventScore();
  int step;

  _require(final_child_checkpoint((u32)slot_, &before) && before.active &&
           (before.facing < 0), "thrown piece starts toward the guardian's facing");
  for(step = 0; step < FinalChild_MAX_STEPS; step++)
    {
      _final_child_step();
      _require(final_child_checkpoint((u32)slot_, &after), "thrown piece checkpoint");
      if(!after.active)
        break;
      _require((after.x == (before.x - EVENT_QUARTER_PIXELS)) &&
               ((after.y == before.y) || (after.y == (before.y + 4))) &&
               (after.modifier == 0U) && (after.phase == 0U),
               "thrown piece walks one native unit and never cracks or orbits");
      before = after;
    }

  _require((step >= FinalChild_WALK_TICKS) && (step < FinalChild_MAX_STEPS) &&
           (g_EVENT_CHILD_OWNER[slot_] == 0U) && (EventScore() == score),
           "thrown piece retires and frees its slot without a score");
  kprintf("SMOKE final child47 walk ticks=%d x=%d y=%d PASS\n", step, before.x, before.y);
}


static
void
_final_child_blast(void)
{
  FinalChildCheckpoint child;
  int score = EventScore();
  int slot;

  _require(EventSpawnTemplate(12U, 100, 300, -1) != 0, "actual47 TNT subject admission");
  _final_child_step();
  _final_child_step();
  slot = final_child_find();
  _require((slot >= 0) && final_child_checkpoint((u32)slot, &child) &&
           (child.modifier == 0U), "actual47 falling TNT subject");
  _require((EventDetonate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y)) > 0) &&
           (EventDetonate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y)) > 0),
           "each TNT call subtracts up to two native HP in one actor iteration");
  _require(!BossTemplateActive((u32)slot) && (g_EVENT_CHILD_OWNER[slot] == 0U) &&
           (EventScore() == (score + FinalChild_SCORE)), "TNT child score and retirement");
  _require(final_child_checkpoint((u32)slot, &child) &&
           (EventMiscAnim(2) == 9U) && (child.effects > 0U),
           "TNT uses actual misc9 effect, not zero BULT15 projectile finish");
}


// Original5:38fc..3991 reads the facing AINF sprite before clearing frame/animation.
// Observe the actual constructor before9:0521..0551/0752..0782 moves and culls it.
static
void
_final_child_contact_piece(const FinalChildCheckpoint    *child_,
                          const FinalFragmentCheckpoint *before_,
                          s32                            camera_y_,
                          int                            settled_)
{
  FinalFragmentCheckpoint after;
  u32 animation = (sTypes[FinalChild_TYPE].animL & 127U);
  u32 sprite = _final_child_loaded_byte(((animation * FinalChild_ANIMATION_BYTES) + 7U +
                                         child_->frame));
  s32 dx = (-child_->facing * EVENT_QUARTER_PIXELS);
  s32 x = (child_->x + (settled_ ? dx : 0));
  s32 y = (child_->y - (settled_ ? 1 : 0));
  u32 slot;

  _require((child_->phase == 0U) &&
           (child_->facing == -1) && (child_->animation == animation) && (sprite != 0U),
           "falling shield victim retains its left-facing contact animation at lethal contact");
  for(slot = 0; slot < FinalChild_FRAGMENT_SLOTS; slot++)
    {
      _require(!before_[slot].active && final_child_fragment_checkpoint(slot, &after),
               "shield contact begins with eight vacant physical moving-piece slots");
      if(slot != 0U)
        {
          _require(memcmp(&before_[slot], &after, sizeof(after)) == 0,
                   "one lethal shield contact writes only the earliest free moving-piece record");
          continue;
        }

      _require(after.raw_sprite && (after.sprite == sprite) &&
               (after.mode == 1U) && (after.frame == 0U) &&
               (memcmp(&before_[slot], &after, sizeof(after)) != 0),
               "shield lethal constructor emits the exact Original raw facing sprite before retirement");
      _require((after.x == x) && (after.y == y) && (after.dx == dx) &&
               (after.dy == (settled_ ? 0 : -1)),
               "shield piece uses post-actor coordinates, opposite facing, then one motion/gravity step");
      _require(after.active == (u32)(!settled_ || (y <= (camera_y_ + GAME_VIEW_H))),
               "shield piece occupancy follows Source same-tick viewport cull, not live effect count");
    }
}


static
void
_final_child_contact_step(u32 slot_)
{
  FinalChildCheckpoint child;
  FinalFragmentCheckpoint before[FinalChild_FRAGMENT_SLOTS];
  s32 camera_y;
  int score = EventScore();
  u32 hits;

  _require(final_child_checkpoint(slot_, &child), "contact subject live geometry");
  hits = child.hits;
  player_relocate((child.left + (child.width / 2)),
                  ((child.top + (child.height / 2)) + 14));
  _final_child_fragment_snapshot(before);
  // Same real actor -> projectile -> effect order as _event_smoke_update;
  // the private observer samples both sides of the existing effect traversal.
  camera_y = sCamY;
  EventUpdate((child.left + (child.width / 2)), (child.top + (child.height / 2)));
  (void)BulletsUpdate();
  _require(final_child_checkpoint(slot_, &child) && (child.hits >= hits) &&
           (child.hits <= (hits + 1U)), "each shield contact subtracts at most one native HP");
  if(!child.active)
    {
      _require((EventNativeSteps() != 0U) && (child.hits == (hits + 1U)) &&
               (child.hits == child.strength), "shield retires only on the single lethal native wound");
      _final_child_contact_piece(&child, before, camera_y, 0);
    }
  else
    _require(player_can_contact_attack() && (EventScore() == score),
             "nonlethal shield wounds preserve the charge and award no kill score");

  if(EventNativeSteps() != 0U)
    LevelEndNativeTick();
  if(!child.active)
    _final_child_contact_piece(&child, before, camera_y, 1);
  else
    _final_child_fragments_unchanged(before);
}


static
void
_final_child_contact(void)
{
  FinalChildCheckpoint child;
  int score = EventScore();
  int slot;
  int step;

  _require(EventSpawnTemplate(FinalChild_TYPE, 100, 300, -1) != 0,
           "actual47 shield subject admission");
  _final_child_step();
  _final_child_step();
  slot = final_child_find();
  _require((slot >= 0) && final_child_checkpoint((u32)slot, &child) &&
           (child.width > 0) && (child.height > 0), "actual47 original sprite contact rectangle");
  PlayerSetShield(1);
  player_set_horizontal_speed(0);
  _require(player_can_contact_attack(), "real shield ability enables body attack");
  for(step = 0; (step < 12) && BossTemplateActive((u32)slot); step++)
    _final_child_contact_step((u32)slot);

  _require(!BossTemplateActive((u32)slot) && (g_EVENT_CHILD_OWNER[slot] == 0U) &&
           (EventScore() == (score + FinalChild_SCORE)) &&
           !player_can_contact_attack(), "shield wounds each native contact and consumes one lethal charge");
}


static
void
_final_guardian_cycle(void)
{
  FinalChildCheckpoint parent;
  u32 phases = 0;
  u32 fire_phases = 0;
  u32 count = 1;
  int returned = 0;
  int step;

  for(step = 0; step < FinalChild_MAX_STEPS; step++)
    {
      _final_child_step();
      _require(final_child_checkpoint((u32)g_FINAL_PARENT_SLOT, &parent),
               "actual46 complete cycle checkpoint");
      phases |= (1U << parent.phase);
      if(parent.pool_count > count)
        fire_phases |= (1U << parent.phase);
      count = parent.pool_count;
      if(parent.phase == 4U)
        returned = 1;
      if(returned && (parent.phase == 0U))
        break;
    }

  _require((step < FinalChild_MAX_STEPS) && ((phases & 31U) == 31U),
           "actual46 reaches run, tall leap, short leap, wind and return");
  _require((fire_phases & 9U) == 9U,
           "actual46 raw4 admissions occur in both initial run and wind phase");
  _require((fire_phases & 4U) == 0U, "short leap resets fire counter every movement tick");
  kprintf("SMOKE final46 natural phase-mask=%u raw4-phase-mask=%u slots=%u PASS\n",
          phases, fire_phases, parent.pool_count);
}


static
void
_check_final_child(void)
{
  int slot;
  int step;

  _final_child_open();
  _require(final_child_zero_piece_occupancy(),
           "Source raw sprite0 writes vacant payload and raw255 reuses that physical slot immediately");
  LevelExit();
  _final_child_open();
  _final_child_record_reads();
  slot = _final_child_first();
  _final_child_walk(slot);
  // A second piece away from the guardian, whose own box would take the shots.
  _require(EventSpawnTemplate(12U, 100, 300, -1) != 0, "separate thrown piece admission");
  _final_child_step();
  _final_child_step();
  slot = final_child_find();
  _final_child_kill(slot);
  _require(EventSpawnTemplate(12U, 9000, 300, -1) != 0,
           "real raw4 constructor reuses released shared slot");
  _require(final_child_find() == slot, "projectile retirement immediately reuses the same physical slot");
  slot = final_child_find();
  for(step = 0; (step < 4) && BossTemplateActive((u32)slot); step++)
    _final_child_step();
  _require(!BossTemplateActive((u32)slot), "native bounds retire dynamic47 outside world");
  LevelExit();
  _final_child_open();
  _final_child_blast();
  LevelExit();
  _final_child_open();
  _final_child_contact();
  LevelExit();
  _final_child_open();
  _final_guardian_cycle();
  LevelExit();
}

// The event_pipeline_smoke.inc event driver branch follows pickup.c
// and the _require declaration in target_event_smoke.c.
// Source authority: FILE0001.EXE SHA256 928d2623282f7ddecb61946600dcdcc9e128beecb734233e8d38940992298078.
// Sway samples decode original signed sine words at file offset236784.
// Movement58 samples (incoming world tick * 16) + Y after the one-pixel rise.
// Pixel constants composite SPRITES.038 slots236/237/238 with BLOCKS.038 RGB15
// on black320x200 at left128, virtual bottom128, native animation124 offset5.

enum
  {
    GeneratorSmoke_HARD = 2,
    GeneratorSmoke_REFERENCE_LEFT = 128,
    GeneratorSmoke_REFERENCE_BOTTOM = 128,
    GeneratorSmoke_BUBBLE_TYPE = 18,
    GeneratorSmoke_BUBBLE_ANIM = 124,
    GeneratorSmoke_BUBBLE_PERIOD = 7,
    GeneratorSmoke_MOTION_TOP = 160,
    GeneratorSmoke_MOTION_TICKS = 32
  };

static const u32 g_GENERATOR_SMOKE_FNV_INITIAL = 2166136261U;
static const u32 g_GENERATOR_SMOKE_FNV_FACTOR = 16777619U;
static const u16 g_GENERATOR_SMOKE_SPRITES[4] =
  {
    236,
    237,
    238,
    237
  };

static const s8 g_GENERATOR_SMOKE_SWAY[GeneratorSmoke_MOTION_TICKS] =
  {
    6, 7, 7, 7, 7, 7, 7, 7,
    7, 7, 7, 7, 6, 6, 6, 5,
    5, 4, 3, 3, 2, 1, 1, 0,
    -1, -2, -2, -3, -4, -4, -5, -6
  };

static const u32 g_GENERATOR_SMOKE_PIXELS[4] =
  {
    0x0d927ad5U,
    0x9ed9a82fU,
    0x29bbdf12U,
    0x9ed9a82fU
  };

// Same original sprites and canvas at the DOS direct-entry nonblocking
// endpoint: each BLOCKS.038 RGB6 component becomes (component * 248) >> 8
// before RGB15 packing. The following blocking restore returns full color.
static const u32 g_GENERATOR_SMOKE_ENTRY_PIXELS[4] =
  {
    0xb341acffU,
    0x3ae1f1c9U,
    0x563c31fbU,
    0x3ae1f1c9U
  };

static
u32
_generator_smoke_slots(void)
{
  u32 count = 0;
  int slot;

  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    count += (u32)(g_EVENT_CHILD_OWNER[slot] != 0);
  return count;
}


static
void
_generator_smoke_clear(void)
{
  int slot;

  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    {
      if(g_EVENT_CHILD_OWNER[slot] != 0)
        _native_release(slot, 0);
    }
}


static
int
_generator_smoke_find(int type_)
{
  u32 cell;

  _generator_smoke_clear();
  for(cell = 0; cell < ((u32)gLevel.lw * gLevel.lh); cell++)
    {
      if((gLevel.grid[((cell * 2U) + 1U)] & 127U) != (u32)type_)
        continue;
      _native_admit_cell((s32)(cell % gLevel.lw), (s32)(cell / gLevel.lw));
      if((g_EVENT_CHILD_OWNER[0] == 4) && (g_EVENT_NATIVE_CELL[0] == cell))
        return 0;
    }

  _require(0, "actual authored generator obtains first shared native slot");
  return -1;
}


static
void
_generator_smoke_camera(int slot_)
{
  sCamX = (((s32)g_EVENT_ACTORS[slot_].x * 4) - 64);
  sCamY = ((s32)g_EVENT_ACTORS[slot_].y - 64);
  g_EVENT_CAMERA_X = sCamX;
  g_EVENT_CAMERA_Y = sCamY;
  BossSetCamera(sCamX, sCamY);
  _require(native_nibble_begin(&g_NATIVE_NIBBLE,
                               EventNativePageOrigin(),
                               sCamX,
                               sCamY) == NativeNibbleStatus_OK,
           "native fixture camera and indexed provenance agree");
}


static
int
_generator_smoke_move(int slot_, s32 player_x_)
{
  NativeActor *actor = &g_EVENT_ACTORS[slot_];
  NativeActorStep step;
  const EventTypeRec *type = &sTypes[actor->record[20]];
  const u8 *info;
  EventFrameRef frame;
  IndexedCelMember member;
  IndexedCelStatus status;
  u8 fine = 0;
  u16 animation = _native_animation(slot_);

  memset(&step, 0, sizeof(step));
  info = EventAnimInfo(animation);
  _require(EventAnimFrame(animation, actor->record[7], &frame),
           "movement uses actual current frame, including original invisible sprite255");
  status = EventSpriteMember(frame.sprite, &member);
  step.player_x = (s16)(player_x_ / 4);
  step.player_y = -10000;
  step.camera_x = (u16)(sCamX / 4);
  step.camera_y = (s16)sCamY;
  step.water_y = (s16)FIXTOI(gLevel.waterY);
  step.tick = (u16)g_EVENT_NATIVE_TICK;
  step.gate = (u8)g_EVENT_NATIVE_HALF;
  step.width = (status == IndexedCelStatus_OK) ?
                (u8)(member.width / EVENT_QUARTER_PIXELS) : 0;
  step.animation_field5 = (info == NULL) ? 0 : (s8)info[5];
  step.native_slot = (u8)slot_;
  step.definition_magnitude = type->magnitude;
  step.definition_rearm = (u8)type->multiB;
  step.definition_period = type->bulletPeriod;
  return native_actor_move(actor, &step, &fine);
}


static
void
_generator_smoke_zero(int slot_)
{
  NativeActor before = g_EVENT_ACTORS[slot_];
  u32 count = _generator_smoke_slots();
  u8 flash = g_EVENT_RENDER_FLASH[slot_];

  _generator_smoke_camera(slot_);
  _require(GameIsPaused(), "generator snapshot follows genuine pause admission");
  _event_smoke_update(-10000, -10000);
  _require((EventNativeSteps() == 0U) &&
           (memcmp(&before, &g_EVENT_ACTORS[slot_], NATIVE_ACTOR_FIELD_BYTES) == 0) &&
           (flash == g_EVENT_RENDER_FLASH[slot_]) &&
           (count == _generator_smoke_slots()),
           "paused native-zero freezes record motion firing frame flash and occupancy");
  _event_smoke_resume();
}


static
void
_generator_smoke_quota(int slot_)
{
  NativeActor *actor = &g_EVENT_ACTORS[slot_];
  EventTypeRec *type = &sTypes[actor->record[20]];
  NativeActor before = *actor;
  ProjectileRect rectangle;
  ProjectileHit hit;
  u16 animation;
  u32 cell = g_EVENT_NATIVE_CELL[slot_];
  u8 event = gLevel.grid[((cell * 2U) + 1U)];
  int score = EventScore();
  int collected = sCollected;
  int i;

  _require((g_EVENT_CHILD_OWNER[slot_] == 4) &&
           (actor->record[20] == g_EVENT_TEMPLATE_TYPE[slot_]),
           "placed quota vector addresses its actual immutable definition through record20");
  _require((type->modifier == 7) && (type->strength == 10) &&
           (type->difficulty == GeneratorSmoke_HARD) && (type->bulletPeriod == 100) &&
           (type->shootL == type->animL) && (type->shootR == type->animR),
           "actual hard producer retains original metadata");
  memset(&hit, 0, sizeof(hit));
  rectangle.x = actor->x;
  rectangle.y = actor->y;
  rectangle.width = 1;
  rectangle.height = 1;
  rectangle.sprite = 254;
  rectangle.impact_width = _event_smoke_impact_width();
  rectangle.dx = 0;
  _require(_native_wound(slot_, actor->record[9], &rectangle, &hit, 0) &&
           (actor->record[9] == 157) && (hit.play_impact == 0) &&
           (EventScore() == score) && (sCollected == collected) &&
           (g_EVENT_CHILD_OWNER[slot_] == 4) &&
           (actor->home_x == before.home_x) && (actor->home_y == before.home_y) &&
           (actor->record[14] == before.record[14]) &&
           (actor->record[1] == before.record[1]),
           "modifier7 lethal157 sentinel retains source quota firing and score");
  actor->record[14] = 0;
  g_EVENT_NATIVE_STEPS = 1;
  for(i = 0; i < 99; i++)
    _native_shoot(slot_, &animation);
  _require(_generator_smoke_slots() == 1U, "real producer waits99 native firing calls");
  _native_shoot(slot_, &animation);
  _require((_generator_smoke_slots() == 2U) &&
           (g_EVENT_CHILD_OWNER[1] == 1) && (g_EVENT_TEMPLATE_TYPE[1] == 2) &&
           (g_EVENT_ACTORS[1].record[20] == 1) && (actor->record[1] == 255),
           "raw4 walker2 uses ordinary slot1 and record20 slot identity");
  // Original9:1a08..1a58 keeps modifier7 live but removes its grid event.
  //5:46b7..46cc must reject that source even after its physical slot is released.
  _require(gLevel.grid[((cell * 2U) + 1U)] == (event & 128U),
           "lethal modifier7 clears only the authored event ID, retaining its background flag");
  _native_release(slot_, 0);
  _native_admit_cell((s32)(cell % gLevel.lw), (s32)(cell / gLevel.lw));
  _require((g_EVENT_CHILD_OWNER[slot_] == 0) && (_generator_smoke_slots() == 1U) &&
           (g_EVENT_CHILD_OWNER[1] == 1) && (g_EVENT_TEMPLATE_TYPE[1] == 2),
           "released lethal generator cannot reactivate its tombstoned source or disturb raw4 child");
}


// Finite metadata needs a fresh authored lifetime, not the lethal case's tombstone.
static
void
_generator_smoke_finite_quota(int slot_)
{
  NativeActor *actor = &g_EVENT_ACTORS[slot_];
  EventTypeRec *type = &sTypes[actor->record[20]];
  u32 cell = g_EVENT_NATIVE_CELL[slot_];
  u8 allowance = type->allowance;
  u16 animation;
  int i;

  _require((slot_ == 0) && (g_EVENT_CHILD_OWNER[slot_] == 4) &&
           ((gLevel.grid[((cell * 2U) + 1U)] & 127U) == g_EVENT_TEMPLATE_TYPE[slot_]),
           "finite quota starts from a fresh actual authored producer definition");
  type->allowance = 2;
  _native_release(slot_, 0);
  _native_admit_cell((s32)(cell % gLevel.lw), (s32)(cell / gLevel.lw));
  _require((g_EVENT_CHILD_OWNER[slot_] == 4) && (actor->record[1] == 2) &&
           (actor->record[20] == g_EVENT_TEMPLATE_TYPE[slot_]),
           "finite metadata variant receives quota through the actual placed constructor");
  _require(EventSpawnTemplate(2U, 128, 128, -1) &&
           (g_EVENT_CHILD_OWNER[1] == 1) && (g_EVENT_TEMPLATE_TYPE[1] == 2) &&
           (g_EVENT_ACTORS[1].record[20] == 1),
           "fresh finite case retains ordinary raw4 slot1 identity before shared48 exhaustion");
  for(i = 2; i < MAX_EVENT_CHILDREN; i++)
    _require(EventSpawnTemplate(13U, 128, 128, -1), "real templates fill shared48 quota");
  actor->record[14] = 99;
  _native_shoot(slot_, &animation);
  _require((actor->record[1] == 1) && (_generator_smoke_slots() == 48U) &&
           !EventSpawnTemplate(2U, 128, 128, 1),
           "original eligible firing call consumes allowance even when shared48 is full");
  _native_release(2, 0);
  actor->record[14] = 99;
  _native_shoot(slot_, &animation);
  _require((actor->record[1] == 0) && (g_EVENT_CHILD_OWNER[2] == 1) &&
           (g_EVENT_TEMPLATE_TYPE[2] == 2) && (g_EVENT_ACTORS[2].record[7] == 0),
           "last eligible call emits raw4 into earliest freed shared slot");

  _native_release(4, 0);
  for(i = 0; i < 200; i++)
    _native_shoot(slot_, &animation);
  _require((actor->record[1] == 0) && (g_EVENT_CHILD_OWNER[4] == 0),
           "exhausted allowance stays exhausted across byte-counter wrap");
  type->allowance = allowance;
}


static
void
_generator_smoke_clear_boundary(void)
{
  NativeActor retained;
  EventSubmission queued;
  u8 flash[MAX_EVENT_CHILDREN];
  u32 tick = EventNativeTick();
  int effects;
  int slot;
  int visual = -1;

  _require((g_EVENT_CHILD_OWNER[47] == 1) && EventReadNative(47U, &retained),
           "full-budget clear regression starts with actual ordinary raw4 in slot47");
  _native_snapshot(47, _native_animation(47), 0);
  queued = g_EVENT_SUBMISSIONS[47];
  memcpy(flash, g_EVENT_RENDER_FLASH, sizeof(flash));
  BossSpawnEffect(EventMiscAnim(2), 128, 128, 0);
  effects = event_fixture_effect_count();
  _require(effects > 0, "clear boundary retains a real original animation effect");
  EventClearNativeActors();
  for(slot = 0; slot < 47; slot++)
    _require(g_EVENT_CHILD_OWNER[slot] == 0,
             "original FillChar count47 clears occupancy0..46");
  _require((g_EVENT_CHILD_OWNER[47] == 1) &&
           (memcmp(&retained, &g_EVENT_ACTORS[47], NATIVE_ACTOR_FIELD_BYTES) == 0),
           "original47-byte clear preserves slot47 and its complete native record");
  for(slot = 0; slot < (int)sizeof(g_EVENT_CELL_ACTIVE); slot++)
    _require(g_EVENT_CELL_ACTIVE[slot] == 0,
             "original actor clear independently clears every activation-map bit");
  _require((EventNativeTick() == tick) &&
           (memcmp(&queued, &g_EVENT_SUBMISSIONS[47], sizeof(queued)) == 0) &&
           (memcmp(flash, g_EVENT_RENDER_FLASH, sizeof(flash)) == 0) &&
           (event_fixture_effect_count() == effects),
           "actor clear preserves native clock, captured poses, visual flash and existing effects");

  // Isolated temporal boundary input: preserve all actual actor/art/health data.
  // The preceding real wound supplies nonzero flash even after its slot is clear.
  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    if(flash[slot] != 0)
      {
        visual = slot;
        break;
      }
  _require(visual >= 0, "actual quota wound supplies the boundary's visual flash");
  g_EVENT_NATIVE_TICK = 65535U;
  _require(GameIsPaused(), "word-wrap snapshot follows genuine pause admission");
  g_EVENT_PROJECTILE_TICK = 65535U;
  EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  BulletsUpdate();
  LevelEndNativeTick();
  _require((EventNativeSteps() == 0U) && (EventNativeTick() == 65535U) &&
           (g_EVENT_RENDER_FLASH[visual] == flash[visual]),
           "paused native-zero leaves the original word clock and empty-slot flash unchanged");
  _event_smoke_resume();
  EventUpdate(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
  BulletsUpdate();
  if(EventNativeSteps() != 0U)
    LevelEndNativeTick();
  _require((EventNativeSteps() == 1U) && (EventNativeTick() == 0U) &&
           (g_EVENT_RENDER_FLASH[visual] == (u8)(flash[visual] - 1U)),
           "65535 to0 wraps the shared native word and decrements all48 visual slots once");
  EventBeginProjectilePass();
  _require(g_EVENT_RENDER_FLASH[visual] == (u8)(flash[visual] - 1U),
           "same wrapped native pass cannot decrement visual flash twice");
}


static
void
_generator_smoke_window(int slot_, int gate_)
{
  NativeActor *actor = &g_EVENT_ACTORS[slot_];
  const EventTypeRec *type = &sTypes[actor->record[20]];
  u32 counter = 0;
  u32 window = 0;
  u32 emitted = 0;
  u32 step;
  u16 animation;
  u32 end = ((u32)type->bulletPeriod + actor->record[22] + 3U);
  _require((g_EVENT_CHILD_OWNER[slot_] == 4) &&
           (actor->record[20] == g_EVENT_TEMPLATE_TYPE[slot_]) && (type->allowance == 0),
           "placed57 window uses the actual record20 definition and unlimited allowance");

  g_EVENT_NATIVE_STEPS = 1;
  g_EVENT_NATIVE_HALF = gate_;
  gLevel.waterY = ITOFIX(actor->y);
  actor->record[14] = 0;
  actor->record[27] = 0;
  for(step = 0; step < end; step++)
    {
      counter = ((counter + 1U) & 255U);
      if(counter >= actor->record[13])
        {
          emitted++;
          counter = 0;
        }

      _native_shoot(slot_, &animation);
      _require(_generator_smoke_slots() == (1U + emitted),
               "firing consumes preceding movement57 window before current movement");
      window = ((window + 1U) & 255U);
      counter = 0;
      if(window > type->bulletPeriod)
        {
          if(gate_)
            counter = ((u32)actor->record[13] + 2U);
          if(window > ((u32)type->bulletPeriod + actor->record[22]))
            window = 0;
        }

      _generator_smoke_move(slot_, ((s32)actor->x * 4));
      _require((actor->record[14] == counter) && (actor->record[27] == window) &&
               (actor->record[8] == 0), "native57 byte window gate wrap and equal-X facing");
    }
}


static
void
_generator_smoke_water(int slot_)
{
  NativeActor *actor = &g_EVENT_ACTORS[slot_];
  u8 window = actor->record[27];
  s32 bottom = ((s32)actor->y + EventAnimOffset(_native_animation(slot_)));

  actor->record[14] = 123;
  gLevel.waterY = ITOFIX((bottom + 1));
  _generator_smoke_move(slot_, (((s32)actor->x * 4) + TILE_SIZE));
  _require((actor->record[27] == window) && (actor->record[14] == 0),
           "generator one pixel above water clears firing and freezes window");
  gLevel.waterY = ITOFIX(bottom);
  _generator_smoke_move(slot_, (((s32)actor->x * 4) + TILE_SIZE));
  _require((actor->record[27] == (u8)(window + 1U)) && ((s8)actor->record[8] == 1),
           "exact water equality resumes window and faces right");
  _generator_smoke_move(slot_, (((s32)actor->x * 4) - TILE_SIZE));
  _require((s8)actor->record[8] == -1, "generator faces left using signed byte magnitude");
}


static
u32
_generator_smoke_pixel_hash(const Bitmap *bitmap_)
{
  const u32 *pixels = (const u32 *)bitmap_->bm_Buffer;
  u32 hash = g_GENERATOR_SMOKE_FNV_INITIAL;
  u32 word;
  u32 color;
  int x;
  int y;

  for(y = 0; y < GAME_SCREEN_H; y++)
    {
      for(x = 0; x < GAME_SCREEN_W; x++)
        {
          word = pixels[(((y / 2) * GAME_SCREEN_W) + x)];
          color = (((y & 1) != 0) ? word : (word >> 16));
          hash = ((hash ^ (color & 0x7fffU)) * g_GENERATOR_SMOKE_FNV_FACTOR);
        }
    }

  return hash;
}


static
int
_generator_smoke_column(void)
{
  int x;
  int y;

  // The camera starts 64 pixels left of the bubble. A negative camera word
  // triggers the original unsigned quarter-X retirement window.
  for(x = (2 * TILE_SIZE); x < ((gLevel.lw - 1) * TILE_SIZE); x += 4)
    {
      for(y = GeneratorSmoke_REFERENCE_BOTTOM; y < GeneratorSmoke_MOTION_TOP; y++)
        {
          if(LevelIsSolid(&gLevel, x, y))
            break;
        }

      if(y == GeneratorSmoke_MOTION_TOP)
        return x;
    }

  _require(0, "actual .038 map contains an open32-pixel bubble column");
  return 0;
}


static
void
_generator_smoke_draw_frames(int slot_, const u32 *expected_)
{
  Bitmap *bitmap = gGame.sc.sc_Bitmaps[gGame.sc.sc_curScreen];
  NativeActor *actor = &g_EVENT_ACTORS[slot_];
  NativeActor before;
  EventFrameRef frame;
  u32 black;
  int i;
  // Keep the same authored poses at both independently decoded DAC endpoints.
  // The independent sprite hashes are on black, not the current level
  // scene or the previous sprite. Direct drawing reads the index planes.
  for(black = 0; black < 256U && LevelNativePaletteColor(black) != 0U; black++)
    ;
  _require(black < 256U, "authored bubble palette has exact black");
  _require(native_nibble_begin(&g_NATIVE_NIBBLE, EventNativePageOrigin(), 0, 0) ==
           NativeNibbleStatus_OK, "bubble raster uses the oracle camera origin");
  _require(native_nibble_terrain(&g_NATIVE_NIBBLE, NativeNibbleTerrain_NORMAL, 0) ==
           NativeNibbleStatus_OK, "bubble raster uses the selected page");
  memset(g_EVENT_SUBMISSIONS, 0, sizeof(g_EVENT_SUBMISSIONS));

  actor->x = (GeneratorSmoke_REFERENCE_LEFT / 4);
  actor->y = (GeneratorSmoke_REFERENCE_BOTTOM - 5);
  for(i = 0; i < 4; i++)
    {
      actor->record[7] = (u8)i;
      _require(EventAnimFrame(GeneratorSmoke_BUBBLE_ANIM, (u8)i, &frame) &&
               (frame.sprite == g_GENERATOR_SMOKE_SPRITES[i]),
               "real bubble sequence236237238237 retains source art");
      _native_snapshot(slot_, GeneratorSmoke_BUBBLE_ANIM, 0);
      before = *actor;
      _level_fill_native(0, 0, GAME_SCREEN_W, GAME_VIEW_H, black);
      memset(bitmap->bm_Buffer, 0, (GAME_SCREEN_W * GAME_SCREEN_H * 2));
      SetClipHeight(bitmap->bm.n_Item, GAME_SCREEN_H);
      EventDraw(bitmap->bm.n_Item, 0, 0);
      _require(_generator_smoke_pixel_hash(bitmap) == expected_[i],
               "actual bubble pixels equal independent original RGB15 canvas");
      _require(memcmp(&before, actor, NATIVE_ACTOR_FIELD_BYTES) == 0,
               "bubble drawing cannot advance native record or coordinate");
    }
}


static
void
_generator_smoke_pixels(int slot_)
{
  NativeActor *actor = &g_EVENT_ACTORS[slot_];
  int i;

  actor->home_x = (u16)_generator_smoke_column();
  actor->x = (u16)(actor->home_x / 4);
  actor->y = GeneratorSmoke_MOTION_TOP;
  actor->record[22] = 1;
  gLevel.waterY = 0;
  _generator_smoke_camera(slot_);
  // DD3c survives construction; actual encounters expire inherited visual flash.
  for(i = 1; i <= EVENT_NATIVE_HIT_FLASH; i++)
    {
      _event_smoke_update(-10000, -10000);
      _require((g_EVENT_CHILD_OWNER[slot_] == 1) &&
               (g_EVENT_RENDER_FLASH[slot_] == EVENT_NATIVE_HIT_FLASH - i),
               "bubble retains its slot as inherited visual flash expires once per tick");
    }

  // Start painted WORLD step zero before pause. Resume and the event-only
  // updates above did not admit a second WORLD palette step.
  _require(NativePaletteActive(&g_TILE_PALETTE) && (g_TILE_PALETTE.progress == 1U),
           "bubble pause painted exactly the initial black entry step");
  for(i = 0; i < NativePalette_COLORS; i++)
    _require(LevelNativePaletteColor(i) == 0, "direct bubble entry starts at black");
  for(i = 1; i < 32; i++)
    _level_step_exit_palette(0);
  _require(!NativePaletteActive(&g_TILE_PALETTE), "bubble entry restore completed");
  _generator_smoke_draw_frames(slot_, g_GENERATOR_SMOKE_ENTRY_PIXELS);

  // Independently retain the authored, unmodulated RGB15 art check. Only
  // the blocking endpoint publishes all of BASE; don't substitute it for WORLD.
  NativePaletteRestore(&g_TILE_PALETTE, 31);
  for(i = 0; i < 32; i++)
    _level_step_exit_palette(1);
  _generator_smoke_draw_frames(slot_, g_GENERATOR_SMOKE_PIXELS);
}


static
int
_generator_smoke_mask_case(int kind_, s32 *left_, s32 *top_)
{
  int x;
  int y;
  int center;
  int left;
  int right;

  for(y = TILE_SIZE; y < ((gLevel.lh - 1) * TILE_SIZE); y++)
    {
      for(x = TILE_SIZE; x < ((gLevel.lw - 1) * TILE_SIZE); x++)
        {
          center = LevelIsSolid(&gLevel, (x & ~3), (y - 1));
          left = LevelIsSolid(&gLevel, ((x - 1) & ~3), (y - 1));
          right = LevelIsSolid(&gLevel, ((x + 1) & ~3), (y - 1));
          if(((kind_ == 0) && !center) || ((kind_ == 1) && center && !left) ||
             ((kind_ == 2) && center && left && !right) ||
             ((kind_ == 3) && center && left && right))
            {
              *left_ = x;
              *top_ = y;
              return 1;
            }
        }
    }

  return 0;
}


static
void
_generator_smoke_bubble(void)
{
  NativeActor *actor;
  s32 left;
  s32 top;
  s32 anchor;
  int kind;
  int released;
  int step;
  EventFrameRef frame;
  int energy;
  int score;

  _event_smoke_pause();
  _generator_smoke_clear();
  EventNativeWoundFlash(0);
  _require(EventSpawnTemplate(18, 128, 96, 1), "actual unplaced bubble18 raw4 constructor");
  actor = &g_EVENT_ACTORS[0];
  _require((actor->home_x == 32) && (actor->home_y == 96) &&
           (actor->y == 123) && (actor->record[7] == 0) &&
           (g_EVENT_TEMPLATE_TYPE[0] == 18) && (actor->record[20] == 0) &&
           (sTypes[18].animSpeed == GeneratorSmoke_BUBBLE_PERIOD),
           "bubble retains quarter-X rawY frame0 and separate slot/type identities");
  _require(EventNativeVisualFlash(0) == EVENT_NATIVE_HIT_FLASH,
           "bubble construction preserves the previous slot's visual flash");
  _generator_smoke_zero(0);
  _generator_smoke_pixels(0);
  gLevel.waterY = 0;
  for(kind = 0; kind < 4; kind++)
    {
      _require(_generator_smoke_mask_case(kind, &left, &top),
               "real .038 mask supplies open slide-left slide-right and blocked cases");
      actor->x = (u16)(left / 4);
      actor->home_x = (u16)left;
      actor->y = (u16)top;
      actor->record[22] = 1;
      anchor = left;
      if(kind == 1)
        anchor--;
      else if(kind == 2)
        anchor++;
      released = _generator_smoke_move(0, -10000);
      _require((actor->home_x == anchor) &&
               (actor->y == (top - ((kind == 3) ? 0 : 1))) &&
               (released == (kind == 3)) &&
               ((kind != 1) || ((s8)actor->record[8] == -1)) &&
               ((kind != 2) || ((s8)actor->record[8] == 1)),
               "bubble center-first real mask probes rise slide or release exactly");
    }

  left = _generator_smoke_column();
  actor->home_x = (u16)left;
  actor->x = (u16)(left / 4);
  actor->y = GeneratorSmoke_MOTION_TOP;
  actor->record[22] = 1;
  actor->record[7] = 0;
  actor->record[18] = 0;
  _generator_smoke_camera(0);
  energy = player_energy();
  score = EventScore();
  for(step = 1; step <= GeneratorSmoke_MOTION_TICKS; step++)
    {
      g_EVENT_NATIVE_TICK = (u32)(step - 1);
      player_relocate(((actor->x * 4) + 16), (actor->y + 16));
      _event_smoke_update(FIXTOI(sPlayer.x), FIXTOI(sPlayer.y));
      _require((g_EVENT_CHILD_OWNER[0] == 1) &&
               (actor->y == (GeneratorSmoke_MOTION_TOP - step)) &&
               ((actor->x * 4 + g_EVENT_SUBMISSIONS[0].fine_x) ==
                (left + g_GENERATOR_SMOKE_SWAY[step - 1])),
               "bubble32 native moves match original sine bytes and rise");
      _require((actor->record[7] == ((step / GeneratorSmoke_BUBBLE_PERIOD) & 3)) &&
               EventAnimFrame(GeneratorSmoke_BUBBLE_ANIM, actor->record[7], &frame) &&
               (frame.sprite == g_GENERATOR_SMOKE_SPRITES[
                 ((step / GeneratorSmoke_BUBBLE_PERIOD) & 3)]),
               "bubble record7/18 advances once per native tick at original seven-tick cadence");
      _require((actor->record[9] == 0) && (actor->record[10] == 7) &&
               (player_energy() == energy) && (EventScore() == score),
               "actual bubble contact remains harmless noncollectible and health-zero");
    }

  gLevel.waterY = ITOFIX((actor->y - 1));
  _require(!_generator_smoke_move(0, -10000), "bubble water equality remains live");
  _require(_generator_smoke_move(0, -10000), "bubble one pixel above water releases");
}


static
void
_generator_smoke_walker_motion(int slot_)
{
  NativeActor *actor = &g_EVENT_ACTORS[slot_];
  NativeActor before;
  Rect bounds;
  u32 grounded = 0;
  u32 falling = 0;
  u32 step;
  u8 velocity;
  u16 x;
  u16 y;
  s32 height;
  int due;
  int left;
  int support;
  int clear;

  for(step = 0; step < 512U; step++)
    {
      before = *actor;
      _require(EventNativeFrameRect(_native_animation(slot_), actor->record[7], &bounds),
               "walker current-frame raw geometry");
      height = EventAnimOffset(_native_animation(slot_));
      actor->record[16] = (u8)(actor->record[16] + 1U);
      due = (actor->record[16] > actor->record[15]);
      x = actor->x;
      y = actor->y;
      velocity = actor->record[22];
      g_EVENT_NATIVE_HALF = (int)(step & 1U);
      if(velocity != 0)
        {
          if(velocity == 1)
            x = (u16)(x + (s8)actor->record[8]);
          velocity = (u8)(velocity + g_EVENT_NATIVE_HALF);
          if(velocity > 3)
            velocity = 3;
          y = (u16)(y + velocity);
          if(LevelIsSolid(&gLevel,
                          (((x + ((bounds.rect_XRight - bounds.rect_XLeft) / 2)) & 2047) * 4),
                          ((y + height + 2) & 2047)))
            velocity = 0;
          falling++;
        }
      else
        grounded++;
      if(due)
        {
          support = LevelIsSolid(&gLevel,
                                  (((x + ((bounds.rect_XRight - bounds.rect_XLeft) / 2)) & 2047) * 4),
                                  ((y + height + 2) & 2047));
          left = ((s8)actor->record[8] < 0);
          clear = !LevelIsSolid(&gLevel,
                                (((x + (left ? 0 : (bounds.rect_XRight - bounds.rect_XLeft))) & 2047) * 4),
                                ((y + (height / 2)) & 2047));
          if(!support)
            {
              if(velocity == 0)
                velocity = 1;
            }
          else
            {
              velocity = 0;
              if(clear)
                x = (u16)(x + (left ? -1 : 1));
            }
        }

      _generator_smoke_move(slot_, -10000);
      _require((actor->x == x) && (actor->y == y) && (actor->record[22] == velocity) &&
               (actor->record[16] == (due ? 0 : (u8)(before.record[16] + 1U))),
               "raw4 walker ground wall ledge fall landing and cadence use real mask and bytes");
      _require(actor->record[8] ==
               ((due && support && !clear) ? (left ? 1 : 255) : before.record[8]),
               "actual native wall turns heading while ledge onset preserves signed facing");
      if((grounded >= 4U) && (falling >= 4U))
        break;
    }

  _require((grounded >= 4U) && (falling >= 4U),
           "actual producer origin exercises grounded and falling native4 paths");
}


static
void
_generator_smoke_geometry(int slot_)
{
  NativeActor *actor = &g_EVENT_ACTORS[slot_];
  EventFrameRef frame;
  const u8 *info;
  Rect bounds;
  IndexedCelMember member;
  s32 sx;
  s32 sy;
  u16 animation = _native_animation(slot_);
  u16 angle;

  info = EventAnimInfo(animation);
  _require((info != NULL) && EventAnimFrame(animation, 0, &frame) &&
           EventSpriteOffset(frame.sprite, &sx, &sy) &&
           EventNativeFrameRect(animation, 0, &bounds),
           "actual raw4 frame0 retains source frame art and SINF offsets");
  _require((EventSpriteMember(frame.sprite, &member) == IndexedCelStatus_OK) &&
           (frame.ox == (s8)((s8)info[26] + (sx / EVENT_QUARTER_PIXELS))) &&
           (frame.oy == (s8)((s8)info[45] + sy)) &&
           (bounds.rect_XLeft == frame.ox) && (bounds.rect_YTop == frame.oy) &&
           ((bounds.rect_XRight - bounds.rect_XLeft) == (member.width / 4)) &&
           ((bounds.rect_YBottom - bounds.rect_YTop) == g_EVENT_SPRITE_HEIGHTS[frame.sprite]),
           "raw4 geometry adds signed-byte SINF once and excludes extra masked CEL row");
  angle = (u16)((g_EVENT_NATIVE_TICK *
                 (sTypes[actor->record[20]].magnitude + 1)) +
                (actor->record[26] * EVENT_QUARTER_PIXELS));
  if(actor->record[4] == 30)
    angle = (u16)native_actor_wave(angle, 256);
  _native_snapshot(slot_, animation, 0);
  _require((g_EVENT_SUBMISSIONS[slot_].x == actor->x) &&
           (g_EVENT_SUBMISSIONS[slot_].y == actor->y) &&
           (g_EVENT_SUBMISSIONS[slot_].animation == animation) &&
           (g_EVENT_SUBMISSIONS[slot_].frame == 0) &&
           (g_EVENT_SUBMISSIONS[slot_].angle == angle) &&
           (g_EVENT_SUBMISSIONS[slot_].pieces == actor->record[23]) &&
           (g_EVENT_SUBMISSIONS[slot_].head_only == 0),
           "native draw submission and collision share top anchor without double AINF offset");
}


static
void
_generator_smoke_walker_face(int level_, s32 facing_)
{
  NativeActor *source;
  NativeActor *actor;
  NativeActor before;
  ProjectileRect rectangle;
  ProjectileHit hit;
  Rect bounds;
  const u8 *info;
  u32 type;
  s32 raw_x;
  s32 raw_y;
  int slot;
  int effects;
  int step;

  _require(LevelEnter(level_) >= 0, "fresh actual .037 raw4 fixture");
  _event_smoke_pause();
  _generator_smoke_find(13);
  source = &g_EVENT_ACTORS[0];
  info = EventAnimInfo(_native_animation(0));
  _require(info != NULL, "actual producer AINF muzzle");
  raw_x = (((s32)source->x + (s8)info[0]) * 4);
  raw_y = ((s32)source->y + (s8)info[1]);
  _require(!EventSpawnTemplate(0, raw_x, raw_y, facing_) &&
           !EventSpawnTemplate((u32)sTypeCount, raw_x, raw_y, facing_),
           "invalid raw4 templates reject without consuming native slots");
  for(type = 1; type < (u32)sTypeCount; type++)
    {
      if((sTypes[type].movement == 2) || (sTypes[type].movement == 4) ||
         (sTypes[type].movement == 21))
        {
          slot = _native_free_slot();
          _require(EventSpawnTemplate(type, raw_x, raw_y, facing_) &&
                   (g_EVENT_CHILD_OWNER[slot] == 1) && (g_EVENT_TEMPLATE_TYPE[slot] == type) &&
                   (g_EVENT_ACTORS[slot].record[20] == slot) &&
                   (g_EVENT_ACTORS[slot].record[7] == 0),
                   "every actual2/4/21 raw4 template uses ordinary slot and frame0");
          _native_release(slot, 0);
        }
    }

  slot = _native_free_slot();
  _require(EventSpawnTemplate(2, raw_x, raw_y, facing_), "actual raw4 walker2 admission");
  actor = &g_EVENT_ACTORS[slot];
  _require((actor->home_x == (u16)(raw_x / 4)) && (actor->home_y == (u16)raw_y) &&
           (actor->x == actor->home_x) && (actor->y == (u16)(raw_y - 16)) &&
           ((s8)actor->record[8] == facing_) && (actor->record[9] == 1) &&
           ((actor->record[17] + 1U) == ((level_ == 67) ? 5U : 3U)),
           "both child facings retain original raw4 origins health and animation period");
  _require(EventNativeFrameRect(_native_animation(slot), 0, &bounds),
           "raw4 frame0 uses signed-wrap SINF raw-height bounds");
  _generator_smoke_geometry(slot);
  _generator_smoke_zero(slot);
  _generator_smoke_walker_motion(slot);
  _generator_smoke_camera(slot);
  before = *actor;
  g_EVENT_NATIVE_STEPS = 1;
  g_EVENT_NATIVE_TICK++;
  _native_step(slot, -10000, -10000);
  _require((actor->record[18] ==
            (((u8)(before.record[18] + 1U) > before.record[17]) ?
             0 : (u8)(before.record[18] + 1U))) &&
           (actor->record[7] ==
            ((u8)(before.record[7] +
                  ((u8)(before.record[18] + 1U) > before.record[17])) %
             EventAnimLength(_native_animation(slot)))),
           "combined native walker advances byte frame7/divider18 once then normalizes actual art length");
  effects = event_fixture_effect_count();
  _require(EventNativeFrameRect(_native_animation(slot), actor->record[7], &bounds),
           "lethal rectangle follows actual current native frame after movement");
  rectangle.x = (actor->x + bounds.rect_XLeft);
  rectangle.y = (actor->y + bounds.rect_YTop);
  rectangle.width = 1;
  rectangle.height = 1;
  rectangle.sprite = 254;
  rectangle.impact_width = _event_smoke_impact_width();
  rectangle.dx = 0;
  hit.sound_x = (rectangle.x * 4);
  _require(EventProjectileHit(&rectangle, 1, &hit) &&
           (g_EVENT_CHILD_OWNER[slot] == 0), "lethal raw4 releases original native token immediately");
  _require(event_fixture_effect_count() > effects,
           "native lethal walker emits actual finishing art through shared effect owner");
  for(step = 0; step < 700; step++)
    {
      g_EVENT_NATIVE_TICK++;
      g_EVENT_NATIVE_HALF ^= 1;
      BossBeginNativeTick(g_EVENT_NATIVE_TICK, g_EVENT_NATIVE_HALF);
      (void)BulletsUpdate();
      LevelEndNativeTick();
    }

  _require(event_fixture_effect_count() == 0,
           "original gated finishing-effect lifetime retires without a hidden Enemy owner");
  _require(EventSpawnTemplate(2, raw_x, raw_y, facing_) &&
           (g_EVENT_CHILD_OWNER[slot] == 1) && (actor->record[7] == 0) &&
           (actor->record[16] == 0) && (actor->record[18] == 0),
           "released slot reuses with fresh frame movement and divider bytes");
  sCamX = (((s32)actor->x * 4) + 2048);
  sCamY = actor->y;
  g_EVENT_NATIVE_STEPS = 1;
  _native_step(slot, -10000, -10000);
  _require(g_EVENT_CHILD_OWNER[slot] == 0, "raw4 retires through original offscreen occupancy tier");
  while(_generator_smoke_slots() < MAX_EVENT_CHILDREN)
    _require(EventSpawnTemplate(2, raw_x, raw_y, facing_), "actual ordinary templates fill global48");
  before = g_EVENT_ACTORS[0];
  _require(!EventSpawnTemplate(2, raw_x, raw_y, facing_) &&
           (memcmp(&before, &g_EVENT_ACTORS[0], NATIVE_ACTOR_FIELD_BYTES) == 0),
           "shared48 overflow cannot overwrite existing producer or ordinary actor");
  LevelExit();
}


static
u32
_generator_smoke_bubble_count(void)
{
  u32 count = 0;
  int slot;

  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    {
      if((g_EVENT_CHILD_OWNER[slot] == 1) && (g_EVENT_TEMPLATE_TYPE[slot] == 18))
        count++;
    }

  return count;
}


static
void
_generator_smoke_prime(int level_, int type_)
{
  NativeActor *actor;
  int slot;

  _require(LevelEnter(level_) >= 0, "actual .038 production burst-order scene");
  slot = _generator_smoke_find(type_);
  actor = &g_EVENT_ACTORS[slot];
  _generator_smoke_camera(slot);
  gLevel.waterY = ITOFIX(actor->y);
  actor->record[27] = sTypes[actor->record[20]].bulletPeriod;
  actor->record[14] = 0;
  // Movement reads the incoming half, before the world toggle and camera wrap.
  g_EVENT_NATIVE_HALF = 1;
  _event_smoke_update(-10000, -10000);
  _require((EventNativeSteps() == 1U) && (_generator_smoke_bubble_count() == 0U) &&
           (actor->record[14] == (u8)(actor->record[13] + 2U)),
           "production movement57 primes next firing pass without shooting in same tick");
  _event_smoke_update(-10000, -10000);
  _require(_generator_smoke_bubble_count() == 1U,
           "next production native tick admits real health-zero raw4 bubble18");
  LevelExit();
}


static
void
_generator_smoke_map(int level_, int type_, int period_, int burst_)
{
  NativeActor *actor;
  int slot;
  int gate;

  for(gate = 0; gate <= 1; gate++)
    {
      _require(LevelEnter(level_) >= 0, "actual .038 generator scene");
      _event_smoke_pause();
      slot = _generator_smoke_find(type_);
      actor = &g_EVENT_ACTORS[slot];
      _require((actor->record[4] == 57) && (actor->record[9] == 0) &&
               (actor->record[11] == 0) && (actor->record[13] == period_) &&
               (actor->record[22] == burst_), "real health-zero57 period and burst metadata");
      _generator_smoke_zero(slot);
      _generator_smoke_water(slot);
      _generator_smoke_window(slot, gate);
      LevelExit();
    }
  _generator_smoke_prime(level_, type_);

  _require(LevelEnter(level_) >= 0, "actual .038 bubble scene");
  _generator_smoke_bubble();
  LevelExit();
}


static
void
_generator_smoke_tick(void)
{
  g_EVENT_NATIVE_STEPS = 1;
  g_EVENT_NATIVE_TICK++;
  g_EVENT_NATIVE_HALF ^= 1;
  BossBeginNativeTick(g_EVENT_NATIVE_TICK, g_EVENT_NATIVE_HALF);
  _step_native_slots(-10000, -10000);
  (void)BulletsUpdate();
  LevelEndNativeTick();
}


static
void
_generator_smoke_order(int level_)
{
  int source;
  int earlier;

  for(earlier = 0; earlier <= 1; earlier++)
    {
      _require(LevelEnter(level_) >= 0, "fresh shared48 raw4 traversal-order scene");
      _generator_smoke_clear();
      if(earlier)
        _require(EventSpawnTemplate(2, 320, 320, -1), "earlier ordinary hole subject");
      source = _native_free_slot();
      _require(EventSpawnTemplate(13, 320, 320, -1), "actual raw4 producer traversal subject");
      _generator_smoke_camera(source);
      _require((g_EVENT_ACTORS[source].record[20] == (u8)source) &&
               (g_EVENT_ACTORS[source].record[1] == sTypes[13].allowance) &&
               (sTypes[g_EVENT_ACTORS[source].record[20]].allowance == 0),
               "raw4 producer retains incoming quota but reads actual immutable slot-ID allowance");
      if(earlier)
        _native_release(0, 0);
      g_EVENT_ACTORS[source].record[14] = 99;
      _generator_smoke_tick();
      _require(g_EVENT_ACTORS[source].record[1] ==
               (u8)(sTypes[13].allowance - 1U),
               "actual unlimited slot-ID definition permits native zero-quota byte wrap");
      _require((g_EVENT_CHILD_OWNER[earlier ? 0 : 1] == 1) &&
               (g_EVENT_TEMPLATE_TYPE[earlier ? 0 : 1] == 2) &&
               (g_EVENT_ACTORS[earlier ? 0 : 1].record[16] == (earlier ? 0 : 1)),
               "ascending48 steps later raw4 hole this tick but earlier hole next tick");
      if(earlier)
        {
          _generator_smoke_tick();
          _require(g_EVENT_ACTORS[0].record[16] == 1,
                   "earlier-hole child receives its first encounter next native tick");
        }

      LevelExit();
    }
}


static
void
_check_native_generators(void)
{
  int difficulty = MenuChosenDifficulty();
  int slot;
  int level;

  MenuRestoreSelection(MenuChosenEpisode(), GeneratorSmoke_HARD);
  gGame.state = GS_LEVEL;
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  for(level = 67; level <= 68; level++)
    {
      _require(LevelEnter(level) >= 0, "actual .037 hard generator scene");
      _event_smoke_pause();
      slot = _generator_smoke_find(13);
      _generator_smoke_zero(slot);
      _generator_smoke_quota(slot);
      LevelExit();
      _require(LevelEnter(level) >= 0, "fresh authored scene isolates finite quota from lethal tombstone");
      _event_smoke_pause();
      slot = _generator_smoke_find(13);
      _generator_smoke_finite_quota(slot);
      _generator_smoke_clear_boundary();
      LevelExit();
      _generator_smoke_walker_face(level, -1);
      _generator_smoke_walker_face(level, 1);
      _generator_smoke_order(level);
    }

  _generator_smoke_map(70, 39, 60, 10);
  _generator_smoke_map(71, 16, 100, 8);
  _generator_smoke_map(71, 39, 60, 10);
  MenuRestoreSelection(MenuChosenEpisode(), difficulty);
  kprintf("SMOKE native generators raw4 windows quota global48 bubble collision RGB15 PASS\n");
}

// The event_pipeline_smoke.inc event driver branch follows main.c,
// level.c and pickup.c, with _require and _present already declared. Invoke
// _check_native_deferred_sources() from the standalone event diagnostic.
// It loads actual .004 level-table entries, admits their real zero-animation
// sources, and exercises LevelDraw plus paused EventDraw at all four X phases.
// Pixel arithmetic remains the independent native_nibble_smoke oracle's scope.
// No separate pickup object, fake sprite, or substitute painter is linked.

typedef struct NdDeferredCheckpoint
{
  u32 slot;
  u32 owner;
  u32 owner_index;
  u32 cell;
  u32 type;
  u32 movement;
  u32 render_flags;
  u32 render_flash;
  u32 queue_sprite;
  s32 native_x;
  s32 native_y;
  s32 queue_y;
} NdDeferredCheckpoint;

static
int
nd_deferred_checkpoint(u32 slot_, NdDeferredCheckpoint *out_)
{
  NativeActor actor;
  u32 type;

  assert(out_ != NULL);
  if(!EventReadNative(slot_, &actor))
    return 0;
  type = g_EVENT_TEMPLATE_TYPE[slot_];
  if((type >= (u32)sTypeCount) || (actor.record[2] == 0))
    return 0;
  memset(out_, 0, sizeof(*out_));
  out_->slot = slot_;
  out_->owner = g_EVENT_CHILD_OWNER[slot_];
  out_->owner_index = g_EVENT_CHILD_INDEX[slot_];
  out_->cell = g_EVENT_NATIVE_CELL[slot_];
  out_->type = type;
  out_->movement = actor.record[4];
  out_->render_flags = actor.record[2];
  out_->render_flash = g_EVENT_RENDER_FLASH[slot_];
  out_->queue_sprite = g_EVENT_SUBMISSIONS[slot_].sprite;
  out_->native_x = ((s32)actor.x * 4);
  out_->native_y = actor.y;
  out_->queue_y = ((s32)actor.y - 2);
  return 1;
}


static
u32
_nd_hash_bytes(u32 hash_, const void *bytes_, u32 count_)
{
  const u8 *bytes = (const u8 *)bytes_;
  u32 i;

  for(i = 0U; i < count_; i++)
    hash_ = ((hash_ ^ bytes[i]) * 16777619U);
  return hash_;
}


static
u32
nd_simulation_hash(void)
{
  u32 hash = 2166136261U;
  u16 animation;
  u16 mode = player_native_mode();
  u16 quarter_x = player_native_quarter_x();
  u8 frame;
  s32 x;
  s32 y;
  int valid;
  int restoring = player_is_restoring();
  u32 slot;

  hash = _nd_hash_bytes(hash, g_EVENT_TEMPLATE_TYPE, sizeof(g_EVENT_TEMPLATE_TYPE));
  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    hash = _nd_hash_bytes(hash, &g_EVENT_ACTORS[slot], NATIVE_ACTOR_FIELD_BYTES);
  hash = _nd_hash_bytes(hash, g_EVENT_SUBMISSIONS, sizeof(g_EVENT_SUBMISSIONS));
  hash = _nd_hash_bytes(hash, g_EVENT_CELL_ACTIVE, sizeof(g_EVENT_CELL_ACTIVE));
  hash = _nd_hash_bytes(hash, g_EVENT_BLOCK_OWNERS, sizeof(g_EVENT_BLOCK_OWNERS));
  hash = _nd_hash_bytes(hash, sTypes, sizeof(sTypes));
  hash = _nd_hash_bytes(hash, g_EVENT_RENDER_FLASH, sizeof(g_EVENT_RENDER_FLASH));
  hash = _nd_hash_bytes(hash, g_EVENT_CHILD_OWNER, sizeof(g_EVENT_CHILD_OWNER));
  hash = _nd_hash_bytes(hash, g_EVENT_CHILD_INDEX, sizeof(g_EVENT_CHILD_INDEX));
  hash = _nd_hash_bytes(hash, g_EVENT_NATIVE_CELL, sizeof(g_EVENT_NATIVE_CELL));
  hash = _nd_hash_bytes(hash, g_EVENT_BRIDGES, sizeof(g_EVENT_BRIDGES));
  hash = _nd_hash_bytes(hash, g_EVENT_BRIDGE_DRAW_Y, sizeof(g_EVENT_BRIDGE_DRAW_Y));
  hash = _nd_hash_bytes(hash, &g_EVENT_NATIVE_TICK, sizeof(g_EVENT_NATIVE_TICK));
  hash = _nd_hash_bytes(hash, &g_EVENT_NATIVE_STEPS, sizeof(g_EVENT_NATIVE_STEPS));
  hash = _nd_hash_bytes(hash, &g_EVENT_NATIVE_ACTIVE_COUNT, sizeof(g_EVENT_NATIVE_ACTIVE_COUNT));
  hash = _nd_hash_bytes(hash, &g_EVENT_VGA_RING, sizeof(g_EVENT_VGA_RING));
  hash = _nd_hash_bytes(hash, &g_EVENT_NATIVE_HALF, sizeof(g_EVENT_NATIVE_HALF));
  hash = _nd_hash_bytes(hash, &sCollected, sizeof(sCollected));
  hash = _nd_hash_bytes(hash, &g_COMPLETION_PHASE, sizeof(g_COMPLETION_PHASE));
  hash = _nd_hash_bytes(hash, &g_COMPLETION_AGE, sizeof(g_COMPLETION_AGE));
  hash = _nd_hash_bytes(hash, &g_COMPLETION_CADENCE, sizeof(g_COMPLETION_CADENCE));
  hash = _nd_hash_bytes(hash, &g_COMPLETION_TIME, sizeof(g_COMPLETION_TIME));
  hash = _nd_hash_bytes(hash, &g_COMPLETION_PERFECT, sizeof(g_COMPLETION_PERFECT));
  hash = _nd_hash_bytes(hash, &g_COMPLETION_ENEMY_PROGRESS, sizeof(g_COMPLETION_ENEMY_PROGRESS));
  hash = _nd_hash_bytes(hash, &g_COMPLETION_ITEM_PROGRESS, sizeof(g_COMPLETION_ITEM_PROGRESS));
  hash = _nd_hash_bytes(hash, &g_COMPLETION_FADE, sizeof(g_COMPLETION_FADE));
  hash = _nd_hash_bytes(hash, &g_COMPLETION_REASON, sizeof(g_COMPLETION_REASON));
  hash = _nd_hash_bytes(hash, &g_EVENT_KILLS, sizeof(g_EVENT_KILLS));
  hash = _nd_hash_bytes(hash, &g_EVENT_ITEMS, sizeof(g_EVENT_ITEMS));
  hash = _nd_hash_bytes(hash, &g_EVENT_CAMERA_X, sizeof(g_EVENT_CAMERA_X));
  hash = _nd_hash_bytes(hash, &g_EVENT_CAMERA_Y, sizeof(g_EVENT_CAMERA_Y));
  hash = _nd_hash_bytes(hash, &sPlayer, sizeof(sPlayer));
  hash = _nd_hash_bytes(hash, &mode, sizeof(mode));
  hash = _nd_hash_bytes(hash, &quarter_x, sizeof(quarter_x));
  hash = _nd_hash_bytes(hash, &restoring, sizeof(restoring));
  valid = player_native_current_pose(&animation, &frame, &x, &y);
  hash = _nd_hash_bytes(hash, &valid, sizeof(valid));
  if(valid)
    {
      hash = _nd_hash_bytes(hash, &animation, sizeof(animation));
      hash = _nd_hash_bytes(hash, &frame, sizeof(frame));
      hash = _nd_hash_bytes(hash, &x, sizeof(x));
      hash = _nd_hash_bytes(hash, &y, sizeof(y));
    }
  valid = player_native_draw_pose(&animation, &frame, &x, &y);
  hash = _nd_hash_bytes(hash, &valid, sizeof(valid));
  if(valid)
    {
      hash = _nd_hash_bytes(hash, &animation, sizeof(animation));
      hash = _nd_hash_bytes(hash, &frame, sizeof(frame));
      hash = _nd_hash_bytes(hash, &x, sizeof(x));
      hash = _nd_hash_bytes(hash, &y, sizeof(y));
    }
  hash = _nd_hash_bytes(hash, &sCamX, sizeof(sCamX));
  hash = _nd_hash_bytes(hash, &sCamY, sizeof(sCamY));
  hash = _nd_hash_bytes(hash, &sLevelFrames, sizeof(sLevelFrames));
  hash = _nd_hash_bytes(hash, &g_PAUSED, sizeof(g_PAUSED));
  hash = _nd_hash_bytes(hash, gLevel.grid, (((u32)gLevel.lw * gLevel.lh) * 2U));
  return hash;
}


// This exercises the actual painter, not a queue-only replacement. The caller
// establishes the native shadow/backdrop context before invoking it, as LevelDraw
// does, and separately checks pixels against the independent nibble oracle.
static
int
nd_check_event_draw_purity(Item bitmap_, s32 camera_x_, s32 camera_y_)
{
  u32 before = nd_simulation_hash();

  if(!LevelNativeNibbleActive())
    return 0;
  EventDraw(bitmap_, camera_x_, camera_y_);
  if(nd_simulation_hash() != before)
    return 0;
  EventDraw(bitmap_, camera_x_, camera_y_);
  return (nd_simulation_hash() == before);
}


enum
  {
    NdSource_WORLD = 4,
    NdSource_PARTS = 2,
    NdSource_PHASES = 4,
    NdSource_SHADOW_WORDS = 65536,
    NdSource_CAMERA_LEFT_PX = 96,
    NdSource_CAMERA_TOP_PX = 60
  };


static
int
_nd_check_source_population(int part_, int *count_)
{
  int first = -1;
  int count = 0;
  u32 cell;
  u32 type;

  assert(count_ != NULL);
  for(cell = 0; cell < ((u32)gLevel.lw * gLevel.lh); cell++)
    {
      type = (gLevel.grid[((cell * 2U) + 1U)] & 127U);
      if(!EventAllowed((int)type) || (sTypes[type].movement != 42))
        continue;
      if(first < 0)
        first = (int)cell;
      count++;
      _require((sTypes[type].modifier == 7) && (sTypes[type].strength == 0) &&
               (sTypes[type].points == 0) && (sTypes[type].renderFlags == 128) &&
               (sTypes[type].animL == 0U) && (sTypes[type].animR == 0U),
               "complete authored zero-animation42 sources remain immutable in JLV");
    }

  _require(count == ((part_ == 0) ? 24 : 28),
           "complete allowed .004 painter population is independent of native slot capacity");
  _require(first >= 0, "actual .004 scene contains a native painter source");
  *count_ = count;
  return first;
}


static
void
_nd_check_source_queue(int source_)
{
  NdDeferredCheckpoint entry;
  u32 slot;
  int found = 0;
  int sources = 0;

  for(slot = 0U; slot < MAX_EVENT_CHILDREN; slot++)
    {
      if(!nd_deferred_checkpoint(slot, &entry) || (entry.movement != 42U))
        continue;
      sources++;
      _require((entry.owner == 4U) && (entry.render_flags == 128U) &&
               (entry.owner_index == slot) &&
               (g_EVENT_SUBMISSIONS[slot].active == 1U) &&
               (entry.type == g_EVENT_SUBMISSIONS[slot].type) &&
               (entry.native_x == ((s16)g_EVENT_SUBMISSIONS[slot].x * EVENT_QUARTER_PIXELS)) &&
               (entry.queue_y == ((s16)g_EVENT_SUBMISSIONS[slot].y - 2)),
               "native slot queue retains the actual source identity and native minus-two Y");
      _require(entry.queue_sprite ==
                 ((u32)gLevel.skyOrbTile + ((u32)sCamX & 3U)),
               "native42 owns the actual PRE camera-phase sprite for ordinary dirty geometry");
      if(entry.cell == (u32)source_)
        found = 1;
    }

  _require((sources > 0) && found, "controlled actual zero-animation source is admitted in native48");
}


static
void
_nd_check_source_phase(int source_, s32 camera_x_, s32 camera_y_)
{
  Item bitmap;
  u32 before;
  int draw;

  sCamX = camera_x_;
  sCamY = camera_y_;
  LevelClampCamera();
  _require((sCamX & 3) == (camera_x_ & 3), "controlled source view retains each X phase after clamping");
  EventResetCameraOrigin();
  _native_scan_grid(1);
  _native_admit_cell((source_ % gLevel.lw), (source_ / gLevel.lw));
  for(draw = 0; draw < MAX_EVENT_CHILDREN; draw++)
    {
      if((g_EVENT_CHILD_OWNER[draw] == 1) || (g_EVENT_CHILD_OWNER[draw] == 4))
        _native_snapshot(draw, _native_animation(draw), 0);
    }
  _level_seed_native_terrain(0);
  _require(LevelNativeNibbleActive(), "actual resident source enables native deferred rendering");
  _nd_check_source_queue(source_);
  before = nd_simulation_hash();
  for(draw = 0; draw < 2; draw++)
    {
      LevelDraw();
      _require(nd_simulation_hash() == before,
               "paused real LevelDraw preserves actor native clocks registry and hit colors");
      bitmap = gGame.sc.sc_BitmapItems[gGame.sc.sc_curScreen];
      _require(nd_check_event_draw_purity(bitmap, sCamX, sCamY),
               "real deferred EventDraw repeats without advancing source state");
      _present();
      _require(nd_simulation_hash() == before,
               "presentation of actual native painter output preserves simulation");
    }
}


static
u32
_nd_shadow_hash(void)
{
  _require(g_NATIVE_NIBBLE.shadow != NULL, "actual native physical history is live");
  return _nd_hash_bytes(2166136261U,
                        g_NATIVE_NIBBLE.shadow,
                        (NdSource_SHADOW_WORDS * sizeof(*g_NATIVE_NIBBLE.shadow)));
}


static
u32
_nd_high_hash(void)
{
  _require(g_NATIVE_NIBBLE.high != NULL, "actual native HIGH4 history is live");
  return _nd_hash_bytes(2166136261U,
                        g_NATIVE_NIBBLE.high,
                        (NativeNibble_HIGH_WORDS * sizeof(*g_NATIVE_NIBBLE.high)));
}


// Both dirty-page prefixes, counts and epochs live in the prepared atlas owner.
// Hash that entire owner except the two physical pixel planes changed on close.
// Target addresses are 32-bit integers so disjoint owner comparisons are defined.
static
u32
_nd_modal_metadata_hash(void)
{
  u32 hash = 2166136261U;
  u32 low = (u32)g_NATIVE_NIBBLE.shadow;
  u32 high = (u32)g_NATIVE_NIBBLE.high;
  u32 address;
  u32 offset;

  assert(g_NATIVE_ATLAS_USED <= LEVEL_ATLAS_CAPACITY_BYTES);
  for(offset = 0U; offset < g_NATIVE_ATLAS_USED; offset++)
    {
      address = ((u32)g_LEVEL_ATLAS_OWNER + offset);
      if(((address >= low) &&
          (address < (low + (NdSource_SHADOW_WORDS * sizeof(u16))))) ||
         ((address >= high) &&
          (address < (high + (NativeNibble_HIGH_WORDS * sizeof(u16))))))
        continue;
      hash = ((hash ^ g_LEVEL_ATLAS_OWNER[offset]) * 16777619U);
    }

  return hash;
}


// Original4:1a1d closes the modal with two ordered physical copies. Resolve each
// final word back into the pre-close owner, including a second-copy source that
// the first copy already replaced. No production helper or snapshot is reused.
static
u32
_nd_modal_expected_hash(const u16 *words_, u32 count_, u32 p_, u32 q_)
{
  u32 hash = 2166136261U;
  u32 distance = (0x4590U - p_);
  u32 wrapped = (0x3abcU - distance);
  u32 second = ((q_ + distance) + 1U);
  u32 source;
  u32 address;
  u16 value;

  assert((words_ != NULL) && (p_ >= 0x0ad4U) && (p_ <= 0x4590U));
  assert((q_ == p_) || (q_ == (p_ + 0x3abcU)));
  for(address = 0U; address < count_; address++)
    {
      source = address;
      if((wrapped > 0U) && (address >= second) &&
         (address < (second + wrapped)))
        source = (0x0ad5U + (address - second));
      if((distance > 0U) && (source >= q_) &&
         (source <= (q_ + distance)))
        source = ((p_ + 0x7578U) + (source - q_));
      assert(source < count_);
      value = words_[source];
      hash = _nd_hash_bytes(hash, &value, sizeof(value));
    }

  return hash;
}


static
void
_nd_check_pause_modal_owner(void)
{
  const IndexedCelBank *overlay;
  IndexedCelMember member;
  IndexedCelLayer layer;
  const u8 *tail = (g_LEVEL_ATLAS_OWNER + g_NATIVE_ATLAS_USED);
  const u8 *end = (g_LEVEL_ATLAS_OWNER + LEVEL_ATLAS_CAPACITY_BYTES);
  u32 history;
  u32 history_high;
  u32 before;
  u32 generation;
  u32 expected_low;
  u32 expected_high;
  u32 nibble_state;
  u32 metadata;
  u32 index;
  int draw;

  _require(GameHasResidentGameplay() && (GameGameplayState() == GS_LEVEL),
           "modal regression uses the real resident WORLD palette and close context");
  _event_smoke_pause();
  history = _nd_shadow_hash();
  history_high = _nd_high_hash();

  _require(LevelModalScreenStorageCapacity() != 0U,
           "resident native history exposes an exclusive modal atlas tail");
  _require(GameOptionsEnter() >= 0,
           "real game options establishes the live WORLD modal context");
  overlay = MenuLoadIndexedOverlay("Jazz/controls-overlay.bin");
  _require((overlay != NULL) && (overlay->bytes != NULL) &&
           (overlay->members == 1U) &&
           (overlay->size <= LevelModalScreenStorageCapacity()),
           "actual indexed controls overlay fits outside retained native history");
  _require((overlay->bytes >= tail) && (overlay->bytes <= end) &&
           (overlay->size <= (u32)(end - overlay->bytes)),
           "real modal bank belongs wholly to the live native atlas tail");
  _require((indexed_cel_member(overlay, &member, 0U) == IndexedCelStatus_OK) &&
           (member.bytes >= overlay->bytes) &&
           ((member.bytes + member.size) <= (overlay->bytes + overlay->size)),
           "real controls overlay member borrows its complete resident modal bank");
  for(index = 0U; index < member.layer_count; index++)
    {
      _require(indexed_cel_layer(&member, &layer, index) == IndexedCelStatus_OK,
               "real controls overlay retains every indexed layer");
      _require(((const u8 *)layer.cel >= overlay->bytes) &&
               (((const u8 *)layer.cel + sizeof(*layer.cel)) <=
                (overlay->bytes + overlay->size)) &&
               (layer.pdat >= overlay->bytes) &&
               ((layer.pdat + layer.pdat_bytes) <= (overlay->bytes + overlay->size)),
               "every modal CCB and source payload belongs to the live atlas tail");
    }

  generation = overlay->generation;
  _require((_nd_shadow_hash() == history) && (_nd_high_hash() == history_high),
           "loading the actual indexed overlay preserves complete LOW4 and HIGH4 history");
  gGame.state = GS_GAMEOPTIONS;
  before = nd_simulation_hash();
  for(draw = 0; draw < 2; draw++)
    {
      LevelDraw();
      _require(nd_simulation_hash() == before,
               "actual paused LevelDraw preserves native source simulation and pause state");
      GameOptionsUpdate();
      _present();
      _require(nd_simulation_hash() == before,
               "presenting actual paused native output preserves simulation and pause state");
      _require((overlay->generation == generation) &&
               (overlay->bytes == tail) && (_nd_shadow_hash() == history) &&
               (_nd_high_hash() == history_high),
               "paused native draws preserve the borrowed modal lifetime and history");
    }

  expected_low = _nd_modal_expected_hash(g_NATIVE_NIBBLE.shadow,
                                         NdSource_SHADOW_WORDS,
                                         (u32)g_EVENT_VGA_RING,
                                         EventNativePageOrigin());
  expected_high = _nd_modal_expected_hash(g_NATIVE_NIBBLE.high,
                                          NativeNibble_HIGH_WORDS,
                                          (u32)g_EVENT_VGA_RING,
                                          EventNativePageOrigin());
  nibble_state = _nd_hash_bytes(2166136261U, &g_NATIVE_NIBBLE, sizeof(g_NATIVE_NIBBLE));
  metadata = _nd_modal_metadata_hash();
  gGame.state = GS_LEVEL;

  GameOptionsExit();
  _require((overlay->bytes == NULL) && (overlay->size == 0U) &&
           (overlay->members == 0U),
           "production menu close expires every borrowed modal bank view");
  _require((_nd_shadow_hash() == expected_low) &&
           (_nd_high_hash() == expected_high),
           "modal close copies exact ordered canonical LOW4 and HIGH4 through inclusive BB08");
  _require((nd_simulation_hash() == before) &&
           (_nd_hash_bytes(2166136261U, &g_NATIVE_NIBBLE, sizeof(g_NATIVE_NIBBLE)) ==
            nibble_state),
           "modal close preserves paused simulation and native history phase metadata");
  _require(_nd_modal_metadata_hash() == metadata,
           "modal close preserves both old dirty queues, counts, epochs and retained atlas metadata");

  _event_smoke_resume();
}


static
void
_nd_check_source_level(int level_)
{
  int source;
  int phase;
  int count;
  s32 camera_x;
  s32 camera_y;

  gGame.state = GS_LEVEL;
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  _require(LevelEnter(level_) >= 0, "actual .004 source scene load");
  // This driver enters Level directly, so mirror the shell's resident-owner bind.
  g_RESIDENT_GAME = GS_LEVEL;
  source = _nd_check_source_population(kLevelTable[level_].level, &count);
  _require(EventHasNativePainter() && (g_EVENT_NATIVE_TICK == 0U),
           "cold source eligibility is cached before any native simulation tick");
  sCamX = ((((source % gLevel.lw) * TILE_SIZE) - NdSource_CAMERA_LEFT_PX) & ~3);
  sCamY = ((((source / gLevel.lw) + 1) * TILE_SIZE) - NdSource_CAMERA_TOP_PX);
  LevelClampCamera();
  camera_x = sCamX;
  camera_y = sCamY;
  for(phase = 0; phase < NdSource_PHASES; phase++)
    _nd_check_source_phase(source, (camera_x + phase), camera_y);
  _nd_check_pause_modal_owner();

  kprintf("SMOKE native deferred source world=%d part=%d authored42=%d\n",
          kLevelTable[level_].world,
          kLevelTable[level_].level,
          count);
  kprintf("SMOKE native deferred source phases=%d paused draws PASS\n",
          NdSource_PHASES);
  LevelExit();
  g_RESIDENT_GAME = -1;
}


static
void
_check_native_deferred_sources(void)
{
  int level;
  int scenes = 0;

  player_begin_run();
  for(level = 0; level < LEVEL_COUNT; level++)
    {
      if((kLevelTable[level].world != NdSource_WORLD) ||
         (kLevelTable[level].level >= NdSource_PARTS))
        continue;
      _nd_check_source_level(level);
      scenes++;
    }

  _require(scenes == NdSource_PARTS, "both actual .004 level-table entries were exercised");
  gGame.state = GS_MENU;
  gGame.padButtons = 0;
  gGame.padPressed = 0;
}


#endif

#endif
