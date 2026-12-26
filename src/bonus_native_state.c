// Owns the shipped segment03 Bonus control, collision, event and pose machine.
// The renderer consumes snapshots; it never advances this state.

#include "bonus_native_state.h"

#include "sim_clock.h"

#include "event.h"

#include "assert.h"
#include "string.h"

#define NATIVE_PIT_STEP_NUMERATOR (SIM_CLOCK_STEP_USEC * NATIVE_PIT_NUMERATOR_PER_USEC)

enum
  {
    NATIVE_ANGLE_MASK = 511,
    NATIVE_POSITION_MASK = 0x00ffffff,
    NATIVE_PROBE_OFFSET = 0x00040000,
    NATIVE_ZOOM_GROUND = 600,
    NATIVE_ZOOM_MIN = 400,
    NATIVE_ZOOM_WATER = 530,
    NATIVE_PIT_DIVISOR = 17045,
    NATIVE_PIT_HZ = 1193180,
    NATIVE_USEC = 1000000,
    // Factoring the integral cycle per usec keeps a full shell step in 32 bits.
    NATIVE_PIT_WHOLE_PER_USEC = (NATIVE_PIT_HZ / NATIVE_USEC),
    NATIVE_PIT_NUMERATOR_PER_USEC = (NATIVE_PIT_HZ % NATIVE_USEC),
    NATIVE_PIT_BLOCK_USEC = ((~0U - (NATIVE_USEC - 1U)) / NATIVE_PIT_NUMERATOR_PER_USEC),
    NATIVE_PIT_STEP_CYCLES = ((SIM_CLOCK_STEP_USEC * NATIVE_PIT_WHOLE_PER_USEC) +
                             (NATIVE_PIT_STEP_NUMERATOR / NATIVE_USEC)),
    NATIVE_PIT_STEP_FRACTION = (NATIVE_PIT_STEP_NUMERATOR % NATIVE_USEC),
    NATIVE_PIT_IRQS_PER_SECOND = 69,
    NATIVE_EVENT_BYTES = 16,
    NATIVE_EVENT_SOUND = 13,
    NATIVE_SOUND_JUMP = 1,
    NATIVE_SOUND_BRAKE = 2,
    NATIVE_SOUND_TIMEOUT = 4,
    NATIVE_TIMEOUT_FADE_FRAME = 30,
    NATIVE_ANIM_BYTES = 64
  };

typedef char NativePitStepFits[(SIM_CLOCK_STEP_USEC <= NATIVE_PIT_BLOCK_USEC) ? 1 : -1];

// The basis belongs to one actor scan; collection does not move its camera.
typedef struct NativeBonusBasis
{
  s32 sine;
  s32 cosine;
  int ready;
} NativeBonusBasis;

static const u8 g_NATIVE_TERRAIN_CLASS[16] =
  {
    0, 0, 0, 0, 0, 0, 0, 5, 0, 0, 0, 0, 1, 2, 3, 4
  };

static void _prepare_actors(NativeBonusState *state_);
static void _select_pose(NativeBonusState *state_);
static void _step_controls(NativeBonusState *state_, u32 held_, u32 pressed_);
static void _step_jump(NativeBonusState *state_);
static void _step_motion(NativeBonusState *state_);
static void _start_jump(NativeBonusState *state_);
static void _apply_floor(NativeBonusState *state_, u8 terrain_);
static u8 _terrain_at(const NativeBonusState *state_, u32 x_, u32 y_);
static void _collect_actor(NativeBonusState       *state_,
                           const NativeBonusActor *actor_,
                           const u8               *props_);
static void _step_walk_pose(NativeBonusState *state_);
static void _step_idle_pose(NativeBonusState *state_);
static void _step_hit_pose(NativeBonusState *state_);
static u8 *_event_props(const NativeBonusState *state_, u16 map_index_, u8 event_);

void
bonus_native_state_init(NativeBonusState *state_, const NativeBonusStateInit *init_)
{
  assert(state_ != NULL);
  assert(init_ != NULL);
  assert(init_->sine != NULL);
  assert(init_->grid != NULL);
  assert(init_->tiles != NULL);
  assert(init_->anims != NULL);
  assert(init_->poses != NULL);
  assert(init_->event_map != NULL);
  assert(init_->events != NULL);
  assert(init_->play_sound != NULL);
  assert((init_->event_map[0x403fU] < 16U) || (init_->hole_event != NULL));
  assert(init_->pit_phase < NATIVE_PIT_DIVISOR);
  assert(init_->pit_fraction < NATIVE_USEC);
  memset(state_, 0, sizeof(*state_));
  state_->sine = init_->sine;
  state_->grid = init_->grid;
  state_->tiles = init_->tiles;
  state_->anims = init_->anims;
  state_->poses = init_->poses;
  state_->event_map = init_->event_map;
  state_->events = init_->events;
  state_->hole_event = init_->hole_event;
  state_->play_sound = init_->play_sound;
  // 3:45cb..4615 then 3:3d8b: preload permanently advances X by8 tiles.
  state_->tile_x = (u16)(init_->start_x + 53U);
  state_->tile_y = (u16)(init_->start_y + 61U);
  state_->pos_x = (((((u32)init_->start_x + 60U) << 16) + 0x8000U) &
                   NATIVE_POSITION_MASK);
  state_->pos_y = (((((u32)init_->start_y + 60U) << 16) + 0x8000U) &
                   NATIVE_POSITION_MASK);
  state_->zoom = NATIVE_ZOOM_GROUND;
  state_->zoom_velocity = 20;
  state_->y_velocity = 5;
  state_->angle = 384;
  state_->intro_ticks = 64;
  state_->time_seconds = init_->time_seconds;
  state_->last_hud_seconds = 201;
  state_->target_gems = init_->target_gems;
  state_->displayed_gems = 1;
  state_->difficulty = init_->difficulty;
  state_->pit_phase = init_->pit_phase;
  state_->pit_fraction = init_->pit_fraction;
  state_->pose_frame = init_->pose_frame;
  state_->horizon[0] = 43;
  state_->horizon[1] = 43;
  state_->pit_counter = NATIVE_PIT_IRQS_PER_SECOND;
  state_->frame = 1;
  state_->page = 1;
  _prepare_actors(state_);
  _select_pose(state_);
  bonus_native_state_end_frame(state_);
}


void
bonus_native_state_clock(NativeBonusState *state_, u32 elapsed_usec_)
{
  u32 cycles;
  u32 fraction;
  u32 usec;

  assert(state_ != NULL);
  assert(state_->pit_phase < NATIVE_PIT_DIVISOR);
  assert(state_->pit_fraction < NATIVE_USEC);
  // Keep the shared hardware phase, including a possible second IRQ in one step.
  while(elapsed_usec_ != 0U)
    {
      usec = ((elapsed_usec_ > NATIVE_PIT_BLOCK_USEC) ? NATIVE_PIT_BLOCK_USEC : elapsed_usec_);
      elapsed_usec_ -= usec;
      fraction = state_->pit_fraction;
      if(usec == SIM_CLOCK_STEP_USEC)
        {
          cycles = NATIVE_PIT_STEP_CYCLES;
          fraction += NATIVE_PIT_STEP_FRACTION;
          if(fraction >= NATIVE_USEC)
            {
              fraction -= NATIVE_USEC;
              cycles++;
            }
        }
      else
        {
          u32 carry;

          fraction += (usec * NATIVE_PIT_NUMERATOR_PER_USEC);
          carry = (fraction / NATIVE_USEC);
          fraction -= (carry * NATIVE_USEC);
          cycles = ((usec * NATIVE_PIT_WHOLE_PER_USEC) + carry);
        }

      state_->pit_fraction = fraction;
      state_->pit_phase += cycles;
      while(state_->pit_phase >= NATIVE_PIT_DIVISOR)
        {
          state_->pit_phase -= NATIVE_PIT_DIVISOR;
          state_->pit_counter--;
          if(state_->pit_counter == 0U)
            {
              state_->pit_counter = NATIVE_PIT_IRQS_PER_SECOND;
              state_->time_seconds = (s16)(state_->time_seconds - 1);
            }
        }
    }
}


void
bonus_native_state_set_macro(NativeBonusState *state_, u8 macro_)
{
  assert(state_ != NULL);
  assert((state_->frame & 3U) == 0U);
  assert(state_->intro_ticks == 0U);
  state_->axis_x = (s16)((macro_ & 3U) - 1);
  state_->axis_y = (s16)(((macro_ >> 2) & 3U) - 1);
  state_->forward_edge = ((macro_ & 0x10U) != 0U);
  state_->jump_edge = ((macro_ & 0x40U) != 0U);
  if((macro_ & 0x80U) != 0U)
    {
      state_->result = 1;
      state_->finish_counter = 1;
    }
}


void
bonus_native_state_tick(NativeBonusState *state_, u32 held_, u32 pressed_)
{
  assert(state_ != NULL);
  assert(state_->page == (state_->frame & 1U));
  state_->jumped = 0;
  state_->collected_delta = 0;
  _step_controls(state_, held_, pressed_);
  if(state_->roll_ticks > 0)
    {
      state_->roll_ticks--;
      if((state_->roll_ticks > 20) && (state_->speed < 20))
        state_->speed++;
    }

  _step_jump(state_);
  if(state_->finish_counter != 0U)
    {
      state_->finish_counter++;
      state_->speed = 0;
      if(state_->turn_speed < 30)
        state_->turn_speed++;
    }

  state_->idle_ticks++;
  _step_motion(state_);
  // 3:50d8..51f4 occurs before the actor pass; time pickups update HUD next frame.
  if((state_->time_seconds != state_->last_hud_seconds) &&
     (state_->finish_counter == 0U))
    {
      if(state_->time_seconds <= 0)
        {
          state_->finish_counter = 1;
          state_->result = 3;
        }

      state_->last_hud_seconds = state_->time_seconds;
    }

  // 3:51a3..51e3 checks the incremented spin before a pickup can restore time.
  if((state_->time_seconds <= 0) && (state_->finish_counter == NATIVE_TIMEOUT_FADE_FRAME))
    state_->play_sound(NATIVE_SOUND_TIMEOUT);

  if(state_->displayed_gems != state_->gems)
    {
      if(state_->gems > 999U)
        state_->gems = 999;
      if(state_->displayed_gems < state_->gems)
        state_->displayed_gems++;
      else if(state_->displayed_gems > state_->gems)
        state_->displayed_gems--;
    }

  _prepare_actors(state_);
  _select_pose(state_);
}


void
bonus_native_state_end_frame(NativeBonusState *state_)
{
  assert(state_ != NULL);
  state_->frame++;
  state_->page = (state_->frame & 1U);
}


static
int
_project_actor(const NativeBonusState *state_,
               NativeBonusBasis       *basis_,
               NativeBonusProjection  *projection_,
               u16                    world_x_texels_,
               u16                    world_y_texels_)
{
  s16 dx;
  s16 dy;
  s16 depth;
  s16 across;

  assert(state_ != NULL);
  assert(projection_ != NULL);
  assert((state_->zoom >= NATIVE_ZOOM_MIN) && (state_->zoom <= NATIVE_ZOOM_GROUND));
  assert(state_->angle <= (NATIVE_ANGLE_MASK + 1U));
  dx = (s16)((u16)((world_x_texels_ + 16U) << 2) - (u16)(state_->pos_x >> 9));
  dy = (s16)((u16)((world_y_texels_ + 16U) << 2) - (u16)(state_->pos_y >> 9));
  if((dx <= -450) || (dx >= 450) || (dy <= -450) || (dy >= 450))
    return 0;
  if(!basis_->ready)
    {
      s32 divisor = (1024 - state_->zoom);
      // At theta512, 3:1004 reads the adjacent pointer's offset, not sine(0).
      s32 sine = (state_->angle == 512U) ? 2800 : state_->sine[(state_->angle * 2U)];
      u32 cosine_index = (((state_->angle + 128U) & NATIVE_ANGLE_MASK) * 2U);

      basis_->sine = (sine / divisor);
      basis_->cosine = (state_->sine[cosine_index] / divisor);
      basis_->ready = 1;
    }

  // MUL's high word is discarded before CWD/IDIV at3:1031..1042 and108d..109e.
  depth = (s16)((s16)((dx * basis_->sine) - (dy * basis_->cosine)) / 64);
  if((depth <= -41) || (depth > 450))
    return 0;
  projection_->y = (s16)((2024 / (depth + 41)) + 112);
  across = (s16)((s16)((dx * basis_->cosine) + (dy * basis_->sine)) / 64);
  projection_->x = (s16)((((s32)across * 50) / ((depth / 4) + 20)) + 160);
  projection_->depth = (s16)(depth + 100);
  return ((projection_->y > 0) && (projection_->y < 210) &&
          (projection_->x > -8) && (projection_->x < 320));
}


int
bonus_native_state_project(const NativeBonusState *state_,
                           NativeBonusProjection  *projection_,
                           u16                    world_x_texels_,
                           u16                    world_y_texels_)
{
  NativeBonusBasis basis;

  basis.ready = 0;
  return _project_actor(state_, &basis, projection_, world_x_texels_, world_y_texels_);
}


static
void
_step_controls(NativeBonusState *state_, u32 held_, u32 pressed_)
{
  u32 keys;

  state_->blocked_keys &= held_;
  state_->blocked_keys &= ~pressed_;
  keys = (held_ & (~state_->blocked_keys));
  if(state_->intro_ticks != 0U)
    {
      state_->intro_ticks--;
      state_->angle = (u16)(state_->angle - 4U);
      return;
    }

  if(state_->finish_counter != 0U)
    {
      state_->roll_ticks = 0;
      state_->axis_x = 0;
      state_->axis_y = 0;
      state_->forward_edge = 0;
      state_->jump_edge = 0;
      return;
    }

  state_->braking = 0;
  // Keyboard paths are deliberately sequential: opposing held keys both act.
  if((((keys & ControlLeft) != 0U) || (state_->axis_x == -1)) &&
     (state_->hit_ticks == 0U))
    {
      state_->idle_ticks = 0;
      if(state_->axis_x == -1)
        {
          if((state_->turn_speed > -4) && ((state_->frame & 3U) == 0U))
            state_->turn_speed--;
        }
      else if(state_->turn_speed > -5)
        state_->turn_speed = (s16)(state_->turn_speed - state_->page);
    }
  else if(((keys & ControlRight) == 0U) && (state_->axis_x != 1) &&
          (state_->turn_speed < 0))
    state_->turn_speed++;

  if((((keys & ControlRight) != 0U) || (state_->axis_x == 1)) &&
     (state_->hit_ticks == 0U))
    {
      state_->idle_ticks = 0;
      if(state_->axis_x == 1)
        {
          if((state_->turn_speed < 4) && ((state_->frame & 3U) == 0U))
            state_->turn_speed++;
        }
      else if(state_->turn_speed < 5)
        state_->turn_speed = (s16)(state_->turn_speed + state_->page);
    }
  else if(((keys & ControlLeft) == 0U) && (state_->axis_x != -1) &&
          (state_->turn_speed > 0))
    state_->turn_speed = (s16)(state_->turn_speed - state_->page);

  if(((keys & ControlB) != 0U) && (state_->hit_ticks == 0U))
    {
      state_->idle_ticks = 0;
      state_->roll_ticks = 60;
      state_->blocked_keys |= ControlB;
    }

  state_->forward_gap++;
  if(state_->forward_gap > 10000U)
    state_->forward_gap = 1000;
  if((((keys & ControlUp) != 0U) || (state_->forward_edge != 0U)) &&
     (state_->hit_ticks == 0U))
    {
      if(((u8)state_->forward_gap >= 2U) && ((u8)state_->forward_gap <= 5U))
        {
          state_->roll_ticks = 60;
          state_->forward_edge = 0;
          state_->blocked_keys |= ControlUp;
          keys &= ~ControlUp;
        }

      state_->forward_gap = 0;
      state_->idle_ticks = 0;
      if(state_->speed < 10)
        state_->speed = (s16)(state_->speed + state_->page);
    }
  else if(((keys & ControlDown) == 0U) && (state_->axis_y != 1) &&
          (state_->roll_ticks == 0) && (state_->speed > 0) &&
          ((state_->frame & 3U) == 1U))
    state_->speed--;

  if(((keys & ControlDown) != 0U) || (state_->axis_y == 1))
    {
      state_->idle_ticks = 0;
      if(state_->speed > -8)
        {
          if(state_->zoom == NATIVE_ZOOM_GROUND)
            {
              if((state_->speed > 7) && (state_->braking == 0U))
                {
                  // 3:4cc2..4ce7 plays STOP1 only on the ground-speed clamp.
                  state_->play_sound(NATIVE_SOUND_BRAKE);
                  state_->speed = 7;
                }

              if(state_->speed > -2)
                state_->braking = 1;
              if(state_->forward_edge != 0U)
                state_->braking = 0;
            }

          state_->speed = (s16)(state_->speed - state_->page);
        }
    }
  else if(((keys & ControlUp) == 0U) && (state_->speed < 0))
    state_->speed = (s16)(state_->speed + state_->page);

  if(((keys & ControlA) != 0U) || (state_->jump_edge != 0U))
    {
      state_->idle_ticks = 0;
      if((state_->hit_ticks == 0U) && (state_->zoom_velocity >= 8))
        _start_jump(state_);
    }
}


static
void
_start_jump(NativeBonusState *state_)
{
  assert(state_->zoom_velocity >= 8);
  state_->zoom = NATIVE_ZOOM_GROUND;
  state_->y_offset = 0;
  state_->zoom_velocity = -8;
  state_->y_velocity = -4;
  state_->jump_phase = (s16)(state_->frame & 7U);
  state_->jumped = 1;
  // Both manual launch (3:4d88) and floor launch (3:4441) use slot one.
  state_->play_sound(NATIVE_SOUND_JUMP);
}


static
void
_step_jump(NativeBonusState *state_)
{
  if(state_->zoom_velocity >= 8)
    {
      state_->zoom = NATIVE_ZOOM_GROUND;
      state_->y_offset = 0;
      return;
    }

  if((state_->frame & 7U) == (u16)state_->jump_phase)
    state_->y_velocity = (s16)(state_->y_velocity + 1);
  state_->y_offset = (s16)(state_->y_offset + state_->y_velocity);
  if(state_->y_offset > 0)
    state_->y_offset = 0;
  if((state_->frame & 3U) == ((u16)state_->jump_phase & 3U))
    state_->zoom_velocity = (s16)(state_->zoom_velocity + 1);
  state_->zoom = (s16)(state_->zoom + state_->zoom_velocity);
  if(state_->zoom > NATIVE_ZOOM_GROUND)
    state_->zoom = NATIVE_ZOOM_GROUND;
  else if(state_->zoom < NATIVE_ZOOM_MIN)
    state_->zoom = NATIVE_ZOOM_MIN;
}


static
u8
_terrain_at(const NativeBonusState *state_, u32 x_, u32 y_)
{
  u16 map_index;
  u16 pixel_index;
  u16 tile_offset;

  map_index = (u16)(((y_ >> 16) << 8) + (x_ >> 16));
  // SHL AX,10 is a WORD operation before the far-pointer arithmetic.
  tile_offset = (u16)(state_->grid[map_index] << 10);
  pixel_index = (u16)((((y_ >> 11) & 31U) << 5) + ((x_ >> 11) & 31U));
  return g_NATIVE_TERRAIN_CLASS[(state_->tiles[(u16)(tile_offset + pixel_index)] >> 4)];
}


static
void
_step_motion(NativeBonusState *state_)
{
  s16 dx;
  s16 dy;
  s16 steps;
  s16 step;
  u8 terrain;
  u8 sampled;
  u32 probe_x;
  u32 probe_y;
  s32 moved_x = 0;
  s32 moved_y = 0;

  state_->angle = ((state_->angle + (u16)state_->turn_speed) & NATIVE_ANGLE_MASK);
  dx = (s16)(state_->sine[(state_->angle * 2U)] / 128);
  dy = (s16)((s16)(-state_->sine[(((state_->angle + 128U) & NATIVE_ANGLE_MASK) * 2U)]) /
             128);
  steps = (s16)(state_->speed - (state_->y_offset / 16));
  if(steps < 0)
    {
      dx = (s16)(-dx);
      dy = (s16)(-dy);
      steps = (s16)(-steps);
    }

  // The first sample is one step ahead before the loop, exactly3:3fcd..4016.
  probe_x = (((state_->pos_x + NATIVE_PROBE_OFFSET) & NATIVE_POSITION_MASK) + dx);
  probe_y = (((state_->pos_y + NATIVE_PROBE_OFFSET) & NATIVE_POSITION_MASK) + dy);
  terrain = 0;
  for(step = 0; step < steps; step++)
    {
      if(dx != 0)
        {
          probe_x += dx;
          sampled = _terrain_at(state_, probe_x, probe_y);
          if((sampled == 1U) || ((state_->zoom < NATIVE_ZOOM_WATER) && (sampled == 2U)))
            {
              probe_x -= dx;
              dx = 0;
            }
          else
            moved_x += dx;

          if(terrain == 0U)
            terrain = sampled;
        }

      if(dy != 0)
        {
          probe_y += dy;
          sampled = _terrain_at(state_, probe_x, probe_y);
          if((sampled == 1U) || ((state_->zoom < NATIVE_ZOOM_WATER) && (sampled == 2U)))
            {
              probe_y -= dy;
              dy = 0;
            }
          else
            moved_y += dy;

          if(terrain == 0U)
            terrain = sampled;
        }
    }

  if(steps <= 0)
    terrain = _terrain_at(state_, probe_x, probe_y);
  _apply_floor(state_, terrain);
  state_->pos_x = ((state_->pos_x + moved_x) & NATIVE_POSITION_MASK);
  state_->pos_y = ((state_->pos_y + moved_y) & NATIVE_POSITION_MASK);
  state_->tile_x = (u16)(state_->pos_x >> 16);
  state_->tile_y = (u16)(state_->pos_y >> 16);
}


static
void
_apply_floor(NativeBonusState *state_, u8 terrain_)
{
  assert(terrain_ <= 5U);
  if((terrain_ == 1U) && (state_->speed > 12) && (state_->hit_ticks == 0U))
    {
      state_->hit_ticks = 1;
      state_->hit_phase = (state_->frame & 3U);
      state_->speed = (s16)(-state_->speed);
      state_->roll_ticks = 0;
      state_->blocked_keys |= ControlB;
    }

  if(((terrain_ == 2U) || (terrain_ == 3U)) && (state_->zoom > NATIVE_ZOOM_WATER))
    {
      if((state_->roll_ticks > 0) && (state_->speed > 10))
        state_->speed = 10;
      else if((state_->roll_ticks <= 0) && (state_->speed > 5))
        state_->speed = 5;
    }

  if((terrain_ == 4U) && (state_->zoom > NATIVE_ZOOM_WATER))
    {
      state_->idle_ticks = 0;
      if(state_->zoom_velocity >= 8)
        _start_jump(state_);
    }

  if((terrain_ == 5U) && (state_->zoom > NATIVE_ZOOM_WATER))
    {
      state_->angle++;
      if(state_->turn_speed < 8)
        state_->turn_speed++;
    }
}


static
void
_prepare_actors(NativeBonusState *state_)
{
  u16 row;
  u16 col;
  u16 map_index;
  u16 origin;
  u8 event;
  u8 *props;
  const u8 *anim;
  NativeBonusActor *actor;
  NativeBonusProjection projection;
  NativeBonusBasis basis;

  basis.ready = 0;
  state_->actor_count = 0;
  //3:13ca..1431 snapshots all64 map bytes before collection.
  // Each native event index references shared mutable animation state.
  origin = (u16)((((state_->tile_y - 4U) & 255U) << 8) +
                 ((state_->tile_x - 4U) & 255U) + 0x0404U);
  for(row = 0; row < 8U; row++)
    {
      for(col = 0; col < 8U; col++)
        {
          map_index = (u16)(origin + (row * 256U) + col);
          event = state_->event_map[map_index];
          if(event == 0U)
            continue;
          props = _event_props(state_, map_index, event);
          if(props[4] > state_->difficulty)
            continue;
          anim = (state_->anims + (props[5] * NATIVE_ANIM_BYTES));
          props[6] = (u8)(props[6] + state_->page);
          if(anim[6] <= props[6])
            props[6] = 0;
          if(!_project_actor(state_,
                             &basis,
                             &projection,
                             (u16)(((state_->tile_x - 4U + col) & 255U) << 5),
                             (u16)(((state_->tile_y - 4U + row) & 255U) << 5)))
            continue;
          actor = &state_->actors[state_->actor_count];
          actor->map_index = map_index;
          actor->sprite = anim[(7U + props[6])];
          actor->repeat = props[11];
          actor->projection = projection;
          state_->actor_count++;
          _collect_actor(state_, actor, props);
        }
    }
}


static
void
_collect_actor(NativeBonusState       *state_,
               const NativeBonusActor *actor_,
               const u8               *props_)
{
  const NativeBonusProjection *projection = &actor_->projection;
  u8 type = props_[7];

  if((projection->depth >= 180) || (projection->x <= 96) || (projection->x >= 204) ||
     (projection->y <= 150) || (projection->y >= 190) ||
     ((state_->zoom <= NATIVE_ZOOM_WATER) && (actor_->repeat <= 1U)))
    return;
  if(type != 8U)
    {
      state_->event_map[actor_->map_index] = 0;
      state_->collected_delta++;
    }

  // 3:1567..1596 dispatches the descriptor before the effect, in contact order.
  // A reflector's zero slot is silent and must not take a mixer voice.
  if((type != 0U) && (props_[NATIVE_EVENT_SOUND] != 0U))
    state_->play_sound(props_[NATIVE_EVENT_SOUND]);
  if(type == 1U)
    {
      state_->time_seconds = (s16)(state_->time_seconds + 60);
      if(state_->time_seconds > 599)
        state_->time_seconds = 599;
    }
  else if(type == 2U)
    {
      state_->gems++;
    }
  else if(type == 7U)
    {
      state_->finish_counter = 1;
      state_->result = 2;
    }
  else if(type == 8U)
    {
      if(state_->speed >= 0)
        {
          state_->speed = (s16)(-5 - state_->speed);
          if(state_->speed < -30)
            state_->speed = -30;
        }
      else
        {
          state_->speed = (s16)(5 - state_->speed);
          if(state_->speed > 30)
            state_->speed = 30;
        }
    }
}


static
void
_select_pose(NativeBonusState *state_)
{
  u16 orientation;

  if(state_->intro_ticks != 0U)
    {
      orientation = (((640U - state_->angle) & NATIVE_ANGLE_MASK) / 64U);
      state_->player_sprite = state_->poses[orientation];
    }
  else if(state_->finish_counter != 0U)
    {
      orientation = (((512U - state_->angle) & NATIVE_ANGLE_MASK) / 64U);
      state_->player_sprite = state_->poses[orientation];
    }
  else if(state_->roll_ticks > 0)
    {
      if((state_->frame & 3U) == 0U)
        state_->pose_frame = (s16)(state_->pose_frame + 1);
      if(state_->pose_frame > 3)
        state_->pose_frame = 0;
      state_->player_sprite = (u8)(state_->pose_frame + 34);
    }
  else if(state_->zoom < NATIVE_ZOOM_GROUND)
    {
      if(state_->y_velocity < -3)
        state_->player_sprite = 10;
      else if(state_->y_velocity < 0)
        state_->player_sprite = 11;
      else if(state_->y_velocity < 2)
        state_->player_sprite = 12;
      else if(state_->y_velocity < 4)
        state_->player_sprite = 13;
      else
        state_->player_sprite = 19;
    }
  else if(state_->speed != 0)
    _step_walk_pose(state_);
  else
    _step_idle_pose(state_);

  if(state_->hit_ticks != 0U)
    _step_hit_pose(state_);
  state_->horizon[state_->page] = (s16)(state_->y_offset + 94);
  //3:19d3..19e8 runs after queue preparation/player pose, not on gem collision.
  if((state_->finish_counter == 0U) && (state_->gems >= state_->target_gems))
    {
      state_->result = 0;
      state_->finish_counter = 1;
    }
}


static
void
_step_walk_pose(NativeBonusState *state_)
{
  u16 divisor;

  if(state_->speed > 64)
    state_->speed = 64;
  else if(state_->speed < -64)
    state_->speed = -64;
  if(state_->braking != 0U)
    {
      if((state_->speed >= 10) && (state_->speed <= 65))
        state_->player_sprite = 15;
      else if((state_->speed == 9) || (state_->speed == 6) ||
              (state_->speed == 3) || (state_->speed == 0))
        state_->player_sprite = 18;
      else if((state_->speed == 8) || (state_->speed == 5) || (state_->speed == 2))
        state_->player_sprite = 16;
      else
        state_->player_sprite = 17;
      return;
    }

  if(state_->speed < 0)
    {
      if(state_->speed <= -12)
        divisor = 2;
      else if(state_->speed < -7)
        divisor = 3;
      else
        divisor = 6;
      if((state_->frame % divisor) == 0U)
        state_->pose_frame = (s16)(state_->pose_frame - 1);
      if(state_->pose_frame < 0)
        state_->pose_frame = 9;
    }
  else
    {
      if(state_->speed >= 10)
        divisor = 3;
      else if(state_->speed > 5)
        divisor = 6;
      else
        divisor = 16;
      if((state_->frame % divisor) == 0U)
        state_->pose_frame = (s16)(state_->pose_frame + 1);
    }

  if(state_->pose_frame >= 10)
    state_->pose_frame = 0;
  state_->player_sprite = (u8)state_->pose_frame;
}


static
void
_step_idle_pose(NativeBonusState *state_)
{
  u16 pose;

  if(state_->idle_ticks <= 200U)
    {
      if(state_->turn_speed < -3)
        state_->player_sprite = 28;
      else if(state_->turn_speed > 3)
        state_->player_sprite = 21;
      else
        state_->player_sprite = 19;
      return;
    }

  if(state_->idle_ticks == 201U)
    {
      state_->idle_phase = (state_->frame % 6U);
      state_->idle_frame = 0;
    }
  else if((state_->frame % 6U) == state_->idle_phase)
    state_->idle_frame++;

  state_->idle_ticks = 400;
  pose = state_->idle_frame;
  if((pose == 0U) || (pose == 13U))
    state_->player_sprite = 29;
  else if((pose >= 1U) && (pose <= 12U))
    state_->player_sprite = (u8)(30U + ((pose - 1U) % 4U));
  else
    state_->idle_ticks = 0;
}


static
void
_step_hit_pose(NativeBonusState *state_)
{
  if((state_->frame & 3U) == state_->hit_phase)
    state_->hit_ticks++;
  if(state_->hit_ticks <= 2U)
    state_->player_sprite = 38;
  else if(state_->hit_ticks <= 8U)
    state_->player_sprite = (u8)(state_->hit_ticks + 36U);
  else if(state_->hit_ticks <= 20U)
    {
      state_->speed = 0;
      state_->player_sprite = 45;
    }
  else
    state_->hit_ticks = 0;
}


static
u8 *
_event_props(const NativeBonusState *state_, u16 map_index_, u8 event_)
{
  if(event_ < 16U)
    return (state_->events + (event_ * NATIVE_EVENT_BYTES));
  // NativeRLE leaves403f untouched. Its retained event byte can select a
  // MAIN descriptor half beyond the256-byte Bonus bank. The lifecycle owner
  // lends that exact alias, including persistent animation-byte mutations.
  assert(map_index_ == 0x403fU);
  assert(state_->hole_event != NULL);
  return state_->hole_event;
}
