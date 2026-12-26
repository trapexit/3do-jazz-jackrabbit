// Real-asset Bonus diagnostics retain shell, level and actual Bonus checkpoints.
// Actor, projectile, audio and menu owners link as normal production objects.
#include "string.h"
#define main jazz_application_main
#include "../../src/main.c"
#undef main
#include "../../src/level.c"
#include "../../src/bonus.c"

static
void
_require(int condition_, const char *label_)
{
  if(condition_)
    return;

  for(;;)
    {
      kprintf("JAZZ SMOKE FAIL: %s\n", label_);
      WaitVBL(sVblIOReq, 60);
    }
}


#include "bonus_smoke.inc"
#include "bonus_controls_smoke.inc"
#include "bonus_native_history_smoke.inc"


static
void
_init_bonus_smoke(void)
{
  memset(&gGame, 0, sizeof(gGame));
  _require(InitControlPad(1) >= 0, "controller init");
  _require(_create_game_display() >= 0, "display init");
  gGame.sc.sc_curScreen = 1;
  sVblIOReq = CreateVBLIOReq();
  _require(sVblIOReq >= 0, "VBL request init");
  _init_sim_time();
  GameReserveScreen();
  LevelReserveAssets();
  EventReserveSprites();
  FontInit();
  _require(SfxInit() >= 0, "sound init");
  _require(MusicInit() >= 0, "music init");
  SaveLoad();
  kprintf("SMOKE boot loaded-score=%d\n", SaveHiScore(0));
  _report_boot_snapshot();
  MenuRestoreSelection(0, 1);
}


static
void
_check_bonus_smoke(void)
{
  _check_bonus_controls();
  _smoke_bonus_replay_finish();
  _enter_standalone_bonus(0);
  _check_trig();
  _smoke_bonus_visible_dac();
  _check_bonus_floor();
  kprintf("SMOKE bonus-driver phase=history-begin\n");
  _smoke_bonus_native_history();
  kprintf("SMOKE bonus-driver phase=history-complete\n");
  StateExitFor(GS_BONUS);
  g_RESIDENT_GAME = -1;
  MusicStop();
}


int
main(int argc_, char **argv_)
{
  int i;

  (void)argc_;
  (void)argv_;
  _init_bonus_smoke();
  _check_bonus_smoke();
  for(i = 0; i < 3; i++)
    {
      kprintf("JAZZ SMOKE PASS: interactive Bonus controls and full native physical history\n");
      WaitVBL(sVblIOReq, 1);
    }

  for(;;)
    WaitVBL(sVblIOReq, 60);
}
