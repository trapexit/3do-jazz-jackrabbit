/*
 * Copyright (c) 2026. 3DO port of Jazz Jackrabbit (DOS).
 *
 * Pseudo-3D bonus stages (BONUS.000 / BONUSMAP.### data).
 */

#pragma once

#include "types.h"

/*
 * GS_BONUS state. BonusEnter loads bonus map `map` (0-29) from
 * Jazz/bonusdata.bin plus source-index metadata and the shared tileset/sprites.
 * BonusSim owns the original59.713-Hz native movement, collision, zoom and pose;
 * BonusDraw only presents that state. The original64-frame intro precedes input.
 * A jumps; B starts a finite roll (also two quick Up presses); X requests QUIT Y/N.
 * Collecting every gem wins (extra life), the timer or an exit sign
 * loses. A campaign bonus resumes its advance; standalone returns to menu.
 *
 * A header-authenticated e44a=0 attract recording reuses this state with its
 * explicit Bonus map and 1024-byte tape slot. Normal-level attract recordings
 * use LevelQueueDemo instead. Demo play never persists a life or score, any pad
 * press returns to the menu, and completion/timeout returns to the menu too.
 */
#define BONUS_DEMO_MAP 0
Err BonusEnter(int map);
void BonusExit(void);
void BonusSim(void);
// Only Main's multi-step catch-up may defer protected page 1 floor writes.
void BonusAdvanceBegin(void);
void BonusAdvanceEnd(void);
void BonusDraw(void);
// Rebase only the continuously running PIT phase after a frozen Bonus wait.
void BonusNativeClockResume(void);

// Pending quit freezes simulation/palette; BonusDraw retains the scene and prompt.
// Acceptance follows the existing lost-bonus campaign/menu routing immediately.
void BonusRequestQuit(void);
int BonusIsQuitPending(void);
void BonusCancelQuit(void);
void BonusAcceptQuit(void);
// Draws native PAUSE at X=124; caller owns paused presentation timing and Y.
void BonusDrawPause(s32 y_);
// Read-only scene-owned displayed palette; valid only while Bonus is resident.
u16 BonusNativePaletteColor(u32 index_);
/* Queue a specific corridor for the next BonusEnter (-1 = the
 * menu's map selection); consumed by the entry call. */
void BonusQueueMap(int map);
int BonusTakeMap(int fallback);
/* Non-consuming shell peek; attract playback bypasses the retail message. */
int BonusPendingLoadingMap(int fallback);
/* Queue an authored e44a=0 demonstration with explicit map and 1-based tape. */
void BonusQueueDemo(int map, int slot);
int BonusIsDemo(void);


