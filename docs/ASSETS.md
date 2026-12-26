# Adding the game files

The source code builds without any game data, but a playable disc needs files from
your own copy of Jazz Jackrabbit and from the 3DO SDK. Neither is included here,
and nothing you generate from them may be redistributed.

## 1. Copy the retail files

You need the **CD version** of Jazz Jackrabbit for DOS (the one whose title screen
says "Jazz Jackrabbit CD"). The shareware and floppy versions lack some levels and
will not work.

Copy the contents of the game directory on the CD into `orig/Jazz/`, so that this
file exists:

```
orig/Jazz/FILE0001.EXE
```

- Keep the original names, in **upper case**. Linux treats `level0.000` and
  `LEVEL0.000` as different files.
- Extra files, such as installers, are ignored.

Check the copy:

```sh
make check-retail
```

This compares all 337 files the project was written against with
`docs/evidence/oracle-jazz-files.sha256`, and names any that are missing or different.

## 2. Install the tools

- The 3DO DevKit. Point `TDO_DEVKIT_PATH` at it.
- Python 3.11 or newer with Pillow.
- For music: a C compiler, CMake, Git and network access. The build downloads and
  compiles one fixed version of libxmp.

## 3. Convert everything

```sh
export TDO_DEVKIT_PATH=/absolute/path/to/3do-devkit
make assets
make all
```

`make assets` fills `takeme/`, which becomes the disc's file system. `make all` then
builds the game, checks that every asset is current, and writes `iso/Jazz.iso`. If a step fails, fix the cause and resume with, for
example, `python3 -B tools/build_assets.py --from menus`.

| Step | Tool | Reads | Writes |
|---|---|---|---|
| `verify` | `tools/retail.py` | all retail files | nothing |
| `system` | `tools/build_assets.py` | SDK `takeme/` | `takeme/AppStartup`, `takeme/System/` |
| `banner` | `tools/jz_banner.py`, `3it` | `STARTUP.0SC`, `FONTBIG.0FN` | `takeme/BannerScreen` |
| `levels` | `tools/jz_convert.py` | levels, tiles, sprites, scenes, demos | `takeme/Jazz/`, `src/levels_gen.h` |
| `bonus` | `tools/jz_bonus.py` | `BONUS*`, `CDBONUS*`, `FILE0001.EXE` | `takeme/Jazz/Bonus/` |
| `menus` | `tools/jz_menus.py` | `MENU.000`, menu fonts | menu pages in `takeme/Jazz/` |
| `fonts` | `tools/jz_fonts.py` | `PANEL.000`, `FONTS.000` | status bar and message fonts |
| `sounds` | `tools/jz_sfx.py` | `SOUNDS.*` | `takeme/Jazz/sfx.bin`, `src/sfx_gen.h` |
| `music` | `tools/musenc.py` | `*.PSM` | `takeme/Jazz/MUS/` |

The `system` step keeps an existing `takeme/AppStartup` or `takeme/System/`; delete them to copy fresh ones
from the SDK. `tools/jz_menus.py --menu-date 1994-12-20` builds the Christmas menu instead
of the standard one.

## Where things live

| Path | Contents | In this repository |
|---|---|---|
| `orig/Jazz/` | your retail files | no |
| `takeme/` | generated disc contents and the SDK's files | no |
| `src/levels_gen.h`, `src/sfx_gen.h` | generated tables needed to compile | yes |
| `build/`, `iso/` | build output | no |

The file formats are described in `docs/evidence/format-notes.md`. To look at the
retail artwork, run `python3 -B tools/jz_dump.py`; it writes PNG files to `build/preview/`.
