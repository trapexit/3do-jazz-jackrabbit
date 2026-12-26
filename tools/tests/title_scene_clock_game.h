#pragma once

#include "stddef.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef signed int s32;
typedef int Err;
typedef int Item;
typedef void CelData;

#define GAME_SCREEN_W 320
#define GAME_SCREEN_H 200
#define MAXSCREENS 2
#define MEMTYPE_DRAM 0
#define CREATECEL_UNCODED 0
#define CCB_SKIP 1U
#define CCB_LAST 2U
#define CCB_PACKED 4U
#define CCB_BGND 8U
#define CCB_NOBLK 16U
#define ControlX 1U
#define ControlB 2U
#define ControlA 4U
#define ControlStart 8U
#define ControlDown 16U
#define ControlRight 32U
#define ControlUp 64U
#define ControlLeft 128U
#define GS_MENU 1

typedef struct CCB
  {
    CelData *ccb_SourcePtr;
    u32 ccb_Flags;
    s32 ccb_XPos;
    s32 ccb_YPos;
    s32 ccb_HDX;
    s32 ccb_HDY;
    s32 ccb_VDX;
    s32 ccb_VDY;
  } CCB;

typedef struct ScreenContext
  {
    Item sc_Screens[MAXSCREENS];
    Item sc_BitmapItems[MAXSCREENS];
    u32 sc_NumScreens;
    u32 sc_curScreen;
  } ScreenContext;

typedef struct Game
  {
    ScreenContext sc;
    int state;
    u32 padButtons;
    u32 padPressed;
    int quit;
  } Game;

extern Game gGame;

u32 GameTimeUsec(void);
u32 GameSampleTimeUsec(void);
u32 GameScreenStorageCapacity(void);
u32 LevelModalScreenStorageCapacity(void);
void *GameBorrowScreenStorage(u32 bytes_);
void *GameLoadFile(const char *path_, u32 *bytes_, u32 memory_type_);
void *LoadFileHere(const char *path_, s32 *bytes_, void *owner_, u32 capacity_);
void UnloadFile(void *owner_);
void game_asset_panic(const char *path_, const char *phase_);
CCB *ParseCel(void *owner_, s32 bytes_);
s32 InitCel(CCB *cel_, s32 width_, s32 height_, s32 bpp_, s32 flags_);
Err SceneAnimationBegin(const char *path_, CCB **out_);
void SceneAnimationFrame(u32 frame_);
void SceneAnimationSetGain(u32 gain_);
void SceneAnimationDraw(int incremental_);
void SceneAnimationEnd(void);
Err MusicPlay(const char *path_);
void MusicStop(void);
Err SetScreenColors(Item screen_, u32 *entries_, u32 count_);
Err ResetScreenColors(Item screen_);
u32 MakeCLUTColorEntry(u32 index_, u32 red_, u32 green_, u32 blue_);
Err DrawCels(Item bitmap_, CCB *cel_);
