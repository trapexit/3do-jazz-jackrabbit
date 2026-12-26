# Jazz Jackrabbit for 3DO

Source-only repository for a native 3DO port of Jazz Jackrabbit. The
runtime targets the ARM60 under the 3DO Portfolio SDK and is written in
C89-oriented SDK C with selected assembly helpers.

This repository does **not** contain Jazz Jackrabbit, its original data
files, converted game assets, an ISO, a BIOS, or the 3DO SDK. It does not
grant rights to any of those materials. See [LICENSE](LICENSE) and
[NOTICE](NOTICE).

## Requirements

- GNU Make
- Python 3.11 or newer
- A compatible 3DO DevKit with `armcc`, `armasm`, `armlink`, `modbin`,
  `3it` and the Portfolio headers, libraries and tools
- On Linux, a working 32-bit x86 runtime for the SDK compiler
- Private asset conversion additionally needs Pillow. Music rendering needs a
  host C compiler, CMake, and the exact libxmp revision pinned by
  `tools/Makefile`; Git and network access are needed only when that checkout
  is absent. Private packaging uses the SDK `3dt` tool.

Building a playable disc additionally requires the retail game files; see
"Build a playable disc" below.

## Build the executable

From the repository root:

```sh
export TDO_DEVKIT_PATH=/absolute/path/to/3do-devkit
make launchme
```

`make` builds `takeme/LaunchMe`. `make sources` creates a source-only
archive and excludes original inputs, converted assets, SDK/BIOS
payloads, images and build outputs. `make iso` requires a complete,
current runtime stage and original inputs.

See [docs/PORTING-NOTES.md](docs/PORTING-NOTES.md) for the asset pipeline,
the 3DO display/audio constraints, and the current porting notes.

## Build a playable disc

A disc needs the files from your own Jazz Jackrabbit **CD**. Copy them into
`orig/Jazz/`, then:

```sh
export TDO_DEVKIT_PATH=/absolute/path/to/3do-devkit
make check-retail   # confirms you have the right files
make assets         # converts them into takeme/
make all            # builds iso/Jazz.iso
```

[docs/ASSETS.md](docs/ASSETS.md) lists the required tools, what each step does,
and how to resume after an error. The resulting ISO is for private use only.

## Status

Playable, but not finished. On real hardware most levels run at 30 frames per
second; the bonus stages run slightly slower. Known differences from the DOS game
are listed in [docs/evidence/visual-audit-20261225.md](docs/evidence/visual-audit-20261225.md).

## Fidelity scope

The maintained checks cover original asset decoding, source indices,
RGB555/palette behavior, gameplay state, rendering, input, storage, and audio
ownership against hash-bound DOS evidence. Music is rendered offline through
pinned libxmp at 44.1 kHz; it is not bit-exact playback from the original
MASI digital music driver.
Original PCM effects are preserved without resampling. Finite emulator and
controlled-position comparisons do not establish universal whole-game
equivalence, full input-only campaign completion, or physical-console
certification.

## Verification

Host tests. Most of them read `orig/Jazz/` and `takeme/Jazz/` or need the SDK, so
run `make assets` first:

```sh
python3 -B -m unittest discover -s tools/tests -p 'test_*.py'
```

Target diagnostics require the reviewed runtime stage, a supported
Opera setup and a regional BIOS. They are documented in
`tools/tests/run_target_smoke.py`. The maintained performance gate is:

```sh
python3 -B tools/tests/run_target_smoke.py --performance --region ntsc \
  --output-dir /path/to/new-output
```

For a renderer change, repeat `--world` to time only the selected reachable
levels with the same warmup, measured frame count and regional threshold.
This does not qualify the rest of the release roster:

```sh
python3 -B tools/tests/run_target_smoke.py --performance --region ntsc \
  --world 19 --world 71 --output-dir tmp/world-rate
```

Performance and compatibility results are scoped to the exact source,
stage, emulator options and region recorded in the output directory.
They are not physical-console certification.

For cold NVRAM recovery, run `python3 -B tools/tests/run_target_smoke.py
--mode storage` with a fresh `--output-dir`. It damages only its own private
emulator image and checks fallback and repair across three cold boots.

The [retail replay recipe](docs/PORTING-NOTES.md#retail-dos-oracle-replay)
compares Level 0 events with the original DOS executable. With NumPy, Pillow,
the pinned `tools/psm2wav`, and a local DOSBox Pure core, measure the opening
music against the staged `MENUSNG.MUS`:

```sh
python3 -B tools/tests/run_music_oracle.py --core /path/to/dosbox_pure_libretro.so \
  --output-dir tmp/music-oracle
```

The music receipt compares the retail digital mixer with decoded staged PCM,
not with the 3DO's analog output.

## Legal

The source code is licensed under the ISC license in `LICENSE`. Jazz
Jackrabbit, original game data, converted assets, the SDK and BIOS files
are third-party materials and are not distributed here. No permission to
redistribute them is granted by this repository.
