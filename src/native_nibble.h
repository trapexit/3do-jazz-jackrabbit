#pragma once

#include "graphics.h"
#include "indexed_cel.h"
#include "types.h"

enum
  {
    NativeNibble_SHADOW_WORDS = 65536,
    NativeNibble_HIGH_WORDS = 0xBB09,
    NativeNibble_HIGH_BYTES = ((NativeNibble_HIGH_WORDS * 2 + 3) & ~3),
    NativeNibble_REUSE_WORDS = 0x4591,
    NativeNibble_REUSE_LOW_BYTES = (NativeNibble_REUSE_WORDS * sizeof(u16)),
    NativeNibble_REUSE_BYTES = (NativeNibble_REUSE_LOW_BYTES * 2U),
    NativeNibble_SCRATCH_WIDTH = 32,
    NativeNibble_SCRATCH_HEIGHT = 16,
    NativeNibble_PATCH_BYTES = 8192,
    NativeNibble_STORAGE_BYTES = ((NativeNibble_SHADOW_WORDS * 2) +
                                  (NativeNibble_SCRATCH_WIDTH *
                                   NativeNibble_SCRATCH_HEIGHT * 2) +
                                  NativeNibble_PATCH_BYTES),
    NativeNibble_RECORD_CAPACITY = 1857,
    NativeNibble_RECORD_OWNER_BYTES = 14880,
    NativeNibble_RECORD_VALID = 0x80,
    NativeNibble_RECORD_SKIP_FOREGROUND = 0x80,
    NativeNibble_RECORD_HEIGHT_MASK = 0x7f,
    NativeNibbleMaterial_HURT = 0x35,
    NativeNibbleTerrain_NORMAL = 0,
    NativeNibbleTerrain_BACKGROUND = 1,
    NativeNibbleTerrain_INITIAL = 2,
    NativeNibbleTerrain_COLUMN = 3,
    NativeNibbleTerrain_ROW = 4,
    NativeNibbleTerrain_TILE_COMMAND = 5
  };

typedef enum NativeNibbleStatus
  {
    NativeNibbleStatus_OK = 0,
    NativeNibbleStatus_ARG,
    NativeNibbleStatus_FORMAT,
    NativeNibbleStatus_STATE,
    NativeNibbleStatus_CAPACITY
  } NativeNibbleStatus;

typedef struct NativeNibbleRect
  {
    s32 x;
    s32 y;
    s32 width;
    s32 height;
    u32 index;
  } NativeNibbleRect;

typedef struct NativeNibblePixels
  {
    const u8 *pixels;
    u32 bytes;
    u32 width;
    u32 height;
    u32 stride;
    u32 source_y;
    u32 draw_height;
    u32 repeat_x;
    s32 x;
    s32 y;
  } NativeNibblePixels;

typedef struct NativeNibbleEffect
  {
    s32 world_x_quads;
    s32 queue_y;
  } NativeNibbleEffect;

typedef struct NativeNibbleRecord
  {
    u16 destination;
    u8 width;
    u8 height;
  } NativeNibbleRecord;

// Width bit7 is validity; actual native widths1..82 retain all geometry bits.
// Reconstruct worldY/background from THIS old page's epoch, never the live page.
typedef struct NativeNibbleRecordPage
  {
    s16 camera_y;
    u16 origin;
    u16 count;
    NativeNibbleRecord records[NativeNibble_RECORD_CAPACITY];
  } NativeNibbleRecordPage;

// Geometry is the original SPRi metadata, independent of the raster member.
typedef struct NativeNibbleSubmission
  {
    s16 world_x_quads;
    s16 world_y;
    u8 width_quads;
    u8 height;
    u8 queue_flags;
    u8 mode;
    u8 source_class;
  } NativeNibbleSubmission;

typedef enum NativeNibbleForegroundOp
  {
    NativeNibbleForegroundOp_COPY_KEY127 = 0,
    NativeNibbleForegroundOp_COPY_OPAQUE,
    NativeNibbleForegroundOp_DEST_AND8F,
    NativeNibbleForegroundOp_HIGHBIT_GATE,
    NativeNibbleForegroundOp_ORB_DEST_GE127
  } NativeNibbleForegroundOp;

// Already clipped tile callback: source X is quad-aligned pixels, width is quads.
// Destination is the selected physical address, not a presentation coordinate.
// ORB_DEST_GE127 is the 09d5 source127/destination-full-index gate, not 1499.
typedef struct NativeNibbleForeground
  {
    u16 destination;
    u8 source_x;
    u8 source_y;
    u8 width_quads;
    u8 height;
    NativeNibbleForegroundOp op;
  } NativeNibbleForeground;

typedef struct NativeNibbleBlit
  {
    s32 x;
    s32 y;
    u32 source_x;
    u32 source_y;
    u32 width;
    u32 rows;
    u32 repeat_x;
    u32 material;
  } NativeNibbleBlit;

enum
  {
    NativeNibble_SPRITE_CACHE_SLOTS = 64,
    NativeNibble_SPRITE_CACHE_BYTES = (96 * 1024)
  };

// Immutable row-major physical coverage for one original member. Each packed
// word holds LOW4 in bits0..15 and HIGH4 in bits16..31. Each u16 mask holds
// four 4-bit coverage masks, independent of a zero color index. All member
// rows are present, including the decoded masked extra row. Logical actor
// height exclusion remains the geometry caller's responsibility.
typedef struct NativeNibbleSpriteEntry
  {
    const u8 *member;
    const u32 *packed;
    const u16 *masks;
  } NativeNibbleSpriteEntry;

// Entries and packed rows remain valid until bind/detach. The caller owns the
// bounded entry array and aligned backing pool; no heap owner is introduced.
typedef struct NativeNibbleSpriteCache
  {
    NativeNibbleSpriteEntry entries[NativeNibble_SPRITE_CACHE_SLOTS];
    const IndexedCelBank *bank;
    u8 *pool;
    u32 generation;
    u32 capacity_bytes;
    u32 used_bytes;
    u32 entry_count;
  } NativeNibbleSpriteCache;

// LOW4 retains the complete physical64Kiword VGA history, including cache.
// HIGH4 exists only through BB08 inclusive: the proved water-write envelope.
// Reflection never needs cache HIGH4: its output is explicitly32|sourceLOW4.
// RGB555 is OUTPUT only; no palette source is reconstructed from it.
typedef struct NativeNibble
  {
    u16 *shadow;
    u16 *high;
    u16 *scratch;
    u8 *patch;
    const u16 *palette;
    CCB cel;
    CCB patch_cel;
    s32 camera_x;
    s32 camera_y;
    u16 page_origin;
    u32 phase;
    u32 clip_width;
    int seeded;
    int begun;
    int background;
    u32 terrain;
    s32 water_y;
    int history_only;
    // Non-NULL only during the level-owned dry R sweep. Each bit conservatively
    // marks 64 normalized ring words where physical replicas can differ.
    const u32 *dry_restore_taint;
    const u8 *cache_owner;
    u32 cache_x;
    u32 cache_y;
    u32 cache_coverage;
    u16 *reuse_words;
    u16 *reuse_high;
    u32 reuse_valid;
    u32 reuse_eligible;
    s32 reuse_camera_x;
    s32 reuse_camera_y;
    s32 reuse_water_y;
    u16 reuse_origin;
  } NativeNibble;

// Appends one logical queue slot, including rejected/FD/FE invalid records.
// At count0 captures this generation's origin/cameraY; otherwise requires them
// unchanged. CAPACITY leaves the page untouched; geometry is never truncated.
NativeNibbleStatus native_nibble_publish_record(NativeNibble *state_,
                                                NativeNibbleRecordPage *page_,
                                                const NativeNibbleSubmission *submission_);
// Selected-history-only canonical tile callbacks. COPY_OPAQUE restores key127
// before covered layers; HIGHBIT_GATE uses current destination LOW4. The member
// may be NULL only for DEST_AND8F, which does not read tile source.
NativeNibbleStatus native_nibble_foreground_member(NativeNibble *state_,
                                                   const IndexedCelMember *member_,
                                                   const NativeNibbleForeground *rect_);
// Exact current-page dirty restore. May invalidate a clipped old record, but
// never overwrites its stored geometry with the temporary clipped view.
NativeNibbleStatus native_nibble_restore_record(NativeNibble *state_,
                                                NativeNibbleRecordPage *page_,
                                                u32 page_index_, u32 record_,
                                                s32 camera_y_);
NativeNibbleStatus native_nibble_water_record(NativeNibble *state_,
                                              const NativeNibbleRecordPage *page_,
                                              u32 record_, s32 water_y_,
                                              s32 camera_y_);
NativeNibbleStatus native_nibble_water_delta(NativeNibble *state_,
                                             u16 background_origin_,
                                             s32 camera_y_, s32 previous_,
                                             s32 current_);

// The aligned pool must be disjoint from the immutable bank and both planes.
// Binding a different bank/generation discards all previous residency.
void native_nibble_bind_sprite_cache(NativeNibbleSpriteCache *cache_,
                                     const IndexedCelBank *bank_, void *pool_, u32 bytes_);
void native_nibble_detach_sprite_cache(NativeNibbleSpriteCache *cache_);
// Cold preparation into caller-owned metadata and aligned packed-row storage.
// used_ is an in/out byte offset, initially zero for a fresh pool. A failure
// publishes no entry and leaves used_ unchanged.
int native_nibble_pack_member(NativeNibbleSpriteEntry *entry_, const IndexedCelMember *member_,
                              u8 *pool_, u32 capacity_, u32 *used_);
// Returns an existing immutable entry or prepares this member exactly once.
// On success entry.member is member_.bytes and every physical source row/mask
// is readable without graphics or frame state. NULL declines invalid geometry,
// exhausted slots/pool, or stale identity. A stale bank generation detaches the
// cache; rebind before retrying. No allocation, rendering, or cache eviction.
const NativeNibbleSpriteEntry *native_actor_prepare(NativeNibbleSpriteCache *cache_,
                                                    const IndexedCelMember *member_);

NativeNibbleStatus native_nibble_init(NativeNibble *state_,
                                      void *storage_, u32 storage_bytes_);
// Source cache bytes come from the first NONEMPTY coverage quartet, never an
// assumed sprite ID or alpha-padding color. Wire production proves FE holes.
NativeNibbleStatus native_nibble_seed_cache(NativeNibble *state_,
                                            const IndexedCelMember *member_,
                                            u32 *x_, u32 *y_, u32 *coverage_,
                                            u8 indices_[4]);
// Bind once after a history reset and HIGH4 bind, before terrain writes.
// Borrows member identity until reset/seed/deinit, retaining immutable coverage.
NativeNibbleStatus native_nibble_bind_cache_owner(NativeNibble *state_,
                                                  const IndexedCelMember *member_);
// Native terrain stores replicate into all three pages with inclusive4590
// normalization. Cosmetic hardware repaint never selects this source owner.
NativeNibbleStatus native_nibble_terrain(NativeNibble *state_, u32 mode_,
                                         s32 previous_water_y_);
void native_nibble_deinit(NativeNibble *state_);
// Caller-owned HIGH4 and live contiguous eight32-color OUTPUT PLUTs.
// This borrows storage and never changes a guest memory setting or allocates.
NativeNibbleStatus native_nibble_bind(NativeNibble *state_, u16 *high_,
                                      u32 high_bytes_, const u16 *palette_);
NativeNibbleStatus native_nibble_reset(NativeNibble *state_, u16 plane_word_);
NativeNibbleStatus native_nibble_seed(NativeNibble *state_, const u16 *words_,
                                      u32 count_);
NativeNibbleStatus native_nibble_begin(NativeNibble *state_, u16 page_origin_,
                                       s32 camera_x_, s32 camera_y_);
// Exclusive physical pixel bound: 320,324..327,336. Plain MODE phase spills
// require source-quad clipping before translation; this does not widen sources.
NativeNibbleStatus native_nibble_set_width(NativeNibble *state_, u32 width_);
NativeNibbleStatus native_nibble_set_history_only(NativeNibble *state_, int enabled_);
// Geometry is a translation, source crop and integral horizontal repeat only.
// Admitted immutable coded6 packet values retain the complete source index.
// material0 is ordinary,1..15 flat,35h is plain32|LOW4 or masked flat53.
NativeNibbleStatus native_nibble_stamp_member(NativeNibble *state_,
                                              const IndexedCelMember *member_,
                                              s32 x_, s32 y_, u32 source_y_,
                                              u32 rows_, u32 repeat_x_, u32 material_);
// Source crop dimensions are pixels/rows, before integral horizontal repeat.
NativeNibbleStatus native_nibble_stamp_member_crop(NativeNibble *state_,
                                                   const IndexedCelMember *member_,
                                                   const NativeNibbleBlit *blit_);
NativeNibbleStatus native_nibble_fill(NativeNibble *state_,
                                      const NativeNibbleRect *rect_);
NativeNibbleStatus native_nibble_stamp_pixels(NativeNibble *state_,
                                              const NativeNibblePixels *pixels_);
// Writes only index bit7 on all four physical planes. Unlike ordinary clipped
// screen stamps, water operates on the original bounded physical word address.
NativeNibbleStatus native_nibble_water_word(NativeNibble *state_, u32 address_, int set_);
NativeNibbleStatus native_nibble_index(const NativeNibble *state_, u32 address_,
                                       u32 plane_, u32 *index_);
// Menu close performs two ordered forward VGA copies, not a framebuffer snapshot.
NativeNibbleStatus native_nibble_restore_modal(NativeNibble *state_,
                                               u16 background_, u16 selected_);
// Caller must synchronously DrawCels before reusing either scratch result.
NativeNibbleStatus native_nibble_render(NativeNibble *state_, CCB **out_,
                                        const NativeNibbleEffect *effect_);
NativeNibbleStatus native_nibble_patch(NativeNibble *state_, CCB **out_,
                                       s32 x_, s32 y_, u32 width_, u32 rows_);
