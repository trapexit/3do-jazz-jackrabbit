/* Copyright (c) 2026. Native 3DO port of Jazz Jackrabbit (DOS). */
// Owns one resident DOS-PCM bucket, 25 borrowed samples and four bounded DSP voices.

#include "audio.h"

#include "music.h"
#include "sfx_gen.h"

#include "blockfile.h"
#include "debug.h"
#include "level.h"
#include "mem.h"
#include "operror.h"

#include "assert.h"
#include "string.h"

#define SFX_BUNDLE_PATH "Jazz/sfx.bin"
#define SFX_SILENT 0xFFFFFFFFU
#define SFX_MISSING_BASE 0xFFFFFF00U

enum
  {
    SFX_CLIPS = 25,
    SFX_SLOTS = 32,
    SFX_VOICES = 4,
    SFX_MAX_BINDINGS = 128,
    SFX_MISSING_COUNT = 6,
    SFX_BUNDLE_MAGIC = 0x4A534658,
    SFX_BUNDLE_VERSION = 3,
    SFX_HEADER_BYTES = 32,
    SFX_CLIP_BYTES = 32,
    SFX_BINDING_BYTES = 416,
    SFX_AMPLITUDE = 0x7FFF,
    SFX_MIXER_GAIN = 0x2000,
    SFX_LEVEL_KIND = 0,
    SFX_BONUS_KIND = 1,
    SFX_PAN_LIMIT = 127,
    SFX_PAN_SCALE = 128,
    SFX_REGULAR_PAN = 7,
    SFX_REGULAR_LEFT_SCALE = ((SFX_PAN_SCALE + 1) - SFX_REGULAR_PAN),
    SFX_PAN_CENTER_X = 41,
    SFX_PAN_RIGHT_X = 82,
    SFX_PAN_STEP = 3,
    SFX_ORIGINAL_X_PIXELS = 4
  };

// Exact JSFX v3 layouts are emitted by tools/jz_sfx.py, not compiler-native host structs.
typedef struct SfxHeader
  {
    u32 magic;
    u32 version;
    u32 file_bytes;
    u32 clip_count;
    u32 clip_offset;
    u32 binding_count;
    u32 binding_offset;
    u32 alignment;
  } SfxHeader;

typedef struct SfxClip
  {
    char name[12];
    u32 offset;
    u32 bytes;
    u32 source_frames;
    u32 alignment;
    u32 encoding;
  } SfxClip;

typedef struct SfxBinding
  {
    u32 kind;
    u32 number;
    u32 world;
    u32 reserved;
    u32 generic_slots[SFX_COUNT];
    u32 clips[SFX_SLOTS];
    u32 rates_hz[SFX_SLOTS];
    u32 rates_q15[SFX_SLOTS];
  } SfxBinding;

// Attachments borrow sample Items; samples borrow the bucket until shutdown.
// All 100 attachments are created at initialization, never during gameplay.
typedef struct SfxVoice
  {
    Item instrument;
    Item attachments[SFX_CLIPS];
    u32 left_scale;
    u32 right_scale;
  } SfxVoice;

static const char *g_MISSING_NAMES[SFX_MISSING_COUNT] =
  {
    "BEGIN2",
    "HARP",
    "JUMP3",
    "EXPLO5",
    "MISSILE",
    "BOMB"
  };

static u8 *g_BUCKET = NULL;
static const SfxHeader *g_HEADER = NULL;
static const SfxBinding *g_BINDINGS = NULL;
static const SfxBinding *g_ACTIVE_BINDING = NULL;
static Item g_SAMPLES[SFX_CLIPS];
static SfxVoice g_VOICES[SFX_VOICES];
static Item g_MIXER = -1;
static Item g_LEFT_GAINS[SFX_VOICES];
static Item g_RIGHT_GAINS[SFX_VOICES];
static int g_VOLUME = 100;
static u32 g_NEXT_VOICE = 1;
static int g_READY = 0;
static int g_TRANSITION_ACTIVE = 0;
static u32 g_TRANSITION_MUSIC_LEVEL = AUDIO_NATIVE_MUSIC_LEVEL;
static u32 g_TRANSITION_SFX_LEVEL = AUDIO_NATIVE_SFX_LEVEL;
static u32 g_TRANSITION_MUSIC_UNITY = AUDIO_NATIVE_MUSIC_LEVEL;
static u32 g_TRANSITION_SFX_UNITY = AUDIO_NATIVE_SFX_LEVEL;

static void _require(Err error_, const char *phase_);
static void _validate_bundle(s32 file_bytes_);
static void _create_samples(void);
static void _create_voices(void);
static void _create_attachment(u32 voice_, u32 clip_);
static void _set_mixer_gains(void);
static void _set_voice_gains(u32 voice_);
static void _mute_voice(u32 voice_);
static void _play_original(u32 index_, u32 left_scale_, u32 right_scale_);
static Err _set_scene(u32 kind_, int number_, int world_);
static void _destroy_voice(u32 voice_);


void
audio_transition_begin(u32 music_level_, u32 sfx_level_)
{
  assert(!g_TRANSITION_ACTIVE);
  assert((music_level_ > 1U) && (music_level_ <= AUDIO_NATIVE_LEVEL_MAX));
  assert((sfx_level_ >= 4U) && (sfx_level_ <= AUDIO_NATIVE_LEVEL_MAX));
  if((g_TRANSITION_ACTIVE != 0) || (music_level_ <= 1U) ||
     (music_level_ > AUDIO_NATIVE_LEVEL_MAX) || (sfx_level_ < 4U) ||
     (sfx_level_ > AUDIO_NATIVE_LEVEL_MAX))
    _require(-1, "invalid native transition start");

  g_TRANSITION_MUSIC_UNITY = music_level_;
  g_TRANSITION_SFX_UNITY = sfx_level_;
  g_TRANSITION_ACTIVE = 1;
  audio_transition_set_levels(music_level_, sfx_level_);
}


void
audio_transition_step(AudioTransitionStage stage_)
{
  u32 music_step = 4U;
  u32 sfx_step = 4U;
  u32 music;
  u32 sfx;

  assert(g_TRANSITION_ACTIVE);
  switch(stage_)
    {
    case AudioTransitionStage_WORLD:
      music_step = 2U;
      break;
    case AudioTransitionStage_PALETTE:
      break;
    case AudioTransitionStage_CLEANUP:
      sfx_step = 8U;
      break;
    default:
      _require(-1, "invalid native transition stage");
      return;
    }

  music = (g_TRANSITION_MUSIC_LEVEL > music_step) ?
          (g_TRANSITION_MUSIC_LEVEL - music_step) : 1U;
  sfx = (g_TRANSITION_SFX_LEVEL > sfx_step) ?
        (g_TRANSITION_SFX_LEVEL - sfx_step) : 1U;
  audio_transition_set_levels(music, sfx);
}


void
audio_transition_set_levels(u32 music_level_, u32 sfx_level_)
{
  assert(g_TRANSITION_ACTIVE);
  assert((music_level_ >= 1U) && (music_level_ <= g_TRANSITION_MUSIC_UNITY));
  assert((sfx_level_ >= 1U) && (sfx_level_ <= g_TRANSITION_SFX_UNITY));
  if((g_TRANSITION_ACTIVE == 0) || (music_level_ < 1U) ||
     (music_level_ > g_TRANSITION_MUSIC_UNITY) || (sfx_level_ < 1U) ||
     (sfx_level_ > g_TRANSITION_SFX_UNITY))
    _require(-1, "invalid native transition levels");

  g_TRANSITION_MUSIC_LEVEL = music_level_;
  g_TRANSITION_SFX_LEVEL = sfx_level_;
  music_set_transition_gain((music_level_ > 1U) ? music_level_ : 0U,
                           g_TRANSITION_MUSIC_UNITY);
  if(g_READY)
    _set_mixer_gains();
}


void
audio_transition_get_levels(u32 *music_level_, u32 *sfx_level_)
{
  assert((music_level_ != NULL) && (sfx_level_ != NULL));
  if((music_level_ == NULL) || (sfx_level_ == NULL))
    _require(-1, "missing native transition query output");

  *music_level_ = g_TRANSITION_MUSIC_LEVEL;
  *sfx_level_ = g_TRANSITION_SFX_LEVEL;
}


int
audio_transition_is_done(void)
{
  return (g_TRANSITION_MUSIC_LEVEL <= 1U);
}


void
audio_transition_reset(void)
{
  g_TRANSITION_ACTIVE = 0;
  g_TRANSITION_MUSIC_LEVEL = AUDIO_NATIVE_MUSIC_LEVEL;
  g_TRANSITION_SFX_LEVEL = AUDIO_NATIVE_SFX_LEVEL;
  music_set_transition_gain(1U, 1U);
  if(g_READY)
    _set_mixer_gains();
}


Err
SfxInit(void)
{
  s32 file_bytes = 0;
  u32 i;
  u32 j;

  if(g_READY)
    return 0;

  assert((sizeof(SfxHeader) == SFX_HEADER_BYTES) &&
         (sizeof(SfxClip) == SFX_CLIP_BYTES) &&
         (sizeof(SfxBinding) == SFX_BINDING_BYTES));
  for(i = 0; i < SFX_CLIPS; i++)
    g_SAMPLES[i] = -1;

  for(i = 0; i < SFX_VOICES; i++)
    {
      g_VOICES[i].instrument = -1;
      for(j = 0; j < SFX_CLIPS; j++)
        g_VOICES[i].attachments[j] = -1;
    }

  _require(OpenAudioFolio(), "open folio");
  g_BUCKET = (u8 *)AllocMem(SFX_ARENA_BYTES, MEMTYPE_AUDIO);
  if(g_BUCKET == NULL)
    _require(-1, "allocate generated PCM bucket");

  // LoadFileHere reads final owner memory directly and checks completed io_Error.
  if(LoadFileHere(SFX_BUNDLE_PATH, &file_bytes, g_BUCKET, SFX_ARENA_BYTES) == NULL)
    _require((file_bytes < 0) ? file_bytes : -1, "read required PCM bundle");

  _validate_bundle(file_bytes);
  _create_samples();
  g_MIXER = LoadInstrument("$audio/dsp/mixer4x2.dsp", 0, 100);
  _require(g_MIXER, "load mixer");
  _set_mixer_gains();
  _create_voices();
  _require(StartInstrument(g_MIXER, NULL), "start mixer");
  g_READY = 1;
  _require(SfxSetLevel(0, 0), "bind required initial LEVEL0.000");
  return 0;
}


void
SfxPlay(int id_)
{
  u32 slot;

  if((!g_READY) || (id_ < 0) || (id_ >= SFX_COUNT))
    return;

  slot = g_ACTIVE_BINDING->generic_slots[id_];
  if(slot != SFX_SILENT)
    sfx_play_original((slot + 1U));
}


void
sfx_play_original(u32 index_)
{
  // Original6:371a/315a initializes the sample descriptor pan to+7.
  _play_original(index_, SFX_REGULAR_LEFT_SCALE, SFX_PAN_SCALE);
}


void
sfx_play_original_at(u32 index_, s32 screen_x_)
{
  s32 pan;
  u32 left_scale = SFX_PAN_SCALE;
  u32 right_scale = SFX_PAN_SCALE;

  // FILE0001 6:343e..3487 clamps coordinates, not the interior pan value.
  if(screen_x_ < 0)
    pan = -SFX_PAN_LIMIT;
  else if(screen_x_ > SFX_PAN_RIGHT_X)
    pan = SFX_PAN_LIMIT;
  else
    pan = ((screen_x_ - SFX_PAN_CENTER_X) * SFX_PAN_STEP);

  // MDRV004D 103d..1107: endpoint shortcuts and unsigned-byte 127+pan
  // arithmetic. This is NOT equal-power pan; the quieter side alone changes.
  if(pan == -SFX_PAN_LIMIT)
    right_scale = 0;
  else if(pan == SFX_PAN_LIMIT)
    left_scale = 0;
  else if(pan <= 0)
    right_scale = (u32)(pan + SFX_PAN_LIMIT);
  else
    left_scale = (u32)((SFX_PAN_SCALE + 1) - pan);

  _play_original(index_, left_scale, right_scale);
}


void
sfx_play_original_world(u32 index_, s32 world_x_)
{
  s32 camera_x;
  s32 camera_y;

  LevelCameraPosition(&camera_x, &camera_y);
  // Convert the two original integer origins separately: camera subpixels
  // must not move a source across an original four-pixel sound coordinate.
  sfx_play_original_at(index_,
                       ((world_x_ / SFX_ORIGINAL_X_PIXELS) -
                        (camera_x / SFX_ORIGINAL_X_PIXELS)));
}


static
void
_play_original(u32 index_, u32 left_scale_, u32 right_scale_)
{
  SfxVoice *voice;
  u32 slot;
  u32 clip;
  u32 selected;

  if((!g_READY) || (index_ == 0) || (index_ > SFX_SLOTS))
    return;

  slot = (index_ - 1U);
  clip = g_ACTIVE_BINDING->clips[slot];
  // FILE0001 segment06:3393..33c7 advances the four-entry ring on EVERY
  // trigger, even for the same sample and when another voice is already idle.
  selected = g_NEXT_VOICE;
  voice = &g_VOICES[selected];
  assert(voice->instrument >= 0);
  _require(StopInstrument(voice->instrument, NULL), "stop next original ring voice");
  g_NEXT_VOICE = ((selected + 1U) % SFX_VOICES);
  // Stopping a DSP sampler need not clear its last Output value. An absent
  // original sample must therefore leave the ring victim's mixer input muted.
  if(clip >= SFX_CLIPS)
    {
      _mute_voice(selected);
      return;
    }

  voice->left_scale = left_scale_;
  voice->right_scale = right_scale_;
  _set_voice_gains(selected);

  assert(voice->attachments[clip] >= 0);
  _require(StartInstrumentVA(voice->instrument,
                             AF_TAG_AMPLITUDE, (u32)SFX_AMPLITUDE,
                             AF_TAG_RATE, g_ACTIVE_BINDING->rates_q15[slot],
                             TAG_END), "start original signed8 PCM voice");
  _require(StartAttachment(voice->attachments[clip], NULL), "start PCM attachment");
  // FATLADYSINGS stops the sampler at the one-shot end; no sustain loops exist.
  _require(ReleaseInstrument(voice->instrument, NULL), "release one-shot voice");
}


Err
SfxSetLevel(int level_, int world_)
{
  return _set_scene(SFX_LEVEL_KIND, level_, world_);
}


Err
SfxSetBonus(int map_)
{
  return _set_scene(SFX_BONUS_KIND, map_, 0);
}



void
SfxSetVolume(int percent_)
{
  assert((percent_ >= 0) && (percent_ <= 100));
  g_VOLUME = percent_;
  if(g_READY)
    _set_mixer_gains();
}

void
SfxShutdown(void)
{
  u32 i;

  if(g_BUCKET == NULL)
    return;

  g_READY = 0;
  for(i = 0; i < SFX_VOICES; i++)
    _destroy_voice(i);

  if(g_MIXER >= 0)
    {
      _require(StopInstrument(g_MIXER, NULL), "stop mixer");
      for(i = 0; i < SFX_VOICES; i++)
        {
          _require(ReleaseKnob(g_LEFT_GAINS[i]), "release left mixer gain");
          _require(ReleaseKnob(g_RIGHT_GAINS[i]), "release right mixer gain");
          g_LEFT_GAINS[i] = -1;
          g_RIGHT_GAINS[i] = -1;
        }
      _require(UnloadInstrument(g_MIXER), "unload mixer");
      g_MIXER = -1;
    }

  for(i = 0; i < SFX_CLIPS; i++)
    {
      if(g_SAMPLES[i] >= 0)
        _require(UnloadSample(g_SAMPLES[i]), "unload borrowed PCM sample");
      g_SAMPLES[i] = -1;
    }

  FreeMem(g_BUCKET, SFX_ARENA_BYTES);
  g_BUCKET = NULL;
  g_HEADER = NULL;
  g_BINDINGS = NULL;
  g_ACTIVE_BINDING = NULL;
  g_NEXT_VOICE = 0;
  _require(CloseAudioFolio(), "close folio");
}


static
void
_require(Err error_, const char *phase_)
{
  if(error_ >= 0)
    return;

  kprintf("SFX required asset %s phase=%s bucket=%d\n",
          SFX_BUNDLE_PATH,
          phase_,
          SFX_ARENA_BYTES);
  kprintf("SFX error=%ld\n", (s32)error_);
  PrintfSysErr(error_);
  for(;;)
    {
      // Required-asset panic: intentional non-returning busy-wait, no fallback.
    }
}


static
void
_validate_clips(u32 payload_start_)
{
  const SfxClip *clips;
  u32 end = payload_start_;
  u32 i;
  u32 expected_bytes;

  clips = (const SfxClip *)(g_BUCKET + g_HEADER->clip_offset);
  for(i = 0; i < SFX_CLIPS; i++)
    {
      expected_bytes = ((clips[i].source_frames + 3U) & ~3U);
      // Portfolio declares memchr(void *); the routine does not write its input.
      if((memchr((void *)clips[i].name, 0, sizeof(clips[i].name)) == NULL) ||
         (clips[i].name[0] == 0) || (clips[i].alignment != 4) ||
         (clips[i].encoding != 8) || (clips[i].source_frames == 0) ||
         (clips[i].source_frames > 65535) || (clips[i].bytes != expected_bytes) ||
         (clips[i].offset != end) || ((clips[i].offset & 3U) != 0) ||
         (clips[i].offset > g_HEADER->file_bytes) ||
         (clips[i].bytes > (g_HEADER->file_bytes - clips[i].offset)))
        {
          kprintf("SFX invalid clip record %lu\n", i);
          _require(-1, "validate clip range/format/alignment");
        }

      end = (clips[i].offset + clips[i].bytes);
    }
}


static
void
_validate_binding_slots(const SfxBinding *binding_)
{
  u32 j;
  u32 clip;

  for(j = 0; j < SFX_COUNT; j++)
    {
      if((binding_->generic_slots[j] != SFX_SILENT) &&
         (binding_->generic_slots[j] >= SFX_SLOTS))
        _require(-1, "validate generic effect slot");
    }

  for(j = 0; j < SFX_SLOTS; j++)
    {
      clip = binding_->clips[j];
      if((clip != SFX_SILENT) && (clip >= SFX_CLIPS) &&
         (!((clip >= SFX_MISSING_BASE) &&
            (clip < (SFX_MISSING_BASE + SFX_MISSING_COUNT)))))
        _require(-1, "validate original clip binding");

      if(clip == SFX_SILENT)
        {
          if((binding_->rates_hz[j] != 0) || (binding_->rates_q15[j] != 0))
            _require(-1, "validate silent binding rate");
        }
      else if((binding_->rates_hz[j] == 0) || (binding_->rates_hz[j] > 65535) ||
              (binding_->rates_q15[j] == 0) || (binding_->rates_q15[j] > 65535))
        _require(-1, "validate DSP playback rate");
    }
}


static
int
_is_binding_before(const SfxBinding *left_,
                   const SfxBinding *right_)
{
  if(left_->kind != right_->kind)
    return (left_->kind < right_->kind);
  if(left_->number != right_->number)
    return (left_->number < right_->number);
  return (left_->world < right_->world);
}


static
void
_validate_bindings(void)
{
  const SfxBinding *binding;
  u32 i;

  for(i = 0; i < g_HEADER->binding_count; i++)
    {
      binding = &g_BINDINGS[i];
      if((binding->kind > SFX_BONUS_KIND) || (binding->number > 999) ||
         (binding->world > 999) || (binding->reserved != 0))
        _require(-1, "validate scene identity");

      // JSFX v3 requires strict tuple order, making duplicate detection linear.
      if((i != 0) && (!_is_binding_before(&g_BINDINGS[(i - 1U)], binding)))
        _require(-1, "validate strictly ordered scene identities");

      _validate_binding_slots(binding);
    }
}


static
void
_validate_bundle(s32 file_bytes_)
{
  u32 payload_start;

  if((file_bytes_ < SFX_HEADER_BYTES) || (file_bytes_ > SFX_ARENA_BYTES))
    _require(-1, "validate file size");

  g_HEADER = (const SfxHeader *)g_BUCKET;
  if((g_HEADER->magic != SFX_BUNDLE_MAGIC) ||
     (g_HEADER->version != SFX_BUNDLE_VERSION) ||
     (g_HEADER->file_bytes != (u32)file_bytes_) ||
     (g_HEADER->clip_count != SFX_CLIPS) ||
     (g_HEADER->clip_offset != SFX_HEADER_BYTES) ||
     (g_HEADER->alignment != 4) || (g_HEADER->binding_count == 0) ||
     (g_HEADER->binding_count > SFX_MAX_BINDINGS) ||
     (g_HEADER->binding_offset != (SFX_HEADER_BYTES + (SFX_CLIPS * SFX_CLIP_BYTES))))
    _require(-1, "validate bundle header");

  payload_start = (g_HEADER->binding_offset +
                   (g_HEADER->binding_count * SFX_BINDING_BYTES));
  if(payload_start > g_HEADER->file_bytes)
    _require(-1, "validate metadata range");

  g_BINDINGS = (const SfxBinding *)(g_BUCKET + g_HEADER->binding_offset);
  _validate_clips(payload_start);
  _validate_bindings();
}


static
void
_create_samples(void)
{
  const SfxClip *clips;
  u32 i;

  clips = (const SfxClip *)(g_BUCKET + g_HEADER->clip_offset);
  for(i = 0; i < SFX_CLIPS; i++)
    {
      // Signed8 PCM is already native to varmono8.dsp; no conversion or payload copy.
      g_SAMPLES[i] = CreateSampleVA(AF_TAG_ADDRESS, g_BUCKET + clips[i].offset,
                                   AF_TAG_NUMBITS, 8,
                                   AF_TAG_CHANNELS, 1,
                                   AF_TAG_NUMBYTES, clips[i].bytes,
                                   TAG_END);
      _require(g_SAMPLES[i], "create borrowed signed8 PCM sample");
    }
}


static
void
_create_voices(void)
{
  char input_name[] = "Input0";
  u32 i;
  u32 j;

  for(i = 0; i < SFX_VOICES; i++)
    {
      g_VOICES[i].instrument = LoadInstrument("$audio/dsp/varmono8.dsp", 0, 100);
      _require(g_VOICES[i].instrument, "load signed8 sampler");
      input_name[5] = (char)('0' + i);
      _require(ConnectInstruments(g_VOICES[i].instrument, "Output", g_MIXER, input_name),
               "connect sampler");
      for(j = 0; j < SFX_CLIPS; j++)
        _create_attachment(i, j);
    }
}


static
void
_create_attachment(u32 voice_, u32 clip_)
{
  TagArg tags[2];
  Item attachment;

  assert((voice_ < SFX_VOICES) && (clip_ < SFX_CLIPS));
  attachment = AttachSample(g_VOICES[voice_].instrument, g_SAMPLES[clip_], NULL);
  _require(attachment, "attach PCM sample");
  g_VOICES[voice_].attachments[clip_] = attachment;
  tags[0].ta_Tag = AF_TAG_SET_FLAGS;
  tags[0].ta_Arg = (void *)(AF_ATTF_NOAUTOSTART | AF_ATTF_FATLADYSINGS);
  tags[1].ta_Tag = TAG_END;
  tags[1].ta_Arg = NULL;
  _require(SetAudioItemInfo(attachment, tags), "configure one-shot attachment");
}


static
void
_set_mixer_gains(void)
{
  char left_name[] = "LeftGain0";
  char right_name[] = "RightGain0";
  SfxVoice *voice;
  u32 i;

  for(i = 0; i < SFX_VOICES; i++)
    {
      voice = &g_VOICES[i];
      left_name[8] = (char)('0' + i);
      right_name[9] = (char)('0' + i);
      if(!g_READY)
        {
          g_LEFT_GAINS[i] = GrabKnob(g_MIXER, left_name);
          _require(g_LEFT_GAINS[i], "grab left mixer gain");
          g_RIGHT_GAINS[i] = GrabKnob(g_MIXER, right_name);
          _require(g_RIGHT_GAINS[i], "grab right mixer gain");
          voice->left_scale = 0;
          voice->right_scale = 0;
        }

      _set_voice_gains(i);
    }
}


static
void
_set_voice_gains(u32 voice_)
{
  const SfxVoice *voice = &g_VOICES[voice_];
  s32 gain = ((SFX_MIXER_GAIN * g_VOLUME) / 100);
  s32 left = ((gain * (s32)voice->left_scale) / SFX_PAN_SCALE);
  s32 right = ((gain * (s32)voice->right_scale) / SFX_PAN_SCALE);

  assert(voice_ < SFX_VOICES);
  if((g_TRANSITION_ACTIVE != 0) && (g_TRANSITION_SFX_LEVEL != g_TRANSITION_SFX_UNITY))
    {
      // MDRV004D multiplies every effects descriptor's volume64 by the
      // native byte before panning. Preserve the old knob rounding at unity.
      left = ((left * (s32)(g_TRANSITION_SFX_LEVEL / 4U)) /
              (s32)(g_TRANSITION_SFX_UNITY / 4U));
      right = ((right * (s32)(g_TRANSITION_SFX_LEVEL / 4U)) /
               (s32)(g_TRANSITION_SFX_UNITY / 4U));
    }

  _require(TweakKnob(g_LEFT_GAINS[voice_], left), "set left mixer gain");
  _require(TweakKnob(g_RIGHT_GAINS[voice_], right), "set right mixer gain");
}


static
void
_mute_voice(u32 voice_)
{
  assert(voice_ < SFX_VOICES);
  g_VOICES[voice_].left_scale = 0;
  g_VOICES[voice_].right_scale = 0;
  _set_voice_gains(voice_);
}


static
Err
_set_scene(u32 kind_, int number_, int world_)
{
  const SfxBinding *binding;
  u32 i;
  u32 j;
  u32 clip;

  if((!g_READY) || (number_ < 0) || (world_ < 0))
    return -1;

  for(i = 0; i < g_HEADER->binding_count; i++)
    {
      binding = &g_BINDINGS[i];
      if((binding->kind != kind_) || (binding->number != (u32)number_) ||
         (binding->world != (u32)world_))
        continue;

      for(j = 0; j < SFX_VOICES; j++)
        {
          _require(StopInstrument(g_VOICES[j].instrument, NULL), "stop scene voice");
          _mute_voice(j);
        }

      g_ACTIVE_BINDING = binding;
      g_NEXT_VOICE = 1;
      for(j = 0; j < SFX_SLOTS; j++)
        {
          clip = binding->clips[j];
          if((clip >= SFX_MISSING_BASE) && (clip < (SFX_MISSING_BASE + SFX_MISSING_COUNT)))
            {
              kprintf("SFX optional original %s absent kind=%lu scene=%d\n",
                      g_MISSING_NAMES[clip - SFX_MISSING_BASE],
                      kind_,
                      number_);
              kprintf("SFX optional binding world=%03d code=%lu; silent\n",
                      world_,
                      (j + 1U));
            }
        }

      return 0;
    }

  kprintf("SFX scene binding not found kind=%lu number=%d world=%d\n", kind_, number_, world_);
  return -1;
}




static
void
_destroy_voice(u32 voice_)
{
  SfxVoice *voice = &g_VOICES[voice_];
  char input_name[] = "Input0";
  u32 i;

  if(voice->instrument < 0)
    return;

  _require(StopInstrument(voice->instrument, NULL), "stop owned sampler");
  for(i = 0; i < SFX_CLIPS; i++)
    {
      if(voice->attachments[i] >= 0)
        _require(DetachSample(voice->attachments[i]), "detach owned attachment");
      voice->attachments[i] = -1;
    }

  input_name[5] = (char)('0' + voice_);
  _require(DisconnectInstruments(voice->instrument, "Output", g_MIXER, input_name),
           "disconnect owned sampler");
  _require(UnloadInstrument(voice->instrument), "unload owned sampler");
  voice->instrument = -1;
}
