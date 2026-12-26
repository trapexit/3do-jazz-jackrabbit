# Jazz Jackrabbit 3DO port — working notes

To add the game files and build a disc, see [ASSETS.md](ASSETS.md).

Status log for the MS-DOS to 3DO port. See
`docs/evidence/format-notes.md` for the recovered DOS asset formats and
`tools/` for the host-side pipeline.

### Retail DOS oracle replay

The DOS replay verifies the 337 members of the supplied CD corpus against the
retail manifest. The 3DO replay uses the signed private image and only
controller input. Judge event landmarks, not matching frame numbers or
identical full rasters across platforms. The stock core and ISO must match the
identity of the run when reproducing these specific checkpoints.

Set `PURE` to the local DOSBox Pure `1.0-preview8` core (SHA-256
`37e7f282e3d99f3a7536fed1ede483dd3538ed90476c9cbe127f01bab3930955`).
Run from the project root. All captures and saves are private scratch:

```bash
set -eu
mkdir -p tmp
w=$(mktemp -d "$PWD/tmp/event-oracle.XXXXXXXX")
cp --reflink=auto iso/Jazz.iso "$w/Jazz.iso"
mkdir -p "$w/native/frames"
printf '%s\n' 1080 1150 1190 1205 1220 1230 1260 \
  1370 1400 1450 1510 1545 1560 1600 1715 \
  $(seq 2070 5 2230) 2380 2390 > "$w/dos-samples"
timeout 65s python3 -B tools/tests/run_retail_event_oracle.py \
  --core "$PURE" --output-dir "$w/dos" --frames 2390 --samples "$w/dos-samples" \
  --key 120+8=ESC --key 200+14=ENTER --key 280+14=ENTER --key 360+14=ENTER \
  --key 440+14=ENTER --key 520+14=ENTER --key 1100+70=LEFT --key 1200+28=ALT \
  --key 1360+20=P --key 1540+20=P --key 1720+95=RIGHT --key 1720+170=SPACE \
  --key 1910+220=RIGHT --key 1960+28=ALT

for f in 1500 1700 1900 2100 2300 2500 2700 3500 3700 3900 4100 4300 4500; do
  printf '%sF+8F=A\n' "$f"
done > "$w/native/inputs.txt"
printf '%s\n' 5400F+70F=LEFT 5500F+28F=A 5680F+20F=P 5860F+20F=P \
  6040F+95F=RIGHT 6040F+170F=C 6230F+220F=RIGHT 6280F+28F=A \
  >> "$w/native/inputs.txt"
shots=()
for f in 5395 5410 5430 5460 5490 $(seq 5505 5 5565) 5585 5670 \
  5690 5710 5740 5840 5865 5880 5900 6020 $(seq 6035 4 6559) 6590 6620; do
  shots+=(--screenshot-at "$f=$w/native/frames/$f.png")
done
../opera-libretro/opera-test-harness \
  --core "$PWD/../opera-libretro/opera_libretro_stock.so" \
  --bios "$PWD/../3do-roms/panafz1.bin" --title "$w/Jazz.iso" \
  --output-dir "$w/native/harness" --frames 6620 --wall-timeout 95 --no-audio \
  --option opera_region=ntsc --option 'opera_cpu_overclock=1.0x (12.50Mhz)' \
  --option opera_mem_capacity=21 --option opera_cd_speed=2x \
  --option opera_random_seed=0xdeadbeef --option opera_swi_hle=disabled \
  --input-file "$w/native/inputs.txt" "${shots[@]}"
```

Compare DOS at 320x199 and the Opera logical crop `(0,20,320,219)`, without
resizing. Use half-open crops:

- Left boundary (DOS 1150, NTSC 5430) and jump landing (1260, 5555):
  `(0,55,36,156)` and `R >= 120`, `R >= 3*G`, `R >= 3*B`.
- Pause (1370/1400/1450/1510, 5690/5710/5740/5840): require identical
  complete logical rasters within each arm. Compare masks across arms in
  `(105,13,216,48)` with `min(RGB) >= 144` and `max(RGB)-min(RGB) <= 20`.
  Resume samples (1545/1560/1600, 5865/5880/5900) must change again.
- The first gem wall (x=24, y=8..15 in `LEVEL0.000`): score crop
  `(19,171,83,181)` with `R > 110`, `G > 110`, `B < 50`. The zero and
  settled-240 masks hash to `963c5ac4094046b7d3c8e4162d6f294ec9b741e4bf88fbec3ee78a9fc4cf2c92`
  and `2134e4d37856d2235885cf05ebe1ab56f85d88945305cd0b4ab67fbec8d0b979`
  when each boolean is one byte, row-major. The settled checkpoint was
  DOS 2180 and NTSC 6455. The DOS transition frame can vary across boots.

The checked ISO SHA-256 was
`cdc68d5cd6052b16238f75c9db6ec2b071b17c848d4ddbec1d476e1aee5edb10`;
stock Opera was `594fc571ef7b070c707332ae7d66f01eaf408d4a08d6a08836f83e05143d0a9b`;
the FZ-1 BIOS was `41b5b8e7c44e55eaf5cfd4f2a58df42f4a1bbc776723368fb25bf118dd631b1b`.
The harness SHA-256 was
`d6efac152f4fc657c65d5b9d51af6762060a3a08aec24cb2c1d4e5508ddb47d0`.


### Resident frontend navigation

Standard single-bank Main, Difficulty and Episode pages prepare their
component colors once at the settled DAC factor. A highlight change only
relinks the existing CELs. Palette fades still rewrite the visible art
only; winter, split-bank and in-game pages keep their active-only cache.

The scoped stock NTSC, PAL1 and PAL2 replays each presented 180 frames
per menu. All nine candidate workloads met 30 FPS and the two-field
response limit. The NTSC Episode window fell from 1,294 to 244 fields,
while its cold `StateEnter` rose from 122 to 133 fields. The selected
Episode artwork matched the DOS source in 55,692 opaque RGB555 pixels
across the captured reveals. Animated plasma was not compared between
the two rates. This does not qualify WORLD, Bonus or cold menu latency.

### Cached camera columns

The ARMv3 column writer batches 32 rows only for a warm, fully covered
column that stays on one side of the physical ring seam and the signed
water boundary. It preserves the original inclusive water comparison and
HIGH4 XOR. Cold, partial, wrapped and mixed-water columns still use the
scalar path. A matched stock Level 19 sample saved 9.3% of camera time
and remained well below the 30 FPS release threshold.

### Retail level loading presentation

The shell presents one black loading image at interactive WORLD or Bonus entry,
before the blocking scene load. A Planet approach is part of that same load:
there is no second caption between its flash and GET READY. Attract playback,
resident menu returns and checkpoint respawns do not draw this image.

`tools/jz_loading.py` builds `Jazz/loading.bin` from FONTMN2.0FN's tall letters
and the PLANET Pascal names in flat level order. Retail `2:0df8` selects the
30-character WORLD caption or the map-modulo-three Bonus caption and second
line. Width is glyph width + 1 (space uses the font header); the original VGA
start and blit addresses put the glyph origins at logical y=87 or y=72/94.
The cold draw borrows the inactive atlas, without extending it or retaining
font state. No countdown, simulation step or display hold is added.

### Building from the source archive

From the unpacked `jazz3do/` directory, run:

```sh
export TDO_DEVKIT_PATH=/absolute/path/to/3do-devkit
make launchme
```

Use GNU Make, Python 3.11 or newer, and an installed 3DO SDK with its
compiler, assembler, headers, libraries, linker and `modbin`. On Linux the
SDK compiler needs a working 32-bit x86 runtime. No `.devkit-path`, game
data or BIOS is needed to build `takeme/LaunchMe`. The object and link
receipts are written under `build/`. To put the same SDK tools on your
interactive Bash `PATH` (for example, for native QA), `source activate-env`.

Bare `make` also builds the executable; running it again with only the
generated executable in `takeme/` does not request an ISO. With a private
runtime stage installed, `make` also builds and verifies a fresh private
disc. `make iso` requests that explicitly; an existing ISO is not reused
based on timestamps. Use `make launchme` for an incremental executable
build only. The archive supplies neither the original game inputs nor the
staged runtime assets required for the disc; a regional BIOS is a separate
input for emulator testing.

The source archive preserves root `LICENSE`, `COPYING`, and `NOTICE`
files, including `.md` and `.txt` versions, when supplied by the project.
Packaging does not establish redistribution rights for the code, original
game data, converted assets, SDK, or BIOS.

## Retail level entry and intermissions

- `NativePaletteBeginLevel` initializes the restore owner on level entry.
  A pause does not initialize it again. In stock NTSC Level 0, all 7,008
  preselected static HUD pixels match the retail RGB555 comparison before,
  during and after pause; this is not a full-frame match.
- A bridge's direct level entry starts with a black DAC, not the authored
  `BLOCKS` palette. The bridge fixture checks a black rest canvas, then the
  nonblocking step-31 canvas (`RGB6 * 248 >> 8`). A separate blocking
  restore retains the original full-palette rest and bent checks. The
  diagnostic uses the same painter for all three states.
- Required scene conversion and private-disc validation use both the
  original level exit names and the runtime's directly requested scenes.
  Episode endings alone omit `ENDLEVEL.0SC`, used by 17 level records.
  A playable image needs the programs, their page art, and referenced music.
- In `LEVEL0.020`, the guardian alternates ordinary shots with a bouncing
  actor (BULT9, template 119, movement 50). Its floor bounce, wall impact,
  final draw and independent camera impulses follow `FILE0001.EXE` 8:5bb1
  through 8:5cf9. A wall hit releases the slot, not its home grid cell.

## 2026-11-22 - Bonus ground row pairs

Default Bonus quality samples two indexed texels per four horizontal pixels.
The ARM60 renderer now packs two complete scanlines into LRFORM words; it does
not merge the rows' texture samples. On each native tick with a page-1 floor,
the history writer updates both nibble planes directly in the second protected
band, preserving its four gutter words per row. Other qualities use their
original writers. Simulation, presentation cadence and audio are unchanged.

In a focused stock-NTSC Bonus0 diagnostic, 180 presentations took 3,019 guest
fields instead of 5,523 (3.577 vs 1.955 FPS). Both windows executed 1,440
simulation steps and 1,376 native history ticks. This still misses 30 FPS.
The candidate matched 6,156 host full-buffer comparisons and all 165
state-matched native raster/history checkpoints across the three qualities.

A one-entry index cache per scanline now skips repeated grid and texture
reads in both quality-1 writers. It keys the exact two relative texel
bytes after wrapping, not approximate world positions or displayed RGB.
The 30-frame matched stock NTSC Bonus 0 sample fell from 404 to 345
fields (4.455 to 5.217 FPS). The endpoints matched both retained index
planes and the complete displayed RGB555 frame; 30 FPS is still unmet.

On stock engine geometry, the visible quality-1 floor now writes one
RGB555 sample per two pixels into a borrowed atlas slice. A synchronous
CEL expands it before actor overlays; other geometry keeps the direct
LRFORM writer. A matched stock NTSC Bonus 0 replay took 215 rather
than 225 fields for 30 presentations, with the same final state,
retained index planes and displayed raster. This is controlled
throughput, not a release-rate pass.

The Bonus horizon is a 512-pixel panorama, not 320 pixels repeated. In
`FILE0001.EXE` 3:0329, each of 20 rows has an 832-byte stride: the loader
copies the first 320 bytes to x=512 for wraparound. It uploads two
four-plane banks with source offsets 0 and 2. At 3:3924 the heading's
low bit selects the bank; the next seven bits select the VGA byte
address. Thus the visible window starts at `(2 * heading) & 511`.
The 3DO CEL stores the 512 source pixels and wraps the draw at the edge.

## 2026-11-22 - Bonus masked history and rate intervals

- A masked sprite entirely outside the four retained VGA bands no longer
  scans its mask in the release build. The span includes row gaps and
  wraps at 65,536 words. Overlapping and ambiguous cases keep the
  original writer, and debug builds keep its coverage assertion.
  At stock NTSC, the 180-present Bonus 0 window went from 3,020 to
  2,423 fields. All 165 fixed-step RGB555 and LOW4/HIGH4 fingerprints
  matched across the three qualities; the rate still misses 30 FPS.
- Masked sprites with admitted source rows now seek directly to each
  intersecting row's compact plane entries and merge covered nibble lanes
  with one word lookup. Unadmitted masks retain the existing writer.
  In a Bonus catch-up batch, only the last complete page-1 floor survives;
  later sprite writes retain their covered lanes, and flush completes
  before leaving the batch or routing to another scene. The row index
  and pending floor borrow disjoint parts of the existing atlas.
  A stock NTSC Bonus 0 replay with fixed simulation work took 225
  fields versus 345 with only the texel cache. Both physical index planes
  and the complete displayed endpoint matched. This is scoped throughput,
  not an unretimed release result; it still exceeds the 60-field limit.
- The release rate verifier checks each Bonus visit and reconciles the
  sums against the game's aggregate. Stock NTSC Bonus 20 and 29 each
  naturally timed out after 94 presents and reached 180 on a second
  visit: 1,445 + 1,313 fields. The unchanged target is 360 fields.

## 2026-11-22 - high scores and diagnostic qualification

- High scores submit glyphs in bounded CEL batches instead of a submission
  per line. Ten complete 320×200 LRFORM images, including score-name
  entry, matched the old path byte for byte. The maintained 180-frame
  view used 314 NTSC fields and 261 fields on each PAL profile, within
  the respective 360- and 300-field limits.
- Stock diagnostics select a regional BIOS and verify the display mode
  reported by Portfolio, not just Opera's region option. The native
  audio fixture explicitly uses the game's transition header rather
  than the SDK's same-named header.
  The repaired stock NTSC fixture reached its terminal at the existing
  18,000-field horizon, including DAC, even/odd PCM and worker checks.
- The environment diagnostic defaults to 26,000 guest fields.
  The byte-identical signed NTSC diagnostic that ran out of time at
  18,000 fields passed all three authored level cases at the new horizon.

## 2026-11-22 - ARM60 plasma and camera rows

- Menu plasma writes four aligned words per iteration with the same
  independent byte sums, source windows and phase clock. The stock leaf
  matched the old expression for 10,240 words. Episode navigation took
  241 NTSC fields (200 on PAL1 and PAL2) for 180 frames, with no
  interval over two fields in these focused runs.
- The admitted camera ROW writer uses aligned pair stores for fully
  covered cells. Partial coverage, columns and crossing the inclusive
  ring seam retain the scalar path. In the stock Level 19 30/30
  comparison camera time was 1,363,920 → 1,136,512 guest µs, with
  identical WORLD rasters, palettes and record pages at all 60
  endpoints. This does not replace the 30/180 release-rate result.

## 2026-11-22 - bounded restores and HUD scanout

- Disjoint record rows use bulk LOW4/HIGH4 copies. Aliases, overlap,
  wraparound and history-only writes keep the ordered scalar path.
- The owned presenter can reuse unchanged HUD spans in a retired screen
  slot. It checks both indexed planes and the colors they used. The
  mixed WORLD/HUD row is always projected. Foreign draws invalidate reuse;
  a full or unavailable cache falls back to projection.
- Matched stock NTSC Level 19 checks (30 warm-up and 30 rated frames)
  reduced restore time by 39.95% and HUD projection time by 40.72% in
  their respective comparisons. These are stage timings, not FPS gains.
- Combined 30-warm-up, 180-rated result: **6.822 FPS**, or 1,583 NTSC
  fields for Level 19. The release ceiling is 360 fields.

## 2026-11-22 - presentation diagnostic link repair

- The generated ending CRC table now compiles into `ending_crc.o` instead
  of overwriting `title_fixture.o`. The stock NTSC diagnostic linked both
  objects and reached its presentation PASS in the 90,000-field run.
  All ten ending timelines completed. The 1,865 animated frame CRCs
  matched reconstruction from the original DOS ending scripts.
  See `iso/presentation-link-proof-20261122-rEGTjHum/receipt.json`.

The music diagnostic now includes the project `src/audio.h` explicitly.
With the target SDK include order, bare `audio.h` selected the Portfolio
header, so the ARM compiler never saw the transition-stage declarations.
The repaired audio diagnostic reached its terminal in 18,000 fields.
Although the invocation requested PAL2, the US FZ-1 BIOS reported NTSC.
Do not count that run as PAL playback evidence.

## Bonus rendering-rate samples across natural exits

`BONUSMAP.020` starts with 15 seconds and a target of 35 gems. A real
standalone visit can return to the menu before 180 Bonus frames have been
presented. The rate fixture lets that visit finish. After a confirmed native
finish it records the completed segment, exits the map, and re-enters the
same authored map with the same controls and a fresh 30-frame warmup.
It sums only on-map presentations and their VBL intervals: exactly 180
frames per map, excluding loading, warmups and the transition to the menu.
The 30 FPS requirement and verifier are unchanged.

## 2026-11-22 - required music initialization at boot

- The shell now returns the music initialization error before loading save
  data or entering the title. DSP load failures identify the instrument;
  releasing a cross-channel gain knob no longer hides the first SDK error.
- Two stock NTSC boots used the same production executable. Without
  `fixeddualmono.dsp`, Portfolio reported `ML_ERR_BAD_FILE_NAME` and the
  shell exited. With the DSP present, the title started and stereo output
  matched a 2,048-frame sample of the staged menu track (correlation above
  0.999999 on both channels). See `iso/music-boot-genuine-20261122-1/receipt.json`.

## 2026-11-22 - prepared proportional world glyphs

- The live level prepares the 37 immutable GDB3 text glyphs into optional
  atlas space after the terrain and sprite caches. Record publication and
  layer order are unchanged; unsupported stamps use the existing painter.
- Final-source stock NTSC Level 19 startup comparison: 439→333 guest
  fields for the same 30 rated frames, with equal world pixels, dirty
  records and palettes. Differences were confined to the live countdown.
  This is not a result for the 30/180 release-rate workload.
- The maintained Level 19 workload then ran on the shipping presentation
  path: 30 warm-up frames followed by 180 rated frames took 1,668 NTSC
  fields (6.474 FPS), down from 1,839 fields. The limit is 360 fields.
  The guest reported a failure; no other release workload ran in this check.
- The host release verifier rejects samples that queue more than one screen
  per elapsed field after the first queue. A one-field-short initial window
  is valid; 180 frames in 178 fields is not, even with consistent FPS math.
- A measured rate miss now reports the workload, fields, frequency and
  applicable limit even when the run has not reached the roster terminal.
  A pass still requires the complete roster; a terminal failure is
  distinguished from an incomplete capture and its count is checked
  against the measured threshold failures.

## 2026-11-16 - approved ordinary frame-coupled scheduling

- User-selected `original_frame_coupled` replaces ordinary LEVEL elapsed catch-up:
  one input poll admits one PRE/WORLD48/shared16/END/full indexed paint, followed
  by one conversion and physical presentation. Slow hardware slows gameplay;
  PAL50 is not resampled toward DOS gameplay's approximately60-Hz video mode.
- Retail5:6bda..8e93 increments e18a once at8cf3, calls painter5988 at8d62,
  and performs VGA retrace/display selection8da7..8dc6 before its backedge.
  This is frame ownership evidence, not an independently decoded59.713-Hz
  hardware-clock value. PIT1:3df7 remains asynchronous.
- Remove duplicated ordinary player/actor/water/HUD fractions, including
  post-WORLD cleanup's obsolete elapsed gate. Keep real TimerIO, PIT1193180,
  IRQ70/countdown, audio240 and Bonus's generic elapsed16ms/max8 clocks intact.
- The existing slow-motion cheat intentionally freezes alternate presentations.
  Existing shell pending bits remain; player input is still held-state plus
  admitted-frame transitions, not an IRQ/tap queue. A tap entirely within the
  freeze may be lost. Pause finishes its entry image before freezing.
  `EventBeginFrame` clears only the
  per-pump admission result; no actor/history/tick/delta is reset. Scene entry,
  modal return and resume cannot consume stale catch-up as extra WORLD frames.
- Permanent diagnostics distinguish completed pause entry1, held pause0 and
  resumed admission1; frozen consumers exercise the real pause path instead of
  fractional holes. A finite NTSC prefix now completes the pause/frozen-history
  and WORLD-modal countdown components plus generation, unchanged/stalled
  single-frame/full-paint/present and slow-motion0→1→0 assertions.
- This observation belongs to frozen N12
  `iso/private-qualification-indexed-20261115-U9icgmVs/native-frame-cadence-probe-normal-source-20261116-1`:
  normal AIF248772 bytes, SHA256
  `cf9d9fe7ffa07b568b163aedebf9cf54f96cf97791938729140533366d0d6951`,
  not the private byte-lane candidate. Actual18k-field capture
  `iso/private-qualification-indexed-20261115-U9icgmVs/frame-coupled-v8-camera-probe-mechanics-ntsc-boot1-20261116-1/run/run.log`
  reaches muzzle PASS at line51 only after the complete mechanics timing block.
  Nonreturning failure assertions make this a completed-prefix witness, not
  an inference from silence. Deadline cases inject finite test timestamps with
  TimerIO still serviced; they do not measure70-Hz hardware timing.
- The capture is `CAPTURED_SOURCE_BOUND_EMULATION_NOT_SUITE_QUALIFIED` and
  ends during level24's first checkpoint death. That capture does not establish
  restoration or full mechanics. The Bonus exit boundary is compiled out of
  mechanics; PAL, later weapons/abilities/hostiles, hardware,30FPS and global pixel correctness
  are not established. Historical elapsed-policy measurements do not qualify
  this cutover.
- A separate same-image90k-field NTSC observation at
  `iso/private-qualification-indexed-20261115-U9icgmVs/frame-coupled-v8-camera-probe-mechanics-ntsc-boot1-90000-20261116-1/run/run.log`
  reaches weapons/abilities PASS at131, then the hostile damage assertion fails
  at142. Preserve that failure; it does not become complete mechanics evidence.
  Static Source/asset tracing identifies an off-camera shot culled before player
  contact. The two hostile fixtures now settle the genuine camera and verify
  actual BULT sprite/SHGT/current player-frame, cull, terrain and protection
  preconditions. The physics-only shared setup and shipping owners stay unchanged;
  damage/query-order assertions are retained. Failed camera coordinates are
  Source-derived, not captured measurements; fresh native verification is pending.

## 2026-11-16 - combined renderer Source integration, native pending

- Root now merges the exact private N8 typed-word scanout and real HDB3 panel
  contracts into the approved frame-coupled Source, without restoring elapsed
  fractions or changing PAL50, pause, slow-motion, Bonus, TimerIO or audio policy.
  The cadence-owned regressions and6B22 quota/8CFE camera fixture fixes remain.
- Typed presentation admits an automatic256-u32 palette only after history and
  owner checks; generic live-u16/alias/failure-prefix behavior remains available
  through the same four-argument presenter entry. No compatibility alias is added.
- HDB3 contains119 unchanged genuine GDB3 glyphs and one QPN3 PANEL42. Original
  ID42 is not a dummy C6 member. Seed copies336 pixels and live restore320,
  retaining sourcepitch320 spill, trailing words, special cells and terminal row.
  One49152-byte HUD owner remains; HIX2 is unchanged and not a production owner.
- Private prototype evidence is37 focused Python checks/all120 Original IDs/
  all34 palettes, an actual25-object SDK build(248944 bytes,
  SHA256 `8a450e8abd8daef4ae1cc1019402ca97cd9a750d5e3548313c74bf4768966e1b`)
  and independent real-C release/debug312 SBK2 plus312 PANEL42 scenarios,
  malformed Font admission and17 presenter failed prefixes. These are not
  combined Root runtime observations. A2 changes only two HUD files; Root's
  staging, assets, executables and images remain untouched.
- Typed N8's separate old-cadence NTSC window retained all12 states, bounds and
  actual pixels. Two scanouts improved186352/193952us to136432/140848us with
  one512/496us palette widening. This is finite conversion evidence, not FPS.
- Parent must seal a fresh combined N10 normal build, validate A2, re-admit the
  linked stack/residency/headroom and run coherent native PANEL, mechanics,
  regional, full-rate and shipping gates. N9 old-renderer cadence Source remains
  a sealed reference. No new cache or full-UI decoded overlay is implemented.

## 2026-11-16 - measured exact-raster continuation

- Public release remains unqualified. New exact-raster source changes do not
  inherit the approved-music build's native passes.
- Live RGB555 PLUTs use one 256-entry array with stable 32-entry views. A
  full-index read from group zero now stays within its declared C object.
  No palette bytes, quantization, or hardware PLUT offsets change.
- Same-instrumentation native profiles completed six cold-camera paints before
  and after the exact optimizations, with all12 player/camera/tick/life/owner
  checkpoints identical and no death/restore. CPU conversion improved from
  1134480/1142704us to186608/191072us for the two scanouts, about6x. Camera
  replay and restore/PANEL/HUD remain expensive. Observer I/O/logging and cold
  catch-up preclude steady-state FPS or hardware claims.
- Actual stock-O2 ARM listings retain three nested validation calls per output
  pixel. Patch conversion now batches four LOW/HIGH lanes behind disjointness
  guards, retaining the original scalar feedback/alias path and failure prefix.
  All14282 frozen/current host cases pass in both release and debug profiles,
  including complete state, CCBs, padding, live palette and partial failures.
- The coded6 pixel accessor now specializes its constant six-bit read. All
  1640424 frozen/current cases pass in both host profiles, including exhaustive
  byte pairs, all alignments, u32 offset wrap and protected one-/two-byte tails.
  Neither optimization allocates memory or changes output precision or clocks.
- The sealed exact-raster source passes the complete synthetic native fixture,
  including the new alias/padding/failed-prefix checks, and all six signed
  64512-word scanout cases in NTSC. Its full39-bank authored/regional proof is
  separate; the earlier source stopped at222 of312 cases before its horizon.
- The complete stock normal SDK build produces25 objects and a242192-byte AIF
  (`027ea4c3ef47ba951e110619354188c46dca5746ed4f3d22b305938bbcb91963`).
  All16 diagnostic modes also compile. Stack8192 is requested, not a measured
  peak; newer source changes do not inherit these frozen-source observations.
- All diagnostic slices compile after migrating private checkpoints to the
  real player/shared-RNG owners. The mechanics run then exposed two fixture
  resets that erased accepted camera deltas without replaying/reseeding VGA
  history. Those resets are removed, not the production invariant or assertions.
- Completion audio now passes strict independent NTSC/PAL1/PAL2 checks: six
  stereo starts/restarts,35 SFX voices, seven gain/fade/reset/user-mute windows,
  and15 complete loops each of8190/8189-frame stereo PCM. The earlier one-LSB
  discrepancy was a missing oracle stage: exact SDK head.dsp multiplies the
  pre-master mix by default Amplitude32767 before raw DAC output; tapoutput
  probes the mix before that multiply. SDK DCOD/DKNB/DRLC, source-bound core
  arithmetic and public master readbacks independently establish the Q15 floor.
  Pre-master probe expectations stay unchanged; host WAV includes that third
  stage. No gain fitting, tolerance, product audio or user-setting change.
- Grouped ordinary literal history painting additionally passes18754 complete
  frozen/current cases in both host profiles: full history/state/descriptors,
  immutable source, masks, aliases, cache feedback and malformed prefixes.
  Its stock SDK build produces243088 bytes, SHA256
  `8801dad78287ce3492740488452a63a84bf821760fdbb6273b4b453310662fe1`.
  Four admitted lanes share one physical merge; generic fallback retains all
  unsupported materials, repeats, source aliases and mutable cache-owner reads.
- The earlier exact-raster native corpus now completes all312 authored cases
  in NTSC, separately from its full synthetic and signed components. This pass
  belongs to027ea4c3, not to later grouped-literal source.
- Further native execution exposed a nonconverging checkpoint-admission test
  controller: it commanded a camera target, then demanded equality after the
  real follower moved the camera again. A finite commanded cursor now retains
  both actual event-update passes, real follower/scanner and player state.
  Actual target-slot admission remains mandatory; setup is not an oracle for
  authentic camera trajectories or every crossed physical edge.
- The Events lifetime failure came from a fixture that lethally shot the same
  modifier7 child whose natural lifetime it then tested. Original signed-HP
  contact branches independently prove next-contact retirement. Separate lethal
  and fresh natural cases retain both contracts. Guardian painter selection no
  longer mutates the physical actor record, and inactive actors release their
  shared slots immediately while retaining that tick's captured draw.
- Full-word LOW/HIGH merges now omit irrelevant destination reads while retaining
  ordered stores and the post-LOW HIGH-pointer reload. All30390 actual frozen/current
  cases pass in each host profile, including11636 direct fill/merge/alias cases.
- The grouped-literal build completes the unchanged180-warm/30-sample dense19
  gate, but fails at0.277 FPS:30 frames in6494 NTSC fields. Two deaths during
  warmup are recorded, not hidden by changing placement or disabling hazards.
- Permanent image admission now rejects stale assets before staging/packing and
  requires actual precompile/postcompile and prelink/postmodbin receipts. All33
  focused regressions and three existing menu checks pass. The verified canonical
  cohort passes original/current-producer admission for all79 levels/10 episodes
  and1011 required members. The isolated N4 production pipeline now verifies all25
  actual compile commands/receipts and1144 raw signed-image members. A captured
  parallel-Make warning interleaved one command echo; the preserved failed
  observation was recovered from the complete command and matching actual receipt,
  without recompilation or rewriting its failed evidence. Future normal builds
  group Make output by target. This is not Root promotion or native qualification.
- Lazy literal terrain-basis selection now passes38172 actual N4/current cases
  in each release/debug host profile, including full state, ordered alias writes,
  statuses and malformed prefixes. It allocates nothing; performance is not yet
  measured. The corrected stock normal build has25 objects/actual receipts and
  a243648-byte AIF, SHA256
  `903a9c8d52a1fb320172b1178c66e99b9eb0bf8ddf48f4810dc38fd21d2b6be4`.
- N4 native Events passed8256 raw animation frames,64 source tail bytes and33024
  rectangle queries before a bad emergence expectation. Original moving pieces
  can be culled below the camera in their emission tick; the revised fixture
  observes all six actual constructor records and their movement/culling instead
  of assuming six surviving effects. A separate actual raw-zero constructor
  occupancy bug is fixed: raw zero leaves its physical slot free for reuse.
- N4 mechanics reached restoration. Original saved coordinates are restored at
  frame start, before real motion and actors; frame-end equality was an invalid
  fixture contract. Private passive wrappers now observe exact restore and first
  PRE motion without suppressing either. Projectile destruction also requires the
  real subsequent contact traversal before asserting checkpoint collection.
- Strict N4 Bonus/environment components pass NTSC/PAL1/PAL2; presentation passes
  NTSC. The N4 NTSC authored raster reached all312 cases and both terminal markers,
  but its capture timed out at346029 of360000 requested fields under host
  oversubscription. That timeout remains unqualified, not relabeled a pass.
- Strict N4 ownership checks now pass all109 constructors in NTSC/PAL1/PAL2:
  all79 normal and30 Bonus entries, two real draws, VBL retirement, existing
  release/live-menu transitions, separate public SYS/TASK DRAM/VRAM snapshots and
  complete nonzero stereo WAV. Both real invalid-bitmap controls pass in every
  region: normal id0 fails native-frame presentation; Bonus id79 fails its first
  sky DrawCels. Neither returns to postdraw or prints a positive tour pass.
  These are finite owner/fatal-path proofs, not peak stack/contiguous headroom,
  real-hardware or current edited-source release qualification.
- A suspected shell/player short-tap handoff mismatch does not establish an
  Original bug. Static NE relocations and instruction bytes now connect the
  keyboard handler's make/break writes to the same held-key table read by jump,
  cycle and fire; the gameport sampler also reads instantaneous hardware state.
  A complete tap between gameplay samples need not survive in DOS. No synthetic
  held pulse, stronger edge guarantee, input worker or clock change was added.
  This does not qualify paused input, SDK queue overflow or physical hardware.
- The corrected N5 signed-camera diagnostic completes all six cases on NTSC and
  both PAL profiles, including complete64512-word scanouts and2048-byte spill.
  This belongs to normal cohort903a9c8d; subsequent optimizations require new proof.
- General admitted ordinary packet rows now bypass repeated physical-page merging
  for complete literal/repeat words, while retaining scalar fragments, parser
  order and alias/cache/history/background/terrain fallbacks. All55281 N5/current
  host cases pass in release and debug, including38172 unchanged prior cases and
  complete RGB555 output/status/failure-prefix comparison. The first new fixture
  accidentally combined an active cache with NULL HIGH, which no public lifecycle
  can construct; its failed run is retained. Independent reachable fallback
  cases and actual cache-binding rejection replace that invalid conjunction.
- The new stock SDK normal AIF is244180 bytes, SHA256
  `3675c92b9d4adbac0dd3ea8a301a287e5e03f85aa858b6df62d13f3aa2157dff`;
  all25 actual object receipts pass. Native performance remains below release qualification.
- The same split native profile records six PANEL copies at144976..148816us,
  versus163552..168080us before direct packet words. All12 pre/post native state
  checkpoints match, with two pumps/seven actual paints and no death. Dynamic HUD
  and camera remain expensive; CPU conversion is186800/192624us. This measured
  local improvement does not resolve the gameplay rate gate.
- N5 authored raster captures complete all312 cases on NTSC/PAL1/PAL2. N5 gameplay
  proceeds past the corrected child emergence and checkpoint/TNT restore cases,
  then exposes separate bad fixture assumptions: shield fragments can be culled
  in their birth tick, and LEVEL0.002's authored AirBoard-off marker has only
  sprite255 and no ordinary contact rectangle. Exact constructor observations
  replace the former live count; the latter remains inert while genuine terminal
  death/removal and post-restore gravity are exercised. No invented marker box
  or production special-case was added; full new gameplay qualification remains.
- Qualification now proceeds one temporary disc at a time under the user's storage
  policy: analyze all selected runs before verified archival/retirement of its
  generated image/staging. Originals and reviewed staging are never cleanup targets.
- Actual verified retirement removes eight completed historical disc images and
  two independent stages, not failed/current media or hardlinked payload stages.
  The450963412-byte Zstandard archive has SHA256
  `6b903f4a1194b27c35f522a87ea56df4c8047758497049a251ddf05461bd19f7`.
  Its external deletion proof records2374 regular paths/144 directories,
  ten absent roots/6034409946 apparent bytes, and identical25197 protected entries.
  The archive's1445 hardlink records deduplicate equal payloads without changing
  source inodes. Old raw-image readers need explicit verified restoration.
  The actual XFS fixture additionally rejects protected hardlinked symlink/FIFO
  removal and verifies long/Unicode directory members before real retirement.
- Fresh N6 events reach the completed shield and final46 phase observations in
  all three regions. The next fixture incorrectly tries to reactivate the grid
  event already removed by a lethal modifier7 hit. Original9:1a08..1a58 tombstones
  that cell; admission5:46b7 rejects its zero event ID. The fixture now checks
  that rejection and begins finite shared48 quota in a fresh authored lifetime.
  Production is unchanged; full events still require a new successful capture.
- Admitted three-page packet words now bypass repeated generic merge dispatch,
  while preserving per-quad signed normalization, LOW/HIGH page order and inclusive
  BB08. Only existing disjoint packet callers qualify; public fills, history,
  aliases, live cache feedback and partial fragments retain their old paths.
  Actual78816 cases pass in each host release/debug profile, including23535 new
  cases. Separate public literal/repeat coverage reaches all six stores.
  The first proof guard falsely compared JSON lists with in-memory tuples;
  its failed evidence is retained and a corrected whole-source guard passes.
- The corresponding stock SDK AIF is244672 bytes, SHA256
  `9ee39d99b7f0d3d6eb97831535b9f6e2ea1a2c97fc4308829006851593522d65`.
  All25 object receipts pass; resident lower bound416412, unchanged ZI179172 and
  requested stack8192. The retained ARM helper emits bounded unrolled byte stores
  without the generic per-page loop. Native timing and release gates remain open.
- The fresh N7 native profile preserves all12 pre/post checkpoints and every
  decoded320×240 final pixel. Its six cold camera calls are279360..442896us,
  versus285376..445312us previously; CPU conversion remains186352/193952us.
  The same two pumps/seven paints complete without death. This is a bounded
  local comparison, not the unresolved gameplay-rate gate.
- N7 mechanics passes the full weapon/ability fixture, including genuine death
  flight removal and post-restore gravity. Its later stationary hostile test
  relocates the player without following the camera; real camera culling retires
  the shot, not a63-tick age limit. The fixture now follows through normal steps
  and checks actual camera/contact/terrain survival before testing64 native ticks.
  Moving-piece raw0 free semantics and hostile sprite50 occupancy remain distinct.
- An isolated typed-word scanout candidate passes78816 unchanged legacy and4404
  wide-output cases in each release/debug host build, with actual public-path
  coverage of its typed stores. Stock SDK codegen uses real palette word loads
  and paired aligned stores. It is not promoted or native-admitted: the1KiB
  automatic palette snapshot still requires complete bounded stack evidence.

## 2026-11-13/15 - release qualification cutover

- The current native actor/projectile/player/material cutover builds with the
  stock SDK: all native translation units compile and link with0 errors.
  The actual AIF requests8192 stack bytes; peak stack, contiguous memory and
  runtime behavior remain unqualified. Earlier native results below belong to
  their named frozen sources, not these edits. Complete NTSC/PAL gates remain.
- Original animation128 occupies the final64 bytes of an8256-byte allocation.
  Only offsets2/6/7/9/26/45 are source-defined; the other58 bytes were
  uninitialized and persist across checkpoint restoration. Native initializes
  the complete record once to zero, then preserves all six original writes.
  This is an explicit deterministic memory-safety bugfix, not recovered DOS
  heap contents; source-defined cross-record reads must not be clamped or skipped.
- The user accepted source-timed MUS3 postmix attenuation for music transitions.
  Fade-only integer rounding is not original per-note attenuation. This does
  not permit changes to full-gain PCM, stereo, stream state, user settings or
  graphical materials.
- The user approved one original-data music repair: unrouted `LEVEL3.020`
  names absent `lev0.psm`; the DOS loader stops the old track and aborts with
  PSM error11. Its native metadata now derives BOSS from canonical
  `LEVEL0.020`, retaining raw-name/repair provenance in `levels.json`.
  All79 levels remain; the other78 bindings, all35 PCM assets and required
  missing-track errors are unchanged. Three focused regressions and fresh
  all79 music-dependency closure pass.
- The user selected deterministic canonical TILE art rather than original
  cross-scene workspace inheritance and stale RAW/OPT storage artifacts.
  Full loads reset to canonical original per-level art; current-level block
  aliases and soft retry/teleport gameplay state remain. Unrouted variants
  inherit their world's normal entry canonical state, then overlay their own
  BLOCKS prefix. This intentional bugfix does not change sprite/VGA BB08
  alias behavior, screen history, water, masks, palette/TNT or physics.
  Dynamic consumer coverage passes19 host checks across72 indexed banks and
  all79 routes. Runtime remains unqualified; missing required artwork fails
  instead of silently becoming a blank tile.
- Fresh genuine asset production and independent source readback pass across
  all72 indexed banks,79 route metadata members and34 palettes. The private
  stage contains1166 members,1142 runtime candidates and no native executable;
  its generated catalog matches the checked-in source byte-for-byte.
  This proves asset source parity, not SDK bootstrap signing, native memory
  admission, gameplay, audio or rendering qualification.
- Permanent private-image packaging now replaces only its copied BOOT with
  the pinned raw SDK2.5 source and verifies actual on-disc ROMTags, signature
  and every member by bounded direct ISO reads. It no longer unpacks another
  complete asset tree. Failed attempts retain their workspace and diagnostics.
  All22 focused tests and a real1144-member signed-image readback pass.
- Full-index host raster proofs pass39 banks ×8 scenarios plus six signed
  cameras, comparing independent Original rows/masks/RGB6 with the actual
  current C89 kernels and complete physical history/simulated scanout.
  This does not qualify SDK parsing, CEL hardware transport or gameplay rate.
- The corresponding current SDK signed-camera diagnostic passes all six cases
  in each NTSC/PAL1/PAL2 capture with authentic ROMs, stock guest options and
  a separately source-built emulator. Every64512-word physical bitmap and
  2048-byte spill is checked; this remains a finite presentation proof.
- Current dense19 did not finish its180-warm/30-sample measurement in20000
  NTSC fields. The allocation tour completed entries0..43 and reached44's
  first draw in60000 fields, not all109. Neither attempt is a performance or
  global stock-memory pass; bounded native phase attribution is in progress.
- The full-index Bonus history extension passes six focused host regressions.
  It preserves HIGH4 in the first three retained bands alongside existing LOW4,
  including masked source bytes, ground, sky, fonts and HUD; FC10 remains
  LOW4-only. BNH1 already contains full source indices, so no payload expansion
  is needed. Current native transitions and all30 stock Bonus owners remain
  unqualified.
- Earlier HDB2 HUD/font conversion passed12 host checks across120 members and
  all34 source palettes. Per-glyph PAUSE/GET READY/TIME UP match their retained
  original composite rasters; queued geometry, water and paused lifecycle still
  require native verification.
- Detail maps exactly to original High2/Medium1/Low0. Native Low selects the
  historical80386 Low-detail profile, suppressing the whole foreground and
  environment dispatchers, not separately admitted fades. This is a declared
  reference profile, not ARM CPU detection; default High is unchanged.
- Fixed-episode record/attract correction (native routing/editor/save/reboot passed):
  original FILE0001.EXE SHA256 `928d2623282f7ddecb61946600dcdcc9e128beecb734233e8d38940992298078`
  indexes ten records by episode, in1..6/A/B/C/X order, never by global rank.
  Qualification and replacement now affect only that episode. Winning runs play
  their ending before the record table/editor; game over never plays a victory
  ending. The earned score/name editor occupies its actual episode row.
- Settings semantic version3 retains the160-byte encoding and all campaign-slot
  formats. Valid version2 user settings, bindings, detail and colors survive.
  Old globally sorted score rows have no recoverable episode identity: only those
  records become native defaults in RAM, with an explicit log. Load never writes
  or deletes the old file; a later normal settings/score save replaces it with
  version3. This cannot reconstruct lost legacy episode identities.
- Three actual Source6 NTSC shipping boots from copied real version2 NVRAM pass:
  opening/viewing Keys leaves both the160-byte record and32768-byte host NVRAM
  unchanged; ordinary Setup exit persists version3 without changing any of the13
  settings bytes; reboot retains JumpC/FireA with no repeated legacy migration.
  The old score rows already contained defaults, so this does not qualify
  post-run score ordering or discriminating legacy-row replacement.
- Original main idle700 presentations remains the existing approximate10-second
  adaptation. Attract counter1..4 runs demos, showing read-only scores first on
  2/4;5 replays startup and resets the cycle. User menu actions retain the counter;
  only a completed/interrupted demo or startup return advances it. A fresh button
  interrupts a score hold but still continues that slot's demo. Tables never
  insert an unearned zero score or persist NVRAM.
- Score holds use the authoritative shared1193180/17045 PIT quotient/remainder:
  first IRQ, then every69 IRQs, preserving global phase through menus and pause.
  Native waits10/30 continue at equality and complete only after strict elapsed
  units exceed the duration, not after a fitted count of video frames. Existing
  gameplay simulation, water/event clocks and frame catch-up limits are unchanged.
- Actual input-only key-setup captures exposed a white title over the baked
  yellow Setup headline. Only the key/pad dialog title interiors now become
  opaque native panel color before the existing font is drawn. Outer borders,
  rows, bindings and capture controls are unchanged; regenerate those four CELs
  with the existing `python3 tools/jz_menus.py --controls-only` producer.
- The shared PIT/countdown C89 bodies pass60417 host observations, including all69
  IRQ phases, strict10/30-unit boundaries, long stalls and timestamp wrap.
  The deterministic dialog regression passes and the four coupled CELs have
  been regenerated. Actual Source6 NTSC shipping captures confirm clean titles,
  default/remapped gameplay controls and remapping retained across a second boot.
  Its complete input-only attract cycle shows demos1/3, scores then demos2/4
  (natural expiry and RIGHT interruption), startup5 and reset to demo1 without
  scores. Prepared captures at2040/5640/8880/10440 were early; preserved continuous
  captures establish the actual states at2100/5700/9300/10500 instead.
  The actual pure episode-record functions pass250 host cases for strict local
  qualification, row/settings isolation and bounded names. Native post-run
  presentation, NVRAM migration and complete regional gates remain pending.
- Actual Source6 NTSC campaign recording reaches quota30 at frame3160/cursor774,
  still consumes sentinel775 during finish, resets finish to2, and exits at61
  with result1. Map gems75->45 and unchanged lives/score prove the demo remains
  reward-isolated. This is a component pass only: the subsequent campaign
  diagnostic fails level0 event-owner allocation. Normal shipping independently
  passes physical demo->new-game->level0/219events->pause, so no production leak
  is inferred. Diagnostic residency/owner admission and later score flow remain open.
- The passive-event candidate now matches all730 native baseline checkpoints
  under the same signed-C5 renderer in two complete24000-field runs: state,
  player, pixels, passive-edge queries, water finish and63-call native cadence.
  It remains private until an unmodified current-source rate/owner experiment;
  no FPS improvement or universal equivalence is claimed from that comparison.
- The exact combined signed-C6/cache source passes complete host3808+32,
  6017 and1848 corpora without narrowed storage, CCB, scratch or status checks.
  Its actual normal-entry image nevertheless fails the14248-byte DRAM planet
  owner load after a demo. Dense19 execution and production integration remain
  blocked by that real owner gate. Separate compiler-area/name experiments
  do not demonstrate a memory fix; production flags remain unchanged.
- Source7 replaces `GameLoadFile`'s simultaneous stdio stream and final owner
  with one checked direct BlockFile read into tracked final storage. Raw file
  size remains the validator bound; allocation capacity rounds to device blocks.
  Submission, wait, completed error/count and request/file cleanup are checked
  before publishing the owner. All seven releases now use SDK `UnloadFile`;
  the HUD owner remains intentionally retained. Full stock compilation passes
  at resident520900/16 image pages and stack8192. Six actual NTSC shipping
  input scenarios pass, including remap reboot and scene readers, and the private
  cached normal entry now reaches level0/219events and PAUSE. Its canonical
  dense19 run still fails30FPS at11.180 (180frames/966fields). The campaign
  diagnostic instead fails its first rounded2048-byte demo owner allocation;
  task/system allocator attribution is pending. No global memory-fit claim.
- The old distant-pickup mixed-pool assertion216 predated three restored original
  type27 bridges at(91,15),(101,15),(218,17). That incidental aggregate parameter
  and assertion are removed, not repinned to219. Both distant-coordinate,
  30-point reward, exactly-once/recollection and release checks remain unchanged.
- All eight actual Source7 NTSC driver attempts are retained: Raster, Bonus,
  environment, presentation and audio complete their contracts; mechanics fails
  level0 EAN1 ownership, events fails level50 EAN1 ownership, and campaign fails
  its first demo owner. Heavy modes ran90000 fields, others18000, stock8192 stack.
  The old fatal diagnostic exceeded the SDK formatter's three-payload limit;
  its trailing capacity/actual/error numbers are not evidence. The phase marker
  remains meaningful, and current source splits that diagnostic into safe calls.
- Source8 removes proved unused reservations: fullscreen DRAM155648->148352
  preserves the complete140288-byte native painter and8064-byte history tail;
  JLV VRAM65536->49024 covers all79 raw files (maximum49019). Runtime and producer
  modal admission now reserve10240 CD-read bytes, not merely8328 raw-art bytes.
  Full1465-member signed/raw authority, all39 pairs,22 focused tests and all eight
  stock driver compilations pass. Actual NTSC normal/default and Events complete;
  campaign still fails its6144-byte level0 EAN1 owner after the complete recorded
  Bonus route. Smaller reservations do not establish global runtime fit.
- The direct-reader component passes two NTSC and three complete invocations on
  each authentic PAL BIOS profile, each with960 load/release pairs: fifteen
  authored/real files, DRAM and VRAM, exact raw lengths/bytes/CRCs, and64 same-bank
  memory phases with system/task free/largest fields kept separate.
  Alternating-bank warmup was an invalid oracle for a single-bank measurement;
  its failure remains retained. The stock shell relaunches a normally returning
  diagnostic, so complete invocations are validated separately from the trailing
  unfinished relaunch. No additional27000-field run was needed or performed.
- Source8 private run-skipping passes both unchanged24000-field/730-line native
  comparisons and actual normal219events/PAUSE. Its canonical180+30/liveMUS3 rate
  remains11.650FPS (180frames/927NTSCfields), below the unchanged30FPS gate.
  The profile's803652 `pool_candidates` is a nominal population charge added
  once per update, not an observed count of eligibility scans.
- The private sprite-provenance cache passes host6017+1848,3808+32 and77081 cases
  over all39 banks, including2560 RGB-zero transitions. Current RGB15 zero checks
  precede cached writes; ineligible sprites retain the scalar path. Native
  equivalence, full signed-camera ownership and rate qualification remain pending.
- The newly reached weapon assertion used the beginning of the last open4px
  cell, but the first native blaster step's three truncated substeps travel just
  under4px. Its fixture now starts at that cell's last open pixel, preserving the
  same real wall, two-update deadline and termination/bounce assertions, with
  explicit native0-alive/native1 checks. Production projectile code is unchanged;
  the complete corrected Mechanics run is still pending.
- Two real production-main post-run boots complete victory ending->episodeX BA
  editor/table, gameover->episodeA CA editor/table without an ending, and a
  nonqualifying episodeB read-only table. Every160-byte stage and actual guest
  reboot match the independent encoder; other rows/settings and whole NVRAM
  remain unchanged. The old negative fixture mixed raw/display score units.
  Exact totals500700/600000/50000 follow times-ten scoring and the first exit's
  700-point time reward, not an observed-value repin.
- Diagnostic labels occupy7408 campaign/15772 Mechanics RO bytes. Compact
  file/line failures preserve all original assertion conditions and source labels,
  reducing actual resident images by6108/13232 bytes. This is a driver-footprint
  prototype, not evidence of a production leak or allocator cure; full native
  campaign/Mechanics remain required.
- Actual stock compiler flags retain `-DNDEBUG=1` and `-zpno_check_stack`;
  custom smoke assertions remain active. APCS `swst` is not evidence that generated
  software stack checks are enabled, and8192/4096 requested stacks are not
  measured peak-use proofs.
- The compact-only stock NTSC controls now actually reach normal level0/219
  and dense19/579, removing the earlier EAN6144 allocation failure from this
  diagnostic cohort only. Campaign's complete18000-field capture ends after
  palette0/9/12 markers; its final surface shows palette21 entry and recent
  forward progress, not a completed producer or proof of no late stall. No
  second boot was authorized. A fresh final-Root longer observation still must
  complete every unchanged producer; no total physical-field bound is proved.
- Compact Mechanics passes all weapons/abilities, including the repaired native
  solid-mask wall test, then fails hostile_smoke.inc502's exact one-damage-chunk
  assertion. The actual original hostile collision calls4:39c5 through the
  relocation at9:2068; it must not be guessed from friendly4:3b1d geometry.
- The sprite-provenance pilot's two real native EQ runs now match all730
  checkpoints exactly.383 warm lookups reach cached composition with no reported
  bypasses; these counters alone do not prove a specific shadow-word store.
  Both signed-camera siblings now pass all six full64512-word physical-bitmap
  comparisons at17pages/8192 stack. This is finite frozen-Source8 port-to-port
  proof, not original-game parity; the canonical dense rate remains pending.
- Original NE/data inspection now proves an additional placed-mover gap:
  original5:4682 admission and8:3d2b/4869 dispatch run movement33/34/36 only through
  live48-slot records on the retrace-paced gameplay loop. The old port's generic
  pass advances unadmitted actors. The actual LEVEL1.007 flower at42,63 changes
  state offscreen, while original admission starts at columns-4..12. Its native
  movement34 is ballistic/rearming, not the old fixed +/-2 triangle. Full
  generic-actor restoration is pending; no runtime saving is inferred.
- Native range retirement follows Original8:63bf–6c5c. Environment byte 1
  values ≥3 exempt modifier-8 actors from range retirement, whether living or
  dying. Level 48 uses mode 3. Other actors use the previous pass's active
  count, a quarter-unit horizontal camera, and wrapped 16-bit comparisons
  with inclusive window endpoints. Shooting actors can retire after their
  current frame is captured. Target compilation passed; NTSC/PAL gameplay
  verification is still pending.
- Formerly discarded `DrawCels` errors now print their actual negative result
  and use the existing panic that neither draws recursively nor releases live
  owners. Actual invalid-bitmap negative fixtures and the source-derived complete
  catalog tour remain required:79 normal JLV2 entries and30 independent BND2
  Bonus maps, not an invented59-level campaign traversal. The original campaign
  driver's qualifying route is0,2,4,5,6,7,44 plus its other producer/census checks.
- Signed presentation X now accepts-32768..65535 while preserving the legacy
  positive domain and signed16 Y. Effect word addressing removes floor-mod4
  before division, avoiding C89 truncation for negative edge shake. Host3808
  full-storage cases plus32 no-write rejections pass. Six actual LevelDraw cases
  at clamped base0/shake-1,-3,-4 pass on cold level19 and real movement42 level11;
  all64512 words of the ownership-proved two-bitmap span match the positive
  translation oracle. SDK layout remains200 bytes/camera offset164. This is a
  port-domain extension, not original DOS negative-camera parity.
- Diagnostic unpack/repack can lose bootstrap ROMTag2.5 and emit0.0. The PAL
  ROM2.0 bootstrap then wins and passes a legacy DiscLabel instead of the
  BootData consumed by Sherry24, selecting ROM22 folios and rejecting V24 probes.
  The production Root5 image already had correct2.5 metadata. Re-authoring only
  the diagnostic bootstrap from the authenticated SDK input restores disk24.225
  folios on both PAL profiles. The runner now admits exactly one post-sign2.5
  bootstrap; its actual guard accepts the corrected image and rejects the old one.
- The full native primitive oracle completes in90000 NTSC fields. Its later
  event-owner allocation failure is retained, not counted as an Events pass.
  Eight diagnostic modes now separate that heavy raster oracle from real event
  owners; Mechanics also stops compiling unrelated Bonus/Campaign helper bodies.


- Scene controls are now SCN3/CTL4:52-byte records retain raw palette0 before
  B1 and animation overrides. Original selector2 uses the source circle reveal
  and74 VGA retraces; Help, Order and Quit use the common player. Its8200-byte
  workspace borrows the screen front, never the protected history tail.
  Startup is rebuilt by the same producer as the other frontends; the prior
  integrated boot failed because `startup0.anm` was missing. All14 control
  programs migrated without re-encoding ending payloads;13 host checks pass.
  The same current image passes90000-field native scene fixtures on NTSC/PAL1/
  PAL2:10 ending scripts,12 animated pages and1865 frames, Help/Order/Quit,
  nonblack clear colors and all five independent circle-mask hashes. Two fixture
  wait checkpoints changed27/53 to26/52; the original emits three radii before
  its first wait. No expected hash or runtime geometry changed.
- Bonus entry quality1 selects the original non-2 branch, not an invented
  machine/CPU identity. Bonus `L` adapts original F1 and cycles temporary
  quality0/1/2 once per press, independently of the2D detail option. Entry resets
  that quality. Source theta masks floor samples to511 but does not mask the
  actor's relocated-table lookup; scaled sprites skip0, not128. Pause resume
  re-aligns the independent PIT phase without charging paused seconds.
  Native controls,192 complete physical-history floor cases,256 held frames,
  painter/HUD ordering and actual Main pause-resume pass in90000 NTSC fields.
  A separate lean environment image passes all98304 transforms and6144 real
  members across worlds4/6/9 on NTSC/PAL1/PAL2. Coverage was split after the
  combined diagnostic exhausted an event-owner allocation, not by increasing
  stock RAM/stack or reducing resident populations.
- The SDK Bonus quality-1 floor uses a 512×512 index window in its
  exclusive atlas. It copies only changed tiles and resolves the live DAC
  at each sample. Invalid tiles fall back to the original sampler; retained
  history and other quality modes are unchanged. The scoped NTSC Bonus 0
  test took 123 instead of 130 fields per 30 renders (limit 60).
- MUS3 uses two packet-driven mono FIFOs. Positive project-owned DSP FunctionID
  is required by the original loader; short final packets share safe DMA owners
  without inserted PCM. The worker services at most one four-owner refill sweep
  before observing control messages. The same AIF with authenticated2.5 bootstrap
  passes six starts, real late-link recovery and the full18000-field audio
  component on NTSC/PAL1/PAL2. Captured even/odd streams match canonical PCM
  through16 EOF loops each with actual44100-Hz/184-frame duration/master32767,
  without fitted gain, channel swaps or resampling. All35 repacks preserve
  canonical PCM. This is not original MASI PCM, whole-root regional qualification,
  or physical-hardware proof.
- Shipping and diagnostic stack requests remain8192. Neither private asset
  images nor source bundles grant redistribution rights. Complete current-root
  regional, input-only and rate gates are still required.
- `tools/release.py image --stage PATH --output PATH.iso` and
  `check-runtime --stage PATH` select a separate canonical runtime tree.
  Without `--stage`, both use `takeme`. For an alternate stage, use
  `make FILESYSTEM=/path/to/stage ISONAME=/path/to/Jazz.iso iso` with a
  separate ISO path. Make builds into, validates and packages the same
  input tree, and the normal original-asset and executable checks still apply.
- An incremental `make launchme` now refreshes the full object cohort when
  any input sealed in every compile receipt changes. Previously an ordinary
  single-source edit left unrelated object receipts stale and blocked linking.
- Bonus palette admission rejects bit 15 before initializing CEL or
  software floor colors. The source format is RGB555; this bit is a
  hardware control bit, not color. A truncated or overlong palette also
  remains fatal instead of reaching the painter.
- The Bonus history diagnostic borrows scratch after the entire live
  scene reservation, including the quality-1 RGB555 CEL and its source.
  L transitions use the real renderer without overwriting the independent
  history oracle or using the modal reserve.
- Ordinary, unpaused gameplay can present completed indexed history directly
  into the shell's authenticated back bitmap. It writes LRFORM row pairs and
  keeps all world/HUD source indices and the existing palette. Other surfaces
  continue to use the synchronous CEL path. A focused stock NTSC Opera test
  matched the entire visible bitmap and preserved allocation padding; physical
  console parity still requires verification.
  The aligned ARMv3 leaf uses contiguous write bursts while preserving
  the LRFORM word order and the shell's original buffer ownership.
  A WORLD block whose 16 pixels all share a high index nibble can look
  up eight exact LRFORM words in a 17,408-byte atlas table. Only changed
  palette groups are rebuilt. Frames with few same-group samples stay
  on ordinary projection. Even on the fast path, each block checks
  both physical rows. Fringes, the WORLD/HUD seam, and all HUD
  rendering keep the original conversion.
- Normal-level terrain banks now contain immutable PTB1 paired LOW4/HIGH4
  quartets. Runtime borrows tiles directly without a row directory or FIFO.
  Consecutive downward camera steps within one tile row and one ring
  interval share a terrain plan. Ring-wrap steps and unadmitted spans
  keep the single-row path; water and backdrop indices still follow
  each physical row. Upward and horizontal replay are unchanged.
  In a private working copy of the project and staging tree, run
  `python3 -B tools/jz_convert.py --routing` to regenerate the terrain,
  routing and `loading.bin` captions. Older stages may also need
  `python3 -B tools/jz_bonus.py` and `python3 -B tools/jz_menus.py`.
  Check the complete stage with `tools/release.py check-runtime --stage PATH`
  before packaging. Do not mix legacy TBK2 banks or MCP1 menus into this build.
- Level decodes the opaque HUD panel's live 80 words per row once into
  10,240 bytes of free atlas tail after the HUD overlays. Each paint
  restores both planes without touching the four seeded spill words
  in each row. If the tail cannot fit the cache while
  keeping the full modal reserve, painting uses the original QPN3 copy.
- For an admitted camera row or column, preflight every source cell before
  writing. Merge its background or hazard fill into uncovered tile lanes
  rather than writing each three-page replica twice. Water keeps the
  original row `>`/OR and column `>=`/XOR rules. If any cell fails admission,
  the complete strip uses the original ordered path, including its failure
  prefix. The painter writes all three replicas and leaves the inclusive
  `BB08` word on the scalar path where required.
- Dirty sprite rows that are wholly in bounds and disjoint copy both
  indexed planes with an ARMv3 word-copy leaf. Same-parity odd edges use
  byte accesses. Ring-seam crossings, aliases, and failed-row prefixes
  retain the ordered path.
- Foreground and orb painting use the same borrowed terrain tiles. Opaque
  holes restore key 127; the keyed copy, destination AND8F, source high-bit
  gate and orb destination `>=127` rule remain distinct. A matched stock
  NTSC Level 19 replay took 242 instead of 298 fields for 30 frames.
  Physical history and RGB555 matched outside the separately clocked
  countdown HUD. This is not a 30 FPS or regional gate pass.
- Level lends up to 24 KiB of remaining atlas space to complete prepared
  SBK2 sprite planes and coverage. Uncached, oversized and feedback-backed
  sprites keep the existing ordered decoding paths. The modal reserve is
  never part of the cache.
- Prepared, physically aligned sprites and WORLD glyphs with no material
  override merge cached color and coverage directly into the two indexed
  planes. Empty quads skip; partial quads preserve unmasked lanes. The
  stock NTSC Level 19 comparison fell from 202 to 190 fields per 30
  renders, still above the 60-field limit.
- The mixed WORLD/HUD scanout row pair reads indexed history once per
  quad and projects four columns at a time. Only nonzero WORLD phases
  read the extra source quad at the right edge; HUD remains phase zero.
- An admitted WORLD sprite or glyph wholly above or below the viewport
  now leaves the indexed planes untouched without walking its admitted
  packets. The painter still publishes the original record first.
  Partial clips, feedback-backed sources, and generic validation paths
  retain their existing painter and failure ordering.
- Controlled native diagnostics and the event differential accept the same
  `--stage PATH` asset input, compile the normal objects separately, and
  supply their own diagnostic executable and the pinned SDK 2.5 bootstrap
  to a fresh private staging copy.
- The rate reader independently checks measured guest fields, regional Hz,
  the 30 FPS floor, the complete gameplay and UI roster, contiguous planet
  windows, and the two-field navigation limit. A terminal PASS line alone
  cannot qualify missing or inconsistent samples.
- Public qualification requires an independent input-only pause/resume
  pair for the same signed normal image in NTSC, PAL1 and PAL2. Use
  separate held and resumed boots. Verify stable WORLD, paint tick,
  countdown and both physical index planes while held; after the second
  Start, verify WORLD and paint advance and the displayed game changes.
  A controlled-position diagnostic, harness exit status or screenshot
  alone does not close this gate.
- Both native diagnostic runners explicitly request the stock HLE, CLUT
  and resolution options and reject missing, changed or duplicate option
  evidence before accepting any result.
- The mode-specific smoke reader requires its complete terminal footer and
  one unambiguous boot score. An incomplete horizon or another mode's
  success marker cannot qualify the run.
- Mechanics defaults to 300,000 guest fields and a 3,000-second host
  watchdog. Preserve both completion checks: a host timeout is incomplete
  even if the guest emitted every terminal line, and a clean host exit
  without the guest terminals is incomplete. Use `--frames` for scoped replays.
- The exact raster grid defaults to 240,000 fields and a 3,300-second
  watchdog. Its SDK bytewise history comparisons alone exceed 106,000
  modeled stock NTSC fields. The old 90,000-field cutoff could not
  reach the terminal, and the 2,400-second host cap cut both PAL captures
  short after their guest terminals.
- HUD codec admission and all-120-member identity checks run in the
  raster diagnostic, which borrows the atlas before gameplay claims it.
  Keeping those checks in the larger mechanics executable exhausted
  stock memory at the Level 0 event-animation allocation. A scoped
  NTSC boot now reaches gameplay, and the moved HUD checks still pass.
- Both diagnostic packers now check the actual image signature, SDK 2.5
  ROMTags and every packaged member against the private stage before
  booting. The receipt retains those identities for offline inspection.
- Both runners authenticate the normal executable and every object
  receipt before compiling diagnostic substitutions, including with
  `--skip-build`. Diagnostic linking starts from the authenticated
  command, and `inputs.json` pins the retained normal build receipt.
- The airborne conveyor diagnostic now samples both feet one pixel
  below the belt tile while its event probe remains on the same real
  belt. The old position moved into the solid mask, not into air.
  The focused stock grid-force diagnostic passed.
- The ordinary-pose probe checks the active native half explicitly.
  The inactive half intentionally retains the previous pose. The
  same authored mask points pass the shallow, deep, supported and
  blocked-head checks without changing movement code.
- The mode-2222 probe distinguishes retained velocity −2 from the
  retail inclusive ascent's three-pixel displacement. The pendulum
  probe separately observes contact before carry can consume its
  rider latch. Both passed focused stock tests without runtime changes.
- The water-edge diagnostic uses an authored `LEVEL0.038` pool; the
  old water line put the deep starting pose below the last map row.
  The original held, tap, restart and death assertions passed there.
- The ordinary exit and secret switch used by the ordering tests
  both have one authored hit point. Arm each with a real projectile
  wound, then exercise contact separately. The stock fixtures passed
  the authored secret route and both independent death-order cases.
- The bridge oracle seeds, presents and restores both native index
  planes. An RGB-only clear left terrain visible through transparent
  bridge spans. The new stock check matched both rest and bent
  canvases and ordered piece records for all five art families.
- Retain one normalized 16-bit AINF height in the support patrol's
  side and foot samples. Stock ARMCC 4.91 previously lost that height
  in the foot probe. The unchanged movement-2 mask regression passed.
- Form the BULT aiming error as a signed 16-bit quotient explicitly.
  Stock ARMCC 4.91 previously discarded the sign before division.
  The unchanged real BULT10 firing, damage and consumption check passed.
- The level-49 shell fixture now checks a real point wound on landing and
  another during cracking before waiting for emergence. Original
  `8:1bde..1c38` changes the modifier on the next pass; `9:171c..1859`
  admits positive health and decrements it after overlap in either pose.
  The old invulnerability assertion was a diagnostic error. No runtime
  damage or animation rule changed.
- A lethal projectile or TNT hit on a modifier-7 child now clears the
  home event immediately, preserving the tile and event flag. The
  subsequent contact pass still releases the slot. The old ordering
  failed the stock level-49 comparison; both damage sources passed
  after the fix.
- Level 49 now launches Shell48's type-4 companion from AINF row 0
  with the retail Y +20 bias and raw direction 1. A matched stock
  comparison rejected the old origin. The current child was observed
  at raw home (688,208), and projectile and TNT each cleared its
  corrected home cell before the contact pass released it.
- Level 50's original BULT4 dispatches template 12, movement 47, rather
  than a projectile slot. The corrected stock diagnostic observed that
  companion, its own authored reward, and the parent's score-once finish.
- The normal HUD overlay decodes 39 immutable opaque glyphs into an
  11,272-byte atlas-tail slice without reducing the modal reserve. It
  writes the original panel indices in place each frame. The packet
  path remains available when the word view is not admitted. A focused
  native comparison matched both history planes in 104 cases.
- On the authenticated LRFORM route the stock big-endian ARMv3 leaf
  converts aligned two-quad blocks with exact live palette lookups and
  stores directly to VRAM. C still handles phase fragments and the
  WORLD/HUD seam; declines retain the legacy CEL path. The native
  differential covered 56 complete surfaces and 10 untouched declines.
- The canonical SBK2 WORLD queue can merge covered four-pixel words
  after clipping. The original crop path still owns BB08 feedback,
  unsupported views, and noncanonical members. The stock differential
  matched 3,359 accepted plain/masked crops and 337 clean declines.

## 2026-10-29 - Bonus native motion and protected physical history

- Bonus simulation now owns the original segment03 tile16.16 trajectory,
  theta512, zoom400..600, altitude, collision substeps, event lifetime and pose.
  It advances on the processed59.713-Hz logical clock, not render calls.
  The visible floor now shares the native Q15/zoom and wrapped texture-window
  helpers with physical history. Source-derived pixel and ordering fixtures
  still require integrated native qualification; no global DOS parity is claimed.
- `python3 tools/jz_bonus.py --native-history-only` writes only
  `Bonus/history.bnh` and its source-hash manifest. BNH1 retains the original
  BONUS.000 compact masks, all four unfiltered cache planes, planar font padding,
  exact segment11 Q15 sine and thirty map bindings. It does not re-encode CEL,
  palette, BTB or BND assets. Runtime borrows176KiB of the existing atlas for
  metadata and keeps the existing64KiB BTB owner; there is no history heap or
  duplicate decoded tile bank.
- Original map streams relocate65535 bytes to segment offset4040 with 16-bit
  wrap. Physical403f preserves the preceding contents of its actual map owner;
  no fabricated terminal zero is introduced by relocation.
- Entry clears and raw cache intersections update all four protected bands.
  Each logical native frame applies the source HUD, ground-quality and stable
  depth-ordered masked/scaled sprite writes to compact physical history.
  Native pages are0/4440 with84-byte plane pitch; page1 protected ground is
  rows171..182 and columns0..79. Scaled raw sprites skip index0; fonts use key254.
  Pause, quit confirmation and repeated draws never tick history.
- Primary authority is FILE0001.EXE SHA256
  `928d2623282f7ddecb61946600dcdcc9e128beecb734233e8d38940992298078`,
  segment03:03a4..0a6e,0f8c..13a3,13a4..1a0c,1a0d/1e47/26ec,
  3a2b..44c8 and44f7..5427; scaler segment04:0002/03d0.
  Focused source-byte and physical-plane fixtures are supplied for the owning
  verification runner; no build, test or native run was performed for this edit.

## 2026-10-28 - native generators, event children and indexed reflection

- Modifier7 generators are admitted independently of collectible contact and
  health. Their byte counters, animation-selected firing and finite allowance
  advance on the shared native event clock; only successful admissions spend
  allowance. Movement57 fires before its underwater/window update, so that update
  primes the next native tick. Native-zero updates do not advance either state.
- The authored burst-order smoke fixture supplies the active incoming half.
  Camera normalization can flip that bit a second time later in the update,
  so the fixture checks the firing counter and child admission, not the
  outgoing camera half. A focused stock NTSC check passed on level 70/type39
  and level 71/types16 and39: no bubble on the priming pass, exactly one on
  the next pass. No production logic changed.
- Raw bullet type4 names an event template, not a projectile animation. It
  dispatches before projectile allocation into the shared 48-slot native registry.
  Static event claims and dynamic generic, enemy and guardian owners share those
  slots, including holes and same-pass ordering. Actual child2 uses the enemy
  movement4 owner; child18 uses movement58; final46's child12 uses the complete
  movement47 guardian phases. Shell48 retains its explicit child path without a
  second generic emission. Dynamic children do not repeat placed difficulty or
  Turbo health admission.
- The movement58 bubble fixture starts in an open column with a legal
  camera, supplies inherited flash before construction, and checks each
  decrement. It initializes the selected index planes to black for each
  sprite oracle and samples the DOS sine table on the incoming tick and
  post-rise Y. The stock NTSC check passed both authored `.038` scenes
  through all four sprite canvases and all 32 subquarter positions.
- The 79-map source census finds seven raw4 producer bindings with 28 placed
  cells (19/19/28/28 difficulty-qualified Easy/Normal/Hard/Turbo), including the
  already explicit Shell48 path. All shipped allowances are zero/unlimited;
  focused fixtures vary that field to exercise finite successful-spawn quotas.
  EVN1 byte13 now preserves allowance, and EVM2 byte6 preserves native reflection;
  their existing record sizes and reserved bytes are unchanged. GDN3 also carries
  the actual unplaced final46 child12 definition.
- Movement42 uses the native `0xfa` painter, not sprite143..146. Its live Y minus
  two, camera-quarter phase, top/right clipping, 16-bit physical address wrap and
  eight-byte by sixteen-row distortion follow the original indexed painter.
  Sampling preserves the source low nibble and selects native colors32..47;
  RGB555 inversion or nearest-color lookup cannot reproduce this operation.
  Native deferred actors are painted in their shared-slot order, including
  zero-health reflected decorations and temporary constant-index hit roles.
- NIB1 sidecars retain source VALUE nibbles for actual packed tile/sprite banks;
  HIX1 retains original PANEL/FONTS pixels and authenticated HUD glyph-cache
  writes. Existing CEL, PAL3 and animation streams are unchanged. Source coverage
  still comes from the original packed packets, including SKIP and early EOL.
  Every actual bank pair fits the existing atlas. Three scenes place HIX1 in the
  existing sprite-bank tail instead, leaving the atlas modal owner disjoint.
- The virtual four-plane history and bounded render scratch borrow 140288 bytes
  of the existing fullscreen bucket, with no new heap reservation. History
  survives in-place level changes; pause/options overlays use the atlas DRAM
  tail instead of overwriting it. Unbound fullscreen borrowers park8064 bytes of
  protected physical words in the existing screen tail. Explicit original mode
  transitions decide clearing: title/story/main-menu mode1 boundaries clear on
  native mode2 re-entry; resident modals, Planet handoff and Bonus do not imply a
  blanket clear. Admission fails on overlap. Cold scenes retain the protected
  native bands; actual effect scenes retain the complete indexed history.
  Draws change render history, never simulation.
  That replacement proof includes the native plane0 all-plane write: loader-made
  secondary-plane255 only retains the equal plane0 value, and source127 is
  replaced with the sky row or matte31. The absence of raw255 alone would not
  establish it. Effect0 ignores the original cell matte bit, as the DOS loader
  clears that bit before painting.
- Evidence scope is finite: the consumer starts with an explicit zero virtual
  graphics-mode state and replays authenticated paints, PANEL/cache writes and
  page history. Arbitrary physical startup VRAM and every scene-transition
  graphics-mode history are not globally proved. The port's temporary RGB-only
  surface-water bands have no invented palette provenance;
  the native water bit7 operations leave the tracked low nibble unchanged, and
  those temporary surface bands are offscreen in the actual effect worlds.
  This is not a global original-game or arbitrary-history pixel-parity claim.
- The native raw sprite formats are now distinguished directly: fifth word
  `0xffff` takes an explicit RAM-only branch, not the ordinary masked VRAM branch.
  RAM plane padding is inserted in memory, not consumed from the file; its
  painter skips source254 and keeps255 opaque. A raw-header/admission census
  covers all39 banks without classification mismatches. Applying the actual
  MAIN admission filter gives maximum masked-cache end `0xf1ed`, below the
  distortion's wrapped source domain starting `0xfc10`. The earlier supposed
  SPEC normalization discrepancy is withdrawn; it was a missed native branch,
  not an unresolved source format.
- Native-event qualification has a standalone `target_event_smoke.c` driver
  selected by `JAZZ_SMOKE_EVENTS`. It retains the complete two-include oracle,
  generator/child and real-world painter coverage without linking the legacy
  mechanics/bonus test bodies into the same diagnostic. Enemy and guardian
  checkpoint TUs include their production implementation and the event fixture;
  bullets and bonus retain ordinary production objects. The shipping8KiB stack
  and stock memory owners are unchanged. Both independent reference images
  borrow the otherwise-unused atlas before the first level, not extra BSS.
- Primary executable SHA256:
  `928d2623282f7ddecb61946600dcdcc9e128beecb734233e8d38940992298078`.
  Anchors: spawn `9:01c2`; movement57 `8:61c5..628a`; movement42
  `8:59ca..5a22`; indexed painter `5:0811..09d2`; native deferred ordering
  `5:5c07..5c84`; movement47 `8:1bc2..1f2c`; terrain/HUD initialization
  `1:3a68`, `4:329d` and `7:3a2b`.
  Source/metadata and native fixtures are added for integration qualification;
  no verification result is implied by this entry.

## 2026-10-28 - dense terrain overdraw and palette decoder

- Derive one byte of immutable packed coverage per tile at atlas admission.
  A viewport entirely inside the map can omit sky/fill, underwater backdrop and
  orb drawing only when every covering tile has complete LITERAL/REPEAT coverage
  in all 32 rows. SKIP, early EOL, partial coverage and world edges retain the
  original backdrop. Foreground water, terrain, actors and painter order stay
  unchanged; no actor or simulation work is culled. The cache costs 256 bytes
  of DRAM, with no new allocation or VRAM expansion.
- Keep PAL3's usual one-byte delta decoding inside the patch loop; only the rare
  extended delta uses a helper. Copy the existing native big-endian palette
  bytes directly to packed RGB15 bytes, retaining bit 15 and odd VALUE offsets.
  Metadata format, palette clocks, phase cache and bank ownership are unchanged.
- Hoist the existing point-anchor rejection into the projectile target loop,
  avoiding far-candidate helper register saves. Build exact all-frame collision
  unions from the same cropped-artwork/SINF geometry used for final frame tests;
  reject impossible areas before phase division. No target order, hit priority,
  actor clocks or simulation population changes. The 128 immutable unions add
  one 16-byte rectangle per animation; their availability flag uses existing
  structure padding rather than a new allocation.
- Native campaign coverage compares point and blast queries against the
  pre-union geometry calculation across dense Turbo actors and moving phases,
  and checks the original first eligible damage target.
- Add a native full-bitmap differential against the original backdrop path:
  dense scene19, multiple palette phases, odd/partial-cell camera origins,
  real transparent terrain and a world-edge viewport. Packet checks explicitly
  distinguish opaque RGB15 black from SKIP and early EOL.
- Generic native-index stamping filters against each clipped CEL row's actual
  physical word span, not the whole viewport. It still validates packet lengths,
  counts and provenance consumption in original order, including invisible rows.
  Aligned groups replace one four-plane nibble word at a time; repeat and raw
  fill spans share bounded word writes. Leading/trailing pixels, transparent
  black and wrapping addresses retain their original coverage.
- The aligned coded6 literal path now reads four admitted values from three
  bytes, plus the fourth only for a bit-shifted start. It writes the same
  LOW4/HIGH4 quad without four packet accessor calls. Scalar clipped fragments,
  malformed packet checks, and ordered terrain/alias handling are unchanged.
- Grouping is disabled when packed RGB555 or NIB provenance aliases the shadow,
  preserving ordered read-after-write feedback. Failed packet validation leaves
  exactly the completed prefix visible. Permanent native boundaries cover odd
  NIB offsets, grouped transparent-black masks and a late provenance failure.
  These implementation changes require fresh native performance qualification;
  host source differentials are not GPU or gameplay-FPS evidence.
- Resident admission separately validates an entire immutable packet layout
  without painting, then binds the receipt to source extent, member, geometry
  and bank generation. Same-address bank reloads invalidate old receipts.
  RGB555 VALUE payloads may animate, but packet layout and NIB1 ownership remain
  immutable. Admitted stamps can reject untouched cold-history bounds and use
  caller-owned row VALUE counts to skip invisible packet walks. Generic mutable
  and aliased-source stamping retains strict failure-prefix behavior.
- Already-validated raw/fill operations also reject bounds that cannot touch
  retained history. Permanent native boundaries compare admitted and strict
  physical words across clipping, wrap, palette VALUE mutation and owner reload,
  and require malformed admission to leave history unchanged.
- Frozen pre-cut diagnostic cohorts under
  `/mnt/tmp/omp/jazz-dense-{profile,draw-profile}-20261028-1/` use sampled TimerIO
  brackets to select these costs. Their instrumented rates are not release
  qualification. Current production qualification must use the unchanged
  permanent regional workload gate.

## 2026-10-23 - individual menu entry assets

- Replace the preceding whole-screen MSB1 selection banks with MCP1 component
  bundles: one shared base, independent normal/highlight CELs for each entry,
  and separate difficulty/episode pictures. These are cropped native assets,
  not full-screen variants selected through a new directory.
- Main base artwork has holes for every label. Transparent highlight pixels
  still expose plasma. Preserve difficulty picture-after-label order, episode
  picture-before-label order, opaque episode black and the final bonus row.

| Page | Entry pairs | Pictures | Total CEL members | Bundle bytes |
| --- | ---: | ---: | ---: | ---: |
| Main | 6 | 0 | 13 | 61828 |
| Difficulty | 4 | 4 | 13 | 37528 |
| Episode | 11 | 11 | 34 | 219656 |

- Total artwork is 319012 bytes instead of 645560. Every current page fits in
  the existing atlas tail; no second bank or new bulk allocation is required.
  Existing owner reservations remain allocated. Admission positions each CEL
  once; highlight changes only relink a bounded borrowed list.
- Separate plasma/art submissions initially produced occasional two-field
  NTSC frames. Submit plasma followed by the component chain in one synchronous
  DrawCels call, then unlink plasma before any borrowed-owner disposal.
  The focused permanent gate now measures all three moving pages at
  60.000 FPS NTSC / 50.000 FPS PAL, worst interval one field, over 180 frames
  per page and region. No cadence, repeat, plasma math or audio code was changed.
- Independent host decoding compares alpha and RGB555 for all 21 selections.
  Native NTSC and PAL bitmap comparisons also pass all 21. Each regional
  target oracle checks 708 navigation frames, including re-entry after
  poisoned owner handoffs: zero menu reads/parses, unchanged payloads and
  plasma field storage, both-direction wraps and held repeat.
- Admission checks the generated packed16 hardware preamble, dimensions and
  bounded row/packet extents before parsing. The actual-function host oracle
  accepts all 60 staged members and checks 25 valid/malformed synthetic cases.
- `--components-only` rebuilds from DOS art/fonts; full and font/dialog paths
  use the same producer. Readback validation precedes removal of obsolete
  selection banks, full-screen variants and temporary component CEL files.
- The final shipping ISO completes 9300 fields of real controller input through
  the title, all main choices, held repeat, difficulty/episode navigation,
  Load and bonus entry. Captured final surfaces were visually inspected.
- Full production mechanics and both campaign boots pass after the final draw
  change, including owner transitions and the retained 95300 score.
- Evidence paths under `/mnt/tmp/omp/jazz-menu-components/` now name members
  of the byte-verified `jazz-menu-components-20261023.tar.gz` in `/mnt/tmp/omp/`.
  Its external JSON proof retains exact file/link inventory and unchanged
  protected source/asset pins after owned-root cleanup. Initial two-submission
  results and the cancelled pre-batching contract attempt are preserved, not
  upgraded to final passes. The older dense level19 failure below is not
  reclassified or claimed fixed by this menu cutover.
- The cancelled run's released temporary ISO/stage was also byte-verified,
  then removed. Its separate archive is
  `/tmp/jazz-menu-components-cancelled-stage-20261023.tar.gz`; the companion
  proof in `/mnt/tmp/omp/` binds it to the cancelled compile/link/pack receipts.

## 2026-10-23 - preload menu highlight artwork

- Main-menu highlight changes synchronously loaded and reparsed a complete
  fullscreen CEL, blocking controller polling and plasma presentation.
  Difficulty and episode choices had the same path. Preload every variant
  at page entry; highlighting now changes only a resident pointer.
- MSB1 banks preserve all 21 reviewed native CEL payloads byte-for-byte.
  Reuse the dormant atlas tail after plasma storage and, for the larger
  episode set, the existing fullscreen owner. No new bulk allocation,
  decompression, reduced detail, modified input-repeat timing or audio change.
  Expire every borrowed handle before level/planet/bonus owner reuse.
- The NTSC target oracle compares all 21 full RGB555 rasters and exercises
  both-direction wraps plus held repeat. All 534 navigation frames perform
  zero menu-asset reads and zero CEL parses; every measured interval is one
  video field with music active. First-frame phase catch-up includes the
  preceding admission/reference work and is not a steady-state sample.
- PAL also passes all 21 raster comparisons and 534 instrumented navigation
  frames with zero menu reads/parses; one difficulty interval spans two fields.
  Full mechanics and both campaign boots pass, including retained 95300 score,
  checkpoint persistence and menu/gameplay owner transitions.
- Add three moving-highlight workloads to the permanent rendering gate,
  retaining all 117 prior workloads. Each navigates every option repeatedly
  and rejects below-30-FPS averages or an individual frame over two fields.
- The focused permanent navigation gate passes all three moving pages at
  60 FPS NTSC / 50 FPS PAL, worst interval one field. The complete current-build
  rate sweeps capture all 120 workloads but are not global passes: dense
  level19 repeated firing is 19.354/19.480 FPS. A pre-menu implementation also
  misses that floor (19.424 FPS in the isolated NTSC comparison). No gameplay
  density, timing or threshold was reduced; the separate dense-scene cause
  remains unestablished. PAL process completion times out after all samples.
- Actual scripted controller input visually exercises all six main highlights,
  held repeat, difficulty/episode choices, Load and a bonus-stage handoff.
  Page admission, slot-metadata reads, settings persistence and confirmed game
  loads still have explicit I/O boundaries; this fix removes highlight-time I/O.
- Evidence: `/mnt/tmp/omp/jazz-menu-resident/`; `probe-ntsc-v3` contains the
  successful target marker despite the launcher's initially mismatched marker.
  Earlier probe packing failures were temporary-storage admission failures,
  not runtime menu failures; subsequent packing uses `/tmp`.
  Those paths are now members of the byte-verified
  `/mnt/tmp/omp/jazz-menu-resident-20261023.tar.gz` archive, under
  `jazz-menu-resident/`. The external JSON proof inventories the preserved
  receipts and confirms unchanged protected sources/assets after raw-root
  cleanup. Current harness CLI lacks `--no-present`; archived diagnostics
  include the temporary adapter used to omit that unsupported runner flag.

## 2026-10-13 - quality-preserving optimization series

Final NTSC and PAL gates pass all 117 workloads; mechanics and both campaign
restart runs pass.
The diagnostic paths below are now members of the byte-verified archive
`/mnt/tmp/omp/jazz-opt-series-20261013.tar.gz`, under `jazz-opt-series/`.
The released raw diagnostic root and throwaway scripts were removed only after
archive verification; the external JSON proof retains the full inventory.

- Generate the SFX arena bound from the sector-rounded shipping bundle:
  198656 bytes instead of 229376, recovering 30720 bytes of resident DRAM.
  The regenerated bundle is byte-identical. A stock-target three-scene,
  32-slot retrigger/overlap scenario produces identical captured stereo PCM
  before and after the allocation change. No voice, rate, mixer or timing cuts.
  Evidence: `/mnt/tmp/omp/jazz-opt-series/audio-before-v2` and `audio-arena`.
- Replace sky-loop modulo operations with exact increment-and-wrap indices.
  Host and ARM60 oracles pass 13817 camera/cache/buffer cases. For 8196
  changed-camera calls, stock-target time falls from 27670720 to 7188032
  microseconds; a second pass agrees. No pixel or persistent-memory changes.
  Evidence: `/mnt/tmp/omp/jazz-opt-series/sky/target-v2`.
- Binary-search immutable row-major destructible-block coordinates without
  a new owner or changing damage, target priority, score or sound. Exhaustive
  host lookup comparison passes 366172324 cases; ARM60 boundary/inactive/layout
  comparison passes 1432564 cases, including all four maximum-density layouts.
  Evidence: `/mnt/tmp/omp/jazz-opt-series/block-search/target`.
- Batch menu glyphs and bonus events through separate non-nesting 16-CCB
  stack pools (1088 bytes each), resolving borrowed CEL pointers before cloning.
  Hardware bitmap comparison passes 145 menu and 13 bonus cases, including
  repeated glyphs, overlap, clipping, selection, depth rejection and painter order.
  The dense bonus case drops from 173 to 15 submissions with identical pixels.
  Evidence: `/mnt/tmp/omp/jazz-opt-series/BatchCels-ntsc-v2`.
- Restore the missing production hostile-projectile pass after player movement,
  before friendly projectiles and the companion. It runs once per simulation
  update, not per native-motion substep; existing pause/death gates remain.
  The real level11/BULT4 regression fails before the call and passes afterward:
  travel, all 63 lifetime updates, natural expiry, one damage chunk and impact
  retirement. Keep this correctness change separate from performance claims.
  DOS evidence supports postmovement projectiles, not exact split-pool priority.
  Evidence: `/mnt/tmp/omp/jazz-opt-series/hostile-schedule/{before,after}`.
- JSFX v3 explicitly orders scene identities and validates adjacent records:
  108 comparisons instead of 5886 for 109 bindings. Existing records already
  have numeric order; only the version byte changes in the current bundle.
  All PCM, clip metadata, slots and rates remain identical. Target duplicate
  and reversed identity tables are rejected; all 192 captured voice-arbitration
  records match. Live mixed PCM is not globally bit-identical after the shorter
  initialization: the field-aligned comparison differs within one 0.67-second
  interval. DSP timing phase is a hypothesis, not a proven cause; no sample,
  voice, rate, gain, trigger or playback algorithm was changed.
  Evidence: `/mnt/tmp/omp/jazz-opt-series/audio-{sync,trace}-{before,ordered}`,
  `audio-duplicate` and `audio-reversed`.
- Cache exact shooting-phase remainders per enemy type/time (+1024 bytes).
  Target comparison passes 13312 state batches, 130871 ordered spawn requests,
  real projectile-slot allocation and 12005 sound requests. For 98304 calls
  across 192 same-type shooters, time falls from 1918512 to 1186624 microseconds.
  The deliberately all-distinct-type workload costs about 10 percent more;
  shared types are the benefiting case, not an unconditional per-call speedup.
  Evidence: `/mnt/tmp/omp/jazz-opt-series/shooting-phase/target`.
- Retain event collision geometry while the selected frame is unchanged, with
  a same-age/state fast path and the existing 16-slot direct-mapped capacity
  (+128 bytes metadata). Target oracles pass 1951080 queries, including live
  positions, clock/state changes, missing artwork and scene reloads. Per-tick
  queries fall from 3512336 to 2398272 microseconds; four queries per tick fall
  from 1490608 to 1300816. Repeated frozen-age queries cost about 15 percent more
  and collision-thrashing about 5 percent more; no claim of universal speedup.
  Evidence: `/mnt/tmp/omp/jazz-opt-series/collision/refined`.
- Cache tile CCB identity per slot (+256 bytes), retaining live positions,
  linkage, palette preparation and explicit player/panel/reload invalidation.
  All 170 hardware bitmap cases match fresh-copy rendering. Across 4096
  descriptor passes, stationary CPU time falls from 8694544 to 4587440
  microseconds; scrolling falls from 9821568 to 5354192, with equal checksums.
  Three alternating-order measurements agree. These are descriptor-pass
  timings, not complete frame rates.
  Evidence: `/mnt/tmp/omp/jazz-opt-series/tile-descriptors-ntsc` and
  `tile-descriptors-bench-ntsc`.
- Combine each bonus tileset's original tiles and collision masks into one
  validated BTB1 file (65344 bytes; 65536-byte sector-rounded read) in the
  unchanged 64-KiB borrowed owner. One open replaces two, without payload
  copies. Native byte oracles cover all ten episode slots/nine unique sets,
  unchanged palettes and all 30 map bindings. All 30 target maps load, draw
  and release successfully with music active. Legacy split files are removed
  only after the replacement is validated.
  Evidence: `/mnt/tmp/omp/jazz-opt-series/bonus-bundles-v2`.
- Update the aimed-shooter regression to advance the real LevelStep/PlayerUpdate
  cadence. Its old actor-only capture loop could acquire hurt immunity without
  ever decrementing it after production projectiles were restored. The revised
  setup requires no pre-impact damage, one exact BULT10 damage chunk and shot
  consumption; no immunity bypass or production change. Focused target passes.
  Evidence: `/mnt/tmp/omp/jazz-opt-series/aimed-fixture-focused-v2`.

## 2026-10-06 — restore the stock-clock rendering floor

- Remove the palette catch-up spiral: simulation advances native colors;
  visible tile/sprite members repaint only when their cached phase changes.
  Keep the overwritten-first15-cycle wrap, source-index identity, odd packed
  VALUE offsets, bit15, NONE/pause gating and native59.713Hz clock.
- Batch the original PANEL HUD in its existing26-descriptor pool. Normal
  panels submit once; scrolling weapons flush in painter order. Keep palette
  caches byte-sized and use binary search instead of allocating span tables;
  the first enlarged pools exhausted a required level24 smoke-driver owner.
- Replace menu plasma's per-pixel VRAM lookups/stores with four prealigned
  field views borrowed from the dormant atlas and four coded8 pixels per
  word. Retain original palette indices, RGB15 colors, initial black rows,
  alternating row writes and70.086Hz phase accounting. No new bulk owner.
- Remove variable star-projection division from the planet tick loop using
  exact magnitude/depth tables in the dormant atlas. Word-align hot state;
  reuse each tail's head projection from seven native ticks earlier.
  Retain every persistent index mutation, protected pixel, offset wrap and
  RGB15 color. No additional owner, reduced star count or skipped ticks.
- Expand the native VBL rendering-rate gate to11 front-end workloads,
  including setup/key/pad pages and the complete natural planet approach,
  as well as the existing76 reachable campaign levels and30 bonus maps.
  Check180-frame intro windows, including the dense final partial window.
  Keep stock12.5MHz,2MiB DRAM,1MiB VRAM and2x CD settings; do not substitute
  host harness throughput.
- Target palette regression covers unseen members, first/full alias wraps
  and rendered packed RGB15 values. An external hardware-CEL comparison
  checks162 HUD cases and265 plasma phases against original RGB15 rendering.

## 2026-10-05 — DOS-native display, menus and player movement

- Capture retail FILE0001.EXE with DOSBox Pure through the opera test harness;
  compare unscaled logical rasters and resolved16-bit executable instructions.
  The repository does not contain the original game's C source.
- Replace the240-row presentation with a native320x200 display and167-row
  world plus the original32-row HUD. Reconstruct native HUD/font assets,
  selected palette colors, dialog borders, menu navigation and planet raster.
- Make controller rebinding and the digital-pad setup flow functional.
  Keep gameplay resident during pause/ESC/save/load; successful load now
  performs the queued checkpoint restart instead of remaining in the menu.
- Use native32-pixel collision geometry, inclusive sweeps, feet anchoring and
  movement timing. The wall/floor probe and full mechanics scenarios cover
  blocked drift, floor contact, jump, moving supports and water transitions.
- Restore the bonus horizon by retaining its native84-row floor extent;
  borrow dormant screen/atlas storage for bonus tiles and the planet raster.
  MNF2 shares coded glyphs and PLUTs rather than duplicating selected art.
- The rendering-rate result below belongs to the earlier artifact, not this
  parity cutover.

## 2026-10-05 — stock-clock rendering optimization

- Three-buffer presentation queues every completed frame. Wait for VBL
  only while the previous queue is pending; never overwrite that queue
  or draw into the active front buffer. The shared152KiB fullscreen CEL
  owner moves to DRAM so the third framebuffer fits retail VRAM.
- Music file reads and spooler cue processing move to one signal-driven
  worker with a4096-byte user stack. Reserve a free DMA node before a
  read; do not overwrite a queued node. Keep the existing64KiB ring,
  source PCM, synchronous track startup and required-asset failure policy.
- Cache relative actor bounds and movement quotients, scan an ordered
  shootable cohort, cull sprites before frame preparation and share the
  passive-pickup animation clock. Live collision order, actors and16ms
  simulation remain unchanged.
- Simulation samples one persistent quick timer-device request into its
  final TimeVal owner. PAL tracing exposed an out-of-range microsecond
  field from `SampleSystemTimeTV`; native device-read tracing returned
  valid timestamps. The16ms step and bounded catch-up policy remain.
- Fixed-position EVN1 actors cache movement and shooting qualifiers,
  including healthy Turbo tubes. They still age, flash, shoot, die and
  touch in original pool order; no offscreen simulation is frozen.
- Conservative32-slot fixed-anchor groups skip unreachable stationary
  draw scans while preserving pool order. Movers and chain links retain
  their ordinary per-instance culls.
- Frame-phase reuse keys the exact age, period, animation length and
  dying state. Native frame-offset unions tighten draw culling, and
  platform contact rejects only distances outside every possible offset.
  Rendering reuses the already-selected animation length.
- Inline tile-mask queries and movement accumulators preserve signed
  wrapping and collision boundaries. Native dependency files now name
  the actual `build/*.c.o` targets, so header changes rebuild consumers.
- Bonus rendering uses one sky CEL, paired floor words, cached row
  distances and texel runs. Exact signed `/160` avoids runtime division
  without changing the original low32-bit multiply overflow. The native
  pixel regression compares sky/floor output across cardinal/diagonal
  directions, negative/wrapped positions and native palette phases.
- The quality-1 visible floor uses the ARMv3 row sampler only on its
  admitted row and ground geometry. The C fallback, atlas layout,
  opaque-black output and simulation clock are unchanged. A matched
  stock NTSC Bonus 0 check took 177 instead of 215 fields for 30 rated
  frames, with identical state, history and RGB555 output.
- Visible Bonus masks reuse their admitted row prefix when the full mask
  fits horizontally. This removes division and clipping from the inner
  quartet loop without changing opaque black, opposite LRFORM halfwords,
  the live palette, or the original wrapped fallback. The matched stock
  NTSC Bonus 0 case improved from 178 to 152 fields for 30 rated frames.
- On admitted quality-1 retained floor rows, an ARMv3 sampler writes LOW4
  and HIGH4 in aligned pairs. It preserves pending actor lanes and the
  four gutter words. Unaligned rows or insufficient stack use the scalar
  path; out-of-bank tiles fail without presenting a partial floor.
  The matched stock NTSC Bonus 0 case fell from 152 to 139 fields.
- Indexed retained Bonus masks clip the entire placement to its one
  overlapping physical history band. Row prefixes and clipped spans avoid
  repeated per-quartet address lookups. The fixed history extents, wrap
  and deferred floor masks are unchanged. Matched NTSC Bonus 0 took
  129 rather than 139 fields for 30 rated frames.
- `tools/tests/run_target_smoke.py --performance` exercises the production
  frame pump after checking the private stage against the original assets.
  A stale menu or Bonus asset cohort is rejected before building or booting.
  It runs at 12.50 MHz with 2 MiB DRAM, 1 MiB VRAM and 2× CD, sampling
  180 rendered frames after warm-up for every reachable campaign level
  at Turbo difficulty and all 30 Bonus maps. Dense Level 19 also fires
  repeatedly. The 30 FPS gate uses `GrafBase->gf_VBLNumber/gf_VBLFreq`,
  not host harness throughput.
  The default 360,000-field horizon covers the previously observed
  complete NTSC/PAL runs. Rate mode keeps the final screenshot and
  all guest timing records, not periodic screenshots. Neither change
  alters the workload, warm-up or thresholds.
- The ordinary native smoke runner builds separate mechanics and campaign
  executables so diagnostic code does not crowd out required assets at
  retail DRAM capacity. Mechanics retains clock/pause, weapons, all
  guardians and native motion checks; campaign retains transitions,
  pickups, bonus rewards, qualification and a second-boot NVRAM check.
  Logs are under `mechanics/run1` and `campaign/run1`/`campaign/run2`.
- Results in these notes are
  emulator observations, not physical-console or full input-only campaign
  claims.
  Rates cover the specified post-warmup180-frame workloads, not every
  possible camera position or instantaneous frame.

## 2026-08-23 — first runnable milestone

- Toolchain verified end-to-end: armcc build, `modbin`, `3dt pack`
  signed ISO, boots in opera-test-harness (scaffold Hello World at
  88 fps in an idle window; heavy co-tenant load drops this to ~3 fps,
  which is environmental only).
- Recovered all JJ1 DOS formats needed for gameplay (RLE blocks,
  scrambled/masked sprites, level grid/events/anims/paths, fonts,
  scene containers); LEVEL0.000 decodes byte-exact through every
  section and composites into a correct Diamondus map preview.
- `tools/jz_convert.py`: DOS assets to PNG via `3it to-cel` to
  `takeme/Jazz/*.cel` plus `manifest.json`. 197 assets staged.
- Runtime (`src/`): display/controlpad shell; title state (STARTUP.0SC
  art stretched 320x200 to 320x240); level state (BLOCKS atlas
  sub-rect tile renderer over the converted LEVEL0 grid, sky fill,
  PANEL status bar); pad camera scroll; Start toggles states.

### Gotchas discovered (all fixed, worth remembering)

1. `3it to-cel` defaults (`--coded false`) emit UNCODED cels:
   `PRE0.LINEAR` set, colors direct — 8 bpp = RGB 3:3:2, 16 bpp =
   RGB 5:5:5. No PLUT chunk exists or is needed at any bpp; the old
   positional-PLUT injection pipeline (`cel_plut.py`) solved a
   non-problem and was deleted. PLUTs only matter for CODED cels,
   where MADAM's PLUT register file holds just 32 entries.
2. File-format CCB layout: payload word 0 is a leading field, word 1
   is flags; PRE0 at word 14, PRE1 at word 15, width word 16, height
   word 17.
3. 3it sets CCBPRE: pixel data has no preamble words; read preambles
   from `ccb->ccb_PRE0/PRE1`, never from data start.
4. Tile sub-rects keep the atlas row stride (PRE1.WOFFSET10/8) and
   patch only VCNT (h-1) and TLHPCNT (w-1); SourcePtr = base +
   y*rowWords + x*tileBytes/4 words (mirrors 3DLib ClipCel).
5. Forward slashes work in Portfolio paths ("Jazz/title.cel");
   backslash form was not accepted by celutils LoadCel here.
6. Black screen = program exited before the first DisplayScreen;
   purple wash during boot-window captures = BIOS boot frames, not a
   palette fault (uncoded cels never consult palettes).
7. Host load swings emulator fps by 80x; pin comparisons to identical
   frame windows, never wall time.
8. MADAM writes X/Y position registers only when CCB_YOXY is SET;
   with YOXY clear the cel inherits the previous cel's position
   (opera_madam.c quotes the TRM verbatim). Standalone positioned
   cels need YOXY set — 3it files carry it; never clear it when
   cloning CCBs. Only strip CCB_LAST | CCB_SKIP on pooled copies.
9. 3it file flags also carry LDSIZE|LDPRS|LDPPMP (scaler + PIXC
   words present, all identity values) and BGND. BGND set merely
   disables the unpacked black-pixel transparency convention;
   packed PACK_TRANSPARENT tokens skip regardless.

## 2026-08-23 — PLAYABLE: title, level, panel, player physics

Seven defects found and fixed on target; the game now boots to the
full-color title, and the level renders Diamondus tiles + status
panel with a walking/jumping player and scrolling camera.

1. Main loop had no VBlank sync: fills overwrote in-flight cel
   output. Fix: CreateVBLIOReq + WaitVBL(req,1) per frame.
2. State transitions never ran LevelEnter (level state ran on zeroed
   BSS: NULL cels, lw=0, no collision). Fix: loop detects state
   change, runs StateExitFor(prev) + StateEnter().
3. VDY is 16.16 (1<<16); HDX/HDY are 20.12 (1<<20, MADAM >>4).
   PlaceCel's VDY=1<<20 stretched every cel 16x vertically.
4. JLV2 header is 14 bytes (JLV2 + lw,lh + start + gridLen); grid at
   blob+16 shifted the grid 2 bytes and broke mask/JAN1 parsing.
5. PlayerInit multiplied tile coords by TILE_SIZE twice: spawn at
   (6656, 2048+) below the map.
6. JAN1 can describe 3072 frames; frames[] was 1024 unbounded
   (BSS overwrite). Now MAX_ANIM_FRAMES = 128*24, bounded parse.
7. opera skips cels with ACW and ACCW both clear (TestInitVisual);
   never strip them. Hand-built lists set CCB_NPABS. The panel draws
   as its own DrawCels list (chained draws after the packed player
   cel were dropped).

Also: kprintf needs `opera_kprint=enabled` and prints garbage with
4+ varargs — marshal one value per line. BIOS boot frames (purple +
logo slivers, until ~frame 900) masquerade as app output; capture a
pre-boot baseline frame before judging art.

Known next: player sprite index resolves to a wrong frame (green
creature) — verify the JAN1 slot map against OpenJazz PA_* constants.

 ## 2026-08-23 — rendering root-cause pass (16 bpp cutover)

## Next milestones

1. Verify title + tile rendering on target (screenshots pending).
2. Player: MAINCHAR sprite bank animations, gravity/jump fixed-point
   physics, mask-bit collision, camera follow (JJ1 jump height -5
   tiles; startX/startY from level).
3. Events: pickups/enemies from eventSet records; HUD ammo/lives on
   the panel; difficulty gating.
4. Audio: SFX samples (level sound names/rates) through sampled-sound
   instruments; music via offline-rendered PSM or CD audio tracks.
5. Menus/episode flow, NVRAM save, remaining levels/worlds.

## 2026-11-25 — opt-in hardware CEL WORLD compositor

The normal Level frame can now deliver the WORLD through hardware CELs:
cached authored terrain packet layers, event-hazard base fill, and direct
indexed CEL clones for recorded actors. A bounded per-row background CEL is
submitted with the terrain list; mixed-coverage hazards retain the solid31
base CEL.

Terrain layers are pinned into a visible-frame plan and counted into eight
PLUT banks, so one `LDPLUT` load serves each contiguous group run. The plan is
cached over the visible source-slot/solid hash: camera shifts within one
32-pixel cell reuse the descriptors with shifted X/Y, and plans that exceed the
128-CCB list are flushed in the same group order in bounded chunks. The HUD
PANEL is decoded once into per-group coded CEL rows and dynamic HUD glyphs are
recorded as direct indexed CELs; the 320x33 indexed-history conversion is not
run when that encoding is admitted. The one-time PANEL decode borrows the
already-reserved tile cache storage, so it adds no transient DRAM allocation.
Detail0 sky-orb delivery builds a conditioned per-group CEL from the
background/terrain/pass0 actor index mask; pass1 actor coverage suppresses the
orb where the original draw order would overwrite it.

Validation (Level19, palette animation held, NTSC FZ-1, 300 frames):
- Detail1: 0 changed pixels; 1973 hardware fields vs 3070 software for the
  prior pre-plan-cache measurement.
- Detail0 (orb active, stable camera/actor set, current plan cache): 0 changed
  WORLD pixels; 1089 hardware fields vs 3078 software. The final comparison
  differs by 28 live HUD countdown pixels because the hardware run advances the
  displayed clock at a different field rate.
- Detail0 walking right from the start: camera reached X=471; 0 changed WORLD
  pixels (198 live HUD timer/score pixels); 2017 hardware fields vs 3881
  software. The moving run exercises plan shifts, tile-boundary rebuilds and
  chunked CEL lists.
- The conditioned orb CEL is cached while the camera, background column, orb
  cells and pass0/pass1 actor overlap set are unchanged. Moving-camera frames
  rebuild it from the destination mask.

The path is admitted only when the hardware owner fits, every authored tile
encodes in one cache slot, and the HUD PANEL encoding is admitted. Frames with
water, native painter effects, or a boss banner still fall back to the indexed
software history. Water/effect hardware delivery, event foreground operations,
moving-camera orb-mask cost, and the actor layer cap remain the next gates.
