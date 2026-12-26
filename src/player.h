/* Copyright (c) 2026. Native Jazz Jackrabbit player state. */
#pragma once

#include "level.h"
#include "types.h"

#define FIX_SHIFT 16
#define FIX_SCALE (1 << FIX_SHIFT)
#define ITOFIX(v) ((v) * FIX_SCALE)
#define FIXTOI(v) ((v) >> FIX_SHIFT)
#define FIXFLOOR(v, s) ((v) & ~((1 << (s)) - 1))
#define FIXCEIL(v, s) (FIXFLOOR(((v) + ((1 << (s)) - 1)), s))

#define PLAYER_MAX_ENERGY 32
/* Native X is the left edge; the port stores center X and bottom Y. */
#define PLAYER_BODY_HALF_WIDTH 16
#define PLAYER_BODY_HEIGHT 32
#define PLAYER_START_LIVES 3


void player_begin_run(void);
void PlayerInit(Player *p_, s32 tile_x_, s32 tile_y_);
// PRE native tick owns grid probes, immutable forces, input and integer physics.
// Already-paused consumers neither latch input nor move, fire or play contacts.
//3DO control adaptation keeps held ordinary jumps and edge-triggered water strokes.
void PlayerUpdate(Player *p_, Level *lv_, u32 buttons_);
int player_accepts_input(void);
// Holding Down on the ground this tick; some bosses aim differently then.
int player_is_ducking(void);
// Demo playback only: apply held jump and newly sampled weapon buttons.
void player_hold_tape_buttons(int jump_, int weapon_);
// True once after a weapon change that found no other loaded weapon.
int player_take_failed_weapon_select(void);
// POST-camera native tick: advances hurt/death/terminal state before event contacts.
void player_step_native_status(void);
// After projectiles/effects: expires native protection without an early wound window.
void player_step_native_effects(void);
// Native31-tick restoration is Level-owned; this state is not the e202 death byte.
int player_is_restoring(void);
void player_restore_checkpoint(void);
// Native teleport preserves checkpoint, inventory and velocity; installs120/121 mercy.
void player_restore_teleport(s32 native_left_pixels_, s32 native_top_pixels_);
// Original ammunition indices 0 toaster, 1 RF, 2 bouncer, 3 extra, 4 TNT.
void player_add_weapon_ammo(int index_, int count_);
void player_add_rapid_fire(void);
void player_set_checkpoint(s32 pixel_x_, s32 pixel_y_);
void player_set_flying(int enabled_);
// Original22..25 selects one of four complete44-word animation backup banks.
void player_collect_native_mode(u8 modifier_);
// POSTstatus presentation snapshots precede flash decrement and death's late Y+1.
int player_native_hurt_flash(void);
s32 player_native_draw_top(void);
//5:875f: resolve once AFTER all actors, BEFORE carrier/camera and POSTstatus.
void player_resolve_native_pose(void);
void player_end_native_level(void);
// Actual resolved ANIM/frame; physical X is native quarters, top is full pixels.
int player_native_current_pose(u16 *animation_, u8 *frame_, s32 *xq_, s32 *top_);
// Captured STATUS rendering uses full world-pixel left/top, including native bob.
int player_native_draw_pose(u16 *animation_, u8 *frame_, s32 *left_, s32 *top_);
u16 player_native_mode(void);
void player_body_origin(s32 *center_x_, s32 *bottom_y_);
// Commit e186 after native physics/forced relocation and again AFTER camera.
void player_commit_native_position(void);
u16 player_native_quarter_x(void);
void player_set_invincible(int steps_);
void player_add_jump_boost(void);
void player_add_bird(void);
// Scene-local simulation owns all phase/timers; drawing never advances state.
void player_draw_abilities(Item bmp_, s32 cam_x_, s32 cam_y_);
// Returns the last simulation-owned native slot, with firing/ability overrides.
// Returns -1 only without a player or during death (renderer owns death slots).
int player_animation_slot(void);
u32 player_animation_phase(void);
// Original-coordinate pose for sprite collision and pre-motion bird targeting.
int player_native_pose(u16 *animation_, u8 *frame_, s32 *x_, s32 *y_);
int player_native_bird(s32 *x_, s32 *y_, int *facing_);
int player_is_invincible(void);
int player_is_flying(void);
int player_has_bird(void);
int player_shield_hits(void);
// Original5:3839 permits shield body attacks only outside timed invulnerability.
int player_can_contact_attack(void);
// Consume one protection charge after a lethal contact attack, never on a wound.
void player_finish_contact_attack(void);
int player_weapon_type(void);
int player_weapon_ammo(int index_);
int player_fire_speed(void);
int player_hit_points(void);
int player_energy(void);
void player_checkpoint(s32 *pixel_x_, s32 *pixel_y_);
void PlayerDamage(int damage_);
// Environmental/timer death bypasses protection; lives change only at its terminal.
void player_kill(void);
void PlayerHeal(int amount_);
void PlayerFullHeal(void);
void PlayerAddLife(void);
void PlayerSetShield(int charges_);
// Duration is the authored word countdown in native ticks, including64000 sentinel.
void player_give_fast_feet_native(u32 ticks_);
// Native spring29 loads signed vertical authority, not a fabricated height target.
void player_spring_native(s8 launch_);
// Guardian environment motion: speed uses16.16 per16ms step.
s32 player_horizontal_speed(void);
void player_set_horizontal_speed(s32 dx_fix_);
// Original Queen pull changes full X directly, without masks or death admission.
void player_shift_horizontal(s32 pixels_);
// Native carrier displacement in full world pixels; sweeps every pixel, without a tile cap.
void player_carry_native(s32 dx_pixels_, s32 dy_pixels_);
// Scene-local forced relocation preserves velocity, checkpoint and campaign state.
void player_relocate(s32 pixel_x_, s32 pixel_y_);
// Native platform contact already passed5:373b: top-29 becomes public bottom=top+3.
void player_support_platform(s32 top_pixels_);
// Native bridge contact already tested its exact quarter-X / sprite-height box.
// Settles bottom at piece Y+2 (8:036a), without generic swept-platform heuristics.
void player_support_bridge(s32 piece_y_);
s32 PlayerFacingSign(void);
// Zero is the final playable attempt; negative means exhaustion after terminal death.
int PlayerLives(void);
int PlayerIsDying(void);
u32 player_death_phase(void);
int PlayerTakeGameOver(void);
// Blaster returns -1 (unlimited); other types return their remaining ammo.
int PlayerAmmo(void);
int PlayerEnergyPct(void);
