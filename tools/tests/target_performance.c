/* Production frame pump, native simulation, real assets, and VBL-based rates. */
#define main jazz_application_main
#include "../../src/main.c"
#undef main

#ifdef JAZZ_RATE_SHORELINE
#include "../../src/native_hw.h"

static Item g_RATE_SHORE_DRAW_BITMAP;
static s32 g_RATE_SHORE_DRAW_CAMERA_Y;

// LevelDraw consumes HW_FRAME and can also draw a retained packet.
static
NativeHwStatus
_rate_shore_draw(NativeHw                *hw_,
                 Item                     bitmap_,
                 const NativeTerrainBank *terrain_,
                 const u8                *grid_,
                 u32                      lw_,
                 u32                      lh_,
                 const u8                *sources_,
                 s32                      camera_x_,
                 s32                      camera_y_,
                 Err                     *graphics_error_)
{
  NativeHwStatus status = native_hw_draw(hw_,
                                         bitmap_,
                                         terrain_,
                                         grid_,
                                         lw_,
                                         lh_,
                                         sources_,
                                         camera_x_,
                                         camera_y_,
                                         graphics_error_);

  if(status == NativeHwStatus_OK)
    {
      g_RATE_SHORE_DRAW_BITMAP = bitmap_;
      g_RATE_SHORE_DRAW_CAMERA_Y = camera_y_;
    }

  return status;
}

#define native_hw_draw _rate_shore_draw
#endif
#include "../../src/level.c"
#ifdef JAZZ_RATE_SHORELINE
#undef native_hw_draw
#endif
#include "../../src/bonus.c"

#define RATE_FRAMES 180
#define RATE_WARMUP 30
#define RATE_MIN_FPS 30
#define RATE_BONUS_MAPS 30
#define RATE_FRONTEND_SCENES 14
#define RATE_NAVIGATION_PAGE 3
#define RATE_NAVIGATION_MAX_FIELDS 2

#if defined(JAZZ_RATE_BONUS_MAPS) && !defined(JAZZ_RATE_WORLDS)
#define RATE_BONUS_ONLY 1
#else
#define RATE_BONUS_ONLY 0
#endif

#if defined(JAZZ_RATE_WORLDS) || defined(JAZZ_RATE_SHORELINE) || defined(JAZZ_RATE_BONUS_MAPS)
#define RATE_FULL_ROSTER 0
#else
#define RATE_FULL_ROSTER 1
#endif

#ifdef JAZZ_RATE_SCREEN
// The runner sizes the static ledger to the exact number of requested cases.
// The legacy queue stamp is parity-adjusted; the graphics query counts fields.
#define RATE_BOUNDARY g_QUEUE_FIELD
#define RATE_RUN_FRONTEND 0
#define RATE_SCREEN_HZ 60
#if (RATE_FRAMES > 255) || (LEVEL_COUNT > 128) || (RATE_BONUS_MAPS > 128)
#error Rate score byte fields cannot represent this roster
#endif
#if defined(JAZZ_RATE_PROFILE) || defined(JAZZ_RATE_SHORELINE)
#error The rate screen measures gameplay without profiling probes
#endif

typedef struct RateScore
{
  u32 fields;
  u32 max_fields;
  u8  frames;
  u8  over_two;
  u8  scene;
  u8  bonus;
#if JAZZ_RATE_SCREEN == 1
  u32 legacy_fields;
#else
  u8  same_field;
#endif
  u32 timer_usec;
} RateScore;

static RateScore g_RATE_SCORES[JAZZ_RATE_SCREEN];
static int g_RATE_SCORE_COUNT;
static int g_RATE_INPUT;
#if JAZZ_RATE_SCREEN > 1
static RateScore *g_RATE_CURRENT;
static const char *g_RATE_STOP;
static void _rate_review_scores(void);
#endif
#else
#define RATE_BOUNDARY (GrafBase->gf_VBLNumber)
#define RATE_RUN_FRONTEND RATE_FULL_ROSTER
#endif

#ifdef JAZZ_RATE_PROFILE
#define RATE_PROFILE_TARGET_FIELDS 2U

typedef struct RateProfile
{
  int frames;
  u32 max_fields;
  int over_two_fields;
  u32 input_us;
  u32 advance_us;
  u32 draw_us;
  u32 present_us;
} RateProfile;

static Item g_RATE_PROFILE_IOREQ;
static IOInfo g_RATE_PROFILE_READ;
static TimeVal g_RATE_PROFILE_SAMPLE;
#endif

#ifdef JAZZ_RATE_SHORELINE
#define RATE_SHORE_WORLD 71
#define RATE_SHORE_CAMERA_X 1
#define RATE_SHORE_CAMERA_Y 1452
#define RATE_SHORE_PLAYER_X 164
#define RATE_SHORE_PLAYER_Y 1562
#define RATE_SHORE_TARGET_FIELDS 2

typedef struct RateShoreline
{
  u32 fields;
  u32 max_fields;
  int over_two_fields;
  int visible;
  int hardware;
} RateShoreline;
#endif

static u8 g_RATE_REACHABLE[LEVEL_COUNT];
static u8 g_RATE_EPISODE[LEVEL_COUNT];
static int g_RATE_FAILURES;

static void _rate_require(int condition, const char *phase)
{
    if(condition)
        return;
#if defined(JAZZ_RATE_SCREEN) && (JAZZ_RATE_SCREEN > 1)
    // Hardware has no visible kprintf. Preserve completed cases on an
    // invariant failure, but never recurse on a review/display failure.
    if(g_RATE_CURRENT && !g_RATE_STOP)
        {
            g_RATE_STOP = phase;
            ++g_RATE_FAILURES;
            kprintf("JAZZ RATE FAIL: %s\n", phase);
            _rate_review_scores();
        }
#endif
    for(;;)
        {
            kprintf("JAZZ RATE FAIL: %s\n", phase);
            WaitVBL(sVblIOReq, 60);
        }
}


static void _rate_reachable(int level, int episode)
{
    if(level < 0)
        return;
    _rate_require(level < LEVEL_COUNT, "campaign route range");
    if(g_RATE_REACHABLE[level])
        return;
    g_RATE_REACHABLE[level] = 1;
    g_RATE_EPISODE[level] = (u8)episode;
    _rate_reachable(kLevelTable[level].next_index, episode);
    _rate_reachable(kLevelTable[level].secret_index, episode);
}
#ifdef JAZZ_RATE_PROFILE

static
void
_rate_init_profile_clock(void)
{
  // PAL traces found malformed SampleSystemTimeTV values. Use the validated
  // quick timer-device path with its own request and destination instead.
  g_RATE_PROFILE_IOREQ = CreateTimerIOReq();
  _rate_require(g_RATE_PROFILE_IOREQ >= 0, "profile timer request init");
  g_RATE_PROFILE_READ = g_CLOCK_READ;
  g_RATE_PROFILE_READ.ioi_Recv.iob_Buffer = &g_RATE_PROFILE_SAMPLE;
}


static
u32
_rate_profile_now(void)
{
  // DoIO also returns the completed request's error on the target kernel.
  _rate_require(DoIO(g_RATE_PROFILE_IOREQ, &g_RATE_PROFILE_READ) >= 0,
                "profile timer read");
  return (((u32)g_RATE_PROFILE_SAMPLE.tv_sec * 1000000U) +
          (u32)g_RATE_PROFILE_SAMPLE.tv_usec);
}


static
void
_rate_record_profile_interval(RateProfile *profile_, u32 fields_)
{
  ++profile_->frames;
  if(fields_ > profile_->max_fields)
    profile_->max_fields = fields_;
  if(fields_ > RATE_PROFILE_TARGET_FIELDS)
    ++profile_->over_two_fields;
}


static
void
_rate_report_profile(const RateProfile *profile_)
{
  char phases[128];

  kprintf("JAZZ RATE profile frames=%d max-fields=%lu over-two-fields=%d\n",
          profile_->frames,
          (unsigned long)profile_->max_fields,
          profile_->over_two_fields);
  // The debug kprintf path cannot reliably transport a fourth value.
  sprintf(phases, "JAZZ RATE profile-pit input-us=%lu advance-us=%lu draw-us=%lu present-us=%lu\n",
          (unsigned long)profile_->input_us, (unsigned long)profile_->advance_us,
          (unsigned long)profile_->draw_us, (unsigned long)profile_->present_us);
  kprintf("%s", phases);
}
#endif


static
int
#ifdef JAZZ_RATE_PROFILE
_rate_frame(RateProfile *profile_,
            int          frame_,
            int          bonus_,
            int          firing_)
#else
_rate_step(int frame_, int bonus_, int firing_)
#endif
{
  u32 buttons;
#ifdef JAZZ_RATE_SCREEN
  int queued;
#endif
#ifdef JAZZ_RATE_PROFILE
  u32 input_start = 0;
  u32 advance_start = 0;
  u32 draw_start = 0;
  u32 present_start = 0;

  if(profile_ != NULL)
    input_start = _rate_profile_now();
#endif

  PollPad();
#ifdef JAZZ_RATE_SCREEN
  // Alternate direction every 30 simulation inputs, not 30 queues.
  frame_ = g_RATE_INPUT++;
#endif
  if(bonus_)
    {
      buttons = (ControlUp | ControlRight | ControlB);
    }
  else
    {
      buttons = (((frame_ / 30) & 1) ? ControlLeft : ControlRight);
      if(firing_ && ((frame_ & 7) < 4))
        buttons |= ControlC;
    }

  gGame.padButtons = buttons;
  gGame.padPressed = 0;
#ifdef JAZZ_RATE_PROFILE
  if(profile_ != NULL)
    advance_start = _rate_profile_now();
#endif
  _sample_sim_time();
  _advance_game();
  if(bonus_ && (gGame.state != GS_BONUS))
    {
      _rate_require((gGame.state == GS_MENU) && !BonusIsDemo() && (sOver != 0) &&
                    (g_BONUS_NATIVE_STATE.finish_counter > 60),
                    "natural bonus exit");
      return 0; // Never count a menu frame as a Bonus presentation.
    }

#ifdef JAZZ_RATE_SCREEN
  _rate_require(gGame.state == (bonus_ ? GS_BONUS : GS_LEVEL), "gameplay step retained");
  queued = _pump_scene(gGame.state);
  _rate_require(queued >= 0, "paced presentation");
  return (queued ? 1 : -1);
#else
#ifdef JAZZ_RATE_PROFILE
  if(profile_ != NULL)
    draw_start = _rate_profile_now();
#endif
  _present_scene();
#ifdef JAZZ_RATE_PROFILE
  if(profile_ != NULL)
    present_start = _rate_profile_now();
#endif
  _rate_require(_present_frame() >= 0, "frame presentation");
#ifdef JAZZ_RATE_PROFILE
  if(profile_ != NULL)
    {
      u32 present_end = _rate_profile_now();

      profile_->input_us += (advance_start - input_start);
      profile_->advance_us += (draw_start - advance_start);
      profile_->draw_us += (present_start - draw_start);
      profile_->present_us += (present_end - present_start);
    }
#endif

  return 1;
#endif
}


#ifndef JAZZ_RATE_PROFILE
static
int
_rate_frame(int frame_, int bonus_, int firing_)
{
  int result;

  // A deferred projection does not earn a measured queue.
  do
    result = _rate_step(frame_, bonus_, firing_);
  while(result < 0);
  return result;
}
#endif


static
void
_rate_warmup(int bonus_, int firing_)
{
  int i;

#ifdef JAZZ_RATE_SCREEN
  g_RATE_INPUT = 0;
#endif
  _reset_sim_clock();
  for(i = 0; i < RATE_WARMUP; ++i)
    {
#ifdef JAZZ_RATE_PROFILE
      int presented = _rate_frame(NULL, i, bonus_, firing_);
#else
      int presented = _rate_frame(i, bonus_, firing_);
#endif
      _rate_require(presented, "scene retained through warmup");
    }
}

static void _rate_enter_bonus(int scene)
{
    gGame.state = GS_BONUS;
    LevelQueueAdvance(LEVEL_NO_BONUS);
    _rate_require(BonusEnter(scene) >= 0, "bonus entry");
    g_RESIDENT_GAME = GS_BONUS;
}


static
void
_rate_enter_level(int scene_)
{
  gGame.state = GS_LEVEL;
  MenuRestoreSelection(g_RATE_EPISODE[scene_], MenuChosenDifficulty());
  player_begin_run();
  LevelResetRunScore();
  _rate_require(LevelEnter(scene_) >= 0, "level entry");
  g_RESIDENT_GAME = GS_LEVEL;
  player_set_invincible(60000);
}


static
void
_rate_report_gameplay(int scene_, int bonus_, u32 fields_)
{
  u32 hz = (u32)GrafBase->gf_VBLFreq;
  u32 milli_fps = (((RATE_FRAMES * hz) * 1000U) / fields_);

  kprintf("JAZZ RATE case=%d bonus=%d frames=%d\n", scene_, bonus_, RATE_FRAMES);
  kprintf("JAZZ RATE fields=%lu hz=%lu milli-fps=%lu\n",
          (unsigned long)fields_,
          (unsigned long)hz,
          (unsigned long)milli_fps);
  if((fields_ * RATE_MIN_FPS) > (RATE_FRAMES * hz))
    ++g_RATE_FAILURES;
}


#ifdef JAZZ_RATE_SCREEN
static
void
_rate_score_interval(RateScore *score_, u32 interval_)
{
  _rate_require(interval_ <= (0xffffffffU - score_->fields), "field count overflow");
#if JAZZ_RATE_SCREEN > 1
  // A field interrupt can separate the queue stamp from QueryGraphics.
  // Keep the raw delta and fail the case, not the remaining roster.
  if(!interval_)
    ++score_->same_field;
#else
  _rate_require(interval_ != 0U, "invalid presentation interval");
#endif
  score_->fields += interval_;
  if(interval_ > score_->max_fields)
    score_->max_fields = interval_;
  if(interval_ > RATE_NAVIGATION_MAX_FIELDS)
    ++score_->over_two;
  ++score_->frames;
}


static
u32
_rate_timer_usec(void)
{
  IOInfo read = g_CLOCK_READ;
  TimeVal sample =
    {
      -1,
      -1
    };
  Err error;

  // Reuse the synchronous timer request without advancing the simulation clock.
  read.ioi_Recv.iob_Buffer = &sample;
  error = DoIO(g_CLOCK_IOREQ, &read);
  _rate_require(error >= 0, "score timer read");
  _rate_require((sample.tv_sec >= 0) && (sample.tv_usec >= 0) &&
                ((u32)sample.tv_usec < SIM_CLOCK_USEC_PER_SECOND), "invalid score timer sample");
  return (((u32)sample.tv_sec * SIM_CLOCK_USEC_PER_SECOND) + (u32)sample.tv_usec);
}


#if JAZZ_RATE_SCREEN == 1
static
void
_rate_report_clocks(const RateScore *score_)
{
  if(score_->bonus)
    kprintf("RATE CLOCK true-fields=%lu legacy-fields=%lu\n",
            (unsigned long)score_->fields, (unsigned long)score_->legacy_fields);
  else
    kprintf("RATE CLOCK true-fields=%lu legacy-fields=%lu timer-us=%lu\n",
            (unsigned long)score_->fields, (unsigned long)score_->legacy_fields,
            (unsigned long)score_->timer_usec);
}
#endif


static
void
_rate_score_line(Item bitmap_, int y_, const char *text_)
{
  GrafCon pen;

  memset(&pen, 0, sizeof(pen));
  pen.gc_PenX = 20;
  pen.gc_PenY = y_;
  pen.gc_FGPen = 0x7fff;
  _rate_require(DrawText8(&pen, bitmap_, (const u8 *)text_) >= 0, "score text");
}


#if JAZZ_RATE_SCREEN > 1
#define RATE_PAGE_ROWS 4
#define RATE_PAGE_FIELDS RATE_SCREEN_HZ
#define RATE_PAGE_COUNT (g_RATE_SCORE_COUNT ? ((g_RATE_SCORE_COUNT + RATE_PAGE_ROWS - 1) / RATE_PAGE_ROWS) : 1)

// An 8-pixel ROM digit can smear beyond recognition on S-Video. Encode a
// second, machine-readable copy on the idle review screen only, in LRFORM.
static
void
_rate_cell(u16 *pixels_, int x_, int y_)
{
  int row;
  int col;

  for(row = y_; row < (y_ + 6); ++row)
    {
      u16 *pixel = (pixels_ + ((row & ~1) * GAME_SCREEN_W) + (row & 1) + (2 * x_));

      for(col = 0; col < 8; ++col)
        pixel[2 * col] = 0x7fff;
    }
}


static
void
_rate_record(u16 *pixels_, int y_, const RateScore *score_)
{
  u32 words[4];
  u32 crc = 0;
  int i;
  int bit;

  words[0] = score_->fields;
  words[1] = score_->max_fields;
  words[2] = score_->timer_usec;
  words[3] = (((u32)score_->over_two << 24) | ((u32)score_->same_field << 16) |
              ((u32)score_->scene << 8) | (score_->bonus ? 0x8000U : 0U));
  // CRC-8/ATM over the 15 big-endian payload bytes.
  for(i = 0; i < 15; ++i)
    {
      crc ^= ((words[i / 4] >> (24 - ((i & 3) * 8))) & 255U);
      for(bit = 0; bit < 8; ++bit)
        crc = (((crc << 1) ^ ((crc & 128U) ? 7U : 0U)) & 255U);
    }
  words[3] |= crc;
  for(i = 0; i < 4; ++i)
    {
      _rate_cell(pixels_, 16, y_);
      for(bit = 0; bit < 32; ++bit)
        if((words[i] & (0x80000000U >> bit)) != 0U)
          _rate_cell(pixels_, (32 + (8 * bit)), y_);
      _rate_cell(pixels_, 296, y_);
      y_ += 7;
    }
}
#else
#define RATE_PAGE_COUNT g_RATE_SCORE_COUNT
#endif

static
void
_rate_score_page(int page_)
{
#if JAZZ_RATE_SCREEN > 1
  int first = (page_ * RATE_PAGE_ROWS);
  int i;
  u16 *pixels;
#else
  const RateScore *score = &g_RATE_SCORES[page_];
#endif
  ScreenContext *sc = &gGame.sc;
  Item bitmap = sc->sc_BitmapItems[sc->sc_curScreen];
  u32 hz = (u32)GrafBase->gf_VBLFreq;
#if JAZZ_RATE_SCREEN == 1
  u32 fps100 = (((score->frames * hz) * 100U) / score->fields);
#endif
  char line[64];

  _rate_require(ResetScreenColors(sc->sc_Screens[sc->sc_curScreen]) >= 0, "score colors");
  memset(sc->sc_Bitmaps[sc->sc_curScreen]->bm_Buffer, 0, ((GAME_SCREEN_W * GAME_SCREEN_H) * 2));
#if JAZZ_RATE_SCREEN > 1
  sprintf(line, "RATE %s  PAGE %d/%d", (g_RATE_STOP ? "STOP" : (g_RATE_FAILURES ? "FAIL" : "PASS")),
          (page_ + 1), RATE_PAGE_COUNT);
  _rate_score_line(bitmap, 2, line);
  if(g_RATE_STOP)
    {
      const RateScore *last = g_RATE_CURRENT;

      sprintf(line, "STOP %c%u AFTER %u QUEUES", (last->bonus ? 'B' : 'W'),
              (unsigned)last->scene, (unsigned)last->frames);
      _rate_score_line(bitmap, 11, line);
      _rate_score_line(bitmap, 20, g_RATE_STOP);
    }
  else
    {
      sprintf(line, "%d @ %luHZ  FIELDS MAX LATE ZERO US", RATE_FRAMES, (unsigned long)hz);
      _rate_score_line(bitmap, 15, line);
    }
  pixels = (u16 *)sc->sc_Bitmaps[sc->sc_curScreen]->bm_Buffer;
  for(i = 0; i < 18; ++i)
    _rate_cell(pixels, (16 + (16 * i)), 28);
  for(i = first; (i < g_RATE_SCORE_COUNT) && (i < (first + RATE_PAGE_ROWS)); ++i)
    {
      const RateScore *score = &g_RATE_SCORES[i];

      sprintf(line, "%c%-3u %7lu %3lu %4u %4u", (score->bonus ? 'B' : 'W'), (unsigned)score->scene,
              (unsigned long)score->fields, (unsigned long)score->max_fields,
              (unsigned)score->over_two, (unsigned)score->same_field);
      if(!score->bonus)
        sprintf(line + strlen(line), " %8lu", (unsigned long)score->timer_usec);
      _rate_score_line(bitmap, (37 + ((i - first) * 40)), line);
      _rate_record(pixels, (50 + ((i - first) * 40)), score);
    }
#else
  sprintf(line, "RATE %s   CASE %d/%d", (g_RATE_FAILURES ? "FAIL" : "PASS"),
          (page_ + 1), g_RATE_SCORE_COUNT);
  _rate_score_line(bitmap, 12, line);
  sprintf(line, "%s %d: %s", (score->bonus ? "BONUS" : "WORLD"), (int)score->scene,
          ((score->over_two || (score->fields != (2U * score->frames))) ? "FAIL" : "PASS"));
  _rate_score_line(bitmap, 38, line);
  sprintf(line, "RENDERS %d", (int)score->frames);
  _rate_score_line(bitmap, 62, line);
  sprintf(line, "TRUE FIELDS %lu   HZ %lu", (unsigned long)score->fields, (unsigned long)hz);
  _rate_score_line(bitmap, 82, line);
  sprintf(line, "FPS %lu.%02lu", (unsigned long)(fps100 / 100U), (unsigned long)(fps100 % 100U));
  _rate_score_line(bitmap, 102, line);
  sprintf(line, "MAX INTERVAL %lu FIELDS", (unsigned long)score->max_fields);
  _rate_score_line(bitmap, 122, line);
  sprintf(line, "INTERVALS OVER 2: %d", (int)score->over_two);
  _rate_score_line(bitmap, 142, line);
  sprintf(line, "LEGACY FIELDS %lu", (unsigned long)score->legacy_fields);
  _rate_score_line(bitmap, 158, line);
  if(!score->bonus)
    {
      sprintf(line, "TIMER %lu US", (unsigned long)score->timer_usec);
      _rate_score_line(bitmap, 174, line);
    }

  _rate_score_line(bitmap, 190, "LEFT / RIGHT: REVIEW");
#endif
  _rate_require(_present_frame() >= 0, "score presentation");
}


static
void
_rate_review_scores(void)
{
  int page = 0;
  u32 previous = GamePadRawButtons();
#if JAZZ_RATE_SCREEN > 1
  int remaining = RATE_PAGE_FIELDS;
#endif

  _rate_score_page(page);
  // Terminal review: never re-enter the measured pump or redraw a stationary page.
  for(;;)
    {
      u32 buttons;
      u32 pressed;

      _rate_require(WaitVBL(sVblIOReq, 1) >= 0, "score review VBL");
      PollPad();
      buttons = GamePadRawButtons();
      pressed = ((buttons & (~previous)) & (ControlLeft | ControlRight));
      previous = buttons;
#if JAZZ_RATE_SCREEN > 1
      // A disconnected controller must not strand a finished sweep on page one.
      // The first navigation press takes over and holds the selected page.
      if((pressed == ControlLeft) || (pressed == ControlRight))
        remaining = 0;
      else if((RATE_PAGE_COUNT > 1) && (remaining > 0) && (--remaining == 0))
        {
          remaining = RATE_PAGE_FIELDS;
          pressed = ControlRight;
        }
#endif
      if(pressed == ControlRight)
        page = ((page == (RATE_PAGE_COUNT - 1)) ? 0 : (page + 1));
      else if(pressed == ControlLeft)
        page = ((page == 0) ? (RATE_PAGE_COUNT - 1) : (page - 1));
      else
        continue;
      _rate_score_page(page);
    }
}
#endif


static void _rate_scene(int scene, int bonus)
{
    u32 first;
    u32 fields = 0;
    u32 before;
    int frame;
    int visit_start = 0;
    int firing = (!bonus && (scene == 19));
#ifdef JAZZ_RATE_PROFILE
    RateProfile profile;
    u32 previous;
#endif
#ifdef JAZZ_RATE_SCREEN
    RateScore *score;
#if JAZZ_RATE_SCREEN == 1
    u32 legacy_first;
#endif
    u32 timer_first = 0;

    _rate_require(g_RATE_SCORE_COUNT < JAZZ_RATE_SCREEN, "score ledger capacity");
    score = &g_RATE_SCORES[g_RATE_SCORE_COUNT];
#if JAZZ_RATE_SCREEN > 1
    score->scene = (u8)scene;
    score->bonus = (u8)bonus;
    g_RATE_CURRENT = score;
#endif
#endif

    if(bonus)
        _rate_enter_bonus(scene);
    else
        {
            _rate_enter_level(scene);
            /* Preserve the dense offscreen-actor workload from the CPU profile. */
            if(scene == 19)
                player_relocate(3552, 1984);
        }
    _rate_warmup(bonus, firing);
#ifdef JAZZ_RATE_PROFILE
    memset(&profile, 0, sizeof(profile));
#endif

    // The measured span starts at the last successful warmup queue.
    first = RATE_BOUNDARY;
#if defined(JAZZ_RATE_SCREEN) && (JAZZ_RATE_SCREEN == 1)
    legacy_first = g_PRESENT_FIELD;
#endif
#ifdef JAZZ_RATE_SCREEN
    if(!bonus)
      timer_first = _rate_timer_usec();
#endif
#ifdef JAZZ_RATE_PROFILE
    previous = first;
#endif
    for(frame = 0; frame < RATE_FRAMES;)
        {
            before = RATE_BOUNDARY;
#ifdef JAZZ_RATE_PROFILE
            // Close the preceding successful frame at the same boundary
            // used to seal a visit. The exit attempt has no interval.
            if(frame > visit_start)
                {
                    _rate_record_profile_interval(&profile, (before - previous));
                    previous = before;
                }

            if(!_rate_frame(&profile, (frame + RATE_WARMUP), bonus, firing))
#else
            if(!_rate_frame(frame + RATE_WARMUP, bonus, firing))
#endif
                {
                    /* A timed or actor-triggered map can legally finish before
                     * 180 presentations. Seal its real interval and start a new
                     * visit; never extend its timer or count loading/warmup. */
                    _rate_require(frame > visit_start, "bonus visit made progress");
                    fields += before - first;
#if defined(JAZZ_RATE_SCREEN) && (JAZZ_RATE_SCREEN == 1)
                    score->legacy_fields += (g_PRESENT_FIELD - legacy_first);
#endif
                    kprintf("JAZZ RATE bonus-visit=%d frames=%d fields=%lu\n",
                            scene, frame - visit_start, (unsigned long)(before - first));
                    kprintf("rate bonus exit: result=%u gems=%u time=%d\n",
                            (unsigned int)g_BONUS_NATIVE_STATE.result,
                            (unsigned int)g_BONUS_NATIVE_STATE.gems,
                            (int)g_BONUS_NATIVE_STATE.time_seconds);
                    BonusExit();
                    g_RESIDENT_GAME = -1;
                    _rate_enter_bonus(scene);
                    _rate_warmup(1, 0);
                    visit_start = frame;
                    first = RATE_BOUNDARY;
#if defined(JAZZ_RATE_SCREEN) && (JAZZ_RATE_SCREEN == 1)
                    legacy_first = g_PRESENT_FIELD;
#endif
#ifdef JAZZ_RATE_PROFILE
                    previous = first;
#endif
                    continue;
                }
            _rate_require(gGame.state == (bonus ? GS_BONUS : GS_LEVEL),
                          "measurement scene retained");
            if(!bonus)
                _rate_require(sLevelIndex == scene, "measurement level retained");
#ifdef JAZZ_RATE_SCREEN
            if(bonus)
                _rate_require(sMap == scene, "measurement bonus map retained");
            _rate_score_interval(score, (RATE_BOUNDARY - before));
#endif
            ++frame;
        }
    before = RATE_BOUNDARY;
#if defined(JAZZ_RATE_SCREEN) && (JAZZ_RATE_SCREEN == 1)
    score->legacy_fields += (g_PRESENT_FIELD - legacy_first);
#endif
#ifdef JAZZ_RATE_SCREEN
    if(!bonus)
      {
        score->timer_usec = (_rate_timer_usec() - timer_first);
        _rate_require(score->timer_usec != 0U, "zero score timer interval");
      }
#endif
#ifdef JAZZ_RATE_PROFILE
    _rate_record_profile_interval(&profile, (before - previous));
#endif
    before = (before - first);
    fields += before;
    if(bonus)
        kprintf("JAZZ RATE bonus-final=%d frames=%d fields=%lu\n",
                scene, frame - visit_start, (unsigned long)before);
#ifdef JAZZ_PROFILE
    native_nibble_reuse_dump();
#endif
    _rate_report_gameplay(scene, bonus, fields);
#ifdef JAZZ_RATE_SCREEN
    _rate_require((score->frames == RATE_FRAMES) && (score->fields == fields),
                  "score intervals disagree with visits");
#if JAZZ_RATE_SCREEN == 1
    score->scene = (u8)(bonus ? sMap : sLevelIndex);
    score->bonus = (u8)bonus;
    _rate_report_clocks(score);
#else
    g_RATE_CURRENT = NULL;
    if(score->same_field)
        {
            ++g_RATE_FAILURES;
            kprintf("JAZZ RATE invalid same-field=%d\n", (int)score->same_field);
        }
#endif
    ++g_RATE_SCORE_COUNT;
    if(score->over_two || (score->fields != (2U * score->frames)))
        ++g_RATE_FAILURES;
    kprintf("JAZZ RATE screen frames=%d max-fields=%lu over-two-fields=%d\n",
            (int)score->frames, (unsigned long)score->max_fields, (int)score->over_two);
#endif
#ifdef JAZZ_RATE_PROFILE
    _rate_report_profile(&profile);
#endif
    if(bonus)
        BonusExit();
    else
        LevelExit();
    g_RESIDENT_GAME = -1;
}


#ifdef JAZZ_RATE_SHORELINE
static
void
_rate_record_shoreline(RateShoreline *sample_, u32 fields_, Item bitmap_)
{
  int hardware = (g_RATE_SHORE_DRAW_BITMAP == bitmap_);
  s32 camera_y = (hardware ? g_RATE_SHORE_DRAW_CAMERA_Y : sCamY);
  s32 wet_row = ((FIXTOI(gLevel.waterY) - camera_y) + 1);

  // Both sides of the boundary must appear in the game view.
  if(gLevel.hasWater && (wet_row > 0) && (wet_row < GAME_VIEW_H))
    ++sample_->visible;
  if(hardware)
    ++sample_->hardware;
  if(fields_ > sample_->max_fields)
    sample_->max_fields = fields_;
  if(fields_ > RATE_SHORE_TARGET_FIELDS)
    ++sample_->over_two_fields;
}


static
void
_rate_measure_shoreline(RateShoreline *sample_)
{
  u32 first = GrafBase->gf_VBLNumber;
  u32 previous = first;
  int frame;

  for(frame = 0; frame < RATE_FRAMES; ++frame)
    {
      Item bitmap = gGame.sc.sc_BitmapItems[gGame.sc.sc_curScreen];
      u32 after;

      g_RATE_SHORE_DRAW_BITMAP = 0;
      _rate_frame((frame + RATE_WARMUP), 0, 0);
      after = GrafBase->gf_VBLNumber;
      _rate_require((gGame.state == GS_LEVEL) && (sLevelIndex == RATE_SHORE_WORLD),
                    "shoreline level retained");
      _rate_record_shoreline(sample_, (after - previous), bitmap);
      previous = after;
    }

  sample_->fields = (previous - first);
}


static
void
_rate_setup_shoreline(void)
{
  _rate_enter_level(RATE_SHORE_WORLD);
  _rate_require((sLevelIndex == RATE_SHORE_WORLD) && gLevel.hasWater && g_NATIVE_HW_READY,
                "authored WORLD71 renderer ready");
  _level_rebase_camera(RATE_SHORE_CAMERA_X, RATE_SHORE_CAMERA_Y);
  player_relocate(RATE_SHORE_PLAYER_X, RATE_SHORE_PLAYER_Y);
  _level_seed_native_terrain(0);
  _rate_require((sCamX == RATE_SHORE_CAMERA_X) && (sCamY == RATE_SHORE_CAMERA_Y) &&
                (FIXTOI(sPlayer.x) == RATE_SHORE_PLAYER_X) &&
                (FIXTOI(sPlayer.y) == RATE_SHORE_PLAYER_Y),
                "authored WORLD71 start pose");
  kprintf("JAZZ RATE shoreline=%d camera=%d,%d\n",
          RATE_SHORE_WORLD, RATE_SHORE_CAMERA_X, RATE_SHORE_CAMERA_Y);
  kprintf("JAZZ RATE shoreline player=%d,%d warmup=%d\n",
          RATE_SHORE_PLAYER_X, RATE_SHORE_PLAYER_Y, RATE_WARMUP);
}


static
void
_rate_shoreline_scene(void)
{
  RateShoreline sample;

  memset(&sample, 0, sizeof(sample));
  _rate_setup_shoreline();
  _rate_warmup(0, 0);
  _rate_measure_shoreline(&sample);
  _rate_report_gameplay(RATE_SHORE_WORLD, 0, sample.fields);
  kprintf("JAZZ RATE shoreline visible=%d hardware=%d\n", sample.visible, sample.hardware);
  kprintf("JAZZ RATE shoreline max-fields=%lu over-two-fields=%d\n",
          (unsigned long)sample.max_fields, sample.over_two_fields);
  if((sample.visible != RATE_FRAMES) || (sample.hardware != RATE_FRAMES))
    ++g_RATE_FAILURES;
  if(sample.over_two_fields != 0)
    ++g_RATE_FAILURES;
  LevelExit();
}
#endif


static
int
_rate_frontend_frame(GameState state_, u32 buttons_)
{
  PollPad();
  gGame.padButtons = buttons_;
  gGame.padPressed = buttons_;
  _sample_sim_time();
  _advance_game();
  if(gGame.state != state_)
    return 0;
  _present_scene();
  if(gGame.state != state_)
    return 0;
  _rate_require(_present_frame() >= 0, "frontend presentation");
  return 1;
}


static
void
_rate_setup_page(int page_)
{
  int moves = ((page_ == 1) ? 3 : 1);
  u32 buttons = ((page_ == 1) ? ControlDown : ControlUp);
  int move;

  // Main setup starts at volume0; keys select3, then pad selects2.
  for(move = 0; move < moves; move++)
    {
      _rate_require(_rate_frontend_frame(GS_SETUP, buttons), "setup navigation");
      _rate_require(_rate_frontend_frame(GS_SETUP, 0), "setup release");
    }
  _rate_require(_rate_frontend_frame(GS_SETUP, ControlA), "setup page confirmation");
  _rate_require(_rate_frontend_frame(GS_SETUP, 0), "setup confirm release");
}


static
void
_rate_frontend_report(GameState state_, int page_, u32 frames_, u32 fields_)
{
  u32 hz = (u32)GrafBase->gf_VBLFreq;
  u32 milli_fps;

  _rate_require((frames_ != 0) && (fields_ != 0), "frontend rendered sample");
  milli_fps = ((frames_ * hz * 1000U) / fields_);
  kprintf("JAZZ RATE ui=%d page=%d frames=%lu\n",
          state_, page_, (unsigned long)frames_);
  kprintf("JAZZ RATE fields=%lu hz=%lu milli-fps=%lu\n",
          (unsigned long)fields_, (unsigned long)hz, (unsigned long)milli_fps);
  if((fields_ * RATE_MIN_FPS) > (frames_ * hz))
    ++g_RATE_FAILURES;
}


static
void
_rate_frontend_scene(GameState state_, int page_)
{
  u32 first;
  u32 frames = 0;
  u32 window_first;
  u32 window_frames = 0;
  int window = 1;
  int limit = ((state_ == GS_PLANET) ? (RATE_FRAMES * 4) : RATE_FRAMES);
  int frame;

  gGame.state = state_;
  _sample_sim_time();
  if(state_ == GS_PLANET)
    PlanetSetWorld(0);
  _rate_require(StateEnter() >= 0, "frontend scene entry");
  _reset_sim_clock();
  if((state_ == GS_SETUP) && (page_ != 0))
    _rate_setup_page(page_);
  if(state_ != GS_PLANET)
    {
      for(frame = 0; frame < RATE_WARMUP; frame++)
        _rate_require(_rate_frontend_frame(state_, 0), "frontend warmup retained");
    }
  first = GrafBase->gf_VBLNumber;
  window_first = first;
  for(frame = 0; frame < limit; frame++)
    {
      if(!_rate_frontend_frame(state_, 0))
        {
          _rate_require(state_ == GS_PLANET, "stationary frontend retained");
          break;
        }
      frames++;
      if(state_ == GS_PLANET)
        {
          window_frames++;
          if(window_frames == RATE_FRAMES)
            {
              _rate_frontend_report(state_, window++, window_frames,
                                    (GrafBase->gf_VBLNumber - window_first));
              window_first = GrafBase->gf_VBLNumber;
              window_frames = 0;
            }
        }
    }
  if(state_ == GS_PLANET)
    {
      _rate_require(gGame.state == GS_LEVEL, "planet natural completion");
      if(window_frames != 0)
        _rate_frontend_report(state_, window, window_frames,
                              (GrafBase->gf_VBLNumber - window_first));
    }
  _rate_frontend_report(state_, page_, frames, (GrafBase->gf_VBLNumber - first));
  StateExitFor(state_);
}


static
void
_rate_frontend_navigation(GameState state_)
{
  u32 first;
  u32 frame_first;
  u32 frame_fields;
  u32 worst_fields = 0;
  u32 buttons;
  int frame;
  int worst_frame = 0;

  gGame.state = state_;
  _sample_sim_time();
  _rate_require(StateEnter() >= 0, "navigation scene entry");
  _reset_sim_clock();
  for(frame = 0; frame < RATE_WARMUP; frame++)
    _rate_require(_rate_frontend_frame(state_, 0), "navigation warmup retained");

  // Forty-five press/release pairs each way wrap all 6, 4, and 11 choices repeatedly.
  first = GrafBase->gf_VBLNumber;
  for(frame = 0; frame < RATE_FRAMES; frame++)
    {
      buttons = ((frame < (RATE_FRAMES / 2)) ? ControlDown : ControlUp);
      if((frame & 1) != 0)
        buttons = 0;
      frame_first = GrafBase->gf_VBLNumber;
      _rate_require(_rate_frontend_frame(state_, buttons), "navigation scene retained");
      frame_fields = (GrafBase->gf_VBLNumber - frame_first);
      if(frame_fields > worst_fields)
        {
          worst_fields = frame_fields;
          worst_frame = frame;
        }
    }

  _rate_frontend_report(state_,
                        RATE_NAVIGATION_PAGE,
                        RATE_FRAMES,
                        (GrafBase->gf_VBLNumber - first));
  kprintf("JAZZ RATE ui=%d page=%d worst-frame=%d\n",
          state_, RATE_NAVIGATION_PAGE, worst_frame);
  kprintf("JAZZ RATE navigation worst-fields=%lu\n", (unsigned long)worst_fields);
  // Average 30 FPS can hide a single demand load. Resident highlight changes must
  // also finish within two video fields (about 33 ms NTSC or 40 ms PAL).
  if(worst_fields > RATE_NAVIGATION_MAX_FIELDS)
    ++g_RATE_FAILURES;
  StateExitFor(state_);
}


static
int
_rate_select_world(int scene_)
{
#ifdef JAZZ_RATE_SHORELINE
  return ((scene_ == RATE_SHORE_WORLD) && g_RATE_REACHABLE[scene_]);
#elif defined(JAZZ_RATE_WORLDS)
  static const int WORLDS[] =
    {
      JAZZ_RATE_WORLDS
    };
  size_t i;

  for(i = 0; i < (sizeof(WORLDS) / sizeof(WORLDS[0])); ++i)
    {
      if(WORLDS[i] == scene_)
        return g_RATE_REACHABLE[scene_];
    }

  return 0;
#else
  return g_RATE_REACHABLE[scene_];
#endif
}


static
int
_rate_run_worlds(void)
{
  int scene;
  int levels = 0;

  for(scene = 0; scene < EPISODE_COUNT; ++scene)
    _rate_reachable(kEpisodeTable[scene].start, scene);
#ifdef JAZZ_RATE_SHORELINE
  _rate_require(g_RATE_REACHABLE[RATE_SHORE_WORLD], "WORLD71 campaign route");
#endif
  for(scene = 0; scene < LEVEL_COUNT; ++scene)
    {
      if(!_rate_select_world(scene))
        continue;
#ifdef JAZZ_RATE_SHORELINE
      _rate_shoreline_scene();
#else
      _rate_scene(scene, 0);
#endif
      ++levels;
    }

  return levels;
}


static
int
_rate_run_bonus_maps(void)
{
#ifdef JAZZ_RATE_BONUS_MAPS
  static const int MAPS[] =
    {
      JAZZ_RATE_BONUS_MAPS
    };
  const size_t count = (sizeof(MAPS) / sizeof(MAPS[0]));
#else
  const size_t count = (RATE_FULL_ROSTER ? RATE_BONUS_MAPS : 0);
#endif
  size_t i;

  for(i = 0; i < count; ++i)
    {
#ifdef JAZZ_RATE_BONUS_MAPS
      _rate_scene(MAPS[i], 1);
#else
      _rate_scene((int)i, 1);
#endif
    }

  return (int)i;
}


int main(void)
{
    int scene;
    int levels;
    int bonus_maps;
    const int frontend_scenes = (RATE_RUN_FRONTEND ? RATE_FRONTEND_SCENES : 0);
    static const GameState FRONTEND[] =
      {
        GS_MENU, GS_DIFFICULTY, GS_EPISODE, GS_SETUP, GS_LOAD,
        GS_HISCORES, GS_INSTRUCT, GS_ORDER, GS_PLANET
      };

    memset(&gGame, 0, sizeof(gGame));
    _rate_require(InitControlPad(1) >= 0, "controller init");
    _rate_require(_create_game_display() >= 0, "display init");
    gGame.sc.sc_curScreen = 1;
    sVblIOReq = CreateVBLIOReq();
    _rate_require(sVblIOReq >= 0, "VBL request init");
#ifdef JAZZ_RATE_SCREEN
    _rate_require(GrafBase->gf_VBLFreq == RATE_SCREEN_HZ, "score screen requires NTSC");
#endif
    _init_sim_time();
#ifdef JAZZ_RATE_PROFILE
    _rate_init_profile_clock();
#endif
    GameReserveScreen();
    LevelReserveAssets();
    EventReserveSprites();
    FontInit();
    _rate_require(SfxInit() >= 0, "sound init");
    _rate_require(MusicInit() >= 0, "music init");
    SaveLoad();
    MenuRestoreSelection(0, 3);
    if(RATE_RUN_FRONTEND)
        {
            for(scene = 0; scene < (int)(sizeof(FRONTEND) / sizeof(FRONTEND[0])); scene++)
                _rate_frontend_scene(FRONTEND[scene], 0);
            _rate_frontend_scene(GS_SETUP, 1);
            _rate_frontend_scene(GS_SETUP, 2);
            _rate_frontend_navigation(GS_MENU);
            _rate_frontend_navigation(GS_DIFFICULTY);
            _rate_frontend_navigation(GS_EPISODE);
        }

    kprintf("JAZZ RATE ui-scenes=%d\n", frontend_scenes);
    levels = (RATE_BONUS_ONLY ? 0 : _rate_run_worlds());
    bonus_maps = _rate_run_bonus_maps();
#ifdef JAZZ_RATE_PROFILE
    _rate_require(DeleteTimerIOReq(g_RATE_PROFILE_IOREQ) >= 0, "profile timer request delete");
#endif
    MusicStop();
#ifdef JAZZ_RATE_SCREEN
    _rate_require((g_RATE_SCORE_COUNT == JAZZ_RATE_SCREEN) && (g_RATE_SCORE_COUNT > 0),
                  "complete physical score roster");
#endif
    if(g_RATE_FAILURES)
        {
            kprintf("JAZZ RATE FAIL: levels=%d bonus-maps=%d workloads=%d\n",
                    levels, bonus_maps, ((levels + bonus_maps) + frontend_scenes));
            kprintf("JAZZ RATE failed-thresholds=%d\n", g_RATE_FAILURES);
        }
    else
        {
            kprintf("JAZZ RATE PASS: levels=%d bonus-maps=%d workloads=%d\n",
                    levels, bonus_maps, ((levels + bonus_maps) + frontend_scenes));
        }

#ifdef JAZZ_RATE_SCREEN
    _rate_review_scores();
#endif
    for(;;)
        WaitVBL(sVblIOReq, 60);
}
