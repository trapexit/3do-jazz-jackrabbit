/*
 * Copyright (c) 2026. 3DO port of Jazz Jackrabbit (DOS).
 *
 * Looping background music streamed from MUS3 files.
 *
 * One fixed-rate dual-FIFO instrument consumes the left and right planes
 * together. Four paired DMA owners retain the 64KiB PCM budget. A worker
 * reads directly into those owners and links each lane through public audio
 * attachment APIs. Both first attachments start with one StartInstrument().
 * Commands acknowledge only after coincident completion cues are retired
 * and every available paired owner has been refilled.
 */

#include "music.h"

#include "3do/audio.h"
#include "debug.h"
#include "filefunctions.h"
#include "filesystem.h"
#include "io.h"
#include "item.h"
#include "kernel.h"
#include "mem.h"
#include "operror.h"

#include "assert.h"
#include "string.h"

#define MUSIC_RATE_HZ        44100   /* must match the offline render */
// 64KiB DMA ring retains the same physical budget: about 372ms of stereo PCM.
#define MUSIC_BUFFER_COUNT_MAX 4
#define MUSIC_BUFFER_BYTES (16 * 1024)
#define MUSIC_AMPLITUDE      0x5FFF  /* voice gain at start */
#define MUSIC_MAX_GAIN       0x2000  /* mixer channel gain at 100% */
#define MUSIC_DEFAULT_VOLUME 70      /* percent */
#define MUSIC_CHANNELS       2
#define MUSIC_SAMPLE_BYTES   2
#define MUSIC_FRAME_BYTES    (MUSIC_CHANNELS * MUSIC_SAMPLE_BYTES)
// Each mono packet is count + PCM + optional alignment word, at most 4096 words.
#define MUSIC_PACKET_FRAMES 4094U
// Original soundspooler.c:2005-2015: about 1.45ms minimum attachment duration.
#define MUSIC_OWNER_FRAMES_MIN 64U
#define MUSIC_OWNER_PACKETS_MAX 2
#define MUSIC_GAIN_RATIO_SHIFT 16
#define MUSIC_GAIN_RATIO_MASK 0xFFFFU
#define MUSIC_GAIN_RATIO_UNITY ((1U << MUSIC_GAIN_RATIO_SHIFT) | 1U)

// M3B1 wraps the grouped-planar payload in a header sector and final sector padding.
#define MUSIC_BLOCK_MAGIC "M3B1"
#define MUSIC_FILE_BLOCK_BYTES 2048U
#define MUSIC_FILE_BLOCK_MASK (MUSIC_FILE_BLOCK_BYTES - 1U)
#define MUSIC_PAYLOAD_START MUSIC_FILE_BLOCK_BYTES
#define MUSIC_FILE_MAX_BYTES (0x7FFFFFFFU & ~MUSIC_FILE_BLOCK_MASK)

static Item sMixer = -1;
static Item sSampler = -1;
static Item sLeftGain = -1;
static Item sRightGain = -1;
typedef struct MusicPair
{
    Item sample[MUSIC_CHANNELS];
    Item attachment[MUSIC_CHANNELS];
    Item cue[MUSIC_CHANNELS];
    u32 signal[MUSIC_CHANNELS];
    u32 pending;
    long bytes;
    char *data;
    int queued;
} MusicPair;

static MusicPair sPairs[MUSIC_BUFFER_COUNT_MAX];
static int sQueued[MUSIC_BUFFER_COUNT_MAX];
static int sQueueHead;
static int sQueueCount;
static int sDmaRunning;
static int sReady = 0;
static int sPlaying = 0;
static u32 g_MUSIC_GAIN;
// One ARM word publishes both fields atomically to the refill worker.
static volatile u32 g_TRANSITION_RATIO = MUSIC_GAIN_RATIO_UNITY;

static Item sFile = -1;
static Item g_MUSIC_READ_ITEM = -1;
static IOReq *g_MUSIC_READ_REQUEST;
static u32 g_MUSIC_FILE_BLOCKS;
static const char *g_TRACK_PATH;
static long sPayloadBytes;      /* encoded packet extent, not canonical PCM bytes */
static long sPayloadPos;        /* next encoded byte to read */
static u32 sPCMFrames;          /* canonical full-song frame count */
static u32 g_MUSIC_READ_FRAME;  // next canonical frame at an owner boundary

static char *sBuffers[MUSIC_BUFFER_COUNT_MAX];
static int sBufferCount;       /* ring buffers actually allocated */
static int sBufferBytes;       /* size of each ring buffer */
static u32 sSpoolSignals;      /* paired completion cues not yet processed */
static int sNextBuf;           /* next ring buffer to refill and queue */

static Item g_MUSIC_THREAD = -1;
static Item g_MUSIC_PARENT;
static s32 g_MUSIC_ACK;
static volatile s32 g_MUSIC_COMMAND_SIGNAL;
static volatile Err g_MUSIC_RESULT;
static volatile int g_MUSIC_COMMAND;
static const char * volatile g_MUSIC_REQUEST_PATH;

enum
  {
    MUSIC_COMMAND_PLAY = 1,
    MUSIC_COMMAND_STOP = 2,
    MUSIC_COMMAND_ENSURE = 3
  };

static void _music_worker(void);


static char sMixerName[] = "$audio/dsp/mixer4x2.dsp";
static char sSamplerName[] = "$audio/dsp/fixeddualmono.dsp";
static char sLeftGainName[] = "LeftGain0";
static char sRightGainName[] = "RightGain1";

static
void
_music_panic(const char *path_, const char *phase_, Err error_)
{
  kprintf("music required track %s phase=%s error=%ld\n",
          (path_ != NULL) ? path_ : "(none)",
          phase_,
          (s32)error_);
  if(error_ < 0)
    PrintfSysErr(error_);
  for(;;)
    {
      // Required-track failure intentionally never returns or substitutes a cue.
    }
}


static
void
_music_read_sectors(char *dst_, u32 bytes_, u32 first_block_, const char *phase_)
{
  IOInfo info;
  Err error;
  Err completed;
  s32 actual;
  u32 blocks = (bytes_ / MUSIC_FILE_BLOCK_BYTES);

  assert((g_MUSIC_READ_ITEM >= 0) && (g_MUSIC_READ_REQUEST != NULL));
  if((dst_ == NULL) || (((u32)dst_ & 3U) != 0U) ||
     (bytes_ == 0U) || ((bytes_ & MUSIC_FILE_BLOCK_MASK) != 0U) ||
     (bytes_ > MUSIC_BUFFER_BYTES) || (first_block_ >= g_MUSIC_FILE_BLOCKS) ||
     (blocks > (g_MUSIC_FILE_BLOCKS - first_block_)))
    _music_panic(g_TRACK_PATH, "block read window", -1);

  memset(&info, 0, sizeof(info));
  info.ioi_Command = CMD_READ;
  info.ioi_Offset = (s32)first_block_;
  info.ioi_Recv.iob_Buffer = dst_;
  info.ioi_Recv.iob_Len = (s32)bytes_;
  error = DoIO(g_MUSIC_READ_ITEM, &info);
  completed = g_MUSIC_READ_REQUEST->io_Error;
  actual = g_MUSIC_READ_REQUEST->io_Actual;
  if((error < 0) || (completed < 0) || (actual != info.ioi_Recv.iob_Len))
    {
      kprintf("music block=%ld requested=%ld actual=%ld submit=%ld completion=%ld\n",
              info.ioi_Offset, info.ioi_Recv.iob_Len, actual, error, completed);
      if(error >= 0)
        error = ((completed < 0) ? completed : -1);
      _music_panic(g_TRACK_PATH, phase_, error);
    }
}


static
void
_music_open_disk(const char *path_, FileStatus *status_)
{
  IOInfo info;
  Err error;

  sFile = OpenDiskFile((char *)path_);
  if(sFile < 0)
    _music_panic(path_, "open disk file", sFile);
  g_MUSIC_READ_ITEM = CreateIOReq(NULL, 0, sFile, 0);
  if(g_MUSIC_READ_ITEM < 0)
    _music_panic(path_, "create disk request", g_MUSIC_READ_ITEM);
  g_MUSIC_READ_REQUEST = (IOReq *)LookupItem(g_MUSIC_READ_ITEM);
  if(g_MUSIC_READ_REQUEST == NULL)
    _music_panic(path_, "lookup disk request", -1);
  memset(status_, 0, sizeof(*status_));
  memset(&info, 0, sizeof(info));
  info.ioi_Command = CMD_STATUS;
  info.ioi_Flags = IO_QUICK;
  info.ioi_Recv.iob_Buffer = status_;
  info.ioi_Recv.iob_Len = sizeof(*status_);
  error = DoIO(g_MUSIC_READ_ITEM, &info);
  if(error < 0)
    _music_panic(path_, "file status", error);
  if(g_MUSIC_READ_REQUEST->io_Error < 0)
    _music_panic(path_, "file status completion", g_MUSIC_READ_REQUEST->io_Error);
  // Portfolio's file driver does not publish io_Actual for CMD_STATUS.
  if(status_->fs.ds_MaximumStatusSize < sizeof(*status_))
    _music_panic(path_, "short file status", -1);
}


static
u32
_music_round_block(u32 bytes_)
{
  return ((bytes_ + MUSIC_FILE_BLOCK_MASK) & ~MUSIC_FILE_BLOCK_MASK);
}


/* Release everything MusicInit() may have created so far; safe on a
 * partially initialized module. */
static void MusicRollback(void)
{
    int i;
    int lane;

    for(i = 0; i < MUSIC_BUFFER_COUNT_MAX; i++)
        {
            for(lane = 0; lane < MUSIC_CHANNELS; lane++)
                {
                    if(sPairs[i].attachment[lane] >= 0)
                        {
                            DetachSample(sPairs[i].attachment[lane]);
                            sPairs[i].attachment[lane] = -1;
                        }
                    if(sPairs[i].sample[lane] >= 0)
                        {
                            UnloadSample(sPairs[i].sample[lane]);
                            sPairs[i].sample[lane] = -1;
                        }
                    if(sPairs[i].cue[lane] >= 0)
                        {
                            DeleteCue(sPairs[i].cue[lane]);
                            sPairs[i].cue[lane] = -1;
                        }
                }
        }

    for (i = 0; i < MUSIC_BUFFER_COUNT_MAX; i++)
        {
            if (sBuffers[i] != NULL)
                {
                    FreeMem(sBuffers[i], sBufferBytes);
                    sBuffers[i] = NULL;
                }
        }

    if (sLeftGain >= 0)
        {
            ReleaseKnob(sLeftGain);
            sLeftGain = -1;
        }

    if (sRightGain >= 0)
        {
            ReleaseKnob(sRightGain);
            sRightGain = -1;
        }

    if (sSampler >= 0)
        {
            UnloadInstrument(sSampler);
            sSampler = -1;
        }

    if (sMixer >= 0)
        {
            StopInstrument(sMixer, NULL);
            UnloadInstrument(sMixer);
            sMixer = -1;
        }
}

/* The audio folio itself stays open: SfxInit() may hold its own open,
 * and the folio does not refcount per caller. */

// Deterministic grouped-owner layout; mirrors musenc.owner_packets().
static
void
_music_owner_packets(u32 position_, u32 *counts_)
{
  u32 tail = (sPCMFrames % MUSIC_PACKET_FRAMES);
  u32 split;

  counts_[1] = 0;
  if(sPCMFrames < MUSIC_OWNER_FRAMES_MIN)
    {
      counts_[0] = (sPCMFrames *
                    (((MUSIC_OWNER_FRAMES_MIN + sPCMFrames) - 1U) / sPCMFrames));
      return;
    }

  if((sPCMFrames > MUSIC_PACKET_FRAMES) &&
     (tail != 0U) && (tail < MUSIC_OWNER_FRAMES_MIN))
    {
      split = ((sPCMFrames - tail) - MUSIC_PACKET_FRAMES);
      counts_[0] = MUSIC_PACKET_FRAMES;
      if(position_ == split)
        counts_[0] = (MUSIC_PACKET_FRAMES - MUSIC_OWNER_FRAMES_MIN);
      else if(position_ > split)
        {
          counts_[0] = MUSIC_OWNER_FRAMES_MIN;
          counts_[1] = tail;
        }

      return;
    }

  counts_[0] = (sPCMFrames - position_);
  if(counts_[0] > MUSIC_PACKET_FRAMES)
    counts_[0] = MUSIC_PACKET_FRAMES;
}


static
u32
_music_packet_bytes(u32 frames_)
{
  return (((frames_ + 2U) & ~1U) * MUSIC_SAMPLE_BYTES);
}


static
u32
_music_owner_bytes(const u32 *counts_)
{
  u32 bytes = _music_packet_bytes(counts_[0]);

  if(counts_[1] != 0U)
    bytes += _music_packet_bytes(counts_[1]);
  return (bytes * MUSIC_CHANNELS);
}


// Check the DSP's packet control words before exposing the logical owner.
static
void
_music_validate_owner(const char *owner_, long bytes_, const u32 *counts_)
{
  const u8 *packet;
  u32 packet_bytes;
  u32 count;
  int lane;
  int index;

  for(lane = 0; lane < MUSIC_CHANNELS; lane++)
    {
      packet = ((const u8 *)owner_ + (lane * (bytes_ / MUSIC_CHANNELS)));
      for(index = 0; index < MUSIC_OWNER_PACKETS_MAX; index++)
        {
          if(counts_[index] == 0U)
            break;
          count = (((u32)packet[0] << 8) | (u32)packet[1]);
          if(count != counts_[index])
            _music_panic(g_TRACK_PATH, "M3B1 packet frame count", -1);
          packet_bytes = _music_packet_bytes(count);
          if(((count & 1U) == 0U) &&
             ((packet[(packet_bytes - 2U)] != 0) || (packet[(packet_bytes - 1U)] != 0)))
            _music_panic(g_TRACK_PATH, "M3B1 packet alignment word", -1);
          packet += packet_bytes;
        }
    }
}


// One read fills the final grouped-planar owner; never copy/repack target PCM.
static
long
MusicReadBlock(char **view_, char *dst_)
{
  u32 counts[MUSIC_OWNER_PACKETS_MAX];
  u32 position;
  u32 lead;
  u32 transfer;
  long bytes;

  assert(sFile >= 0);
  if(sPayloadPos == sPayloadBytes)
    {
      sPayloadPos = 0;
      g_MUSIC_READ_FRAME = 0;
    }

  _music_owner_packets(g_MUSIC_READ_FRAME, counts);
  bytes = (long)_music_owner_bytes(counts);
  if((bytes <= 0) || (bytes > (sPayloadBytes - sPayloadPos)))
    _music_panic(g_TRACK_PATH, "block owner extent", -1);
  position = (MUSIC_PAYLOAD_START + (u32)sPayloadPos);
  lead = (position & MUSIC_FILE_BLOCK_MASK);
  transfer = _music_round_block((lead + (u32)bytes));
  assert((lead & 3U) == 0U);

  // The grouped tiny tail overlaps the preceding sector, but each read goes
  // into a retired owner. DMA sees only the aligned logical subview.
  _music_read_sectors(dst_, transfer, (position / MUSIC_FILE_BLOCK_BYTES), "block read");
  *view_ = (dst_ + lead);
  _music_validate_owner(*view_, bytes, counts);
  g_MUSIC_READ_FRAME += (counts[0] + counts[1]);
  sPayloadPos += bytes;
  return bytes;
}

static void _music_require(Err error_, const char *phase_);
static void _music_set_output_gain(u32 gain_);

// Neither plane can be reused until BOTH real DMA completion cues have arrived.
static void _music_process_signals(u32 completed)
{
    int i;

    sSpoolSignals &= ~completed;
    for(i = 0; i < sBufferCount; i++)
        sPairs[i].pending &= ~completed;
    while(sQueueCount > 0)
        {
            i = sQueued[sQueueHead];
            if(sPairs[i].pending != 0U)
                break;
            sPairs[i].queued = 0;
            sQueueHead = (sQueueHead + 1) % sBufferCount;
            sQueueCount--;
        }
}

static void _music_retire_current(void)
{
    u32 completed = GetCurrentSignals() & sSpoolSignals;

    if(completed != 0U)
        {
            WaitSignal(completed);
            _music_process_signals(completed);
        }
}

// WhereAttachment is the public V20 DMA cursor API. Attachment AF_TAG_STATUS
// queries are not implemented by the original folio. A finished attachment may
// report a negative/out-of-range byte offset; that is not an activity status.
static int _music_attachment_reached(Item attachment, long lane_bytes)
{
    s32 where = WhereAttachment(attachment);

    if((where == AF_ERR_BADITEM) || (where == AF_ERR_UNIMPLEMENTED))
        _music_panic(g_TRACK_PATH, "query linked DMA cursor", where);
    // The endpoint also proves that this successor's DMA region was reached.
    return ((where >= 0) && ((long)where <= lane_bytes));
}

// Only the two first attachments auto-start. The folio prepares both FIFOs
// before linking this instrument's code into the DSP execution chain.
static Err _music_start_queue(void)
{
    MusicPair *first;
    Err err;
    int lane;

    assert((sQueueCount > 0) && !sDmaRunning);
    first = &sPairs[sQueued[sQueueHead]];
    for(lane = 0; lane < MUSIC_CHANNELS; lane++)
        {
            err = SetAudioItemInfoVA(first->attachment[lane],
                                    AF_TAG_CLEAR_FLAGS, AF_ATTF_NOAUTOSTART,
                                    TAG_END);
            if(err < 0)
                return err;
        }
    err = StartInstrumentVA(sSampler, AF_TAG_AMPLITUDE, MUSIC_AMPLITUDE, TAG_END);
    if(err < 0)
        return err;
    sDmaRunning = 1;
    for(lane = 0; lane < MUSIC_CHANNELS; lane++)
        {
            err = SetAudioItemInfoVA(first->attachment[lane],
                                    AF_TAG_SET_FLAGS, AF_ATTF_NOAUTOSTART,
                                    TAG_END);
            if(err < 0)
                return err;
        }
    if(sPlaying)
        _music_set_output_gain(g_MUSIC_GAIN);
    return 0;
}

// Stop cancels both lanes before stale cues/links are retired. A newly read
// pair may be retained when a late LinkAttachments missed the old tail.
static void _music_reset_queue(int retain)
{
    u32 all_signals = 0;
    u32 stale;
    int i;
    int lane;

    _music_set_output_gain(0);
    _music_require(StopInstrument(sSampler, NULL), "stop paired sampler");
    sDmaRunning = 0;
    for(i = 0; i < sBufferCount; i++)
        {
            for(lane = 0; lane < MUSIC_CHANNELS; lane++)
                {
                    all_signals |= sPairs[i].signal[lane];
                    _music_require(LinkAttachments(sPairs[i].attachment[lane], 0),
                                   "clear paired attachment link");
                }
            sPairs[i].pending = 0;
            sPairs[i].queued = 0;
        }
    stale = GetCurrentSignals() & all_signals;
    if(stale != 0U)
        WaitSignal(stale);
    sQueueHead = 0;
    sQueueCount = 0;
    sSpoolSignals = 0;
    if(retain >= 0)
        {
            sQueued[0] = retain;
            sQueueCount = 1;
            sPairs[retain].queued = 1;
            sPairs[retain].pending = (sPairs[retain].signal[0] |
                                      sPairs[retain].signal[1]);
            sSpoolSignals = sPairs[retain].pending;
        }
}

static s32 MusicQueueBuffer(int index)
{
    MusicPair *pair = &sPairs[index];
    char *data;
    long bytes;
    Err err;
    u32 tail_completed;
    int tail = -1;
    int lane;
    int missed = 0;

    _music_retire_current();
    if(pair->queued)
        return 0;
    bytes = MusicReadBlock(&data, sBuffers[index]);
    _music_retire_current();
#ifdef JAZZ_SMOKE_MUSIC_FIXTURE
    _music_fixture_after_read(index);
#endif
    if((sQueueCount == 0) && sDmaRunning)
        _music_reset_queue(-1);
    for(lane = 0; lane < MUSIC_CHANNELS; lane++)
        {
            if((pair->bytes != bytes) || (pair->data != data))
                {
                    err = SetAudioItemInfoVA(pair->sample[lane],
                                            AF_TAG_ADDRESS,
                                            (data + (lane * (bytes / 2))),
                                            AF_TAG_FRAMES, bytes / MUSIC_FRAME_BYTES,
                                            TAG_END);
                    if(err < 0)
                        return err;
                }
            err = LinkAttachments(pair->attachment[lane], 0);
            if(err < 0)
                return err;
        }
    pair->bytes = bytes;
    pair->data = data;
#ifdef JAZZ_SMOKE_MUSIC_FIXTURE
    _music_fixture_queue_probe(index);
#endif
    if(sQueueCount > 0)
        {
            tail = sQueued[(sQueueHead + sQueueCount - 1) % sBufferCount];
            for(lane = 0; lane < MUSIC_CHANNELS; lane++)
                {
                    err = LinkAttachments(sPairs[tail].attachment[lane],
                                          pair->attachment[lane]);
                    if(err < 0)
                        return err;
                }
        }
    pair->pending = pair->signal[0] | pair->signal[1];
    pair->queued = 1;
    sQueued[(sQueueHead + sQueueCount) % sBufferCount] = index;
    sQueueCount++;
    sSpoolSignals |= pair->pending;
    sNextBuf = (index + 1) % sBufferCount;
    if((tail >= 0) && sDmaRunning)
        {
            // A future queued attachment is AF_STOPPED too: only its real cue
            // distinguishes completion. The folio starts a linked successor
            // BEFORE signalling its predecessor. Check a late completion only;
            // a successor already completed needs no separate restart either.
            tail_completed = GetCurrentSignals() | ~sPairs[tail].pending;
            for(lane = 0; lane < MUSIC_CHANNELS; lane++)
                if((tail_completed & sPairs[tail].signal[lane]) &&
                   !_music_attachment_reached(pair->attachment[lane], bytes / 2) &&
                   !(GetCurrentSignals() & pair->signal[lane]))
                    missed = 1;
            if(missed)
                _music_reset_queue(index);
        }
    return (s32)pair->pending;
}

static
void
_music_require(Err error_, const char *phase_)
{
  if(error_ < 0)
    _music_panic(g_TRACK_PATH, phase_, error_);
}


// Stopping a sampler can retain its last output word; silence is a mixer gate.
static
void
_music_set_output_gain(u32 gain_)
{
  u32 ratio = g_TRANSITION_RATIO;

  // User-approved postmix fade cannot reproduce note-dependent source rounding.
  // Unity bypass preserves the existing full-gain integer path exactly.
  if(ratio != MUSIC_GAIN_RATIO_UNITY)
    gain_ = ((gain_ * (ratio & MUSIC_GAIN_RATIO_MASK)) /
             (ratio >> MUSIC_GAIN_RATIO_SHIFT));

  if(sLeftGain >= 0)
    _music_require(TweakKnob(sLeftGain, (int)gain_), "left music volume");
  if(sRightGain >= 0)
    _music_require(TweakKnob(sRightGain, (int)gain_), "right music volume");
}


/* Tear down per-track state; leaves folio instruments intact. */
static void MusicCloseTrack(void)
{
    _music_reset_queue(-1);
    // All reads are synchronous; the request must be deleted before its device.
    if(g_MUSIC_READ_ITEM >= 0)
      {
        _music_require(DeleteIOReq(g_MUSIC_READ_ITEM), "delete disk request");
        g_MUSIC_READ_ITEM = -1;
        g_MUSIC_READ_REQUEST = NULL;
      }

    if(sFile >= 0)
      {
        _music_require(CloseDiskFile(sFile), "close disk file");
        sFile = -1;
      }

    g_MUSIC_FILE_BLOCKS = 0;
    sPayloadBytes = 0;
    sPayloadPos = 0;
    sPCMFrames = 0;
    g_MUSIC_READ_FRAME = 0;
    sNextBuf = 0;
    sPlaying = 0;
    g_TRACK_PATH = NULL;
}


// Reserve one physical-budgeted ring; MusicRollback releases partial ownership.
static
int
MusicAllocBuffers(void)
{
  int i;

  sBufferCount = MUSIC_BUFFER_COUNT_MAX;
  sBufferBytes = MUSIC_BUFFER_BYTES;
  for(i = 0; i < sBufferCount; i++)
    {
      sBuffers[i] = (char *)AllocMem(sBufferBytes, (MEMTYPE_AUDIO | MEMTYPE_DMA));
      if(sBuffers[i] == NULL)
        return -1;
    }

  return 0;
}


// Mixer inputs are independent stereo lanes; never leak either into its opposite DAC.
static
Err
_music_connect_stereo(void)
{
  Item cross_gain;
  Err err;
  Err release_err;
  int i;
  static const char * const cross_names[] =
    {
      "RightGain0",
      "LeftGain1"
    };

  // Preserve separate logical lanes. The native asymmetric-pair fixture checks
  // actual FIFO phase and DAC orientation across repeated attachment starts.
  err = ConnectInstruments(sSampler, "LeftOutput", sMixer, "Input0");
  if(err < 0)
    return err;
  err = ConnectInstruments(sSampler, "RightOutput", sMixer, "Input1");
  if(err < 0)
    return err;

  for(i = 0; i < MUSIC_CHANNELS; i++)
    {
      cross_gain = GrabKnob(sMixer, (char *)cross_names[i]);
      if(cross_gain < 0)
        return cross_gain;
      err = TweakKnob(cross_gain, 0);
      release_err = ReleaseKnob(cross_gain);
      if(err < 0)
        return err;
      if(release_err < 0)
        return release_err;
    }

  return 0;
}


// Samples and cues belong to the worker, as do all attachment state changes.
static Err _music_create_pairs(void)
{
    static char * const hooks[MUSIC_CHANNELS] =
        {
            "LeftInFIFO",
            "RightInFIFO"
        };
    MusicPair *pair;
    Err err;
    int index;
    int lane;

    for(index = 0; index < sBufferCount; index++)
        {
            pair = &sPairs[index];
            for(lane = 0; lane < MUSIC_CHANNELS; lane++)
                {
                    pair->sample[lane] = CreateSampleVA(
                        AF_TAG_CHANNELS, 1,
                        AF_TAG_WIDTH, MUSIC_SAMPLE_BYTES,
                        AF_TAG_ADDRESS, sBuffers[index] + lane * (sBufferBytes / 2),
                        AF_TAG_FRAMES, sBufferBytes / MUSIC_FRAME_BYTES,
                        TAG_END);
                    if(pair->sample[lane] < 0)
                        return pair->sample[lane];
                    pair->attachment[lane] = AttachSample(sSampler,
                        pair->sample[lane], hooks[lane]);
                    if(pair->attachment[lane] < 0)
                        return pair->attachment[lane];
                    err = SetAudioItemInfoVA(pair->attachment[lane],
                                            AF_TAG_SET_FLAGS, AF_ATTF_NOAUTOSTART,
                                            TAG_END);
                    if(err < 0)
                        return err;
                    pair->cue[lane] = CreateCue(NULL);
                    if(pair->cue[lane] < 0)
                        return pair->cue[lane];
                    pair->signal[lane] = (u32)GetCueSignal(pair->cue[lane]);
                    if((s32)pair->signal[lane] <= 0)
                        return -1;
                    err = MonitorAttachment(pair->attachment[lane],
                                            pair->cue[lane], CUE_AT_END);
                    if(err < 0)
                        return err;
                }
            pair->bytes = sBufferBytes;
            pair->data = sBuffers[index];
        }
    return 0;
}

Err MusicInit(void)
{
    Err err;
    int i;
    int lane;

    if (sReady)
        return 0;

    for(i = 0; i < MUSIC_BUFFER_COUNT_MAX; i++)
        {
            sBuffers[i] = NULL;
            for(lane = 0; lane < MUSIC_CHANNELS; lane++)
                {
                    sPairs[i].sample[lane] = -1;
                    sPairs[i].attachment[lane] = -1;
                    sPairs[i].cue[lane] = -1;
                }
        }

    /* The folio handles nested opens; SfxInit() may already hold one. */
    err = OpenAudioFolio();

    if (err < 0)
        {
            kprintf("MusicInit: OpenAudioFolio failed: ");
            PrintfSysErr(err);
            return err;
        }

    sMixer = LoadInstrument(sMixerName, 0, 100);

    if (sMixer < 0)
        {
            kprintf("MusicInit: LoadInstrument %s failed: ", sMixerName);
            PrintfSysErr(sMixer);
            /* Folio stays open; SfxInit() may hold its own open. */
            return sMixer;
        }

    err = StartInstrument(sMixer, NULL);

    if (err < 0)
        {
            kprintf("MusicInit: start mixer failed: ");
            PrintfSysErr(err);
            UnloadInstrument(sMixer);
            sMixer = -1;
            /* Folio stays open; SfxInit() may hold its own open. */
            return err;
        }

    sSampler = LoadInstrument(sSamplerName, 0, 100);

    if (sSampler < 0)
        {
            kprintf("MusicInit: LoadInstrument %s failed: ", sSamplerName);
            PrintfSysErr(sSampler);
            MusicRollback();
            return sSampler;
        }

    err = _music_connect_stereo();

    if (err < 0)
        {
            kprintf("MusicInit: connect sampler failed: ");
            PrintfSysErr(err);
            MusicRollback();
            return err;
        }

    sLeftGain = GrabKnob(sMixer, sLeftGainName);
    sRightGain = GrabKnob(sMixer, sRightGainName);

    if((sLeftGain < 0) || (sRightGain < 0))
        {
            err = (sLeftGain < 0) ? sLeftGain : sRightGain;
            MusicRollback();
            return err;
        }

    MusicSetVolume(MUSIC_DEFAULT_VOLUME);

    if (MusicAllocBuffers() < 0)
        {
            kprintf("MusicInit: no allocatable audio ring\n");
            MusicRollback();
            return -1;
        }

    g_MUSIC_PARENT = CURRENTTASK->t.n_Item;
    g_MUSIC_ACK = AllocSignal(0);
    if(g_MUSIC_ACK <= 0)
        {
            MusicRollback();
            return -1;
        }
    g_MUSIC_THREAD = CreateThread("Jazz music",
        (CURRENTTASK->t.n_Priority < TASK_MAX_PRIORITY)
        ? (CURRENTTASK->t.n_Priority + 1) : TASK_MAX_PRIORITY,
        _music_worker, 4096);
    if(g_MUSIC_THREAD < 0)
        {
            FreeSignal((u32)g_MUSIC_ACK);
            MusicRollback();
            return g_MUSIC_THREAD;
        }
    WaitSignal((u32)g_MUSIC_ACK);
    if(g_MUSIC_RESULT < 0)
        {
            g_MUSIC_THREAD = -1;
            FreeSignal((u32)g_MUSIC_ACK);
            MusicRollback();
            return g_MUSIC_RESULT;
        }
    sReady = 1;
    return 0;
}

static
void
_music_validate_extent(const FileStatus *status_, u32 payload_bytes_)
{
  const u32 file_bytes = _music_round_block((MUSIC_PAYLOAD_START + payload_bytes_));

  if(status_->fs_ByteCount != file_bytes)
    {
      kprintf("music extent expected=%lu observed=%lu blocks=%lu\n",
              file_bytes, status_->fs_ByteCount, status_->fs.ds_DeviceBlockCount);
      _music_panic(g_TRACK_PATH, "M3B1 file extent", -1);
    }
}

// Owners never expose a tiny standalone tail to the audio task's DMA transition.
static
u32
_music_encoded_bytes(u32 frames_)
{
  u32 full = (frames_ / MUSIC_PACKET_FRAMES);
  u32 tail = (frames_ % MUSIC_PACKET_FRAMES);
  u32 bytes;
  u32 extra = 0;

  if(frames_ < MUSIC_OWNER_FRAMES_MIN)
    {
      frames_ *= (((MUSIC_OWNER_FRAMES_MIN + frames_) - 1U) / frames_);
      return (_music_packet_bytes(frames_) * MUSIC_CHANNELS);
    }

  if(full > ((MUSIC_FILE_MAX_BYTES - MUSIC_PAYLOAD_START) / MUSIC_BUFFER_BYTES))
    _music_panic(g_TRACK_PATH, "M3B1 encoded extent overflow", -1);
  bytes = (full * MUSIC_BUFFER_BYTES);
  if(tail != 0U)
    extra = (_music_packet_bytes(tail) * MUSIC_CHANNELS);
  if((full != 0U) && (tail != 0U) && (tail < MUSIC_OWNER_FRAMES_MIN))
    extra += (2U * MUSIC_FRAME_BYTES);
  if(bytes > ((MUSIC_FILE_MAX_BYTES - MUSIC_PAYLOAD_START) - extra))
    _music_panic(g_TRACK_PATH, "M3B1 encoded extent overflow", -1);
  return (bytes + extra);
}


static
void
_music_open_required(const char *path_)
{
  FileStatus status;
  const u8 *header = (const u8 *)sBuffers[0];
  u32 pcm_bytes;
  u32 payload_bytes;
  u32 rate;
  u32 channels;

  assert((path_ != NULL) && (sFile < 0) && (g_MUSIC_READ_ITEM < 0));
  g_TRACK_PATH = path_;
  _music_open_disk(path_, &status);
  if((status.fs.ds_DeviceBlockSize != MUSIC_FILE_BLOCK_BYTES) ||
     (status.fs_ByteCount < (2U * MUSIC_FILE_BLOCK_BYTES)) ||
     (status.fs_ByteCount > MUSIC_FILE_MAX_BYTES) ||
     ((status.fs_ByteCount & MUSIC_FILE_BLOCK_MASK) != 0U) ||
     (status.fs.ds_DeviceBlockCount != (status.fs_ByteCount / MUSIC_FILE_BLOCK_BYTES)))
    _music_panic(path_, "M3B1 block geometry", -1);
  g_MUSIC_FILE_BLOCKS = status.fs.ds_DeviceBlockCount;

  // The stopped queue owns no sample DMA, so owner zero can hold the header.
  _music_read_sectors(sBuffers[0], MUSIC_FILE_BLOCK_BYTES, 0, "M3B1 header read");
  if(memcmp(header, MUSIC_BLOCK_MAGIC, 4) != 0)
    _music_panic(path_, "M3B1 magic", -1);
  rate = ((((u32)header[4] << 24) | ((u32)header[5] << 16)) |
          (((u32)header[6] << 8) | (u32)header[7]));
  channels = ((((u32)header[8] << 24) | ((u32)header[9] << 16)) |
              (((u32)header[10] << 8) | (u32)header[11]));
  pcm_bytes = ((((u32)header[12] << 24) | ((u32)header[13] << 16)) |
               (((u32)header[14] << 8) | (u32)header[15]));
  if((rate != MUSIC_RATE_HZ) || (channels != MUSIC_CHANNELS) ||
     (pcm_bytes == 0U) || ((pcm_bytes % MUSIC_FRAME_BYTES) != 0U) ||
     (pcm_bytes > (MUSIC_FILE_MAX_BYTES - MUSIC_PAYLOAD_START)))
    _music_panic(path_, "M3B1 rate, channels or signed-PCM extent", -1);
  sPCMFrames = (pcm_bytes / MUSIC_FRAME_BYTES);
  payload_bytes = _music_encoded_bytes(sPCMFrames);
  _music_validate_extent(&status, payload_bytes);
  sPayloadBytes = (long)payload_bytes;
  sPayloadPos = 0;
  g_MUSIC_READ_FRAME = 0;
}




static Err _music_play_track(const char *path_)
{
  Err err;
  int i;

  if((path_ == NULL) || (path_[0] == '\0'))
    _music_panic(path_, "invalid required track request", -1);
  if(!sReady)
    _music_panic(path_, "audio initialization unavailable", -1);
  MusicCloseTrack();
  _music_open_required(path_);
  for(i = 0; i < sBufferCount; i++)
    {
      err = MusicQueueBuffer(i);
      if(err <= 0)
        _music_panic(path_, "preroll", (err < 0) ? err : -1);
    }

  err = _music_start_queue();
  if(err < 0)
    _music_panic(path_, "start paired sampler", err);
  sPlaying = 1;
  _music_set_output_gain(g_MUSIC_GAIN);
  return 0;
}


// Start path_ unless the same track is already playing. The worker owns the
// active-track decision so a title-to-menu transition cannot rewind audio.
static
Err
_music_ensure_track(const char *path_)
{
  if((path_ != NULL) &&
     (sPlaying != 0) &&
     (g_TRACK_PATH != NULL) &&
     (strcmp(g_TRACK_PATH, path_) == 0))
    return 0;

  return _music_play_track(path_);
}


static void _music_refill(void)
{
    s32 sig = 0;
    int i;

    // One finite owner sweep bounds command/ACK latency. A reader can retire
    // another pair during every CD read, so "until full" need never terminate.
    for(i = 0; i < sBufferCount; i++)
        {
            sig = MusicQueueBuffer(sNextBuf);
            if(sig <= 0)
                break;
        }

    if(sig < 0)
      _music_panic(g_TRACK_PATH, "stream refill", sig);

    if(!sDmaRunning)
        {
            sig = _music_start_queue();
            if(sig < 0)
                _music_panic(g_TRACK_PATH, "restart paired sampler", sig);
        }
}

static void _music_worker(void)
{
    u32 signals;
    u32 completed;

    g_MUSIC_RESULT = OpenAudioFolio();
    if(g_MUSIC_RESULT >= 0)
        {
            g_MUSIC_COMMAND_SIGNAL = AllocSignal(0);
            if(g_MUSIC_COMMAND_SIGNAL <= 0)
                g_MUSIC_RESULT = -1;
            else
                g_MUSIC_RESULT = _music_create_pairs();
        }
    // FileFolio's public open is void. The successful worker owns it for life.
    if(g_MUSIC_RESULT >= 0)
        OpenFileFolio();

    _music_require(SendSignal(g_MUSIC_PARENT, (u32)g_MUSIC_ACK),
                   "acknowledge worker initialization");
    if(g_MUSIC_RESULT < 0)
        return;

    for(;;)
        {
#ifdef JAZZ_SMOKE_MUSIC_FIXTURE
            signals = _music_fixture_wait_signals((u32)g_MUSIC_COMMAND_SIGNAL | sSpoolSignals);
#else
            signals = (u32)WaitSignal((u32)g_MUSIC_COMMAND_SIGNAL | sSpoolSignals);
#endif
            // Synchronize completed nodes before any track command touches the queue.
            completed = (signals & sSpoolSignals);
            if(completed != 0)
                _music_process_signals(completed);
            if(signals & (u32)g_MUSIC_COMMAND_SIGNAL)
                {
                    if(g_MUSIC_COMMAND == MUSIC_COMMAND_PLAY)
                        g_MUSIC_RESULT = _music_play_track(g_MUSIC_REQUEST_PATH);
                    else if(g_MUSIC_COMMAND == MUSIC_COMMAND_ENSURE)
                        g_MUSIC_RESULT = _music_ensure_track(g_MUSIC_REQUEST_PATH);
                    else
                        {
                            MusicCloseTrack();
                            g_MUSIC_RESULT = 0;
                        }
                }

            // ENSURE may leave the same stream active after this wake consumed
            // every completion cue. Refill before acknowledging any command:
            // a playing stream must always retain a future completion wake.
            if(sPlaying)
                _music_refill();

            if(signals & (u32)g_MUSIC_COMMAND_SIGNAL)
                {
                    _music_require(SendSignal(g_MUSIC_PARENT, (u32)g_MUSIC_ACK),
                                   "acknowledge track command");
                }
        }
}

static void _music_command(int command_, const char *path_)
{
    g_MUSIC_REQUEST_PATH = path_;
    g_MUSIC_COMMAND = command_;
    _music_require(SendSignal(g_MUSIC_THREAD, (u32)g_MUSIC_COMMAND_SIGNAL),
                   "send track command");
    WaitSignal((u32)g_MUSIC_ACK);
    _music_require(g_MUSIC_RESULT, "complete track command");
}

Err MusicPlay(const char *path_)
{
    if(!sReady)
        _music_panic(path_, "audio initialization unavailable", -1);
    _music_command(MUSIC_COMMAND_PLAY, path_);
    return 0;
}


Err
MusicEnsurePlaying(const char *path_)
{
    if(!sReady)
        _music_panic(path_, "audio initialization unavailable", -1);
    _music_command(MUSIC_COMMAND_ENSURE, path_);
    return 0;
}


void MusicStop(void)
{
    if(sReady)
        _music_command(MUSIC_COMMAND_STOP, NULL);
}

void MusicSetVolume(int percent)
{
    u32 gain;

    if (percent < 0)
        percent = 0;

    if (percent > 100)
        percent = 100;

    gain = ((MUSIC_MAX_GAIN * (u32)percent) / 100u);
    g_MUSIC_GAIN = gain;
    _music_set_output_gain(sPlaying ? gain : 0U);
}


void
music_set_transition_gain(u32 numerator_, u32 denominator_)
{
  assert((denominator_ > 0U) && (denominator_ <= MUSIC_GAIN_RATIO_MASK));
  assert(numerator_ <= denominator_);
  if((denominator_ == 0U) || (denominator_ > MUSIC_GAIN_RATIO_MASK) ||
     (numerator_ > denominator_))
    _music_panic(g_TRACK_PATH, "invalid transient music gain", -1);

  if(numerator_ == denominator_)
    g_TRANSITION_RATIO = MUSIC_GAIN_RATIO_UNITY;
  else
    g_TRANSITION_RATIO = ((denominator_ << MUSIC_GAIN_RATIO_SHIFT) | numerator_);

  _music_set_output_gain(sPlaying ? g_MUSIC_GAIN : 0U);
}
