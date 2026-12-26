/* Copyright (c) 2026. Native original Jazz guardian simulation. */
#pragma once

#include "bullets.h"
#include "game.h"

// Borrows the level EVN1 range and resolves exact level/type GDN3 records.
// Original animation and sprite resources remain owned by the event runtime.
void BossInit(const u8 *p_, const u8 *end_);
// After BossInit, returns this level's 16-aligned atlas snapshot extent.
u32 BossNativeDrawStorageBytes(void);
// After Level prepares its final atlas owner, before native admission/capture.
// Borrows exactly BossNativeDrawStorageBytes() from the level owner once.
// BossShutdown invalidates it before atlas reuse; no allocation or payload clear.
void BossPrepareNativeDrawStorage(void);
void BossShutdown(void);
// Cleanup visits all48 actors; the original47-byte flag clear preserves slot47.
// Effects, current tick/RNG and already-captured presentation remain owned.
void BossClearNativeActors(void);
// Initialize/update the unshaken playfield viewport before simulation.
void BossSetCamera(s32 x_, s32 y_);
// Shared native48 traversal owns the tick, admission, motion and contact order.
void BossBeginNativeTick(u32 tick_, int gate_);
void BossEndNativeTick(void);
int BossAdmitNative(u32 cell_, u32 slot_);
void BossStepNative(u32 index_, u32 slot_, s32 player_x_, s32 player_y_);
void BossContactNative(u32 index_, s32 player_x_, s32 player_y_);
void BossReleaseNative(u32 index_);
// Permanent marker2 remains claimed after the death sequence releases its slot.
int BossNativeTombstone(u32 index_);
u32 BossNativeSourceCell(u32 index_);
int BossNativePosition(u32 index_, s32 *x_, s32 *y_);
// Actor-pass capture precedes the shared death countdown/terminal transition.
// Returns the immutable native type; presentation never invokes this stage.
u16 BossSnapshotNative(u32 index_, u32 slot_);
// Read the settled signed height and selected native slot without advancing state.
// Level owns global E196/icon publication and the separate late bar/dirty record.
// The bar reads current EventNativeVisualFlash(slot) after the projectile pass.
int BossNativeBannerState(s32 *height_, u32 *native_slot_);
// queue_flags_ is the settled outer event's original deferred bit, never live template state.
void BossDrawNativeSlot(Item bitmap_, u32 slot_, s32 camera_x_, s32 camera_y_, u32 queue_flags_);
void BossDrawEffects(Item bitmap_, s32 camera_x_, s32 camera_y_);

// Raw4 movement47 uses its already-admitted physical native48 slot.
// Returns slot+1 on success, zero only for a missing matching template.
int BossSpawnTemplate(u32 native_slot_, u32 type_, s32 x_, s32 y_, s32 facing_);
// Query one physical native48 slot, never an authored placement-list index.
int BossTemplateActive(u32 native_slot_);
// Rectangle hits and TNT wounds are dispatched in shared native-slot order.
int BossShotNative(u32 index_, const ProjectileRect *shot_, ProjectileHit *hit_);
int BossWoundNative(u32 index_, u32 damage_, ProjectileHit *hit_);
int BossTargetNative(u32 index_, s32 bird_x_, s32 bird_y_, int facing_);
// Original9:0883: animation bit7 emits six moving pieces; flags are separate.
void BossSpawnEffect(u32 animation_, s32 x_, s32 y_, u32 flags_);
// Original9:03a6: animated body piece in the same eight moving-effect slots.
void BossSpawnMovingEffect(u32 animation_, s32 x_, s32 y_, s32 dx_, s32 dy_);
// Original9:02f3: current sprite in the existing eight moving-effect slots.
// Horizontal velocity is pixels; the native vertical velocity begins at -1.
void BossSpawnContactEffect(u32 sprite_, s32 x_, s32 y_, s32 dx_);
