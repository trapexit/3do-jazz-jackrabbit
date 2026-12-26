// Native event records retain DOS byte fields and quarter-X/pixel-Y coordinates.

#pragma once

#include "game.h"

typedef struct NativeActor
{
  u8  record[32];
  u8  cell_x;
  u8  cell_y;
  u16 home_x;
  u16 home_y;
  u16 x;
  u16 y;
} NativeActor;

// The DOS record ends after Y; ARMCC may align the next C array element to 44.
enum { NATIVE_ACTOR_FIELD_BYTES = 42 };
typedef char NativeActorFieldLayout[
  (offsetof(NativeActor, record) == 0 && offsetof(NativeActor, cell_x) == 32 &&
   offsetof(NativeActor, cell_y) == 33 && offsetof(NativeActor, home_x) == 34 &&
   offsetof(NativeActor, home_y) == 36 && offsetof(NativeActor, x) == 38 &&
   offsetof(NativeActor, y) == 40 &&
   offsetof(NativeActor, y) + sizeof(((NativeActor *)0)->y) == NATIVE_ACTOR_FIELD_BYTES)
  ? 1 : -1];

typedef struct NativeActorStep
{
  s16 player_x;
  s16 player_y;
  u16 camera_x;
  s16 camera_y;
  s16 water_y;
  u16 tick;
  u8  gate;
  u8  width;
  s16 animation_field5;
  u8  player_facing;
  u8  native_slot;
  u8  ridden;
  s8  definition_magnitude;
  u8  definition_rearm;
  u8  definition_period;
} NativeActorStep;

// Caller increments record[16] once per native tick and supplies current-frame
// width/4 and signed AINF[5] before movement. Excludes caller-owned bridge28
// and bouncing shot50, non-admitted movements25/37/38/40/45, and guardians.
// Returns1 only when16/58 releases its slot; caller owns admission bookkeeping.
// fine_x_ receives the already-computed native pixel phase. Special painters
// consume record7/28 and state; this function never submits rendering commands.
int native_actor_move(NativeActor *actor_, const NativeActorStep *step_, u8 *fine_x_);

// Movement 0 needs only the signed quarter-X positions, not terrain or frame geometry.
void native_actor_face_player(NativeActor *actor_, s16 player_x_);

// Exact original9:0002 passability: native quarter-X/pixel-Y, both11-bit wrapped.
int native_mask_passable(u16 x_, u16 y_);

// Exact original6:39f0 amplitude scaling, including doubled-amplitude word wrap.
s16 native_actor_wave(u16 angle_, u16 amplitude_);
// Shared signed-word displacement split, including the original negative fine-X.
u16 native_actor_wave_x(u16 home_x_, s16 dx_, u8 *fine_x_);
// Recovered1024 angular samples per turn, signed Q15.
s32 native_actor_sin(u32 angle_);
// Shared original32-bit stream starts at the executable's initialized seed0.
// Scene/admission owners must apply only proven explicit resets, never per actor.
u32 native_actor_random(u32 limit_);
void native_actor_random_reset(u32 seed_);
