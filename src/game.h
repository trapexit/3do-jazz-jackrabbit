/*
 * Copyright (c) 2026. 3DO port of Jazz Jackrabbit (DOS).
 *
 * Shared game state and helpers.
 */

#pragma once

#include "types.h"
#include "displayutils.h"
#include "graphics.h"
#include "save.h"
#include "native_history.h"

#define GAME_SCREEN_W   320
#define GAME_SCREEN_H   200
#define GAME_VIEW_H     167     /* DOS status panel starts on scanline 167. */

#define PANEL_H         32
/* Retail gameplay VGA timing; menus use a separate 70 Hz mode. */
#define GAME_NATIVE_HZ_MILLI 59713U
#define TILE_SIZE       32
#define LEVEL_LW        256
#define LEVEL_LH        64
#define GAME_BINDING_COUNT SAVE_BINDING_COUNT
// Exact NativeNibble front (140288 bytes), then the protected end-relative bands.
#define GAME_SCREEN_STORAGE_BYTES (140288U + NativeHistory_BYTES)
#define GAME_BINDING_BUTTON_COUNT SAVE_BINDING_BUTTON_COUNT

typedef enum {
    GS_TITLE,
    GS_MENU,
    GS_EPISODE,
    GS_DIFFICULTY,
    GS_LEVEL,
    GS_HISCORES,
    GS_INSTRUCT,
    GS_ORDER,
    GS_NAMEENTRY,
    GS_BONUS,
    GS_ENDSCREEN,
    GS_LOAD,
    GS_SAVE,
    GS_SETUP,
    GS_QUIT,
    GS_PLANET,
    GS_GAMEOPTIONS
} GameState;

typedef struct {
    ScreenContext sc;
    GameState state;
    u32 padButtons;
    u32 padPressed;
    int quit;
} Game;

extern Game gGame;

// Required assets never return a load failure or substitute data; they log
// path/phase and busy-wait. Successful file buffers transfer ownership to caller.
void game_asset_panic(const char *path_, const char *phase_);
Err GameLoadCel(const char *path, CCB **out);
/* Fullscreen scenes borrow one startup owner; expire pointers, never UnloadCel. */
void GameReserveScreen(void);
Err GameLoadScreenCel(const char *path_, CCB **out_);
// Resident gameplay modals borrow the bounded atlas tail. Other scenes borrow
// only the front capacity; compact native history always owns the final tail.
u32 GameScreenStorageCapacity(void);
u16 *GameNativeHistoryStorage(void);
void *GameBorrowScreenStorage(u32 bytes_);
// Loads directly into the final SDK-tracked DRAM or VRAM owner; release with
// UnloadFile, never FreeMem(owner, *outSize). Non-NULL path/outSize are required.
// Only success publishes raw file bytes in *outSize, not rounded block capacity.
// Required-load failures release acquired resources, then panic without returning.
void *GameLoadFile(const char *path, u32 *outSize, u32 memory_type_);

// Required original scene prefix, excluding extension; fullscreen owner is borrowed.
Err SceneEnter(const char *prefix_);
void SceneExit(void);
void SceneUpdate(void);
// Nonzero after the player answered no at a scene Y/N prompt.
int SceneDeclined(void);

// Shell-owned pause: LEVEL freezes only after its requested native image finishes.
int GameIsPaused(void);
// Pending requests belong to the current LEVEL generation, never a modal/bonus.
int GameNativePausePending(void);
// LEVEL calls only after a complete native graphics/water/palette stage, never Draw.
// Commits a valid request, discards elapsed/input debt; otherwise cancels it.
void GameCommitNativePause(void);
// Borrows the live, initially zeroed SDK bitmap only inside the shell LEVEL draw.
const Bitmap *GameOwnedLevelDrawBitmap(Item bitmap_);
// Same structural proof during LevelStep's native recording, before pause image.
const Bitmap *GameOwnedLevelPaintBitmap(Item bitmap_);
u32 GameTimeUsec(void);
// Refresh cached time after blocking scene/page admission; preserve simulation debt.
u32 GameSampleTimeUsec(void);
// Explicit shared PIT phase since the application clock epoch, not Bonus entry.
// Cycles are modulo17045; fraction is in millionths of one PIT input cycle.
void GameNativePitPhase(u32 *cycles_, u32 *fraction_);
// Increasing counterpart of original DS:3e4a: first PIT IRQ, then every69 IRQs.
// Uses the last shared clock sample, advances during menus/pause and wraps u32.
// A native wait of N units completes only when (current - entry) > N.
u32 GameNativeCountdown(void);
// Sample the timer device before arming a new level/life after blocking loads.
u32 GameSampleNativeCountdown(void);
// IRQs left before the next native countdown decrement (1..69).
// Modal return restores this divider, not the free-running PIT input phase.
u32 GameNativeCountdownDivider(void);
void GameRestoreNativeCountdownDivider(u32 divider_);
int GameHasResidentGameplay(void);
int GameGameplayState(void);
int GameIsSlowMotion(void);
void GameSetSlowMotion(int enabled_);
int GameGetDetail(void);
void GameSetDetail(int detail_);
int GameGetColorAnimation(void);
void GameSetColorAnimation(int animation_);
void GameSetSfxVolume(int percent_);
// Actions: LEFT, RIGHT, UP, DOWN, JUMP, FIRE, SPECIAL (indices 0..6).
// Physical sources: LEFT, RIGHT, UP, DOWN, A, B, C (indices 0..6).
// Invalid indices are programmer errors. Duplicate sources are permitted.
// Set/reset change settings in memory; the setup owner persists them.
int GameGetBinding(int action_);
void GameSetBinding(int action_, int button_);
void GameResetBindings(void);
// Last successful physical held snapshot, unaffected by bindings/suppression.
u32 GamePadRawButtons(void);
// Suppress held confirm/platform-command buttons and jump/fire/special sources
// until physical release. Rebase held/edge history and discard pending edges;
// ordinary held movement is retained unless it also drives a suppressed action.
void GameSuppressPadUntilRelease(void);
SaveGameStatus GameSaveSlot(int slot_, const char *name_);
SaveGameStatus GameLoadSlot(int slot_);

