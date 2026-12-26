// Real selector, modal and persistence transitions with sampled clocks/pads.
#if defined(JAZZ_SMOKE_MENU_FIXTURE)
#include "menu.c"

#include "filefunctions.h"

#define FLOW_RELEASE_USEC 1000U
#define FLOW_WAIT_USEC 500000U
#define FLOW_WAIT_LIMIT 96U
#define FLOW_RECORD_BANKS 3
#define FLOW_SETTINGS_BYTES 160U
#define FLOW_GAME_BYTES 72U
#define FLOW_ENVELOPE_BYTES 20U
#define FLOW_RECORD_CAPACITY (FLOW_SETTINGS_BYTES + FLOW_ENVELOPE_BYTES)

extern GameState g_FLOW_ACTIVE;
extern u32 g_FLOW_TIME;
extern u32 g_FLOW_TICK_PRESENTS;
int _flow_dispatch(void);
void _flow_at(u32 held_, u32 pressed_, u32 usec_);
void _flow_scene_at(u32 held_, u32 pressed_, u32 usec_);
Err _flow_enter_state(GameState state_);
void _flow_exit_active(void);
void _flow_reset_clock(void);
void _flow_clear_raw(void);
int _flow_resident(void);
int _flow_paused(void);
u32 *_flow_countdown(void);
int menu_flow_scene_phase(void);
u32 menu_flow_scene_page(void);
int menu_flow_scene_is_hold(void);
void menu_flow_wait_scene(void);
void menu_flow_wait_scene_exit(int quitting_);

#define g_RESIDENT_GAME _flow_resident()
#define g_PAUSED _flow_paused()
#define g_NATIVE_COUNTDOWN_UNITS (*_flow_countdown())
#define g_SCENE_PHASE menu_flow_scene_phase()
#define g_SCENE_PAGE menu_flow_scene_page()

typedef struct FlowRecordSet
{
  int present[FLOW_RECORD_BANKS];
  u32 bytes[FLOW_RECORD_BANKS];
  u8 image[FLOW_RECORD_BANKS][FLOW_RECORD_CAPACITY];
} FlowRecordSet;


static
void
_require(int condition_, const char *label_)
{
  if(condition_)
    return;
  kprintf("JAZZ SMOKE FAIL: %s\n", label_);
  for(;;)
    {
    }
}


static
void
_flow_fail(const char *label_)
{
  kprintf("SMOKE menu-flow context state=%d active=%d resident=%d\n",
          gGame.state, g_FLOW_ACTIVE, g_RESIDENT_GAME);
  kprintf("SMOKE menu-flow scene=%d page=%lu dac-running=%d\n",
          g_SCENE_PHASE, (unsigned long)g_SCENE_PAGE, g_MENU_DAC.running);
  kprintf("SMOKE menu-flow reopen=%d selection=%d episode=%d\n",
          g_MENU_DAC_REOPEN, g_MENU_MAIN_SELECTION, g_MENU_EPISODE);
  kprintf("SMOKE menu-flow difficulty=%d quit=%d\n",
          g_MENU_DIFFICULTY, gGame.quit);
  _require(0, label_);
}


static
void
_flow_step(u32 held_, u32 pressed_, u32 elapsed_)
{
  _flow_at(held_, pressed_, (g_FLOW_TIME + elapsed_));
}


static
void
_flow_tap(u32 button_)
{
  _flow_step(button_, button_, FLOW_RELEASE_USEC);
  if(!gGame.quit)
    _flow_step(0, 0, FLOW_RELEASE_USEC);
}


static
void
_flow_settle(GameState target_, u32 held_)
{
  u32 wait;

  for(wait = 0; wait < FLOW_WAIT_LIMIT; wait++)
    {
      if((gGame.state == target_) && !g_MENU_DAC.running && !g_MENU_DAC_REOPEN &&
         !g_MENU_DAC_FIRST)
        return;
      _flow_step(held_, 0, FLOW_WAIT_USEC);
    }

  kprintf("SMOKE settle target=%d state=%d running=%d\n",
          target_, gGame.state, g_MENU_DAC.running);
  kprintf("SMOKE settle reopen=%d first=%d resident=%d\n",
          g_MENU_DAC_REOPEN, g_MENU_DAC_FIRST, g_RESIDENT_GAME);
  _flow_fail("bounded selector/fade transition");
}


static
void
_flow_main_row(int row_)
{
  int moves = 0;

  while(g_MENU_MAIN_SELECTION != row_)
    {
      if(moves >= 6)
        _flow_fail("main row selection bound");
      _flow_tap(ControlDown);
      moves++;
    }
  _require(gGame.state == GS_MENU, "main row mapping remains interactive");
}


static
void
_flow_setup_row(int row_)
{
  int moves = 0;

  while(g_MENU_SETUP_SELECTION != row_)
    {
      if(moves >= 7)
        _flow_fail("setup row selection bound");
      _flow_tap(ControlDown);
      moves++;
    }
}


static
void
_flow_options_row(int row_)
{
  int moves = 0;

  while(g_MENU_GAME_SELECTION != row_)
    {
      if(moves >= 8)
        _flow_fail("options row selection bound");
      _flow_tap(ControlDown);
      moves++;
    }
}


static
void
_flow_bank_path(char *path_, const char *base_, int bank_)
{
  static const char SUFFIX[FLOW_RECORD_BANKS] = {'\0', 'A', 'B'};

  strcpy(path_, base_);
  if(bank_ != 0)
    {
      u32 length = strlen(path_);
      path_[length] = SUFFIX[bank_];
      path_[length + 1U] = '\0';
    }
}


static
void
_flow_capture_records(FlowRecordSet *records_, const char *base_, u32 payload_bytes_)
{
  char path[160];
  u32 capacity = (payload_bytes_ + FLOW_ENVELOPE_BYTES);
  int bank;

  _require(payload_bytes_ <= FLOW_SETTINGS_BYTES, "record fixture capacity");
  memset(records_, 0, sizeof(*records_));
  for(bank = 0; bank < FLOW_RECORD_BANKS; bank++)
    {
      u32 bytes = ((bank == 0) ? payload_bytes_ : capacity);
      Err error;

      _flow_bank_path(path, base_, bank);
      records_->bytes[bank] = bytes;
      error = save_read_record(path, records_->image[bank], bytes);
      records_->present[bank] = (error >= 0);
    }
}


static
void
_flow_compare_records(const FlowRecordSet *expected_, const FlowRecordSet *actual_,
                      const char *label_)
{
  int bank;

  for(bank = 0; bank < FLOW_RECORD_BANKS; bank++)
    if((expected_->present[bank] != actual_->present[bank]) ||
       (expected_->present[bank] &&
        (memcmp(expected_->image[bank], actual_->image[bank], expected_->bytes[bank]) != 0)))
      _require(0, label_);
}


static
void
_flow_delete_record(const char *base_)
{
  char path[160];
  int bank;

  for(bank = 0; bank < FLOW_RECORD_BANKS; bank++)
    {
      _flow_bank_path(path, base_, bank);
      DeleteFile(path);
    }
}


static
void
_flow_clear_slots(void)
{
  static const char *const PATHS[SAVE_GAME_SLOTS] =
    {
      "/NVRAM/Jazz Jackrabbit Save 0",
      "/NVRAM/Jazz Jackrabbit Save 1",
      "/NVRAM/Jazz Jackrabbit Save 2",
      "/NVRAM/Jazz Jackrabbit Save 3"
    };
  int slot;

  for(slot = 0; slot < SAVE_GAME_SLOTS; slot++)
    _flow_delete_record(PATHS[slot]);
}


static
void
_flow_check_main_load(void)
{
  FlowRecordSet expected;
  FlowRecordSet actual;

  _flow_main_row(1);
  _flow_capture_records(&expected, "/NVRAM/Jazz Jackrabbit Save 0", FLOW_GAME_BYTES);
  _flow_tap(ControlA);
  _flow_settle(GS_LOAD, 0);
  _require((g_MENU_RETURN == GS_MENU) && !g_MENU_WRITING,
           "main Load enters its reading owner");
  _flow_tap(ControlUp);
  _require(g_MENU_SLOT == SAVE_GAME_SLOTS, "Load Up wraps to the return row");
  _flow_tap(ControlDown);
  _require(g_MENU_SLOT == 0, "Load Down wraps return to slot zero");
  _flow_tap(ControlStart);
  _require((gGame.state == GS_LOAD) && !LevelLoadPending() &&
           (g_MENU_SLOT_STATUS == SaveGameStatus_EMPTY),
           "empty Load confirmation stays without queueing LEVEL");
  _flow_capture_records(&actual, "/NVRAM/Jazz Jackrabbit Save 0", FLOW_GAME_BYTES);
  _flow_compare_records(&expected, &actual, "invalid Load preserves every slot byte");
  _flow_tap(ControlB);
  _flow_settle(GS_MENU, 0);
  _require(g_MENU_MAIN_SELECTION == 1, "ordinary Load return retains Main highlight");
}


static
void
_flow_check_repeat(void)
{
  u32 start;
  u32 repeat;

  _flow_main_row(0);
  start = (g_FLOW_TIME + FLOW_RELEASE_USEC);
  _flow_at(ControlDown, ControlDown, start);
  _require(g_MENU_MAIN_SELECTION == 1, "initial direction edge moves exactly one row");
  repeat = (start + 500000U);
  _flow_at(ControlDown, 0, (repeat - 1U));
  _require(g_MENU_MAIN_SELECTION == 1, "direction at 499999us does not repeat");
  _flow_at(ControlDown, 0, repeat);
  _require(g_MENU_MAIN_SELECTION == 2, "direction at 500000us repeats");
  _flow_at(ControlDown, 0, ((repeat + 33000U) - 1U));
  _require(g_MENU_MAIN_SELECTION == 2, "next direction repeat waits 33000us");
  _flow_at(ControlDown, 0, (repeat + 33000U));
  _require(g_MENU_MAIN_SELECTION == 3, "next 33000us boundary repeats once");
  _flow_at(0, 0, ((repeat + 33000U) + FLOW_RELEASE_USEC));
}


static
void
_flow_check_difficulty_cancel(void)
{
  static const int DIFFICULTY[] = {0, 3, 0, 1};
  int index;

  _flow_main_row(0);
  _flow_tap(ControlA);
  _flow_settle(GS_DIFFICULTY, 0);
  for(index = 0; index < 4; index++)
    {
      _flow_tap((index < 2) ? ControlUp : ControlDown);
      _require((g_MENU_DIFFICULTY == DIFFICULTY[index]) &&
               (MenuChosenDifficulty() == DIFFICULTY[index]) &&
               (gSave.settings.difficulty == DIFFICULTY[index]),
               "Difficulty four-row wrap updates RAM selection");
    }

  _flow_tap(ControlB);
  _flow_settle(GS_MENU, 0);
  _require((g_MENU_MAIN_SELECTION == 0) && (g_MENU_DIFFICULTY == 1),
           "Difficulty B cancels to retained Main and Difficulty rows");
}


static
void
_flow_check_held_episode_cancel(void)
{
  u32 wait;
  int saw_difficulty = 0;

  _flow_main_row(0);
  _flow_step(ControlA, ControlA, FLOW_RELEASE_USEC);
  for(wait = 0; wait < FLOW_WAIT_LIMIT; wait++)
    {
      if(gGame.state == GS_DIFFICULTY)
        saw_difficulty = 1;
      if(gGame.state == GS_EPISODE)
        break;
      _flow_step(ControlA, 0, FLOW_WAIT_USEC);
    }

  _require(saw_difficulty && (gGame.state == GS_EPISODE),
           "held confirm reopens through incoming Difficulty fade into Episode");
  _flow_settle(GS_EPISODE, 0);
  _require((g_MENU_EPISODE == 0) && (gSave.settings.episode == 0),
           "released held route retains real episode zero");
  _flow_tap(ControlUp);
  _require((g_MENU_EPISODE == EPISODE_COUNT) &&
           (gSave.settings.episode == 0),
           "Episode eleven-row Bonus wrap does not update real episode RAM");
  _flow_tap(ControlDown);
  _require((g_MENU_EPISODE == 0) && (gSave.settings.episode == 0),
           "Episode Down wraps Bonus to real row zero and updates RAM");
  _flow_tap(ControlX);
  _flow_settle(GS_DIFFICULTY, 0);
  _require((gGame.state == GS_DIFFICULTY) && (g_MENU_DIFFICULTY == 1),
           "Episode X cancels to retained Difficulty row");
  _flow_tap(ControlB);
  _flow_settle(GS_MENU, 0);
}


static
void
_flow_force_main(void)
{
  gGame.state = GS_MENU;
  _flow_dispatch();
  _flow_settle(GS_MENU, 0);
}


static
void
_flow_check_bonus_route(void)
{
  _flow_main_row(0);
  _flow_tap(ControlStart);
  _flow_settle(GS_DIFFICULTY, 0);
  _flow_tap(ControlA);
  _flow_settle(GS_EPISODE, 0);
  _flow_tap(ControlUp);
  _require(g_MENU_EPISODE == EPISODE_COUNT, "Bonus row selected through actual Episode input");
  _flow_tap(ControlA);
  _flow_settle(GS_BONUS, 0);
  _require(!BonusIsDemo() && (gGame.state == GS_BONUS) && (g_RESIDENT_GAME == GS_BONUS),
           "standalone Bonus is not the attract demo route");
  _flow_force_main();
}


static
void
_flow_planet_forward(u32 button_, int world_, int level_)
{
  u32 previous_generation = LevelGeneration();

  _flow_step(button_, button_, FLOW_RELEASE_USEC);
  _require((gGame.state == GS_PLANET) && g_PLANET_FLASH &&
           (g_PLANET_INDEX_CEL.ccb_PLUTPtr == g_PLANET_WHITE) &&
           (g_FLOW_TICK_PRESENTS == 1U),
           "Planet confirm presents exactly one white flash before LEVEL");
  _require(g_PLANET_WORLD == world_, "Planet selected the real episode world");

  _flow_step(0, 0, FLOW_RELEASE_USEC);
  _require((gGame.state == GS_LEVEL) && (g_RESIDENT_GAME == GS_LEVEL) &&
           (LevelCurrentIndex() == level_) && !LevelLoadPending() &&
           (LevelGeneration() != previous_generation) && (LevelRunScore() == 0) &&
           (g_FLOW_TICK_PRESENTS == 0U),
           "Planet white flash advances once to fresh correct LEVEL");
}


static
void
_flow_check_new_game(u32 planet_button_, int episode_, int world_, int level_)
{
  int moves;

  _flow_main_row(0);
  _flow_tap(ControlA);
  _flow_settle(GS_DIFFICULTY, 0);
  for(moves = 0; (moves < SAVE_DIFFICULTY_COUNT) && (g_MENU_DIFFICULTY != 2); moves++)
    _flow_tap(ControlDown);
  _require(g_MENU_DIFFICULTY == 2, "New Game selects difficulty two");
  _flow_tap(ControlStart);
  _flow_settle(GS_EPISODE, 0);
  _require(gSave.settings.difficulty == 2,
           "Difficulty real confirmation publishes the selected row");
  for(moves = 0; (moves < (EPISODE_COUNT + 1)) && (g_MENU_EPISODE != episode_); moves++)
    _flow_tap(ControlDown);
  _require(g_MENU_EPISODE == episode_, "Episode real row is selected before Planet");
  _flow_tap(ControlA);
  _flow_settle(GS_PLANET, 0);
  _require(gSave.settings.episode == episode_,
           "Episode real confirmation publishes the selected row before Planet");
  _require(g_PLANET_WORLD == world_, "PlanetEnter selected the episode-authored planet");
  _flow_planet_forward(planet_button_, world_, level_);
}


static
void
_flow_skip_attract_owner(void)
{
  _flow_exit_active();
  BonusQueueMap(-1);
  LevelQueueAdvance(-1);
  gGame.state = GS_MENU;
  g_FLOW_ACTIVE = GS_MENU;
  _require(_flow_enter_state(GS_MENU) >= 0, "finite attract skip Main entry");
  GameSuppressPadUntilRelease();
  _flow_reset_clock();
  g_FLOW_TIME = GameTimeUsec();
  _flow_settle(GS_MENU, 0);
  _require(!LevelIsDemo() && !BonusIsDemo(),
           "attract skip releases pending and active demonstrations");
}


static
void
_flow_attract_idle(void)
{
  u32 presentation;

  for(presentation = g_MENU_IDLE_PRESENTATIONS;
      presentation < (MENU_DEMO_IDLE_PRESENTATIONS - 1U); presentation++)
    _flow_scene_at(0, 0, (g_FLOW_TIME + FLOW_RELEASE_USEC));
  _require((gGame.state == GS_MENU) && (g_MENU_ATTRACT_ACTIVE == 0) &&
           (g_MENU_IDLE_PRESENTATIONS == (MENU_DEMO_IDLE_PRESENTATIONS - 1U)),
           "699 idle presentations stay in Main without starting a demo");
}


static
void
_flow_attract_score_to_demo(int step_)
{
  _flow_attract_idle();
  _flow_scene_at(0, 0, (g_FLOW_TIME + FLOW_RELEASE_USEC));
  _require((gGame.state == GS_HISCORES) && (g_MENU_ATTRACT_STEP == step_) &&
           (g_MENU_MAIN_SELECTION == 0) && (g_MENU_HISCORE_RETURN == GS_BONUS),
           "even attract slot selects read-only score owner");
  _flow_dispatch();
  _flow_settle(GS_HISCORES, 0);
  _flow_scene_at(0, 0, (g_FLOW_TIME + FLOW_RELEASE_USEC));
  g_NATIVE_COUNTDOWN_UNITS = (g_MENU_HISCORE_ENTRY + g_MENU_HISCORE_HOLD + 1U);
  kprintf("SMOKE score-clock entry=%u hold=%u units=%u\n",
          g_MENU_HISCORE_ENTRY, g_MENU_HISCORE_HOLD, GameNativeCountdown());
  _flow_scene_at(0, 0, (g_FLOW_TIME + FLOW_RELEASE_USEC));
  kprintf("SMOKE score-queue step=%d state=%d level-demo=%d\n",
          step_, gGame.state, LevelIsDemo());
  kprintf("SMOKE score-route episode=%d difficulty=%d units=%u\n",
          MenuChosenEpisode(), MenuChosenDifficulty(), GameNativeCountdown());
  _require((gGame.state == GS_LEVEL) && LevelIsDemo() &&
           (MenuChosenEpisode() == 0) && (MenuChosenDifficulty() == 1),
           "score timeout queues the matching authored normal LEVEL demonstration");
  _flow_skip_attract_owner();
}


static
void
_flow_check_attract(void)
{
  _require(g_MENU_ATTRACT_STEP == 1, "ordinary menu visits never advance attract slot");
  _flow_attract_idle();
  _flow_at(0, 0, (g_FLOW_TIME + FLOW_RELEASE_USEC));
  _require((gGame.state == GS_BONUS) && BonusIsDemo() && g_MENU_ATTRACT_ACTIVE &&
           (g_MENU_ATTRACT_STEP == 1) && (g_MENU_MAIN_SELECTION == 0),
           "idle equality starts slot-one real demonstration");
  _flow_step(ControlStart, ControlStart, FLOW_RELEASE_USEC);
  _flow_settle(GS_MENU, 0);
  _require(!BonusIsDemo() && (g_MENU_ATTRACT_STEP == 2) &&
           !g_MENU_ATTRACT_ACTIVE && !g_PAUSED,
           "Start interrupts active demo to Main, never pause/options");

  _flow_attract_score_to_demo(2);
  _require(g_MENU_ATTRACT_STEP == 3, "score/demo pair advances to slot three");
  _flow_attract_idle();
  _flow_scene_at(0, 0, (g_FLOW_TIME + FLOW_RELEASE_USEC));
  _require((gGame.state == GS_LEVEL) && LevelIsDemo() &&
           (MenuChosenEpisode() == 0) && (MenuChosenDifficulty() == 1),
           "odd attract slot three queues its authored normal LEVEL route");
  _flow_skip_attract_owner();
  _require(g_MENU_ATTRACT_STEP == 4, "demo interrupt owner return advances to slot four");

  _flow_attract_score_to_demo(4);
  _require(g_MENU_ATTRACT_STEP == 5, "second score/demo pair reaches startup slot");
  _flow_attract_idle();
  _flow_scene_at(0, 0, (g_FLOW_TIME + FLOW_RELEASE_USEC));
  _require((gGame.state == GS_TITLE) && (g_MENU_ATTRACT_STEP == 0) &&
           g_MENU_ATTRACT_ACTIVE,
           "slot five selects startup and clears finite demo index");
  _flow_dispatch();
  _flow_skip_attract_owner();
  _require(g_MENU_ATTRACT_STEP == 1, "startup return resets attract to slot one");
}


static
void
_flow_check_setup_values(void)
{
  int original_detail;
  int original_colors;

  gSave.settings.musicVol = 0;
  MusicSetVolume(0);
  GameSetSfxVolume(100);
  _flow_main_row(3);
  _flow_tap(ControlA);
  _flow_settle(GS_SETUP, 0);
  _flow_tap(ControlLeft);
  _require(gSave.settings.musicVol == 0, "Setup music lower clamp is zero");
  _flow_tap(ControlRight);
  _require(gSave.settings.musicVol == 10, "Setup music Right adds ten");
  _flow_tap(ControlLeft);
  _require(gSave.settings.musicVol == 0, "Setup music Left subtracts ten");
  _flow_setup_row(1);
  _flow_tap(ControlRight);
  _require(gSave.settings.sfxVol == 100, "Setup effects upper clamp is 100");
  _flow_tap(ControlLeft);
  _require(gSave.settings.sfxVol == 90, "Setup effects Left subtracts ten");
  _flow_tap(ControlRight);
  _require(gSave.settings.sfxVol == 100, "Setup effects Right adds ten");

  _flow_setup_row(4);
  original_detail = GameGetDetail();
  _flow_tap(ControlRight);
  _require(GameGetDetail() == ((original_detail + 1) % 3), "Setup detail cycles forward");
  _flow_tap(ControlLeft);
  _require(GameGetDetail() == original_detail, "Setup detail Left cycles backward two");
  _flow_setup_row(5);
  original_colors = GameGetColorAnimation();
  _flow_tap(ControlRight);
  _require(GameGetColorAnimation() == ((original_colors + 1) % 3),
           "Setup color animation cycles forward");
  _flow_tap(ControlLeft);
  _require(GameGetColorAnimation() == original_colors,
           "Setup color animation Left cycles backward two");
}


static
void
_flow_check_digital_pad(void)
{
  _flow_setup_row(2);
  _flow_step(ControlA, ControlA, FLOW_RELEASE_USEC);
  _require((g_MENU_SETUP_PAGE == SetupPage_PAD) &&
           (g_MENU_PAD_STAGE == PadStage_NEUTRAL),
           "Digital Pad entry owns neutral stage");
  _flow_step(ControlA, 0, FLOW_RELEASE_USEC);
  _require(g_MENU_PAD_STAGE == PadStage_NEUTRAL,
           "held entry confirm does not advance Digital Pad");
  _flow_step((ControlA | ControlDown | ControlRight), 0, FLOW_RELEASE_USEC);
  _require(g_MENU_PAD_STAGE == PadStage_NEUTRAL,
           "held confirm plus directions cannot skip neutral");
  _flow_step(0, 0, FLOW_RELEASE_USEC);
  _flow_step((ControlA | ControlUp | ControlLeft),
             (ControlA | ControlUp | ControlLeft), FLOW_RELEASE_USEC);
  _require(g_MENU_PAD_STAGE == PadStage_NEUTRAL,
           "wrong directions reject fresh neutral confirmation");
  _flow_step(0, 0, FLOW_RELEASE_USEC);
  _flow_tap(ControlStart);
  _require(g_MENU_PAD_STAGE == PadStage_UP_LEFT,
           "fresh neutral Start advances to Up+Left");
  _flow_step(ControlUp, ControlUp, FLOW_RELEASE_USEC);
  _require(g_MENU_PAD_STAGE == PadStage_UP_LEFT, "incomplete Up+Left remains bounded");
  _flow_step((ControlUp | ControlLeft), 0, FLOW_RELEASE_USEC);
  _require(g_MENU_PAD_STAGE == PadStage_DOWN_RIGHT, "exact Up+Left advances once");
  _flow_step(ControlDown, ControlDown, FLOW_RELEASE_USEC);
  _require(g_MENU_PAD_STAGE == PadStage_DOWN_RIGHT, "incomplete Down+Right remains bounded");
  _flow_step((ControlDown | ControlRight), 0, FLOW_RELEASE_USEC);
  _require((g_MENU_SETUP_PAGE == SetupPage_MAIN) && (gGame.state == GS_SETUP),
           "exact Down+Right completes and returns to Setup");
  _flow_step(0, 0, FLOW_RELEASE_USEC);

  _flow_tap(ControlA);
  _flow_tap(ControlB);
  _require(g_MENU_SETUP_PAGE == SetupPage_MAIN, "Digital Pad B backs out to Setup");
  _flow_tap(ControlA);
  _flow_tap(ControlX);
  _require(g_MENU_SETUP_PAGE == SetupPage_MAIN, "Digital Pad X backs out to Setup");
}


static
void
_flow_check_key_setup(void)
{
  static const int DEFAULTS[GAME_BINDING_COUNT] = {0, 1, 2, 3, 4, 6, 5};
  int action;

  GameSetBinding(0, 4);
  _flow_setup_row(3);
  _flow_tap(ControlA);
  _require(g_MENU_SETUP_PAGE == SetupPage_KEYS, "Setup opens real key-binding page");
  _flow_tap(ControlA);
  for(action = 0; action < GAME_BINDING_COUNT; action++)
    _require(GameGetBinding(action) == DEFAULTS[action], "Defaults restores exact binding row");
  _flow_tap(ControlDown);
  _flow_step(ControlA, ControlA, FLOW_RELEASE_USEC);
  _require(g_MENU_BINDING_CAPTURE == BindingCapture_RELEASE,
           "binding capture first waits for confirm release");
  _flow_step(ControlA, 0, FLOW_RELEASE_USEC);
  _require(g_MENU_BINDING_CAPTURE == BindingCapture_RELEASE,
           "held confirm cannot bind a key");
  _flow_step(0, 0, FLOW_RELEASE_USEC);
  _require(g_MENU_BINDING_CAPTURE == BindingCapture_PRESS,
           "release admits one new bindable press");
  _flow_step(ControlB, ControlB, FLOW_RELEASE_USEC);
  _require((GameGetBinding(0) == 5) && (g_MENU_BINDING_CAPTURE == BindingCapture_IDLE),
           "fresh B is a bindable source, not capture cancellation");
  _flow_step(0, 0, FLOW_RELEASE_USEC);

  _flow_step(ControlStart, ControlStart, FLOW_RELEASE_USEC);
  _flow_step(0, 0, FLOW_RELEASE_USEC);
  _require(g_MENU_BINDING_CAPTURE == BindingCapture_PRESS, "Start capture also waits release");
  _flow_step(ControlX, ControlX, FLOW_RELEASE_USEC);
  _require((GameGetBinding(0) == 5) && (g_MENU_BINDING_CAPTURE == BindingCapture_IDLE),
           "X abort leaves the previous binding unchanged");
  _flow_step(0, 0, FLOW_RELEASE_USEC);
  _flow_tap(ControlUp);
  _flow_tap(ControlUp);
  _flow_tap(ControlA);
  _require(g_MENU_SETUP_PAGE == SetupPage_MAIN, "key-page Done returns to Setup");
}


static
void
_flow_check_setup_exit(u32 button_, int done_)
{
  SaveData expected = gSave;

  if(done_)
    {
      _flow_setup_row(6);
      _flow_tap(ControlA);
    }
  else
    _flow_tap(button_);
  _flow_settle(GS_MENU, 0);
  _require((g_MENU_MAIN_SELECTION == 3) && !g_MENU_PERSIST_FAILED,
           "Setup Done/B/X commits and retains Main row");
  _require((SaveLoad() >= 0) && (memcmp(&gSave, &expected, sizeof(gSave)) == 0),
           "Setup exit settings survive NVRAM readback");
}


static
void
_flow_check_setup(void)
{
  _flow_check_setup_values();
  _flow_check_digital_pad();
  _flow_check_key_setup();
  _flow_check_setup_exit(0, 1);
  _flow_main_row(3);
  _flow_tap(ControlA);
  _flow_settle(GS_SETUP, 0);
  _flow_check_setup_exit(ControlB, 0);
  _flow_main_row(3);
  _flow_tap(ControlA);
  _flow_settle(GS_SETUP, 0);
  _flow_check_setup_exit(ControlX, 0);
}


static
void
_flow_check_save_cancel(u32 button_)
{
  FlowRecordSet expected;
  FlowRecordSet actual;

  _flow_capture_records(&expected, "/NVRAM/Jazz Jackrabbit Save 2", FLOW_GAME_BYTES);
  _flow_tap(ControlA);
  _require(g_MENU_EDITING, "Save confirmation opens the real name editor");
  _flow_tap(ControlUp);
  _flow_tap(button_);
  _require(!g_MENU_EDITING && (gGame.state == GS_SAVE),
           "Save name-edit B/X abandons editing without leaving Save");
  _flow_capture_records(&actual, "/NVRAM/Jazz Jackrabbit Save 2", FLOW_GAME_BYTES);
  _flow_compare_records(&expected, &actual, "Save name cancellation writes no record bytes");
}


static
void
_flow_check_save(void)
{
  SaveGameInfo info;
  u32 generation = LevelGeneration();

  _flow_tap(ControlRightShift);
  _flow_settle(GS_SAVE, 0);
  _require((g_MENU_RETURN == GS_LEVEL) && g_MENU_WRITING,
           "WORLD R opens Save with resident return");
  _flow_tap(ControlDown);
  _flow_tap(ControlDown);
  _require(g_MENU_SLOT == 2, "Save selects private scratch slot two");
  _flow_check_save_cancel(ControlB);
  _flow_check_save_cancel(ControlX);
  _flow_tap(ControlA);
  _require(g_MENU_EDITING, "healthy Save reopens editor after both cancellations");
  _flow_tap(ControlUp);
  _flow_tap(ControlRight);
  _flow_tap(ControlUp);
  _flow_tap(ControlStart);
  _flow_settle(GS_LEVEL, 0);
  _require((g_RESIDENT_GAME == GS_LEVEL) && (LevelGeneration() == generation) &&
           !g_MENU_EDITING,
           "healthy Start save resumes the same resident WORLD");
  _require((SaveGameSlotInfo(2, &info) == SaveGameStatus_OK) &&
           (strcmp(info.name, "AA") == 0) && (info.snapshot.level_index == 0),
           "healthy Save wrote selected scratch slot/name and real checkpoint");
}


static
void
_flow_check_options(void)
{
  u32 generation = LevelGeneration();
  int music;
  int effects;
  int detail;
  int slow;

  _flow_tap(ControlX);
  _flow_settle(GS_GAMEOPTIONS, 0);
  _flow_options_row(0);
  _require(g_MENU_GAME_SELECTION == 0, "WORLD X opens GameOptions Continue row");
  _flow_tap(ControlA);
  _flow_settle(GS_LEVEL, 0);
  _require((LevelGeneration() == generation) && (g_RESIDENT_GAME == GS_LEVEL),
           "GameOptions Continue confirms resident WORLD");

  _flow_tap(ControlX);
  _flow_settle(GS_GAMEOPTIONS, 0);
  _flow_options_row(3);
  music = gSave.settings.musicVol;
  _flow_tap(ControlLeft);
  _require(gSave.settings.musicVol == ((music >= 10) ? (music - 10) : 0),
           "GameOptions music edit uses production volume step");
  _flow_options_row(4);
  effects = gSave.settings.sfxVol;
  _flow_tap(ControlLeft);
  _require(gSave.settings.sfxVol == ((effects >= 10) ? (effects - 10) : 0),
           "GameOptions effects edit uses production volume step");
  _flow_options_row(5);
  slow = GameIsSlowMotion();
  _flow_tap(ControlA);
  _require(GameIsSlowMotion() != slow, "GameOptions toggles temporary slow motion");
  _flow_options_row(6);
  detail = GameGetDetail();
  _flow_tap(ControlRight);
  _require(GameGetDetail() == ((detail + 1) % 3), "GameOptions edits graphics detail");
  _flow_options_row(7);

  _flow_tap(ControlA);
  _require(g_MENU_QUIT_CONFIRM && (gGame.state == GS_GAMEOPTIONS),
           "Quit Game first reveals a prompt");
  _flow_tap(ControlB);
  _require(!g_MENU_QUIT_CONFIRM && (gGame.state == GS_GAMEOPTIONS) &&
           (LevelGeneration() == generation),
           "B dismisses Quit prompt without unloading gameplay");
  _flow_tap(ControlA);
  _flow_tap(ControlX);
  _require(!g_MENU_QUIT_CONFIRM && (gGame.state == GS_GAMEOPTIONS) &&
           (g_RESIDENT_GAME == GS_LEVEL),
           "X dismisses Quit prompt and retains resident gameplay");
  _flow_tap(ControlA);
  _require(g_MENU_QUIT_CONFIRM, "fresh confirmation reopens Quit prompt after cancellation");
  _flow_tap(ControlStart);
  _flow_settle(GS_MENU, 0);
  _require((g_RESIDENT_GAME == -1) && (LevelGeneration() == generation),
           "fresh Start confirms Quit and releases gameplay");
  _require(g_MENU_MAIN_SELECTION == 0, "GameOptions Quit returns to retained Main row");
}


static
void
_flow_score_timeout(void)
{
  g_NATIVE_COUNTDOWN_UNITS = (g_MENU_HISCORE_ENTRY + g_MENU_HISCORE_HOLD);
  _flow_step(0, 0, FLOW_RELEASE_USEC);
  _require(gGame.state == GS_HISCORES, "score table at exact hold boundary remains visible");
  g_NATIVE_COUNTDOWN_UNITS = (g_MENU_HISCORE_ENTRY + g_MENU_HISCORE_HOLD + 1U);
  _flow_step(0, 0, FLOW_RELEASE_USEC);
  _flow_settle(GS_MENU, 0);
}


static
void
_flow_check_read_only_score(void)
{
  SaveData expected;
  FlowRecordSet before;
  FlowRecordSet after;
  int episode = 3;

  expected = gSave;
  _flow_capture_records(&before, SAVE_FILE_NAME, FLOW_SETTINGS_BYTES);
  MenuBeginScore(episode, SaveHiScore(episode), 0);
  _flow_dispatch();
  _flow_settle(GS_HISCORES, 0);
  _require(g_MENU_HISCORE_HOLD == MENU_HISCORE_HOLD_UNITS,
           "read-only score uses ordinary ten-unit hold");
  _flow_score_timeout();
  _require(memcmp(&gSave, &expected, sizeof(gSave)) == 0,
           "read-only score timeout never publishes RAM records");
  _flow_capture_records(&after, SAVE_FILE_NAME, FLOW_SETTINGS_BYTES);
  _flow_compare_records(&before, &after, "read-only score preserves protected bytes");

  MenuBeginScore(episode, SaveHiScore(episode), 0);
  _flow_dispatch();
  _flow_settle(GS_HISCORES, 0);
  g_NATIVE_COUNTDOWN_UNITS = (g_MENU_HISCORE_ENTRY + 10U);
  _flow_tap(ControlStart);
  _flow_settle(GS_MENU, 0);
  _require((memcmp(&gSave, &expected, sizeof(gSave)) == 0),
           "fresh score-screen edge exits without publication");
  _flow_capture_records(&after, SAVE_FILE_NAME, FLOW_SETTINGS_BYTES);
  _flow_compare_records(&before, &after, "fresh read-only exit preserves protected bytes");
}


static
void
_flow_check_name_cancel(int episode_, int score_)
{
  SaveData expected = gSave;
  FlowRecordSet before;
  FlowRecordSet after;

  _flow_capture_records(&before, SAVE_FILE_NAME, FLOW_SETTINGS_BYTES);
  MenuBeginScore(episode_, score_, 1);
  _flow_dispatch();
  _flow_settle(GS_NAMEENTRY, 0);
  _flow_tap(ControlDown);
  _flow_tap(ControlDown);
  _require(g_MENU_INITIALS[0] == '9', "NameEntry alphabet wraps backward from space to nine");
  _flow_tap(ControlUp);
  _require(g_MENU_INITIALS[0] == ' ', "NameEntry alphabet wraps forward from nine to space");
  _flow_tap(ControlUp);
  _require(g_MENU_INITIALS[0] == 'A', "NameEntry alphabet advances from space to A");
  _flow_tap(ControlLeft);
  _require(g_MENU_INITIAL_POSITION == 0, "NameEntry Left clamps at first character");
  _flow_tap(ControlX);
  _flow_settle(GS_HISCORES, 0);
  _require((g_MENU_HISCORE_HOLD == MENU_SCORE_EDIT_HOLD_UNITS) &&
           (memcmp(&gSave, &expected, sizeof(gSave)) == 0),
           "NameEntry X cancellation leaves selected row and all settings unchanged");
  _flow_capture_records(&after, SAVE_FILE_NAME, FLOW_SETTINGS_BYTES);
  _flow_compare_records(&before, &after, "NameEntry cancellation writes no protected bytes");
  _flow_score_timeout();
}


static
void
_flow_check_name_submit(int episode_, int score_)
{
  SaveData expected = gSave;
  int other;
  int moves;

  MenuBeginScore(episode_, score_, 1);
  _flow_dispatch();
  _flow_settle(GS_NAMEENTRY, 0);
  for(moves = 0; moves < (SAVE_NAME_LEN + 2); moves++)
    _flow_tap(ControlRight);
  _require(g_MENU_INITIAL_POSITION == (SAVE_NAME_LEN - 1),
           "NameEntry Right clamps at seventh character");
  _flow_tap(ControlUp);
  _require(memcmp(g_MENU_INITIALS, "A     A", SAVE_NAME_LEN) == 0,
           "NameEntry edits bounded seven-character name through real pads");
  _flow_tap(ControlStart);
  _flow_settle(GS_HISCORES, 0);
  _require((SaveHiScore(episode_) == score_) &&
           (strcmp(gSave.hiscores[episode_].name, "A     A") == 0),
           "alternate Start submits intended episode/name");
  for(other = 0; other < SAVE_HISCORE_SLOTS; other++)
    if(other != episode_)
      _require(memcmp(&gSave.hiscores[other], &expected.hiscores[other],
                      sizeof(gSave.hiscores[other])) == 0,
               "NameEntry submit changes no following episode record");
  _require((SaveLoad() >= 0) && (SaveHiScore(episode_) == score_) &&
           (strcmp(gSave.hiscores[episode_].name, "A     A") == 0),
           "healthy score submission has scratch NVRAM readback");
  _flow_score_timeout();
}


static
void
_flow_check_scores(void)
{
  int episode = 4;
  int score = (SaveHiScore(episode) + 1234);

  _flow_check_read_only_score();
  _flow_check_name_cancel(episode, score);
  _flow_check_name_submit(episode, score);
}


static
void
_flow_scene_page(u32 button_, u32 page_)
{
  _flow_tap(button_);
  menu_flow_wait_scene();
  _require((g_SCENE_PAGE == page_) && menu_flow_scene_is_hold(),
           "scene page forward/back reaches requested revealed page");
}


static
void
_flow_check_help_order(void)
{
  _flow_main_row(2);
  _flow_tap(ControlA);
  menu_flow_wait_scene();
  _require((gGame.state == GS_INSTRUCT) && (g_SCENE_PAGE == 0U),
           "Main Help enters page zero");
  _flow_tap(ControlLeft);
  _require((gGame.state == GS_INSTRUCT) && (g_SCENE_PAGE == 0U) &&
           menu_flow_scene_is_hold(),
           "Help page-zero back direction is a no-op");
  _flow_scene_page(ControlStart, 1U);
  _flow_scene_page(ControlLeft, 0U);
  _flow_tap(ControlB);
  menu_flow_wait_scene_exit(0);
  _require(g_MENU_MAIN_SELECTION == 2, "Help B early exit retains Main Help row");
  _flow_settle(GS_MENU, 0);

  _flow_main_row(4);
  _flow_tap(ControlStart);
  menu_flow_wait_scene();
  _require((gGame.state == GS_ORDER) && (g_SCENE_PAGE == 0U),
           "Main Order enters page zero");
  _flow_scene_page(ControlRight, 1U);
  _flow_scene_page(ControlUp, 0U);
  _flow_tap(ControlX);
  menu_flow_wait_scene_exit(0);
  _require(g_MENU_MAIN_SELECTION == 4, "Order X early exit retains Main Order row");
  _flow_settle(GS_MENU, 0);
}


static
void
_flow_quit_terminal(u32 button_, int restart_)
{
  _flow_main_row(5);
  _flow_tap(ControlStart);
  _require((gGame.state == GS_QUIT) && !gGame.quit, "Main confirmation enters Quit without quitting");
  _flow_step(button_, button_, FLOW_RELEASE_USEC);
  _require((gGame.state == GS_QUIT) && !gGame.quit,
           "Quit reveal gates B/X before scene acceptance");
  menu_flow_wait_scene();
  _flow_tap(button_);
  if(!gGame.quit)
    menu_flow_wait_scene_exit(1);
  _require(gGame.quit && (gGame.state == GS_MENU),
           "revealed Quit B/X ends scene and terminates application flow");
  _flow_exit_active();

  if(restart_)
    {
      gGame.quit = 0;
      gGame.state = GS_MENU;
      g_FLOW_ACTIVE = GS_MENU;
      _require(_flow_enter_state(GS_MENU) >= 0, "second Quit fixture Main entry");
      GameSuppressPadUntilRelease();
      _flow_reset_clock();
      g_FLOW_TIME = GameTimeUsec();
      _flow_settle(GS_MENU, 0);
    }
  else
    gGame.quit = 0;
}


static
void
_flow_check_quit(void)
{
  _require(gGame.state == GS_MENU && !gGame.quit, "Help/Order exit never sets quit");
  _flow_tap(ControlB);
  _require((g_MENU_MAIN_SELECTION == 5) && (gGame.state == GS_MENU) && !gGame.quit,
           "Main B only highlights Quit");
  _flow_tap(ControlX);
  _require((g_MENU_MAIN_SELECTION == 5) && (gGame.state == GS_MENU) && !gGame.quit,
           "Main X only highlights Quit");
  _flow_quit_terminal(ControlB, 1);
  _flow_quit_terminal(ControlX, 0);
}


void
menu_flow_smoke_check(void)
{
  g_FLOW_ACTIVE = GS_MENU;
  gGame.state = GS_MENU;
  gGame.quit = 0;
  gGame.padButtons = 0;
  gGame.padPressed = 0;
  _flow_clear_raw();
  g_MENU_ATTRACT_STEP = 1;
  g_MENU_ATTRACT_ACTIVE = 0;
  _flow_clear_slots();
  _require(_flow_enter_state(GS_MENU) >= 0, "menu-flow real Main entry");
  GameSetSfxVolume(gSave.settings.sfxVol);
  MusicSetVolume(gSave.settings.musicVol);
  _flow_reset_clock();
  g_FLOW_TIME = GameTimeUsec();
  _flow_settle(GS_MENU, 0);

#if defined(JAZZ_SMOKE_MENU_CAMPAIGN)
  _flow_check_repeat();
  _flow_check_main_load();
  _flow_check_difficulty_cancel();
  _flow_check_held_episode_cancel();
  _flow_check_bonus_route();
  _flow_check_new_game(ControlX, 0, 0, 0);
  _flow_check_save();
  _flow_check_options();
  _flow_check_setup();
  _require(g_MENU_ATTRACT_STEP == 1, "ordinary menu visits never advance attract slot");
#elif defined(JAZZ_SMOKE_MENU_SCENES)
  _flow_check_attract();
  _flow_check_new_game(ControlB, 1, 3, 9);
  _flow_check_options();
  _flow_check_scores();
  _flow_check_help_order();
  _flow_check_quit();
#else
#error Select a menu-flow diagnostic arm.
#endif

  kprintf("SMOKE menu-flow pads are production padButtons/padPressed and raw capture injection, "
          "not PBUS/EventBroker, physical input or DOS keyboard equivalence\n");
  kprintf("SMOKE menu-flow isolated scratch NVRAM; existing campaign healthy-Load, "
          "persistence-failure and complete-scene diagnostics are not duplicated\n");
}
#else
void menu_flow_smoke_check(void);
#endif
