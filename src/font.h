/*
 * Copyright (c) 2026. 3DO port of Jazz Jackrabbit (DOS).
 *
 * Original bitmap text, dedicated PANEL HUD and FONTS.000 pause CELs.
 */

#pragma once

#include "indexed_cel.h"
#include "types.h"

#define FONT_MESSAGE_READY 0
#define FONT_MESSAGE_TIME_UP 1

// HDB3 retains all120 HIX2 identities:119 GDB3 glyphs plus real QPN3 PANEL42.
#define HUD_DIGIT_COUNT 13
#define HUD_WEAPON_FIRST HUD_DIGIT_COUNT
#define HUD_WEAPON_COUNT 6
#define HUD_WEAPON_ROWS 26
#define HUD_WEAPON_ID_SHIFT 5
#define HUD_WEAPON_ROW_MASK ((1U << HUD_WEAPON_ID_SHIFT) - 1U)
#define HUD_PAUSE_INDEX (HUD_WEAPON_FIRST + HUD_WEAPON_COUNT)
#define HUD_MESSAGE_FIRST (HUD_PAUSE_INDEX + 1)
#define HUD_MESSAGE_COUNT 2
#define HUD_ENERGY_FIRST (HUD_MESSAGE_FIRST + HUD_MESSAGE_COUNT)
#define HUD_ENERGY_COUNT 20
#define HUD_NATIVE_PANEL_INDEX (HUD_ENERGY_FIRST + HUD_ENERGY_COUNT)
#define HUD_NATIVE_CACHE_TEXT_FIRST (HUD_NATIVE_PANEL_INDEX + 1)
#define HUD_NATIVE_CACHE_TEXT_COUNT 40
#define HUD_NATIVE_TALLY_FIRST (HUD_NATIVE_CACHE_TEXT_FIRST + HUD_NATIVE_CACHE_TEXT_COUNT)
#define HUD_TALLY_COUNT 37
#define HUD_NATIVE_MEMBER_COUNT (HUD_NATIVE_TALLY_FIRST + HUD_TALLY_COUNT)
#define HUD_GLYPH_MEMBER_COUNT (HUD_NATIVE_MEMBER_COUNT - 1)
// The one tracked startup VRAM file owner retains its existing49152-byte cap.
#define HUD_BANK_CAPACITY 49152U
#define HUD_BANK_HEADER_BYTES 32U
#define HUD_PANEL_HEADER_BYTES 16U
#define HUD_PANEL_WIDTH 336U
#define HUD_PANEL_ROWS 32U
#define HUD_PANEL_WORDS (HUD_PANEL_WIDTH / 4U)
// Split LOW4/HIGH4 overlay words: 13 digits, six weapons, twenty energy glyphs.
#define HUD_DIGIT_WORDS 2U
#define HUD_DIGIT_ROWS 7U
#define HUD_WEAPON_WORDS 16U
#define HUD_ENERGY_ROWS 7U
#define HUD_OVERLAY_PLANE_WORDS ((HUD_DIGIT_COUNT * HUD_DIGIT_WORDS * HUD_DIGIT_ROWS) + \
                                 (HUD_WEAPON_COUNT * HUD_WEAPON_WORDS * HUD_WEAPON_ROWS) + \
                                 (HUD_ENERGY_COUNT * HUD_ENERGY_ROWS))
#define HUD_OVERLAY_BYTES (HUD_OVERLAY_PLANE_WORDS * 4U)
#define HUD_NATIVE_HEADER_BYTES 16
#define HUD_NATIVE_DIRECTORY_BYTES 12
// HIX2: magic, BE32 total, BE16 count, BE16 zero, BE32 stream offset.
// Each directory entry is BE32 offset, BE16 width/height, BE32 byte length.
// Full original index bytes use0x80 only for original FONTS key254.
// PANEL42 is opaque336x32 with sourcepitch320; cache43..82 is opaque8x8.
// FONTS19..21 and83..119 retain original0..31 plus key128.


typedef struct NativeTallyView
{
  int phase;
  s32 time;
  s32 enemies;
  s32 items;
  s32 perfect;
  s32 score;
} NativeTallyView;

typedef struct FontGameMessage
{
  IndexedCelMember packed;
  s32              x;
} FontGameMessage;

Err FontInit(void);
// Binds fresh aligned final-owner HDB3 bytes once, without allocation or copying.
// Publishes neither glyph nor panel state until the entire wrapper is admitted.
// Failure leaves published Font state untouched; C6 fixups may modify input, so
// malformed required data must panic, never retry that owner. Success borrows it.
IndexedCelStatus font_hud_bind(void *bytes_, u32 size_);
// Original IDs remain stable. PANEL42 returns ABSENT with a cleared descriptor;
// it is a QPN3 panel, never a fake generic indexed CEL member.
IndexedCelStatus font_hud_member(IndexedCelMember *out_, u32 member_);
// Copies32 opaque rows from the admitted panel into disjoint caller-owned u16
// LOW/HIGH planes. Units are native four-pixel words, pixel0 in bits0..3.
// 1<=visible_words<=84, stride>=visible; capacity applies independently to BOTH
// planes and must cover (31*stride)+visible words. This permits the smaller
// HIGH4 BB08-inclusive owner, while leaving LOW4's additional cache words alone.
// Destinations must not overlap each other, Font metadata or the immutable
// startup HUD owner. All geometry/capacity/nonalias validation precedes writes.
// Failure writes nothing. Neither palettes nor any NativeNibble state changes.
IndexedCelStatus font_panel_copy(u16 *low_, u16 *high_, u32 capacity_words_,
                                u32 stride_words_, u32 visible_words_);

typedef struct FontHudWords
{
  const u16 *glyphs;
  u16 *low;
  u16 *high;
} FontHudWords;
struct NativeNibble;
// Optional cold decode into HUD_OVERLAY_BYTES of aligned Level atlas tail.
// Publishes only a complete opaque overlay, borrowing the live history planes
// for this Level lifetime. A decline does not publish the view or touch history.
int font_decode_hud_overlays(FontHudWords *out_, u16 *words_,
                             const struct NativeNibble *history_,
                             const IndexedCelBank *sprites_);
// FontInit precedes drawing. Non-nested scope uses the Level shared clone pool.
// Synchronous flushes preserve piece order and fail before later pieces draw.
void font_begin_hud(Item bmp_);
void font_end_hud(void);
// True only between font_begin_hud/font_end_hud. Lets a hardware WORLD
// compositor keep the existing HUD glyph writes on their indexed path.
int font_hud_active(void);
// A non-null word view is only for the admitted ordinary full-frame PANEL:
// aligned native placements, GAME_VIEW_H panel origin, valid ring and energy.
// NULL retains the generic ordered indexed submissions.
void font_draw_hud_number(Item bmp_, s32 x_, s32 y_, u32 value_, int digits_,
                          const FontHudWords *words_);
void font_draw_hud_ammo(Item bmp_, s32 panel_y_, int ammo_, const FontHudWords *words_);
// Row identities encode (weapon << 5) | source_row; the ring contains 26 entries.
void font_draw_hud_weapon(Item bmp_, s32 panel_y_, const u16 *rows_, u32 head_,
                          const FontHudWords *words_);
void font_draw_hud_energy(Item bmp_, s32 panel_y_, int width_, int color_,
                          const FontHudWords *words_);
// Five original PAUSE glyphs at112,30; caller owns admission and frozen display.
void font_draw_pause(Item bmp_);
// Four original DEMO glyphs; same admission rules as font_draw_pause.
void font_draw_demo(Item bmp_);
// Publishes the original per-glyph queue and returns the equivalent packed
// CEL view and its origin. The view borrows the resident Font owner.
void font_draw_game_message(FontGameMessage *out_, Item bmp_, int message_, s32 y_);
// Original FONTS.000 proportional glyphs; values are native score units.
// Quarter-column quantization plus the original fine-plane shift cancels pan.
// Root queues phase2 VALUES before water and draws LABELS directly afterwards.
// Phase3 draws LABELS then VALUES, both directly; callers own those stage scopes.
void font_draw_native_tally_values(Item bmp_, s32 camera_x_, const NativeTallyView *view_);
void font_draw_native_tally_labels(Item bmp_, s32 camera_x_, const NativeTallyView *view_);
