#pragma once

#include "indexed_cel.h"

/* Font binds GDB3 once, independently of the live Level atlas. */
const IndexedCelBank *font_world_glyph_bank(void);
/* Font's proportional FONTS walker supplies the fresh slot descriptor. */
void LevelAppendWorldGlyph(IndexedCelList *list_, const IndexedCelMember *member_,
                           s32 x_, s32 y_, u32 glyph_);
