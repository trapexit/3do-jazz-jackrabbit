// Instruction/data oracles for FILE0001.EXE SHA256
// 928d2623282f7ddecb61946600dcdcc9e128beecb734233e8d38940992298078.
// Included after the real level/pickup implementations and _require declaration.
// Actors enter through raw4 construction; only observer copies are boundary-seeded.

#include "../../src/native_actor.h"

enum
  {
    NaSmoke_MOVE = 4,
    NaSmoke_LEFT = 5,
    NaSmoke_RIGHT = 6,
    NaSmoke_FRAME = 7,
    NaSmoke_MAG = 8,
    NaSmoke_PERIOD = 13,
    NaSmoke_FIRE = 14,
    NaSmoke_SPEED = 15,
    NaSmoke_COUNTER = 16,
    NaSmoke_ID = 20,
    NaSmoke_A = 22,
    NaSmoke_B = 23,
    NaSmoke_SIZE = 24,
    NaSmoke_PIECES = 25,
    NaSmoke_ANGLE = 26,
    NaSmoke_NODE = 27,
    NaSmoke_FINE = 28,
    NaSmoke_NEGATIVE = 255,
    NaSmoke_BLOCK_ANIM = 128,
    NaSmoke_BLOCK_SPRITE = 254,
    NaSmoke_BLOCK_WIDTH = 8,
    NaSmoke_SPAWN_X = 320,
    NaSmoke_SPAWN_Y = 320,
    NaSmoke_HOME_X = 80,
    NaSmoke_HOME_Y = 320,
    NaSmoke_CELL = 10,
    NaSmoke_LEVEL_ZERO = 0,
    NaSmoke_LEVEL_SIDEKICK = 4,
    NaSmoke_LEVEL_PATH = 6,
    NaSmoke_LEVEL_PAINTER = 11,
    NaSmoke_LEVEL_CHAIN_PATH = 14,
    NaSmoke_LEVEL_LAUNCH = 18,
    NaSmoke_LEVEL_FALL_PLATFORM = 23,
    NaSmoke_LEVEL_FALL = 25,
    NaSmoke_LEVEL_SEEK = 28,
    NaSmoke_LEVEL_PATH_HEADER = 30,
    NaSmoke_LEVEL_TURTLE = 35,
    NaSmoke_LEVEL_VERTICAL = 37,
    NaSmoke_LEVEL_SHOOTER = 47,
    NaSmoke_LEVEL_PHASE = 49,
    NaSmoke_LEVEL_SIGNED = 65,
    NaSmoke_LEVEL_WATER = 70
  };

typedef struct NaSmokePhase
{
  u16 tick;
  u16 x;
  u16 y;
  u8  fine;
} NaSmokePhase;

// Original11 sine words and8:059b, including negative IDIV truncation and raw27.
static const NaSmokePhase g_NA_SMOKE_PHASE[] =
  {
    { 0, 100, 500, 0 },
    { 1, 99, 501, 0 },
    { 64, 64, 549, 1 },
    { 65535, 100, 499, 2 }
  };


static
void
_na_smoke_geometry(const NativeActor *actor_, NativeActorStep *step_)
{
  const u8 *info;
  EventFrameRef frame;
  IndexedCelMember member;
  IndexedCelStatus status;
  u16 animation = (((s8)actor_->record[NaSmoke_MAG] < 0) ? actor_->record[NaSmoke_LEFT] :
                                                                       actor_->record[NaSmoke_RIGHT]);
  int length = EventAnimLength(animation);

  if(animation == NaSmoke_BLOCK_ANIM)
    {
      _require((actor_->record[NaSmoke_MOVE] == 21) && (length == 1) &&
               (EventAnimInfo(animation) == NULL),
               "code-defined block128 has no invented serialized AINF metadata");
      _require(EventAnimFrame(animation, 0, &frame) && (frame.sprite == NaSmoke_BLOCK_SPRITE) &&
               (frame.ox == 0) && (frame.oy == 0), "original block128 resolves code-defined sprite254");
      step_->width = NaSmoke_BLOCK_WIDTH;
      // Original1:1df8 leaves AINF128[5] undefined; movement21 never reads it.
      // Keep the observer's zero-fill, not an invented block field5 operand.
      return;
    }

  info = EventAnimInfo(animation);
  _require((info != NULL) && (length > 0), "native vector uses actual animation metadata");
  _require(EventAnimFrame(animation, (u8)(actor_->record[NaSmoke_FRAME] % length), &frame),
           "native vector resolves actual current frame");
  status = EventSpriteMember(frame.sprite, &member);
  if(frame.sprite == NaSmoke_NEGATIVE)
    _require(status == IndexedCelStatus_ABSENT,
             "original invisible sprite255 has no CEL payload");
  else
    {
      _require(status == IndexedCelStatus_OK,
               "native vector uses actual current sprite geometry");
      step_->width = (u8)(member.width / 4);
    }

  step_->animation_field5 = (s8)info[5];
}


static
void
_na_smoke_context(const NativeActor *actor_, u8 slot_, NativeActorStep *step_)
{
  const EventTypeRec *definition = &sTypes[actor_->record[NaSmoke_ID]];

  memset(step_, 0, sizeof(*step_));
  _na_smoke_geometry(actor_, step_);
  step_->player_x = (s16)actor_->x;
  step_->player_y = (s16)actor_->y;
  step_->water_y = (s16)FIXTOI(gLevel.waterY);
  step_->native_slot = slot_;
  step_->definition_magnitude = definition->magnitude;
  step_->definition_rearm = (u8)definition->multiB;
  step_->definition_period = definition->bulletPeriod;
}


static
u8
_na_smoke_spawn(u32 type_, NativeActor *actor_, NativeActorStep *step_)
{
  u8 occupied[MAX_EVENT_CHILDREN];
  NativeActor observed;
  u32 slot;
  int found = -1;

  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    occupied[slot] = (u8)EventReadNative(slot, &observed);
  _require(EventSpawnTemplate(type_, NaSmoke_SPAWN_X, NaSmoke_SPAWN_Y, -1),
           "native vector enters actual raw4 constructor and shared48 owner");
  for(slot = 0; slot < MAX_EVENT_CHILDREN; slot++)
    {
      if(!occupied[slot] && EventReadNative(slot, &observed))
        {
          _require(found < 0, "raw4 constructor creates exactly one ordinary native slot");
          found = (int)slot;
          *actor_ = observed;
        }
    }

  _require(found >= 0, "native observer sees newly occupied ordinary slot");
  _na_smoke_context(actor_, (u8)found, step_);
  _require((actor_->record[NaSmoke_ID] == found) &&
           (actor_->record[NaSmoke_FRAME] == 0) &&
           (actor_->record[NaSmoke_MAG] == NaSmoke_NEGATIVE),
           "9:0233 raw4 identity is slot, frame is zero, supplied magnitude survives");
  _require((actor_->home_x == NaSmoke_HOME_X) && (actor_->home_y == NaSmoke_HOME_Y) &&
           (actor_->x == NaSmoke_HOME_X) &&
           (actor_->cell_x == NaSmoke_CELL) && (actor_->cell_y == NaSmoke_CELL),
           "9:0249 constructor preserves quarter-X/grid-top anchors and derived cell");
  // Block128 has no defined AINF[5]; do not infer its raw4 Y from the observer's zero-fill.
  if(actor_->record[NaSmoke_MOVE] != 21)
    _require(actor_->y == ((NaSmoke_HOME_Y + TILE_SIZE) - step_->animation_field5),
             "non-block raw4 Y subtracts the loaded signed AINF[5] operand");
  return (u8)found;
}


static
int
_na_smoke_tick(NativeActor *actor_, const NativeActorStep *step_, u8 *fine_)
{
  actor_->record[NaSmoke_COUNTER] = (u8)(actor_->record[NaSmoke_COUNTER] + 1U);
  return native_actor_move(actor_, step_, fine_);
}


static
void
_na_smoke_zero_and_support(void)
{
  NativeActor actor;
  NativeActor before;
  NativeActorStep step;
  u8 fine;

  _require(LevelEnter(NaSmoke_LEVEL_ZERO) >= 0, "native vectors load actual LEVEL0.000");
  _na_smoke_spawn(1U, &actor, &step);
  actor.x = 65535U;
  step.player_x = 0;
  _require(!_na_smoke_tick(&actor, &step, &fine) && (actor.x == 65535U) &&
           (actor.record[NaSmoke_MAG] == 1), "movement0 compares signed native left words");
  step.player_x = -1;
  _na_smoke_tick(&actor, &step, &fine);
  _require(actor.record[NaSmoke_MAG] == 0, "movement0 preserves exact-equality zero heading");
  _na_smoke_spawn(15U, &actor, &step);
  before = actor;
  before.record[NaSmoke_COUNTER] = (u8)(before.record[NaSmoke_COUNTER] + 1U);
  _na_smoke_tick(&actor, &step, &fine);
  _require(memcmp(&actor, &before, NATIVE_ACTOR_FIELD_BYTES) == 0, "movement21 has no actor mutation");
  _na_smoke_spawn(21U, &actor, &step);
  actor.record[NaSmoke_B] = 1;
  _na_smoke_tick(&actor, &step, &fine);
  _require(actor.record[NaSmoke_LEFT] == 33, "movement26 selects raw22 when raw23 equals1");
  actor.record[NaSmoke_B] = 0;
  _na_smoke_tick(&actor, &step, &fine);
  _require(actor.record[NaSmoke_LEFT] == 32, "movement26 otherwise copies right animation");
  _na_smoke_spawn(2U, &actor, &step);
  _require((step.width == 17) && (step.animation_field5 == 50),
           "LEVEL0.000 walker current SPRITE width and signed AINF[5]");
  // Authored masks: left quarter80 at Y71 is clear, at Y96 is solid.
  _require(!LevelIsSolid(&gLevel, 320, 71) && LevelIsSolid(&gLevel, 320, 96),
           "native supported-walker authored side/foot samples");
  actor.x = 81;
  actor.y = 44;
  actor.record[NaSmoke_COUNTER] = actor.record[NaSmoke_SPEED];
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 80) && (actor.y == 44) &&
           (actor.record[NaSmoke_MAG] == NaSmoke_NEGATIVE), "movement2 takes one supported quarter step");
  LevelExit();
}


static
void
_na_smoke_path_and_drift(void)
{
  NativeActor source;
  NativeActor actor;
  NativeActorStep step;
  u8 slot;
  u8 fine;

  _require(LevelEnter(NaSmoke_LEVEL_PATH) >= 0, "native vectors load actual LEVEL0.002");
  slot = _na_smoke_spawn(4U, &source, &step);
  _require((source.record[NaSmoke_MOVE] == 6) && (EventPathLen(0) == 147) &&
           ((s8)EventPath(0)[1] == 37) && ((s8)EventPath(0)[3] == 36),
           "PTHS retains original full signed quarter-X bytes beyond31");
  actor = source;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.record[NaSmoke_NODE] == 2) && (actor.x == 116) && (actor.y == 340) &&
           (actor.record[NaSmoke_COUNTER] == 0) && (actor.record[NaSmoke_MAG] == 1),
           "movement6 invalid initial node forces second original point before cadence");
  actor = source;
  actor.record[NaSmoke_NODE] = 146;
  actor.record[NaSmoke_COUNTER] = actor.record[NaSmoke_SPEED];
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.record[NaSmoke_NODE] == 147) && (actor.x == 116) && (actor.y == 339),
           "movement6 includes native endpoint147, not zero-based point146 twice");
  actor.record[NaSmoke_COUNTER] = actor.record[NaSmoke_SPEED];
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.record[NaSmoke_NODE] == 2) && (actor.y == 340), "movement6 endpoint wraps to native2");
  actor = source;
  actor.x = 116;
  actor.record[NaSmoke_MAG] = 241;
  _na_smoke_context(&actor, slot, &step);
  _na_smoke_tick(&actor, &step, &fine);
  _require(actor.record[NaSmoke_MAG] == 241, "movement6 equal-X sample preserves full magnitude");
  _na_smoke_spawn(2U, &actor, &step);
  _require((step.width == 8) && (step.animation_field5 == 38),
           "LEVEL0.002 movement4 source SPRITE width and signed AINF[5]");
  actor.x = 8;
  actor.y = 16;
  actor.record[NaSmoke_A] = 1;
  actor.record[NaSmoke_COUNTER] = 0;
  step.gate = 1;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 7) && (actor.y == 18) && (actor.record[NaSmoke_A] == 2) &&
           (actor.record[NaSmoke_COUNTER] == 1), "movement4 falling prefix runs on non-due tick");
  step.gate = 0;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 7) && (actor.y == 20), "movement4 only first falling stage drifts X");
  _na_smoke_spawn(1U, &actor, &step);
  actor.x = 500;
  actor.record[NaSmoke_MAG] = 241;
  actor.record[NaSmoke_SPEED] = 0;
  step.camera_x = 500;
  _na_smoke_tick(&actor, &step, &fine);
  _require(actor.x == 485, "movement16 uses full signed magnitude minus15 without clamp");
  actor.x = 658;
  actor.record[NaSmoke_MAG] = 1;
  _require(!_na_smoke_tick(&actor, &step, &fine) && (actor.x == 659),
           "movement16 right bound is inclusive camera+159");
  _require(_na_smoke_tick(&actor, &step, &fine) && (actor.x == 660),
           "movement16 releases only beyond right bound after movement");
  actor.x = 421;
  actor.record[NaSmoke_MAG] = NaSmoke_NEGATIVE;
  _require(!_na_smoke_tick(&actor, &step, &fine) && (actor.x == 420),
           "movement16 left bound keeps X+80 equal camera");
  _require(_na_smoke_tick(&actor, &step, &fine) && (actor.x == 419),
           "movement16 left bound releases strict less-than");
  actor.x = 500;
  actor.record[NaSmoke_SPEED] = NaSmoke_NEGATIVE;
  actor.record[NaSmoke_COUNTER] = NaSmoke_NEGATIVE;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 500) && (actor.record[NaSmoke_COUNTER] == 0),
           "wrapping byte255 counter is not an unbounded cadence accumulator");
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 500) && (actor.record[NaSmoke_COUNTER] == 1),
           "raw speed255 never becomes due");
  LevelExit();
}


static
void
_na_smoke_path_seven(void)
{
  NativeActor actor;
  NativeActorStep step;
  u8 fine;

  _require(LevelEnter(NaSmoke_LEVEL_CHAIN_PATH) >= 0, "native vectors load actual LEVEL0.005");
  _na_smoke_spawn(28U, &actor, &step);
  _require((actor.record[NaSmoke_B] == 10) && (actor.record[NaSmoke_SIZE] == 3) &&
           (actor.record[NaSmoke_PIECES] == 2) && (actor.record[NaSmoke_ANGLE] == 1),
           "movement7 retains body count, tail/body animations and node spacing");
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.record[NaSmoke_NODE] == 1) && (actor.x == 84) && (actor.y == 342),
           "movement7 due startup uses native1, unlike movement6");
  LevelExit();
  _require(LevelEnter(NaSmoke_LEVEL_PATH_HEADER) >= 0, "native vectors load actual LEVEL0.012");
  _na_smoke_spawn(6U, &actor, &step);
  _require(EventPathLen(0) == 104, "original LEVEL0.012 path header is104");
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.record[NaSmoke_NODE] == 0) && (actor.x == 80) && (actor.y == 424) &&
           (actor.record[NaSmoke_COUNTER] == 1), "movement7 non-due node0 samples raw header104");
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.record[NaSmoke_NODE] == 1) && (actor.x == 85) && (actor.y == 338),
           "movement7 next due tick reaches first coordinate pair");
  actor.record[NaSmoke_NODE] = 103;
  actor.record[NaSmoke_COUNTER] = actor.record[NaSmoke_SPEED];
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.record[NaSmoke_NODE] == 2) && (actor.x == 84) && (actor.y == 339),
           "movement7 excludes native endpoint104 and wraps to2");
  LevelExit();
}


static
void
_na_smoke_seek_and_fall(void)
{
  NativeActor actor;
  NativeActorStep step;
  u8 fine;

  _require(LevelEnter(NaSmoke_LEVEL_SEEK) >= 0, "native vectors load actual LEVEL0.011");
  _na_smoke_spawn(6U, &actor, &step);
  _require((step.width == 13) && (step.animation_field5 == 30),
           "movement3 current original SPRITE width and signed AINF[5]");
  actor.x = 56;
  actor.y = 386;
  step.player_x = 46;
  actor.record[NaSmoke_MAG] = 241;
  actor.record[NaSmoke_COUNTER] = actor.record[NaSmoke_SPEED];
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 56) && (actor.record[NaSmoke_MAG] == 241),
           "movement3 equality at player+10 is inside deadband and preserves magnitude");
  step.player_x = 45;
  actor.record[NaSmoke_COUNTER] = actor.record[NaSmoke_SPEED];
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 55) && (actor.record[NaSmoke_MAG] == NaSmoke_NEGATIVE),
           "movement3 uses native left-origin wall and support samples");
  actor.x = 680;
  actor.y = 34;
  step.player_x = 0;
  actor.record[NaSmoke_MAG] = 241;
  actor.record[NaSmoke_COUNTER] = actor.record[NaSmoke_SPEED];
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 680) && (actor.record[NaSmoke_MAG] == 241),
           "movement3 cannot invent a facing change when support or wall blocks movement");
  LevelExit();
  _require(LevelEnter(NaSmoke_LEVEL_FALL) >= 0, "native vectors load actual LEVEL0.010");
  _na_smoke_spawn(24U, &actor, &step);
  _require((step.width == 1) && (step.animation_field5 == 3),
           "movement11 original tiny SPRITE width and signed AINF[5]");
  actor.x = 8;
  actor.y = 61;
  actor.record[NaSmoke_SPEED] = NaSmoke_NEGATIVE;
  actor.record[NaSmoke_COUNTER] = 200;
  actor.record[NaSmoke_A] = 200;
  step.gate = 0;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.y == 62) && (actor.record[NaSmoke_A] == 1) &&
           (actor.record[NaSmoke_COUNTER] == 201), "movement11 overwrites velocity and ignores cadence");
  actor.y = 61;
  step.gate = 1;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.y == 63) && (actor.record[NaSmoke_A] == 2), "movement11 acceleration gate yields two pixels");
  actor.x = 200;
  actor.y = 57;
  actor.record[NaSmoke_MAG] = 241;
  step.player_x = 0;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.y == 59) && (actor.record[NaSmoke_A] == 0) &&
           (actor.record[NaSmoke_MAG] == 241), "movement11 landing keeps penetration and defers facing update");
  actor.y = 61;
  step.player_x = 200;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.y == 61) && (actor.record[NaSmoke_MAG] == 0), "movement11 initially blocked feet face exact equality");
  LevelExit();
}


static
void
_na_smoke_signed_horizontal(void)
{
  NativeActor actor;
  NativeActorStep step;
  IndexedCelMember member;
  u8 slot;
  u8 fine;

  _require(LevelEnter(NaSmoke_LEVEL_SIGNED) >= 0, "native vectors load actual LEVEL0.036");
  slot = _na_smoke_spawn(6U, &actor, &step);
  actor.record[NaSmoke_MAG] = 241;
  _na_smoke_context(&actor, slot, &step);
  // LEVEL0.036 type6 selects AINF3: raw[5]=0, frame0=SPRITE189 (32x18).
  // Original1:1e3b loads field5=31;9:027b..0288 constructs Y=320+32-31=321.
  _require((step.width == 8) && (step.animation_field5 == 31) && (actor.y == 321),
           "negative non255 actor uses original SPRITE width and zero-normalized AINF[5]");
  _require((EventSpriteMember(189, &member) == IndexedCelStatus_OK) &&
           (member.height == 18),
           "SPRITE189 actual height18 is distinct from loaded AINF[5]31");
  // Original8:4fd7..4fe1 probes Y64+(31>>1)=79, not raw-zero Y64.
  // Original9:0002 selects mask[tile*8+((79&31)>>2)] and bit(quarterX&7).
  _require((gLevel.mask[251] == 0) && (gLevel.mask[499] == 0) &&
           (gLevel.mask[3] == 0) && (gLevel.mask[539] == 255),
           "LEVEL0.036 original row3 mask bytes for tiles31,62,0,67");
  _require(!LevelIsSolid(&gLevel, 68, 79) && !LevelIsSolid(&gLevel, 32, 79) &&
           !LevelIsSolid(&gLevel, 7876, 79) && LevelIsSolid(&gLevel, 612, 79),
           "movement12 loaded-field5 probes17,8,1969,153 preserve clear,clear,clear,wall");
  actor.x = 8;
  actor.y = 64;
  actor.record[NaSmoke_COUNTER] = actor.record[NaSmoke_SPEED];
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 9) && (actor.record[NaSmoke_MAG] == 241),
           "movement12 negative magnitude241 still selects right motion branch");
  actor.x = 65535U;
  actor.record[NaSmoke_COUNTER] = actor.record[NaSmoke_SPEED];
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 0) && (actor.record[NaSmoke_MAG] == 241),
           "movement12 wraps probe and word additions before signed boundary comparison");
  actor.x = 1960;
  actor.record[NaSmoke_COUNTER] = actor.record[NaSmoke_SPEED];
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 1960) && (actor.record[NaSmoke_MAG] == 241),
           "movement12 width-inclusive1967 boundary stops without reversing");
  actor.x = 144;
  actor.record[NaSmoke_COUNTER] = actor.record[NaSmoke_SPEED];
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 144) && (actor.record[NaSmoke_MAG] == NaSmoke_NEGATIVE),
           "movement12 authored right wall reverses without first stepping");
  LevelExit();
}


static
void
_na_smoke_vertical_and_stalker(void)
{
  NativeActor actor;
  NativeActorStep step;
  u8 slot;
  u8 fine;

  _require(LevelEnter(NaSmoke_LEVEL_VERTICAL) >= 0, "native vectors load actual LEVEL0.015");
  _na_smoke_spawn(12U, &actor, &step);
  _require((step.width == 6) && (step.animation_field5 == 24),
           "movement13 real source SPRITE width and signed AINF[5]");
  actor.x = 8;
  actor.y = 40;
  _na_smoke_tick(&actor, &step, &fine);
  _require(actor.y == 39, "movement13 upward probe is X+4 quarters, Y-1");
  actor.y = 1;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.y == 1) && (actor.record[NaSmoke_MAG] == 1), "movement13 upper world bound reverses");
  actor.y = 40;
  actor.record[NaSmoke_MAG] = 241;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.y == 41) && (actor.record[NaSmoke_MAG] == 241), "movement13 only exact255 selects upward branch");
  slot = _na_smoke_spawn(39U, &actor, &step);
  actor.x = 808;
  actor.y = 256;
  actor.record[NaSmoke_MAG] = 241;
  _na_smoke_context(&actor, slot, &step);
  step.player_x = 797;
  step.player_facing = 1;
  actor.record[NaSmoke_COUNTER] = actor.record[NaSmoke_SPEED];
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 808) && (actor.record[NaSmoke_MAG] == 241), "movement35 wrong player facing prevents pursuit");
  step.player_facing = 0;
  actor.record[NaSmoke_COUNTER] = actor.record[NaSmoke_SPEED];
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 807) && (actor.record[NaSmoke_MAG] == NaSmoke_NEGATIVE),
           "movement35 facing-gated supported pursuit sets heading only after movement");
  LevelExit();
}


static
void
_na_smoke_sidekick(void)
{
  NativeActor actor;
  NativeActorStep step;
  u8 fine;

  _require(LevelEnter(NaSmoke_LEVEL_SIDEKICK) >= 0, "native vectors load actual LEVEL0.001");
  _na_smoke_spawn(4U, &actor, &step);
  actor.x = 100;
  actor.y = 500;
  step.player_x = 112;
  step.player_y = 600;
  step.player_facing = 1;
  actor.record[NaSmoke_COUNTER] = actor.record[NaSmoke_SPEED];
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 101) && (actor.y == 501) && (actor.record[NaSmoke_MAG] == 1),
           "movement33 follows from behind player minus11 and adjusts Y only while moving");
  actor.x = 100;
  actor.y = 500;
  step.player_facing = 0;
  actor.record[NaSmoke_COUNTER] = actor.record[NaSmoke_SPEED];
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 100) && (actor.y == 500) && (actor.record[NaSmoke_COUNTER] == 0),
           "movement33 stationary branch still consumes due cadence but does not hover");
  step.player_x = 80;
  step.player_y = 400;
  actor.record[NaSmoke_COUNTER] = actor.record[NaSmoke_SPEED];
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 99) && (actor.y == 499) && (actor.record[NaSmoke_MAG] == NaSmoke_NEGATIVE),
           "movement33 opposite-facing branch uses player plus10 and plus32 Y band");
  LevelExit();
}


static
void
_na_smoke_launcher_and_walker(void)
{
  NativeActor source;
  NativeActor actor;
  NativeActorStep step;
  u8 slot;
  u8 fine;
  int tick;

  _require(LevelEnter(NaSmoke_LEVEL_LAUNCH) >= 0, "native vectors load actual LEVEL0.007");
  slot = _na_smoke_spawn(2U, &source, &step);
  actor = source;
  actor.record[NaSmoke_ID] = 2;
  _na_smoke_context(&actor, slot, &step);
  _require((actor.record[NaSmoke_A] == 10) && (actor.record[NaSmoke_B] == 60) &&
           (step.animation_field5 == 14) && (step.definition_rearm == 60),
           "movement34 real launch/rearm fields and signed AINF[5]");
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.y == 320) && (actor.record[NaSmoke_B] == 59),
           "movement34 initial below-home constructor position clamps to grid-top anchor");
  actor.y = 320;
  actor.record[NaSmoke_ANGLE] = 1;
  actor.record[NaSmoke_B] = 0;
  actor.record[NaSmoke_COUNTER] = actor.record[NaSmoke_SPEED];
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.y == 310) && (actor.record[NaSmoke_MAG] == 246) &&
           (actor.record[NaSmoke_PIECES] == 1) && (actor.record[NaSmoke_ANGLE] == 0),
           "movement34 due armed tick launches signed minus10 and resets gravity phase");
  for(tick = 0; tick < 3; tick++)
    _na_smoke_tick(&actor, &step, &fine);
  _require((actor.y == 281) && (actor.record[NaSmoke_MAG] == 247) &&
           (actor.record[NaSmoke_PIECES] == 4), "movement34 byte gravity increments only every fourth tick");
  actor.y = 319;
  actor.record[NaSmoke_MAG] = 1;
  actor.record[NaSmoke_PIECES] = 3;
  actor.record[NaSmoke_B] = 0;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.y == 320) && (actor.record[NaSmoke_B] == 60) &&
           (actor.record[NaSmoke_ANGLE] == 1), "movement34 landing reloads original immutable rearm byte");
  _na_smoke_spawn(1U, &actor, &step);
  _require((step.width == 11) && (step.animation_field5 == 16),
           "movement36 actual current SPRITE width and signed AINF[5]");
  actor.x = 216;
  actor.y = 48;
  step.player_x = 256;
  actor.record[NaSmoke_COUNTER] = actor.record[NaSmoke_SPEED];
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 215) && (actor.record[NaSmoke_MAG] == 1),
           "movement36 screen bound changes heading but executes old left branch this tick");
  actor.x = 8;
  actor.y = 48;
  actor.record[NaSmoke_A] = 1;
  actor.record[NaSmoke_MAG] = NaSmoke_NEGATIVE;
  actor.record[NaSmoke_COUNTER] = 0;
  step.gate = 1;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 7) && (actor.y == 50) && (actor.record[NaSmoke_A] == 2),
           "movement36 shares pre-cadence falling prefix with movement4");
  LevelExit();
}


static
void
_na_smoke_sine_phase(void)
{
  NativeActor source;
  NativeActor actor;
  NativeActorStep step;
  const NaSmokePhase *expected;
  u8 slot;
  u8 fine;
  u32 index;

  _require(LevelEnter(NaSmoke_LEVEL_PHASE) >= 0, "native vectors load actual LEVEL0.022");
  slot = _na_smoke_spawn(35U, &source, &step);
  _require((source.record[NaSmoke_MOVE] == 31) && (source.record[NaSmoke_A] == 200) &&
           (source.record[NaSmoke_B] == 50) && (source.record[NaSmoke_SIZE] == 2) &&
           (source.record[NaSmoke_PIECES] == 4) && (source.record[NaSmoke_NODE] == 64),
           "EVM3 retains actual unplaced type35 raw27 Y phase64");
  for(index = 0; index < (sizeof(g_NA_SMOKE_PHASE) / sizeof(g_NA_SMOKE_PHASE[0])); index++)
    {
      expected = &g_NA_SMOKE_PHASE[index];
      actor = source;
      actor.home_x = 100;
      actor.home_y = 500;
      actor.x = 100;
      actor.y = 500;
      actor.record[NaSmoke_ID] = 35;
      actor.record[NaSmoke_COUNTER] = 99;
      _na_smoke_context(&actor, slot, &step);
      _require(step.definition_magnitude == -1, "original loader normalizes type35 zero magnitude to255");
      step.tick = expected->tick;
      _na_smoke_tick(&actor, &step, &fine);
      _require((actor.x == expected->x) && (actor.y == expected->y) && (fine == expected->fine) &&
               (actor.record[NaSmoke_FRAME] == fine) && (actor.record[NaSmoke_FINE] == fine) &&
               (actor.record[NaSmoke_COUNTER] == 100),
               "movement31 exact static signed sine, raw27 phase, fine split and16-bit tick oracle");
    }

  _require((native_actor_sin(256U) == 32767) && (native_actor_sin(768U) == -32767) &&
           (native_actor_wave(256U, 8U) == 7) && (native_actor_wave(768U, 8U) == -8) &&
           (native_actor_wave(256U, 32768U) == 0),
           "original sine endpoints and signed doubled-amplitude word wrap");
  LevelExit();
}


static
void
_na_smoke_chain(void)
{
  NativeActor actor;
  NativeActorStep step;
  u8 slot;
  u8 fine;

  _require(LevelEnter(NaSmoke_LEVEL_VERTICAL) >= 0, "native chain vectors load actual LEVEL0.015");
  slot = _na_smoke_spawn(13U, &actor, &step);
  actor.home_x = 100;
  actor.home_y = 500;
  actor.x = 100;
  actor.record[NaSmoke_ID] = 13;
  _na_smoke_context(&actor, slot, &step);
  _require((step.definition_magnitude == 7) && (actor.record[NaSmoke_SIZE] == 5) &&
           (actor.record[NaSmoke_PIECES] == 8), "movement29 original segment count and radial spacing");
  step.tick = 32;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 111) && (actor.y == 500) && (fine == 3),
           "movement29 multiplies clock by8 and uses radius8 times6, not speed division");
  LevelExit();
  _require(LevelEnter(NaSmoke_LEVEL_PATH) >= 0, "native pendulum vectors load actual LEVEL0.002");
  slot = _na_smoke_spawn(11U, &actor, &step);
  actor.home_x = 100;
  actor.home_y = 500;
  actor.x = 100;
  actor.record[NaSmoke_ID] = 11;
  _na_smoke_context(&actor, slot, &step);
  step.tick = 1;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 99) && (actor.y == 535) && (fine == 0),
           "movement30 nested amplitude256 sine gives minus10 phase and negative fine split");
  LevelExit();
}


static
void
_na_smoke_water_and_platform(void)
{
  NativeActor actor;
  NativeActorStep step;
  u8 fine;

  _require(LevelEnter(NaSmoke_LEVEL_TURTLE) >= 0, "native water vectors load actual LEVEL0.014");
  _na_smoke_spawn(1U, &actor, &step);
  _require((step.width == 14) && (step.animation_field5 == 33),
           "movement53 normal SPRITE width and signed AINF[5] precede dry art selection");
  actor.x = 1744;
  actor.y = 383;
  step.water_y = 413;
  actor.record[NaSmoke_COUNTER] = actor.record[NaSmoke_SPEED];
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 1744) && (actor.record[NaSmoke_COUNTER] == 3),
           "movement53 exact surface equality is dry and does not reset due counter");
  step.water_y = 412;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 1743) && (actor.record[NaSmoke_COUNTER] == 0),
           "movement53 submerged authored wall-plus-support patrol uses plus2 midpoint");
  _na_smoke_spawn(26U, &actor, &step);
  _require(step.animation_field5 == 5, "movement27 actual signed AINF[5] operand");
  actor.x = 8;
  actor.y = 16;
  step.camera_y = 0;
  step.water_y = 41;
  step.player_x = 8;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.y == 17) && (actor.record[NaSmoke_MAG] == 0), "movement27 visible clear surface moves one pixel and faces equality");
  step.camera_y = 100;
  _na_smoke_tick(&actor, &step, &fine);
  _require(actor.y == 347, "movement27 off-view surface restores home plus32 minus signed AINF[5]");
  LevelExit();
  _require(LevelEnter(NaSmoke_LEVEL_FALL_PLATFORM) >= 0, "native falling platform vectors load actual LEVEL0.009");
  _na_smoke_spawn(28U, &actor, &step);
  actor.y = 100;
  actor.record[NaSmoke_B] = 59;
  step.ridden = 1;
  step.gate = 1;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.y == 100) && (actor.record[NaSmoke_B] == 60), "movement39 delay equality does not fall until next tick");
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.y == 101) && (actor.record[NaSmoke_SIZE] == 1), "movement39 ridden trigger accelerates gated byte fall speed");
  step.ridden = 0;
  step.player_x = 1000;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.y == 101) && (actor.record[NaSmoke_B] == 0) &&
           (actor.record[NaSmoke_SIZE] == 1), "movement39 leaving range resets delay but retains velocity");
  LevelExit();
}


static
void
_na_smoke_generator_and_bubble(void)
{
  NativeActor actor;
  NativeActor source;
  NativeActorStep step;
  u8 slot;
  u8 fine;

  _require(LevelEnter(NaSmoke_LEVEL_WATER) >= 0, "native vectors load actual LEVEL0.038");
  _na_smoke_spawn(12U, &actor, &step);
  _require(step.animation_field5 == 33, "movement15 real signed AINF[5] operand");
  actor.x = 8;
  actor.y = 31;
  step.player_x = 0;
  step.player_y = 0;
  actor.record[NaSmoke_COUNTER] = actor.record[NaSmoke_SPEED];
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.y == 30) && (actor.record[NaSmoke_MAG] == NaSmoke_NEGATIVE), "movement15 native top pursuit and X+3 upward probe");
  actor.record[NaSmoke_COUNTER] = 0;
  step.player_x = 8;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.y == 30) && (actor.record[NaSmoke_MAG] == 1), "movement15 faces equality even when vertical cadence is not due");
  slot = _na_smoke_spawn(39U, &actor, &step);
  actor.record[NaSmoke_ID] = 39;
  _na_smoke_context(&actor, slot, &step);
  // LEVEL0.038 type39 uses AINF0: raw[5]=0 and frame0=255 (no sprite geometry).
  // Original1:1e3b loads31;9:027b..0288 constructs Y321 even for invisible art.
  _require((step.definition_period == 60) && (step.animation_field5 == 31) &&
           (step.width == 0) && (actor.y == 321),
           "movement57 immutable period and invisible source retain zero-normalized AINF[5]");
  // Original8:61c8..61d3 now sees the existing Y100 seed's bottom131 >= water101.
  actor.y = 100;
  actor.record[NaSmoke_NODE] = 60;
  actor.record[NaSmoke_FIRE] = 17;
  step.water_y = 101;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.y == 100) && (actor.record[NaSmoke_NODE] == 61) &&
           (actor.record[NaSmoke_FIRE] == 0),
           "movement57 loaded field5 enters original Y100 window despite gate0");
  // Preserve both signed water boundaries:69+31=100 <101;70+31=101.
  actor.y = 69;
  actor.record[NaSmoke_NODE] = 60;
  actor.record[NaSmoke_FIRE] = 17;
  step.water_y = 101;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.y == 69) && (actor.record[NaSmoke_NODE] == 60) &&
           (actor.record[NaSmoke_FIRE] == 0),
           "movement57 bottom100 above water101 freezes firing window");
  actor.y = 70;
  step.gate = 1;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.y == 70) && (actor.record[NaSmoke_NODE] == 61) &&
           (actor.record[NaSmoke_FIRE] == 62),
           "movement57 bottom101 equality activates next-pass period plus2 firing");
  actor.record[NaSmoke_NODE] = 70;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.y == 70) && (actor.record[NaSmoke_NODE] == 0) &&
           (actor.record[NaSmoke_FIRE] == 62),
           "movement57 window uses unsigned immutable period plus raw22");
  slot = _na_smoke_spawn(18U, &source, &step);
  actor = source;
  actor.x = 8;
  actor.y = 65;
  step.tick = (u16)(12 - (slot * 8));
  step.water_y = 64;
  _require(!_na_smoke_tick(&actor, &step, &fine) && (actor.y == 64) &&
           (actor.home_x == 32) && (actor.x == 9) && (fine == 3),
           "movement58 retains pixel anchor and computed sine fine phase at slot-cancelled angle256");
  actor = source;
  actor.x = 8;
  actor.y = 65;
  step.water_y = 65;
  _require(_na_smoke_tick(&actor, &step, &fine) && (actor.y == 64), "movement58 retires only after rising strictly above surface");
  actor = source;
  actor.record[NaSmoke_A] = 1;
  actor.home_x = 2273;
  actor.x = 568;
  actor.y = 2;
  step.water_y = 0;
  _require(_na_smoke_tick(&actor, &step, &fine) && (actor.y == 2), "movement58 three authored blocked samples request release without Y advance");
  actor = source;
  actor.record[NaSmoke_A] = 1;
  actor.home_x = 2272;
  actor.x = 568;
  actor.y = 2;
  _require(!_na_smoke_tick(&actor, &step, &fine) && (actor.home_x == 2271) &&
           (actor.y == 1) && (actor.record[NaSmoke_MAG] == NaSmoke_NEGATIVE),
           "movement58 escapes authored left boundary by one PIXEL of anchor, not one quarter");
  LevelExit();
}


static
void
_na_smoke_shooter_and_painter(void)
{
  NativeActor actor;
  NativeActor before;
  NativeActorStep step;
  u8 fine;

  _require(LevelEnter(NaSmoke_LEVEL_SHOOTER) >= 0, "native vectors load actual LEVEL3.020");
  _na_smoke_spawn(20U, &actor, &step);
  actor.x = 100;
  actor.y = 320;
  actor.record[NaSmoke_MAG] = 241;
  actor.record[NaSmoke_FIRE] = 5;
  actor.record[NaSmoke_PERIOD] = 7;
  actor.record[NaSmoke_COUNTER] = actor.record[NaSmoke_SPEED];
  step.player_x = 99;
  step.player_y = -100;
  _na_smoke_tick(&actor, &step, &fine);
  _require((actor.x == 85) && (actor.record[NaSmoke_MAG] == 241) &&
           (actor.record[NaSmoke_FIRE] == 6), "movement8 real below-player aim preserves signed minus15 drift and firing counter");
  actor.record[NaSmoke_FIRE] = NaSmoke_NEGATIVE;
  actor.record[NaSmoke_PERIOD] = NaSmoke_NEGATIVE;
  actor.record[NaSmoke_COUNTER] = 0;
  _na_smoke_tick(&actor, &step, &fine);
  _require(actor.record[NaSmoke_FIRE] == 0, "movement8 own firing byte wraps255 to zero before period comparison");
  LevelExit();
  _require(LevelEnter(NaSmoke_LEVEL_PAINTER) >= 0, "native vectors load actual LEVEL0.004");
  _na_smoke_spawn(33U, &actor, &step);
  before = actor;
  before.record[NaSmoke_COUNTER] = (u8)(before.record[NaSmoke_COUNTER] + 1U);
  _na_smoke_tick(&actor, &step, &fine);
  _require(memcmp(&actor, &before, NATIVE_ACTOR_FIELD_BYTES) == 0, "movement42 special painter does not mutate actor state");
  LevelExit();
}


// Original LEVEL0.020, BULT9 raw4 template119. Mask coordinates are in
// quarter-X and pixel-Y; all four vectors use this world's unmodified map.
static void
_na_smoke_bouncing_shot(void)
{
  NativeActor copy;
  NativeActorStep step;
  NativeActor *actor;
  u32 frame;
  u32 home;
  u32 slot;
  u32 old_rng;
  int old_half;

  _require(LevelEnter(46) >= 0, "movement50 loads real LEVEL0.020");
  slot = _na_smoke_spawn(119, &copy, &step);
  actor = &g_EVENT_ACTORS[slot];
  _require(actor->record[4] == 50 && actor->record[28] == 8 &&
           actor->record[20] == slot && g_EVENT_TEMPLATE_TYPE[slot] == 119,
           "BULT9 child retains authored template119 separately from its dynamic slot byte");
  old_rng = g_NATIVE_RANDOM;
  old_half = g_EVENT_NATIVE_HALF;
  native_actor_random_reset(0x12345678U);
  level_set_shake(42, 43);
  actor->x = 12; actor->y = 100;
  g_EVENT_NATIVE_HALF = 0;
  _native_step(slot, 0, 0);
  _require(actor->x == 11 && actor->y == 92 && actor->record[27] == 1 &&
           actor->record[26] == 248 && actor->record[22] == 248 &&
           g_EVENT_CHILD_OWNER[slot] == 1 && g_CAMERA_IMPULSE_X == 42 &&
           g_CAMERA_IMPULSE_Y == 43 && g_NATIVE_RANDOM == 0x12345678U,
           "movement50 clear left launch seeds signed velocity and leaves both impulses");

  actor->x = 12; actor->y = 184; actor->record[8] = 1; actor->record[22] = 8;
  g_EVENT_NATIVE_HALF = 1;
  _native_step(slot, 0, 0);
  _require(actor->x == 14 && actor->y == 192 && actor->record[26] == 249 &&
           actor->record[22] == 249 && actor->record[25] == 1 &&
           g_EVENT_CHILD_OWNER[slot] == 1 && g_CAMERA_IMPULSE_X == 42 &&
           g_CAMERA_IMPULSE_Y == 5 && g_NATIVE_RANDOM == 0xcb5b9059U,
           "movement50 floor bounces at capped speed8 without rewinding Y");

  actor->x = 3; actor->y = 228; actor->record[22] = 255; actor->record[25] = 0;
  home = _native_source_cell(actor);
  _native_cell_claim(home, 1);
  _native_step(slot, 0, 0);
  _require(actor->x == 5 && actor->y == 228 && actor->record[24] == 1 &&
           !g_EVENT_CHILD_OWNER[slot] && !EventReadNative(slot, &copy) && _native_cell_active(home) &&
           g_EVENT_SUBMISSIONS[slot].active == 1 && g_EVENT_SUBMISSIONS[slot].type == 119 &&
           g_EVENT_SUBMISSIONS[slot].x == 5 &&
           hg_effect_frame(8, 20, 228, &frame) && frame == 0 &&
           g_CAMERA_IMPULSE_X == 0 && g_CAMERA_IMPULSE_Y == 5 &&
           g_NATIVE_RANDOM == 0x79ffb5beU,
           "movement50 right edge uses x+6, keeps final draw and home claim, emits effect8");

  _require(_na_smoke_spawn(119, &copy, &step) == slot, "wall hit frees exactly its slot");
  actor->x = 16; actor->y = 212; actor->record[27] = 1;
  actor->record[22] = 0; actor->record[26] = 255;
  g_EVENT_NATIVE_HALF = 0;
  _native_step(slot, 0, 0);
  _require(actor->x == 15 && actor->y == 212 && actor->record[22] == 0 &&
           actor->record[26] == 0 && actor->record[24] == 1 && actor->record[25] == 1 &&
           hg_effect_frame(8, 60, 212, &frame) && !g_EVENT_CHILD_OWNER[slot] &&
           g_CAMERA_IMPULSE_X == 6 && g_CAMERA_IMPULSE_Y == 8 &&
           g_NATIVE_RANDOM == 0xf25cf394U,
           "movement50 simultaneous left wall and floor wrap bounce byte, roll X before Y");
  native_actor_random_reset(old_rng);
  g_EVENT_NATIVE_HALF = old_half;
  level_set_shake(0, 0);
  LevelExit();
}


static
void
_check_native_actor_vectors(void)
{
  _na_smoke_zero_and_support();
  _na_smoke_path_and_drift();
  _na_smoke_path_seven();
  _na_smoke_seek_and_fall();
  _na_smoke_signed_horizontal();
  _na_smoke_vertical_and_stalker();
  _na_smoke_sidekick();
  _na_smoke_launcher_and_walker();
  _na_smoke_sine_phase();
  _na_smoke_chain();
  _na_smoke_water_and_platform();
  _na_smoke_generator_and_bubble();
  _na_smoke_bouncing_shot();
  _na_smoke_shooter_and_painter();
}
