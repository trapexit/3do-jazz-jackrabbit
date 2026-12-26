#pragma once

#include "types.h"

// Borrowed map storage uses the original segment offsets, not port coordinates.
// Sine is the 1024-word original interleaved table (theta indexes every 2 words).
// events is the mutable 256-byte, 16-record BONUSMAP descriptor bank.
typedef struct NativeBonusStateInit
{
  const s16 *sine;
  const u8 *grid;
  const u8 *tiles;
  const u8 *anims;
  const u8 *poses;
  u8 *event_map;
  u8 *events;
  // Native DS(C54c+event*16) alias when retained map403f contains an ID>=16.
  // NULL is allowed only if that retained cell contains a normal Bonus event.
  u8 *hole_event;
  // Required synchronous sink for original one-based sound slots, including preload.
  void (*play_sound)(u32 index_);
  u32 pit_phase; // Incoming shared PIT input-cycle phase, strictly below17045.
  u32 pit_fraction; // Incoming subcycle numerator, strictly below1000000.
  s16 pose_frame; // Incoming DS2884, not reset by native Bonus entry.
  s16 time_seconds;
  u16 target_gems;
  u16 start_x;
  u16 start_y;
  u8 difficulty;
} NativeBonusStateInit;

typedef struct NativeBonusProjection
{
  s16 x;
  s16 y;
  s16 depth;
} NativeBonusProjection;

// Snapshot before collection: removed events still draw on their pickup frame.
typedef struct NativeBonusActor
{
  NativeBonusProjection projection;
  u16 map_index;
  u8 sprite;
  u8 repeat;
} NativeBonusActor;

typedef struct NativeBonusState
{
  const s16 *sine;
  const u8 *grid;
  const u8 *tiles;
  const u8 *anims;
  const u8 *poses;
  u8 *event_map;
  u8 *events;
  u8 *hole_event; // Borrowed mutable16-byte native MAIN descriptor half.
  u32 pos_x; // DS286c: unsigned tile16.16, modulo 24 bits.
  u32 pos_y; // DS2870: unsigned tile16.16, modulo 24 bits.
  u16 tile_x; // DS285c: census origin, initially predates preload's +8 X displacement.
  u16 tile_y; // DS285e.
  u32 pit_phase; // Input-cycle phase modulo17045; shared across level ownership.
  u32 pit_fraction; // Fractional input-cycle numerator, denominator1000000.
  u32 blocked_keys; // Native key bytes cleared by roll/double-forward.
  u16 frame; // DSe18a, current frame; init has consumed the frame1 preload draw.
  u16 page; // DSe200, frame & 1, not a presentation/VBL counter.
  u16 angle; // DS2882: theta512.
  s16 zoom; // DS288c: 400..600, original perspective divisor.
  s16 y_offset; // DS285a: signed player screen-altitude offset.
  s16 speed; // DS2858: signed count of native collision substeps.
  s16 turn_speed; // DS2856: signed theta512 units per native frame.
  s16 y_velocity; // DS2876.
  s16 zoom_velocity; // DS2878.
  s16 jump_phase; // DS2874: launch frame modulo8.
  s16 axis_x; // DS3e62: optional recorded native joystick axis.
  s16 axis_y; // DS3e64.
  s16 horizon[2]; // DS2860/2862: last player Y+94 written on each native page.
  s16 pose_frame; // DS2884: shared walk/roll animation phase.
  s16 roll_ticks; // DS2896.
  s16 time_seconds; // DS3e4a, asynchronous PIT countdown.
  s16 last_hud_seconds; // DS3e4c, sampled before actor collection.
  u16 target_gems; // DS2f56.
  u16 gems; // DS78e4.
  u16 displayed_gems; // DS018e: approaches actual by one per native frame.
  u16 idle_ticks; // DS2f44.
  u16 idle_phase; // DS2f46.
  u16 idle_frame; // DS2f48.
  u16 hit_ticks; // DS2f4a.
  u16 hit_phase; // DS2f4e.
  u16 forward_gap; // DS2f52, unsigned low-byte double-forward comparison.
  u16 intro_ticks; // DS289a: 64 input-frozen introductory frames.
  u16 actor_count;
  u8 player_sprite; // DSe253: actual original sprite index.
  u8 braking; // DS2898.
  u8 finish_counter; // DSe666: active0, terminal1..61.
  u8 result; // DSe41a: 0success (when terminal),1demo end,2exit,3timeout,8quit.
  u8 difficulty; // DSe41c.
  u8 pit_counter; // DS3e48: countdown from69.
  u8 forward_edge; // DSe230: recorded/joystick fire, not keyboard roll.
  u8 jump_edge; // DSe231.
  u8 jumped;
  u8 collected_delta;
  void (*play_sound)(u32 index_);
  NativeBonusActor actors[64];
} NativeBonusState;

// No allocation. Pointers remain borrowed until exit; only hole_event may be NULL as specified above.
// Produces the original frame1 actor snapshot; caller rasterizes that on physical page0.
// Returned frame/page are 2/0, ready for the first interactive-loop tick.
void bonus_native_state_init(NativeBonusState *state_, const NativeBonusStateInit *init_);
// Clock is explicit and independent of frame count; omit calls while paused/frozen.
void bonus_native_state_clock(NativeBonusState *state_, u32 elapsed_usec_);
// Apply one enabled MACRO byte when frame%4==0 and intro_ticks==0.
// Finish spins still consume playback; a sentinel resets result1/finish1.
// The caller passes held=pressed=0 for replay, retaining the original axis path.
void bonus_native_state_set_macro(NativeBonusState *state_, u8 macro_);
// One original loop iteration. held/pressed use the existing Control* processed-pad bits.
// Produces actor/pose snapshot; caller rasterizes before ending this frame.
void bonus_native_state_tick(NativeBonusState *state_, u32 held_, u32 pressed_);
void bonus_native_state_end_frame(NativeBonusState *state_);
// Original 3:0f8c projection, including signed 16-bit intermediate truncation.
int bonus_native_state_project(const NativeBonusState *state_,
                               NativeBonusProjection *projection_,
                               u16 world_x_texels_,
                               u16 world_y_texels_);
