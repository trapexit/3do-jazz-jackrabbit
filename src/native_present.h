#pragma once

#include "native_nibble.h"

typedef enum NativePresentStatus
  {
    NativePresentStatus_OK = 0,
    NativePresentStatus_ARG,
    NativePresentStatus_HISTORY,
    NativePresentStatus_GRAPHICS
  } NativePresentStatus;

// Borrows initialized, seeded, begun FULL LOW4/HIGH4 history and its live palette.
// WORLD uses the current selected page_origin/phase; HUD uses physical origin0,
// phase0. Presents320x200, preserving physical row padding and all source state.
// Only borrowed patch scratch/CEL fields change; temporary view fields restore
// on every exit. Caller must finish native painters/palette updates beforehand,
// including modal-close CPU copies, and must not advance simulation to present.
// Both pointers are required. Writes0 to graphics_error_ unless DrawCels fails;
// GRAPHICS preserves its actual first negative SDK Err and aborts later chunks.
// ARG/HISTORY do not fabricate SDK errors. Completed chunks are not rolled back.
// colors32_ may be NULL for generic live-u16 semantics. Otherwise it borrows
// 256 actual u32 objects, each equal by value to the live u16 entry at entry.
// Both palettes stay stable through the last synchronous DrawCels. The patch
// owner must be allocated raw storage or compatible u32 storage, not merely an
// aligned declared u16/u8 array. No snapshot or output ownership is inferred.
NativePresentStatus native_present_frame(NativeNibble *state_,
                                        Err          *graphics_error_,
                                        Item          bitmap_,
                                        const u32    *colors32_);

// Writes only the shell's current, authenticated draw backing. On decline,
// changes nothing; the caller must keep the scratch/CEL path and its errors.
// colors32_ is a stable 256-entry u32 expansion of the live RGB555 palette.
int native_present_owned_frame(const NativeNibble *state_,
                               Item                 bitmap_,
                               const u32           *colors32_);

// Projects only physical HUD rows y167..199 from page origin0/phase0
// after hardware CEL delivery of WORLD. Same DrawCels contract as above.
NativePresentStatus native_present_hud(NativeNibble *state_,
                                      Err          *graphics_error_,
                                      Item          bitmap_,
                                      const u32    *colors32_);

// Level alone may bind: storage is fresh disjoint raw atlas tail, panel is
// the immutable 32x80-quad LOW/HIGH copy, both live until detach. Returns
// bytes claimed (zero on decline). Detach before recycling either owner.
u32 native_present_bind_hud(const NativeNibble *state_, const u16 *panel_,
                            void *storage_, u32 bytes_);
void native_present_detach_hud(void);
// End the retired-slot interval BEFORE any foreign bitmap writer, even if
// its frame never reaches DisplayScreen. Does not touch the atlas.
void native_present_forget_hud(void);

// Optional Level-lifetime WORLD-only raw atlas tail, disjoint from other
// live owners and aligned to four bytes. Returns 17408 bytes on admission
// or zero on decline. The first draw builds the table; detach before reuse.
u32 native_present_bind_group_table(const NativeNibble *state_, void *storage_, u32 bytes_);
void native_present_detach_group_table(void);
