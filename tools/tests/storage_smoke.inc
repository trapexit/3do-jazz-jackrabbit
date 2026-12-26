// Compile once with JAZZ_SMOKE_MENU_FIXTURE; uses actual NVRAM exhaustion.
#if defined(JAZZ_SMOKE_MENU_FIXTURE)
#include "menu.c"
#include "filefunctions.h"
#include "save_record_smoke.inc"

// 128 records contain only 20KiB of payload and can fit the captured 32KiB volume.
// This bound exceeds that volume even without counting native file headers.
#define STORAGE_FILL_FILES 512
#define STORAGE_FILL_BYTES 160

static
void
_storage_fill_path(char *path_, int index_)
{
  sprintf(path_, "/NVRAM/Jazz Test Fill %d", index_);
}


static
int
_storage_fill(void)
{
  u32 image[(STORAGE_FILL_BYTES / sizeof(u32))];
  char path[64];
  int index;

  memset(image, 0, sizeof(image));
  for(index = 0; index < STORAGE_FILL_FILES; index++)
    {
      _storage_fill_path(path, index);
      if(save_write_record(path, (u8 *)image, sizeof(image)) < 0)
        {
          kprintf("SMOKE NVRAM exhausted after %d records of %d bytes\n",
                  index,
                  STORAGE_FILL_BYTES);
          return index;
        }
    }

  return -1;
}


static
void
_storage_empty(int count_)
{
  char path[64];
  int index;

  // Include the failed creation: the filesystem adapter may have removed it.
  for(index = 0; index <= count_; index++)
    {
      _storage_fill_path(path, index);
      DeleteFile(path);
    }
}


static
void
_storage_require(int condition_, const char *label_)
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
_storage_menu_failure(GameState state_, void (*present_)(void))
{
  gGame.state = state_;
  gGame.padPressed = ControlB;
  if(state_ == GS_SETUP)
    SetupMenuUpdate();
  else
    GameOptionsUpdate();
  _storage_require((gGame.state == state_) && g_MENU_PERSIST_FAILED,
                   "settings write failure remains on the owning screen");
  gGame.padPressed = ControlA;
  _update_persist_error();
  present_();
  _storage_require((gGame.state == state_) && g_MENU_PERSIST_FAILED,
                   "failed settings retry remains visible");
  gGame.padPressed = ControlB;
  _update_persist_error();
  _storage_require((gGame.state == state_) && !g_MENU_PERSIST_FAILED,
                   "cancel returns to settings without claiming persistence");
}


static
void
_storage_invalid_volumes(const SaveData *previous_)
{
  gSave = *previous_;
  _storage_require(_smoke_write_invalid_setting(14, 101) >= 0,
                   "install checksummed invalid music through decoder-only fixture");
  _storage_require((SaveLoad() < 0) &&
                   (gSave.settings.musicVol == 100) && (gSave.settings.sfxVol == 100),
                   "out-of-range saved music rejected before settings publication");

  gSave = *previous_;
  _storage_require(_smoke_write_invalid_setting(15, 255) >= 0,
                   "install checksummed invalid effects through decoder-only fixture");
  _storage_require((SaveLoad() < 0) &&
                   (gSave.settings.musicVol == 100) && (gSave.settings.sfxVol == 100),
                   "out-of-range saved effects rejected before settings publication");
  gSave = *previous_;
}


void
storage_smoke_check(void (*present_)(void))
{
  SaveData previous = gSave;
  SaveData persisted;
  const char *settings_a = SAVE_FILE_NAME "A";
  const char *settings_b = SAVE_FILE_NAME "B";
  int count;
  int episode;
  int volume;

  // The harness supplies a disposable NVRAM image, never the user's profile.
  DeleteFile(SAVE_FILE_NAME);
  DeleteFile((char *)settings_a);
  DeleteFile((char *)settings_b);
  _storage_invalid_volumes(&previous);
  _storage_require(SavePersist() >= 0, "settings fixture baseline persists");
  // The third write leaves current A and older B; only B may be sacrificed.
  _storage_require(DeleteFile((char *)settings_b) >= 0,
                   "remove older settings bank before fill");
  count = _storage_fill();
  _storage_require(count >= 0, "real NVRAM reaches a write allocation failure");
  gGame.state = GS_SETUP;
  _storage_require(SetupMenuEnter() >= 0, "setup opens with full NVRAM");
  persisted = gSave;
  volume = ((gSave.settings.musicVol == 0) ? 10 : 0);
  gSave.settings.musicVol = volume;
  _storage_menu_failure(GS_SETUP, present_);
  _storage_require(gSave.settings.musicVol == volume, "failed settings retain RAM values");
  _storage_require((SaveLoad() >= 0) &&
                   (memcmp(&gSave, &persisted, sizeof(gSave)) == 0),
                   "failed new-bank allocation preserves current settings readback");
  gSave = persisted;
  gSave.settings.musicVol = volume;
  gGame.padPressed = ControlB;
  SetupMenuUpdate();
  gGame.padPressed = ControlC;
  _update_persist_error();
  _storage_require(gGame.state == g_MENU_RETURN,
                   "continue without saving is an explicit acknowledgement");
  SetupMenuExit();
  gGame.state = GS_GAMEOPTIONS;
  _storage_require(GameOptionsEnter() >= 0, "game options opens with full NVRAM");
  _storage_menu_failure(GS_GAMEOPTIONS, present_);
  GameOptionsExit();
  MenuBeginScore(0, 2000000000, 1);
  _storage_require(gGame.state == GS_NAMEENTRY, "episode record qualifies with full NVRAM");
  _storage_require(NameEntryEnter() >= 0, "score editor opens with full NVRAM");
  memcpy(g_MENU_INITIALS, "TESTING", SAVE_NAME_LEN);
  gGame.padPressed = ControlA;
  NameEntryUpdate();
  _storage_require((gGame.state == GS_NAMEENTRY) && g_MENU_PERSIST_FAILED &&
                   (strcmp(gSave.hiscores[0].name, "TESTING") == 0),
                   "failed high-score save preserves entered score and name");
  gGame.padPressed = ControlA;
  NameEntryUpdate();
  present_();
  for(episode = 1; episode < SAVE_HISCORE_SLOTS; episode++)
    _storage_require(memcmp(&gSave.hiscores[episode], &previous.hiscores[episode],
                            sizeof(gSave.hiscores[episode])) == 0,
                     "failed save and retries never modify another episode record");
  gGame.padPressed = ControlB;
  NameEntryUpdate();
  _storage_require((gGame.state == GS_NAMEENTRY) &&
                   (strcmp(g_MENU_INITIALS, "TESTING") == 0) &&
                   (gSave.hiscores[0].score == previous.hiscores[0].score),
                   "cancel save preserves initials and rolls back only pending insertion");
  gGame.padPressed = ControlA;
  NameEntryUpdate();
  _storage_empty(count);
  gGame.padPressed = ControlA;
  NameEntryUpdate();
  _storage_require((gGame.state == GS_HISCORES) && !g_MENU_PERSIST_FAILED,
                   "retry after releasing NVRAM completes the consumer transition");
  _storage_require((SaveLoad() >= 0) &&
                   (gSave.hiscores[0].score == 2000000000U) &&
                   (strcmp(gSave.hiscores[0].name, "TESTING") == 0),
                   "successful retry has real filesystem readback");
  NameEntryExit();
  gSave = previous;
  _storage_require(SavePersist() >= 0, "restore fixture settings and score record");
  gGame.padPressed = 0;
  kprintf("SMOKE full NVRAM settings/high-score visible failure retry/cancel PASS\n");
}
#else
void storage_smoke_check(void (*present_)(void));
#endif
