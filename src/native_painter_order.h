#pragma once

#include "native_nibble.h"

#include "stddef.h"

enum EpochEdgeLimit
{
  EpochEdgeLimit_REPLICAS = 3,
  EpochEdgeLimit_PIECES = (4 * EpochEdgeLimit_REPLICAS)
};

enum EpochDependencyLimit
{
  EpochDependencyLimit_PAGES = 2,
  EpochDependencyLimit_STAMPS = 32
};

// Half-open physical quad geometry. A word is origin + 84 * row + quad.
typedef struct EpochRect
{
  u16 origin;
  u8  first_quad;
  u8  end_quad;
  u8  first_row;
  u8  end_row;
} EpochRect;

typedef struct EpochSpan
{
  u32 first;
  u32 end;
} EpochSpan;

// These marks describe pending physical writes, not canonical R slots.
typedef enum EpochAction
{
  EpochAction_PENDING = 0,
  EpochAction_REPLAY,
  EpochAction_DROP
} EpochAction;

// Entries of each page are in strictly increasing global painter sequence.
// Multiple entries can name the same slot; slot order need not be painter order.
typedef struct EpochStamp
{
  u32       sequence;
  EpochRect rect;
  u16       slot;
  u8        action;
} EpochStamp;

typedef struct EpochPage
{
  const NativeNibbleRecordPage *records;
  EpochStamp                   *stamps;
  size_t                        count;
} EpochPage;

typedef struct EpochSweep
{
  EpochPage page[EpochDependencyLimit_PAGES];
  s32       camera_y;
  u8        selected;
  u8        wrapped;
} EpochSweep;

typedef enum EpochStatus
{
  EpochStatus_OK = 0,
  EpochStatus_UNKNOWN,
  EpochStatus_SOURCE,
  EpochStatus_DESTINATION,
  EpochStatus_ORDER
} EpochStatus;

// A half-open hull [first, end) with width actual words at every 84-word step.
typedef struct EpochEdgeWords
{
  u32 first;
  u32 end;
  u32 width;
} EpochEdgeWords;

typedef struct EpochEdgeSplits
{
  EpochEdgeWords pieces[EpochEdgeLimit_PIECES];
  u32            count;
} EpochEdgeSplits;

typedef struct EpochDependencyPage
{
  const EpochStamp *stamps;
  size_t            count;
  u32               edge_hits;
} EpochDependencyPage;

typedef struct EpochDependencyMasks
{
  u32 page[EpochDependencyLimit_PAGES];
} EpochDependencyMasks;

// Only defer validated immutable source-only stamps. Their rects cover every
// physical word they can change, including masked tails and offscreen carry.
// Replay must produce the same lane writes with no feedback. Page and entry
// owners must be disjoint and stable throughout preflight and use.
//
// For ordinary full history only: the caller certifies ready canonical backing
// with disjoint LOW/HIGH planes, no history-only filter, and all intervening
// operations fenced (or exactly settled) at the original order point.
// On success, replay REPLAY entries in global sequence before the first R,
// omit DROP entries, leave the unscheduled page pending, then run all original
// R calls in original order. On refusal, marks are unchanged: settle all
// pending writes in global sequence before running the original operation.
// The proof itself never changes canvas or R bytes.
EpochStatus
epoch_preflight_sweep(const EpochSweep *sweep_);

// Split a dry raw edge once, before scanning pending physical rectangles.
// The dry writer envelope is 0x0ad4..0x7c58 inclusive, in pre-fold background
// coordinates. The caller owns the fixed list; UNKNOWN clears it if supplied
// and requires settlement.
EpochStatus
epoch_edge_split(EpochEdgeSplits *splits_, const EpochRect *raw_);

// True only on word intersection for valid inputs. Invalid pending geometry
// or an unbuilt/refused split fails closed (true). Pending words are physical
// HIGH4 words and are not normalized. The split must be from epoch_edge_split.
int
epoch_edge_has_hit(const EpochEdgeSplits *splits_, const EpochRect *pending_);

// Borrow both pending lists (NULL stamps only on an empty page). Each list is
// strictly increasing in a shared, unique, nonwrapping sequence. edge_hits
// selects exact edge/physical-word intersections by stamp index (no extra bits).
// Rects are valid physical 84-word-pitch write footprints including any carry;
// frozen recipes have no feedback or side effects beyond those writes.
// Return the least set closed under earlier overlapping writes. Replay marked
// stamps in global forward order before the edge, then retire only those stamps.
// Preserve the relative order of unmarked survivors. No list or recipe changes.
EpochDependencyMasks
epoch_dependency_close(const EpochDependencyPage pages_[EpochDependencyLimit_PAGES]);
