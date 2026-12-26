/* Copyright (c) 2026. Native Jazz Jackrabbit NVRAM records. */
#ifndef JAZZ_SAVE_H
#define JAZZ_SAVE_H
#include "types.h"

#define SAVE_HISCORE_SLOTS 10
#define SAVE_NAME_LEN 7
#define SAVE_FILE_NAME "/NVRAM/Jazz Jackrabbit Settings"
#define SAVE_DIFFICULTY_COUNT 4
#define SAVE_GAME_SLOTS 4
#define SAVE_GAME_NAME_LEN 16
#define SAVE_BINDING_COUNT 7
#define SAVE_BINDING_BUTTON_COUNT 7

// Ten fixed episode records, ordered1..6/A/B/C/X, never globally ranked.
// Native HISCORES uses a Pascal string in eight bytes (seven characters).
typedef struct SaveHiScoreEntry
{
  u32 score;
  char name[(SAVE_NAME_LEN + 1)];
} SaveHiScoreEntry;

// Episode ranges0..9 and difficulty ranges0..3. Bindings index
// LEFT/RIGHT/UP/DOWN/JUMP/FIRE/SPECIAL, with physical sources
// LEFT/RIGHT/UP/DOWN/A/B/C. Duplicates are allowed; detail/colors range 0..2.
typedef struct SaveSettings
{
  u8 episode;
  u8 difficulty;
  u8 musicVol;
  u8 sfxVol;
  u8 bindings[SAVE_BINDING_COUNT];
  u8 detail;
  u8 colors;
} SaveSettings;

typedef struct SaveData
{
  SaveSettings settings;
  SaveHiScoreEntry hiscores[SAVE_HISCORE_SLOTS];
} SaveData;

// FILE0001.EXE 4:12d6 writes nine native campaign values, not a scene image.
// 4:1662 reloads the level at its saved checkpoint: lives=3, score=0, full
// energy, fresh ammunition/abilities/time/grid/events/hostiles. No pointers,
// asset owners, velocity, health, inventory, elapsed time or actor state belong
// in this record. level_index identifies the matching native 3DO scene asset.
// Checkpoint coordinates are native port feet/center pixels, not 16.16; the
// DOS quarter-pixel X and top Y convert to ((X * 4) + 16), (Y + 32).
// world_id/level_part identify LEVEL<part>.<world>; world_number is the HUD
// world counter; bonus_map is native e44a, advanced only by a won bonus; cheated
// is the original e216 flag. Restore these before actors resume after loading.
typedef struct SaveGameSnapshot
{
  u32 level_index;
  u32 level_part;
  u32 world_id;
  u32 difficulty;
  u32 checkpoint_x;
  u32 checkpoint_y;
  u32 episode;
  u32 world_number;
  u32 bonus_map;
  u32 cheated;
} SaveGameSnapshot;

typedef enum SaveGameStatus
{
  SaveGameStatus_OK = 0,
  SaveGameStatus_EMPTY,
  SaveGameStatus_CORRUPT,
  SaveGameStatus_NO_SPACE,
  SaveGameStatus_IO_ERROR,
  SaveGameStatus_INVALID
} SaveGameStatus;

typedef struct SaveGameInfo
{
  int occupied;
  char name[(SAVE_GAME_NAME_LEN + 1)];
  SaveGameSnapshot snapshot;
} SaveGameInfo;

extern SaveData gSave;

// Version3 keeps version2's settings/row offsets and all campaign-slot formats.
// Valid version2 settings survive; globally ranked scores have no episode
// identity and become native defaults in RAM only. Load never rewrites NVRAM.
Err SaveLoad(void);
// Production writes alternate A/B generations. A failed write preserves the
// newest valid generation; loads fall back to the other valid bank or legacy.
Err SavePersist(void);
// Episode is the original fixed row0..9; invalid identities are programmer errors.
int SaveScoreQualifies(int episode_, int score_);
int SaveHiScore(int episode_);
// Replace only this episode's record. At most seven NUL-terminated characters.
void SaveSubmitScore(int episode_, int score_, const char *name_);
// Last validated/restored normal episode; setters accept only bounded ranges.
u8 SaveLastEpisode(void);
void SaveSetEpisode(u8 episode_);
void SaveSetDifficulty(u8 difficulty_);
// Restore only the seven bindings to the native 3DO defaults; does not persist.
void SaveResetBindings(void);

// Slots are zero based, four exactly. Only a missing file is EMPTY; corrupt,
// unavailable/full NVRAM and I/O failures are distinct recoverable errors.
// SlotInfo always initializes info; occupied remains true for corrupt files.
SaveGameStatus SaveGameSlotInfo(int slot_, SaveGameInfo *info_);
// Active simulation must be frozen while the caller captures and writes.
// A failed protected write leaves the newest valid campaign generation intact.
// Names accept native letters/digits/spaces, at most sixteen characters;
// lowercase is stored uppercase. Empty names are valid, as in the DOS editor.
SaveGameStatus SaveGameWrite(int slot_,
                             const char *name_,
                             const SaveGameSnapshot *snapshot_);
// Leaves snapshot untouched on error. Queue target scene entry, then apply
// the native restart/checkpoint policy after required assets have loaded.
SaveGameStatus SaveGameRead(int slot_, SaveGameSnapshot *snapshot_);
const char *SaveGameErrorText(SaveGameStatus status_);

// Shared filesystem adapter for the settings and campaign record owners.
// Buffers are caller-owned, word aligned, and image_bytes is the exact EOF.
// Native NVRAM writes report errors/completion, not a byte count.
// An incomplete/wrong-length read returns IOINCOMPLETE, never success.
// These raw fixtures intentionally do not provide overwrite protection.
Err save_read_record(const char *path_, u8 *image_, u32 image_bytes_);
Err save_write_record(const char *path_, u8 *image_, u32 image_bytes_);

// Protected records use <path>A/<path>B envelopes with CRC-covered metadata,
// modulo-u32 generations, and at most 160 payload bytes. image_bytes is the
// exact payload length. Reads select the newest valid bank, then fall back to
// the unchanged legacy base only when no valid bank exists. Invalid occupied
// banks without legacy return IOINCOMPLETE.
Err save_read_protected_record(const char *path_, u8 *image_, u32 image_bytes_);
Err save_write_protected_record(const char *path_, u8 *image_, u32 image_bytes_);

#endif
