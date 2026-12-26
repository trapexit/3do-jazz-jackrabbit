/*
 * Copyright (c) 2026. 3DO port of Jazz Jackrabbit (DOS).
 *
 * NVRAM persistence for native hiscores/settings and four campaign slots.
 * Settings use a 160-byte version-three payload; slots use 72-byte payloads.
 * All payloads are field-encoded big-endian and protected by payload CRCs.
 * Production writes use A/B envelopes with generations and a second CRC over
 * the envelope metadata and payload. The non-current bank is written, so an
 * allocation, write or EOF failure cannot damage the newest valid generation.
 * Loads select the newest valid bank, fall back to the other valid bank, and
 * only read the legacy base when neither bank is valid. No rename is assumed.
 * The raw record adapters remain available for legacy fixtures; their direct
 * overwrites are not atomic. Only files they create are removed on failure.
 * Cleanup errors are reported without hiding the first operation error.
 * Settings image: magic JJR2, version three, CRC at eight, settings at twelve,
 * ten fixed episode rows at sixteen (score, name[7], zero), seven binding bytes
 * at136, detail at143, colors at144, then zero padding. Row order is1..6/A/B/C/X.
 * Version-two settings are retained; its ranked scores have no episode identity.
 * Original HISCORES stores seven-character Pascal names, not three initials.
 * Campaign images: JJGS, version two, slot identity, size, CRC, name[16],
 * then ten u32 fields in SaveGameSnapshot declaration order.
 *
 */

#include "save.h"

#include "debug.h"
#include "device.h"
#include "filefunctions.h"
#include "filesystem.h"
#include "io.h"
#include "item.h"
#include "mem.h"
#include "operror.h"

#include "assert.h"
#include "string.h"

#define SAVE_FILE_SIZE      160
#define SAVE_VERSION        3
#define SAVE_LEGACY_VERSION 2

/* Byte offsets into the serialized image */
#define SAVE_OFF_MAGIC      0
#define SAVE_OFF_VERSION    4
#define SAVE_OFF_CHECKSUM   8
#define SAVE_OFF_SETTINGS   12
#define SAVE_OFF_HISCORES   16

#define SAVE_ENTRY_BYTES    ((4 + SAVE_NAME_LEN + 1))
#define SAVE_DEFAULT_SCORE   10000   /* shipped table: ten x 10000 */
#define SAVE_OFF_BINDINGS   (SAVE_OFF_HISCORES + (SAVE_HISCORE_SLOTS * SAVE_ENTRY_BYTES))
#define SAVE_OFF_DETAIL     (SAVE_OFF_BINDINGS + SAVE_BINDING_COUNT)
#define SAVE_OFF_COLORS     (SAVE_OFF_DETAIL + 1)

#define SAVE_CRC_INIT       0xFFFFFFFFu
#define SAVE_CRC_POLY       0xEDB88320u

#define SAVE_MAX_IO_BYTES   0x7FFFFFFFu
#define SAVE_SEVERITY_MASK (3u << ERR_SEVERESHIFT)
#define SAVE_MAX_BLOCK_BYTES 2048
#define SAVE_ENVELOPE_VERSION 1
#define SAVE_ENVELOPE_GENERATION_OFFSET 8
#define SAVE_ENVELOPE_SIZE_OFFSET 12
#define SAVE_ENVELOPE_CRC_OFFSET 16
#define SAVE_ENVELOPE_HEADER_BYTES 20
#define SAVE_ENVELOPE_BYTES (SAVE_ENVELOPE_HEADER_BYTES + SAVE_FILE_SIZE)
#define SAVE_GENERATION_HALF_RANGE 0x80000000u
#define SAVE_PATH_BYTES 128
#define SAVE_CRC_BITS 8

typedef struct SaveBank
{
  u32 _generation;
  u8 _payload[SAVE_FILE_SIZE];
  int _present;
  int _valid;
} SaveBank;

 SaveData gSave;
 
 static u8 sFileBytes[SAVE_FILE_SIZE];
static u32 g_ENVELOPE[(SAVE_ENVELOPE_BYTES / sizeof(u32))];
static const char *const kDefaultNames[SAVE_HISCORE_SLOTS] = {
    "ARJAN", "CLIFF", "NICK",  "ROBERT", "TIM",
    "MARK",  "NIGEL", "MIKE",  "CRAIG",  "CLIFFY"
};


void
SaveResetBindings(void)
{
  static const u8 defaults[SAVE_BINDING_COUNT] =
    {
      0,
      1,
      2,
      3,
      4,
      6,
      5
    };
  int i;

  for(i = 0; i < SAVE_BINDING_COUNT; ++i)
    gSave.settings.bindings[i] = defaults[i];
}


static void SaveDefaults(void)
{
    int i;
    const char *name;

    memset(&gSave, 0, sizeof(gSave));
    gSave.settings.musicVol = 100;
    gSave.settings.sfxVol = 100;
    gSave.settings.difficulty = 1;
  SaveResetBindings();

    for (i = 0; i < SAVE_HISCORE_SLOTS; i++)
        {
            gSave.hiscores[i].score = SAVE_DEFAULT_SCORE;
            name = kDefaultNames[i];
            strncpy(gSave.hiscores[i].name, name, SAVE_NAME_LEN);
            gSave.hiscores[i].name[SAVE_NAME_LEN] = '\0';
        }
}

static void SavePutU32(u8 *dst, u32 v)
{
    dst[0] = (u8)((v >> 24) & 0xFFu);
    dst[1] = (u8)((v >> 16) & 0xFFu);
    dst[2] = (u8)((v >> 8) & 0xFFu);
    dst[3] = (u8)(v & 0xFFu);
}

static u32 SaveGetU32(const u8 *src)
{
    return ((((u32)src[0]) << 24) |
            (((u32)src[1]) << 16) |
            (((u32)src[2]) << 8) |
            (u32)src[3]);
}

static u32 SaveChecksum(void)
{
    u32 crc;
    int i;
    int b;

    crc = SAVE_CRC_INIT;
    for (i = SAVE_OFF_SETTINGS; i < SAVE_FILE_SIZE; i++)
        {
            crc ^= (u32)sFileBytes[i];
            for (b = 0; b < 8; b++)
                {
                    crc = ((crc & 1u) ? ((crc >> 1) ^ SAVE_CRC_POLY)
                                      : (crc >> 1));
                }
        }

    return crc;
}

static void SavePack(void)
{
    int i;
    int j;
    int off;

    memset(sFileBytes, 0, sizeof(sFileBytes));
    sFileBytes[SAVE_OFF_MAGIC + 0] = 'J';
    sFileBytes[SAVE_OFF_MAGIC + 1] = 'J';
    sFileBytes[SAVE_OFF_MAGIC + 2] = 'R';
    sFileBytes[SAVE_OFF_MAGIC + 3] = '2';
    sFileBytes[SAVE_OFF_VERSION] = SAVE_VERSION;

    sFileBytes[SAVE_OFF_SETTINGS + 0] = gSave.settings.episode;
    sFileBytes[SAVE_OFF_SETTINGS + 1] = gSave.settings.difficulty;
    sFileBytes[SAVE_OFF_SETTINGS + 2] = gSave.settings.musicVol;
    sFileBytes[SAVE_OFF_SETTINGS + 3] = gSave.settings.sfxVol;
  for(i = 0; i < SAVE_BINDING_COUNT; ++i)
    sFileBytes[(SAVE_OFF_BINDINGS + i)] = gSave.settings.bindings[i];
  sFileBytes[SAVE_OFF_DETAIL] = gSave.settings.detail;
  sFileBytes[SAVE_OFF_COLORS] = gSave.settings.colors;

    for (i = 0; i < SAVE_HISCORE_SLOTS; i++)
        {
            off = SAVE_OFF_HISCORES + (i * SAVE_ENTRY_BYTES);
            SavePutU32(&sFileBytes[off], gSave.hiscores[i].score);
            for (j = 0; j < SAVE_NAME_LEN; j++)
                {
                    sFileBytes[off + 4 + j] = (u8)gSave.hiscores[i].name[j];
                }
        }

    SavePutU32(&sFileBytes[SAVE_OFF_CHECKSUM], SaveChecksum());
}

static
int
_save_settings_valid(const u8 *image_)
{
  int i;

  if((image_[SAVE_OFF_SETTINGS + 0] >= SAVE_HISCORE_SLOTS) ||
     (image_[SAVE_OFF_SETTINGS + 1] >= SAVE_DIFFICULTY_COUNT) ||
     (image_[SAVE_OFF_SETTINGS + 2] > 100) ||
     (image_[SAVE_OFF_SETTINGS + 3] > 100))
    return 0;

  for(i = 0; i < SAVE_BINDING_COUNT; ++i)
    if(image_[SAVE_OFF_BINDINGS + i] >= SAVE_BINDING_BUTTON_COUNT)
      return 0;

  return ((image_[SAVE_OFF_DETAIL] <= 2) && (image_[SAVE_OFF_COLORS] <= 2));
}


/* Returns 0 when the image validates and was copied into gSave, -1
 * otherwise (gSave untouched). */
static int SaveUnpack(void)
{
    int i;
    int j;
    int off;
    if ((sFileBytes[SAVE_OFF_MAGIC + 0] != 'J') ||
        (sFileBytes[SAVE_OFF_MAGIC + 1] != 'J') ||
        (sFileBytes[SAVE_OFF_MAGIC + 2] != 'R') ||
        (sFileBytes[SAVE_OFF_MAGIC + 3] != '2'))
        return -1;

    if((sFileBytes[SAVE_OFF_VERSION] != SAVE_VERSION) &&
       (sFileBytes[SAVE_OFF_VERSION] != SAVE_LEGACY_VERSION))
      return -1;

    if (SaveGetU32(&sFileBytes[SAVE_OFF_CHECKSUM]) != SaveChecksum())
        return -1;

  // Validate every bounded field before publishing any part of the image.
  if(!_save_settings_valid(sFileBytes))
    return -1;


    gSave.settings.episode = sFileBytes[SAVE_OFF_SETTINGS + 0];
    gSave.settings.difficulty = sFileBytes[SAVE_OFF_SETTINGS + 1];
    gSave.settings.musicVol = sFileBytes[SAVE_OFF_SETTINGS + 2];
    gSave.settings.sfxVol = sFileBytes[SAVE_OFF_SETTINGS + 3];
  for(i = 0; i < SAVE_BINDING_COUNT; ++i)
    gSave.settings.bindings[i] = sFileBytes[(SAVE_OFF_BINDINGS + i)];
  gSave.settings.detail = sFileBytes[SAVE_OFF_DETAIL];
  gSave.settings.colors = sFileBytes[SAVE_OFF_COLORS];

  if(sFileBytes[SAVE_OFF_VERSION] == SAVE_LEGACY_VERSION)
    {
      // SaveLoad installed native rows before decoding; preserve user settings,
      // not fabricated episode identities for the old globally sorted records.
      kprintf("save: legacy ranked scores have no episode identity; using native episode defaults\n");
      return 0;
    }

    for (i = 0; i < SAVE_HISCORE_SLOTS; i++)
        {
            off = SAVE_OFF_HISCORES + (i * SAVE_ENTRY_BYTES);
            gSave.hiscores[i].score = SaveGetU32(&sFileBytes[off]);
            for (j = 0; j < SAVE_NAME_LEN; j++)
                {
                    gSave.hiscores[i].name[j] =
                        (char)sFileBytes[off + 4 + j];
                }
            gSave.hiscores[i].name[SAVE_NAME_LEN] = '\0';
        }

    return 0;
}


static
Err
_save_do_io(IOReq        *request_,
            const IOInfo *info_)
{
  Err err;

  assert(request_ != NULL);
  err = DoIO(request_->io.n_Item, info_);
  if(err < 0)
    return err;
  if(request_->io_Error < 0)
    return request_->io_Error;

  return 0;
}


static
Err
_save_status(IOReq      *request_,
             FileStatus *status_)
{
  IOInfo info;
  Err err;

  memset(status_, 0, sizeof(*status_));
  memset(&info, 0, sizeof(info));
  info.ioi_Command = CMD_STATUS;
  info.ioi_Recv.iob_Buffer = status_;
  info.ioi_Recv.iob_Len = sizeof(*status_);
  err = _save_do_io(request_, &info);
  if(err < 0)
    return err;
  /* FileDriverStatus copies the status but does not set io_Actual. */
  if(status_->fs.ds_MaximumStatusSize < sizeof(*status_))
    return IOINCOMPLETE;
  if((status_->fs.ds_DeviceBlockSize == 0) ||
     (status_->fs.ds_DeviceBlockSize > SAVE_MAX_BLOCK_BYTES))
    return BADIOARG;

  return 0;
}


// Only non-block-aligned records need DMA scratch.
static
Err
_save_image_io(IOReq   *request_,
               u8      *image_,
               u32      image_bytes_,
               u8       command_,
               u32      block_size_)
{
  IOInfo info;
  u8 *buffer = image_;
  u32 io_bytes = image_bytes_;
  Err err;

  assert(block_size_ > 0);
  assert(block_size_ <= SAVE_MAX_IO_BYTES);
  assert((command_ == CMD_READ) || (command_ == CMD_WRITE));
  if((image_bytes_ % block_size_) != 0)
    {
      io_bytes = (((image_bytes_ / block_size_) + 1) * block_size_);
      buffer = (u8 *)AllocMem(io_bytes, (MEMTYPE_DMA | MEMTYPE_FILL));
      if(buffer == NULL)
        return NOMEM;
      if(command_ == CMD_WRITE)
        memcpy(buffer, image_, image_bytes_);
    }

  memset(&info, 0, sizeof(info));
  info.ioi_Command = command_;
  if(command_ == CMD_READ)
    {
      info.ioi_Recv.iob_Buffer = buffer;
      info.ioi_Recv.iob_Len = (s32)io_bytes;
    }
  else
    {
      info.ioi_Send.iob_Buffer = buffer;
      info.ioi_Send.iob_Len = (s32)io_bytes;
    }

  err = _save_do_io(request_, &info);
  /* NVRAM writes report completion/errors, not a transferred-byte count. */
  if((err >= 0) && (command_ == CMD_READ) &&
     ((request_->io_Actual < (s32)image_bytes_) ||
      ((u32)request_->io_Actual > io_bytes)))
    err = IOINCOMPLETE;
  if(buffer != image_)
    {
      if((err >= 0) && (command_ == CMD_READ))
        memcpy(image_, buffer, image_bytes_);
      FreeMem(buffer, io_bytes);
    }

  return err;
}


// Release only acquired handles; preserve the first failure, logging cleanup errors.
static
Err
_save_finish(const char *path_,
             Item        file_item_,
             Item        request_item_,
             Err         err_,
             int         created_)
{
  Err cleanup_err;

  if(request_item_ >= 0)
    {
      cleanup_err = DeleteIOReq(request_item_);
      if(cleanup_err < 0)
        {
          PrintfSysErr(cleanup_err);
          if(err_ >= 0)
            err_ = cleanup_err;
        }
    }

  if(file_item_ >= 0)
    {
      cleanup_err = CloseDiskFile(file_item_);
      if(cleanup_err < 0)
        {
          PrintfSysErr(cleanup_err);
          if(err_ >= 0)
            err_ = cleanup_err;
        }
    }

  if((err_ < 0) && created_)
    {
      cleanup_err = DeleteFile((char *)path_);
      if(cleanup_err < 0)
        PrintfSysErr(cleanup_err);
    }

  return err_;
}


static
Item
_save_open_write(const char *path_, int *created_)
{
  Item file_item;
  Err err;
  u32 missing_error;

  *created_ = 0;
  // Portfolio path APIs predate const; they consume, never modify, the path.
  file_item = OpenDiskFile((char *)path_);
  if(file_item >= 0)
    return file_item;

  // Match the filesystem's missing-file code, not its severity or unrelated errors.
  missing_error = (u32)MakeFErr(ER_INFO, ER_C_NSTND, ER_Fs_NoFile);
  if(((u32)file_item & (~SAVE_SEVERITY_MASK)) != missing_error)
    return file_item;
  err = CreateFile((char *)path_);
  if(err < 0)
    return err;
  *created_ = 1;
  return OpenDiskFile((char *)path_);
}


static
Err
_save_write(IOReq *request_, u8 *image_, u32 image_bytes_)
{
  FileStatus status;
  IOInfo info;
  u32 blocks;
  Err err;

  err = _save_status(request_, &status);
  if(err < 0)
    return err;

  blocks = (image_bytes_ / status.fs.ds_DeviceBlockSize);
  if((image_bytes_ % status.fs.ds_DeviceBlockSize) != 0)
    blocks++;
  if(status.fs.ds_DeviceBlockCount < blocks)
    {
      memset(&info, 0, sizeof(info));
      info.ioi_Command = FILECMD_ALLOCBLOCKS;
      info.ioi_Offset = (s32)(blocks - status.fs.ds_DeviceBlockCount);
      err = _save_do_io(request_, &info);
      if(err < 0)
        return err;
    }

  err = _save_image_io(request_,
                       image_,
                       image_bytes_,
                       CMD_WRITE,
                       status.fs.ds_DeviceBlockSize);
  if(err < 0)
    return err;

  memset(&info, 0, sizeof(info));
  info.ioi_Command = FILECMD_SETEOF;
  info.ioi_Offset = (s32)image_bytes_;
  return _save_do_io(request_, &info);
}


static
int
_save_is_missing(Err err_)
{
  u32 missing_error = (u32)MakeFErr(ER_INFO, ER_C_NSTND, ER_Fs_NoFile);

  return (((u32)err_ & (~SAVE_SEVERITY_MASK)) == missing_error);
}


static
Err
_save_bank_path(char *path_, const char *base_, char bank_)
{
  u32 length = (u32)strlen(base_);

  if((length + 2U) > SAVE_PATH_BYTES)
    return BADIOARG;
  memcpy(path_, base_, length);
  path_[length] = bank_;
  path_[(length + 1U)] = '\0';
  return 0;
}


static
u32
_save_envelope_crc(const u8 *envelope_, u32 payload_bytes_)
{
  u32 crc = SAVE_CRC_INIT;
  u32 index;
  u32 bit;

  for(index = 0; index < SAVE_ENVELOPE_CRC_OFFSET; index++)
    {
      crc ^= (u32)envelope_[index];
      for(bit = 0; bit < SAVE_CRC_BITS; bit++)
        crc = ((crc & 1U) != 0) ? ((crc >> 1) ^ SAVE_CRC_POLY) : (crc >> 1);
    }

  for(index = 0; index < payload_bytes_; index++)
    {
      crc ^= (u32)envelope_[(SAVE_ENVELOPE_HEADER_BYTES + index)];
      for(bit = 0; bit < SAVE_CRC_BITS; bit++)
        crc = ((crc & 1U) != 0) ? ((crc >> 1) ^ SAVE_CRC_POLY) : (crc >> 1);
    }

  return crc;
}


static
Err
_save_inspect_bank(const char *path_, SaveBank *bank_, u32 payload_bytes_)
{
  u8 *envelope = (u8 *)g_ENVELOPE;
  Err err;

  bank_->_present = 1;
  bank_->_valid = 0;
  bank_->_generation = 0;
  err = save_read_record(path_,
                         envelope,
                         (SAVE_ENVELOPE_HEADER_BYTES + payload_bytes_));
  if(_save_is_missing(err))
    {
      bank_->_present = 0;
      return 0;
    }

  // A short or partial journal is an occupied corrupt bank, never an empty one.
  if(err == IOINCOMPLETE)
    return 0;
  if(err < 0)
    return err;

  if((memcmp(envelope, "JJAB", 4) != 0) ||
     (envelope[4] != SAVE_ENVELOPE_VERSION) ||
     (envelope[5] != 0) || (envelope[6] != 0) || (envelope[7] != 0) ||
     (SaveGetU32(&envelope[SAVE_ENVELOPE_SIZE_OFFSET]) != payload_bytes_) ||
     (SaveGetU32(&envelope[SAVE_ENVELOPE_CRC_OFFSET]) !=
      _save_envelope_crc(envelope, payload_bytes_)))
    return 0;

  bank_->_generation = SaveGetU32(&envelope[SAVE_ENVELOPE_GENERATION_OFFSET]);
  memcpy(bank_->_payload, &envelope[SAVE_ENVELOPE_HEADER_BYTES], payload_bytes_);
  bank_->_valid = 1;
  return 0;
}


static
int
_save_newest_bank(const SaveBank *bank_a_, const SaveBank *bank_b_)
{
  u32 difference;

  if(!bank_a_->_valid)
    return bank_b_->_valid ? 1 : -1;
  if(!bank_b_->_valid)
    return 0;

  difference = (u32)(bank_b_->_generation - bank_a_->_generation);
  if((difference != 0) && (difference < SAVE_GENERATION_HALF_RANGE))
    return 1;

  return 0;
}


Err
SaveLoad(void)
{
  Err err;

  SaveDefaults();
  memset(sFileBytes, 0, sizeof(sFileBytes));
  err = save_read_protected_record(SAVE_FILE_NAME, sFileBytes, SAVE_FILE_SIZE);
  if(err < 0)
    {
      kprintf("save: NVRAM read failed, using defaults\n");
      PrintfSysErr(err);
      return err;
    }

  if(SaveUnpack() < 0)
    {
      kprintf("save: bad magic/version/checksum/settings, using defaults\n");
      return -1;
    }

  return 0;
}


Err
SavePersist(void)
{
  Err err;

  SavePack();
  if(!_save_settings_valid(sFileBytes))
    {
      kprintf("save: invalid settings were not persisted\n");
      return BADIOARG;
    }
  err = save_write_protected_record(SAVE_FILE_NAME, sFileBytes, SAVE_FILE_SIZE);
  if(err < 0)
    {
      kprintf("save: NVRAM persist failed\n");
      PrintfSysErr(err);
    }

  return err;
}

int
SaveHiScore(int episode_)
{
  if((episode_ < 0) || (episode_ >= SAVE_HISCORE_SLOTS))
    return -1;
  return (int)gSave.hiscores[episode_].score;
}


int
SaveScoreQualifies(int episode_, int score_)
{
  assert((episode_ >= 0) && (episode_ < SAVE_HISCORE_SLOTS));
  return ((score_ >= 0) && (score_ > (int)gSave.hiscores[episode_].score));
}


void
SaveSubmitScore(int episode_, int score_, const char *name_)
{
  int character;
  int ended = (name_ == NULL);
  SaveHiScoreEntry *entry;

  assert((episode_ >= 0) && (episode_ < SAVE_HISCORE_SLOTS));
  if(!SaveScoreQualifies(episode_, score_))
    return;
  entry = &gSave.hiscores[episode_];
  entry->score = (u32)score_;
  for(character = 0; character < SAVE_NAME_LEN; character++)
    {
      if(!ended && (name_[character] == '\0'))
        ended = 1;
      entry->name[character] = ended ? '\0' : name_[character];
    }

  entry->name[SAVE_NAME_LEN] = '\0';
}

u8
SaveLastEpisode(void)
{
  return gSave.settings.episode;
}


void
SaveSetEpisode(u8 episode_)
{
  assert(episode_ < SAVE_HISCORE_SLOTS);
  gSave.settings.episode = episode_;
}


void
SaveSetDifficulty(u8 difficulty_)
{
  assert(difficulty_ < SAVE_DIFFICULTY_COUNT);
  gSave.settings.difficulty = difficulty_;
}


// Shared record adapter owns file/request cleanup; no runtime state is serialized.
Err
save_read_record(const char *path_, u8 *image_, u32 image_bytes_)
{
  Item file_item;
  Item request_item;
  FileStatus status;
  IOReq *request;
  Err err = BADITEM;

  assert(path_ != NULL);
  assert(image_ != NULL);
  assert((image_bytes_ > 0) && (image_bytes_ <= SAVE_MAX_IO_BYTES));
  file_item = OpenDiskFile((char *)path_);
  if(file_item < 0)
    return file_item;

  request_item = CreateIOReq(NULL, 0, file_item, 0);
  if(request_item < 0)
    return _save_finish(path_, file_item, -1, request_item, 0);

  request = (IOReq *)LookupItem(request_item);
  if(request != NULL)
    {
      err = _save_status(request, &status);
      if((err >= 0) && (status.fs_ByteCount != image_bytes_))
        err = IOINCOMPLETE;
      if(err >= 0)
        err = _save_image_io(request,
                             image_,
                             image_bytes_,
                             CMD_READ,
                             status.fs.ds_DeviceBlockSize);
    }

  return _save_finish(path_, file_item, request_item, err, 0);
}


Err
save_write_record(const char *path_, u8 *image_, u32 image_bytes_)
{
  Item file_item;
  Item request_item;
  IOReq *request;
  int created;
  Err err = BADITEM;

  assert(path_ != NULL);
  assert(image_ != NULL);
  assert((image_bytes_ > 0) && (image_bytes_ <= SAVE_MAX_IO_BYTES));
  file_item = _save_open_write(path_, &created);
  if(file_item < 0)
    return _save_finish(path_, -1, -1, file_item, created);

  request_item = CreateIOReq(NULL, 0, file_item, 0);
  if(request_item < 0)
    return _save_finish(path_, file_item, -1, request_item, created);

  request = (IOReq *)LookupItem(request_item);
  if(request != NULL)
    err = _save_write(request, image_, image_bytes_);

  return _save_finish(path_, file_item, request_item, err, created);
}


Err
save_read_protected_record(const char *path_, u8 *image_, u32 image_bytes_)
{
  SaveBank bank_a;
  SaveBank bank_b;
  char path_a[SAVE_PATH_BYTES];
  char path_b[SAVE_PATH_BYTES];
  int newest;
  Err err;

  assert(path_ != NULL);
  assert(image_ != NULL);
  assert((image_bytes_ > 0) && (image_bytes_ <= SAVE_FILE_SIZE));
  err = _save_bank_path(path_a, path_, 'A');
  if(err < 0)
    return err;
  err = _save_bank_path(path_b, path_, 'B');
  if(err < 0)
    return err;

  err = _save_inspect_bank(path_a, &bank_a, image_bytes_);
  if(err < 0)
    return err;
  err = _save_inspect_bank(path_b, &bank_b, image_bytes_);
  if(err < 0)
    return err;

  newest = _save_newest_bank(&bank_a, &bank_b);
  if(newest == 0)
    {
      memcpy(image_, bank_a._payload, image_bytes_);
      return 0;
    }

  if(newest == 1)
    {
      memcpy(image_, bank_b._payload, image_bytes_);
      return 0;
    }

  err = save_read_record(path_, image_, image_bytes_);
  if((err >= 0) || !_save_is_missing(err))
    return err;
  if(bank_a._present || bank_b._present)
    return IOINCOMPLETE;

  return err;
}


Err
save_write_protected_record(const char *path_, u8 *image_, u32 image_bytes_)
{
  SaveBank bank_a;
  SaveBank bank_b;
  char path_a[SAVE_PATH_BYTES];
  char path_b[SAVE_PATH_BYTES];
  u8 *envelope = (u8 *)g_ENVELOPE;
  const char *target;
  u32 generation;
  u32 envelope_bytes = (SAVE_ENVELOPE_HEADER_BYTES + image_bytes_);
  int newest;
  Err err;

  assert(path_ != NULL);
  assert(image_ != NULL);
  assert((image_bytes_ > 0) && (image_bytes_ <= SAVE_FILE_SIZE));
  err = _save_bank_path(path_a, path_, 'A');
  if(err < 0)
    return err;
  err = _save_bank_path(path_b, path_, 'B');
  if(err < 0)
    return err;

  err = _save_inspect_bank(path_a, &bank_a, image_bytes_);
  if(err < 0)
    return err;
  err = _save_inspect_bank(path_b, &bank_b, image_bytes_);
  if(err < 0)
    return err;

  newest = _save_newest_bank(&bank_a, &bank_b);
  target = path_a;
  generation = 1U;
  if(newest == 0)
    {
      target = path_b;
      generation = (bank_a._generation + 1U);
    }
  else if(newest == 1)
    {
      generation = (bank_b._generation + 1U);
    }

  memset(envelope, 0, envelope_bytes);
  memcpy(envelope, "JJAB", 4);
  envelope[4] = SAVE_ENVELOPE_VERSION;
  SavePutU32(&envelope[SAVE_ENVELOPE_GENERATION_OFFSET], generation);
  SavePutU32(&envelope[SAVE_ENVELOPE_SIZE_OFFSET], image_bytes_);
  memcpy(&envelope[SAVE_ENVELOPE_HEADER_BYTES], image_, image_bytes_);
  SavePutU32(&envelope[SAVE_ENVELOPE_CRC_OFFSET],
             _save_envelope_crc(envelope, image_bytes_));
  return save_write_record(target, envelope, envelope_bytes);
}
