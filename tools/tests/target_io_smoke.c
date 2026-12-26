// Native modal/audio diagnostics use production owners, without private actor copies.
#define main jazz_application_main
#include "../../src/main.c"
#undef main

static void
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

static void
_present(void)
{
  _require(_present_frame() >= 0, "frame presentation");
}

#if defined(JAZZ_SMOKE_AUDIO)
#include "music_smoke.inc"
#include "audio_smoke.inc"
#elif defined(JAZZ_SMOKE_PRESENTATION)
#include "storage_smoke.inc"
#include "ending_smoke.inc"
#elif defined(JAZZ_SMOKE_MENU_FLOW)
#include "menu_flow_shell.inc"
#include "menu_flow_smoke.inc"
#else
#error Select an audio, presentation or menu-flow diagnostic.
#endif

int main(void)
{
  int frame;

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
#if defined(JAZZ_SMOKE_AUDIO)
  _check_sfx_original_ring();
  _check_music_worker();
#elif defined(JAZZ_SMOKE_MENU_FLOW)
  menu_flow_smoke_check();
#else
  storage_smoke_check(_present);
  ending_smoke_check(_present);
#endif
  MusicStop();
  gGame.state = GS_HISCORES;
  _require(StateEnter() >= 0, "high-score display load");
  for(frame = 0; frame < 8; frame++)
    {
      _present_scene();
      _present();
    }
#if defined(JAZZ_SMOKE_AUDIO)
  kprintf("JAZZ SMOKE PASS: original SFX ring, stereo DAC and real music worker ownership\n");
#elif defined(JAZZ_SMOKE_MENU_CAMPAIGN)
  kprintf("JAZZ SMOKE PASS: production menu campaign, save and setup\n");
#elif defined(JAZZ_SMOKE_MENU_SCENES)
  kprintf("JAZZ SMOKE PASS: production menu attract, score and scene routes\n");
#elif defined(JAZZ_SMOKE_ENDING)
  kprintf("JAZZ SMOKE PASS: visible storage failures and selected episode ending %u\n",
          (u32)JAZZ_SMOKE_ENDING);
#else
  kprintf("JAZZ SMOKE PASS: visible storage failures and complete episode ending timelines\n");
#endif
  for(;;)
    WaitVBL(sVblIOReq, 60);
}
