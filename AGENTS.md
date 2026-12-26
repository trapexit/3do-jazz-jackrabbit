# Repository Guidelines

## Project Overview

Native 3DO port of Jazz Jackrabbit, using Portfolio APIs and hardware CEL rendering. Python host tools convert locally supplied DOS assets into target-ready data. Preserve original behavior, indexed-color effects, audio content, and bounded ARM60 memory use. Source packaging does not grant redistribution rights to game, SDK, or BIOS material.

## Architecture & Data Flow

- Asset flow: immutable `orig/Jazz/` inputs -> `tools/jj1fmt.py` decoders and `tools/jz_*.py` converters -> staged `takeme/Jazz/` banks, CELs, metadata, and generated C headers -> runtime loaders. `tools/musenc.py` packages libxmp-rendered music as MUS3.
- Runtime flow: `src/main.c` initializes Portfolio, polls input, samples time, simulates, transitions scenes, draws, and presents. `gGame` owns shell state; `gLevel`, `gSave`, and module-local storage own gameplay and persistence. This is explicit C subsystem ownership, not a dependency-injection framework.
- `level.c` orchestrates player, events, projectiles, effects, palette, and HUD. `pickup.c` owns the bounded event/actor pipeline, not just collectibles; `native_actor.c` implements original movement arithmetic. `bonus.c` owns the separate bonus simulation.
- Simulation and presentation have separate ownership. The shell uses bounded 16 ms steps; original 59.713 Hz timing is a distinct clock. Draw paths must not advance gameplay, RNG, or animation/palette clocks. Menus intentionally combine update/draw.
- `palette.c` and `native_nibble.c` preserve indexed/VGA provenance while producing RGB555/CEL output. `audio.c` serves resident SFX; `music.c` streams MUS3 through a dedicated worker and bounded DMA buffers. Do not assume frame-loop music pumping.

## Key Directories

- `src/`: SDK-targeted runtime and generated asset manifests.
- `tools/`: host converters, packaging, DSP tooling, and pinned host-renderer build; `tools/tests/` contains host tests and ARM diagnostic drivers.
- `orig/Jazz/`: original input corpus and behavior references; never modify or treat as disposable fixtures.
- `takeme/`: reviewed disc staging tree, including boot material and converted assets. It is not a temporary directory.
- `docs/evidence/`: recovered formats, original-input hashes, and retained evidence. `build/`, `iso/`, and `dist/` contain build/package outputs, not blanket deletion permission.

## Development Commands

Run from the repository root. Build first: `make run` has no build prerequisite.

| Purpose | Command |
| --- | --- |
| Activate SDK tools | `source activate-env` |
| Release executable and private ISO | `make -j2 all` |
| Executable only | `make launchme` |
| Force debug configuration rebuild | `make -B DEBUG=1 all` |
| Package current runtime stage | `make iso` |
| Build host music renderer | `make -C tools libxmp all` |
| Convert main asset corpus | `python3 tools/jz_convert.py` |
| Source-only archive | `make sources` |
| Launch existing ISO | `make run` |
| Host tests | `python3 -B -m unittest discover -s tools/tests -p 'test_*.py'` |

Specialized converters include `jz_fonts.py`, `jz_menus.py`, `jz_bonus.py`, and `jz_sfx.py`; inspect their CLI before regeneration. `make assets` regenerates the complete asset corpus. No established lint/formatter target exists. Make does not track compiler-flag changes, so switching `DEBUG` requires a forced rebuild. Make packaging targets replace existing outputs; direct `tools/release.py` commands refuse replacement unless `--replace` is supplied.

## Code Conventions & Common Patterns

- Target code is C89-oriented SDK C with existing compiler extensions, not modern host C. Preserve local formatting: older CamelCase APIs and four-space blocks coexist with newer snake_case helpers and two-space GNU-style blocks. Avoid unrelated restyling.
- Use existing SDK integer types (`u8`, `u16`, `u32`, `s32`), fixed-point representations, and explicit original byte/word wrapping. Preserve coordinate units and operation order; host-width arithmetic is not automatically equivalent.
- Reuse bounded, startup-reserved owners. Avoid per-frame allocations, copies, and file I/O. Borrowed map/bank/CEL views must expire before owner reuse; finish CEL submission before recycling its backing storage.
- `GameLoadFile` returns SDK-tracked storage: release with `UnloadFile`, not `FreeMem` using its logical length. Never unload/delete borrowed screen or animation CELs. Consult ownership comments before changing teardown.
- Required asset read/parse failures log context and call `game_asset_panic`; do not invent fallback assets or silent recovery. Programmer invariants use `assert`; expected save/NVRAM failures return recoverable statuses and preserve existing user files.
- Regenerate generated headers through their producers, especially `src/levels_gen.h` and `src/sfx_gen.h`; keep serialized formats, producers, consumers, and tests aligned. Music worker commands and acknowledgements are the existing asynchronous pattern; preserve their buffer lifetimes.

## Important Files

- `Makefile`, `activate-env`, `.devkit-path`: cross-build flags, SDK selection, and environment setup.
- `src/main.c`, `src/game.h`, `src/sim_clock.*`: entry point, shared shell contracts, scheduling, and asset ownership.
- `src/level.*`, `src/player.*`, `src/pickup.*`, `src/native_actor.*`: gameplay orchestration and original-state arithmetic.
- `tools/release.py`: separate source/private-image publication, input filtering, validation, and receipts.
- `docs/evidence/format-notes.md`, `docs/evidence/oracle-jazz-files.sha256`: recovered format authority and frozen input identities.
- `docs/ASSETS.md`: where retail files go and how each asset step works.
- `docs/PORTING-NOTES.md`: qualification limits and historical work. Historical passes are not proof for current edited sources.

## Runtime/Tooling Preferences

Use GNU Make, a Bash-compatible activation shell, the selected 3DO DevKit, and Python 3.11+; this is not a Node/Bun project. `activate-env` selects SDK tools, not a Python virtual environment. Check `.devkit-path` and `TDO_DEVKIT_PATH` rather than hard-coding workstation paths.

The target uses SDK `armcc`/`armlink`/`modbin`, big-endian ARM architecture 3, and no hardware FPU. Linux SDK compiler binaries require 32-bit x86 runtime support. Asset tooling needs Pillow and SDK `3it`; packaging needs `3dt`. No Python package-manager manifest is established. Host music requires a C compiler, CMake, and the exact libxmp revision pinned in `tools/Makefile`; do not substitute system libxmp or overwrite a modified dependency checkout.

`make run` delegates to the SDK RetroArch/Opera launcher; Opera core and BIOS setup are external. Native QA defaults to sibling `../opera-libretro/` tools and `../3do-roms/panafz1.bin`, overridable with `--harness`, `--core`, and `--bios`.

### Temporary Files and Cleanup

**Any and all temporary files must be cleaned up immediately once no longer needed**, including build/test artifacts, scratch assets, logs, captures, expendable evidence, and Python caches created by the task. Prefer automatically cleaned temporary directories and `python3 -B` to avoid caches.

Delete only proven task-owned, released outputs. Preserve original inputs, source changes, reviewed staging assets, active/reusable build dependencies, fixtures, failure receipts, and explicitly retained evidence. If evidence must be retained, inventory and hash-verify its archive before removing released live copies. Unknown ownership or active consumers means leave the file alone. Shared converter scratch under `/tmp/opencode/` is not permission to delete the parent tree.

Never use root `make distclean` for routine cleanup: it invokes `git clean -xfd`. `make clean` also deletes the current executable, `build/`, and `iso/`, including receipts; use it only when every affected output is released. Ignored paths are not a deletion allowlist.

## Testing & QA

- Host tests use standard-library `unittest`. Run the narrow affected module first, for example `python3 -B -m unittest discover -s tools/tests -p test_jz_palette.py`. Many tests require original assets, Pillow, SDK fixtures/`3it`, or the built `tools/psm2wav`; this is not a dependency-free suite.
- Native diagnostics: `python3 -B tools/tests/run_target_smoke.py --mode mechanics --output-dir /path/to/new-output`. Output must not exist. Omit `--mode` for all diagnostic slices; `--performance` is a separate gate. Regions are `ntsc`, `pal1`, and `pal2`, each needing separate output. The runner normally forces a production rebuild; `--skip-build` requires intentionally integrated current objects.
- `tools/tests/run_event_differential.py` compares finite event fingerprints against an explicitly supplied frozen native48 `pickup.c` baseline. It does not establish universal original-game equivalence.
- Cover changed behavior with deterministic contract/oracle checks, not source-text assertions. No numerical coverage gate is established. Host tests, controlled-position diagnostics, shipping input-only scenarios, and physical-console validation are distinct evidence.
- Record exact source/input/tool identities and limitations when retaining results. Compare original/native logical rasters without resizing. Measure rendered FPS with guest VBL counters, not emulator wall-clock throughput; never promote historical or partial passes to current release qualification.
