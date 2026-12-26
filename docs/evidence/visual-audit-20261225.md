# Visual audit, 2026-12-25 (not a release qualification)

Method: retail DOS game in DOSBox Pure (levels aliased into the 1-1 slot in a
scratch copy, level/world bytes rewritten), against a private diagnostic ISO that
holds each level's opening view at Medium difficulty. Compared on Opera
(pixel diff), physical Sanyo TRY and MiSTer (by eye).

## Coverage

| Screens | DOS vs Opera | Console | MiSTer |
|---|---|---|---|
| 76 campaign-reachable levels, opening view only | 76/76 | 66/76 (missing 66, 69-78) | 60/76 (missing 61-76 in level order) |
| Main menu, difficulty, planet | compared | seen (shipping ISO) | not done |
| Load, setup, key setup, high scores, quit, difficulty, episodes (DOS clock set to July) | compared, identical except volume settings and pad button names | high scores and load seen | not done |
| All 11 instruction pages, all 4 order pages | compared, identical | not done | not done |
| Pause, in-game Esc, save and load dialogs | compared (level 0) | not done | not done |
| Bonus maps (30), start view and demo label | 30/30 compared | seen for at least 22 distinct maps, by eye | not done |
| 10 endings and the cheat screen | every still identical; animation frames identical where both sides caught the same frame | not done | not done |
| Game-over (continue) screen | 24 sampled frames, identical | not done | not done |
| Name entry, gameplay beyond the opening view | not compared | not done | not done |

Levels 1, 8 and 47 are not reachable in the campaign. Audio, gameplay beyond the
opening view were not measured. Frame rate with these fixes: Opera only, all 76
levels and 30 bonus maps at 30 FPS or better on average, and no late frame on any
of the 76 levels. Console results are in the last section.

## Defects

1. **Fixed:** the boot banner stayed visible in the 20 lines above and
   below the 320x200 picture. `takeme/BannerScreen` (and `tools/jz_banner.py`) now
   keep those lines black; the splash art is about 17% shorter. Confirmed on the console.
2. **Fixed:** levels 71 and 74 (deep-water effect 11), backdrop above
   the water. DOS fills it with palette entry 127, set to sky entry
   `((water - 164) / 3) & 255`, where water is the raw level value. Fitted to 29 DOS
   captures (within one RGB6 step); level 74 agrees independently. The port drew
   overwritten sky indices (stripes) and never set entry 127. Level 71 now has no
   differing pixels (threshold 30) on Opera; level 74 differs only in moving mines
   and a 3-pixel water line, presumed to be its bobbing.
3. `environment_smoke.inc` expected sky rows in the top 23 lines of level 74; DOS
   captures there show one flat color, so the expectation was corrected.
4. **Fixed:** the order-info body text used `FONTINY` instead of
   `FONT2`. `ORDER.0SC` declares font 1 twice; `tools/jz_scene.py` now keeps the
   first declaration, as DOS does. Order assets regenerated; page 1 matches DOS on
   Opera; scene tests 23/23.

5. **Fixed:** order pages 3 and 4 had the wrong text colour. DOS adds
   the script colour code to each glyph index; `tools/jz_scene.py` painted the
   flat entry instead. `ORDER.0SC` and `END.0SC` (quit) are the only scripts with
   non-zero codes; both regenerated and both match on Opera.

6. **Fixed:** in-game Esc, save and load dialogs. The panel used palette
   index 16 (green on level 0) instead of 31, title ink was not translated to the
   level palette, volume bars were invisible, and text spacing, save/load position,
   titles and rows differed. `tools/jz_menus.py` and `src/menu.c` now follow DOS;
   Opera differs only in corner pixels and the volume setting. The in-game setup,
   controls and pad dialogs share the panel fix but were not compared.

7. **Fixed:** bonus stages. The "GET n GEMS" text appeared only in demos;
   DOS shows it to players for 181 frames at x=80. Jazz had no shadow: DOS routine
   3:0db5 ANDs seven rows of floor indices with 3. The demo label sat 4 pixels high
   and 2 left, without its black box. The port drops the goal text without DOS's
   shatter effect. Opera: all 30 maps hold at least 30 rendered FPS.
   Remaining bonus differences are colour-cycle phase.
8. **Fixed:** main-menu dialogs. Panel positions, bevels, title-strip
   shading, one-pixel letter spacing, and the whole high-score table (red headings,
   rules, thousands separator, positions) now follow DOS.
9. **Fixed:** scene pages. Type 3 pictures carry one leading byte, so every page
   using one was drawn 1 pixel right. Odd-width centred lines, page
   counters and one order heading were also misplaced. `tools/jz_scene.py`.

10. **Fixed:** the game-over screen was missing. DOS plays `CONTINUE.0SC`
   after the last life: YES plays the get-up animation and restarts the same level
   with score 0, three lives and the basic blaster; NO or Esc goes to the high scores.
   The port went straight to the high scores. A/Start answers yes and B/X no. Tested
   end to end on Opera at level 4. The scene uses the page palette rather than the
   one inside the animation. Assumed, not measured: the next bonus map and the cheat
   flag carry over when continuing.

11. **Fixed:** scenery corruption during play. An earlier change put a
   71 KB terrain cache at the end of the shared level memory, a range the hardware
   tile cache also owns. Once the tile cache grew that far, each overwrote the
   other and tiles turned into stripes, in level 1 from the first life. The terrain
   cache now takes only memory nothing else claimed. A per-frame checksum of the
   tile cache found overwritten tiles before the fix (log capped) and none after, on the
   same demo route. The console showed clean scenery on that route. The two owners shared that range on every hardware-drawn level;
   corruption was observed only in level 1.
12. **Fixed:** idle level demos. The tape's fire, weapon and jump bits
   were rotated, inputs were released after one tick instead of held for four, demos
   3 and 4 played the wrong levels (tape headers store level before world), and all
   three now start on Medium as DOS does. DEMO replaces GET READY. The later drift
   came from real gameplay differences; see "Gameplay comparison" below.

Level 30 is not a defect: an enemy shot hits Jazz in the first seconds, and DOS and
the port then follow the same sequence.

## Gameplay comparison, 2026-12-26

Method: DOSBox Pure and Opera both play the same tapes, and Jazz's position, score,
energy, death state and pose are compared at every game tick. The random seed
and half-tick flag are pinned to equal values at level start, because DOS carries
them over from whatever ran before.

- The original tapes for demos 1 and 2 match for their full length (about 4,090 ticks).
  Demo 3 matches for the 1,622 ticks captured. These runs predate the boss
  fixes. A recheck after them showed the port one tick off at the very start of demos 2 and 3
  and matching afterwards; the cause was not traced.
- A 1,600-tick random tape for each of the 76 reachable levels: position, score, energy
  and death match on all 76 until the tape ends. Levels 73 and 74 needed a run
  of their own to remove carry-over from the level before.
- Limits: one random tape per level, Medium difficulty, no bonus maps, and most tapes
  do not reach the far parts of a level or finish a boss.

Gameplay differences found this way and fixed:

1. Turning round applies both turn braking and friction; water, ice and fast-feet
   speeds follow DOS (5:70xx).
2. Hitting a ceiling no longer cancels a jump. Platforms and bridges no longer do either.
3. Tube and fast-feet top speed is 8, 10 or 12 by difficulty, not always 8.
4. Released jumps under water fade on every fourth tick.
5. 174 hidden springs in 11 levels did nothing; they now work (1:1ee2). Used
   springs return to rest.
6. A weapon change with no other loaded weapon advances the random generator for
   14 ticks (4:351c). **Open:** DOS also shows static in the weapon window; the port does not.
7. Bosses. Final boss: wind was four times too strong. Charger: wrong wall probe
   and lane choice. Shell: sub-pixel targeting and one extra rest tick. Snake: attack order
   reset when it left view, and its aim ignored a ducking Jazz. Homing shots: vertical
   path used sine instead of cosine. Thrown pieces (movement 47) ran another
   object's routine. Two-shot boss: first shot used the wrong firing pose. All bosses:
   contact and shots now test the plain left/right pose, not the drawn one.

## Console frame rate, 2026-12-26

Sanyo TRY, scripted rate disc, 360 fields per scene, built just before
the gameplay fixes above. The final build was not measured on the console. The target is two fields per frame.

- Levels: 66 of 76 never late. Late fields: WORLD69 11, WORLD11 9, WORLD29 8, WORLD74 7,
  WORLD26 4, WORLD25 3, WORLD64 3, WORLD56 2, WORLD12 1, WORLD19 1. Longest frame: 3 fields.
- Bonus maps: none of the 30 holds the target. 9 to 39 late fields per scene (about 27 to 29
  FPS); longest frame 5 fields (BONUS16). Opera did not show this.

## Observed differences, not treated as defects

- DOS shows a Christmas main menu and difficulty backdrop (December date); the port does not.
- Moving enemies and animation phases differ frame to frame.
- A one-line olive artifact below the picture appears in Opera only.

## Open

- Weapon-window static on a failed weapon change is not drawn.
- `shoreline-raster` diagnostic: with software drawing forced, level 71 shows wrong
  tiles along the right edge while scrolling. The hardware path that ships is correct.
  The fault is older than this audit; whether a normal game can reach it
  through the software fallback is not known.
- Bonus maps run below 30 FPS on the console; ten levels have a few late frames.
- Everything marked "not done" or "not compared" in the coverage table.
