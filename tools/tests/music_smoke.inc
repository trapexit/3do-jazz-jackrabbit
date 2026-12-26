// Replaces only music.o in the target fixture build; all paired DMA/file calls are real.
#if defined(JAZZ_SMOKE_MUSIC_FIXTURE)
// Use the project's transition API; the SDK include path also owns audio.h.
#include "../../src/audio.h"
#include "save.h"
#include "types.h"

static u32 _music_fixture_wait_signals(u32 mask_);
static void _music_fixture_queue_probe(int index_);
static void _music_fixture_after_read(int index_);
#include "music.c"

enum MusicFixturePhase
  {
    MusicFixturePhase_VOLUME = 75,
    MusicFixturePhase_CAPTURE_TICKS = 720,
    MusicFixturePhase_EVEN_FRAMES = 8190,
    MusicFixturePhase_ODD_FRAMES = 8189,
    MusicFixturePhase_WAIT_TICKS = 240,
    MusicFixturePhase_MAX_PACED_READS = 8
  };

static volatile int g_MUSIC_FIXTURE_DRAIN;
static volatile u32 g_MUSIC_FIXTURE_COMPLETED;
static volatile long g_MUSIC_FIXTURE_POSITION;
static volatile u32 g_MUSIC_FIXTURE_FRAME_POSITION;
static volatile Item g_MUSIC_FIXTURE_FILE;
static volatile Item g_MUSIC_FIXTURE_REQUEST;
static volatile int g_MUSIC_FIXTURE_SAMPLE_FORMAT;
static volatile int g_MUSIC_FIXTURE_QUEUE_PROBES;
static volatile u32 g_MUSIC_FIXTURE_PENDING;
static volatile int g_MUSIC_FIXTURE_CUE_COUNT;
static volatile int g_MUSIC_FIXTURE_PACE;
static volatile int g_MUSIC_FIXTURE_PACED_READS;
static volatile int g_MUSIC_FIXTURE_LATE_READ;
static volatile int g_MUSIC_FIXTURE_LATE_OBSERVED;
static volatile int g_MUSIC_FIXTURE_HEAD_COMMAND;
static volatile int g_MUSIC_FIXTURE_HEAD_OBSERVED;


// Read packet words explicitly so fixture assertions use the serialized format.
static
u32
_music_fixture_halfword(const u8 *bytes_)
{
  return (((u32)bytes_[0] << 8) | (u32)bytes_[1]);
}


// Query the real mono sample owner for one lane, including its compact final extent.
static
int
_music_fixture_lane_format(int index_, int lane_, int inspect_words_)
{
  TagArg tags[6];
  const u8 *packet;
  const u8 *other;
  char *expected;
  u32 count;
  u32 first;
  u32 second;
  u32 offset = 0;
  u32 packet_bytes;
  u32 frames = 0;
  long bytes = (sPairs[index_].bytes / MUSIC_CHANNELS);
  const u32 lead = (u32)(sPairs[index_].data - sBuffers[index_]);

  tags[0].ta_Tag = AF_TAG_ADDRESS;
  tags[1].ta_Tag = AF_TAG_NUMBYTES;
  tags[2].ta_Tag = AF_TAG_CHANNELS;
  tags[3].ta_Tag = AF_TAG_FRAMES;
  tags[4].ta_Tag = AF_TAG_WIDTH;
  tags[5].ta_Tag = TAG_END;
  tags[0].ta_Arg = NULL;
  tags[1].ta_Arg = NULL;
  tags[2].ta_Arg = NULL;
  tags[3].ta_Arg = NULL;
  tags[4].ta_Arg = NULL;
  tags[5].ta_Arg = NULL;
  _music_require(GetAudioItemInfo(sPairs[index_].sample[lane_], tags),
                 "fixture query paired DMA owner");
  if((lead >= MUSIC_FILE_BLOCK_BYTES) || ((lead & 3U) != 0U) ||
     (bytes < 4) || ((bytes % 4) != 0) ||
     ((u32)bytes > ((MUSIC_BUFFER_BYTES - lead) / MUSIC_CHANNELS)))
    return 0;
  expected = (sPairs[index_].data + (lane_ * bytes));
  if(((char *)tags[0].ta_Arg != expected) ||
     ((u32)tags[1].ta_Arg != (u32)bytes) ||
     ((u32)tags[2].ta_Arg != 1U) ||
     ((u32)tags[3].ta_Arg != (u32)(sPairs[index_].bytes / MUSIC_FRAME_BYTES)) ||
     ((u32)tags[4].ta_Arg != MUSIC_SAMPLE_BYTES))
    return 0;
  packet = (const u8 *)tags[0].ta_Arg;
  other = (const u8 *)(sPairs[index_].data + ((1 - lane_) * bytes));
  while(offset < (u32)bytes)
    {
      if(((u32)bytes - offset) < MUSIC_SAMPLE_BYTES)
        return 0;
      count = _music_fixture_halfword(packet + offset);
      packet_bytes = (((count + 2U) / 2U) * 4U);
      if((count == 0U) || (count > 4094U) ||
         (packet_bytes > ((u32)bytes - offset)) ||
         (_music_fixture_halfword(other + offset) != count))
        return 0;
      if(((count % 2U) == 0U) &&
         (_music_fixture_halfword(packet + ((offset + packet_bytes) - MUSIC_SAMPLE_BYTES)) != 0U))
        return 0;
      frames += count;
      offset += packet_bytes;
    }

  if(frames < MUSIC_OWNER_FRAMES_MIN)
    return 0;
  count = _music_fixture_halfword(packet);
  if(!inspect_words_)
    return 1;

  first = _music_fixture_halfword(packet + MUSIC_SAMPLE_BYTES);
  second = first;
  if(count > 1U)
    second = _music_fixture_halfword(packet + (2 * MUSIC_SAMPLE_BYTES));
  kprintf("SMOKE stereo DMA index=%ld lane=%ld address=%08lx\n",
          (s32)index_,
          (s32)lane_,
          (u32)tags[0].ta_Arg);
  kprintf("SMOKE stereo DMA count=%ld firstPCM=%04lx\n", count, first);
  if(count > 1U)
    kprintf("SMOKE stereo DMA secondPCM=%04lx\n", second);
  kprintf("SMOKE stereo DMA channels=%ld frames=%ld\n",
          (u32)tags[2].ta_Arg,
          (u32)tags[3].ta_Arg);
  kprintf("SMOKE stereo DMA bytes=%ld\n", (u32)tags[1].ta_Arg);
  if(lane_ == 0)
    return ((first == 0x2ee0U) && (second == 0x2ee0U));

  return ((first == 0xe0c0U) && (second == 0xe0c0U));
}


// The queue callback inspects both final DMA owners, never a host copy.
static
void
_music_fixture_queue_probe(int index_)
{
  int lane;

  if(g_MUSIC_FIXTURE_QUEUE_PROBES == 0)
    return;
  g_MUSIC_FIXTURE_QUEUE_PROBES--;
  for(lane = 0; lane < MUSIC_CHANNELS; lane++)
    {
      if(!_music_fixture_lane_format(index_, lane, 1))
        _music_panic(g_TRACK_PATH, "fixture planar DMA identity", -1);
    }
}


// Snapshot all eight real lane completions before the worker recycles any pair.
static
int
_music_fixture_sample_format(void)
{
  int index;
  int lane;

  g_MUSIC_FIXTURE_PENDING = 0U;
  g_MUSIC_FIXTURE_CUE_COUNT = 0;
  if(sQueueCount != sBufferCount)
    return 0;
  for(index = 0; index < sBufferCount; index++)
    {
      if(!sPairs[index].queued)
        return 0;
      for(lane = 0; lane < MUSIC_CHANNELS; lane++)
        {
          if(!_music_fixture_lane_format(index, lane, 0))
            return 0;
          if((sPairs[index].pending & sPairs[index].signal[lane]) == 0U)
            return 0;
          g_MUSIC_FIXTURE_PENDING |= sPairs[index].signal[lane];
          g_MUSIC_FIXTURE_CUE_COUNT++;
        }
    }

  return (g_MUSIC_FIXTURE_PENDING == sSpoolSignals);
}


// Sleep only on a temporary cue. Inspect, never consume or re-signal, DMA bits.
static
void
_music_fixture_wait_pending(u32 pending_)
{
  Item cue;
  AudioTime deadline;

  if(pending_ == 0U)
    _music_panic(g_TRACK_PATH, "fixture missing DMA wait target", -1);
  cue = CreateCue(NULL);
  _music_require(cue, "fixture create DMA pacing cue");
  deadline = (GetAudioTime() + (u32)MusicFixturePhase_WAIT_TICKS);
  while((GetCurrentSignals() & pending_) != pending_)
    {
      if((s32)(GetAudioTime() - deadline) >= 0)
        _music_panic(g_TRACK_PATH, "fixture actual DMA cue deadline", -1);
      _music_require(SleepUntilTime(cue, (GetAudioTime() + 1U)),
                     "fixture await actual DMA cues");
    }

  _music_require(DeleteCue(cue), "fixture delete DMA pacing cue");
}


// Report only real cue bits and public DMA cursors; never manufacture completion.
static
void
_music_fixture_signal_snapshot(u32 required_, u32 observed_)
{
  int index;
  s32 left;
  s32 right;

  kprintf("SMOKE music cue deadline required=%08lx observed=%08lx current=%08lx\n",
          required_,
          observed_,
          GetCurrentSignals());
  kprintf("SMOKE music cue deadline queue=%ld head=%ld running=%ld\n",
          (s32)sQueueCount,
          (s32)sQueueHead,
          (s32)sDmaRunning);
  for(index = 0; index < sBufferCount; index++)
    {
      left = WhereAttachment(sPairs[index].attachment[0]);
      right = WhereAttachment(sPairs[index].attachment[1]);
      kprintf("SMOKE music cue owner=%ld left=%08lx right=%08lx\n",
              (s32)index,
              sPairs[index].signal[0],
              sPairs[index].signal[1]);
      kprintf("SMOKE music cursor owner=%ld left=%ld right=%ld\n",
              (s32)index,
              left,
              right);
    }
}


// A missing real completion must diagnose the owned queue rather than hang forever.
static
u32
_music_fixture_collect_signals(u32 required_, u32 observed_)
{
  Item cue;
  u32 available;
  AudioTime deadline;

  cue = CreateCue(NULL);
  _music_require(cue, "fixture create coalesced command deadline cue");
  deadline = (GetAudioTime() + (u32)MusicFixturePhase_WAIT_TICKS);
  while((observed_ & required_) != required_)
    {
      available = (GetCurrentSignals() & (required_ & ~observed_));
      if(available != 0U)
        observed_ |= (u32)WaitSignal(available);
      if((observed_ & required_) == required_)
        break;
      if((s32)(GetAudioTime() - deadline) >= 0)
        {
          _music_fixture_signal_snapshot(required_, observed_);
          _music_panic(g_TRACK_PATH, "fixture coalesced real cue deadline", -1);
        }

      _music_require(SleepUntilTime(cue, (GetAudioTime() + 1U)),
                     "fixture await coalesced command and real DMA cues");
    }

  _music_require(DeleteCue(cue), "fixture delete coalesced command deadline cue");
  return observed_;
}


// Called after a real read and retirement, before any queue/link decision.
static
void
_music_fixture_after_read(int index_)
{
  int owner;

  if(g_MUSIC_FIXTURE_PACE)
    {
      if((sQueueCount < 2) || sPairs[index_].queued)
        _music_panic(g_TRACK_PATH, "fixture pacing needs live successor", -1);
      owner = sQueued[sQueueHead];
      _music_fixture_wait_pending(sPairs[owner].pending);
      g_MUSIC_FIXTURE_PACED_READS++;
    }

  if(g_MUSIC_FIXTURE_LATE_READ)
    {
      if((sQueueCount < 1) || sPairs[index_].queued)
        _music_panic(g_TRACK_PATH, "fixture late link needs queued tail", -1);
      owner = sQueued[(((sQueueHead + sQueueCount) - 1) % sBufferCount)];
      _music_fixture_wait_pending(sPairs[owner].pending);
      g_MUSIC_FIXTURE_LATE_READ = 0;
      g_MUSIC_FIXTURE_LATE_OBSERVED++;
    }
}


// Coalesce the real task's eight completion cues with its real caller command.
// Holding service until every DMA lane drains forces the lost-wake interleaving.
static
u32
_music_fixture_wait_signals(u32 mask_)
{
  u32 signals = (u32)WaitSignal(mask_);
  u32 required;
  int head;

  if(g_MUSIC_FIXTURE_HEAD_COMMAND)
    {
      if(sQueueCount < 2)
        _music_panic(g_TRACK_PATH, "fixture head coalesce needs successor", -1);
      head = sQueued[sQueueHead];
      required = ((u32)g_MUSIC_COMMAND_SIGNAL | sPairs[head].pending);
      signals = _music_fixture_collect_signals(required, signals);

      if((signals & sSpoolSignals) == sSpoolSignals)
        _music_panic(g_TRACK_PATH, "fixture head coalesce drained whole queue", -1);
      g_MUSIC_FIXTURE_HEAD_COMMAND = 0;
      g_MUSIC_FIXTURE_HEAD_OBSERVED++;
      return signals;
    }

  if(!g_MUSIC_FIXTURE_DRAIN)
    return signals;

  required = ((u32)g_MUSIC_COMMAND_SIGNAL | sSpoolSignals);
  signals = _music_fixture_collect_signals(required, signals);

  g_MUSIC_FIXTURE_COMPLETED = (signals & sSpoolSignals);
  g_MUSIC_FIXTURE_POSITION = sPayloadPos;
  g_MUSIC_FIXTURE_FRAME_POSITION = g_MUSIC_READ_FRAME;
  g_MUSIC_FIXTURE_FILE = sFile;
  g_MUSIC_FIXTURE_REQUEST = g_MUSIC_READ_ITEM;
  g_MUSIC_FIXTURE_SAMPLE_FORMAT = _music_fixture_sample_format();
  g_MUSIC_FIXTURE_DRAIN = 0;
  return signals;
}


static
long
_music_fixture_advanced_position(long position_, u32 frame_)
{
  u32 counts[MUSIC_OWNER_PACKETS_MAX];
  int index;

  for(index = 0; index < sBufferCount; index++)
    {
      if(position_ == sPayloadBytes)
        {
          position_ = 0;
          frame_ = 0;
        }

      _music_owner_packets(frame_, counts);
      position_ += (long)_music_owner_bytes(counts);
      frame_ += (counts[0] + counts[1]);
    }

  return position_;
}


static
int
_music_fixture_stopped_ownership(void)
{
  int index;

  if((sPlaying != 0) || (sFile >= 0) || (g_MUSIC_READ_ITEM >= 0) ||
     (g_MUSIC_READ_REQUEST != NULL) || (g_MUSIC_FILE_BLOCKS != 0U) ||
     (sPayloadBytes != 0) || (sPayloadPos != 0) || (g_MUSIC_READ_FRAME != 0U) ||
     (sSpoolSignals != 0U) || (sQueueCount != 0) || (sDmaRunning != 0))
    return 0;
  for(index = 0; index < sBufferCount; index++)
    {
      if((sPairs[index].queued != 0) || (sPairs[index].pending != 0U))
        return 0;
    }

  return 1;
}


// The caller waits with its own cue while the worker delays on real DMA cues.
static
void
_music_fixture_wait_paced_read(void)
{
  Item cue;
  AudioTime deadline;

  cue = CreateCue(NULL);
  _music_require(cue, "fixture create paced command cue");
  deadline = (GetAudioTime() + (u32)MusicFixturePhase_WAIT_TICKS);
  while(g_MUSIC_FIXTURE_PACED_READS == 0)
    {
      if((s32)(GetAudioTime() - deadline) >= 0)
        _music_panic(g_TRACK_PATH, "fixture paced read deadline", -1);
      _music_require(SleepUntilTime(cue, (GetAudioTime() + 1U)),
                     "fixture wait for paced read");
    }

  _music_require(DeleteCue(cue), "fixture delete paced command cue");
}


static
int
_music_fixture_has_paired_wake(void)
{
  int tail;
  u32 pending;

  if((sPlaying == 0) || (sDmaRunning == 0) || (sQueueCount == 0))
    return 0;
  tail = sQueued[(((sQueueHead + sQueueCount) - 1) % sBufferCount)];
  pending = (sPairs[tail].signal[0] | sPairs[tail].signal[1]);
  return ((pending != 0U) && (sPairs[tail].pending == pending) &&
          ((sSpoolSignals & pending) == pending));
}


// One real completion per read must not keep the dispatcher from acknowledging.
static
int
_music_fixture_paced_command(int ensure_)
{
  const char *path = "Jazz/MUS/SONG0.MUS";
  const char *command = "STOP";
  int before;
  int reads;
  int queued;
  int matched;

  g_MUSIC_FIXTURE_QUEUE_PROBES = 0;
  MusicPlay(path);
  g_MUSIC_FIXTURE_PACED_READS = 0;
  g_MUSIC_FIXTURE_PACE = 1;
  _music_fixture_wait_paced_read();
  before = g_MUSIC_FIXTURE_PACED_READS;
  if(ensure_)
    {
      command = "ENSURE";
      MusicEnsurePlaying(path);
    }
  else
    MusicStop();

  reads = (g_MUSIC_FIXTURE_PACED_READS - before);
  g_MUSIC_FIXTURE_PACE = 0;
  queued = sQueueCount;
  matched = ((reads >= 0) && (reads <= MusicFixturePhase_MAX_PACED_READS));
  if(ensure_)
    {
      matched = (_music_fixture_has_paired_wake() && matched);
      MusicStop();
    }

  kprintf("SMOKE music paced command=%s reads=%ld queue=%ld\n",
          command,
          (s32)reads,
          (s32)queued);
  return (_music_fixture_stopped_ownership() && matched);
}


int
music_smoke_refill_dispatch(void)
{
  int matched;

  matched = _music_fixture_paced_command(1);
  return (_music_fixture_paced_command(0) && matched);
}


// Retire one head with ENSURE, then let the real tail finish during its refill.
int
music_smoke_late_link(void)
{
  const char *path = "Jazz/MUS/SONG0.MUS";
  int matched;

  g_MUSIC_FIXTURE_QUEUE_PROBES = 0;
  MusicPlay(path);
  g_MUSIC_FIXTURE_HEAD_OBSERVED = 0;
  g_MUSIC_FIXTURE_LATE_OBSERVED = 0;
  g_MUSIC_FIXTURE_LATE_READ = 1;
  g_MUSIC_FIXTURE_HEAD_COMMAND = 1;
  MusicEnsurePlaying(path);
  matched = ((g_MUSIC_FIXTURE_HEAD_OBSERVED == 1) &&
             (g_MUSIC_FIXTURE_LATE_OBSERVED == 1) &&
             (g_MUSIC_FIXTURE_LATE_READ == 0) &&
             (g_MUSIC_FIXTURE_HEAD_COMMAND == 0) &&
             _music_fixture_has_paired_wake());
  kprintf("SMOKE music late-link head=%ld tail=%ld queue=%ld\n",
          (s32)g_MUSIC_FIXTURE_HEAD_OBSERVED,
          (s32)g_MUSIC_FIXTURE_LATE_OBSERVED,
          (s32)sQueueCount);
  MusicStop();
  return (_music_fixture_stopped_ownership() && matched);
}


// ENSURE must consume all coalesced cues, refill four compact-aware blocks,
// and restart both FIFOs atomically without replacing the open track.
static
int
_music_fixture_drain_ensure(const char *path_)
{
  long expected;

  g_MUSIC_FIXTURE_COMPLETED = 0U;
  g_MUSIC_FIXTURE_SAMPLE_FORMAT = 0;
  g_MUSIC_FIXTURE_DRAIN = 1;
  MusicEnsurePlaying(path_);
  expected = _music_fixture_advanced_position(g_MUSIC_FIXTURE_POSITION,
                                             g_MUSIC_FIXTURE_FRAME_POSITION);
  return ((g_MUSIC_FIXTURE_COMPLETED != 0U) &&
          (g_MUSIC_FIXTURE_COMPLETED == g_MUSIC_FIXTURE_PENDING) &&
          (g_MUSIC_FIXTURE_CUE_COUNT == (sBufferCount * MUSIC_CHANNELS)) &&
          (g_MUSIC_FIXTURE_SAMPLE_FORMAT != 0) &&
          (sFile == g_MUSIC_FIXTURE_FILE) &&
          (g_MUSIC_READ_ITEM == g_MUSIC_FIXTURE_REQUEST) && (sPayloadPos == expected) &&
          (sQueueCount == sBufferCount) && (sSpoolSignals != 0U) &&
          (sDmaRunning != 0));
}


int
music_smoke_drain_ensure(const char *path_)
{
  int matched;

  MusicPlay(path_);
  matched = _music_fixture_drain_ensure(path_);
  // A second coincident command must remain serviceable, and STOP must leave
  // neither queued DMA ownership nor an open track after its acknowledgement.
  matched = (_music_fixture_drain_ensure(path_) && matched);
  g_MUSIC_FIXTURE_DRAIN = 1;
  MusicStop();
  return (_music_fixture_stopped_ownership() && matched);
}


static
s32
_music_fixture_mixer_gain(Item knob_)
{
  TagArg tags[2];

  tags[0].ta_Tag = AF_TAG_CURRENT;
  tags[0].ta_Arg = NULL;
  tags[1].ta_Tag = TAG_END;
  tags[1].ta_Arg = NULL;
  _music_require(GetAudioItemInfo(knob_, tags), "fixture query owned music mixer lane");
  return (s32)tags[0].ta_Arg;
}


static
int
_music_fixture_transition_gains(u32 expected_)
{
  return ((_music_fixture_mixer_gain(sLeftGain) == (s32)expected_) &&
          (_music_fixture_mixer_gain(sRightGain) == (s32)expected_));
}


// Cursor comparisons concern the same live attachment only. A naturally
// retired head may advance while the parent changes knobs; it is not a seek.
static
int
_music_fixture_transition_cursor(u32 music_, u32 sfx_)
{
  Item file = sFile;
  Item request = g_MUSIC_READ_ITEM;
  const char *path = g_TRACK_PATH;
  Item sampler = sSampler;
  Item attachment = sPairs[sQueued[sQueueHead]].attachment[0];
  s32 before = WhereAttachment(attachment);
  s32 after;

  audio_transition_set_levels(music_, sfx_);
  after = WhereAttachment(attachment);
  if((sFile != file) || (g_MUSIC_READ_ITEM != request) ||
     (g_TRACK_PATH != path) || (sSampler != sampler) ||
     !sPlaying || !sDmaRunning || (g_MUSIC_GAIN != MUSIC_MAX_GAIN))
    return 0;

  if((attachment == sPairs[sQueued[sQueueHead]].attachment[0]) &&
     (before >= 0) && (after >= 0) && (after < before))
    return 0;

  return 1;
}


// The constant stereo fixture makes the real DSP multiplier independently
// observable at both sampler outputs and the accumulated DAC, including zero.
static
int
_music_fixture_transition_pcm(Item left_probe_,
                              Item right_probe_,
                              Item sampler_left_probe_,
                              Item sampler_right_probe_,
                              u32 gain_)
{
  s32 left;
  s32 right;
  s32 source_left;
  s32 source_right;
  s32 expected_left;
  s32 expected_right;
  u32 attempt;

  for(attempt = 0; attempt < 32768U; attempt++)
    {
      _music_require(ReadProbe(sampler_left_probe_, &source_left),
                     "fixture read fading left sampler");
      _music_require(ReadProbe(sampler_right_probe_, &source_right),
                     "fixture read fading right sampler");
      _music_require(ReadProbe(left_probe_, &left), "fixture read fading left DAC");
      _music_require(ReadProbe(right_probe_, &right), "fixture read fading right DAC");
      expected_left = ((source_left * (s32)gain_) / 32768);
      expected_right = ((source_right * (s32)gain_) / 32768);
      // Signed DSP shifts can round one below C89 signed division toward zero.
      if((source_left > 0) && (source_right < 0) &&
         (left >= (expected_left - 1)) && (left <= expected_left) &&
         (right >= (expected_right - 1)) && (right <= expected_right))
        return 1;
    }

  return 0;
}


static
int
_music_fixture_transition_controls(void)
{
  u32 step;
  u32 music;
  u32 sfx;
  int matched;

  audio_transition_begin(140U, 180U);
  matched = _music_fixture_transition_gains(8192U);
  for(step = 0; step < 25U; step++)
    audio_transition_step(AudioTransitionStage_WORLD);

  audio_transition_get_levels(&music, &sfx);
  matched = ((music == 90U) && (sfx == 80U) &&
             _music_fixture_transition_gains(((8192U * 90U) / 140U)) && matched);
  audio_transition_step(AudioTransitionStage_PALETTE);
  matched = (_music_fixture_transition_gains(((8192U * 86U) / 140U)) && matched);
  audio_transition_step(AudioTransitionStage_CLEANUP);
  matched = (_music_fixture_transition_gains(((8192U * 82U) / 140U)) && matched);
  matched = (_music_fixture_transition_cursor(90U, 80U) && matched);
  return (_music_fixture_transition_gains(((8192U * 90U) / 140U)) && matched);
}


static
int
_music_fixture_transition_pass(Item left_probe_,
                              Item right_probe_,
                              Item sampler_left_probe_,
                              Item sampler_right_probe_)
{
  SaveSettings settings = gSave.settings;
  int matched = _music_fixture_transition_controls();

  matched = (_music_fixture_drain_ensure("Jazz/MUS/STEREO.MUS") &&
             _music_fixture_transition_gains(((8192U * 90U) / 140U)) && matched);

  matched = (_music_fixture_transition_pcm(left_probe_,
                                           right_probe_,
                                           sampler_left_probe_,
                                           sampler_right_probe_,
                                           ((8192U * 90U) / 140U)) && matched);
  MusicSetVolume(50);
  matched = ((g_MUSIC_GAIN == 4096U) &&
             _music_fixture_transition_gains(((4096U * 90U) / 140U)) && matched);
  MusicSetVolume(100);
  matched = (_music_fixture_transition_cursor(1U, 1U) && matched);
  matched = (audio_transition_is_done() &&
             _music_fixture_transition_gains(0U) && matched);
  matched = (_music_fixture_transition_pcm(left_probe_,
                                           right_probe_,
                                           sampler_left_probe_,
                                           sampler_right_probe_,
                                           0U) && matched);
  MusicSetVolume(0);
  audio_transition_step(AudioTransitionStage_WORLD);
  audio_transition_step(AudioTransitionStage_PALETTE);
  audio_transition_step(AudioTransitionStage_CLEANUP);
  matched = ((g_MUSIC_GAIN == 0U) && _music_fixture_transition_gains(0U) && matched);
  audio_transition_reset();
  matched = ((g_MUSIC_GAIN == 0U) && _music_fixture_transition_gains(0U) && matched);
  MusicSetVolume(100);
  matched = (_music_fixture_transition_pcm(left_probe_,
                                           right_probe_,
                                           sampler_left_probe_,
                                           sampler_right_probe_,
                                           8192U) && matched);
  matched = ((memcmp(&settings, &gSave.settings, sizeof(settings)) == 0) && matched);
  kprintf("SMOKE music native postmix envelope DAC mute settings cursor reset=%ld\n",
          (s32)matched);
  return matched;
}



static
int
_music_fixture_stopped_dac(Item left_probe_, Item right_probe_)
{
  s32 left = 1;
  s32 right = 1;
  u32 i;

  for(i = 0; (i < 32768U) && ((left != 0) || (right != 0)); i++)
    {
      _music_require(ReadProbe(left_probe_, &left), "fixture read stopped left DAC");
      _music_require(ReadProbe(right_probe_, &right), "fixture read stopped right DAC");
    }

  kprintf("SMOKE stereo stopped DAC left=%ld right=%ld\n", left, right);
  return ((left == 0) && (right == 0));
}

// Probe the accumulated DAC feed from the constant (+12000,-8000) planar file,
// not connection names; repeat after full DMA starvation and atomic restart.
static
int
_music_fixture_stereo_identity(Item left_probe_,
                               Item right_probe_,
                               Item sampler_left_probe_,
                               Item sampler_right_probe_)
{
  s32 left = 0;
  s32 right = 0;
  s32 sampler_left = 0;
  s32 sampler_right = 0;
  u32 i;
  int matched = 0;

  for(i = 0; (i < 32768U) && (matched == 0); i++)
    {
      _music_require(ReadProbe(left_probe_, &left), "fixture read left DAC");
      _music_require(ReadProbe(right_probe_, &right), "fixture read right DAC");
      _music_require(ReadProbe(sampler_left_probe_, &sampler_left),
                     "fixture read named left sampler");
      _music_require(ReadProbe(sampler_right_probe_, &sampler_right),
                     "fixture read named right sampler");
      // Fixed sampler gain and existing 100% mixer gain, allowing DSP rounding.
      // Neither mono nor reversed channel identity satisfies these bounds.
      matched = ((left > 2000) && (left < 2500) &&
                 (right < -1300) && (right > -1700));
    }

  kprintf("SMOKE stereo DAC left=%ld right=%ld\n", left, right);
  kprintf("SMOKE stereo named sampler left=%ld right=%ld\n", sampler_left, sampler_right);
  return matched;
}


static
int
_music_fixture_stereo_pass(void)
{
  Item tap;
  Item left_probe;
  Item right_probe;
  Item sampler_left_probe;
  Item sampler_right_probe;
  s32 left = 0;
  s32 right = 0;
  s32 left_gain;
  s32 right_gain;
  int matched;

  MusicSetVolume(100);
  tap = LoadInstrument("$audio/dsp/tapoutput.dsp", 0, 0);
  _music_require(tap, "fixture load DAC tap");
  _music_require(StartInstrument(tap, NULL), "fixture start DAC tap");
  left_probe = CreateProbe(tap, "LeftOutput", NULL);
  _music_require(left_probe, "fixture create left DAC probe");
  right_probe = CreateProbe(tap, "RightOutput", NULL);
  _music_require(right_probe, "fixture create right DAC probe");
  sampler_left_probe = CreateProbe(sSampler, "LeftOutput", NULL);
  _music_require(sampler_left_probe, "fixture create named left sampler probe");
  sampler_right_probe = CreateProbe(sSampler, "RightOutput", NULL);
  _music_require(sampler_right_probe, "fixture create named right sampler probe");
  _music_require(ReadProbe(left_probe, &left), "fixture read idle left DAC");
  _music_require(ReadProbe(right_probe, &right), "fixture read idle right DAC");
  kprintf("SMOKE stereo baseline DAC left=%ld right=%ld\n", left, right);
  MusicPlay("Jazz/MUS/STEREO.MUS");
  matched = _music_fixture_stereo_identity(left_probe,
                                          right_probe,
                                          sampler_left_probe,
                                          sampler_right_probe);
  g_MUSIC_FIXTURE_QUEUE_PROBES = sBufferCount;
  matched = (_music_fixture_drain_ensure("Jazz/MUS/STEREO.MUS") && matched);
  kprintf("SMOKE stereo drained ENSURE restart\n");
  matched = (_music_fixture_stereo_identity(left_probe,
                                           right_probe,
                                           sampler_left_probe,
                                           sampler_right_probe) && matched);
  // Query the retained production knobs without re-grabbing mixer resources.
  left_gain = _music_fixture_mixer_gain(sLeftGain);
  right_gain = _music_fixture_mixer_gain(sRightGain);
  kprintf("SMOKE stereo mixer active gains left=%ld right=%ld\n", left_gain, right_gain);
  matched = (_music_fixture_transition_pass(left_probe,
                                            right_probe,
                                            sampler_left_probe,
                                            sampler_right_probe) && matched);
  MusicStop();
  audio_transition_begin(140U, 180U);
  audio_transition_set_levels(1U, 1U);
  audio_transition_reset();
  // Silence must persist even when the user changes volume while no track plays.
  MusicSetVolume(MUSIC_DEFAULT_VOLUME);
  matched = (_music_fixture_stopped_ownership() &&
             _music_fixture_stopped_dac(left_probe, right_probe) &&
             (_music_fixture_mixer_gain(sLeftGain) == 0) &&
             (_music_fixture_mixer_gain(sRightGain) == 0) && matched);
  _music_require(DeleteProbe(sampler_right_probe), "fixture delete named right sampler probe");
  _music_require(DeleteProbe(sampler_left_probe), "fixture delete named left sampler probe");
  _music_require(DeleteProbe(right_probe), "fixture delete right DAC probe");
  _music_require(DeleteProbe(left_probe), "fixture delete left DAC probe");
  _music_require(StopInstrument(tap, NULL), "fixture stop DAC tap");
  _music_require(UnloadInstrument(tap), "fixture unload DAC tap");
  return matched;
}


int
music_smoke_stereo_output(void)
{
  int pass;
  int matched = 1;
  int current;

  for(pass = 0; pass < 6; pass++)
    {
      kprintf("SMOKE stereo start pass=%ld\n", (s32)pass);
      g_MUSIC_FIXTURE_QUEUE_PROBES = sBufferCount;
      current = _music_fixture_stereo_pass();
      matched = (current && matched);
    }

  return matched;
}


// Public V20 queries: head gain, sample rate (16.16 Hz), frames per audio tick.
static
void
_music_fixture_log_master_gain(const char *path_)
{
  TagArg tags[3];
  Err error;

  tags[0].ta_Tag = AF_TAG_AMPLITUDE;
  tags[0].ta_Arg = NULL;
  tags[1].ta_Tag = AF_TAG_SAMPLE_RATE;
  tags[1].ta_Arg = NULL;
  tags[2].ta_Tag = TAG_END;
  tags[2].ta_Arg = NULL;
  error = GetAudioFolioInfo(tags);
  if(error < 0)
    _music_panic(path_, "fixture public master gain query", error);

  kprintf("SMOKE PHASE master_gain=%ld path=%s\n", (u32)tags[0].ta_Arg, path_);
  kprintf("SMOKE PHASE CLOCK duration_frames=%lu sample_rate_f16=%08lx path=%s\n",
          GetAudioDuration(),
          (u32)tags[1].ta_Arg,
          path_);
}


// These are labeled capture windows, not an in-target claim of PCM equivalence.
// The host comparator owns canonical sequence/gain/loop-boundary verification.
static
void
_music_fixture_phase_window(const char *path_, u32 canonical_frames_)
{
  Item cue;
  AudioTime clock;
  AudioTime deadline;

  cue = CreateCue(NULL);
  _music_require(cue, "fixture create phase window cue");
  g_MUSIC_FIXTURE_QUEUE_PROBES = 0;
  MusicSetVolume(MusicFixturePhase_VOLUME);
  _music_fixture_log_master_gain(path_);
  clock = GetAudioTime();
  kprintf("SMOKE PHASE BEGIN path=%s canonical_frames=%ld volume=%ld\n",
          path_,
          canonical_frames_,
          (s32)MusicFixturePhase_VOLUME);
  kprintf("SMOKE PHASE BEGINCLOCK path=%s clock=%ld\n", path_, (u32)clock);
  MusicPlay(path_);
  deadline = (GetAudioTime() + (u32)MusicFixturePhase_CAPTURE_TICKS);
  _music_require(SleepUntilTime(cue, deadline), "fixture sustain phase capture window");
  MusicStop();
  clock = GetAudioTime();
  kprintf("SMOKE PHASE END path=%s canonical_frames=%ld volume=%ld\n",
          path_,
          canonical_frames_,
          (s32)MusicFixturePhase_VOLUME);
  kprintf("SMOKE PHASE ENDCLOCK path=%s clock=%ld\n", path_, (u32)clock);
  MusicSetVolume(MUSIC_DEFAULT_VOLUME);
  _music_require(DeleteCue(cue), "fixture delete phase window cue");
  if(!_music_fixture_stopped_ownership())
    _music_panic(path_, "fixture phase STOP ownership", -1);
}


void
music_smoke_phase_sequence(void)
{
  _music_fixture_phase_window("Jazz/MUS/PHASE.MUS", MusicFixturePhase_EVEN_FRAMES);
  _music_fixture_phase_window("Jazz/MUS/PHASEODD.MUS", MusicFixturePhase_ODD_FRAMES);
}
#else
extern int music_smoke_drain_ensure(const char *path_);
extern int music_smoke_stereo_output(void);
extern void music_smoke_phase_sequence(void);
extern int music_smoke_refill_dispatch(void);
extern int music_smoke_late_link(void);
extern void sfx_smoke_silence(void);

static
void
_check_music_worker(void)
{
  sfx_smoke_silence();
  _require(music_smoke_stereo_output(),
           "real stereo PCM preserves signed left/right through sampler and DAC mixer");
  _require(music_smoke_refill_dispatch(),
           "real paced DMA reads leave ENSURE and STOP dispatch bounded");
  _require(music_smoke_late_link(),
           "real completed-tail link restarts paired DMA with future wake");
  music_smoke_phase_sequence();
  _require(music_smoke_drain_ensure("Jazz/MUS/MENUSNG.MUS"),
           "real music worker refills coincident drained ENSURE and stops");
  MusicPlay("Jazz/MUS/MENUSNG.MUS");
  MusicEnsurePlaying("Jazz/MUS/SONG0.MUS");
  MusicPlay("Jazz/MUS/MENUSNG.MUS");
  MusicStop();
}
#endif
