// Replaces only audio.o; exercises production DSP voices and original scene bindings.
#if defined(JAZZ_SMOKE_AUDIO_FIXTURE)
#include "audio.c"
#include "save.h"

void
sfx_smoke_silence(void)
{
  u32 voice;

  if(!g_READY)
    return;
  for(voice = 0; voice < SFX_VOICES; voice++)
    {
      _require(StopInstrument(g_VOICES[voice].instrument, NULL),
               "fixture stop SFX before isolated audio capture");
      _mute_voice(voice);
    }
}


static
int
_sfx_fixture_is_active(u32 voice_)
{
  TagArg tags[2];

  tags[0].ta_Tag = AF_TAG_STATUS;
  tags[0].ta_Arg = NULL;
  tags[1].ta_Tag = TAG_END;
  tags[1].ta_Arg = NULL;
  _require(GetAudioItemInfo(g_VOICES[voice_].instrument, tags), "fixture query real voice");
  return ((u32)tags[0].ta_Arg > AF_STOPPED);
}


static
s32
_sfx_fixture_gain(Item knob_)
{
  TagArg tags[2];

  tags[0].ta_Tag = AF_TAG_CURRENT;
  tags[0].ta_Arg = NULL;
  tags[1].ta_Tag = TAG_END;
  tags[1].ta_Arg = NULL;
  _require(GetAudioItemInfo(knob_, tags), "fixture query real mixer knob");
  return (s32)tags[0].ta_Arg;
}


static
int
_sfx_fixture_gains(u32 voice_, s32 left_, s32 right_)
{
  return ((_sfx_fixture_gain(g_LEFT_GAINS[voice_]) == left_) &&
          (_sfx_fixture_gain(g_RIGHT_GAINS[voice_]) == right_));
}


static
int
_sfx_fixture_output(u32 index_)
{
  Item probe;
  s32 value;
  u32 i;
  int audible = 0;

  // Probe the real production sampler, not mocked calls or cached state.
  probe = CreateProbe(g_VOICES[g_NEXT_VOICE].instrument, "Output", NULL);
  _require(probe, "fixture create real sampler output probe");
  sfx_play_original(index_);
  for(i = 0; (i < 16384U) && !audible; i++)
    {
      _require(ReadProbe(probe, &value), "fixture read real sampler output");
      audible = (value != 0);
    }

  _require(DeleteProbe(probe), "fixture delete real sampler output probe");
  return audible;
}


static
int
_sfx_fixture_spatial(u32 index_)
{
  static const s32 positions[] = { -1, 0, 20, 41, 60, 82, 83 };
  static const s32 left_gains[] = { 8192, 8192, 8192, 8192, 4608, 384, 0 };
  static const s32 right_gains[] = { 0, 256, 4096, 8128, 8192, 8192, 8192 };
  u32 voice;
  u32 i;
  int volume = g_VOLUME;

  SfxSetVolume(100);
  for(i = 0; i < (sizeof(positions) / sizeof(positions[0])); i++)
    {
      voice = g_NEXT_VOICE;
      sfx_play_original_at(index_, positions[i]);
      if(!_sfx_fixture_gains(voice, left_gains[i], right_gains[i]))
        return 0;
    }

  SfxSetVolume(50);
  if(!_sfx_fixture_gains(voice, 0, 4096))
    return 0;
  SfxSetVolume(100);
  // Original descriptor pan+7 gives122/128 left, full right at every reuse.
  for(i = 0; i < SFX_VOICES; i++)
    {
      voice = g_NEXT_VOICE;
      sfx_play_original(index_);
      if(!_sfx_fixture_gains(voice, 7808, 8192))
        return 0;
    }

  // The generic API must select the same regular driver balance, not pan0.
  voice = g_NEXT_VOICE;
  SfxPlay(SFX_JUMP);
  if(!_sfx_fixture_gains(voice, 7808, 8192))
    return 0;

  if(!_sfx_fixture_output(index_))
    return 0;
  SfxSetVolume(volume);
  return 1;
}


static
int
_sfx_fixture_transition_gains(s32 left_, s32 right_)
{
  u32 voice;

  for(voice = 0; voice < SFX_VOICES; voice++)
    {
      if(!_sfx_fixture_gains(voice, left_, right_))
        return 0;
    }

  return 1;
}


static
int
_sfx_fixture_transition_stages(u32 index_)
{
  u32 music;
  u32 sfx;
  u32 step;
  u32 next = g_NEXT_VOICE;
  int matched;

  audio_transition_begin(140U, 180U);
  matched = _sfx_fixture_transition_gains(7808, 8192);
  for(step = 0; step < 25U; step++)
    audio_transition_step(AudioTransitionStage_WORLD);

  audio_transition_get_levels(&music, &sfx);
  matched = ((music == 90U) && (sfx == 80U) && (g_NEXT_VOICE == next) &&
             _sfx_fixture_transition_gains(((7808 * 20) / 45),
                                           ((8192 * 20) / 45)) && matched);
  // A new ring victim must inherit attenuation without changing other voices.
  sfx_play_original(index_);
  matched = (_sfx_fixture_transition_gains(((7808 * 20) / 45),
                                          ((8192 * 20) / 45)) && matched);
  audio_transition_step(AudioTransitionStage_PALETTE);
  matched = (_sfx_fixture_transition_gains(((7808 * 19) / 45),
                                          ((8192 * 19) / 45)) && matched);
  audio_transition_step(AudioTransitionStage_CLEANUP);
  audio_transition_get_levels(&music, &sfx);
  return ((music == 82U) && (sfx == 68U) && !audio_transition_is_done() &&
          _sfx_fixture_transition_gains(((7808 * 17) / 45),
                                        ((8192 * 17) / 45)) && matched);
}


static
int
_sfx_fixture_transition_mute(u32 index_)
{
  int matched;

  // Native levels1..3 all quantize to silence for source descriptor volume64.
  audio_transition_set_levels(2U, 3U);
  matched = (!audio_transition_is_done() && _sfx_fixture_transition_gains(0, 0));
  audio_transition_set_levels(1U, 4U);
  matched = (audio_transition_is_done() &&
             _sfx_fixture_transition_gains((7808 / 45), (8192 / 45)) && matched);
  audio_transition_set_levels(1U, 1U);
  matched = (_sfx_fixture_transition_gains(0, 0) && matched);
  audio_transition_reset();
  matched = (_sfx_fixture_transition_gains(7808, 8192) && matched);
  SfxSetVolume(0);
  audio_transition_begin(140U, 180U);
  audio_transition_set_levels(1U, 1U);
  sfx_play_original(index_);
  audio_transition_reset();
  return ((g_VOLUME == 0) && _sfx_fixture_transition_gains(0, 0) && matched);
}


static
int
_sfx_fixture_transition_dac(Item left_probe_, Item right_probe_, int silent_)
{
  s32 left = 0;
  s32 right = 0;
  u32 attempt;
  u32 quiet = 0;

  for(attempt = 0; attempt < 32768U; attempt++)
    {
      _require(ReadProbe(left_probe_, &left), "fixture read transition left DAC");
      _require(ReadProbe(right_probe_, &right), "fixture read transition right DAC");
      if((silent_ == 0) && ((left != 0) || (right != 0)))
        return 1;

      if((left == 0) && (right == 0))
        quiet++;
      else
        quiet = 0;

      if((silent_ != 0) && (quiet == 64U))
        return 1;
    }

  return 0;
}


static
int
_sfx_fixture_transition(u32 index_)
{
  SaveSettings settings = gSave.settings;
  Item tap;
  Item left;
  Item right;
  u32 voice;
  int volume = g_VOLUME;
  int matched;

  SfxSetVolume(100);
  for(voice = 0; voice < SFX_VOICES; voice++)
    sfx_play_original(index_);

  tap = LoadInstrument("$audio/dsp/tapoutput.dsp", 0, 0);
  _require(tap, "fixture load SFX transition DAC tap");
  _require(StartInstrument(tap, NULL), "fixture start SFX transition DAC tap");
  left = CreateProbe(tap, "LeftOutput", NULL);
  _require(left, "fixture create SFX transition left probe");
  right = CreateProbe(tap, "RightOutput", NULL);
  _require(right, "fixture create SFX transition right probe");
  matched = _sfx_fixture_transition_dac(left, right, 0);
  matched = (_sfx_fixture_transition_stages(index_) && (g_VOLUME == 100) && matched);
  audio_transition_set_levels(1U, 1U);
  // Muting the mixer must not stop sample consumption, including a new voice.
  matched = (_sfx_fixture_output(index_) &&
             _sfx_fixture_transition_dac(left, right, 1) && matched);
  audio_transition_reset();
  matched = (_sfx_fixture_transition_dac(left, right, 0) && matched);
  audio_transition_begin(140U, 180U);
  matched = (_sfx_fixture_transition_mute(index_) &&
             _sfx_fixture_transition_dac(left, right, 1) && matched);
  matched = ((memcmp(&settings, &gSave.settings, sizeof(settings)) == 0) && matched);
  SfxSetVolume(volume);
  _require(DeleteProbe(right), "fixture delete SFX transition right probe");
  _require(DeleteProbe(left), "fixture delete SFX transition left probe");
  _require(StopInstrument(tap, NULL), "fixture stop SFX transition DAC tap");
  _require(UnloadInstrument(tap), "fixture unload SFX transition DAC tap");
  kprintf("SMOKE SFX native envelope controls DAC mute settings reset=%ld\n", (s32)matched);
  return matched;
}


int
sfx_smoke_original_ring(void)
{
  const SfxClip *clips;
  u32 longest = 0;
  u32 index = 0;
  u32 slot;
  u32 absent = 0;
  u32 i;
  u32 clip;

  _require(SfxSetLevel(0, 0), "fixture initial sound bindings");
  clips = (const SfxClip *)(g_BUCKET + g_HEADER->clip_offset);

  for(slot = 0; slot < SFX_SLOTS; slot++)
    {
      clip = g_ACTIVE_BINDING->clips[slot];
      if(clip >= SFX_CLIPS)
        absent = (slot + 1U);

      if((clip < SFX_CLIPS) && (clips[clip].source_frames > longest))
        {
          longest = clips[clip].source_frames;
          index = (slot + 1U);
        }
    }

  if(index == 0U)
    return 0;

  if(!_sfx_fixture_spatial(index))
    return 0;
  if(!_sfx_fixture_transition(index))
    return 0;
  _require(SfxSetLevel(0, 0), "fixture reset ring after spatial checks");

  // Same-effect requests must overlap, not repeatedly restart a single voice.
  for(i = 0; i < SFX_VOICES; i++)
    {
      sfx_play_original(index);
      if(g_NEXT_VOICE != ((i + 2U) % SFX_VOICES))
        return 0;
    }

  for(i = 0; i < SFX_VOICES; i++)
    {
      if(!_sfx_fixture_is_active(i))
        return 0;
    }

  // An idle non-victim does not redirect the fifth trigger away from ring1.
  _require(StopInstrument(g_VOICES[3].instrument, NULL), "fixture idle non-victim");
  sfx_play_original(index);
  if((g_NEXT_VOICE != 2U) || _sfx_fixture_is_active(3) || !_sfx_fixture_is_active(1))
    return 0;

  if(absent != 0U)
    {
      sfx_play_original(absent);
      if((g_NEXT_VOICE != 3U) || _sfx_fixture_is_active(2))
        return 0;
      if(!_sfx_fixture_gains(2, 0, 0))
        return 0;
    }

  _require(SfxSetLevel(0, 0), "fixture release all ring voices");
  for(i = 0; i < SFX_VOICES; i++)
    {
      if(_sfx_fixture_is_active(i) || !_sfx_fixture_gains(i, 0, 0))
        return 0;
    }
  sfx_smoke_silence();

  return (g_NEXT_VOICE == 1U);
}
#else
extern int sfx_smoke_original_ring(void);
extern void sfx_smoke_silence(void);

static
void
_check_sfx_original_ring(void)
{
  _require(sfx_smoke_original_ring(), "original four-voice ring retains repeated-effect overlap");
}
#endif
