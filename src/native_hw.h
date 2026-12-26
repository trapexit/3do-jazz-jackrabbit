#pragma once

#include "graphics.h"
#include "indexed_cel.h"
#include "native_painter_seam.h"
#include "native_tile8.h"

enum
  {
    // Sprites, glyphs, foreground rectangles and fills share one ordered list.
    NativeHw_MAX_COMMANDS = 128,
    // Destination-fallback views trade 16 commands for atlas space.
    NativeHw_COMPACT_COMMANDS = 112,
    NativeHw_MAX_CELS = 128,
    // Dense multi-group views need more than 192 tile layers in one plan.
    NativeHw_MAX_TILE_LAYERS = 320,
    NativeHw_PLAN_SINGLES = 320,
    NativeHw_PLAN_COLUMNS = 12,
    NativeHw_PLAN_ROWS = 8,
    NativeHw_PLAN_SOURCE_KEYS = (2 * NativeTile8_SOURCE_HINTS),
    // The live paired PLUTs use the final 1 KiB of the original strip budget.
    NativeHw_PAIR_WORDS = (16384 - ((2 * NativeTile8_PAIR_GROUPS * NativeTile8_VALUES *
                                    sizeof(u16)) / sizeof(u32))),
    NativeHw_MAX_HUD_COMMANDS = 64,
    // Retained groups run 0..179 (see g_HUD_BASE/g_HUD_CAPACITY); the orb
    // has its own CCBs and no longer reserves the old 180..223 range.
    NativeHw_MAX_HUD_CELS = 180,
    NativeHw_HUD_GROUPS = 6,
    NativeHw_HUD_UPDATE_MASK = 0,
    NativeHw_HUD_PANEL = 0,
    // GAME_VIEW_H: the DOS status panel starts on scanline 167.
    NativeHw_VIEW_ROWS = 167,
    NativeHw_HUD_SCORE = 1,
    NativeHw_HUD_CLOCK = 2,
    NativeHw_HUD_STABLE = 3,
    NativeHw_HUD_AMMO = 4,
    NativeHw_HUD_ANIMATED = 5,
    NativeHw_HUD_DISPLAY_BUFFERS = 3,
    NativeHw_ORB_ROWS = 28,
    NativeHw_ORB_STORAGE_BYTES = (8 * 272),
    NativeHw_PANEL_BYTES = 8192
  };

// Overlay command kinds, drawn in recording order after terrain.
enum
  {
    NativeHw_COMMAND_SPRITE = 0,
    NativeHw_COMMAND_GLYPH,
    NativeHw_COMMAND_FOREGROUND,
    NativeHw_COMMAND_FILL,
    // Sky orb at its software position after the first actor queue.
    NativeHw_COMMAND_ORB
  };

// Destination-independent foreground copies; covered source pixels are never 127.
enum
  {
    NativeHw_FOREGROUND_KEY127 = 0,
    NativeHw_FOREGROUND_OPAQUE
  };

typedef enum NativeHwStatus
  {
    NativeHwStatus_OK = 0,
    NativeHwStatus_DECLINE,
    NativeHwStatus_GRAPHICS
  } NativeHwStatus;

typedef struct NativeHwCommand
  {
    IndexedCelMember member;
    s32 x;
    s32 y;
    u32 source_y;
    u32 rows;
    u32 repeat_x;
    u32 material;
    u32 queue_flags;
    u8 group;
    u8 kind;
    u8 op;
    u8 reserved;
    // FOREGROUND: source tile planes; x/y/repeat_x/rows hold the screen
    // rectangle and source_y/material the tile-relative origin.
    const u32 *words;
    const u8 *coverage;
  } NativeHwCommand;

typedef struct NativeHwTileDraw
  {
    const u8 *rows;
    u16 bytes;
    u16 height;
    u8 column;
    u8 row;
    u8 pass;
  } NativeHwTileDraw;

typedef struct NativeHwStrip
  {
    const u8 *const *sources;
    u32 hash;
    u32 count;
  } NativeHwStrip;

// Each entry's borrowed row keys precede the strip payload in the pair
// arena. A null sources pointer marks an empty bucket.
typedef struct NativeHwPairSpace
  {
    // Even the smallest two-tile strip uses 512 payload bytes plus its key.
    NativeHwStrip strip[128];
    u32 extra;
    u32 generation;
    u32 inserts;
    u32 cache_epoch;
    u32 rejected;
    int full;
  } NativeHwPairSpace;

typedef struct NativeHwPanelLayer
  {
    const u8 *rows;
    u16 x;
    u16 width;
    u8 y;
    u8 height;
    u8 group;
  } NativeHwPanelLayer;

// Startup-owned VRAM scratch. Hardware points here rather than embedding
// these buffers in the resident executable's ZI area.
typedef struct NativeHwAux
  {
    u8 panel_storage[NativeHw_PANEL_BYTES];
    u16 material_plut[IndexedCel_COLORS_PER_GROUP];
    u8 orb_storage[NativeHw_ORB_STORAGE_BYTES];
    u8 orb_values[4][NativeHw_ORB_ROWS * 32];
    u16 terrain_palette[NativeTile8_TOTAL_GROUPS * NativeTile8_VALUES];
    u8 background_rows[NativeHw_VIEW_ROWS];
  } NativeHwAux;

enum
  {
    NativeHw_SCRATCH_BYTES = ((NativeHw_PAIR_WORDS * sizeof(u32)) +
                              sizeof(NativeHwAux))
  };

// Event VRAM suffix; entries and stamps borrow the two admitted scene banks.
typedef struct NativeHwForeground
  {
    const u32 *sources[2];
    u32        terrain_generation;
    u32        event_generation;
    u8         pixels[2][NativeTile8_WIDTH * NativeTile8_HEIGHT];
  } NativeHwForeground;

// A retained run of HUD commands whose recorded content is a pure function of
// key. A matching section is replayed by count instead of being re-recorded.
enum
  {
    NativeHw_HUD_SECTIONS = 4
  };

typedef struct NativeHwHudSection
  {
    u32 key[3];
    u16 first;
    u16 count;
    u8 group;
    u8 valid;
  } NativeHwHudSection;

typedef struct NativeHw
  {
    NativeTile8 tiles;
    // Resolved effective source/hazard keys borrow cache slots for one epoch.
    u32 plan_art[NativeHw_PLAN_SOURCE_KEYS];
    const u8 *plan_art_bank;
    u32 plan_art_bank_generation;
    u32 plan_art_generation;
    u32 plan_art_epoch;
    const IndexedCelBank *sprite_bank;
    NativeHwCommand *commands;
    NativeHwCommand hud_commands[NativeHw_MAX_HUD_COMMANDS];
    CCB *terrain_cels;
    CCB *actor_cels;
    CCB hud_cels[NativeHw_MAX_HUD_CELS];
    Item bitmap;
    const u16 *palette;
    const PainterSeam *_painter_seam;
    const u32 *_painter_orb_gate;
    u32 terrain_generation;
    u32 command_count;
    u32 command_capacity;
    u32 terrain_capacity;
    u32 actor_capacity;
    u32 actor_count;
    u32 hud_count;
    // Counts every HUD command recorded or replayed; a section stays valid only
    // while no other caller has written the retained list since its panel.
    u32 hud_serial;
    u32 hud_sealed_serial;
    u32 hud_sealed_font;
    NativeHwHudSection hud_sections[NativeHw_HUD_SECTIONS];
    // Reuse only the linked PANEL/glyph prefix; the orb is outside its extent.
    const u16 *hud_chain_palette;
    u32 hud_chain_font_generation;
    u32 hud_chain_commands;
    u32 hud_chain_cels;
    u32 hud_chain_group_commands[NativeHw_HUD_GROUPS];
    u32 hud_group;
    u32 hud_group_commands[NativeHw_HUD_GROUPS];
    // Command count of each group's current CCB layout.
    u32 hud_group_built_commands[NativeHw_HUD_GROUPS];
    u32 hud_group_cels[NativeHw_HUD_GROUPS];
    const u16 *hud_group_palette[NativeHw_HUD_GROUPS];
    u32 hud_group_font_generation[NativeHw_HUD_GROUPS];
    u32 hud_group_generation[NativeHw_HUD_GROUPS];
    u8 hud_command_dirty[NativeHw_MAX_HUD_COMMANDS];
    u16 hud_command_base[NativeHw_MAX_HUD_COMMANDS];
    u8 hud_command_cels[NativeHw_MAX_HUD_COMMANDS];
    u8 hud_command_group[NativeHw_MAX_HUD_COMMANDS];
    u32 hud_panel_cels;
    u32 hud_panel_layers;
    u32 hud_drawn_generation[NativeHw_HUD_GROUPS][NativeHw_HUD_DISPLAY_BUFFERS];
    Item hud_drawn_bitmap[NativeHw_HUD_GROUPS][NativeHw_HUD_DISPLAY_BUFFERS];
    CCB background_cel;
    u32 solid31_rows[(NativeTile8_HEIGHT * NativeTile8_ROW_MIN) / 4];
    NativeHwPanelLayer panel_layers[NativeTile8_GROUPS];
    u32 panel_layer_count;
    u8 *panel_storage;
    u16 *material_plut;
    // Eight cached orb-window terrain masks (HwOrbMaskEntry, 272 bytes each).
    u8 *orb_storage;
    // Orb source indices and drawable masks (covered, not 127) for the four
    // phase-shifted orb tiles, keyed by their source planes.
    u8 (*orb_values)[NativeHw_ORB_ROWS * 32];
    const u32 *orb_value_words[4];
    const u8 *orb_value_coverage[4];
    u32 orb_value_next;
    u32 orb_value_slot;
    // Window identity of the cached orb high/backdrop row masks.
    u16 orb_mask_keys[4];
    u32 orb_mask_phase;
    // World-aligned terrain classes are independent of screen-row background,
    // actors and source phase. orb_visible is this draw's orb gate.
    u32 orb_high[NativeHw_ORB_ROWS];
    u32 orb_backdrop[NativeHw_ORB_ROWS];
    u32 orb_visible[NativeHw_ORB_ROWS];
    u32 orb_generation;
    u32 orb_bank_generation;
    u32 hud_tick;
    int orb_cache_valid;
    int hud_ready;
    int hud_frame;
    // Nonzero when the orb command writes gated pixels this draw.
    u32 orb_ready;
    s32 orb_x;
    u8 *background_rows;
    // First wet view row (index | 128); at or beyond the view height none.
    u32 water_row;
    // Palette contents last seen by native_hw_draw and a per-32-color-group
    // change epoch, so retained HUD pixels follow fades and color cycles.
    u16 *palette_seen;
    u32 palette_epoch[8];
    u32 hud_group_palette_mask[NativeHw_HUD_GROUPS];
    u32 hud_drawn_palette[NativeHw_HUD_GROUPS][NativeHw_HUD_DISPLAY_BUFFERS];
    // Material PLUTs referenced by queued actor CCBs until their flush.
    NativeHwTileDraw tile_draws[NativeHw_MAX_TILE_LAYERS];
    NativeHwTileDraw plan_singles[NativeHw_PLAN_SINGLES];
    u8 plan_cell_open[NativeHw_PLAN_ROWS * NativeHw_PLAN_COLUMNS];
    u32 plan_closed_columns[NativeHw_PLAN_ROWS];
    u16 tile_order[NativeHw_MAX_TILE_LAYERS];
    u32 plan_single_count;
    s32 plan_left;
    s32 plan_top;
    u32 plan_tile_inserts;
    u32 plan_cache_epoch;
    u32 plan_tile_invalidations;
    u32 plan_tile_rejected;
    NativeHwPairSpace pairs;
    u32 *pair_words;
    u32 plan_cells[NativeHw_PLAN_ROWS * NativeHw_PLAN_COLUMNS];
    u32 plan_generation;
    u32 plan_columns;
    u32 plan_rows;
    // Tile-aligned envelope of rows needing backdrop inside the plan.
    s32 plan_open_top;
    s32 plan_open_bottom;
    u32 plan_single_layers;
    u32 plan_layers;
    u32 plan_serial;
    int plan_valid;
    // Non-NULL only after submitting the entire current plan in one linked
    // batch. Check that the shared CCB head is still ours before reuse.
    const u16 *plan_batch_palette;
    s32 plan_batch_x;
    s32 plan_batch_y;
    // CCB-cull: last-frame terrain-tile signature cache. A tile CCB is skipped
    // when its (source pointer, group, screen rect) is unchanged from the
    // previous hardware frame, because the MADAM framebuffer already holds
    // those pixels and the tile8 source bytes are stable until eviction or
    // invalidation. cull_epoch mirrors the tile8 eviction/invalidation counter
    // so any storage churn forces a full redraw; cull_valid is cleared by
    // native_hw_forget so a scene/level change also forces a full redraw.
    u32 cull_count;
    u32 cull_wcount;
    u32 cull_epoch;
    Item cull_bitmap;
    int cull_valid;
    const u8 *cull_sig_rows[128];
    u32 cull_sig_group[128];
    s32 cull_sig_x[128];
    s32 cull_sig_y[128];
    u32 cull_sig_height[128];
    u32 prof_cull_hits;
#ifdef JAZZ_PROFILE
    u32 prof_total_us;
    u32 prof_plan_us;
    u32 prof_snapshot_us;
    u32 prof_singles_us;
    u32 prof_pairs_us;
    u32 prof_order_us;
    u32 prof_snapshot_calls;
    u32 prof_snapshot_structural;
    u32 prof_struct_invalid;
    u32 prof_struct_generation;
    u32 prof_struct_inserts;
    u32 prof_struct_rejected;
    u32 prof_struct_columns;
    u32 prof_struct_rows;
    u32 prof_snapshot_cell_mismatch;
    u32 prof_plan_failures;
    u32 prof_background_us;
    u32 prof_terrain_us;
    u32 prof_actor_us;
    u32 prof_hud_us;
    u32 prof_flush_us;
    u32 prof_frames;
    u32 prof_plan_builds;
    u32 prof_total_vbl;
    u32 prof_plan_vbl;
    u32 prof_snapshot_vbl;
    u32 prof_singles_vbl;
    u32 prof_pairs_vbl;
    u32 prof_order_vbl;
    u32 prof_background_vbl;
    u32 prof_terrain_vbl;
    u32 prof_actor_vbl;
    u32 prof_hud_vbl;
    u32 prof_flush_vbl;
#endif
    int active;
    // A successful ordinary packet stays available for held draws.
    int _drawn;
    int unsupported;
    const NativeHwForeground *_foreground;
    const NativeTerrainBank  *_foreground_bank;
  } NativeHw;

u32 native_hw_bind(NativeHw *hw_, void *tile_storage_, u32 tile_bytes_,
                   const IndexedCelBank *sprites_,
                   NativeHwCommand *commands_, u32 command_count_,
                   CCB *terrain_cels_, u32 terrain_count_,
                   CCB *actor_cels_, u32 actor_count_);
// Mandatory after a successful bind; binds and clears the pair-allocation tail.
void native_hw_scratch(NativeHw *hw_, u32 *pair_words_);
void native_hw_detach(NativeHw *hw_);
// Cold build into the caller's exclusive Event suffix. Zero leaves it unpublished.
int native_hw_prepare_foreground(NativeHwForeground       *view_,
                                 const NativeTerrainBank  *terrain_,
                                 const u32                *counts_,
                                 u32                       event_generation_);
// Only a bound WORLD view borrows this storage. NULL detaches before either
// scene bank can retire; an in-scene forget does not end the borrow.
void native_hw_set_foreground(NativeHw                 *hw_,
                              const NativeHwForeground *view_,
                              const NativeTerrainBank  *terrain_);

void native_hw_begin(NativeHw *hw_, Item bitmap_, const u16 *palette_,
                     u32 terrain_generation_, const u8 *background_rows_,
                     int hud_);
// Bind only for a fully dry paint with a caller-verified owned LRFORM bitmap.
// Borrow the seam and optional 28 source-covered orb masks through one draw.
// A NULL gate is derived at draw; a non-NULL zero gate hides the orb.
void native_hw_painter_view(NativeHw          *hw_,
                            const PainterSeam *seam_,
                            const u32         *orb_gate_);
// Apply one pre-orb sprite to 28 in/out masks. Bit 0 is orb_x_; row 0 is y20.
// Return zero on a malformed indexed member; the masks may be partly updated.
int native_hw_painter_orb_actor(u32                   *visible_,
                                const NativeHwCommand *command_,
                                s32                    orb_x_);
int native_hw_record(NativeHw *hw_, const IndexedCelMember *member_,
                     s32 x_, s32 y_, u32 source_y_, u32 rows_,
                     u32 repeat_x_, u32 material_, u32 queue_flags_);
// Any non-sprite indexed member (font and world glyphs) at view coordinates.
int native_hw_record_glyph(NativeHw *hw_, const IndexedCelMember *member_,
                           s32 x_, s32 y_, u32 source_y_, u32 rows_,
                           u32 repeat_x_, u32 material_);
// Screen rectangle of one foreground tile; source_x_/source_y_ is the tile
// pixel at its top-left corner. Pixels outside the view are skipped.
int native_hw_record_foreground(NativeHw *hw_, const u32 *words_, const u8 *coverage_,
                                u32 op_, s32 x_, s32 y_, u32 width_, u32 height_,
                                u32 source_x_, u32 source_y_);
int native_hw_record_fill(NativeHw *hw_, s32 x_, s32 y_, u32 width_, u32 height_,
                          u32 index_);
// Gated sky orb (tile_ < 256) drawn after every command recorded before it.
int native_hw_record_orb(NativeHw *hw_, u32 tile_);
// Rows at and below water_row_ use the wet palette half.
void native_hw_water(NativeHw *hw_, s32 water_row_);
int native_hw_reuse_hud(NativeHw *hw_);
void native_hw_hud_group(NativeHw *hw_, u32 group_);
int native_hw_record_hud(NativeHw *hw_, const IndexedCelMember *member_,
                         s32 x_, s32 y_, u32 source_y_, u32 rows_,
                         u32 repeat_x_, u32 material_);
// Bracket one HUD panel. Sections are reusable only across panels that
// follow each other with no foreign HUD command and the same glyph bank.
void native_hw_hud_panel_begin(NativeHw *hw_);
void native_hw_hud_panel_end(NativeHw *hw_);
// Replay section_ (count_ commands in group_) when its retained commands
// were recorded at this position for key_[3]. Otherwise arm it and return 0:
// the caller records exactly count_ commands, then calls the commit.
int native_hw_hud_replay(NativeHw *hw_, u32 section_, u32 group_, u32 count_,
                         const u32 *key_);
void native_hw_hud_commit(NativeHw *hw_, u32 section_);
// Discard the HUD pixels' bitmap stamps, not their retained commands or CCBs.
void
native_hw_forget_hud(NativeHw *hw_);
void native_hw_forget(NativeHw *hw_);

// Draw the recording packet or redraw the last successful ordinary packet.
// On redraw the caller supplies the same terrain and camera inputs and keeps
// the packet's borrowed sources and live palette valid until retirement.
NativeHwStatus
native_hw_draw(NativeHw                *hw_,
               Item                     bitmap_,
               const NativeTerrainBank *terrain_,
               const u8                *grid_,
               u32                      lw_,
               u32                      lh_,
               const u8                *sources_,
               s32                      camera_x_,
               s32                      camera_y_,
               Err                     *graphics_error_);
