#pragma once

#include "types_ints.h"

// One P0 snapshot: 1..4 raw nibble pairs starting at lane 0, or length 0.
typedef struct PainterSeam
{
  u32 _word;
  u16 _x;
  u8  _y;
  u8  _length;
} PainterSeam;

// Capture after edges and R have settled, before HUD and current WORLD writers.
// The caller authenticates the selected physical origin and camera phase of the
// dry lease and ensures no unresolved writer can change this P0 plane word.
// No visible intersection clears the prior snapshot and reads neither plane.
// Keep the snapshot fixed through draw.
void
painter_seam_capture(PainterSeam *seam_,
                     const u16   *low_,
                     const u16   *high_,
                     u32          origin_,
                     u32          phase_);

// On the owned 320-wide LRFORM bitmap, after the successful dry terrain pass
// and before overlays, write only the WORLD half using the live 256-entry PLUT.
void
painter_seam_apply(const PainterSeam *seam_,
                   u32               *bits_,
                   const u16         *palette_);

// Patch the per-draw 32x28 orb gate after terrain/backdrop setup and before
// replaying any pre-orb actor. Bit 0 is screen x orb_x_; row 0 is screen y20.
// Do not apply this to cached masks or to the post-actor gate.
void
painter_seam_patch_orb(const PainterSeam *seam_,
                       u32               *visible_,
                       s32                orb_x_);
