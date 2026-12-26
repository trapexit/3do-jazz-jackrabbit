/* Copyright (c) 2026. Native 3DO port of Jazz Jackrabbit (DOS). */
#pragma once

// The SDK-qualified path avoids both the project name and Norcroft's
// path-sensitive pragma-once identity (no ../3do alias).
#include "3do/audio.h"

typedef enum SfxId
  {
    SFX_JUMP,
    SFX_PICKUP,
    SFX_SHOOT,
    SFX_HURT,
    SFX_COUNT
  } SfxId;

enum
  {
    AUDIO_NATIVE_MUSIC_LEVEL = 140,
    AUDIO_NATIVE_SFX_LEVEL = 180,
    AUDIO_NATIVE_LEVEL_MAX = 240
  };

typedef enum AudioTransitionStage
  {
    AudioTransitionStage_WORLD,
    AudioTransitionStage_PALETTE,
    AudioTransitionStage_CLEANUP
  } AudioTransitionStage;

// Level owns timing: begin snapshots native unity levels without advancing;
// step subtracts source-domain units (world 2/4, palette 4/4, cleanup 4/8).
// Native levels are 1..240, not percentages. Begin requires music > 1 and
// effects >= 4; set accepts 1..the corresponding captured unity level.
// Effects retain original descriptor-volume64 quantization, floor(level / 4),
// through retained mixer knobs, including voices subsequently started.
// Music uses the explicitly approved normalized postmix envelope during
// source-timed fades, not original note-dependent driver rounding.
// User volume/mute, playback cursors, pitch, pan and settings are untouched.
void audio_transition_begin(u32 music_level_, u32 sfx_level_);
void audio_transition_step(AudioTransitionStage stage_);
void audio_transition_set_levels(u32 music_level_, u32 sfx_level_);
// Both outputs are required. Query is valid before begin and after reset.
void audio_transition_get_levels(u32 *music_level_, u32 *sfx_level_);
// Matches the original residual cleanup predicate: music level <= 1.
int audio_transition_is_done(void);
// Call only at an actual new level/scene owner boundary, not each frame,
// track request, or SFX binding. Restores the exact pre-transition gain path.
void audio_transition_reset(void);

// Loads required original signed8 PCM directly into its generated sector-rounded DMA bucket.
// Owns folio, mixer, 25 samples, four samplers and 100 attachments until shutdown.
// Required asset or DSP failure logs context and intentionally never returns.
// Idempotent; initial bindings are those of original LEVEL0.000.
Err SfxInit(void);
// Changes retained mixer knobs immediately; no allocation or voice restart.
void SfxSetVolume(int percent_);

// Plays the scene-bound original slot for this generic effect.
// Repeated and different original slots overlap on four bounded DSP voices.
// Invalid ids, uninitialized calls and declared original silence are no-ops.
void SfxPlay(int id_);

// Plays original 1-based event/projectile sound codes (0 means silence).
// Regular6:3364 uses the loaded original descriptor pan+7, not spatial pan0.
// Every valid code advances the original four-slot ring and stops its victim,
// even if another voice is idle or this slot's original sample is absent.
// An absent sample leaves both victim mixer gains muted, including held DSP output.
// No allocation, file read, payload conversion or payload copy occurs during play.
void sfx_play_original(u32 index_);
// Original 6:33cf spatial trigger. screen_x_ is in original four-pixel
// horizontal units (0..82 visible); off-screen coordinates clamp to hard pan.
// Uses selected MDRV004D stereo balance while retaining native master gain.
void sfx_play_original_at(u32 index_, s32 screen_x_);
// Same spatial trigger for world-pixel origins, using the unshaken camera.
void sfx_play_original_world(u32 index_, s32 world_x_);

// Select original LEVELn.www or BONUSMAP.www names/rates without allocating/reading.
// Stops and mutes prior voices. Returns -1 for unknown identity or before initialization.
// Unavailable names from original shipping data are diagnosed and left silent.
Err SfxSetLevel(int level_, int world_);
Err SfxSetBonus(int map_);

// Releases attachments before samples before the borrowed arena; idempotent.
// Caller must release other audio users before closing this shared audio folio.
void SfxShutdown(void);
