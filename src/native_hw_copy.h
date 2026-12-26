#pragma once

#include "types.h"

/* Copies words_ (> 0) words between word-aligned, non-overlapping buffers. */
void native_hw_copy_words_armv3(u32 *dst_, const u32 *src_, u32 words_);
