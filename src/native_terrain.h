#pragma once

#include "types.h"

// An immutable PTB1 image in its final aligned owner. Rebind before replacing
// that storage; retire every borrowed tile when its bank generation ends.
typedef struct NativeTerrainBank
  {
    const u8 *bytes;
    u32 size;
    u32 generation;
    u16 opaque_count;
    u16 entry_count;
  } NativeTerrainBank;

// One borrowed 32x32 tile: eight BE32 quartets and four coverage bytes per
// row. Lane zero is the low nibble of each plane half and mask byte bit zero
// is leftmost. Opaque has no mask; a present all-key tile has neither pointer.
typedef struct NativeTerrainTile
  {
    const u32 *words;
    const u8 *coverage;
  } NativeTerrainTile;

enum
  {
    NativeTerrain_ROW_WORDS = 8,
    NativeTerrain_ROW_MASK_BYTES = 4,
    NativeTerrain_WORD_BYTES = 1024,
    NativeTerrain_MASK_BYTES = 128,
    NativeTerrain_AUTHORED_SLOTS = 240
  };

// The stock ARM image is big-endian. Host raster fixtures can borrow the
// same bytes without translating a tile or pretending they are native words.
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
#define NATIVE_TERRAIN_SWAP_WORDS
#define NativeTerrain_WORD(source_) __builtin_bswap32(*(source_))
#else
#define NativeTerrain_WORD(source_) (*(source_))
#endif

// The destination bank must be outside the immutable raw owner. Failed bind
// invalidates it; failed get leaves the caller's tile descriptor untouched.
int native_terrain_bind(NativeTerrainBank *bank_, const void *bytes_, u32 size_);
int native_terrain_get(const NativeTerrainBank *bank_, u32 slot_, NativeTerrainTile *tile_);

// Cold selection on an admitted bank: count by physical mixed records, not aliases.
// An opaque, all-key or absent slot returns entry_count instead of a mixed ID.
u32 native_terrain_mixed_id(const NativeTerrainBank *bank_, u32 slot_);
// Requires a mixed ID from this live bank.
const u32 *native_terrain_mixed_words(const NativeTerrainBank *bank_, u32 id_);
