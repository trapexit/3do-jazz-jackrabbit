// Streams ANM5 coded6 records through two atlas windows. The borrowed Event
// bitmap owns exact DAC identities; only invalid screen slots need RGB555 copies.
#include "scene_animation.h"

#include "game.h"
#include "level.h"
#include "pickup.h"

#include "blockfile.h"
#include "celutils.h"
#include "debug.h"
#include "hardware.h"
#include "io.h"
#include "item.h"

#include "assert.h"
#include "string.h"

#define ANIMATION_MAGIC 0x414e4d35U
#define ANIMATION_NONE (~0U)
#define ANIMATION_COPY_PIXC 0x1f001f00U
#define ANIMATION_NONINDEX_BITS 0x7f007f00U
#define ANIMATION_PATCH_FLAGS (CCB_NPABS | CCB_SPABS | CCB_PPABS | CCB_LDSIZE | CCB_LDPRS | \
                               CCB_LDPIXC | CCB_LDPLUT | CCB_CCBPRE | CCB_YOXY | CCB_ACW | \
                               CCB_ACCW | CCB_ACE | CCB_USEAV | CCB_PACKED | CCB_BGND | CCB_NOBLK)

enum
  {
    ANIMATION_SECTOR_SHIFT = 11,
    ANIMATION_SECTOR      = (1 << ANIMATION_SECTOR_SHIFT),
    ANIMATION_HEADER_MAX  = (64 * 1024),
    ANIMATION_WINDOW_MAX  = (224 * 1024),
    ANIMATION_WINDOW_SLOTS = 2,
    ANIMATION_ATLAS_BYTES = ((ANIMATION_WINDOW_SLOTS * ANIMATION_WINDOW_MAX) + ANIMATION_HEADER_MAX),
    ANIMATION_SCREEN_SLOTS = 3,
    ANIMATION_PLUT_COLORS  = 32,
    ANIMATION_DAC_COLORS   = 256,
    ANIMATION_DAC_BYTES    = (ANIMATION_DAC_COLORS * 3),
    ANIMATION_DAC_MAX      = 63,
    ANIMATION_GAIN_MAX     = 256,
    ANIMATION_RGB_SHIFT    = 9,
    ANIMATION_PIXELS       = (GAME_SCREEN_W * GAME_SCREEN_H),
    ANIMATION_RGB_BPP      = 16,
    ANIMATION_SURFACE      = (ANIMATION_PIXELS * sizeof(u16)),
    ANIMATION_GROUPS       = 8,
    ANIMATION_CHAIN        = (ANIMATION_SCREEN_SLOTS * ANIMATION_GROUPS),
    ANIMATION_WORD         = sizeof(u32),
    ANIMATION_BYTE_BITS    = 8,
    ANIMATION_BYTE_MASK    = 255,
    ANIMATION_HALF_BITS    = 16,
    ANIMATION_CEL_BPP      = 6,
    ANIMATION_CEL_RUN_MASK = 63,
    ANIMATION_CEL_X_SHIFT  = 20,
    ANIMATION_CEL_Y_SHIFT  = 16,
    ANIMATION_ROW_MIN      = (PRE1_WOFFSET_PREFETCH * ANIMATION_WORD),
    ANIMATION_HALF_MASK    = 65535,
    ANIMATION_HDR_MAGIC    = 0,
    ANIMATION_HDR_SOURCES,
    ANIMATION_HDR_TOTAL,
    ANIMATION_HDR_WINDOWS,
    ANIMATION_HDR_PADDED,
    ANIMATION_HDR_WORDS,
    ANIMATION_WIN_FIRST    = 0,
    ANIMATION_WIN_OFFSET,
    ANIMATION_WIN_USED,
    ANIMATION_WIN_WORDS,
    ANIMATION_GRP_ORIGIN   = 0,
    ANIMATION_GRP_EXTENT,
    ANIMATION_GRP_PDAT,
    ANIMATION_GRP_WORDS
  };

// The frame frontier is separate from I/O completion. It advances only after
// the last group/row of a source record; seek checkpoints use a separate cursor.
typedef struct AnimationValidation
  {
    u32 _frame;
    const u8 *_cursor;
    const u8 *_record_end;
    const u8 *_group_end;
    u32 _groups;
    u32 _rows;
    u32 _width;
  } AnimationValidation;

typedef struct AnimationWindow
  {
    u8 *_data;
    u32 _index;
    int _checkpoint_valid;
    AnimationValidation _validation;
  } AnimationWindow;

// A window becomes readable only after WaitIO and exact completion. Each screen
// tag describes the last clean frame drawn into that physical slot at _gain.
typedef struct AnimationState
  {
    char _path[FILESYSTEM_MAX_PATH_LEN];
    BlockFile _file;
    IOReq *_request;
    IOInfo _read;
    Item _io;
    Item _bitmap;
    AnimationWindow _windows[ANIMATION_WINDOW_SLOTS];
    u32 _pending;
    int _reading;
    const u8 *_dac;
    const u32 *_directory;
    const u32 *_offsets;
    u32 _window_count;
    u32 _frame_count;
    u32 _window;
    u32 _frame;
    u32 _gain;
    u32 _snapshot;
    u32 _last_hold;
    u32 _displayed[ANIMATION_SCREEN_SLOTS];
    u32 *_identity;
    u32 *_pixels;
    u32 _colors[ANIMATION_DAC_COLORS];
    CCB _output;
    u32 _layers;
    CCB _chain[ANIMATION_CHAIN];
    u16 _pluts[ANIMATION_CHAIN][ANIMATION_PLUT_COLORS];
  } AnimationState;

static AnimationState g_ANIMATION;

static
void
_invalid(const char *phase_);
static
void
_check_sdk(Err result_, const char *phase_);
static
void
_init_buffers(void);
static
void
_open_stream(void);
static
void
_join_read(void);
static
void
_admit_initial_windows(void);
static
void
_validate_ahead(u32 field_);
static
void
_seek_source(u32 window_, u32 frame_);
static
void
_advance_source(u32 window_, u32 frame_);
static
u32
_frame_window(u32 frame_);
static
void
_forget_screens(void);
static
void
_update_colors(void);
static
int
_draw_delta(Item bitmap_, u32 previous_);
static
void
_prefetch_window(void);
static
void
_publish_snapshot(void);

Err
SceneAnimationBegin(const char *path_, CCB **out_)
{
  size_t path_bytes;

  assert((path_ != NULL) && (out_ != NULL));
  if((path_ == NULL) || (out_ == NULL))
    game_asset_panic("(ANM5)", "animation begin arguments");
  path_bytes = (strlen(path_) + 1U);
  if(path_bytes > sizeof(g_ANIMATION._path))
    game_asset_panic(path_, "ANM5 path extent");

  SceneAnimationEnd();
  *out_ = NULL;
  memcpy(g_ANIMATION._path, path_, path_bytes);
  _init_buffers();
  _open_stream();
  _admit_initial_windows();

  g_ANIMATION._gain = ANIMATION_GAIN_MAX;
  _update_colors();
  _seek_source(0, 0);
  *out_ = &g_ANIMATION._output;
  return 0;
}


void
SceneAnimationFrame(u32 source_frame_)
{
  u32 window;

  if((g_ANIMATION._bitmap == 0) || (source_frame_ >= g_ANIMATION._frame_count))
    _invalid("ANM5 frame state/source index");
  if(source_frame_ == g_ANIMATION._frame)
    return;

  window = _frame_window(source_frame_);
  if((source_frame_ < g_ANIMATION._frame) || (window > (g_ANIMATION._window + 1U)))
    _seek_source(window, source_frame_);
  else
    _advance_source(window, source_frame_);
}


void
SceneAnimationSetGain(u32 gain_)
{
  if((g_ANIMATION._bitmap == 0) || (gain_ > ANIMATION_GAIN_MAX))
    _invalid("ANM5 gain state/range");
  if(gain_ == g_ANIMATION._gain)
    return;

  g_ANIMATION._gain = gain_;
  g_ANIMATION._snapshot = ANIMATION_NONE;
  _forget_screens();
  _update_colors();
}


void
SceneAnimationDraw(int incremental_)
{
  u32 screen = (u32)gGame.sc.sc_curScreen;
  u32 field = GrafBase->gf_VBLNumber;
  int repeat = (incremental_ && (g_ANIMATION._last_hold == g_ANIMATION._frame));
  Item bitmap;

  if((g_ANIMATION._bitmap == 0) || (gGame.sc.sc_nScreens != ANIMATION_SCREEN_SLOTS) ||
     (screen >= ANIMATION_SCREEN_SLOTS))
    _invalid("ANM5 draw state/physical screen slot");
  bitmap = gGame.sc.sc_BitmapItems[screen];
  if(bitmap <= 0)
    _invalid("ANM5 display bitmap item");
  if(!incremental_ || !_draw_delta(bitmap, g_ANIMATION._displayed[screen]))
    {
      SceneAnimationSnapshot();
      _check_sdk(DrawCels(bitmap, &g_ANIMATION._output), "ANM5 RGB555 draw");
    }

  // The caller can cover this bitmap with a transition mask after Draw returns.
  g_ANIMATION._displayed[screen] = (incremental_ ? g_ANIMATION._frame : ANIMATION_NONE);
  _prefetch_window();
  g_ANIMATION._last_hold = g_ANIMATION._displayed[screen];
  if(repeat && (GrafBase->gf_VBLNumber == field))
    _validate_ahead(field);
}


void
SceneAnimationSnapshot(void)
{
  if(g_ANIMATION._bitmap == 0)
    _invalid("ANM5 snapshot state");
  if(g_ANIMATION._frame == g_ANIMATION._snapshot)
    return;

  if(g_ANIMATION._gain == 0U)
    memset(g_ANIMATION._pixels, 0, ANIMATION_SURFACE);
  else
    _publish_snapshot();
  g_ANIMATION._snapshot = g_ANIMATION._frame;
}


void
SceneAnimationEnd(void)
{
  if(g_ANIMATION._reading)
    _join_read();
  if(g_ANIMATION._io > 0)
    _check_sdk(DeleteIOReq(g_ANIMATION._io), "ANM5 delete request");
  if(g_ANIMATION._file.fDevice > 0)
    _check_sdk(CloseDiskFile(g_ANIMATION._file.fDevice), "ANM5 close stream");
  if(g_ANIMATION._bitmap > 0)
    _check_sdk(DeleteBitmap(g_ANIMATION._bitmap), "ANM5 delete identity bitmap");
  // DrawCels and the joined request no longer reference either borrowed bank.
  memset(&g_ANIMATION, 0, sizeof(g_ANIMATION));
}


static
void
_invalid(const char *phase_)
{
  const char *path = g_ANIMATION._path;

  game_asset_panic((path[0] != 0 ? path : "(ANM5)"), phase_);
}


static
void
_check_sdk(Err result_, const char *phase_)
{
  if(result_ < 0)
    {
      kprintf("ANM5 SDK error=%ld\n", (long)result_);
      _invalid(phase_);
    }
}


static
void
_init_buffers(void)
{
  u8 *atlas = (u8 *)LevelBorrowAtlasStorage(ANIMATION_ATLAS_BYTES);
  void *identity = EventBorrowSpriteStorage(ANIMATION_SURFACE);
  void *pixels = GameBorrowScreenStorage(ANIMATION_SURFACE);
  TagArg tags[] =
    {
      {CBM_TAG_WIDTH, (void *)GAME_SCREEN_W},
      {CBM_TAG_HEIGHT, (void *)GAME_SCREEN_H},
      {CBM_TAG_BUFFER, NULL},
      {TAG_END, NULL}
    };
  u32 layer;

  if((atlas == NULL) || (identity == NULL) || (pixels == NULL) ||
     ((((u32)atlas | (u32)identity | (u32)pixels) & (ANIMATION_WORD - 1U)) != 0U))
    _invalid("ANM5 borrowed storage alignment");
  g_ANIMATION._windows[0]._data = (atlas + ANIMATION_HEADER_MAX);
  g_ANIMATION._windows[1]._data = (g_ANIMATION._windows[0]._data + ANIMATION_WINDOW_MAX);
  g_ANIMATION._windows[0]._index = ANIMATION_NONE;
  g_ANIMATION._windows[1]._index = ANIMATION_NONE;
  g_ANIMATION._identity = (u32 *)identity;
  g_ANIMATION._pixels = (u32 *)pixels;
  g_ANIMATION._snapshot = ANIMATION_NONE;
  tags[2].ta_Arg = identity;
  g_ANIMATION._bitmap = CreateBitmap(tags);
  _check_sdk(g_ANIMATION._bitmap, "ANM5 create identity bitmap");
  if(InitCel(&g_ANIMATION._output, GAME_SCREEN_W, GAME_SCREEN_H, ANIMATION_RGB_BPP,
             CREATECEL_UNCODED) != ANIMATION_SURFACE)
    _invalid("ANM5 RGB555 CEL extent");
  g_ANIMATION._output.ccb_SourcePtr = (CelData *)pixels;
  g_ANIMATION._output.ccb_Flags |= (CCB_BGND | CCB_NOBLK | CCB_LAST);
  for(layer = 0; layer < ANIMATION_CHAIN; layer++)
    {
      CCB *cel = &g_ANIMATION._chain[layer];

      cel->ccb_Flags = ANIMATION_PATCH_FLAGS;
      cel->ccb_NextPtr = ((layer + 1U) < ANIMATION_CHAIN ? cel + 1 : NULL);
      cel->ccb_PLUTPtr = g_ANIMATION._pluts[layer];
      cel->ccb_HDX = (1 << ANIMATION_CEL_X_SHIFT);
      cel->ccb_VDY = (1 << ANIMATION_CEL_Y_SHIFT);
      cel->ccb_PIXC = ANIMATION_COPY_PIXC;
    }
}


static
__inline
u32
_round_sector(u32 bytes_)
{
  return ((bytes_ + (ANIMATION_SECTOR - 1U)) & ~(ANIMATION_SECTOR - 1U));
}


static
__inline
const u32 *
_window_entry(u32 window_)
{
  return (g_ANIMATION._directory + (window_ * ANIMATION_WIN_WORDS));
}


static
__inline
u32
_window_limit(u32 window_)
{
  if((window_ + 1U) == g_ANIMATION._window_count)
    return g_ANIMATION._frame_count;
  return _window_entry((window_ + 1U))[ANIMATION_WIN_FIRST];
}


static
void
_validate_directory(u32 padded_, u32 total_)
{
  u32 window;
  u32 first = 0;
  u32 offset = padded_;

  for(window = 0; window < g_ANIMATION._window_count; window++)
    {
      const u32 *entry = _window_entry(window);
      u32 limit = _window_limit(window);
      u32 used = entry[ANIMATION_WIN_USED];
      u32 span;

      if((entry[ANIMATION_WIN_FIRST] != first) || (limit <= first) ||
         (limit > g_ANIMATION._frame_count) || (entry[ANIMATION_WIN_OFFSET] != offset) ||
         (used < ANIMATION_WORD) || (used > ANIMATION_WINDOW_MAX) ||
         ((used & (ANIMATION_WORD - 1U)) != 0U))
        _invalid("ANM5 window directory range/extent");

      span = _round_sector(used);
      if(span > (total_ - offset))
        _invalid("ANM5 window file extent");
      offset += span;
      first = limit;
    }

  if(offset != total_)
    _invalid("ANM5 unowned file suffix");
}


static
void
_validate_frame_offsets(void)
{
  const u32 *offsets = g_ANIMATION._offsets;
  u32 window;

  if(offsets[0] != 0U)
    _invalid("ANM5 first record origin");
  for(window = 0; window < g_ANIMATION._window_count; window++)
    {
      const u32 *entry = _window_entry(window);
      u32 frame = entry[ANIMATION_WIN_FIRST];
      u32 limit = _window_limit(window);
      u32 max_offset = (entry[ANIMATION_WIN_USED] - ANIMATION_WORD);
      u32 min_offset = (window == 0U ? 0U : ANIMATION_WORD);

      for(; frame < limit; frame++)
        {
          u32 start = offsets[frame];

          if((start < min_offset) || (start > max_offset) ||
             ((start & (ANIMATION_WORD - 1U)) != 0U))
            _invalid("ANM5 record origin/overlap");
          min_offset = (start + ANIMATION_WORD);
        }
    }
}


static
void
_validate_header(const u32 *header_, u32 padded_)
{
  u32 fixed = ((ANIMATION_HDR_WORDS * ANIMATION_WORD) + ANIMATION_DAC_BYTES);
  u32 slots = ((padded_ - fixed) / ANIMATION_WORD);
  u32 windows = header_[ANIMATION_HDR_WINDOWS];
  u32 frames = header_[ANIMATION_HDR_SOURCES];
  u32 directory_words;
  u32 used;
  u32 i;
  const u8 *bytes = (const u8 *)header_;

  if((windows == 0U) || (windows > frames) || (windows > (slots / ANIMATION_WIN_WORDS)))
    _invalid("ANM5 window count");
  directory_words = (windows * ANIMATION_WIN_WORDS);
  if(frames > (slots - directory_words))
    _invalid("ANM5 source count");

  used = (fixed + ((directory_words + frames) * ANIMATION_WORD));
  for(i = used; i < padded_; i++)
    {
      if(bytes[i] != 0U)
        _invalid("ANM5 nonzero header padding");
    }

  g_ANIMATION._dac = (const u8 *)(header_ + ANIMATION_HDR_WORDS);
  for(i = 0; i < ANIMATION_DAC_BYTES; i++)
    {
      if(g_ANIMATION._dac[i] > ANIMATION_DAC_MAX)
        _invalid("ANM5 RGB6 palette range");
    }

  g_ANIMATION._directory = (const u32 *)(bytes + fixed);
  g_ANIMATION._offsets = (g_ANIMATION._directory + directory_words);
  g_ANIMATION._window_count = windows;
  g_ANIMATION._frame_count = frames;
  _validate_directory(padded_, header_[ANIMATION_HDR_TOTAL]);
  _validate_frame_offsets();
}


static
void
_submit_read(void *buffer_, u32 bytes_, u32 offset_)
{
  IOInfo *read = &g_ANIMATION._read;

  assert(!g_ANIMATION._reading && (bytes_ > 0U));
  assert(((bytes_ | offset_) & (ANIMATION_SECTOR - 1U)) == 0U);
  read->ioi_Command = CMD_READ;
  read->ioi_Offset = (s32)(offset_ >> ANIMATION_SECTOR_SHIFT);
  read->ioi_Recv.iob_Buffer = buffer_;
  read->ioi_Recv.iob_Len = (s32)bytes_;
  _check_sdk(SendIO(g_ANIMATION._io, read), "ANM5 submit sector read");
  g_ANIMATION._reading = 1;
}


static
__inline
AnimationWindow *
_window_slot(u32 window_)
{
  return &g_ANIMATION._windows[(window_ & (ANIMATION_WINDOW_SLOTS - 1U))];
}


static
void
_join_read(void)
{
  IOReq *request = g_ANIMATION._request;
  u32 window = g_ANIMATION._pending;
  Err result;

  assert(g_ANIMATION._reading && (request != NULL));
  result = WaitIO(g_ANIMATION._io);
  if((result < 0) || (request->io_Error < 0) ||
     (request->io_Actual != g_ANIMATION._read.ioi_Recv.iob_Len))
    {
      kprintf("ANM5 window=%lu block=%ld wanted=%ld\n",
              (unsigned long)window, (long)g_ANIMATION._read.ioi_Offset,
              (long)g_ANIMATION._read.ioi_Recv.iob_Len);
      kprintf("ANM5 actual=%ld wait=%ld io=%ld\n",
              (long)request->io_Actual, (long)result, (long)request->io_Error);
      _invalid("ANM5 complete sector read");
    }

  g_ANIMATION._reading = 0;
  g_ANIMATION._pending = ANIMATION_NONE;
  if(window != ANIMATION_NONE)
    {
      AnimationWindow *slot = _window_slot(window);

      slot->_validation._frame = _window_entry(window)[ANIMATION_WIN_FIRST];
      slot->_index = window;
    }
}


static
void
_open_stream(void)
{
  u8 *header_buffer = (g_ANIMATION._windows[0]._data - ANIMATION_HEADER_MAX);
  const u32 *header = (const u32 *)header_buffer;
  u32 total;
  u32 padded;

  _check_sdk(OpenBlockFile(g_ANIMATION._path, &g_ANIMATION._file), "ANM5 open stream");
  total = g_ANIMATION._file.fStatus.fs_ByteCount;
  if((g_ANIMATION._file.fStatus.fs.ds_DeviceBlockSize != ANIMATION_SECTOR) ||
     (total < ANIMATION_SECTOR) || ((total & (ANIMATION_SECTOR - 1U)) != 0U))
    _invalid("ANM5 file sector geometry");

  g_ANIMATION._io = CreateBlockFileIOReq(g_ANIMATION._file.fDevice, 0);
  _check_sdk(g_ANIMATION._io, "ANM5 create sector request");
  g_ANIMATION._request = (IOReq *)LookupItem(g_ANIMATION._io);
  if(g_ANIMATION._request == NULL)
    _invalid("ANM5 request lookup");

  g_ANIMATION._pending = ANIMATION_NONE;
  _submit_read(header_buffer, ANIMATION_SECTOR, 0U);
  _join_read();
  padded = header[ANIMATION_HDR_PADDED];
  if((header[ANIMATION_HDR_MAGIC] != ANIMATION_MAGIC) || (header[ANIMATION_HDR_TOTAL] != total) ||
     (padded < ANIMATION_SECTOR) || (padded > ANIMATION_HEADER_MAX) || (padded >= total) ||
     ((padded & (ANIMATION_SECTOR - 1U)) != 0U))
    _invalid("ANM5 magic/total/header extent");
  if(padded > ANIMATION_SECTOR)
    {
      _submit_read((header_buffer + ANIMATION_SECTOR), (padded - ANIMATION_SECTOR), ANIMATION_SECTOR);
      _join_read();
    }

  _validate_header(header, padded);
}


static
void
_read_window(u32 window_)
{
  const u32 *entry = _window_entry(window_);
  AnimationWindow *slot = _window_slot(window_);

  assert(window_ < g_ANIMATION._window_count);
  slot->_index = ANIMATION_NONE;
  slot->_checkpoint_valid = 0;
  memset(&slot->_validation, 0, sizeof(slot->_validation));
  g_ANIMATION._pending = window_;
  _submit_read(slot->_data, _round_sector(entry[ANIMATION_WIN_USED]), entry[ANIMATION_WIN_OFFSET]);
}


static
void
_require_window(u32 window_)
{
  if(_window_slot(window_)->_index != window_)
    {
      if(g_ANIMATION._pending != window_)
        {
          assert(!g_ANIMATION._reading);
          _read_window(window_);
        }

      _join_read();
    }
}


static
u32
_frame_window(u32 frame_)
{
  u32 lo = 0;
  u32 hi = g_ANIMATION._window_count;
  u32 current = g_ANIMATION._window;

  if((frame_ >= _window_entry(current)[ANIMATION_WIN_FIRST]) && (frame_ < _window_limit(current)))
    return current;
  while((lo + 1U) < hi)
    {
      u32 middle = ((lo + hi) >> 1);

      if(frame_ < _window_entry(middle)[ANIMATION_WIN_FIRST])
        hi = middle;
      else
        lo = middle;
    }

  return lo;
}


static
__inline
u32
_record_limit(u32 frame_, u32 limit_, const u32 *entry_)
{
  if((frame_ + 1U) == limit_)
    return entry_[ANIMATION_WIN_USED];
  return g_ANIMATION._offsets[(frame_ + 1U)];
}


static
void
_draw_chain(Item bitmap_)
{
  u32 used = g_ANIMATION._layers;
  CCB *last;

  if(used == 0U)
    return;
  last = &g_ANIMATION._chain[(used - 1U)];
  last->ccb_Flags |= CCB_LAST;
  _check_sdk(DrawCels(bitmap_, g_ANIMATION._chain), "ANM5 coded6 draw");
  last->ccb_Flags &= ~CCB_LAST;
  g_ANIMATION._layers = 0;
}


static
__inline
u32
_padded_palette(u32 count_)
{
  return ((count_ + (ANIMATION_WORD - 1U)) & ~(ANIMATION_WORD - 1U));
}


static
__inline
u32
_row_octet(const u8 *row_, u32 bit_)
{
  const u8 *first = (row_ + (bit_ >> 3));
  u32 shift = (bit_ & (ANIMATION_BYTE_BITS - 1U));

  if(shift == 0U)
    return first[0];
  return ((((u32)first[0] << shift) | ((u32)first[1] >> (ANIMATION_BYTE_BITS - shift))) &
          ANIMATION_BYTE_MASK);
}


static
void
_validate_row(const u8 *row_, u32 bytes_, u32 width_)
{
  u32 limit = (bytes_ * ANIMATION_BYTE_BITS);
  u32 bit = ANIMATION_BYTE_BITS;
  u32 x = 0;

  // Skip literal values by their proven bit extent; authoring verifies local
  // codes against the PLUT. Packed DMA follows these row links and packet bits.
  while((limit - bit) >= ANIMATION_BYTE_BITS)
    {
      u32 token = _row_octet(row_, bit);
      u32 kind = (token >> ANIMATION_CEL_BPP);
      u32 count = ((token & ANIMATION_CEL_RUN_MASK) + 1U);
      u32 bits = ANIMATION_BYTE_BITS;

      if(kind == PACK_EOL)
        return;
      if(kind == PACK_LITERAL)
        bits += (count * ANIMATION_CEL_BPP);
      if(kind == PACK_PACKED)
        bits += ANIMATION_CEL_BPP;
      if((count > (width_ - x)) || (bits > (limit - bit)))
        _invalid("ANM5 packed row packet extent");
      bit += bits;
      x += count;
    }

  if((x != width_) || ((bit != limit) &&
                       ((row_[(bytes_ - 1U)] & ((1U << (limit - bit)) - 1U)) != 0U)))
    _invalid("ANM5 packed row termination");
}


static
void
_validate_next_row(AnimationValidation *validation_)
{
  const u8 *data = validation_->_cursor;
  u32 bytes = (u32)(validation_->_group_end - data);
  u32 span;

  if(bytes < ANIMATION_ROW_MIN)
    _invalid("ANM5 packed row missing");
  span = (((u32)data[0] + PRE1_WOFFSET_PREFETCH) * ANIMATION_WORD);
  if(span > bytes)
    _invalid("ANM5 packed row overflow");

  _validate_row(data, span, validation_->_width);
  validation_->_cursor = (data + span);
  validation_->_rows--;
  if((validation_->_rows == 0U) && (span != bytes))
    _invalid("ANM5 packed payload unowned suffix");
}


static
void
_begin_group(AnimationValidation *validation_)
{
  const u8 *data = validation_->_cursor;
  const u8 *end = validation_->_record_end;
  const u32 *words = (const u32 *)data;
  u32 x;
  u32 y;
  u32 width;
  u32 height;
  u32 count;
  u32 bytes;
  u32 entries;

  if((u32)(end - data) < (ANIMATION_GRP_WORDS * ANIMATION_WORD))
    _invalid("ANM5 truncated group header");
  x = (words[ANIMATION_GRP_ORIGIN] >> ANIMATION_HALF_BITS);
  y = ((words[ANIMATION_GRP_ORIGIN] >> ANIMATION_BYTE_BITS) & ANIMATION_BYTE_MASK);
  count = (words[ANIMATION_GRP_ORIGIN] & ANIMATION_BYTE_MASK);
  width = (words[ANIMATION_GRP_EXTENT] >> ANIMATION_HALF_BITS);
  height = (words[ANIMATION_GRP_EXTENT] & ANIMATION_HALF_MASK);
  bytes = words[ANIMATION_GRP_PDAT];
  entries = _padded_palette(count);
  data += (ANIMATION_GRP_WORDS * ANIMATION_WORD);
  if((x >= GAME_SCREEN_W) || (y >= GAME_SCREEN_H) || (width == 0U) || (height == 0U) ||
     (width > (GAME_SCREEN_W - x)) || (height > (GAME_SCREEN_H - y)))
    _invalid("ANM5 group screen geometry");
  if((count == 0U) || (count > ANIMATION_PLUT_COLORS) || (entries > (u32)(end - data)) ||
     ((bytes & (ANIMATION_WORD - 1U)) != 0U) || (bytes > ((u32)(end - data) - entries)))
    _invalid("ANM5 group PLUT/PDAT extent");

  validation_->_cursor = (data + entries);
  validation_->_group_end = (validation_->_cursor + bytes);
  validation_->_width = width;
  validation_->_rows = height;
  validation_->_groups--;
}


static
void
_begin_record(AnimationValidation *validation_,
              const u8            *record_,
              const u8            *end_,
              int                  full_)
{
  u32 count = *(const u32 *)record_;

  if((count > ANIMATION_GROUPS) || (full_ && (count == 0U)))
    _invalid("ANM5 record group count");
  validation_->_cursor = (record_ + ANIMATION_WORD);
  validation_->_record_end = end_;
  validation_->_groups = count;
}


static
int
_validate_record_chunk(AnimationValidation *validation_)
{
  if(validation_->_rows != 0U)
    {
      _validate_next_row(validation_);
      return 0;
    }

  if(validation_->_groups != 0U)
    {
      _begin_group(validation_);
      _validate_next_row(validation_);
      return 0;
    }

  if(validation_->_cursor != validation_->_record_end)
    _invalid("ANM5 record unowned suffix");
  return 1;
}


static
void
_validate_frame_chunk(AnimationWindow *slot_, u32 limit_)
{
  AnimationValidation *validation = &slot_->_validation;
  u32 frame = validation->_frame;

  if(validation->_record_end == NULL)
    {
      const u32 *entry = _window_entry(slot_->_index);
      const u8 *data = slot_->_data;
      u32 start = g_ANIMATION._offsets[frame];
      u32 end = _record_limit(frame, limit_, entry);

      _begin_record(validation, (data + start), (data + end), frame == 0U);
    }

  if(_validate_record_chunk(validation))
    {
      validation->_record_end = NULL;
      validation->_frame = (frame + 1U);
    }
}


static
void
_validate_until(u32 window_, u32 end_)
{
  AnimationWindow *slot = _window_slot(window_);
  AnimationValidation *validation = &slot->_validation;
  u32 limit = _window_limit(window_);

  assert((slot->_index == window_) && (end_ <= limit));
  while(validation->_frame < end_)
    _validate_frame_chunk(slot, limit);
}


static
void
_validate_seek_checkpoint(AnimationWindow *slot_, u32 first_)
{
  AnimationValidation validation;
  const u8 *data = slot_->_data;

  assert(slot_->_index != 0U);
  if(slot_->_checkpoint_valid)
    return;

  // Independent from forward admission: this record is consumed only on seek.
  memset(&validation, 0, sizeof(validation));
  _begin_record(&validation, data, (data + g_ANIMATION._offsets[first_]), 1);
  while(!_validate_record_chunk(&validation))
    {
    }

  slot_->_checkpoint_valid = 1;
}


static
void
_admit_initial_windows(void)
{
  int has_next = (g_ANIMATION._window_count > 1U);

  _read_window(0);
  _join_read();
  if(has_next)
    _read_window(1);
  _validate_until(0, _window_limit(0));
  if(has_next)
    {
      _join_read();
      _validate_until(1, _window_limit(1));
    }
}


static
void
_validate_ahead(u32 field_)
{
  u32 window = g_ANIMATION._window;
  u32 end = (window + ANIMATION_WINDOW_SLOTS);

  if(g_ANIMATION._reading)
    {
      s32 done = CheckIO(g_ANIMATION._io);

      _check_sdk(done, "ANM5 check sector request");
      if(done > 0)
        _join_read();
    }

  if(end > g_ANIMATION._window_count)
    end = g_ANIMATION._window_count;
  for(; window < end; window++)
    {
      AnimationWindow *slot = _window_slot(window);
      u32 limit = _window_limit(window);

      if(slot->_index != window)
        break;
      while(slot->_validation._frame < limit)
        {
          // One bounded native row plus fixed metadata between VBL samples.
          if(GrafBase->gf_VBLNumber != field_)
            return;
          _validate_frame_chunk(slot, limit);
        }
    }
}


static
const u32 *
_append_group(const u32 *words_, int identity_)
{
  u32 origin = words_[ANIMATION_GRP_ORIGIN];
  u32 size = words_[ANIMATION_GRP_EXTENT];
  u32 count = (origin & ANIMATION_BYTE_MASK);
  u32 width = (size >> ANIMATION_HALF_BITS);
  u32 height = (size & ANIMATION_HALF_MASK);
  u32 row_words = (((width * ANIMATION_CEL_BPP) + 31U) >> 5);
  const u8 *indices = (const u8 *)(words_ + ANIMATION_GRP_WORDS);
  CCB *cel = &g_ANIMATION._chain[g_ANIMATION._layers++];
  u16 *plut = (u16 *)cel->ccb_PLUTPtr;
  u32 i;

  for(i = 0; i < count; i++)
    {
      u32 index = indices[i];

      plut[i] = (u16)(identity_ ? index : g_ANIMATION._colors[index]);
    }

  cel->ccb_SourcePtr = (CelData *)(indices + _padded_palette(count));
  cel->ccb_XPos = (s32)(origin & 0xffff0000U);
  cel->ccb_YPos = (s32)((origin & 0xff00U) << ANIMATION_BYTE_BITS);
  cel->ccb_PRE0 = (((height - PRE0_VCNT_PREFETCH) << PRE0_VCNT_SHIFT) | PRE0_BPP_6);
  cel->ccb_PRE1 = (((width - PRE1_TLHPCNT_PREFETCH) | PRE1_TLLSB_PDC0) |
                   (row_words > PRE1_WOFFSET_PREFETCH ?
                    ((row_words - PRE1_WOFFSET_PREFETCH) << PRE1_WOFFSET10_SHIFT) : 0U));
  cel->ccb_Width = (s32)width;
  cel->ccb_Height = (s32)height;
  return (const u32 *)((const u8 *)cel->ccb_SourcePtr + words_[ANIMATION_GRP_PDAT]);
}


static
void
_append_record(Item bitmap_, const u8 *record_, int identity_)
{
  const u32 *words = (const u32 *)record_;
  u32 groups = *words++;

  if((g_ANIMATION._layers + groups) > ANIMATION_CHAIN)
    _draw_chain(bitmap_);
  while(groups != 0U)
    {
      words = _append_group(words, identity_);
      groups--;
    }
}


static
void
_apply_window(Item bitmap_, u32 window_, u32 first_, u32 end_)
{
  AnimationWindow *slot = _window_slot(window_);
  const u8 *data = slot->_data;
  u32 frame;
  int identity = (bitmap_ == g_ANIMATION._bitmap);

  if((slot->_index != window_) || (end_ > slot->_validation._frame))
    _invalid("ANM5 window submitted before admission");
  assert(first_ >= _window_entry(window_)[ANIMATION_WIN_FIRST]);
  for(frame = first_; frame < end_; frame++)
    _append_record(bitmap_, (data + g_ANIMATION._offsets[frame]), identity);
}


static
void
_restore_checkpoint(const u8 *record_)
{
  const u32 *source = g_ANIMATION._identity;
  u32 word;

  // Native identity PLUTs cannot produce bits 8..14. Poison only on an
  // explicit restore to detect checkpoint holes before applying any delta.
  memset(g_ANIMATION._identity, ANIMATION_BYTE_MASK, ANIMATION_SURFACE);
  _append_record(g_ANIMATION._bitmap, record_, 1);
  _draw_chain(g_ANIMATION._bitmap);
  for(word = 0; word < (ANIMATION_PIXELS / 2U); word++)
    {
      if((source[word] & ANIMATION_NONINDEX_BITS) != 0U)
        _invalid("ANM5 checkpoint does not restore the full indexed raster");
    }
}


static
void
_seek_source(u32 window_, u32 frame_)
{
  const u32 *entry = _window_entry(window_);
  AnimationWindow *slot = _window_slot(window_);
  u32 first = entry[ANIMATION_WIN_FIRST];

  if(g_ANIMATION._reading)
    _join_read();
  _forget_screens();
  _require_window(window_);
  _validate_until(window_, (frame_ + 1U));
  if(window_ != 0U)
    _validate_seek_checkpoint(slot, first);
  _restore_checkpoint(slot->_data);
  if(window_ == 0U)
    first++;

  _apply_window(g_ANIMATION._bitmap, window_, first, (frame_ + 1U));
  _draw_chain(g_ANIMATION._bitmap);
  g_ANIMATION._window = window_;
  g_ANIMATION._frame = frame_;
}


static
void
_advance_source(u32 window_, u32 frame_)
{
  u32 current = g_ANIMATION._window;
  u32 first = (g_ANIMATION._frame + 1U);

  if(window_ != current)
    {
      // A demand miss is an exact checkpoint seek, not an overwrite of
      // a window that a clean screen slot still needs for its pending layers.
      if((_window_slot(window_)->_index != window_) && (g_ANIMATION._pending != window_))
        {
          _seek_source(window_, frame_);
          return;
        }

      _require_window(window_);
      _validate_until(current, _window_limit(current));
      _validate_until(window_, (frame_ + 1U));
      _apply_window(g_ANIMATION._bitmap, current, first, _window_limit(current));
      first = _window_entry(window_)[ANIMATION_WIN_FIRST];
    }
  else
    {
      _validate_until(window_, (frame_ + 1U));
    }

  _apply_window(g_ANIMATION._bitmap, window_, first, (frame_ + 1U));
  _draw_chain(g_ANIMATION._bitmap);
  g_ANIMATION._window = window_;
  g_ANIMATION._frame = frame_;
}


static
void
_forget_screens(void)
{
  u32 screen;

  g_ANIMATION._last_hold = ANIMATION_NONE;
  for(screen = 0; screen < ANIMATION_SCREEN_SLOTS; screen++)
    g_ANIMATION._displayed[screen] = ANIMATION_NONE;
}


static
int
_draw_delta(Item bitmap_, u32 previous_)
{
  u32 current = g_ANIMATION._window;
  u32 first = (previous_ + 1U);
  u32 window;

  if((previous_ == ANIMATION_NONE) || (previous_ > g_ANIMATION._frame))
    return 0;
  if(previous_ == g_ANIMATION._frame)
    return 1;

  window = _frame_window(first);
  if(window != current)
    {
      // Two slabs can retain at most the previous and current ranges.
      if(((window + 1U) != current) || (_window_slot(window)->_index != window))
        return 0;
      _apply_window(bitmap_, window, first, _window_limit(window));
      first = _window_entry(current)[ANIMATION_WIN_FIRST];
    }

  _apply_window(bitmap_, current, first, (g_ANIMATION._frame + 1U));
  _draw_chain(bitmap_);
  return 1;
}


static
int
_has_pending_screens(u32 window_)
{
  u32 screen;
  u32 last = (_window_limit(window_) - 1U);

  for(screen = 0; screen < ANIMATION_SCREEN_SLOTS; screen++)
    {
      if(g_ANIMATION._displayed[screen] < last)
        return 1;
    }

  return 0;
}


static
void
_prefetch_window(void)
{
  u32 window = (g_ANIMATION._window + 1U);
  u32 old;

  if(g_ANIMATION._reading || (window == g_ANIMATION._window_count))
    return;
  old = _window_slot(window)->_index;
  if(old == window)
    return;
  if((old < g_ANIMATION._window) && _has_pending_screens(old))
    return;

  _read_window(window);
}


static
void
_update_colors(void)
{
  const u8 *dac = g_ANIMATION._dac;
  u32 gain = g_ANIMATION._gain;
  u32 index;

  for(index = 0; index < ANIMATION_DAC_COLORS; index++)
    {
      u32 red = ((*dac++ * gain) >> ANIMATION_RGB_SHIFT);
      u32 green = ((*dac++ * gain) >> ANIMATION_RGB_SHIFT);
      u32 blue = ((*dac++ * gain) >> ANIMATION_RGB_SHIFT);

      g_ANIMATION._colors[index] = ((red << 10) | (green << 5) | blue);
    }
}


static
void
_publish_snapshot(void)
{
  const u32 *palette = g_ANIMATION._colors;
  const u32 *source = g_ANIMATION._identity;
  u32 *upper = g_ANIMATION._pixels;
  u32 y;

  // LRFORM puts adjacent vertical pixels in one big-endian word; produce
  // horizontal pairs in the linear CEL without subword VRAM writes.
  for(y = 0; y < GAME_SCREEN_H; y += 2U)
    {
      u32 *lower = (upper + (GAME_SCREEN_W / 2U));
      u32 x;

      for(x = 0; x < (GAME_SCREEN_W / 2U); x++)
        {
          u32 a = *source++;
          u32 b = *source++;

          *upper++ = ((palette[((a >> ANIMATION_HALF_BITS) & ANIMATION_BYTE_MASK)] << 16) |
                       palette[((b >> ANIMATION_HALF_BITS) & ANIMATION_BYTE_MASK)]);
          *lower++ = ((palette[(a & ANIMATION_BYTE_MASK)] << 16) |
                       palette[(b & ANIMATION_BYTE_MASK)]);
        }

      upper = lower;
    }
}
