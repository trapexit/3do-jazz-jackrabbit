// Host-only delayed-I/O clock fixture for the production title translation unit.
#include "game.h"

#include "stdlib.h"

Game gGame;
static CCB g_FIXTURE_CEL;
static u8 g_FIXTURE_PROGRAM[172];
static u32 g_FIXTURE_OWNER[140288U / sizeof(u32)];
static u32 g_FIXTURE_CACHED_USEC = 1000U;
static u32 g_FIXTURE_EXTERNAL_USEC = 1000U;
static u32 g_FIXTURE_SAMPLES;
static u32 g_FIXTURE_LOADS;


static
void
_fixture_fail(int line_)
{
  exit(line_);
}


static
void
_fixture_require(int condition_, int line_)
{
  if(!condition_)
    _fixture_fail(line_);
}


u32
GameTimeUsec(void)
{
  return g_FIXTURE_CACHED_USEC;
}


u32
GameSampleTimeUsec(void)
{
  g_FIXTURE_SAMPLES++;
  g_FIXTURE_CACHED_USEC = g_FIXTURE_EXTERNAL_USEC;
  return g_FIXTURE_CACHED_USEC;
}


void *
GameLoadFile(const char *path_, u32 *bytes_, u32 memory_type_)
{
  (void)path_;
  _fixture_require(memory_type_ == MEMTYPE_DRAM, 10);
  g_FIXTURE_EXTERNAL_USEC += 900000U;
  *bytes_ = sizeof(g_FIXTURE_PROGRAM);
  return g_FIXTURE_PROGRAM;
}


void *
LoadFileHere(const char *path_, s32 *bytes_, void *owner_, u32 capacity_)
{
  (void)path_;
  _fixture_require(owner_ == (void *)g_FIXTURE_OWNER, 11);
  _fixture_require(capacity_ >= (GAME_SCREEN_W * GAME_SCREEN_H * sizeof(u16)), 12);
  g_FIXTURE_LOADS++;
  g_FIXTURE_EXTERNAL_USEC += 400000U;
  *bytes_ = 0;
  return owner_;
}


CCB *
ParseCel(void *owner_, s32 bytes_)
{
  (void)bytes_;
  _fixture_require(owner_ == (void *)g_FIXTURE_OWNER, 13);
  return &g_FIXTURE_CEL;
}


u32
GameScreenStorageCapacity(void)
{
  return sizeof(g_FIXTURE_OWNER);
}


u32
LevelModalScreenStorageCapacity(void)
{
  return 0U;
}


void *
GameBorrowScreenStorage(u32 bytes_)
{
  _fixture_require(bytes_ <= sizeof(g_FIXTURE_OWNER), 14);
  return g_FIXTURE_OWNER;
}


Err
SceneAnimationBegin(const char *path_, CCB **out_)
{
  (void)path_;
  (void)out_;
  _fixture_fail(15);
  return -1;
}


void
SceneAnimationFrame(u32 frame_)
{
  (void)frame_;
  _fixture_fail(16);
}


void
SceneAnimationSetGain(u32 gain_)
{
  (void)gain_;
}


void
SceneAnimationDraw(int incremental_)
{
  (void)incremental_;
  _fixture_fail(22);
}


void
SceneAnimationEnd(void)
{
}


Err
MusicPlay(const char *path_)
{
  (void)path_;
  _fixture_fail(17);
  return -1;
}


void
MusicStop(void)
{
  g_FIXTURE_EXTERNAL_USEC += 200000U;
}


s32
InitCel(CCB *cel_, s32 width_, s32 height_, s32 bpp_, s32 flags_)
{
  (void)cel_;
  (void)flags_;
  return ((width_ * height_ * bpp_) / 8);
}


Err
SetScreenColors(Item screen_, u32 *entries_, u32 count_)
{
  (void)screen_;
  (void)entries_;
  _fixture_require(count_ == 32U, 18);
  return 0;
}


Err
ResetScreenColors(Item screen_)
{
  (void)screen_;
  return 0;
}


u32
MakeCLUTColorEntry(u32 index_, u32 red_, u32 green_, u32 blue_)
{
  return ((index_ << 24) | (red_ << 16) | (green_ << 8) | blue_);
}


Err
DrawCels(Item bitmap_, CCB *cel_)
{
  (void)bitmap_;
  _fixture_require(cel_ != NULL, 19);
  return 0;
}


void
UnloadFile(void *owner_)
{
  _fixture_require(owner_ == (void *)g_FIXTURE_PROGRAM, 20);
}


void
game_asset_panic(const char *path_, const char *phase_)
{
  (void)path_;
  (void)phase_;
  _fixture_fail(21);
}


#include "title.c"


static
void
_fixture_word(u32 offset_, u32 value_)
{
  g_FIXTURE_PROGRAM[offset_] = (u8)(value_ >> 24);
  g_FIXTURE_PROGRAM[offset_ + 1U] = (u8)(value_ >> 16);
  g_FIXTURE_PROGRAM[offset_ + 2U] = (u8)(value_ >> 8);
  g_FIXTURE_PROGRAM[offset_ + 3U] = (u8)value_;
}


static
void
_fixture_program(void)
{
  u32 page;

  memset(g_FIXTURE_PROGRAM, 0, sizeof(g_FIXTURE_PROGRAM));
  memcpy(g_FIXTURE_PROGRAM, "SCN3", 4);
  _fixture_word(4, 2);
  for(page = 0; page < 2U; page++)
    {
      u32 offset = (SCENE_HEADER_BYTES + (page * SCENE_PAGE_BYTES));

      _fixture_word(offset, 1);
      _fixture_word(offset + 16U, 1);
      _fixture_word(offset + 20U, (56U + (page * sizeof(u32))));
    }

  memcpy(g_FIXTURE_PROGRAM + 64U, "CTL4", 4);
}


static
void
_fixture_first_step(u32 admitted_, u32 samples_)
{
  _fixture_require(g_SCENE_LAST_USECS == admitted_, 30);
  _fixture_require(g_FIXTURE_CACHED_USEC == admitted_, 31);
  _fixture_require(g_FIXTURE_SAMPLES == samples_, 32);
  g_FIXTURE_EXTERNAL_USEC += 14269U;
  GameSampleTimeUsec();
  SceneUpdate();
  _fixture_require(g_SCENE_PAGE_ELAPSED == 14269U, 33);
  _fixture_require(g_SCENE_FADE_LEVEL == 1U, 34);
  _fixture_require(g_SCENE_LAST_USECS == (admitted_ + 14269U), 35);
}


int
main(void)
{
  u32 admitted;

  _fixture_program();
  _fixture_require(SceneEnter("Jazz/fixture") == 0, 36);
  _fixture_require(g_FIXTURE_LOADS == 1U, 37);
  admitted = g_FIXTURE_EXTERNAL_USEC;
  _fixture_first_step(admitted, 1U);
  g_SCENE_PHASE = ScenePhase_HOLD;
  _scene_request_page(1);
  g_SCENE_FADE_LEVEL = 0;
  _scene_complete_fade_out();
  _fixture_require(g_SCENE_PAGE == 1U, 38);
  _fixture_require(g_FIXTURE_LOADS == 2U, 39);
  admitted = g_FIXTURE_EXTERNAL_USEC;
  _fixture_first_step(admitted, 3U);
  SceneExit();
  return 0;
}
