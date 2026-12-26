// Indexed raster and bounded actor/cache oracles own independent fixture lifetimes.
// Keep production reservations; no live level assets share these borrowed images.
#include "string.h"
#define main jazz_application_main
#include "../../src/main.c"
#undef main
#include "../../src/level.c"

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


#if defined(JAZZ_SMOKE_WORLD_DELIVERY)
#include "world_delivery_smoke.inc"
#else
#include "hud_codec_smoke.inc"
#include "native_nibble_smoke.inc"
#endif


static
void
_init_raster_smoke(void)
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
#if !defined(JAZZ_SMOKE_WORLD_DELIVERY)
  // Actor, codec and full-history oracles borrow the atlas before gameplay owns it.
  _hud_fixture_prepublication();
#endif
  FontInit();
#if !defined(JAZZ_SMOKE_WORLD_DELIVERY)
  _hud_fixture_identity();
#endif
  _require(MusicInit() >= 0, "music init");
  SaveLoad();
  kprintf("SMOKE boot loaded-score=%d\n", SaveHiScore(0));
  MenuRestoreSelection(0, 1);
  gGame.state = GS_LEVEL;
  g_RESIDENT_GAME = GS_LEVEL;
}


int
main(int argc_, char **argv_)
{
  int i;

  (void)argc_;
  (void)argv_;
  _init_raster_smoke();
#if defined(JAZZ_SMOKE_WORLD_DELIVERY)
  _native_world_delivery_smoke();
#else
  // Each oracle serially borrows atlas and screen before any scene owns them.
  _native_world_actor_smoke();
  _native_nibble_smoke();
#endif
  MusicStop();
  for(i = 0; i < 3; i++)
    {
#if defined(JAZZ_SMOKE_WORLD_DELIVERY)
      kprintf("JAZZ SMOKE PASS: held WORLD packets and ordered glyph retirement\n");
#else
      kprintf("JAZZ SMOKE PASS: indexed raster primitive full physical history and RGB555\n");
#endif
      WaitVBL(sVblIOReq, 1);
    }

  for(;;)
    WaitVBL(sVblIOReq, 60);
}
