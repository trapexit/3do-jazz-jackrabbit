/*
 * Copyright (c) 2026. 3DO port of Jazz Jackrabbit (DOS).
 *
 * Level data shared between renderer and simulation.
 */

#pragma once

#include "types.h"
#include "game.h"
#include "indexed_cel.h"

#define TILE_GRAN   4     /* mask cells are 4x4 pixels */

#define MAX_PANIM_SLOTS 44
#define PANIM_BANK_COUNT 4
#define PANIM_SOURCE_SLOTS (MAX_PANIM_SLOTS * PANIM_BANK_COUNT)

typedef struct {
    u16 sprite;
    s8 ox;
    s8 oy;
} AnimFrameRec;

typedef struct {
    s32 x;                /* 16.16 */
    s32 y;
    s32 dx;
    s32 dy;
    s8 facing;
    u8 onGround;
    u8 anim;
} Player;

typedef struct {
    u16 lw;
    u16 lh;
    u8 startX;
    u8 startY;
    u8 *blob;             /* borrowed final scene owner; expires at LevelExit */
    u32 blobSize;
    u8 *grid;             /* row-major: tile, bit7 black matte | event0..127 */
    u8 *mask;             /* per-tile 8x8 solidity bits */
    u8 paletteEffect;
    u8 skyOrbFlag;
    u8 skyOrbTile;
    u16 backgroundRGB;
    const u8 *skyPalette; /* two original 256-color RGB15 palettes, BE words */
    const u8 *nativeEnvironment; /*25 original bytes, borrowed until LevelExit */
    s16 nativeEnemies[3]; /* original easy/hard/turbo tally denominators */
    s16 nativeItems;      /* original signed item tally denominator */

    /* Original player-slot animation identities, decoded from JAN1. */
    u16 nSlots;
    u16 slotAnim[MAX_PANIM_SLOTS];
    // Four original44-word banks are borrowed BE bytes; only the active bank is mutable.
    const u8 *playerAnimBanks;
    // Original authored destination bytes; only the pair99,99 is terminal.
    int nextLevel;

    int nextWorld;
    // Native base/target and the authoritative waved surface, 16.16 pixels.
    // Rendering, swimming and floating actors share waterY; only water_base
    // moves toward waterTarget. WATR's legacy +17 target is decoded at load.
    s32 waterY;
    s32 waterTarget;
    s32 water_base;
    u8 hasWater;
    const char *eventAnimPath;
    const char *eventSpriteDir;
    const u8 *spritePresent;
    u8 abilityAnim[11];
    u8 miscAnim[4];
    const u8 *eventDetails;
    u16 eventDetailCount;
} Level;

/* Original JJ1 player animation slots; CELs retain native sprite identities. */
#define PA_LWALK   0
#define PA_RWALK   1
#define PA_LJUMP   2
#define PA_RJUMP   3
#define PA_LSPIN   4
#define PA_RSPIN   5
#define PA_LFALL   10
#define PA_RFALL   11
#define PA_LSTAND  18
#define PA_RSTAND  19
#define PA_LRUN    28
#define PA_RRUN    29
#define PA_LDIE    30
#define PA_RDIE    31

extern Level gLevel;

// Reserve reusable final atlas/JLV2 owners and the common panel after display creation.
// Required reservation/read/parse failures log context and busy-wait.
void LevelReserveAssets(void);

// Exclusive non-level scene storage; no allocation. Release every borrowed view
// before LevelEnter overwrites the atlas. Invalid extent or a live bank panics.
void *LevelBorrowAtlasStorage(u32 bytes_);

// Borrow a view ending at the atlas tail. The caller owns the non-overlap
// relationship to earlier borrows and must release it before atlas reuse.
void *LevelBorrowAtlasTailStorage(u32 bytes_);

Err LevelEnter(int index);
void LevelExit(void);

// Presentation-only recovery after a failed VRAM CEL load. Returns zero while
// native level history is bound or no scratch owner exists; otherwise frees it.
u32 LevelReleaseHardwareScratch(void);
int LevelEpisodeStart(int episode);

static __inline int LevelIsSolid(const Level *lv, s32 px, s32 py)
{
    int col;
    int row;
    int idx;
    int tile;
    u8 bits;

    /* Off-map is solid, as in the original: keeps the player inside
     * the world on the left/right edges and below the floor. */
    if (px < 0 || py < 0)
        return 1;

    col = px >> 5;
    row = py >> 5;
    if (col >= lv->lw || row >= lv->lh)
        return 1;

    idx = (row * lv->lw + col) * 2;
    tile = lv->grid[idx];
    if (tile == 0)
        return 0;

    bits = lv->mask[(tile << 3) + ((py >> 2) & 7)];
    return (bits >> ((px >> 2) & 7)) & 1;
}
// One unpaused WORLD frame includes PRE, actors, projectiles, effects and paint.
// The outer shell presents that completed image once; no elapsed-time catch-up.
void LevelStep(void);
void LevelDraw(void);
// Restores this level's deadline after native pause; the shared PIT keeps running.
void LevelNativeClockResume(void);
// Shared Source timer borrow for LEVEL pause and world modal owners.
void LevelNativeClockSuspend(void);
// Native actor traversal advances this camera exactly once before publishing its clock.
int LevelNativeCompletionPhase(void);
void LevelAdvanceNativeCamera(void);
// Actor origin in full pixels; Level derives the signed native camera target.
void LevelBeginNativeCompletion(s32 actor_x_pixels_, s32 actor_y_pixels_);
void LevelBeginNativeSecret(u8 level_, u8 world_);
void LevelSetNativeCheckpointCamera(s32 x_, s32 y_);
// POSTtick status precedes contacts, including the life-terminal owner reset.
void LevelStepNativePlayerStatus(void);
int level_is_fading(void);
void LevelClearNativeCameraOffsets(void);
void LevelCollectNativeTime(void);
void LevelBeginNativeTeleport(s32 native_left_pixels_, s32 native_top_pixels_);
// The combined post-projectile effect stage is guarded by the current native pass.
void LevelEndNativeTick(void);
// Source marker126 body probes precede admission, then POSTtick player status.
void LevelApplyNativeMapHazards(void);
// Cache index0..15 aliases physical tile240+index; source IDs remain0..255.
void LevelNativeCacheBlock(u32 cache_, u32 source_);
void LevelNativeDamageBlock(u32 cache_, u32 damaged_tile_);
void LevelNativeReleaseBlock(u32 cache_, u32 source_);
void LevelNativeReplaceBlockTile(u32 cell_, u8 tile_);
// Resolve the logical tile through the current pointer map at actual FC consumption.
void LevelDrawNativeTileCommand(Item bitmap_, u16 tile_, s32 world_x_, s32 world_y_,
                                s32 camera_x_, s32 camera_y_);
// One shared finite CCB pool; append flushes synchronously rather than truncating.
// Lists are exclusive, borrow immutable members/live PLUTs, and stamp native
// physical history centrally. Callers must not issue duplicate source stamps.
void LevelBeginIndexedList(IndexedCelList *list_, Item bitmap_);
void LevelSetIndexedQueueFlags(IndexedCelList *list_, u32 flags_);
void LevelAppendIndexedMember(IndexedCelList *list_, const IndexedCelMember *member_,
                               s32 x_, s32 y_, u32 material_);
// Resolves the live SBK2 slot itself. Projectile callers retain tight view
// culling; event callers already applied their wider submission bounds.
void LevelAppendQueuedSprite(IndexedCelList *list_, u16 sprite_, s32 x_, s32 y_,
                              u32 flags_, u32 material_, int cull_to_view_);
void LevelAppendIndexedView(IndexedCelList *list_, const IndexedCelMember *member_,
                             s32 x_, s32 y_, u32 source_y_, u32 rows_, u32 width_);
void LevelEndIndexedList(IndexedCelList *list_);
void LevelDrawIndexedMember(Item bitmap_, const IndexedCelMember *member_,
                             s32 x_, s32 y_, u32 material_);
int LevelNativeNibbleActive(void);
// Active painter queue (0 or 0x80); -1 outside the ordered world passes.
s32 LevelNativeQueuePass(void);
void LevelDrawNative42(Item bitmap_, u16 sprite_, s32 world_left_, s32 queue_y_,
                       s32 camera_x_, s32 camera_y_, u32 queue_flags_);
// Resident modals borrow an exclusive atlas tail. Unbound fullscreen borrowers
// park the four protected bands in the persistent screen tail before reuse.
void *LevelBorrowModalScreenStorage(u32 bytes_);
u32 LevelModalScreenStorageCapacity(void);
// Level-sized, 16-byte-aligned logical Boss snapshot owner, before modal storage.
void *LevelBorrowNativeBossDrawStorage(u32 bytes_);
// Actual4:1a1d ordered canonical terrain-ring copy; no clock/queue changes.
void LevelRestoreNativeModalHistory(void);
// Scene painters can overwrite HUD pixels on the rotating display buffers.
void LevelForgetHardwareHud(void);
// Shell scene transitions express the original mode1/mode2 clear boundary.
void LevelNativeHistorySceneEnter(int state_);
// Bonus uses its own native planar pages and writes this compact physical view.
u16 *LevelNativeHistoryBeginBonus(void);
// Paired HIGH4 for the first three compact bands only (3024 words/6048 bytes).
// The fourth LOW4 cache band is outside the water HIGH4 address envelope.
u16 *LevelNativeHistoryBonusHigh(void);
void LevelNativeHistoryEndBonus(void);
// Borrowed mutable descriptor survives level/JLV/atlas release and Bonus reentry.
void LevelNativeBonusContextGet(NativeBonusContextView *view_);
void LevelNativeBonusContextRetain(u8 grid_, u8 event_);
void LevelNativeBonusEpisodeCache(void);
int LevelCurrentIndex(void);
// A successful entry changes identity even when the shell stays in GS_LEVEL.
u32 LevelGeneration(void);
// Reads a native animated-ramp RGB15 color from the resident tile palette.
// Requires a loaded level; owner/index failures panic rather than substitute colors.
u16 LevelNativePaletteColor(u32 native_index_);
const u16 *LevelNativePaletteGroup(u32 group_);
int LevelLoadPending(void);
// Native eligibility includes the original special difficulty flags.
int LevelDifficultyAllows(u32 required_);
// Simulation-owned committed full-pixel viewport; outputs must not be NULL.
void LevelCameraPosition(s32 *x_, s32 *y_);
// Read-only original362a scalar used by the PREcamera native pose resolver.
s32 LevelNativePlayerLook(void);
// Called once by native player input after horizontal control, before jump input.
void LevelStepNativePlayerLook(int supported_, s32 dx_, u32 buttons_);
void level_set_shake(s32 x, s32 y);
void LevelRollImpactShake(u8 horizontal_, u8 vertical_);
// Starts the exact RGB6 TNT fade,14-PREtick reverse owner and PREcamera shake.
void LevelBeginNativeTnt(void);
void LevelFlashNative(u8 red_, u8 green_, u8 blue_, u32 ticks_);
int LevelAnimFrame(u16 anim, u32 phase, AnimFrameRec *out);
u16 LevelAbilityAnim(u32 index);

/* Run-total score: banks each level's haul at LevelExit; reset when
 * a fresh run starts from the menu. The hiscore submission uses it. */
void LevelResetRunScore(void);
int LevelRunScore(void);

/* Queue an interrupted advance: >=0 resumes that level; -1 ends the
 * episode; -2 denotes a standalone bonus visit. Entry consumes a resume. */
void LevelQueueAdvance(int nextIndex);
/* Queue one authenticated normal-level attract tape (slots2..4). Entry applies
 * its authored route/difficulty without changing saved settings. */
void LevelQueueDemo(int slot_);
/* True for a queued or resident demonstration; physical input only exits it. */
int LevelIsDemo(void);
int LevelTakeEntryIndex(void);
/* Draw without consuming the route/save or beginning a campaign. */
void LevelDrawPendingLoading(void);
/* Finish or abandon a bonus without resetting the campaign score. */
GameState level_finish_bonus(void);
// Native campaign bonus selection advances only after a real campaign bonus win.
int level_bonus_map(void);
void level_bonus_won(void);
void level_cancel_bonus(void);


// Plays the authored postrun scene chain before its route or earned record consumer.
Err EndScreenEnter(void);
void EndScreenExit(void);
void EndScreenUpdate(void);

