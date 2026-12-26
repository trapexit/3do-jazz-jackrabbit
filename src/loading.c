/* Cold shell presentation only. No simulation, timers, palette or scene ownership. */
#include "loading.h"
#include "game.h"
#include "level.h"
#include "blockfile.h"
#include "string.h"

#define LOAD_BYTES 6144U
#define GLYPH_BASE 8U
#define LABEL_BASE (GLYPH_BASE + 26U * 4U)
#define EXTRA_LABELS 6U

static const char load_path[] = "Jazz/loading.bin";

static u32 be16(const u8 *p)
{
    return ((u32)p[0] << 8) | p[1];
}

static void draw_line(u32 *bits, const u8 *bank, u32 size, u32 slot, int y)
{
    /* DAC writes at 2:129d: identical R/G/B VGA6 4,12,21,29,38,46,55,63. */
    static const u16 gray[] = {0, 2*1057, 6*1057, 10*1057, 14*1057,
                               19*1057, 23*1057, 27*1057, 31*1057};
    u32 end = LABEL_BASE + 2U * ((u32)bank[5] + EXTRA_LABELS);
    u32 off = be16(bank + LABEL_BASE + 2U * slot);
    u32 i, row, col, count, digit;
    const u8 *letters;
    const u8 *g;
    const u8 *pixels;
    int width = 0;
    int x;

    if(off < end || off >= size) game_asset_panic(load_path, "label offset");
    count = bank[off++];
    if(!count || count > 30U || count > size - off) game_asset_panic(load_path, "label extent");
    letters = bank + off;
    for(i = 0; i < count; ++i)
      {
        if(letters[i] == ' ') width += bank[4];
        else
          {
            if(letters[i] < 'A' || letters[i] > 'Z') game_asset_panic(load_path, "label character");
            width += bank[GLYPH_BASE + 4U * (letters[i] - 'A') + 2U] + 1;
          }
      }
    if(width > GAME_SCREEN_W) game_asset_panic(load_path, "label width");
    x = GAME_SCREEN_W / 2 - width / 2;
    for(i = 0; i < count; ++i)
      {
        u32 stride;
        if(letters[i] == ' ') { x += bank[4]; continue; }
        g = bank + GLYPH_BASE + 4U * (letters[i] - 'A');
        off = be16(g);
        stride = (g[2] + 1U) >> 1;
        if(!stride || !g[3] || g[3] > 22U || off < end || off >= size || stride * g[3] > size - off)
          game_asset_panic(load_path, "glyph extent");
        pixels = bank + off;
        for(row = 0; row < g[3]; ++row)
          {
            u32 line = (u32)y + row;
            u32 *out = bits + (line / 2U) * GAME_SCREEN_W + x;
            u32 shift = (line & 1U) ? 0U : 16U;
            for(col = 0; col < g[2]; ++col)
              {
                digit = pixels[col / 2U];
                digit = (col & 1U) ? (digit & 15U) : (digit >> 4);
                if(digit > 8U) game_asset_panic(load_path, "glyph shade");
                if(digit) out[col] |= (u32)gray[digit] << shift;
              }
            pixels += stride;
          }
        x += g[2] + 1;
      }
}

static void draw(int index, int extra, int bonus)
{
    /* Menus/Planet/WORLD/Bonus have exited: borrow three sectors from the
       dormant tile atlas, never touch live screen history or grow an owner. */
    u8 *bank = (u8 *)LevelBorrowAtlasStorage(LOAD_BYTES);
    Bitmap *bm = gGame.sc.sc_Bitmaps[gGame.sc.sc_curScreen];
    s32 size;
    u32 slot;
    if(LoadFileHere(load_path, &size, bank, LOAD_BYTES) == NULL || size < (s32)LABEL_BASE ||
       size > (s32)LOAD_BYTES || memcmp(bank, "LDF1", 4) || be16(bank + 6) != (u32)size ||
       LABEL_BASE + 2U * (bank[5] + EXTRA_LABELS) > (u32)size || index >= (int)bank[5])
      game_asset_panic(load_path, "font bank");
    slot = (index < 0) ? (u32)bank[5] + (u32)extra : (u32)index;
    if(bm->bm_Width != GAME_SCREEN_W || bm->bm_Height != GAME_SCREEN_H)
      game_asset_panic(load_path, "screen geometry");
    memset(bm->bm_Buffer, 0, GAME_SCREEN_W * GAME_SCREEN_H * 2U);
    /* Ordinary: (2760-ad4)/84=87. Bonus resets the CRTC origin: 17a0/84=72;
       the second blit advances another 0738/84=22 rows. Screen row199 is black. */
    draw_line((u32 *)bm->bm_Buffer, bank, (u32)size, slot, bonus ? 72 : 87);
    if(bonus) draw_line((u32 *)bm->bm_Buffer, bank, (u32)size, (u32)bank[5] + 5U, 94);
}

void LoadingDrawWorld(int index_, int reason_)
{
    if(reason_ == 5 || reason_ == 6) draw(-1, reason_ - 5, 0);
    else draw(index_, 0, 0);
}

void LoadingDrawBonus(int map_)
{
    draw(-1, 2 + map_ % 3, 1);
}
