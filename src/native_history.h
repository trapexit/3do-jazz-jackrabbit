#pragma once

#include "types.h"

/* Physical VGA addresses that survive the next gameplay terrain/HUD seed. */
enum
  {
    NativeHistory_BAND_WORDS = 1008,
    NativeHistory_BANDS = 4,
    NativeHistory_WORDS = (NativeHistory_BAND_WORDS * NativeHistory_BANDS),
    NativeHistory_BYTES = (NativeHistory_WORDS * 2)
  };

/* Physical starts in compact word order. Each band is half-open. */
extern const u16 g_NATIVE_HISTORY_STARTS[NativeHistory_BANDS];

/* Storage is caller-owned and four-byte aligned; no function allocates. */
void native_history_clear(u16 *words_);
void native_history_capture(u16 *words_, const u16 *physical_);
void native_history_restore(u16 *physical_, const u16 *words_);

/* count_ consecutive physical words from first_, wrapping at 65536. */
int native_history_span_intersects(u16 first_, u32 count_);

/* NULL means the physical word is replaced before the next gameplay sample. */
u16 *native_history_word(u16 *words_, u16 address_);
const u16 *native_history_const_word(const u16 *words_, u16 address_);

/* Each nibble represents one VGA plane; mask_ selects destination nibble bits. */
void native_history_write(u16 *words_, u16 address_, u16 value_, u16 mask_);

enum
  {
    NativeBonusContext_SECTION_BYTES = 40,
    NativeBonusContext_DESCRIPTOR_BYTES = 16,
    NativeBonusContext_HOLE_OFFSET = 0x403f,
    NativeBonusContext_EPISODE_GRID = 0xbb,
    NativeBonusContext_EPISODE_EVENT = 0xc0,
    NativeBonusContext_STARTUP_GRID = 0x9d,
    // RTM GlobalAlloc41cd flags0,size10000 calls40ea: rep stosw clears all64KiB.
    NativeBonusContext_INITIAL_EVENT = 0
  };

// Persistent native bank holes and the only two retained descriptor identities.
// An ordinary C0 alias and the episode MAIN96 alias share main96, never copies.
typedef struct NativeBonusContext
{
  u8 grid;
  u8 event;
  u8 ordinary_event;
  u8 ordinary[NativeBonusContext_DESCRIPTOR_BYTES];
  u8 main96[NativeBonusContext_DESCRIPTOR_BYTES];
} NativeBonusContext;

typedef struct NativeBonusContextView
{
  u8 grid;
  u8 event;
  u8 *hole_event;
} NativeBonusContextView;

// Startup only: RTM BSS and the original 64KiB graphics allocation are zeroed.
void native_bonus_context_init(NativeBonusContext *context_);
// Exact BHT1 only. Failure leaves the persistent owner unchanged.
int native_bonus_context_world(NativeBonusContext *context_, const u8 *bytes_, u32 size_);
// Actual episode picture-cache load; never resets mutable MAIN96 bytes.
void native_bonus_context_episode(NativeBonusContext *context_);
void native_bonus_context_get(NativeBonusContext *context_, NativeBonusContextView *view_);
// Bonus may collect the hole to zero; descriptors stay borrowed and persistent.
void native_bonus_context_retain(NativeBonusContext *context_, u8 grid_, u8 event_);

