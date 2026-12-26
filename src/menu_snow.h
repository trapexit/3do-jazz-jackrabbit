#ifndef MENU_SNOW_H
#define MENU_SNOW_H

/* FILE0001 2:0002..051a: the logical VGA and backing pages retain exact
 * palette indices, including the old saved byte carried into a collision. */
#define MENU_SNOW_WIDTH 320U
#define MENU_SNOW_HEIGHT 200U
#define MENU_SNOW_PIXELS (MENU_SNOW_WIDTH * MENU_SNOW_HEIGHT)
#define MENU_SNOW_CLASS_BYTES (MENU_SNOW_PIXELS / 4U)
#define MENU_SNOW_BIT_BYTES (MENU_SNOW_PIXELS / 8U)
#define MENU_SNOW_COUNT 512U

typedef struct MenuFlake {
  unsigned short phase;
  unsigned char x, y, saved;
} MenuFlake;

typedef struct MenuSnow {
  unsigned char *front;
  unsigned short *pixels;
  const unsigned short *palette;
  unsigned char backing[MENU_SNOW_PIXELS];
  unsigned char hold[MENU_SNOW_PIXELS / 16U]; /* one bit per DOS word */
  signed char sine[1024];
  MenuFlake flakes[MENU_SNOW_COUNT];
  unsigned int rng;
} MenuSnow;

int menu_snow_decode(unsigned char *classes, const unsigned char *bank,
                     unsigned int bytes, unsigned int choices, unsigned int choice);
void menu_snow_init(MenuSnow *s, const short *sine, unsigned int seed);
void menu_snow_reset(MenuSnow *s);
void menu_snow_picture(MenuSnow *s, const unsigned char *art, const unsigned char *plasma);
void menu_snow_change(MenuSnow *s, unsigned int n, unsigned char index);
void menu_snow_project(MenuSnow *s);
void menu_snow_step(MenuSnow *s, const unsigned char *plasma, unsigned int parity);
#endif
