/* Copyright (c) 2026. Native Jazz Jackrabbit projectile state. */
#pragma once

#include "game.h"

#define MAX_BULLETS 16
#define BULLET_RECORD_BYTES 20

// Native X/width units are four world pixels; Y/height units are world pixels.
typedef struct ProjectileRect
  {
    s32 x;
    s32 y;
    u16 width;
    u16 height;
    u16 sprite;
    u16 impact_width; // Width after ordinary consumption, distinct from query width.
    s8 dx; // Signed stored native horizontal velocity, before movement/reflection.
  } ProjectileRect;

// sound_x is the stored, pre-motion projectile origin in world pixels.
// A successful target query fills movement/play_impact for original9:1c84;
// death and guardian branches own their separate sound timing.
typedef struct ProjectileHit
  {
    s32 sound_x;
    u32 movement;
    int play_impact;
  } ProjectileHit;

// Borrows validated scene BULT records; NULL/zero releases the scene reference.
void BulletsSetDefinitions(const u8 *records_, u32 bytes_);
void BulletsShutdown(void);
// A valid trigger returns1 even when full: original ammunition/cadence is spent
// before slot admission. Paths allocate independently, so RF can admit one half.
int bullet_fire(s32 x_, s32 y_, int facing_, int definition_, s32 player_dx_);
// Returns the number of admitted children/projectiles. Raw4 dispatches native
// event templates before consulting the projectile pool, including zero-X paths.
int bullets_spawn_enemy(u32 definition_, s32 x_, s32 y_, s32 facing_);
u32 bullets_target_death_animation(u32 movement_);
// DOS aimed-shooter routing: fire only a primary path intersecting the player.
int bullets_aim_enemy(u32 definition_, s32 x_, s32 y_, s32 px_, s32 py_,
                      int heading_, int fire_);
// One shared sixteen-slot pass after EventUpdate, then LevelEndNativeTick once.
// Native0 freezes occupancy/motion/draw snapshots; native1 queues before moving.
int BulletsUpdate(void);
// Raw21 commands retain logical tile IDs until Level consumes the settled queue.
// Their source lookup is late; painter order and the pre-actor TNT prefix stay intact.
void BulletsAppendNativeTile(u16 tile_, s32 world_x_, s32 world_y_);
// Visits the settled tile commands the next draw submits, in draw order. Start
// *cursor_ at zero; world coordinates match the draw's FC arguments.
int BulletNextNativeTile(u32 *cursor_, s32 *world_x_, s32 *world_y_);
void BulletDrawBeforeActors(Item bmp_, s32 cam_x_, s32 cam_y_);
void BulletDrawAll(Item bmp_, s32 cam_x_, s32 cam_y_);
int BulletCount(void);
