#pragma once

#include "native_terrain.h"

// Authored-terrain half of the hardware compositor: a bounded LRU of 8-bit
// coded CEL members, one member per 32x32 PTB1 raster.
//
// Measured wire format (local://native25-bpp8-tiles-20261125-1 prepare.py and
// local://native27-authored-vfinal-20261125-1 prepare_authored.py):
//
//   member:
//     u16 width, u16 height, u16 layer_count, u16 flags   (big-endian)
//     layer_count records of { u16 group, u16 zero, u32 offset, u32 size }
//     each record payload, at member+offset:
//       'CCB ' chunk, 80 bytes: chunk size 80, zero, flags, HDX/VDY/PIXC,
//         PRE0=((height-1)<<6)|5 (coded BPP8), PRE1=((words-2)<<16)|1000h|
//         (width-1), width, height
//       'PDAT' chunk header, 8 bytes: chunk size (rows+8)
//       rows (height of them)
//
//   row:
//     big-endian u16: low 10 bits hold (row_bytes/4)-2; row data starts at
//     byte 2 and the whole row is 4-byte aligned, minimum 8 bytes.
//     packets are byte aligned: 2-bit type, 6-bit count-1, then
//     LITERAL count*8 value bits, REPEAT one 8-bit value, SKIP none. EOL is
//     type 0 and terminates packet scanning; trailing transparent pixels use
//     EOL rather than skip packets.
//
// The serialized CCB+PDAT header is 88 bytes. The measured guest also asserted
// that every layer payload is at least 96 bytes; 96 is 88 plus one minimum
// 8-byte row, not a second header field.
//
// Values are group-local 0..31 and the member carries CCB_PLUTA=0 (AMV zero).
// group = index>>5. Index 127 can never be stored in a PTB1 lane: a masked
// lane holds zero and coverage decides the hole, so a covered index zero is an
// ordinary opaque color and 127 is reserved for the logical hole and never
// written. Group layers are disjoint.
//
// A caller builds runtime CCBs from a NativeTile8Cel and its layers:
//   ccb_PRE0 = cel.pre0;          coded BPP8, no LINEAR
//   ccb_PRE1 = cel.pre1;          TLHPCNT = width-1, TLLSB = PDC0
//   ccb_Width = cel.width; ccb_Height = cel.height
//   ccb_PIXC = NativeTile8_CCB_PIXC
//   ccb_SourcePtr = layer.rows;   first coded row
//   ccb_PLUTPtr = plut + layer.group * 32
// The PLUT supplies V in bit 15 per the measured 8-bit delivery; PLUTA/AMV
// stays zero. The caller owns all CCB storage, clipping and palette lifetime.
//
// The cache applies a 4 KiB admission limit to the equivalent wire member,
// but stores only the group directory and packed rows, without CCB chunks.
// Pointers are 32-bit ARM addresses; host fixtures must use a low, non-PIE
// address range like the existing terrain proofs.
//
// The caller owns all storage and all SDK graphics objects. No allocation, no
// packet copy on lookup, and no SDK graphics calls in this module. A miss
// decodes and validates one tile into the storage-tail scratch before emitting only
// those group rows that contain covered pixels (other rows emit EOL directly).

enum
  {
    NativeTile8_SLOTS = 192,
    NativeTile8_SOURCE_HINTS = 256,
    NativeTile8_SLOT_BYTES = 4096,
    /* Metadata is slot-indexed; member bytes are packed into one append arena.
     * The final SLOT_BYTES region is the fixed decode scratch. */
    NativeTile8_STORAGE_BYTES = 98304,
    NativeTile8_MAX_STORAGE_BYTES = 263040,
   NativeTile8_WIDTH = 32,
    NativeTile8_HEIGHT = 32,
    NativeTile8_GROUPS = 8,
    NativeTile8_VALUES = 32,
    // Optional resident hardware palettes join two distinct 16-color slices.
    NativeTile8_HALF_VALUES = (NativeTile8_VALUES / 2),
    NativeTile8_PAIR_GROUPS = 8,
    NativeTile8_DRY_GROUPS = (NativeTile8_GROUPS + NativeTile8_PAIR_GROUPS),
    NativeTile8_TOTAL_GROUPS = (NativeTile8_DRY_GROUPS + NativeTile8_PAIR_GROUPS),
    NativeTile8_MAX_LAYERS = 8,
    NativeTile8_MEMBER_HEADER = 8,
    NativeTile8_LAYER_RECORD = 12,
    NativeTile8_ROW_WORDS = NativeTerrain_ROW_WORDS,
    NativeTile8_WORD_BYTES = NativeTerrain_WORD_BYTES,
    NativeTile8_MASK_BYTES = NativeTerrain_MASK_BYTES,
    NativeTile8_PAYLOAD_HEADER = 88,
    NativeTile8_PAYLOAD_MIN = 96,
    NativeTile8_ROW_MIN = 8,
    NativeTile8_ROW_MAX = 68,
    NativeTile8_HOLE = 127,
    NativeTile8_TRANSPARENT = 128,
    NativeTile8_NO_SLOT = 0xff,
    NativeTile8_SOURCE_NONE = 0xffff,
    NativeTile8_CCB_CHUNK = 80,
    NativeTile8_PDAT_HEADER = 8,
    NativeTile8_CCB_FLAGS = 0x3fe64630,
    NativeTile8_CCB_PIXC = 0x1f001f00,
    NativeTile8_CCB_HDX = 1 << 20,
    NativeTile8_CCB_VDY = 1 << 16,
    NativeTile8_PRE0_BPP8 = 5,
    NativeTile8_PRE0_BPP6 = 4,
    NativeTile8_PRE1_TLLSB_PDC0 = 0x1000,
    // An admitted cache member starts with one directory word per layer.
    NativeTile8_DIRECTORY_SHIFT = 10,
    NativeTile8_DIRECTORY_MASK = ((1U << NativeTile8_DIRECTORY_SHIFT) - 1U),
    NativeTile8_DIRECTORY_GROUP_SHIFT = (2 * NativeTile8_DIRECTORY_SHIFT)
  };

// ARMCC enumerators are signed; this sentinel is an unsigned bit pattern.
#define NativeTile8_HAZARD_GENERATION 0x80000000U

// SOURCE keys accept 16-bit IDs; the game's effective g_TILE_SOURCE is a byte.
// RASTER keys use the immutable word pointer when no source ID is available.
enum
  {
    NativeTile8_KEY_SOURCE = 0,
    NativeTile8_KEY_RASTER = 1
  };

typedef enum NativeTile8Status
  {
    NativeTile8Status_OK = 0,
    NativeTile8Status_ARG,
    NativeTile8Status_FORMAT,
    NativeTile8Status_ABSENT,
    NativeTile8Status_CAPACITY,
    NativeTile8Status_STATE
  } NativeTile8Status;

typedef struct NativeTile8Key
  {
    u32 identity;
    u32 generation;
    u8 kind;
    u8 reserved[3];
  } NativeTile8Key;

// A raw wire member or a compact cache borrow. In the cache, member is an
// identity and lifetime anchor, not wire bytes. Use native_tile8_layer to
// access rows. A borrow expires on eviction, invalidation or owner reuse.
typedef struct NativeTile8Cel
  {
    NativeTile8Key key;
    const u8 *member;
    const u8 *records;
    u32 bytes;
    u32 pre0;
    u32 pre1;
    u16 width;
    u16 height;
    u16 layer_count;
    u16 flags;
    u8 slot;
    u8 reserved[3];
  } NativeTile8Cel;

typedef struct NativeTile8Layer
  {
    const u8 *payload;
    const u8 *rows;
    u32 payload_bytes;
    u32 rows_bytes;
    u32 offset;
    u32 size;
    // Ordinarily indexes 32 consecutive colors. In an opted-in resident cache,
    // group >= GROUPS indexes the two slice bases in NativeTile8.pair_bases.
    u16 group;
    u16 reserved;
  } NativeTile8Layer;

typedef struct NativeTile8Stats
  {
    u32 hits;
    u32 misses;
    u32 evictions;
    u32 inserts;
    u32 invalidations;
    u32 rejected;
    u32 encoded_bytes;
    u32 live;
  } NativeTile8Stats;

typedef struct NativeTile8Entry
  {
    NativeTile8Key key;
    const u32 *words;
    const u8 *coverage;
    u32 bytes;
    u32 offset;
    u32 capacity;
    u32 stamp;
    u8 valid;
    u8 layer_count;
    u8 reserved[2];
  } NativeTile8Entry;

typedef struct NativeTile8
  {
    u8 *storage;
    u32 bytes;
    u32 arena_used;
    u32 stamp;
    u32 hits;
    u32 misses;
    u32 evictions;
    u32 inserts;
    u32 invalidations;
    u32 rejected;
    u32 encoded_bytes;
    NativeTile8Entry entries[NativeTile8_SLOTS];
    // Direct-map hints, zero or one plus a slot. Byte-sized source IDs map
    // directly; raster keys hash their pointer. Collisions use the slot scan.
    u8 _source_slots[NativeTile8_SOURCE_HINTS];
    // Assigned only during retained preflight, immutable until a fresh bind.
    u8 pair_bases[NativeTile8_PAIR_GROUPS][2];
    u8 pair_count;
    u8 pair_enabled;
    u8 pair_dirty;
  } NativeTile8;

// Binds caller storage of at least NativeTile8_STORAGE_BYTES to `cache_`.
// The storage is 4-byte aligned and disjoint from `cache_`. Published member
// bytes must not change until eviction or invalidation. The caller may use
// spare bytes outside published members. Bind discards contents and statistics.
NativeTile8Status native_tile8_bind(NativeTile8 *cache_, void *storage_,
                                    u32 bytes_);

// Generation zero is reserved and rejected. A source key rejects 0xffff
// because that value means "no source slot". A raster key requires a non-null
// 4-byte-aligned word pointer.
NativeTile8Status native_tile8_key_source(NativeTile8Key *key_, u32 source_,
                                          u32 generation_);
NativeTile8Status native_tile8_key_raster(NativeTile8Key *key_,
                                          const NativeTerrainTile *tile_,
                                          u32 generation_);
// Uses source_ when it is not 0xffff, otherwise the immutable word pointer.
NativeTile8Status native_tile8_key_select(NativeTile8Key *key_,
                                          u32 generation_, u32 source_,
                                          const NativeTerrainTile *tile_);
// Adds the hazard generation tag without changing key kind or raster identity.
// Ordinary generations that already use the tag bit cannot be converted.
NativeTile8Status native_tile8_key_hazard(NativeTile8Key *key_);

// On level load, prove the member fits; optionally retain it without eviction.
// A valid packet that cannot fit without eviction returns ABSENT.
// The tile and its generation must describe immutable art in this cache.
NativeTile8Status native_tile8_preflight(NativeTile8 *cache_,
                                         const NativeTerrainTile *tile_,
                                         u32 generation_, int hazard_, int keep_);

// Lookup never encodes. Hits borrow the validated directory and packets
// in the slot without parsing the member again.
NativeTile8Status native_tile8_lookup(NativeTile8 *cache_,
                                      const NativeTile8Key *key_,
                                      NativeTile8Cel *cel_);
// The planner has already resolved this slot in the current borrow epoch.
// Record the same hit and LRU touch as native_tile8_lookup without a key scan.
void native_tile8_touch_slot(NativeTile8 *cache_, u32 slot_);


// Lookup, then encode one tile on a miss. A hit whose stored raster identity
// differs from `tile_->words` is stale and is re-encoded.
NativeTile8Status native_tile8_get(NativeTile8 *cache_,
                                   const NativeTile8Key *key_,
                                   const NativeTerrainTile *tile_,
                                   NativeTile8Cel *cel_);
// Same lookup contract, but `key_` must come from native_tile8_key_hazard.
// Uncovered zero lanes become opaque index31; the original coverage is still
// validated, and malformed covered127 or uncovered nonzero art is rejected.
NativeTile8Status native_tile8_get_hazard(NativeTile8 *cache_,
                                          const NativeTile8Key *key_,
                                          const NativeTerrainTile *tile_,
                                          NativeTile8Cel *cel_);

// Forces the member into the cache, reusing an existing entry with the same
// key and raster identity. Malformed art is rejected before any slot is
// touched; a capacity failure leaves the slot unpublished.
NativeTile8Status native_tile8_insert(NativeTile8 *cache_,
                                      const NativeTile8Key *key_,
                                      const NativeTerrainTile *tile_,
                                      NativeTile8Cel *cel_);

// Deterministic host-facing encoder. Writes one member into `member_` without
// touching a cache or any SDK graphics state. `member_` must be 4-byte aligned
// and `capacity_` bounds the write (4096 is the production slot size).
NativeTile8Status native_tile8_encode(const NativeTerrainTile *tile_,
                                      void *member_, u32 capacity_,
                                      NativeTile8Cel *cel_);

// Parses and validates a member produced here or by the measured fixture
// generator. The descriptor key is zero and its slot is NativeTile8_NO_SLOT.
NativeTile8Status native_tile8_member(const void *member_, u32 bytes_,
                                      NativeTile8Cel *cel_);

// Returns a layer borrowed for the descriptor's lifetime. Raw members check
// record and row extents here. In the cache the payload is just packed rows.
NativeTile8Status native_tile8_layer(const NativeTile8Cel *cel_, u32 layer_,
                                     NativeTile8Layer *out_);

NativeTile8Status native_tile8_invalidate(NativeTile8 *cache_);
NativeTile8Status native_tile8_invalidate_key(NativeTile8 *cache_,
                                              const NativeTile8Key *key_);
// Drops every entry whose generation differs; call after rebinding a bank.
NativeTile8Status native_tile8_invalidate_generation(NativeTile8 *cache_,
                                                     u32 generation_);

NativeTile8Status native_tile8_stats(const NativeTile8 *cache_,
                                     NativeTile8Stats *out_);
