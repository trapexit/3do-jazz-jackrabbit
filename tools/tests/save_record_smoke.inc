// Fixture serialization helpers; production save.c internals are not linked here.
#pragma once
#include "save.h"

#include "assert.h"
#include "string.h"

#ifndef SMOKE_SETTINGS_RECORD_BYTES
#define SMOKE_SETTINGS_RECORD_BYTES 160
#endif
#ifndef SMOKE_GAME_RECORD_BYTES
#define SMOKE_GAME_RECORD_BYTES 72
#endif
#define SMOKE_SAVE_SETTINGS_BYTES 160
#define SMOKE_SAVE_ENVELOPE_HEADER_BYTES 20
#define SMOKE_SAVE_ENVELOPE_CRC_OFFSET 16

static
u32
_smoke_crc_update(u32 crc_, const u8 *bytes_, u32 count_)
{
  u32 index;
  u32 bit;

  for(index = 0; index < count_; index++)
    {
      crc_ ^= (u32)bytes_[index];
      for(bit = 0; bit < 8U; bit++)
        crc_ = ((crc_ & 1U) != 0) ? ((crc_ >> 1) ^ 0xEDB88320U) : (crc_ >> 1);
    }
  return crc_;
}


static
void
_smoke_put_u32(u8 *target_, u32 value_)
{
  target_[0] = (u8)(value_ >> 24);
  target_[1] = (u8)(value_ >> 16);
  target_[2] = (u8)(value_ >> 8);
  target_[3] = (u8)value_;
}


static
void
_smoke_settings_seal(u8 *image_)
{
  _smoke_put_u32(&image_[8],
                 _smoke_crc_update(0xFFFFFFFFU, &image_[12],
                                   (SMOKE_SAVE_SETTINGS_BYTES - 12U)));
}


static
void
_smoke_envelope_seal(u8 *envelope_, u32 envelope_bytes_)
{
  u32 crc;

  assert(envelope_bytes_ > SMOKE_SAVE_ENVELOPE_HEADER_BYTES);
  crc = _smoke_crc_update(0xFFFFFFFFU, envelope_, SMOKE_SAVE_ENVELOPE_CRC_OFFSET);
  crc = _smoke_crc_update(crc, &envelope_[SMOKE_SAVE_ENVELOPE_HEADER_BYTES],
                          (envelope_bytes_ - SMOKE_SAVE_ENVELOPE_HEADER_BYTES));
  _smoke_put_u32(&envelope_[SMOKE_SAVE_ENVELOPE_CRC_OFFSET], crc);
}


// Construct an independent valid settings payload, then invalidate one field.
// All other fields, scores and names are valid zero/default values.
static
Err
_smoke_write_invalid_setting(u32 offset_, u8 value_)
{
  u32 image[(SMOKE_SAVE_SETTINGS_BYTES / sizeof(u32))];
  u8 *bytes = (u8 *)image;
  Err err;

  assert(offset_ < SMOKE_SAVE_SETTINGS_BYTES);
  memset(image, 0, sizeof(image));
  memcpy(bytes, "JJR2", 4);
  bytes[4] = 3;
  bytes[14] = 100;
  bytes[15] = 100;
  bytes[offset_] = value_;
  _smoke_settings_seal(bytes);
  err = save_write_protected_record(SAVE_FILE_NAME, bytes, sizeof(image));
  return err;
}

