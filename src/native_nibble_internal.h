#pragma once

#include "native_nibble.h"
#include "native_terrain.h"

// NULL colors32_ retains the public live-u16 patch contract. Non-NULL borrows
// 256 actual u32 objects holding the full current u16 values (no bit15 mask).
// The caller owns their value equivalence/stability and allocated raw or actual
// compatible u32 patch storage; alignment alone cannot establish declared type.
// Both palettes remain alive through use of the returned synchronous CEL source.
// Aliased patch/input cases use the original live per-lane reads and never read
// colors32_. The shared core preserves status, partial bytes and publication.
NativeNibbleStatus native_nibble_patch_wide(NativeNibble *state_,
                                          CCB         **out_,
                                          s32           x_,
                                          s32           y_,
                                          u32           width_,
                                          u32           rows_,
                                          const u32    *colors32_);

// Ordered crop from a canonical immutable PTB1 tile, with ordinary terrain
// mode, phase, history clipping, repeat and material semantics.
NativeNibbleStatus native_nibble_stamp_terrain_tile(NativeNibble *state_,
                                                    const NativeTerrainTile *tile_,
                                                    const NativeNibbleBlit *blit_);
enum { NativeNibbleTerrain_NO_BASE = 256 };

// Tests only overlap with LOW4/HIGH4 after plane admission, not ownership or
// validity of the source range. NULL and empty sources are not admitted.
int native_nibble_terrain_strip_source_disjoint(const NativeNibble *state_,
                                                const void *source_, unsigned long bytes_);
// The caller admits the complete exact ROW/COLUMN strip, phase zero and
// full three-page history before the first write. Cell blits are already
// aligned/clipped, with material 0 and repeat 1. Canonical borrowed art,
// descriptors and optional raw base rows must be disjoint from both planes.
// A base index (0..255) fills holes; NO_BASE uses one base byte per row or
// preserves holes when base_rows_ is NULL.
void native_nibble_stamp_terrain_strip_tile(NativeNibble *state_, const NativeTerrainTile *tile_,
                                            const NativeNibbleBlit *blit_, u32 base_,
                                            const u8 *base_rows_);

// Selected physical words only, not a translated or replicated terrain
// stamp. DEST_AND8F needs no source; the other operations use canonical PTB1.
NativeNibbleStatus native_nibble_foreground_terrain_tile(NativeNibble *state_,
                                                         const NativeTerrainTile *tile_,
                                                         const NativeNibbleForeground *rect_);

// Optional private WORLD path. After SBK2 and BB08 binding, the level checks
// these extents once and retains admission only for that bank generation and
// live plane binding. Only a fresh canonical member lookup may reach the
// writer; the descriptor, blit and stack are outside the history owners.
int native_nibble_admit_sprite_planes(const NativeNibble *state_,
                                      const IndexedCelBank *sprites_);


// A declined attempt leaves both planes untouched and must use the old crop.
int native_nibble_try_stamp_sprite(NativeNibble *state_, const IndexedCelMember *member_,
                                    const NativeNibbleBlit *blit_, NativeNibbleSpriteCache *cache_);

// A fresh canonical descriptor must match an entry owned by the live Level.
// A decline changes no history; use the generic member path.
int native_nibble_try_stamp_world_glyph(NativeNibble *state_, const IndexedCelMember *member_,
                                        const NativeNibbleBlit *blit_,
                                        const NativeNibbleSpriteEntry *prepared_);

// Interior-reuse cache owner (bound from the level atlas tail).
NativeNibbleStatus native_nibble_bind_reuse(NativeNibble *state_, u16 *cache_);
void native_nibble_commit_terrain_reuse(NativeNibble *state_);
void native_nibble_set_reuse_eligible(NativeNibble *state_, int eligible_);

void native_nibble_reuse_dump(void);
