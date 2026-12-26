// Owns retained physical bands and native bank-hole context across scene owners.
#include "native_history.h"

#include "assert.h"
#include "string.h"

const u16 g_NATIVE_HISTORY_STARTS[NativeHistory_BANDS] =
  {
    0x41a0,
    0x7c5c,
    0xb718,
    0xfc10
  };


void
native_history_clear(u16 *words_)
{
  memset(words_, 0, NativeHistory_BYTES);
}


void
native_history_capture(u16 *words_, const u16 *physical_)
{
  u32 band;

  for(band = 0; band < NativeHistory_BANDS; band++)
    memcpy((words_ + (band * NativeHistory_BAND_WORDS)),
           (physical_ + g_NATIVE_HISTORY_STARTS[band]),
           (NativeHistory_BAND_WORDS * sizeof(u16)));
}


void
native_history_restore(u16 *physical_, const u16 *words_)
{
  u32 band;

  for(band = 0; band < NativeHistory_BANDS; band++)
    memcpy((physical_ + g_NATIVE_HISTORY_STARTS[band]),
           (words_ + (band * NativeHistory_BAND_WORDS)),
           (NativeHistory_BAND_WORDS * sizeof(u16)));
}


int
native_history_span_intersects(u16 first_, u32 count_)
{
  u32 band;
  u16 start;

  if(count_ == 0)
    return 0;
  for(band = 0; band < NativeHistory_BANDS; band++)
    {
      start = g_NATIVE_HISTORY_STARTS[band];
      /* An overlap contains the first word of at least one of the spans. */
      if(((u16)((u32)first_ - start) < NativeHistory_BAND_WORDS) ||
         ((u16)((u32)start - first_) < count_))
        return 1;
    }
  return 0;
}


static
int
_native_history_offset(u16 address_)
{
  u32 band;
  u32 offset;

  for(band = 0; band < NativeHistory_BANDS; band++)
    {
      offset = ((u32)address_ - g_NATIVE_HISTORY_STARTS[band]);
      if(offset < NativeHistory_BAND_WORDS)
        return (int)((band * NativeHistory_BAND_WORDS) + offset);
    }
  return -1;
}


u16 *
native_history_word(u16 *words_, u16 address_)
{
  int offset = _native_history_offset(address_);

  return ((offset >= 0) ? (words_ + offset) : NULL);
}


const u16 *
native_history_const_word(const u16 *words_, u16 address_)
{
  int offset = _native_history_offset(address_);

  return ((offset >= 0) ? (words_ + offset) : NULL);
}


void
native_history_write(u16 *words_, u16 address_, u16 value_, u16 mask_)
{
  u16 *word = native_history_word(words_, address_);

  if(word != NULL)
    *word = (u16)((*word & (u16)~mask_) | (value_ & mask_));
}


void
native_bonus_context_init(NativeBonusContext *context_)
{
  assert(context_ != NULL);
  memset(context_, 0, sizeof(*context_));
  context_->grid = NativeBonusContext_STARTUP_GRID;
  context_->event = NativeBonusContext_INITIAL_EVENT;
}


int
native_bonus_context_world(NativeBonusContext *context_, const u8 *bytes_, u32 size_)
{
  u32 index;

  assert(context_ != NULL);
  if((bytes_ == NULL) || (size_ != NativeBonusContext_SECTION_BYTES))
    return -1;
  if((memcmp(bytes_, "BHT1", 4) != 0) || (bytes_[4] != 1U) || (bytes_[7] != 0U))
    return -1;
  if((bytes_[6] < 16U) || (bytes_[6] >= 254U))
    {
      for(index = 8; index < 24; index++)
        {
          if(bytes_[index] != 0U)
            return -1;
        }
    }

  if((bytes_[6] == NativeBonusContext_EPISODE_EVENT) &&
     (memcmp((bytes_ + 8), (bytes_ + 24), NativeBonusContext_DESCRIPTOR_BYTES) != 0))
    return -1;
  context_->grid = bytes_[5];
  context_->event = bytes_[6];
  context_->ordinary_event = bytes_[6];
  if(bytes_[6] != NativeBonusContext_EPISODE_EVENT)
    memcpy(context_->ordinary, (bytes_ + 8), NativeBonusContext_DESCRIPTOR_BYTES);
  memcpy(context_->main96, (bytes_ + 24), NativeBonusContext_DESCRIPTOR_BYTES);
  return 0;
}


void
native_bonus_context_episode(NativeBonusContext *context_)
{
  assert(context_ != NULL);
  // Original2:6cd1 cache pictures1/9 are the bank2/bank4 last writers.
  context_->grid = NativeBonusContext_EPISODE_GRID;
  context_->event = NativeBonusContext_EPISODE_EVENT;
}


void
native_bonus_context_get(NativeBonusContext *context_, NativeBonusContextView *view_)
{
  assert((context_ != NULL) && (view_ != NULL));
  view_->grid = context_->grid;
  view_->event = context_->event;
  view_->hole_event = NULL;
  if(context_->event == NativeBonusContext_EPISODE_EVENT)
    view_->hole_event = context_->main96;
  else if(context_->event >= 16U)
    {
      assert(context_->event == context_->ordinary_event);
      view_->hole_event = context_->ordinary;
    }
}


void
native_bonus_context_retain(NativeBonusContext *context_, u8 grid_, u8 event_)
{
  assert(context_ != NULL);
  assert((event_ == 0U) || (event_ == context_->event));
  context_->grid = grid_;
  context_->event = event_;
}
