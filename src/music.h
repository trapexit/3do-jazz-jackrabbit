/*
 * Copyright (c) 2026. 3DO port of Jazz Jackrabbit (DOS).
 *
 * Looping background music, streamed from pre-rendered M3B1 files
 * (44100 Hz stereo 16-bit PCM rendered offline from the DOS PSM modules
 * by pinned tools/psm2wav + tools/musenc.py). Lossless aligned packets store
 * up to 4094 samples per lane. Short final packets share a sufficiently long
 * DMA owner with a prefix packet; sub-64-frame tracks repeat complete cycles.
 * Counts/padding add no audio frames. The source OPLH audit verifies
 * every shipped playlist returns to audible order zero; command indices are
 * not flattened order indices. This is not bit-exact DOS-driver synthesis.
 *
 * Music owns its own audio folio clients (a private mixer4x2 instance and
 * one authored fixeddualmono.dsp voice feeding separate left/right inputs).
 * Both FIFO attachment chains start atomically through StartInstrument();
 * each DMA owner is reusable only after both real completion cues arrive.
 * Four 16KiB buffers are the only resident PCM; sector reads fill them directly.
 * Mixers sum their DAC feeds without touching the SFX-owned instruments.
 */

#pragma once

#include "types.h"

/* Open the audio instruments and allocate the streaming buffers. Call once
 * from main() after SfxInit(); returns < 0 on failure. */
Err MusicInit(void);

// Loop a required staged M3B1 file, replacing the previous track. Returns 0.
// The non-NULL path must remain valid until MusicStop() or the next MusicPlay().
// Any open, format, read, or playback failure panics/busy-waits.
// Native missing modules are fatal; a scene with no music request must not call
// this function. Explicit silence uses MusicStop(), not a fabricated filename.
Err MusicPlay(const char *path_);

// Start path_ only when it is not already the active track. A repeated
// request for the current track preserves its file/sequence and services any
// coincident completed DMA buffers before acknowledging the command.
// Returns 0; a required-track failure panics.
Err MusicEnsurePlaying(const char *path_);

// Stop playback, gate both mixer lanes to silence, and release the track file.
// Safe when idle; the selected volume is retained for the next track.
void MusicStop(void);

// Select 0..100 percent of MUSIC_MAX_GAIN; changing volume while stopped stays silent.
void MusicSetVolume(int percent);

// Nonpersistent postmix envelope, composed after the existing user gain.
// 0 <= numerator_ <= denominator_ <= 65535, denominator_ > 0; 1/1 is unity.
// Both stereo lanes receive the same scalar. No restart, seek, owner/cue
// reset, sampler-amplitude change, or selected-volume change occurs.
// Stopped output stays gated. Owned by audio_transition_* / Level lifecycle.
void music_set_transition_gain(u32 numerator_, u32 denominator_);
