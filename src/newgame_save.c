// Native DOS campaign saves restart a freshly loaded scene at the saved checkpoint.
// This owner encodes records explicitly; save.c owns filesystem Items and block I/O.
#include "save.h"

#include "debug.h"
#include "filesystem.h"
#include "io.h"
#include "operror.h"

#include "assert.h"
#include "string.h"

enum
  {
    GAME_RECORD_BYTES = 72,
    GAME_VERSION = 2,
    GAME_NAME_OFFSET = 16,
    GAME_STATE_OFFSET = 32,
    GAME_CHECKSUM_OFFSET = 12,
    GAME_SCENE_COUNT = 79,
    GAME_EPISODE_COUNT = 10,
    GAME_MAX_WORLD = 52,
    GAME_MAX_LEVEL_PART = 7,
    GAME_MAX_DIFFICULTY = 3,
    GAME_MAX_NATIVE_WORD = 65535,
    GAME_CHECKPOINT_X_MIN = 16,
    GAME_CHECKPOINT_Y_MIN = 32,
    GAME_CHECKPOINT_X_MAX = 8208,
    GAME_CHECKPOINT_Y_MAX = 2080,
    GAME_CRC_BITS = 8
  };

#define GAME_CRC_INIT 0xFFFFFFFFU
#define GAME_CRC_POLY 0xEDB88320U
#define GAME_SEVERITY_MASK (3U << ERR_SEVERESHIFT)

// Single-threaded, synchronous menu I/O; reused 72-byte, word-aligned scratch.
static u32 g_IMAGE[(GAME_RECORD_BYTES / sizeof(u32))];
static const char *const g_PATHS[SAVE_GAME_SLOTS] =
  {
    "/NVRAM/Jazz Jackrabbit Save 0",
    "/NVRAM/Jazz Jackrabbit Save 1",
    "/NVRAM/Jazz Jackrabbit Save 2",
    "/NVRAM/Jazz Jackrabbit Save 3"
  };

static
SaveGameStatus
_read_image(int slot_);
static
void
_unpack_snapshot(SaveGameSnapshot *snapshot_, const u8 *image_);
static
int
_is_valid_snapshot(const SaveGameSnapshot *snapshot_);
static
int
_pack_name(u8 *image_, const char *name_);
static
void
_put_u32(u8 *target_, u32 value_);
static
void
_pack_snapshot(u8 *image_, const SaveGameSnapshot *snapshot_);
static
u32
_checksum(const u8 *image_);
static
SaveGameStatus
_io_status(Err err_);
static
SaveGameStatus
_validate_image(const u8 *image_, int slot_);
static
u32
_get_u32(const u8 *source_);
static
int
_has_fs_error(Err err_, u32 code_);

SaveGameStatus
SaveGameSlotInfo(int slot_, SaveGameInfo *info_)
{
  SaveGameStatus status;
  u32 length = SAVE_GAME_NAME_LEN;
  const u8 *image = (const u8 *)g_IMAGE;

  if(info_ == NULL)
    return SaveGameStatus_INVALID;
  memset(info_, 0, sizeof(*info_));
  if((slot_ < 0) || (slot_ >= SAVE_GAME_SLOTS))
    return SaveGameStatus_INVALID;

  status = _read_image(slot_);
  info_->occupied = (status != SaveGameStatus_EMPTY);
  if(status != SaveGameStatus_OK)
    return status;

  while((length > 0) && (image[((GAME_NAME_OFFSET + length) - 1)] == ' '))
    length--;
  memcpy(info_->name, &image[GAME_NAME_OFFSET], length);
  info_->name[length] = '\0';
  _unpack_snapshot(&info_->snapshot, image);
  return SaveGameStatus_OK;
}


SaveGameStatus
SaveGameWrite(int slot_,
              const char *name_,
              const SaveGameSnapshot *snapshot_)
{
  u8 *image = (u8 *)g_IMAGE;

  if((slot_ < 0) || (slot_ >= SAVE_GAME_SLOTS) ||
     (name_ == NULL) || (snapshot_ == NULL))
    return SaveGameStatus_INVALID;
  if(!_is_valid_snapshot(snapshot_))
    return SaveGameStatus_INVALID;

  memset(image, 0, GAME_RECORD_BYTES);
  if(!_pack_name(image, name_))
    return SaveGameStatus_INVALID;

  memcpy(image, "JJGS", 4);
  image[4] = GAME_VERSION;
  image[5] = (u8)slot_;
  _put_u32(&image[8], GAME_RECORD_BYTES);
  _pack_snapshot(image, snapshot_);
  _put_u32(&image[GAME_CHECKSUM_OFFSET], _checksum(image));
  return _io_status(save_write_protected_record(g_PATHS[slot_], image, GAME_RECORD_BYTES));
}


SaveGameStatus
SaveGameRead(int slot_, SaveGameSnapshot *snapshot_)
{
  SaveGameStatus status;

  if((slot_ < 0) || (slot_ >= SAVE_GAME_SLOTS) || (snapshot_ == NULL))
    return SaveGameStatus_INVALID;

  status = _read_image(slot_);
  if(status != SaveGameStatus_OK)
    return status;

  _unpack_snapshot(snapshot_, (const u8 *)g_IMAGE);
  return SaveGameStatus_OK;
}


const char *
SaveGameErrorText(SaveGameStatus status_)
{
  switch(status_)
    {
    case SaveGameStatus_OK:
      return "";
    case SaveGameStatus_EMPTY:
      return "EMPTY SLOT";
    case SaveGameStatus_CORRUPT:
      return "DAMAGED SAVE GAME";
    case SaveGameStatus_NO_SPACE:
      return "NOT ENOUGH NVRAM SPACE";
    case SaveGameStatus_IO_ERROR:
      return "NVRAM READ OR WRITE ERROR";
    case SaveGameStatus_INVALID:
      return "INVALID SAVE GAME";
    default:
      return "SAVE GAME ERROR";
    }
}


static
SaveGameStatus
_read_image(int slot_)
{
  Err err;

  assert((slot_ >= 0) && (slot_ < SAVE_GAME_SLOTS));
  err = save_read_protected_record(g_PATHS[slot_], (u8 *)g_IMAGE, GAME_RECORD_BYTES);
  if(err == IOINCOMPLETE)
    return SaveGameStatus_CORRUPT;
  if(_has_fs_error(err, ER_Fs_NoFile))
    return SaveGameStatus_EMPTY;
  if(err < 0)
    return _io_status(err);

  return _validate_image((const u8 *)g_IMAGE, slot_);
}


static
void
_unpack_snapshot(SaveGameSnapshot *snapshot_, const u8 *image_)
{
  const u8 *state = &image_[GAME_STATE_OFFSET];

  assert(snapshot_ != NULL);
  snapshot_->level_index = _get_u32(&state[0]);
  snapshot_->level_part = _get_u32(&state[4]);
  snapshot_->world_id = _get_u32(&state[8]);
  snapshot_->difficulty = _get_u32(&state[12]);
  snapshot_->checkpoint_x = _get_u32(&state[16]);
  snapshot_->checkpoint_y = _get_u32(&state[20]);
  snapshot_->episode = _get_u32(&state[24]);
  snapshot_->world_number = _get_u32(&state[28]);
  snapshot_->bonus_map = _get_u32(&state[32]);
  snapshot_->cheated = _get_u32(&state[36]);
}


static
int
_is_valid_snapshot(const SaveGameSnapshot *snapshot_)
{
  assert(snapshot_ != NULL);
  if((snapshot_->level_index >= GAME_SCENE_COUNT) ||
     (snapshot_->level_part > GAME_MAX_LEVEL_PART) ||
     (snapshot_->world_id > GAME_MAX_WORLD) ||
     (snapshot_->difficulty > GAME_MAX_DIFFICULTY) ||
     (snapshot_->episode >= GAME_EPISODE_COUNT))
    return 0;
  if((snapshot_->checkpoint_x < GAME_CHECKPOINT_X_MIN) ||
     (snapshot_->checkpoint_x > GAME_CHECKPOINT_X_MAX) ||
     (snapshot_->checkpoint_y < GAME_CHECKPOINT_Y_MIN) ||
     (snapshot_->checkpoint_y > GAME_CHECKPOINT_Y_MAX) ||
     ((snapshot_->checkpoint_x & 3U) != 0))
    return 0;
  if((snapshot_->world_number > GAME_MAX_NATIVE_WORD) ||
     (snapshot_->bonus_map > GAME_MAX_NATIVE_WORD) ||
     (snapshot_->cheated > 1U))
    return 0;

  return 1;
}


static
int
_pack_name(u8 *image_, const char *name_)
{
  u32 i;
  u8 ch;
  int ended = 0;

  assert(image_ != NULL);
  assert(name_ != NULL);
  for(i = 0; i < SAVE_GAME_NAME_LEN; i++)
    {
      ch = ended ? 0 : (u8)name_[i];
      if(ch == 0)
        ended = 1;
      if((ch >= 'a') && (ch <= 'z'))
        ch = (u8)(ch - ('a' - 'A'));
      if((ch != 0) && (ch != ' ') &&
         !((ch >= 'A') && (ch <= 'Z')) &&
         !((ch >= '0') && (ch <= '9')))
        return 0;
      image_[(GAME_NAME_OFFSET + i)] = ended ? ' ' : ch;
    }

  return ended || (name_[SAVE_GAME_NAME_LEN] == '\0');
}


static
void
_put_u32(u8 *target_, u32 value_)
{
  assert(target_ != NULL);
  target_[0] = (u8)(value_ >> 24);
  target_[1] = (u8)(value_ >> 16);
  target_[2] = (u8)(value_ >> 8);
  target_[3] = (u8)value_;
}


static
void
_pack_snapshot(u8 *image_, const SaveGameSnapshot *snapshot_)
{
  u8 *state = &image_[GAME_STATE_OFFSET];

  assert(_is_valid_snapshot(snapshot_));
  _put_u32(&state[0], snapshot_->level_index);
  _put_u32(&state[4], snapshot_->level_part);
  _put_u32(&state[8], snapshot_->world_id);
  _put_u32(&state[12], snapshot_->difficulty);
  _put_u32(&state[16], snapshot_->checkpoint_x);
  _put_u32(&state[20], snapshot_->checkpoint_y);
  _put_u32(&state[24], snapshot_->episode);
  _put_u32(&state[28], snapshot_->world_number);
  _put_u32(&state[32], snapshot_->bonus_map);
  _put_u32(&state[36], snapshot_->cheated);
}


static
u32
_checksum(const u8 *image_)
{
  u32 crc = GAME_CRC_INIT;
  u32 i;
  u32 b;

  assert(image_ != NULL);
  for(i = GAME_NAME_OFFSET; i < GAME_RECORD_BYTES; i++)
    {
      crc ^= (u32)image_[i];
      for(b = 0; b < GAME_CRC_BITS; b++)
        crc = ((crc & 1U) != 0) ? ((crc >> 1) ^ GAME_CRC_POLY) : (crc >> 1);
    }

  return crc;
}


static
SaveGameStatus
_io_status(Err err_)
{
  if(err_ >= 0)
    return SaveGameStatus_OK;
  if(_has_fs_error(err_, ER_Fs_NoSpace))
    return SaveGameStatus_NO_SPACE;

  kprintf("save: campaign NVRAM I/O failed\n");
  PrintfSysErr(err_);
  return SaveGameStatus_IO_ERROR;
}


static
SaveGameStatus
_validate_image(const u8 *image_, int slot_)
{
  u32 i;
  u8 ch;
  SaveGameSnapshot snapshot;

  if((memcmp(image_, "JJGS", 4) != 0) ||
     (image_[4] != GAME_VERSION) ||
     (image_[5] != (u8)slot_) ||
     (image_[6] != 0) || (image_[7] != 0) ||
     (_get_u32(&image_[8]) != GAME_RECORD_BYTES) ||
     (_get_u32(&image_[GAME_CHECKSUM_OFFSET]) != _checksum(image_)))
    return SaveGameStatus_CORRUPT;

  for(i = 0; i < SAVE_GAME_NAME_LEN; i++)
    {
      ch = image_[(GAME_NAME_OFFSET + i)];
      if((ch != ' ') && !((ch >= 'A') && (ch <= 'Z')) &&
         !((ch >= '0') && (ch <= '9')))
        return SaveGameStatus_CORRUPT;
    }

  _unpack_snapshot(&snapshot, image_);
  if(!_is_valid_snapshot(&snapshot))
    return SaveGameStatus_CORRUPT;

  return SaveGameStatus_OK;
}


static
u32
_get_u32(const u8 *source_)
{
  assert(source_ != NULL);
  return (((((u32)source_[0]) << 24) | (((u32)source_[1]) << 16)) |
          ((((u32)source_[2]) << 8) | ((u32)source_[3])));
}


static
int
_has_fs_error(Err err_, u32 code_)
{
  u32 expected = (u32)MakeFErr(ER_INFO, ER_C_NSTND, code_);

  return (((u32)err_ & (~GAME_SEVERITY_MASK)) == expected);
}
