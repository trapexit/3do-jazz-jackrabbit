#pragma once

#include "graphics.h"
#include "types.h"

// Prefills the first ANM5 windows and validates their source records, then
// applies frame zero to borrowed identity VRAM. The returned RGB555 CEL borrows
// the scene surface and is materialized on demand. Required-data errors panic.
Err SceneAnimationBegin(const char *path_, CCB **out_);

// Advance the exact source timeline, joining and validating prefetched windows
// as needed. Backward/nonlocal seeks validate and restore any seek checkpoint.
void SceneAnimationFrame(u32 source_frame_);

// Set exact 0..256 RGB6 gain. A change invalidates the physical screen tags
// and the linear snapshot; it does not update source time or perform I/O.
void SceneAnimationSetGain(u32 gain_);

// Draw to the shell's current physical buffer. Pass nonzero only for an
// uncovered HOLD; its repeated frames can validate upcoming records. Draw any
// transition mask separately after this call.
void SceneAnimationDraw(int incremental_);

// Materialize the current frame/gain in the borrowed RGB555 CEL. This is for
// direct pixel reads and performs neither drawing nor I/O.
void SceneAnimationSnapshot(void);

// Idempotently joins I/O and detaches every borrowed view.
// The returned CCB must never be UnloadCel'd or DeleteCel'd.
void SceneAnimationEnd(void);
