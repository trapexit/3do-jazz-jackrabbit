#pragma once

#include "types.h"

/* Only admitted MCP2 packed16 pages use this writer. Each payload starts as
 * BE16 0x0100 | source index; an inactive CEL is never submitted to MADAM. */
#define MENU_DAC_COMPONENTS 34U
#define MENU_DAC_RGB6_BYTES 768U

typedef struct MenuDacCel {
    u8 *pdat;
    u32 width, height, first;
    int visible;
} MenuDacCel;

typedef struct MenuDacPosition {
    u16 x, y;
} MenuDacPosition;

typedef struct MenuDac {
    const u8 *rgb6;
    u8 *indices;
    u32 capacity, used, count, started_at, factor, duration;
    int descending, running;
    u16 colors[256];
    MenuDacCel cels[MENU_DAC_COMPONENTS];
} MenuDac;

/* Borrow RGB6 and cache until close. Init rejects invalid DAC components and
 * starts at the settled 31-retrace ascent factor. Main starts at full DAC. */
int MenuDac_init(MenuDac *dac, const u8 *rgb6, u8 *indices, u32 capacity);
/* Caller admits row/packet extents first. Bind visible members in painter
 * order, or bind a whole resident page at its settled factor and maintain
 * cel.visible in that order. Inactive members are checked and left tagged
 * when not bound. Navigation on a resident page only changes visibility. */
int MenuDac_bind(MenuDac *dac, u8 *pdat, u32 width, u32 height, int visible);
void MenuDac_clear_selection(MenuDac *dac);
/* Composite onto 320x200 caller-owned index bytes. Supply one logical (x,y)
 * per visible CEL in bind order. Skips/EOL preserve existing bytes; start
 * with zeroes for a cold page. Bad count/coordinates leave output unchanged. */
int MenuDac_paint(const MenuDac *dac, u8 *raster,
                  const MenuDacPosition *positions, u32 count);
/* Start on the first presented target page; no file-load time counts. */
void MenuDac_start(MenuDac *dac, u32 usec);
void MenuDac_full(MenuDac *dac);
void MenuDac_fade_out(MenuDac *dac, u32 usec, u32 duration);
int MenuDac_update(MenuDac *dac, u32 usec);
u16 MenuDac_color(const MenuDac *dac, u32 index);
