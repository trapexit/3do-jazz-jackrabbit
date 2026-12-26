// Native legacy event movement owns byte/word state, never rendering or admission.

#include "native_actor.h"

#include "audio.h"
#include "bullets.h"
#include "level.h"
#include "pickup.h"

#include "assert.h"

enum
  {
    NATIVE_MOVEMENT = 4,
    NATIVE_ANIM_LEFT = 5,
    NATIVE_ANIM_RIGHT = 6,
    NATIVE_FRAME = 7,
    NATIVE_MAGNITUDE = 8,
    NATIVE_MODIFIER = 10,
    NATIVE_BULLET = 12,
    NATIVE_BULLET_PERIOD = 13,
    NATIVE_FIRE_COUNTER = 14,
    NATIVE_SPEED = 15,
    NATIVE_COUNTER = 16,
    NATIVE_SOUND = 21,
    NATIVE_MULTI_A = 22,
    NATIVE_MULTI_B = 23,
    NATIVE_PIECE_SIZE = 24,
    NATIVE_PIECES = 25,
    NATIVE_ANGLE = 26,
    NATIVE_NODE = 27,
    NATIVE_PREVIOUS_FINE = 28,
    NATIVE_NEGATIVE = 255,
    NATIVE_COORD_MASK = 2047,
    NATIVE_TILE_X_SHIFT = 3,
    NATIVE_TILE_Y_SHIFT = 5,
    NATIVE_MASK_ROW_SHIFT = 2,
    NATIVE_TILE_MASK = 31,
    NATIVE_MASK_BIT_MASK = 7,
    NATIVE_MASK_BYTES = 8,
    NATIVE_GRID_CELL_BYTES = 2,
    NATIVE_HALF_SHIFT = 1,
    NATIVE_MIN_POSITION = 1,
    NATIVE_WALK_LIMIT = 4006,
    NATIVE_PATROL_LIMIT = 1967,
    NATIVE_VERTICAL_LIMIT = 2047,
    NATIVE_SEEK_MARGIN = 10,
    NATIVE_FOOT_OFFSET = 2,
    NATIVE_VERTICAL_PROBE_X = 4,
    NATIVE_WATER_OFFSET = 3,
    NATIVE_FALL_LIMIT = 3,
    NATIVE_PATH_FIRST = 2,
    NATIVE_PATH_SAMPLE_BYTES = 2,
    NATIVE_BYTE_SHIFT = 8,
    NATIVE_BYTE_MASK = 255,
    NATIVE_CAMERA_RIGHT = 159,
    NATIVE_CAMERA_LEFT = 80,
    NATIVE_PIXEL_SHIFT = 2,
    NATIVE_PIXEL_MASK = 3,
    NATIVE_QUARTER_PIXELS = 4,
    NATIVE_COSINE_PHASE = 255,
    NATIVE_TURN_MASK = 1023,
    NATIVE_QUARTER_TURN = 256,
    NATIVE_WAVE_SHIFT = 16,
    NATIVE_SEEK_PROBE_X = 3,
    NATIVE_VIEW_HEIGHT = 167,
    NATIVE_SIDE_MARGIN = 11,
    NATIVE_SIDE_Y_MARGIN = 32,
    NATIVE_SCREEN_MARGIN = 30,
    NATIVE_LAUNCH_LIMIT = 5,
    NATIVE_PLATFORM_FALL_LIMIT = 6,
    NATIVE_RIDER_MODIFIER = 6,
    NATIVE_BUBBLE_RADIUS = 8,
    NATIVE_SLOT_PHASE_SHIFT = 7,
    NATIVE_TICK_PHASE_SHIFT = 4,
    NATIVE_AIM_PLAYER_CENTER = 16,
    NATIVE_AIM_PLAYER_HEIGHT = 30
  };

static u32 g_NATIVE_RANDOM = 0U;

static
int
_move_shooter(NativeActor *actor_, const NativeActorStep *step_);

static
int
_move_vertical_seek(NativeActor *actor_, const NativeActorStep *step_);

static
int
_move_water(NativeActor *actor_, const NativeActorStep *step_);

static
int
_move_chain(NativeActor *actor_, const NativeActorStep *step_, u8 *fine_x_);

static
int
_move_sine(NativeActor *actor_, const NativeActorStep *step_, u8 *fine_x_);

static
int
_move_sidekick(NativeActor *actor_, const NativeActorStep *step_);

static
int
_move_launcher(NativeActor *actor_, const NativeActorStep *step_);

static
int
_move_falling_platform(NativeActor *actor_, const NativeActorStep *step_);

static
int
_move_generator(NativeActor *actor_, const NativeActorStep *step_);

static
int
_move_bubble(NativeActor *actor_, const NativeActorStep *step_, u8 *fine_x_);

static
void
_position_wave(NativeActor *actor_, s16 dx_, s16 dy_, u8 *fine_x_);

static
int
_rise_bubble(NativeActor *actor_);

static
void
_settle_launcher(NativeActor *actor_, const NativeActorStep *step_);

static
void
_bound_walker_heading(NativeActor *actor_, const NativeActorStep *step_, int left_);

static
int
_move_supported_patrol(NativeActor *actor_, const NativeActorStep *step_);

static
int
_move_platform(NativeActor *actor_, const NativeActorStep *step_);

static
int
_move_seek(NativeActor *actor_, const NativeActorStep *step_);

static
int
_move_path(NativeActor *actor_);

static
int
_move_fall(NativeActor *actor_, const NativeActorStep *step_);

static
int
_move_horizontal(NativeActor *actor_, const NativeActorStep *step_);

static
int
_move_vertical(NativeActor *actor_, const NativeActorStep *step_);

static
int
_move_drift(NativeActor *actor_, const NativeActorStep *step_);

static
int
_move_water_patrol(NativeActor *actor_, const NativeActorStep *step_);

static
int
_walk_clear(const NativeActor *actor_, const NativeActorStep *step_, int left_, int mid_offset_);


static
void
_position_on_path(NativeActor *actor_, const u8 *path_, u16 count_);


int
native_actor_move(NativeActor *actor_, const NativeActorStep *step_, u8 *fine_x_)
{
  assert(actor_ != NULL);
  assert(step_ != NULL);
  assert(fine_x_ != NULL);
  assert(step_->native_slot < MAX_EVENT_CHILDREN);
  assert(step_->gate <= 1);
  assert(gLevel.grid != NULL);
  assert(gLevel.mask != NULL);
  assert((gLevel.lw == LEVEL_LW) && (gLevel.lh == LEVEL_LH));
  *fine_x_ = 0;

  switch(actor_->record[NATIVE_MOVEMENT])
    {
    case 0:
      native_actor_face_player(actor_, step_->player_x);
      return 0;
    case 2: return _move_supported_patrol(actor_, step_);
    case 3: return _move_seek(actor_, step_);
    case 4: return _move_platform(actor_, step_);
    case 6:
    case 7: return _move_path(actor_);
    case 8: return _move_shooter(actor_, step_);
    case 11: return _move_fall(actor_, step_);
    case 12: return _move_horizontal(actor_, step_);
    case 13: return _move_vertical(actor_, step_);
    case 15: return _move_vertical_seek(actor_, step_);
    case 16: return _move_drift(actor_, step_);
    case 21: return 0; // 8:52ae only suppresses the generic painter.
    case 26:
      actor_->record[NATIVE_ANIM_LEFT] =
        ((actor_->record[NATIVE_MULTI_B] == 1) ? actor_->record[NATIVE_MULTI_A] :
                                               actor_->record[NATIVE_ANIM_RIGHT]);
      return 0;
    case 27: return _move_water(actor_, step_);
    case 29:
    case 30: return _move_chain(actor_, step_, fine_x_);
    case 31: return _move_sine(actor_, step_, fine_x_);
    case 33: return _move_sidekick(actor_, step_);
    case 34: return _move_launcher(actor_, step_);
    case 35: return _move_seek(actor_, step_);
    case 36: return _move_platform(actor_, step_);
    case 39: return _move_falling_platform(actor_, step_);
    case 42: return 0; // 8:59ca queues special artwork without actor mutation.
    case 53: return _move_water_patrol(actor_, step_);
    case 57: return _move_generator(actor_, step_);
    case 58: return _move_bubble(actor_, step_, fine_x_);
    default:
      assert(0);
      for(;;)
        {
          // An unsupported dispatch must remain fatal with assertions disabled.
        }
    }
}


s16
native_actor_wave(u16 angle_, u16 amplitude_)
{
  s16 doubled = (s16)(u16)(amplitude_ * 2U);
  s32 product = (doubled * native_actor_sin(angle_));

  // The fixed ARM compiler's arithmetic shift retains the signed high word.
  return (s16)(product >> NATIVE_WAVE_SHIFT);
}


s32
native_actor_sin(u32 angle_)
{
  // Original initialized segment11:2800. Reflection preserves every sample.
  static const s16 quarter[257] =
    {
      0, 201, 402, 603, 804, 1005, 1206, 1407, 1608, 1809, 2009, 2210,
      2410, 2611, 2811, 3012, 3212, 3412, 3612, 3811, 4011, 4210, 4410, 4609,
      4808, 5007, 5205, 5404, 5602, 5800, 5998, 6195, 6393, 6590, 6786, 6983,
      7179, 7375, 7571, 7767, 7962, 8157, 8351, 8545, 8739, 8933, 9126, 9319,
      9512, 9704, 9896, 10087, 10278, 10469, 10659, 10849, 11039, 11228, 11417, 11605,
      11793, 11980, 12167, 12353, 12539, 12725, 12910, 13094, 13279, 13462, 13645, 13828,
      14010, 14191, 14372, 14553, 14732, 14912, 15090, 15269, 15446, 15623, 15800, 15976,
      16151, 16325, 16499, 16673, 16846, 17018, 17189, 17360, 17530, 17700, 17869, 18037,
      18204, 18371, 18537, 18703, 18868, 19032, 19195, 19357, 19519, 19680, 19841, 20000,
      20159, 20317, 20475, 20631, 20787, 20942, 21096, 21250, 21403, 21554, 21705, 21856,
      22005, 22154, 22301, 22448, 22594, 22739, 22884, 23027, 23170, 23311, 23452, 23592,
      23731, 23870, 24007, 24143, 24279, 24413, 24547, 24680, 24811, 24942, 25072, 25201,
      25329, 25456, 25582, 25708, 25832, 25955, 26077, 26198, 26319, 26438, 26556, 26674,
      26790, 26905, 27019, 27133, 27245, 27356, 27466, 27575, 27683, 27790, 27896, 28001,
      28105, 28208, 28310, 28411, 28510, 28609, 28706, 28803, 28898, 28992, 29085, 29177,
      29268, 29358, 29447, 29534, 29621, 29706, 29791, 29874, 29956, 30037, 30117, 30195,
      30273, 30349, 30424, 30498, 30571, 30643, 30714, 30783, 30852, 30919, 30985, 31050,
      31113, 31176, 31237, 31297, 31356, 31414, 31470, 31526, 31580, 31633, 31685, 31736,
      31785, 31833, 31880, 31926, 31971, 32014, 32057, 32098, 32137, 32176, 32213, 32250,
      32285, 32318, 32351, 32382, 32412, 32441, 32469, 32495, 32521, 32545, 32567, 32589,
      32609, 32628, 32646, 32663, 32678, 32692, 32705, 32717, 32728, 32737, 32745, 32752,
      32757, 32761, 32765, 32766, 32767
    };
  u32 quadrant = ((angle_ & NATIVE_TURN_MASK) >> NATIVE_BYTE_SHIFT);
  u32 index = (angle_ & NATIVE_BYTE_MASK);
  s32 value;

  if(quadrant & 1U)
    index = (NATIVE_QUARTER_TURN - index);
  value = quarter[index];
  if(quadrant & 2U)
    value = -value;
  return value;
}


u32
native_actor_random(u32 limit_)
{
  u32 high;

  assert(limit_ <= 65535U);
  // Original10:199e advances shared DS:1642;10:1941 scales the high product.
  g_NATIVE_RANDOM = ((g_NATIVE_RANDOM * 0x08088405U) + 1U);
  high = (((g_NATIVE_RANDOM >> 16) * limit_) +
          (((g_NATIVE_RANDOM & 65535U) * limit_) >> 16));
  return (high >> 16);
}


void
native_actor_random_reset(u32 seed_)
{
  g_NATIVE_RANDOM = seed_;
}


// 8:4973..4a4b and the submerged53 branch share the same support patrol.
static
int
_move_supported_patrol(NativeActor *actor_, const NativeActorStep *step_)
{
  int left;

  if(actor_->record[NATIVE_COUNTER] <= actor_->record[NATIVE_SPEED])
    return 0;
  actor_->record[NATIVE_COUNTER] = 0;
  left = (actor_->record[NATIVE_MAGNITUDE] == NATIVE_NEGATIVE);
  if(_walk_clear(actor_, step_, left, NATIVE_FOOT_OFFSET))
    actor_->x = (u16)(actor_->x + (left ? -1 : 1));
  else
    actor_->record[NATIVE_MAGNITUDE] = (left ? 1 : NATIVE_NEGATIVE);
  return 0;
}


// 8:4b28..4b92 advances an existing fall before the horizontal cadence gate.
static
void
_advance_platform_fall(NativeActor *actor_, const NativeActorStep *step_)
{
  u8 velocity = actor_->record[NATIVE_MULTI_A];
  u16 center;
  u16 foot;

  assert(velocity > 0);
  if(velocity == 1)
    actor_->x = (u16)(actor_->x + (s8)actor_->record[NATIVE_MAGNITUDE]);
  velocity = (u8)(velocity + step_->gate);
  if(velocity > NATIVE_FALL_LIMIT)
    velocity = NATIVE_FALL_LIMIT;
  actor_->record[NATIVE_MULTI_A] = velocity;
  actor_->y = (u16)(actor_->y + velocity);
  center = (u16)(actor_->x + (step_->width >> NATIVE_HALF_SHIFT));
  foot = (u16)((actor_->y + step_->animation_field5) + NATIVE_FOOT_OFFSET);
  if(!native_mask_passable(center, foot))
    actor_->record[NATIVE_MULTI_A] = 0;
}


// 8:4ba3..4c9b tests center support before a grounded side sample.
static
int
_move_platform(NativeActor *actor_, const NativeActorStep *step_)
{
  u16 center;
  u16 foot;
  u16 side;
  u16 middle;
  int left;

  if(actor_->record[NATIVE_MULTI_A] > 0)
    _advance_platform_fall(actor_, step_);
  if(actor_->record[NATIVE_COUNTER] <= actor_->record[NATIVE_SPEED])
    return 0;
  actor_->record[NATIVE_COUNTER] = 0;
  center = (u16)(actor_->x + (step_->width >> NATIVE_HALF_SHIFT));
  foot = (u16)((actor_->y + step_->animation_field5) + NATIVE_FOOT_OFFSET);
  if(native_mask_passable(center, foot))
    {
      if(actor_->record[NATIVE_MULTI_A] == 0)
        actor_->record[NATIVE_MULTI_A] = 1;
      return 0;
    }

  actor_->record[NATIVE_MULTI_A] = 0;
  left = (actor_->record[NATIVE_MAGNITUDE] == NATIVE_NEGATIVE);
  if(actor_->record[NATIVE_MOVEMENT] == 36)
    _bound_walker_heading(actor_, step_, left);
  side = (u16)(actor_->x + (left ? 0 : step_->width));
  middle = (u16)(actor_->y + ((u16)step_->animation_field5 >> NATIVE_HALF_SHIFT));
  if(native_mask_passable(side, middle) &&
     (left ? ((s16)actor_->x > NATIVE_MIN_POSITION) :
             ((s16)actor_->x < NATIVE_WALK_LIMIT)))
    actor_->x = (u16)(actor_->x + (left ? -1 : 1));
  else
    actor_->record[NATIVE_MAGNITUDE] = (left ? 1 : NATIVE_NEGATIVE);
  return 0;
}


// 8:4a4e and567d share supported pursuit;35 also requires player-facing agreement.
static
int
_move_seek(NativeActor *actor_, const NativeActorStep *step_)
{
  if(actor_->record[NATIVE_COUNTER] <= actor_->record[NATIVE_SPEED])
    return 0;
  actor_->record[NATIVE_COUNTER] = 0;
  if(((s16)((u16)(step_->player_x + NATIVE_SEEK_MARGIN)) < (s16)actor_->x) &&
     ((actor_->record[NATIVE_MOVEMENT] != 35) || (step_->player_facing == 0)))
    {
      if(_walk_clear(actor_, step_, 1, 0))
        {
          actor_->x = (u16)(actor_->x - 1);
          actor_->record[NATIVE_MAGNITUDE] = NATIVE_NEGATIVE;
        }
    }
  else if(((s16)((u16)(actor_->x + NATIVE_SEEK_MARGIN)) < step_->player_x) &&
          ((actor_->record[NATIVE_MOVEMENT] != 35) || (step_->player_facing != 0)))
    {
      if(_walk_clear(actor_, step_, 0, 0))
        {
          actor_->x = (u16)(actor_->x + 1);
          actor_->record[NATIVE_MAGNITUDE] = 1;
        }
    }

  return 0;
}


// 8:4c9e and0f25 deliberately have different endpoint and invalid-node rules.
static
int
_move_path(NativeActor *actor_)
{
  const u8 *path = EventPath(actor_->record[NATIVE_MULTI_A]);
  u16 count = (u16)EventPathLen(actor_->record[NATIVE_MULTI_A]);
  u8 node = actor_->record[NATIVE_NODE];
  int due = (actor_->record[NATIVE_COUNTER] > actor_->record[NATIVE_SPEED]);

  assert(path != NULL);
  assert((count >= NATIVE_PATH_FIRST) && (count <= NATIVE_BYTE_MASK));
  if(actor_->record[NATIVE_MOVEMENT] == 6)
    {
      if((!due) && (node >= NATIVE_PATH_FIRST) && (node <= count))
        return 0;
      actor_->record[NATIVE_COUNTER] = 0;
      if((node >= count) || (node < NATIVE_PATH_FIRST))
        node = NATIVE_PATH_FIRST;
      else
        node = (u8)(node + 1);
    }
  else if(due)
    {
      actor_->record[NATIVE_COUNTER] = 0;
      node = (u8)(node + 1);
      if(node >= count)
        node = NATIVE_PATH_FIRST;
    }

  actor_->record[NATIVE_NODE] = node;
  _position_on_path(actor_, path, count);
  return 0;
}


// 8:4eb1..4f75 overwrites its falling byte from the first mask probe each tick.
static
int
_move_fall(NativeActor *actor_, const NativeActorStep *step_)
{
  u16 center = (u16)(actor_->x + (step_->width >> NATIVE_HALF_SHIFT));
  u16 foot = (u16)((actor_->y + step_->animation_field5) + NATIVE_FOOT_OFFSET);
  u8 velocity = (u8)native_mask_passable(center, foot);

  actor_->record[NATIVE_MULTI_A] = velocity;
  if(velocity > 0)
    {
      velocity = (u8)(velocity + step_->gate);
      if(velocity > NATIVE_FALL_LIMIT)
        velocity = NATIVE_FALL_LIMIT;
      actor_->record[NATIVE_MULTI_A] = velocity;
      actor_->y = (u16)(actor_->y + velocity);
      foot = (u16)((actor_->y + step_->animation_field5) + NATIVE_FOOT_OFFSET);
      if(!native_mask_passable(center, foot))
        actor_->record[NATIVE_MULTI_A] = 0;
    }
  else if((s16)actor_->x < step_->player_x)
    actor_->record[NATIVE_MAGNITUDE] = 1;
  else if((s16)actor_->x > step_->player_x)
    actor_->record[NATIVE_MAGNITUDE] = NATIVE_NEGATIVE;
  else
    actor_->record[NATIVE_MAGNITUDE] = 0;

  return 0;
}


// 8:4f76..500f turns at walls, but a world-bound stop does not turn.
static
int
_move_horizontal(NativeActor *actor_, const NativeActorStep *step_)
{
  u16 middle = (u16)(actor_->y + ((u16)step_->animation_field5 >> NATIVE_HALF_SHIFT));
  u16 right = (u16)(actor_->x + step_->width);

  if(actor_->record[NATIVE_COUNTER] <= actor_->record[NATIVE_SPEED])
    return 0;
  actor_->record[NATIVE_COUNTER] = 0;
  if(actor_->record[NATIVE_MAGNITUDE] == NATIVE_NEGATIVE)
    {
      if(!native_mask_passable((u16)(actor_->x - 1), middle))
        actor_->record[NATIVE_MAGNITUDE] = 1;
      else if((s16)actor_->x > NATIVE_MIN_POSITION)
        actor_->x = (u16)(actor_->x - 1);
    }
  else if(!native_mask_passable((u16)(right + 1), middle))
    actor_->record[NATIVE_MAGNITUDE] = NATIVE_NEGATIVE;
  else if((s16)right < NATIVE_PATROL_LIMIT)
    actor_->x = (u16)(actor_->x + 1);

  return 0;
}


// 8:5010..5096 uses a fixed four-quarter-X probe, including invisible actors.
static
int
_move_vertical(NativeActor *actor_, const NativeActorStep *step_)
{
  u16 probe_x = (u16)(actor_->x + NATIVE_VERTICAL_PROBE_X);
  u16 bottom = (u16)(actor_->y + step_->animation_field5);

  if(actor_->record[NATIVE_COUNTER] <= actor_->record[NATIVE_SPEED])
    return 0;
  actor_->record[NATIVE_COUNTER] = 0;
  if(actor_->record[NATIVE_MAGNITUDE] == NATIVE_NEGATIVE)
    {
      if(native_mask_passable(probe_x, (u16)(actor_->y - 1)) &&
         ((s16)actor_->y > NATIVE_MIN_POSITION))
        actor_->y = (u16)(actor_->y - 1);
      else
        actor_->record[NATIVE_MAGNITUDE] = 1;
    }
  else if(native_mask_passable(probe_x, (u16)(bottom + 1)) &&
          ((s16)bottom < NATIVE_VERTICAL_LIMIT))
    actor_->y = (u16)(actor_->y + 1);
  else
    actor_->record[NATIVE_MAGNITUDE] = NATIVE_NEGATIVE;

  return 0;
}


// 8:5217..5298 compares sign-extended positions with zero-extended camera words.
static
int
_move_drift(NativeActor *actor_, const NativeActorStep *step_)
{
  int outside;

  if(actor_->record[NATIVE_COUNTER] <= actor_->record[NATIVE_SPEED])
    return 0;
  actor_->x = (u16)(actor_->x + (s8)actor_->record[NATIVE_MAGNITUDE]);
  outside = (((s32)(s16)actor_->x >
              (s32)(u16)(step_->camera_x + NATIVE_CAMERA_RIGHT)) ||
             ((s32)(s16)(u16)(actor_->x + NATIVE_CAMERA_LEFT) < (s32)step_->camera_x));
  actor_->record[NATIVE_COUNTER] = 0;
  return outside;
}


// 8:5d12..5e5b leaves dry actors still; the renderer selects their alternate art.
static
int
_move_water_patrol(NativeActor *actor_, const NativeActorStep *step_)
{
  // Dry rendering changes no actor state, including the wrapping counter.
  if((s16)(u16)((actor_->y + step_->animation_field5) - NATIVE_WATER_OFFSET) <= step_->water_y)
    return 0;
  return _move_supported_patrol(actor_, step_);
}


static
int
_walk_clear(const NativeActor *actor_, const NativeActorStep *step_, int left_, int mid_offset_)
{
  u16 side = (u16)(actor_->x + (left_ ? -1 : step_->width));
  // Use the same zero-extended word in both probes. ARMCC 4.91 can
  // incorrectly reuse the packed high half for a second signed load.
  u32 height = (u16)step_->animation_field5;
  u16 middle = (u16)(actor_->y + (height >> NATIVE_HALF_SHIFT) + mid_offset_);
  u16 foot = (u16)(actor_->y + height + NATIVE_FOOT_OFFSET);

  return (native_mask_passable(side, middle) && !native_mask_passable(side, foot) &&
          (left_ ? ((s16)actor_->x > NATIVE_MIN_POSITION) :
                   ((s16)actor_->x < NATIVE_WALK_LIMIT)));
}


// 9:0002 wraps before tile/mask lookup; off-map samples are not implicit walls.
int
native_mask_passable(u16 x_, u16 y_)
{
  u32 column = ((x_ & NATIVE_COORD_MASK) >> NATIVE_TILE_X_SHIFT);
  u32 row = ((y_ & NATIVE_COORD_MASK) >> NATIVE_TILE_Y_SHIFT);
  u32 cell = (((row * gLevel.lw) + column) * NATIVE_GRID_CELL_BYTES);
  u32 tile = gLevel.grid[cell];
  u32 mask_row = ((y_ & NATIVE_TILE_MASK) >> NATIVE_MASK_ROW_SHIFT);
  u32 bit = (x_ & NATIVE_MASK_BIT_MASK);

  return ((gLevel.mask[((tile * NATIVE_MASK_BYTES) + mask_row)] & (1U << bit)) == 0);
}


static
void
_position_on_path(NativeActor *actor_, const u8 *path_, u16 count_)
{
  u16 old_x = actor_->x;
  u32 offset;
  s8 dx;
  s8 dy;

  assert(actor_->record[NATIVE_NODE] <= count_);
  if(actor_->record[NATIVE_NODE] == 0)
    {
      // Movement7's first non-due tick samples the original header itself.
      dy = (s8)(count_ & NATIVE_BYTE_MASK);
      dx = (s8)(count_ >> NATIVE_BYTE_SHIFT);
    }
  else
    {
      offset = ((actor_->record[NATIVE_NODE] - 1U) * NATIVE_PATH_SAMPLE_BYTES);
      dy = (s8)path_[offset];
      dx = (s8)path_[(offset + 1U)];
    }

  actor_->x = (u16)(actor_->home_x + dx);
  actor_->y = (u16)(actor_->home_y + dy);
  if((s16)actor_->x > (s16)old_x)
    actor_->record[NATIVE_MAGNITUDE] = 1;
  else if((s16)actor_->x < (s16)old_x)
    actor_->record[NATIVE_MAGNITUDE] = NATIVE_NEGATIVE;
}


// 8:490a retains an explicit zero heading at exact player-left equality.
void
native_actor_face_player(NativeActor *actor_, s16 player_x_)
{
  assert(actor_ != NULL);
  if((s16)actor_->x < player_x_)
    actor_->record[NATIVE_MAGNITUDE] = 1;
  else if((s16)actor_->x > player_x_)
    actor_->record[NATIVE_MAGNITUDE] = NATIVE_NEGATIVE;
  else
    actor_->record[NATIVE_MAGNITUDE] = 0;
}


// 8:4dc4 uses animation-header firing offsets, not current-frame offsets.
static
int
_move_shooter(NativeActor *actor_, const NativeActorStep *step_)
{
  const u8 *info;
  u8 animation;
  u16 x;
  u16 y;
  int heading;

  actor_->record[NATIVE_FIRE_COUNTER] = (u8)(actor_->record[NATIVE_FIRE_COUNTER] + 1U);
  if(actor_->record[NATIVE_FIRE_COUNTER] > actor_->record[NATIVE_BULLET_PERIOD])
    actor_->record[NATIVE_FIRE_COUNTER] = 0;
  animation = (((s8)actor_->record[NATIVE_MAGNITUDE] < 0) ?
               actor_->record[NATIVE_ANIM_LEFT] : actor_->record[NATIVE_ANIM_RIGHT]);
  info = EventAnimInfo(animation);
  assert(info != NULL);
  x = (u16)(actor_->x + (s8)info[0]);
  y = (u16)(actor_->y + (s8)info[1]);
  heading = bullets_aim_enemy(actor_->record[NATIVE_BULLET],
                              (x * NATIVE_QUARTER_PIXELS),
                              y,
                              ((step_->player_x * NATIVE_QUARTER_PIXELS) +
                               NATIVE_AIM_PLAYER_CENTER),
                              (step_->player_y + NATIVE_AIM_PLAYER_HEIGHT),
                              (s8)actor_->record[NATIVE_MAGNITUDE],
                              (actor_->record[NATIVE_FIRE_COUNTER] == 0));
  actor_->record[NATIVE_MAGNITUDE] = (u8)heading;
  if(actor_->record[NATIVE_COUNTER] > actor_->record[NATIVE_SPEED])
    {
      actor_->record[NATIVE_COUNTER] = 0;
      actor_->x = (u16)(actor_->x + (s8)actor_->record[NATIVE_MAGNITUDE]);
    }

  return 0;
}


// 8:517b moves toward player top only on cadence, but faces every native tick.
static
int
_move_vertical_seek(NativeActor *actor_, const NativeActorStep *step_)
{
  u16 probe_x = (u16)(actor_->x + NATIVE_SEEK_PROBE_X);
  u16 bottom = (u16)(actor_->y + step_->animation_field5);

  if(actor_->record[NATIVE_COUNTER] > actor_->record[NATIVE_SPEED])
    {
      actor_->record[NATIVE_COUNTER] = 0;
      if((s16)actor_->y > step_->player_y)
        {
          if(native_mask_passable(probe_x, (u16)(actor_->y - 1)) &&
             ((s16)actor_->y > NATIVE_MIN_POSITION))
            actor_->y = (u16)(actor_->y - 1);
        }
      else if(((s16)actor_->y < step_->player_y) &&
              native_mask_passable(probe_x, (u16)(bottom + 1)) &&
              ((s16)bottom < NATIVE_VERTICAL_LIMIT))
        actor_->y = (u16)(actor_->y + 1);
    }

  actor_->record[NATIVE_MAGNITUDE] =
    (((s16)actor_->x > step_->player_x) ? NATIVE_NEGATIVE : 1);
  return 0;
}


// 8:5416 moves one pixel toward the visible surface and rolls back blocked feet.
static
int
_move_water(NativeActor *actor_, const NativeActorStep *step_)
{
  u16 old_y = actor_->y;
  u16 target = (u16)(step_->water_y - step_->animation_field5);

  native_actor_face_player(actor_, step_->player_x);
  if((step_->water_y > step_->camera_y) &&
     ((s16)(u16)(step_->camera_y + NATIVE_VIEW_HEIGHT) > step_->water_y))
    {
      if((s16)target > (s16)old_y)
        actor_->y = (u16)(old_y + 1);
      else if((s16)target < (s16)old_y)
        actor_->y = (u16)(old_y - 1);
      else
        actor_->y = target;
      if(!native_mask_passable(actor_->x, (u16)(actor_->y + step_->animation_field5)))
        actor_->y = old_y;
    }
  else
    actor_->y = (u16)((actor_->home_y + TILE_SIZE) - step_->animation_field5);

  return 0;
}


// 8:0987/0c60:10:0d46 MULTIPLIES tick by signed template magnitude+1.
static
int
_move_chain(NativeActor *actor_, const NativeActorStep *step_, u8 *fine_x_)
{
  u16 angle = (u16)((step_->tick * (step_->definition_magnitude + 1)) +
                    (actor_->record[NATIVE_ANGLE] * NATIVE_QUARTER_PIXELS));
  u16 radius = (u16)(actor_->record[NATIVE_PIECES] *
                     (actor_->record[NATIVE_PIECE_SIZE] + 1U));
  s16 dx;
  s16 dy;

  if(actor_->record[NATIVE_MOVEMENT] == 30)
    angle = (u16)native_actor_wave(angle, NATIVE_QUARTER_TURN);
  dx = native_actor_wave(angle, radius);
  dy = native_actor_wave((u16)(angle + NATIVE_COSINE_PHASE), radius);
  _position_wave(actor_, dx, dy, fine_x_);
  return 0;
}


// 8:059b has independent X/Y frequencies and retains raw27 as Y phase.
static
int
_move_sine(NativeActor *actor_, const NativeActorStep *step_, u8 *fine_x_)
{
  s32 clock = ((step_->definition_magnitude < 0) ? -(s32)step_->tick :
                                                                (s32)step_->tick);
  u16 angle_x = (u16)((clock * actor_->record[NATIVE_PIECE_SIZE]) +
                      (actor_->record[NATIVE_ANGLE] * NATIVE_QUARTER_PIXELS));
  u16 angle_y = (u16)((clock * actor_->record[NATIVE_PIECES]) +
                      (actor_->record[NATIVE_NODE] * NATIVE_QUARTER_PIXELS));
  s16 dx = native_actor_wave(angle_x, actor_->record[NATIVE_MULTI_A]);
  s16 dy = native_actor_wave((u16)(angle_y + NATIVE_COSINE_PHASE),
                            actor_->record[NATIVE_MULTI_B]);

  _position_wave(actor_, dx, dy, fine_x_);
  return 0;
}


// 8:550b approaches only from behind the player's facing direction.
static
int
_move_sidekick(NativeActor *actor_, const NativeActorStep *step_)
{
  if(actor_->record[NATIVE_COUNTER] <= actor_->record[NATIVE_SPEED])
    return 0;
  actor_->record[NATIVE_COUNTER] = 0;
  if(((s16)(u16)(step_->player_x - NATIVE_SIDE_MARGIN) > (s16)actor_->x) &&
     (step_->player_facing != 0))
    {
      actor_->x = (u16)(actor_->x + 1);
      actor_->record[NATIVE_MAGNITUDE] = 1;
    }
  else if(((s16)(u16)(step_->player_x + NATIVE_SEEK_MARGIN) < (s16)actor_->x) &&
          (step_->player_facing == 0))
    {
      actor_->x = (u16)(actor_->x - 1);
      actor_->record[NATIVE_MAGNITUDE] = NATIVE_NEGATIVE;
    }
  else
    return 0;

  if((s16)(u16)(step_->player_y - NATIVE_SIDE_Y_MARGIN) > (s16)actor_->y)
    actor_->y = (u16)(actor_->y + 1);
  else if((s16)(u16)(step_->player_y + NATIVE_SIDE_Y_MARGIN) < (s16)actor_->y)
    actor_->y = (u16)(actor_->y - 1);
  return 0;
}


// 8:55aa..567a keeps byte gravity/rearm state active even on non-due ticks.
static
int
_move_launcher(NativeActor *actor_, const NativeActorStep *step_)
{
  if(actor_->record[NATIVE_COUNTER] > actor_->record[NATIVE_SPEED])
    {
      actor_->record[NATIVE_COUNTER] = 0;
      if(actor_->record[NATIVE_ANGLE] == 1)
        {
          sfx_play_original_at(actor_->record[NATIVE_SOUND],
                               (s16)(u16)(actor_->x - step_->camera_x));
          actor_->record[NATIVE_ANGLE] = 0;
          actor_->record[NATIVE_MAGNITUDE] = (u8)(-actor_->record[NATIVE_MULTI_A]);
          actor_->record[NATIVE_PIECES] = 0;
        }
    }

  actor_->record[NATIVE_PIECES] = (u8)(actor_->record[NATIVE_PIECES] + 1U);
  if((actor_->record[NATIVE_PIECES] & NATIVE_PIXEL_MASK) == 0)
    actor_->record[NATIVE_MAGNITUDE] = (u8)(actor_->record[NATIVE_MAGNITUDE] + 1U);
  if((s8)actor_->record[NATIVE_MAGNITUDE] > NATIVE_LAUNCH_LIMIT)
    actor_->record[NATIVE_MAGNITUDE] = NATIVE_LAUNCH_LIMIT;
  actor_->y = (u16)(actor_->y + (s8)actor_->record[NATIVE_MAGNITUDE]);
  if((s32)(s16)actor_->y >= (s32)actor_->home_y)
    _settle_launcher(actor_, step_);
  return 0;
}


// 8:5907 keeps falling velocity when the proximity counter resets.
static
int
_move_falling_platform(NativeActor *actor_, const NativeActorStep *step_)
{
  if(!(((actor_->record[NATIVE_MODIFIER] == NATIVE_RIDER_MODIFIER) && step_->ridden) ||
       (((s16)(u16)(step_->player_x - NATIVE_VERTICAL_PROBE_X) < (s16)actor_->x) &&
        ((s16)(u16)(step_->player_x + NATIVE_BUBBLE_RADIUS) > (s16)actor_->x))))
    {
      actor_->record[NATIVE_MULTI_B] = 0;
      return 0;
    }

  if(actor_->record[NATIVE_MULTI_B] < actor_->record[NATIVE_MULTI_A])
    actor_->record[NATIVE_MULTI_B] = (u8)(actor_->record[NATIVE_MULTI_B] + 1U);
  else
    {
      if(actor_->record[NATIVE_MULTI_B] == actor_->record[NATIVE_MULTI_A])
        sfx_play_original_at(actor_->record[NATIVE_SOUND],
                             (s16)(u16)(actor_->x - step_->camera_x));
      if(step_->gate != 0)
        {
          actor_->record[NATIVE_PIECE_SIZE] = (u8)(actor_->record[NATIVE_PIECE_SIZE] + 1U);
          if(actor_->record[NATIVE_PIECE_SIZE] > NATIVE_PLATFORM_FALL_LIMIT)
            actor_->record[NATIVE_PIECE_SIZE] = NATIVE_PLATFORM_FALL_LIMIT;
        }

      actor_->y = (u16)(actor_->y + actor_->record[NATIVE_PIECE_SIZE]);
    }

  return 0;
}


// 8:61c5 primes the next common firing pass, not a projectile in this pass.
static
int
_move_generator(NativeActor *actor_, const NativeActorStep *step_)
{
  u16 limit = (step_->definition_period + actor_->record[NATIVE_MULTI_A]);

  if((s16)(u16)(actor_->y + step_->animation_field5) < step_->water_y)
    {
      actor_->record[NATIVE_FIRE_COUNTER] = 0;
      return 0;
    }

  native_actor_face_player(actor_, step_->player_x);
  actor_->record[NATIVE_NODE] = (u8)(actor_->record[NATIVE_NODE] + 1U);
  if(actor_->record[NATIVE_NODE] > step_->definition_period)
    {
      actor_->record[NATIVE_FIRE_COUNTER] =
        (step_->gate ? (u8)(actor_->record[NATIVE_BULLET_PERIOD] + 2U) : 0);
      if(actor_->record[NATIVE_NODE] > limit)
        actor_->record[NATIVE_NODE] = 0;
    }
  else
    actor_->record[NATIVE_FIRE_COUNTER] = 0;
  return 0;
}


// 8:628d uses pixel-granular homeX and retains the computed sub-quarter phase.
static
int
_move_bubble(NativeActor *actor_, const NativeActorStep *step_, u8 *fine_x_)
{
  u16 angle;
  u16 pixel_x;
  int release;

  if(actor_->record[NATIVE_MULTI_A] == 0)
    {
      actor_->home_x = (u16)(actor_->x << NATIVE_PIXEL_SHIFT);
      actor_->record[NATIVE_MULTI_A] = 1;
    }

  release = _rise_bubble(actor_);
  angle = (u16)(((step_->native_slot << NATIVE_SLOT_PHASE_SHIFT) +
                 (step_->tick << NATIVE_TICK_PHASE_SHIFT)) + (s16)actor_->y);
  pixel_x = (u16)(actor_->home_x + native_actor_wave(angle, NATIVE_BUBBLE_RADIUS));
  actor_->x = (pixel_x >> NATIVE_PIXEL_SHIFT);
  *fine_x_ = (u8)(pixel_x & NATIVE_PIXEL_MASK);
  return (release || ((s16)actor_->y < step_->water_y));
}


u16
native_actor_wave_x(u16 home_x_, s16 dx_, u8 *fine_x_)
{
  s16 adjusted = dx_;

  assert(fine_x_ != NULL);
  if(dx_ < 0)
    {
      *fine_x_ = (u8)(NATIVE_PIXEL_MASK - ((-dx_) & NATIVE_PIXEL_MASK));
      adjusted = (s16)(u16)(dx_ - NATIVE_QUARTER_PIXELS);
    }
  else
    *fine_x_ = (u8)(dx_ & NATIVE_PIXEL_MASK);
  return (u16)(home_x_ + (adjusted / NATIVE_QUARTER_PIXELS));
}


static
void
_position_wave(NativeActor *actor_, s16 dx_, s16 dy_, u8 *fine_x_)
{
  u16 old_x = actor_->x;

  actor_->x = native_actor_wave_x(actor_->home_x, dx_, fine_x_);
  actor_->record[NATIVE_FRAME] = *fine_x_;
  actor_->record[NATIVE_PREVIOUS_FINE] = *fine_x_;
  actor_->y = (u16)(actor_->home_y + dy_);
  actor_->record[NATIVE_MAGNITUDE] = (((s16)actor_->x > (s16)old_x) ? 1 : NATIVE_NEGATIVE);
}


static
int
_rise_bubble(NativeActor *actor_)
{
  u16 above = (u16)(actor_->y - 1);

  if(((s16)actor_->y > 0) &&
     native_mask_passable((actor_->home_x >> NATIVE_PIXEL_SHIFT), above))
    actor_->y = above;
  else if(native_mask_passable(((u16)(actor_->home_x - 1) >> NATIVE_PIXEL_SHIFT), above))
    {
      actor_->record[NATIVE_MAGNITUDE] = NATIVE_NEGATIVE;
      actor_->home_x = (u16)(actor_->home_x - 1);
      actor_->y = above;
    }
  else if(native_mask_passable(((u16)(actor_->home_x + 1) >> NATIVE_PIXEL_SHIFT), above))
    {
      actor_->record[NATIVE_MAGNITUDE] = 1;
      actor_->home_x = (u16)(actor_->home_x + 1);
      actor_->y = above;
    }
  else
    return 1;
  return 0;
}


static
void
_settle_launcher(NativeActor *actor_, const NativeActorStep *step_)
{
  actor_->y = actor_->home_y;
  if(actor_->record[NATIVE_MULTI_B] > 0)
    actor_->record[NATIVE_MULTI_B] = (u8)(actor_->record[NATIVE_MULTI_B] - 1U);
  else
    {
      actor_->record[NATIVE_MULTI_B] = step_->definition_rearm;
      actor_->record[NATIVE_ANGLE] = 1;
    }
}


// 8:5826/58ab may reverse heading while still taking the old branch's step.
static
void
_bound_walker_heading(NativeActor *actor_, const NativeActorStep *step_, int left_)
{
  s16 limit = (s16)(u16)(step_->player_x + (left_ ? -NATIVE_SCREEN_MARGIN :
                                                                  NATIVE_SCREEN_MARGIN));

  if(left_ ? (limit > (s16)actor_->x) : (limit < (s16)actor_->x))
    actor_->record[NATIVE_MAGNITUDE] = (left_ ? 1 : NATIVE_NEGATIVE);
}
