#pragma once

#include "types.h"

enum
  {
    Environment_FIRST_INDEX = 112,
    Environment_PALETTE_COLORS = 144,
    Environment_SOURCE_FIRST_INDEX = 128,
    Environment_SOURCE_COLORS = 96
  };

// Pure retail palette-address transforms, not tile selection or extra layers.
// Camera coordinates retain the DOS unsigned16 logical shifts. Zero means no
// environment transform. The caller supplies the simulation-owned native tick.
u32 EnvironmentPaletteKey(u32 effect_, s32 camera_x_, s32 camera_y_, u32 native_tick_);

// Mutable palette spans original112..255; immutable source spans128..223.
// Both buffers are caller-owned and non-NULL. Only the effect's native ranges
// change. No clock, randomness, allocation, copying, or presentation side effect.
void EnvironmentApplyPalette(u16 *palette_, const u16 *source_, u32 key_);
