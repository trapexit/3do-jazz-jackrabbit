// Real-asset native event checks in a separate stock-memory diagnostic.
// Keep the shipping owners and 8-KiB stack; do not link legacy slice drivers.
#include "string.h"
#define main jazz_application_main
#include "../../src/main.c"
#undef main
#include "../../src/level.c"
#include "../../src/pickup.c"

static void _require(int condition_, const char *label_);

static
void
_present(void)
{
  _require(_present_frame() >= 0, "frame presentation");
}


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


#include "event_pipeline_smoke.inc"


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
  gGame.state = GS_LEVEL;

  // The final-child oracle must precede any Shell48 target publication.
  _check_final_child();
  _check_native_generators();
  _check_native_deferred_sources();
  MusicStop();

  for(i = 0; i < 3; i++)
    {
      kprintf("JAZZ SMOKE PASS: native generators, event children and indexed reflection\n");
      WaitVBL(sVblIOReq, 1);
    }
  for(;;)
    WaitVBL(sVblIOReq, 60);
}
