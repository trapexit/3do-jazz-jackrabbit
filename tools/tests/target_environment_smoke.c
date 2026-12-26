// Real environment assets retain production startup reserves and audio workers.
// Inspect the actual level/pickup palette owners; link other modules normally.
#include "string.h"
#define main jazz_application_main
#include "../../src/main.c"
#undef main
#include "../../src/level.c"
#include "../../src/pickup.c"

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


#include "environment_smoke.inc"


int
main(int argc_, char **argv_)
{
  int i;

  (void)argc_;
  (void)argv_;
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
  MenuRestoreSelection(0, 1);
  kprintf("SMOKE environment-driver phase=begin\n");
  _check_environment();
  kprintf("SMOKE environment-driver phase=complete\n");
  MusicStop();
  for(i = 0; i < 3; i++)
    {
      kprintf("JAZZ SMOKE PASS: environment98304 transforms and real4/6/9 banks6144 members\n");
      WaitVBL(sVblIOReq, 1);
    }

  for(;;)
    WaitVBL(sVblIOReq, 60);
}
