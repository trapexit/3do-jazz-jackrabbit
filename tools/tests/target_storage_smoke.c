// Exercise production NVRAM reads and writes across independent Opera launches.
// The host corrupts the private save image after the seeding launch exits.
#include "save.h"

#include "debug.h"
#include "filesystem.h"
#include "operror.h"
#include "task.h"

#include "string.h"

typedef enum JournalSample
{
  JournalSample_OLDER = 1,
  JournalSample_NEWEST,
  JournalSample_REPAIRED
} JournalSample;

enum
  {
    JOURNAL_SLOT = 0,
    JOURNAL_SCORE_BASE = 41000,
    JOURNAL_EPISODE_BASE = 3,
    JOURNAL_MUSIC_BASE = 70,
    JOURNAL_SFX_BASE = 60,
    JOURNAL_CHECKPOINT_X = 128,
    JOURNAL_CHECKPOINT_Y = 256,
    JOURNAL_TILE_PIXELS = 32
  };

static const char *const g_SAMPLE_NAMES[] =
  {
    "OLDER",
    "NEWEST",
    "REPAIR"
  };


static
void
_idle(void)
{
  // No further guest I/O before Opera unloads and persists the image.
  for(;;)
    WaitSignal(SIGF_IODONE);
}


static
void
_require(int condition_, const char *label_)
{
  if(condition_)
    return;

  kprintf("JAZZ SMOKE FAIL: %s\n", label_);
  _idle();
}


static
void
_make_settings(SaveSettings *settings_, JournalSample sample_)
{
  u32 binding;

  settings_->episode = (u8)(JOURNAL_EPISODE_BASE + sample_);
  settings_->difficulty = (u8)sample_;
  settings_->musicVol = (u8)(JOURNAL_MUSIC_BASE + sample_);
  settings_->sfxVol = (u8)(JOURNAL_SFX_BASE + sample_);
  for(binding = 0; binding < SAVE_BINDING_COUNT; binding++)
    settings_->bindings[binding] = (u8)((binding + (u32)sample_) % SAVE_BINDING_BUTTON_COUNT);

  settings_->detail = (u8)(sample_ - JournalSample_OLDER);
  settings_->colors = (u8)(JournalSample_REPAIRED - sample_);
}


static
void
_make_snapshot(SaveGameSnapshot *snapshot_, JournalSample sample_)
{
  snapshot_->level_index = 0;
  snapshot_->level_part = 0;
  snapshot_->world_id = 0;
  snapshot_->difficulty = (u32)sample_;
  snapshot_->checkpoint_x = (JOURNAL_CHECKPOINT_X + ((u32)sample_ * JOURNAL_TILE_PIXELS));
  snapshot_->checkpoint_y = JOURNAL_CHECKPOINT_Y;
  snapshot_->episode = (JOURNAL_EPISODE_BASE + (u32)sample_);
  snapshot_->world_number = (u32)sample_;
  snapshot_->bonus_map = (u32)sample_;
  snapshot_->cheated = (sample_ == JournalSample_NEWEST);
}


static
void
_write_sample(JournalSample sample_)
{
  SaveGameSnapshot snapshot;
  const char *name = g_SAMPLE_NAMES[(sample_ - JournalSample_OLDER)];
  Err err;
  SaveGameStatus status;

  _make_settings(&gSave.settings, sample_);
  SaveSubmitScore(0, (JOURNAL_SCORE_BASE + sample_), name);
  err = SavePersist();
  _require(err >= 0, "write settings and score journal");
  _make_snapshot(&snapshot, sample_);
  status = SaveGameWrite(JOURNAL_SLOT, name, &snapshot);
  _require(status == SaveGameStatus_OK, "write campaign journal");
}


static
void
_check_sample(const SaveGameInfo *info_, JournalSample sample_)
{
  SaveSettings settings;
  SaveGameSnapshot expected;
  SaveGameSnapshot restored;
  const char *name = g_SAMPLE_NAMES[(sample_ - JournalSample_OLDER)];
  SaveGameStatus status;

  _make_settings(&settings, sample_);
  // ARMCC pads this byte-only type; only serialized settings are compared.
  _require((gSave.settings.episode == settings.episode) &&
           (gSave.settings.difficulty == settings.difficulty) &&
           (gSave.settings.musicVol == settings.musicVol) &&
           (gSave.settings.sfxVol == settings.sfxVol) &&
           (gSave.settings.detail == settings.detail) &&
           (gSave.settings.colors == settings.colors) &&
           (memcmp(gSave.settings.bindings, settings.bindings, SAVE_BINDING_COUNT) == 0),
           "cold settings load restores every expected setting");
  _require((SaveHiScore(0) == (JOURNAL_SCORE_BASE + sample_)) &&
           (strcmp(gSave.hiscores[0].name, name) == 0),
           "cold settings load restores the expected episode record");
  _make_snapshot(&expected, sample_);
  _require(info_->occupied && (strcmp(info_->name, name) == 0) &&
           (memcmp(&info_->snapshot, &expected, sizeof(expected)) == 0),
           "cold campaign listing restores the expected slot name and snapshot");
  status = SaveGameRead(JOURNAL_SLOT, &restored);
  _require((status == SaveGameStatus_OK) && (memcmp(&restored, &expected, sizeof(expected)) == 0),
           "cold campaign read restores the expected snapshot");
}


int
main(void)
{
  Err settings_status = SaveLoad();
  SaveGameInfo slot;
  SaveGameStatus status = SaveGameSlotInfo(JOURNAL_SLOT, &slot);
  const char *phase;
  u32 severity_mask = (3U << ERR_SEVERESHIFT);
  u32 missing = (u32)MakeFErr(ER_INFO, ER_C_NSTND, ER_Fs_NoFile);

  kprintf("SMOKE boot loaded-score=%d\n", SaveHiScore(0));
  if(status == SaveGameStatus_EMPTY)
    {
      _require(((u32)settings_status & (~severity_mask)) == missing,
               "seeding requires blank settings and campaign records");
      _write_sample(JournalSample_OLDER);
      _write_sample(JournalSample_NEWEST);
      phase = "seeded";
    }
  else
    {
      _require((settings_status >= 0) && (status == SaveGameStatus_OK),
               "settings and campaign are both readable on cold boot");
      if(strcmp(slot.name, g_SAMPLE_NAMES[0]) == 0)
        {
          _check_sample(&slot, JournalSample_OLDER);
          _write_sample(JournalSample_REPAIRED);
          phase = "fallback-replaced";
        }
      else
        {
          _check_sample(&slot, JournalSample_REPAIRED);
          phase = "replacement-retained";
        }
    }

  kprintf("SMOKE storage phase=%s\n", phase);
  kprintf("JAZZ SMOKE PASS: cold settings and campaign journal\n");
  _idle();
  return 0;
}
