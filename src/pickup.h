/*
 * Copyright (c) 2026. 3DO port of Jazz Jackrabbit (DOS).
 *
 * Level events: pickups spawned from the grid's event bytes.
 */

#pragma once

#include "bullets.h"
#include "game.h"
#include "indexed_cel.h"

#include "event.h"
#include "native_actor.h"

// All authored cells stay in JLV; only the original48 live copies are resident.
#define MAX_EVENT_CHILDREN 48

/* One EAN2 frame with loader-normalized signed-byte sprite offsets. */
typedef struct {
    u16 sprite;
    s8 ox;
    s8 oy;
} EventFrameRef;

// Reserve the bounded final sprite owner once after display creation, before
// audio/menu allocation. Scene shutdown expires borrowed members, not this owner.
// Required reservation failure logs and busy-waits.
void EventReserveSprites(void);

// Borrows the idle startup VRAM reservation until the exclusive scene owner ends.
// Requires EventShutdown first; invalid ownership or extent panics.
void *EventBorrowSpriteStorage(u32 bytes_);
// Borrows the aligned unused tail of the live scene's SBK2 reservation. The
// scene owner must release its view before EventShutdown; no payload is moved.
// Zero size/missing live owner/insufficient tail capacity is a required panic.
void *EventBorrowSpriteTailStorage(u32 bytes_);
// Optional fixed suffix after SBK2, the full EAN owner and the published orb end.
// The WORLD renderer must detach it before EventShutdown or exclusive reuse.
void *EventBorrowForegroundTail(u32 bytes_);


// Parse the required EVN1/EVM3 metadata and borrow the complete mutable grid.
// Loads the shared sprite/animation banks; final-camera admission is explicit.
int EventInit(const u8 *p, const u8 *end);

void EventShutdown(void);
// Rebase only camera X/Y delta baselines; preserve physical P, half/front, scan and actor state.
void EventResetCameraOrigin(void);
// Full gameplay entry only: admit at the final camera using carried source clock,
// then install tick0. Never use for pause/resume, soft restore or a second scan.
void EventResetNativeAdmission(void);
// Original cleanup visits48 slots but clears only flags0..46; slot47 survives.
void EventClearNativeActors(void);
// Genuine level/death restart clears encounter counters and the Diamond token.
void EventResetNativeCounters(void);
// Delayed checkpoint restoration admits the complete window without cold resets.
void EventAdmitNativeWindow(void);

// Start an ordinary outer pump, including paused/slow-motion frozen pumps.
// Clear only ephemeral last-update admission; never native world/history state.
void EventBeginFrame(void);

// One admitted native frame: actor motion, incremental admission, then contact.
// A genuine paused shell admits none and leaves the native world unchanged.
void EventUpdate(s32 px, s32 py);
// Read-only copy of an occupied ordinary native slot, including2/4/21.
int EventReadNative(u32 slot_, NativeActor *out_);

// This outer frame's admission (0 frozen,1 updated) and e200 gate; no advance.
u32 EventNativeSteps(void);
int EventNativeAccelerationGate(void);
// Shared process e200 latch. Bonus sets1 on entry and toggles only admitted ticks.
// Does not change the native tick, physical page origin, camera or actor state.
void EventSetNativeAccelerationGate(int half_);
// Published after committed camera movement and native increment, before contacts.
u32 EventNativeTick(void);
s32 EventNativeCameraDeltaX(void);
int EventNativeStopped(void);
u16 EventNativeKills(void);
u16 EventNativeItems(void);
// Boss final death shares the original16-bit encounter counter.
void EventAddNativeKill(void);
u16 EventNativeTntAnimation(void);
// One original DD3C visual owner shared by ordinary actors and guardians.
u8 EventNativeVisualFlash(u32 slot_);
void EventNativeWoundFlash(u32 slot_);
// Immutable native template byte1; raw4 definitions index their native slot.
u32 EventNativeAllowance(u32 definition_);
// Previous settled native support survives until the next PREtick player probes.
int EventNativePlayerSupported(void);
// Original e1e0 side overhang from the accepted platform rectangle; bridge is0.
int EventNativePlayerSupportEdge(void);

// Immutable grid template sampled before player input, independently of actors.
typedef struct EventPlayerEnvironment
{
  s16 dx;
  s16 dy;
  u8 direct;
  u8 align;
} EventPlayerEnvironment;

int EventNativePlayerEnvironment(s32 center_x_, s32 bottom_y_, int airborne_,
                                 EventPlayerEnvironment *out_);

// Native9:01c2: spawn a real event template, not a projectile. Coordinates are
// pixel left/raw Y origins; facing is signed. Zero means no admitted free slot.
// Dynamic templates copy native strength and do not apply grid difficulty bonuses.
int EventSpawnTemplate(u32 type_, s32 x_, s32 raw_y_, s32 facing_);
// Original occupancy-tier retirement; presentation never changes this state.
int EventNativeChildOutside(s32 x_, s32 y_);
// Guardian companions reserve the same physical native48 slots as raw4/grid.
// Returns the reserved native slot+1, or zero when no physical slot is free.
int EventRegisterBossChild(void);
u16 EventNativePageOrigin(void);
// Scene-immutable eligibility from allowed resident movement42 sources.
// Cached at EventInit, cleared at EventShutdown; no world-ID or draw-time scan.
int EventHasNativePainter(void);

// Draw settled actor slots in ascending order within the active level queue.
// Standalone drawing with no active queue runs both queues, low before high.
// Requires a bound native view and no open indexed list. Does not advance simulation.
void EventDraw(Item bmp_, s32 cam_x_, s32 cam_y_);

int EventAnimFrame(u16 anim, u8 frame, EventFrameRef *out);
// Raw frame index0..18, including original slots beyond the declared length.
// Both frame accessors return original loader-normalized offsets.
int EventRawAnimFrame(u16 animation_, u8 frame_, EventFrameRef *out_);
// Loaded native header[7], independent of the declared length, including0/255.
u16 EventAnimFirstSprite(u16 animation_);
// Borrowed full logical member; ABSENT differs from present transparent geometry.
// All returned views expire at EventShutdown, before the bank owner is reused.
IndexedCelStatus EventSpriteMember(u16 sprite_, IndexedCelMember *out_);
// Scene-bound source identity; generation survives detach and advances on bind.
const IndexedCelBank *EventSpriteBank(void);
const u8 *EventAnimInfo(u16 anim);
int EventAnimLength(u16 anim);
int EventAnimShoot(u16 anim, u32 phase, s32 *x, s32 *y);
// One original normalized frame rectangle, relative quarter-X/pixel-Y bounds.
// Offsets are normalized once by the frame accessor, with signed-byte wrap.
int EventNativeFrameRect(u16 animation_, u8 frame_, Rect *out_);
// Actual player animation/linked-frame collision, not a fixed body approximation.
int EventNativePlayerOverlap(s32 x_, s32 y_, u32 width_, u32 height_);
// Original body contact: primary player frame inset one quarter at both sides,
// versus the target's current animation and linked frames.
int EventNativePlayerContact(u16 animation_, u8 frame_, s32 x_, s32 y_);
// Raw frame addressing preserves cross-record aliases and the complete native
// safety-initialized synthetic record128; never length-clamps/modulos raw frames.
int EventNativeRawFrameRect(u16 animation_, u8 frame_, Rect *out_);
int EventAnimOffset(u16 anim);
int EventSpriteOffset(u16 sprite, s32 *x, s32 *y);
// Original A1c4 low header-height byte, excluding the decoded masked extra row.
u32 EventSpriteHeight(u16 sprite_);
u16 EventMiscAnim(int slot);
// Ascending native48 rectangle hit. sound_x is the pre-substep projectile origin.
int EventProjectileHit(const ProjectileRect *shot_, int damage_, ProjectileHit *hit_);
// Immediate PREactor TNT: up to2HP once per occupied positive-strength slot.
// The return counts wounded actors, never fire admission; empty-world firing is valid.
int EventDetonate(s32 pixel_center_x_, s32 pixel_bottom_y_);
// Bird targeting is latched before each actor moves, not queried after motion.
int EventBirdTarget(void);
// Original9:1442 decrements every visual slot once, before projectile queries.
void EventBeginProjectilePass(void);
// EVM3 retains every original native multi byte, including the byte27 seed.
// Movement28 uses unsigned piece count/deflection and quarter-X spacing.
// Other movements use their original signed fields and chain geometry.
int EventMultiA(int t);
int EventMultiB(int t);
int EventPieceSize(int t);
int EventPieces(int t);
int EventAngle(int t);
// Original raw speed byte, including zero and255. Out-of-range types return0.
int EventSpeedDiv(int t);

/* PTHS movement paths: steps point into the level blob as
 * stepCount * (i8 dy, i8 dx) pairs; the stored dx is the source dx
 * divided by 4 -- multiply by 4 at the call site.  EventPath
 * returns NULL and EventPathLen 0 when idx is out of range or the
 * blob has no PTHS section. */
const u8 *EventPath(int idx);
int EventPathLen(int idx);


/* Latched when the player collects the Diamond (modifier 37) -
 * the secret-exit token; read and cleared by the level loop. */
int EventDiamondTaken(void);

int EventScore(void);

/* Add bonus points to the level score (boss kill). */
void EventAddScore(int points);

