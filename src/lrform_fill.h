#pragma once

#include "types.h"

/* Fills count (> 0) LRFORM row pairs of exactly 320 words; every word of
 * pair i is pairs_[i], with the upper row's RGB555 in the high halfword. */
void lrform_fill_pairs_armv3(u32 *out_, const u32 *pairs_, u32 count_);

/* Fills count_ (> 0) LRFORM row pairs at a 320-word stride. Writes words_
 * consecutive words per pair (a multiple of 8, from 8 to 320), each equal
 * to pairs_[i] with the upper row's RGB555 in the high halfword. */
void
lrform_fill_blocks_armv3(u32 *out_, const u32 *pairs_, u32 count_, u32 words_);
