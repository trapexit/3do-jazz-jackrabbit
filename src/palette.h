#pragma once

#include "types.h"

enum
  {
    NativePalette_FILE_BYTES = 2336,
    NativePalette_COLORS = 256,
    NativePalette_RGB_BYTES = (NativePalette_COLORS * 3),
    NativePalette_GROUPS = 8,
    NativePalette_GROUP_COLORS = 32
  };

typedef enum NativePaletteStatus
{
  NativePaletteStatus_OK = 0,
  NativePaletteStatus_ARG,
  NativePaletteStatus_FORMAT
} NativePaletteStatus;

// Caller-resident context; PAL4 remains immutable and borrowed until rebinding.
// BASE5cf8, SCRATCH6308 and displayed RGB6 are independent of one another.
// One array serves full-index reads as well as eight stable 32-word PLUT views.
typedef struct NativePalette
{
  const u8 *source;
  u8 base[NativePalette_RGB_BYTES];
  u8 scratch[NativePalette_RGB_BYTES];
  u8 output[NativePalette_RGB_BYTES];
  u16 plut[NativePalette_COLORS];
  u32 progress;
  u32 duration;
  u32 active;
  u32 from_scratch;
  u32 cycle_phase;
  s32 water_y;
  u32 effect;
  u32 cycle_enabled;
  u32 gap_6177;
  u32 animation_enabled;
  u32 step_factor;
} NativePalette;

// Validates exact PAL4 layout/components before changing state; no allocation.
NativePaletteStatus NativePaletteBind(NativePalette *state_, const void *bytes_, u32 size_);
// Sets original427a admission; configure before Effect, independently of fade stepping.
void NativePaletteAnimation(NativePalette *state_, int enabled_);
// Load-only1:2ee2/3265..38e0 construction; call once after Bind, before any fade.
void NativePaletteEffect(NativePalette *state_, u32 effect_);
// Full WORLD entry only: fade from a completed planet's white or ordinary black.
void NativePaletteBeginLevel(NativePalette *state_, int from_planet_);
// Original DS:e180 signed full-pixel surface, supplied at its painter-time boundary.
void NativePaletteWater(NativePalette *state_, s32 water_y_);
// Original DS:e200 gate; separate from the59.713-Hz tick used by32-color rings.
void NativePaletteCycle(NativePalette *state_, int enabled_);
// Simulation-only writer order6:0002; live fade suppresses only direct output.
// Mode2 requires its lower-clamped signed16(camera_y_-10) lookup index <2048.
// Original6:00f5 has no upper clamp; the camera owner must provide that domain.
// Refresh effect-2 sky on the original c538 seed/vertical-command flag or an
// active fade, not merely when the final (clamped) camera position changes.
void NativePaletteEnvironment(NativePalette *state_,
                              int sky_update_,
                              s32 camera_x_,
                              s32 camera_y_,
                              u32 native_tick_);
// TNT always snapshots BASE, never current output. Level owns the14-PRE reversal.
void NativePaletteBeginTnt(NativePalette *state_);
void NativePaletteBeginConstant(NativePalette *state_,
                                u8 red6_,
                                u8 green6_,
                                u8 blue6_,
                                u32 duration_,
                                int from_constant_);
void NativePaletteRestore(NativePalette *state_, u32 duration_);
// Emits progress0..duration inclusive; only blocking has an exact-source endpoint.
// Completion copies SOURCE to BASE without silently replacing displayed OUTPUT.
void NativePaletteStep(NativePalette *state_, int blocking_);
u16 NativePaletteColor(const NativePalette *state_, u32 native_index_);
const u16 *NativePaletteGroup(const NativePalette *state_, u32 group_);
int NativePaletteActive(const NativePalette *state_);

// Pure in-place indexed palette variant: only 112..127 and 192..255 change.
// Requires a non-NULL 256-entry native u16 palette; shares the retail overwritten
// first-entry wrap, rather than an ordinary lossless 16-color rotation.
// The caller owns pause/NONE gating and scene tick scheduling.
void PaletteRotateRamps(u16 palette_[256], u32 native_steps_);
