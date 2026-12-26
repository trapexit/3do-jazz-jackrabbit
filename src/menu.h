/* Copyright (c) 2026. Native retail Jazz menu flow. */
#pragma once

#include "types.h"
#include "indexed_cel.h"

// Selection pages preload individual art components into the dormant atlas tail
// and fullscreen owner. Navigation relinks borrowed CCBs without I/O, parsing or
// pixel edits. Other screens borrow fullscreen storage. A/Start confirms; B/X
// backs out, except X cancels key capture.
// MNF3 owns original MENU RGB6 and live PLUT storage; glyphs retain coded6
// original group7/local indices. MDB2 count1 overlays retain every source index.
// FULLSETUP uses MENU colors; game options use the live Level/Bonus OUTPUT.
// GAME glyphs use original XLATgray[15,13,11,9,6,4,2,0]; selected1 ORs32,
// SAVE name-edit2 ORs48. SETUP selected glyphs retain raw+8 instead.
// Paused UI is presentation-only; each WORLD-Level close restores canonical
// terrain-ring history through LevelRestoreNativeModalHistory before owner exit.
// Actual WORLD-Level ENTER callbacks preserve only the remaining countdown.
// GAMEOPTIONS close copies history then resumes it; SAVE/LOAD resume then copy.
// WORLD SAVE/LOAD return to LEVEL, not a still-live parent menu; PIT/audio run on.
// Digital volume bars retain source144 (setup) or16 foreground/31 backdrop (game).
// Saved0..100/audio gains stay unchanged; visual raw=floor(percent*240/100).
// Custom Key Setup waits for confirm release before accepting a new pad press.
// Digital Pad Setup confirms neutral, then tests Up+Left and Down+Right.
// Difficulty precedes episodes; campaign starts through PLANET.
// Attract slots1..4 run demos;2/4 first show scores,5 replays startup.
// Scores are fixed episode rows; a timed table continues the owning flow.
// Required MDB2 count1 loader into the existing exclusive modal/screen owner.
// Borrowed bank/member views expire on the next menu/screen load or menu close.
const IndexedCelBank *MenuLoadIndexedOverlay(const char *path_);
Err MainMenuEnter(void);
void MainMenuExit(void);
void MainMenuUpdate(void);
Err DifficultyMenuEnter(void);
void DifficultyMenuExit(void);
void DifficultyMenuUpdate(void);
Err EpisodeMenuEnter(void);
void EpisodeMenuExit(void);
void EpisodeMenuUpdate(void);
Err LoadMenuEnter(void);
void LoadMenuExit(void);
void LoadMenuUpdate(void);
Err SaveMenuEnter(void);
void SaveMenuExit(void);
void SaveMenuUpdate(void);
Err SetupMenuEnter(void);
void SetupMenuExit(void);
void SetupMenuUpdate(void);
Err GameOptionsEnter(void);
void GameOptionsExit(void);
void GameOptionsUpdate(void);
Err QuitMenuEnter(void);
void QuitMenuExit(void);
void QuitMenuUpdate(void);
Err PlanetEnter(void);
void PlanetExit(void);
void PlanetUpdate(void);
void PlanetSetWorld(int world_);
Err HiscoreMenuEnter(void);
void HiscoreMenuExit(void);
void HiscoreMenuUpdate(void);
Err InstructMenuEnter(void);
void InstructMenuExit(void);
void InstructMenuUpdate(void);
Err OrderMenuEnter(void);
void OrderMenuExit(void);
void OrderMenuUpdate(void);
// Called after the episode ending, or directly on game over; never persists.
// Eligible records use the editor, otherwise the read-only native timed table.
void MenuBeginScore(int episode_, int score_, int eligible_);
Err NameEntryEnter(void);
void NameEntryExit(void);
void NameEntryUpdate(void);
int MenuChosenEpisode(void);
int MenuChosenDifficulty(void);
int MenuChosenMap(void);
void MenuRestoreSelection(int episode_, int difficulty_);
/* Select authored attract state in memory only; never update saved settings. */
void MenuSelectAttract(int episode_, int difficulty_);
// Shell sets the scene to resume after an in-game save/load cancellation.
void MenuSetReturnState(int state_);
