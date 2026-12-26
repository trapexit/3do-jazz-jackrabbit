// Compile once with JAZZ_SMOKE_TITLE_FIXTURE, replacing the ordinary title.o.
#if defined(JAZZ_SMOKE_TITLE_FIXTURE)
#include "title.c"
#include "level.h"
#include "levels_gen.h"
#include "menu.h"
#include "io.h"

// Generated from staged ANM5 bytes as independent selector-0 HOLD fingerprints.
u32 ending_smoke_expected_crc(u32 scene_, u32 page_, u32 frame_);
u32 ending_smoke_expected_half_crc(u32 scene_, u32 page_, int final_);
static u32 g_ENDING_SCENE;
static void (*g_ENDING_PRESENT)(void);
static u32 g_ENDING_STEP_FIELDS;
static int g_ENDING_TIMING;
static u32 g_ENDING_DRAW_SCREEN;
static Item g_ENDING_RATE_VBL;
static u32 g_ENDING_FAILED_RATE_PAGES;
static
void
_ending_check_display(void);

static
void
_ending_require(int condition_, const char *label_)
{
  if(condition_)
    return;
  kprintf("JAZZ SMOKE FAIL: %s\n", label_);
  for(;;)
    {
    }
}


static
u32
_ending_crc(const u16 *pixels_, int lrform_)
{
  static const u32 TABLE[16] =
    {
      0x00000000U, 0x1db71064U, 0x3b6e20c8U, 0x26d930acU,
      0x76dc4190U, 0x6b6b51f4U, 0x4db26158U, 0x5005713cU,
      0xedb88320U, 0xf00f9344U, 0xd6d6a3e8U, 0xcb61b38cU,
      0x9b64c2b0U, 0x86d3d2d4U, 0xa00ae278U, 0xbdbdf21cU
    };
  u32 crc = 0xffffffffU;
  u32 stride = (lrform_ ? 2U : 1U);
  u32 x;
  u32 y;
  u32 color;

  for(y = 0; y < GAME_SCREEN_H; y++)
    {
      const u16 *row = pixels_ + (lrform_ ?
                         (((y & ~1U) * GAME_SCREEN_W) + (y & 1U)) :
                         (y * GAME_SCREEN_W));

      for(x = 0; x < GAME_SCREEN_W; x++, row += stride)
        {
          color = (*row & 0x7fffU);
          crc ^= (color >> 8);
          crc = ((crc >> 4) ^ TABLE[(crc & 15U)]);
          crc = ((crc >> 4) ^ TABLE[(crc & 15U)]);
          crc ^= (color & 255U);
          crc = ((crc >> 4) ^ TABLE[(crc & 15U)]);
          crc = ((crc >> 4) ^ TABLE[(crc & 15U)]);
        }
    }

  return (crc ^ 0xffffffffU);
}


static
void
_ending_check_gain(u32 expected_)
{
  SceneAnimationSnapshot();
  _ending_require(_ending_crc((const u16 *)g_SCENE_CEL->ccb_SourcePtr, 0) == expected_,
                   "scene identity bitmap preserves exact gain after seeking");
}


static
void
_ending_finish_transition(void)
{
  u32 step;

  gGame.padPressed = 0;
  for(step = 0; (step < 4U) && (gGame.state == GS_ENDSCREEN) &&
       (g_SCENE_PHASE != ScenePhase_HOLD); step++)
    {
      g_SCENE_LAST_USECS = (GameTimeUsec() - SCENE_USEC_PER_SECOND);
      SceneUpdate();
    }

  _ending_require((gGame.state != GS_ENDSCREEN) || (g_SCENE_PHASE == ScenePhase_HOLD),
                   "native fade completes in a finite elapsed-time window");
}


static
u32
_ending_frame_usec(u32 frame_, u32 rate_)
{
  u32 period;
  u32 cycles;
  u32 seconds;
  u32 part;
  u32 millis;

  if(rate_ == 0U)
    return 0;
  period = ((SCENE_IRQ_REQUEST_HZ / (rate_ / SCENE_RATE_SCALE)) + 1U);
  cycles = ((frame_ * period) * SCENE_IRQ_DIVISOR);
  seconds = (cycles / SCENE_PIT_HZ);
  part = ((cycles % SCENE_PIT_HZ) * 1000U);
  millis = (part / SCENE_PIT_HZ);
  part = ((part % SCENE_PIT_HZ) * 1000U);
  return ((seconds * SCENE_USEC_PER_SECOND) + (millis * 1000U) +
          ((part + (SCENE_PIT_HZ - 1U)) / SCENE_PIT_HZ));
}


static
void
_ending_step_elapsed(u32 elapsed_)
{
  u32 first = GrafBase->gf_VBLNumber;
  u32 updated;
  u32 presented;

  g_ENDING_DRAW_SCREEN = (u32)gGame.sc.sc_curScreen;
  g_SCENE_ELAPSED = elapsed_;
  // Exhaust source pixels independently of the separately tested native timeout.
  g_SCENE_PAGE_ELAPSED = 0;
  g_SCENE_LAST_USECS = GameTimeUsec();
  SceneUpdate();
  updated = GrafBase->gf_VBLNumber;
  if(g_ENDING_TIMING)
    g_ENDING_PRESENT();
  presented = GrafBase->gf_VBLNumber;
  g_ENDING_STEP_FIELDS = (presented - first);
  if(g_ENDING_TIMING && (g_ENDING_STEP_FIELDS > 2U))
    {
      kprintf("SMOKE scene-slow scene=%u page=%u source=%u\n",
              g_ENDING_SCENE, g_SCENE_PAGE, g_SCENE_LOADED_FRAME);
      kprintf("SMOKE scene-slow-fields=%u\n", g_ENDING_STEP_FIELDS);
      kprintf("SMOKE scene-slow-phases update=%u present=%u\n",
              (updated - first), (presented - updated));
    }
  if(!g_ENDING_TIMING && (_scene_word(_scene_page()) > 1U))
    {
      const Bitmap *bitmap = gGame.sc.sc_Bitmaps[g_ENDING_DRAW_SCREEN];

      _ending_require(_ending_crc((const u16 *)bitmap->bm_Buffer, 1) ==
                       ending_smoke_expected_crc(g_ENDING_SCENE, g_SCENE_PAGE, g_SCENE_LOADED_FRAME),
                       "actual LRFORM pixels match the authored source and gain");
    }
}


static
void
_ending_step_frame(u32 frame_, u32 rate_)
{
  _ending_step_elapsed(_ending_frame_usec(frame_, rate_));
}


static
void
_ending_check_seeks(u32 frames_, u32 rate_)
{
  u32 frame;
  u32 pass;

  for(pass = 0; pass < 7U; pass++)
    {
      switch(pass)
        {
          case 0: frame = (frames_ - 1U); break;
          case 1: frame = 0; break;
          case 2: frame = (frames_ / 2U); break;
          case 3: frame = (frames_ / 2U); break;
          case 4: frame = (frames_ - 1U); break;
          case 5: frame = 1; break;
          default: frame = 0; break;
        }
      _ending_step_frame(frame, rate_);
      if((pass == 2U) || (pass == 4U))
        {
          SceneAnimationSetGain(128U);
          _ending_check_gain(ending_smoke_expected_half_crc(g_ENDING_SCENE, g_SCENE_PAGE,
                                                           (pass == 4U)));
          SceneAnimationSetGain(255U);
          _ending_check_gain(ending_smoke_expected_crc(g_ENDING_SCENE, g_SCENE_PAGE, frame));
        }
    }
}


static
void
_ending_check_page(void (*present_)(void))
{
  const u8 *page = _scene_page();
  u32 frames = _scene_word(page);
  u32 rate = _scene_word(page + 4);
  u32 seconds = (_scene_word(page + 8) & 255U);
  u32 manual = (_scene_word(page + 8) >> 8);
  u32 number = g_SCENE_PAGE;
  u32 frame;
  u32 render;
  u32 renders = 1;
  u32 previous = 0;
  u32 last_usec = 0;
  u32 last_present = 0;
  u32 elapsed;
  u32 fields = 0;
  u32 frames_per_second = (u32)GrafBase->gf_VBLFreq;
  u32 worst = 0;
  u32 worst_render = 0;
  u32 worst_source = 0;
  u32 epoch;
  u32 deadline;
  u32 now;
  u32 late = 0;

  _ending_require(g_SCENE_PHASE == ScenePhase_HOLD, "animation starts after fade-in");
  g_ENDING_TIMING = (frames > 1U);
  if(frames > 1U)
    {
      last_usec = _ending_frame_usec((frames - 1U), rate);
      last_present = (((last_usec * 30U) + 999999U) / 1000000U);
      renders = (last_present + 1U);
      epoch = GrafBase->gf_VBLNumber;
      for(render = 0; render <= last_present; render++)
        {
          elapsed = ((render * SCENE_USEC_PER_SECOND) / 30U);
          if(elapsed > last_usec)
            elapsed = last_usec;
          _ending_step_elapsed(elapsed);
          fields += g_ENDING_STEP_FIELDS;
          if(g_ENDING_STEP_FIELDS > worst)
            {
              worst = g_ENDING_STEP_FIELDS;
              worst_render = render;
              worst_source = g_SCENE_LOADED_FRAME;
            }
          _ending_require(((g_SCENE_LOADED_FRAME - previous) <= 1U) &&
                           (g_SCENE_PAGE == number),
                           "30Hz presentation preserves every authored source frame in order");
          previous = g_SCENE_LOADED_FRAME;
          deadline = (epoch + (((render + 1U) * frames_per_second) / 30U));
          now = GrafBase->gf_VBLNumber;
          if(now < deadline)
            _ending_require(WaitVBL(g_ENDING_RATE_VBL, (s32)(deadline - now)) >= 0,
                            "30Hz ending fixture paces to its guest VBL deadline");
          else if(now > deadline)
            late++;
        }
      _ending_require(previous == (frames - 1U),
                       "authored timeline reaches its final source frame");
      g_ENDING_TIMING = 0;
      for(frame = 0; frame < frames; frame++)
        {
          _ending_step_frame(frame, rate);
          _ending_require(g_SCENE_LOADED_FRAME == frame, "each authored frame is read back");
          present_();
        }
      _ending_check_display();
    }
  else
    {
      for(frame = 0; frame < frames; frame++)
        {
          _ending_step_frame(frame, rate);
          _ending_require((g_SCENE_LOADED_FRAME == frame) && (g_SCENE_PAGE == number),
                           "SceneUpdate resolves every source timeline frame in order");
        }
    }
  g_ENDING_TIMING = 0;

  if(frames > 1U)
    {
      kprintf("SMOKE scene-rate scene=%u page=%u frames=%u\n",
              g_ENDING_SCENE, g_SCENE_PAGE, frames);
      kprintf("SMOKE scene-rate renders=%u rate=%u\n", renders, rate);
      kprintf("SMOKE scene-rate fields=%u worst=%u hz=%u\n",
              fields, worst, frames_per_second);
      kprintf("SMOKE scene-rate-worst scene=%u page=%u render=%u\n",
              g_ENDING_SCENE, number, worst_render);
      kprintf("SMOKE scene-rate-worst-source=%u fields=%u\n", worst_source, worst);
      kprintf("SMOKE scene-rate-deadline misses=%u\n", late);
      if((worst > 2U) || (late != 0U))
        g_ENDING_FAILED_RATE_PAGES++;
      _ending_require((fields * 30U) <= (renders * frames_per_second),
                      "authored 30Hz presentation sustains at least 30 rendered FPS");
      _ending_check_seeks(frames, rate);
    }
  _ending_step_frame(0, rate);
  present_();
  if(manual != 0U)
    gGame.padPressed = ControlA;
  else if(seconds != 0U)
    {
      g_SCENE_PAGE_ELAPSED = ((seconds + 1U) * SCENE_USEC_PER_SECOND);
    }
  else
    g_SCENE_ELAPSED = _ending_frame_usec(frames, rate);
  g_SCENE_LAST_USECS = GameTimeUsec();
  SceneUpdate();
  _ending_finish_transition();
}


static
void
_ending_check_fade(void)
{
  u32 level;
  u32 color;
  u32 expected;

  gGame.state = GS_ENDSCREEN;
  gGame.padPressed = 0;
  SceneEnter("Jazz/ende1");
  for(level = 0; level <= SCENE_FADE_STEPS; level++)
    {
      g_SCENE_LAST_USECS = (GameTimeUsec() - ((level == 0U) ? 0U : 14269U));
      SceneUpdate();
      color = ((255U * (level * SCENE_FADE_GAIN_STEP)) / SCENE_FADE_SCALE);
      expected = MakeCLUTColorEntry(31, color, color, color);
      _ending_require((g_SCENE_FADE_LEVEL == level) &&
                       (g_SCENE_COLOR_ENTRIES[31] == expected),
                       "SceneUpdate applies the native seventeen-per-retrace fade curve");
      _ending_require(g_SCENE_ELAPSED == 0U, "fade-in preserves the animation clock");
    }

  _ending_require((g_SCENE_PHASE == ScenePhase_HOLD) && (g_SCENE_PAGE_ELAPSED > 0U),
                   "page timeout includes incoming fade while animation time excludes it");
  gGame.padPressed = ControlA;
  SceneUpdate();
  _ending_require(g_SCENE_PHASE == ScenePhase_OUT, "confirmation fades the outgoing page");
  gGame.padPressed = ControlB;
  g_SCENE_LAST_USECS = GameTimeUsec();
  SceneUpdate();
  _ending_finish_transition();
  _ending_require(g_SCENE_PAGE == 1U, "cancel during native fade is ignored, not queued");
  gGame.padPressed = ControlLeft;
  SceneUpdate();
  _ending_finish_transition();
  _ending_require(g_SCENE_PAGE == 0U, "left confirmation fades back to the previous page");
  gGame.padPressed = ControlB;
  SceneUpdate();
  _ending_finish_transition();
  _ending_require(gGame.state == GS_MENU, "cancel outside fade leaves the scene");
  EndScreenExit();
}


static
void
_ending_check_controls(void)
{
  gGame.state = GS_ENDSCREEN;
  gGame.padPressed = 0;
  SceneEnter("Jazz/ende5");
  g_SCENE_PAGE = 2U;
  _scene_begin_page();
  _ending_finish_transition();
  gGame.padPressed = ControlA;
  g_SCENE_LAST_USECS = GameTimeUsec();
  SceneUpdate();
  _ending_require(g_SCENE_PHASE == ScenePhase_HOLD,
                   "native navigation-disabled animation ignores confirmation");
  gGame.padPressed = 0;
  g_SCENE_PAGE_ELAPSED = ((5U * SCENE_USEC_PER_SECOND) + (SCENE_USEC_PER_SECOND / 2U));
  g_SCENE_LAST_USECS = GameTimeUsec();
  SceneUpdate();
  _ending_require(g_SCENE_PHASE == ScenePhase_HOLD, "six-second page does not expire early");
  g_SCENE_PAGE_ELAPSED = (6U * SCENE_USEC_PER_SECOND);
  g_SCENE_LAST_USECS = GameTimeUsec();
  SceneUpdate();
  _ending_finish_transition();
  _ending_require(g_SCENE_PAGE == 3U, "native BIOS-compatible page deadline advances");
  EndScreenExit();
}


// Expected masks come from raw6:245b/249a/25a0, not the runtime span builder.
static
u32
_ending_bitmap_pixel(u32 screen_, u32 x_, u32 y_)
{
  const u32 *pixels = (const u32 *)gGame.sc.sc_Bitmaps[screen_]->bm_Buffer;
  u32 word = pixels[(((y_ / 2U) * GAME_SCREEN_W) + x_)];

  return ((((y_ & 1U) != 0U) ? word : (word >> 16)) & 0x7fffU);
}


static
void
_ending_check_display(void)
{
  const u16 *pixels = (const u16 *)g_SCENE_CEL->ccb_SourcePtr;
  u32 x;
  u32 y;
  u32 actual;
  u32 expected;

  SceneAnimationSnapshot();
  for(y = 0; y < GAME_SCREEN_H; y++)
    {
      for(x = 0; x < GAME_SCREEN_W; x++)
        {
          actual = _ending_bitmap_pixel(g_ENDING_DRAW_SCREEN, x, y);
          expected = pixels[((y * GAME_SCREEN_W) + x)];
          if(actual != expected)
            {
              kprintf("SMOKE display x=%u y=%u screen=%u\n", x, y, g_ENDING_DRAW_SCREEN);
              kprintf("SMOKE display actual=%08lx expected=%08lx\n",
                      (unsigned long)actual, (unsigned long)expected);
              _ending_require(0, "actual displayed uncoded RGB555 CEL matches source pixels");
            }
        }
    }
}


static
u32
_ending_check_mask_row(u32 y_, u32 hash_)
{
  const u8 *row = ((const u8 *)g_SCENE_MASK + (y_ * SCENE_MASK_ROW_BYTES));
  u32 screen = (u32)gGame.sc.sc_curScreen;
  u32 other = ((screen + 1U) % gGame.sc.sc_NumScreens);
  u32 cursor = 2;
  u32 x = 0;
  u32 count;
  u32 visible;
  u32 expected;

  while(x < GAME_SCREEN_W)
    {
      visible = ((row[cursor] >> 6) == 2U);
      count = ((row[cursor++] & 63U) + 1U);
      if(!visible)
        cursor += 2;
      while(count-- != 0U)
        {
          expected = (visible ? _ending_bitmap_pixel(other, x, y_) : g_SCENE_CLEAR_COLOR);
          _ending_require(_ending_bitmap_pixel(screen, x, y_) == expected,
                           "actual circular CEL pixels match source word coverage");
          hash_ = ((hash_ ^ visible) * 16777619U);
          x++;
        }
    }

  return hash_;
}


static
void
_ending_check_mask(u32 expected_)
{
  u32 other = (((u32)gGame.sc.sc_curScreen + 1U) % gGame.sc.sc_NumScreens);
  u32 hash = 2166136261U;
  u32 y;
  u32 radius = g_SCENE_REVEAL_RADIUS;
  u32 ticks = g_SCENE_REVEAL_TICKS;

  // The other existing display buffer supplies the actual page's unmasked pixels.
  _ending_require(DrawCels(gGame.sc.sc_BitmapItems[other], g_SCENE_CEL) >= 0,
                   "draw independent full-page reference into existing display buffer");
  for(y = 0; y < GAME_SCREEN_H; y++)
    hash = _ending_check_mask_row(y, hash);
  if(hash != expected_)
    {
      kprintf("SMOKE circle ticks=%lu radii=%lu\n", (unsigned long)ticks, (unsigned long)radius);
      kprintf("SMOKE circle expected=%08lx actual=%08lx\n",
              (unsigned long)expected_,
              (unsigned long)hash);
    }

  _ending_require(hash == expected_, "circular reveal matches independent original mask hash");
  _ending_require((g_SCENE_REVEAL_RADIUS == radius) && (g_SCENE_REVEAL_TICKS == ticks),
                   "repeated full-page rendering cannot advance source circular reveal");
}


static
void
_ending_frontend_finish(void (*update_)(void))
{
  u32 step;

  gGame.padPressed = 0;
  for(step = 0; (step < 4U) &&
       ((g_SCENE_PHASE == ScenePhase_IN) || (g_SCENE_PHASE == ScenePhase_OUT)); step++)
    {
      g_SCENE_LAST_USECS = (GameTimeUsec() - SCENE_USEC_PER_SECOND);
      update_();
    }
}


static
void
_ending_check_reveal(void (*update_)(void))
{
  // Three radii are already copied before the first native retrace wait.
  static const u32 TICKS[] = {0U, 1U, 26U, 52U, 73U};
  static const u32 HASHES[] =
    {
      0x50f8fd07U,
      0xb65b477dU,
      0xf91c4a63U,
      0xc3928dd7U,
      0x2cc4ffc5U
    };
  u32 step;
  u32 elapsed;

  for(step = 0; step < (sizeof(TICKS) / sizeof(TICKS[0])); step++)
    {
      elapsed = ((TICKS[step] - g_SCENE_REVEAL_TICKS) * 14269U);
      g_SCENE_FADE_CARRY = 0;
      g_SCENE_LAST_USECS = (GameTimeUsec() - elapsed);
      gGame.padPressed = ControlB;
      update_();
      _ending_require((g_SCENE_PAGE == 0U) && (g_SCENE_PHASE == ScenePhase_IN) &&
                       (g_SCENE_REVEAL_TICKS == TICKS[step]) && (g_SCENE_ELAPSED == 0U),
                       "real frontend ignores input and animation throughout circular reveal");
      _ending_require(g_SCENE_COLOR_ENTRIES[31] == MakeCLUTColorEntry(31, 255, 255, 255),
                       "circular reveal installs full palette rather than incoming fade");
      _ending_check_mask(HASHES[step]);
    }

  gGame.padPressed = 0;
  g_SCENE_LAST_USECS = (GameTimeUsec() - 14269U);
  update_();
  _ending_require((g_SCENE_PHASE == ScenePhase_HOLD) &&
                   (g_SCENE_REVEAL_TICKS == SCENE_CIRCLE_TICKS) &&
                   (g_SCENE_PAGE_ELAPSED != 0U),
                   "circular wait completes while retaining native page timeout clock");
}


static
void
_ending_check_clear_color(void (*update_)(void))
{
  u8 *control = (u8 *)g_SCENE_CONTROLS;

  // A valid nonblack source palette0 must flow through CTL4 to actual hidden pixels.
  control[50] = 0x41;
  control[51] = 0x23;
  _scene_begin_page();
  g_SCENE_LAST_USECS = GameTimeUsec();
  update_();
  _ending_require(g_SCENE_CLEAR_COLOR == 0x4123U, "CTL4 carries explicit raw palette0 RGB555");
  _ending_check_mask(0x50f8fd07U);
  control[50] = 0;
  control[51] = 0;
  _scene_begin_page();
  _ending_frontend_finish(update_);
}


static
void
_ending_check_frontend(Err (*enter_)(void), void (*update_)(void), void (*exit_)(void),
                       GameState state_, u32 pages_)
{
  u32 page;

  gGame.state = state_;
  gGame.quit = 0;
  gGame.padPressed = 0;
  _ending_require(enter_() >= 0, "actual frontend consumer admits source scene program");
  _ending_require(g_SCENE_PAGES == pages_, "frontend page count comes from native program");
  _ending_check_reveal(update_);
  _ending_check_clear_color(update_);
  for(page = 0; page < pages_; page++)
    {
      _ending_require(g_SCENE_PAGE == page, "real frontend preserves original page order");
      gGame.padPressed = ControlA;
      g_SCENE_LAST_USECS = GameTimeUsec();
      update_();
      _ending_require(g_SCENE_PHASE == ScenePhase_OUT, "frontend confirmation fades outgoing page");
      _ending_frontend_finish(update_);
      if(g_SCENE_PHASE == ScenePhase_FINISHED)
        _ending_require(g_SCENE_COLOR_ENTRIES[31] == MakeCLUTColorEntry(31, 0, 0, 0),
                         "last outgoing page remains black until frontend exit");
    }

  update_();
  _ending_require((gGame.state == GS_MENU) && (gGame.quit == (state_ == GS_QUIT)),
                   "real Help Order Quit consumers preserve terminal input policy");
  exit_();
  _ending_require((g_SCENE_SCRIPT == NULL) && (g_SCENE_CEL == NULL),
                   "frontend exit expires program and borrowed CEL without another canvas");
  gGame.quit = 0;
}


#ifndef JAZZ_SMOKE_ENDING
static
void
_ending_check_extra(u32 scene_, const char *prefix_, u32 pages_, void (*present_)(void))
{
  u32 number;

  g_ENDING_SCENE = scene_;
  gGame.state = GS_ENDSCREEN;
  gGame.padPressed = 0;
  _ending_require(SceneEnter(prefix_) >= 0, "additional authored scene script loads");
  _ending_require(g_SCENE_PAGES == pages_, "all additional scene pages are present");
  _ending_finish_transition();
  for(number = 0; number < pages_; number++)
    {
      _ending_require(g_SCENE_PAGE == number, "additional scene follows authored page order");
      _ending_check_page(present_);
    }
  _ending_require(gGame.state == GS_MENU, "additional scene returns to the menu");
  SceneExit();
  _ending_require(g_SCENE_SCRIPT == NULL && g_SCENE_CEL == NULL,
                   "additional scene releases the streamed views");
}
#endif


void
ending_smoke_check(void (*present_)(void))
{
  u32 scene;
  u32 number;
#ifdef JAZZ_SMOKE_ENDING
  u32 first = (JAZZ_SMOKE_ENDING - 1U);
  u32 stop = JAZZ_SMOKE_ENDING;
#else
  u32 first = 0;
  u32 stop = EPISODE_COUNT;
#endif

  g_ENDING_PRESENT = present_;
  g_ENDING_RATE_VBL = CreateVBLIOReq();
  _ending_require(g_ENDING_RATE_VBL >= 0, "paced ending fixture owns a VBL request");
  g_ENDING_FAILED_RATE_PAGES = 0;

  for(scene = first; scene < stop; scene++)
    {
      g_ENDING_SCENE = scene;
      gGame.state = GS_ENDSCREEN;
      gGame.padPressed = 0;
      _ending_require(SceneEnter(kEpisodeTable[scene].end_prefix) >= 0,
                       "complete original ending script loads");
      _ending_require(g_SCENE_PAGES == ((scene == 5U) ? 5U : 4U),
                       "all original ending pages are present");
      _ending_finish_transition();
      for(number = 0; number < g_SCENE_PAGES; number++)
        {
          _ending_require(g_SCENE_PAGE == number, "ending page order matches the source script");
          _ending_check_page(present_);
        }

      _ending_require(gGame.state == GS_MENU, "last ending page returns to menu");
      EndScreenExit();
      _ending_require((g_SCENE_SCRIPT == NULL) && (g_SCENE_CEL == NULL),
                       "ending exit releases the timeline and expires borrowed views");
    }

#ifndef JAZZ_SMOKE_ENDING
  _ending_check_extra(EPISODE_COUNT, "Jazz/startup", 4U, present_);
  _ending_check_extra(EPISODE_COUNT + 1U, "Jazz/bonus", 1U, present_);
  _ending_check_extra(EPISODE_COUNT + 2U, "Jazz/endlevel", 1U, present_);
  _ending_check_fade();
  _ending_check_controls();
  _ending_check_frontend(InstructMenuEnter, InstructMenuUpdate, InstructMenuExit, GS_INSTRUCT, 11U);
  _ending_check_frontend(OrderMenuEnter, OrderMenuUpdate, OrderMenuExit, GS_ORDER, 4U);
  _ending_check_frontend(QuitMenuEnter, QuitMenuUpdate, QuitMenuExit, GS_QUIT, 1U);
  kprintf("SMOKE all ten endings/all pages/native frame timelines/ownership PASS\n");
#endif
  _ending_require(DeleteIOReq(g_ENDING_RATE_VBL) >= 0, "paced ending fixture releases VBL request");
  _ending_require(g_ENDING_FAILED_RATE_PAGES == 0U,
                   "animated scene meets every 30Hz guest-field deadline");
}
#else
void ending_smoke_check(void (*present_)(void));
#endif
