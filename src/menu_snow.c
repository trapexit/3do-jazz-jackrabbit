#include "menu_snow.h"
#include "string.h"

#define MASK(n) (128U >> ((n) & 7U))
#define WHITE 247U
#define SKIP_RESTORE 239U

#if defined(__CC_NORCROFT)
#define SNOW_INLINE __inline
#elif defined(__GNUC__)
#define SNOW_INLINE __inline__
#else
#define SNOW_INLINE
#endif


static unsigned int word(const unsigned char *p)
{
  return ((unsigned int)p[0] << 24) | ((unsigned int)p[1] << 16) |
         ((unsigned int)p[2] << 8) | p[3];
}

int menu_snow_decode(unsigned char *classes, const unsigned char *bank,
                     unsigned int bytes, unsigned int choices, unsigned int choice)
{
  unsigned int start, stop, count, total = 0;
  unsigned int header = 8U + choices * 4U;
  const unsigned char *src;
  if (!choices || choices > 11U || choice >= choices || bytes < header ||
      word(bank) != choices || word(bank + 4) != header ||
      word(bank + 4 + choices * 4U) != bytes) return 0;
  start = word(bank + 4 + choice * 4U);
  stop = word(bank + 8 + choice * 4U);
  if (start < header || stop > bytes || stop <= start) return 0;
  src = bank + start;
  while (src < bank + stop) {
    unsigned int code = *src++;
    count = (code & 127U) + 1U;
    if (count > MENU_SNOW_CLASS_BYTES - total) return 0;
    if (code & 128U) {
      if (src == bank + stop) return 0;
      memset(classes + total, *src++, count);
    } else {
      if (count > (unsigned int)(bank + stop - src)) return 0;
      memcpy(classes + total, src, count);
      src += count;
    }
    total += count;
  }
  return total == MENU_SNOW_CLASS_BYTES;
}

static unsigned int random_below(MenuSnow *s, unsigned int n)
{
  unsigned int r = (s->rng = s->rng * 0x08088405U + 1U);
  /* Original 10:1941 uses the upper 32 bits of the unsigned product. */
  return (((r >> 16) * n) + (((r & 65535U) * n) >> 16)) >> 16;
}

static void respawn(MenuSnow *s, MenuFlake *f, int initial)
{
  f->y = (unsigned char)random_below(s, initial ? 190U : 10U);
  f->x = (unsigned char)random_below(s, initial ? 255U : 256U);
  f->phase = (unsigned short)random_below(s, 4096U);
  f->saved = SKIP_RESTORE;
}

void menu_snow_init(MenuSnow *s, const short *sine, unsigned int seed)
{
  unsigned int i;
  s->rng = seed;
  for (i = 0; i < 1024; ++i) {
    /* SAR, not truncation toward zero, in 6:39f0 for amplitude 16. */
    int value = sine[i];
    s->sine[i] = (signed char)(value >= 0 ? value / 2048 : -((-value + 2047) / 2048));
  }
}

/* The plasma loop uses a *little-endian word* from backing, not two
 * independent transparent tests (2:07ca). A deposited left pixel can
 * disappear when its right neighbour is a plasma index less than 15. */
static void pair_mask(MenuSnow *s, unsigned int n)
{
  unsigned int p = n >> 1, m = MASK(p);
  n &= ~1U;
  if ((s->backing[n] | ((unsigned int)s->backing[n+1] << 8)) > 0x0f0fU)
    s->hold[p >> 3] |= (unsigned char)m;
  else s->hold[p >> 3] &= (unsigned char)~m;
}

void menu_snow_reset(MenuSnow *s)
{
  unsigned int i;
  for (i = 0; i < MENU_SNOW_COUNT; ++i) respawn(s, s->flakes + i, 1);
}

void menu_snow_project(MenuSnow *s)
{
  unsigned int i;
  for (i = 0; i < MENU_SNOW_PIXELS; ++i) s->pixels[i] = s->palette[s->front[i]];
}

void menu_snow_picture(MenuSnow *s, const unsigned char *art, const unsigned char *plasma)
{
  unsigned int i, v;
  memcpy(s->backing, art, MENU_SNOW_PIXELS);
  for (i = 0; i < MENU_SNOW_PIXELS; i += 2) {
    if (plasma && (s->backing[i] | ((unsigned int)s->backing[i+1] << 8)) <= 0x0f0fU) {
      v = plasma[i >> 1];
      s->backing[i] = s->backing[i+1] = (unsigned char)v;
    }
    pair_mask(s, i);
  }
  memcpy(s->front, s->backing, MENU_SNOW_PIXELS);
  menu_snow_project(s);
}

void menu_snow_change(MenuSnow *s, unsigned int n, unsigned char index)
{
  s->front[n] = s->backing[n] = index;
  pair_mask(s, n);
}

static SNOW_INLINE void paint(MenuSnow *s, unsigned int n, unsigned int c)
{
  s->front[n] = (unsigned char)c;
  s->pixels[n] = s->palette[c];
}

static SNOW_INLINE void erase(MenuSnow *s, unsigned int n, unsigned int saved)
{
  if (saved != SKIP_RESTORE && s->front[n] == WHITE) paint(s, n, saved);
}

static void deposit(MenuSnow *s, unsigned int n)
{
  if (s->front[n] < 16U) {
    menu_snow_change(s, n, WHITE);
    s->pixels[n] = s->palette[WHITE];
  }
}

static SNOW_INLINE unsigned int column(const MenuSnow *s, unsigned int origin, unsigned int phase)
{
  int x = (int)origin + s->sine[phase & 1023U];
  return (x < 0) ? 0U : (x > 319 ? 319U : (unsigned int)x);
}

void menu_snow_step(MenuSnow *s, const unsigned char *plasma, unsigned int parity)
{
  unsigned int y, x, n, i, phase, rate, origin, pos;
  MenuFlake *f;
  /* Restore plasma before moving flakes, with FS independent of ES. */
  if (plasma) for (y = parity; y < MENU_SNOW_HEIGHT; y += 2) {
    unsigned int limit = (y + 1U) * MENU_SNOW_WIDTH;
    for (n = y * MENU_SNOW_WIDTH; n < limit; n += 16U) {
      unsigned int mask = s->hold[n >> 4];
      if (mask == 255U) continue;
      for (x = 0; x < 16U; x += 2, mask <<= 1) {
        unsigned int v;
        if (mask & 128U) continue;
        v = plasma[(n + x) >> 1];
        s->front[n+x] = s->front[n+x+1] = (unsigned char)v;
        s->pixels[n+x] = s->pixels[n+x+1] = s->palette[v];
      }
    }
  }
  for (i = 0, f = s->flakes; i < MENU_SNOW_COUNT; ++i, ++f) {
    phase = f->phase;
    y = f->y;
    if (i < 256 && phase >= 0x4000U) {
      x = phase & 0x3fffU;
      n = y * MENU_SNOW_WIDTH + x;
      if (n >= 0xf8beU || y >= 199U || x >= MENU_SNOW_WIDTH) { respawn(s, f, 0); continue; }
      erase(s, n, f->saved);
      pos = n + MENU_SNOW_WIDTH;
      if (s->front[pos] >= 16U) {
        if (x && s->front[pos-1] < 16U) { --x; --pos; }
        else if (x < 319U && s->front[pos+1] < 16U) { ++x; ++pos; }
        else { deposit(s, n); respawn(s, f, 0); continue; }
      }
      if (++y == 199U) { deposit(s, pos); respawn(s, f, 0); continue; }
      f->phase = (unsigned short)(0x4000U + x);
    } else {
      origin = f->x + (f->x >> 2);
      x = column(s, origin, phase);
      n = y * MENU_SNOW_WIDTH + x;
      if (n < 0xf9ffU) erase(s, n, f->saved);
      rate = (phase >> 10) & 15U;
      phase = (rate << 10) | ((phase + rate - 8U) & 1023U);
      f->phase = (unsigned short)phase;
      y += (i < 256) ? 1U : 2U;
      if (y >= MENU_SNOW_HEIGHT) { respawn(s, f, 0); continue; }
      x = column(s, origin, phase);
      pos = y * MENU_SNOW_WIDTH + x;
      if (pos >= 0xf9ffU) { f->y = (unsigned char)y; continue; }
      if (i < 256 && s->front[pos] >= 16U) {
        f->y = (unsigned char)y;
        f->phase = (unsigned short)(0x4000U + x);
        continue;
      }
    }
    f->y = (unsigned char)y;
    f->saved = s->front[pos];
    paint(s, pos, WHITE);
  }
}
