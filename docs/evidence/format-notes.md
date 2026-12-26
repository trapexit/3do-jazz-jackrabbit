# Jazz Jackrabbit (DOS) asset formats

Recovered from analysis of the retail CD-release files in `orig/Jazz/`
(hash inventory in `oracle-jazz-files.sha256`). Original DOS multi-byte integers
are **little-endian**; staged native formats below explicitly use **big-endian**
fields. Original palettes store 6-bit VGA components (expand to 8-bit with
`(v << 2) | (v >> 4)`).

Reference implementation: `tools/jj1fmt.py` (host-side Python).
Verification dumps: run `python3 tools/jz_dump.py orig/Jazz OUTDIR`.

On a regular level entry the retail DAC is not a direct copy of the
level palette. FILE0001 `1:39d1` selects white after a planet screen,
otherwise black; `1:3be7` arms the 31-step restore. In the sampled
first-level terminal state, DAC index 31 had base 0, white scratch 63
and output 2 in all three six-bit components. Preserve the original
restore arithmetic; adding a constant to every asset is not equivalent.

## RLE blocks

Almost every structure in the game is a stream of RLE blocks. A block:

```
u16 size      total encoded byte count measured from the byte AFTER
              this field (i.e. next block starts at pos + 2 + size)
u8 code[]     stream:
  code & 0x80 -> repeat: emit next byte (code & 0x7f) times
  code & 0x7f -> copy:   emit that many literal bytes
  code == 0   -> emit one literal byte, then END of block
```

Decoding stops when the requested output length is reached or the end
marker is hit; framing always uses the size word.

## Palettes

768 bytes = 256 RGB triples, usually one RLE block (`size` word + RLE).
Scene palettes are identical but their size word is the item length.
Raw (un-RLE'd) 768-byte palettes appear in PLANET files.

## BLOCKS.### tilesets

```
RLE palette          256 entries (main)
RLE skyPalette       256 entries (background rows)
RLE skyPalette2      second, sometimes alternating copy
4 x tileset section:
  "ok" marker (2 bytes; empty sections use two spaces)
  60 x RLE tile     decodes to 32x32 = 1024 indexed pixels
```

Up to240 tiles per file. Native TKEY is index127. A cell's high event-byte
bit requests the native matte operation; palette-effect0 clears this bit.
Coverage and matte/history operations are index-defined, not RGB-black tests.

### Canonical full-load TILE policy

The DOS loader at `FILE0001.EXE`1:1aea..1bd5 replaces only decoded tile
pointers; short BLOCKS banks retain earlier physical slots. The current port's
approved **full-load** policy instead installs deterministic canonical TILE art,
independent of prior menu, Bonus or save-entry history. This is an explicit
policy boundary, not a claim of arbitrary Original workspace-history parity.

`tools/jz_convert.py:resolve_tile_inheritance` follows episode/secret routes
and overlays each actual BLOCKS prefix. Generic unrouted variants seed from
the same filename world's normal `LEVEL0.###` canonical owner, then overlay
their own prefix. `native_tile_consumers` closes required reads over map,
mutation, orb and copied-cache consumers; required inherited art must be
defined and unambiguous. Unused ambiguous slots remain absent.
For `LEVEL0.018`, the routed canonical owner retains indices0..119 from
BLOCKS002,120..179 from BLOCKS001 and180..239 from BLOCKS000, using the
current BLOCKS002 palette (`tiles-level0044.bin`).

`src/level.c:_level_load_tiles` resets the full-load source identities
(0..239 self,240..255 initially tile0). Soft life retries do not reload this
bank: `_level_reset_life` restores the grid while preserving within-level
block aliases. `LevelNativeCacheBlock`, `LevelNativeDamageBlock` and
`LevelNativeReleaseBlock` retain their saved/current source identities and
collision-mask copying. This TILE policy does **not** authorize approximating
sprite/VGA-cache aliases, physical history, water, palette or TNT behavior.

### Current PTB1 paired terrain owner

`tools/jz_convert.py` emits PTB1 `tiles*.bin` from original 32×32 source
indices, including inherited banks. `src/native_terrain.c` binds the disk
bytes in their final aligned atlas owner:

```
0     "PTB1", u16be slots=256, opaqueCount, entryCount
10    u32be payloadOffset=528, u16be reserved=0
16    256 × u16be dictionary ID (FFFF absent, FFFE present all key 127)
528   opaque entries, then mixed entries, each group sorted by bytes
entry 256 × BE32 quartet (eight per row); mixed appends 128 coverage bytes
```

Bits 0–15 store four LOW4 lanes, and bits 16–31 store their HIGH4
partners. The left pixel in each quartet is the least significant nibble
of each half. Coverage bit zero is the left pixel per group of eight.
Uncovered lanes carry zero bits in both halves; covered index zero is
distinct. Slots 240..255 are absent on disk: the level remap owns their
dynamic source identities. This wire contains no CEL packets, palette
values, or mutable copies. PAL4 and BHT1/TFO1 metadata are unchanged.

### Current SBK2 full-index sprite owners

`tools/jz_palette.py:encode_indexed_bank`, `encode_indexed_member` and
`_encode_layer` define the current wire; `src/indexed_cel.c:indexed_cel_bind`
admits it in the final resident owner:

```
8-byte bank header:
  magic "SBK2", u16be members=256, u16be cacheOwnerPlusOne
256 directory records: u32be bank-relative offset, u32be bytes
  0/0 means absent; present members are four-byte aligned
member header (8 bytes):
  u16be width, height, layerCount(0..8), flags
layerCount x 12-byte records:
  u16be group(0..7), u16be reserved=0,
  u32be member-relative CEL offset, u32be CEL bytes
layers: 80-byte "CCB " chunk + 8-byte "PDAT" header + packed coded6 rows
```

SBK2 flags are 0 or 1 (original masked-source classification). Its optional
header owner names the first original physical masked allocation plus one,
not the lowest sprite ID.
`tools/jz_convert.py:native_cache_owner` applies original MAINCHAR/SPRITES
file order and MAINCHAR's raw XS/YS admission gate. Native admission requires
that an explicitly named owner be present, masked and have at least one layer.
The flag is independent of pixel coverage.

Groups are strictly increasing and coverage-disjoint. An opaque source index
is exactly `group*32 + VALUE`; six-bit VALUE fields must be below32.
Only source key 254 becomes a skip (also in plain sprite records).
Sprite 255, index 0, opaque black and RGB aliases remain distinct.
A present all-transparent member is an8-byte geometry-bearing header with
zero layers, not an absent directory entry.

Rows start with an8-bit word offset: row bytes=`(offset+2)*4`, at least8.
MSB-first packet headers use high2 bits for EOL0/LITERAL1/SKIP2/REPEAT3,
low6 bits for count-minus-one (1..64); LITERAL has count six-bit VALUEs,
REPEAT one, SKIP/EOL none. EOL leaves the rest transparent. Padding is zero
from the encoder; each row is word-aligned. Repeats compare source indices,
never RGB equality. Admission bounds geometry, packets, ordered member/layer
extents, exact terminal extents and union coverage; required missing art is fatal.
`CCB_BGND|CCB_NOBLK` preserve opaque PLUT black. Pixel payload stays in place;
CEL parsing/binding fixes metadata pointers, not palette-valued pixel words.

Tiles borrow the fixed512KiB DRAM atlas; sprites use the fixed336KiB VRAM
owner. There is no TBK1/SBK1 decoder shim and no PAL3/NIB1 shipping sidecar.
GDB3(count119 genuine glyphs) and MDB2(count1) use this indexed wire with flags0
and cacheOwnerPlusOne0; their palette authority is scene-owned. HDB3 is a Font
wrapper, not a generic C6 bank. Legacy HDB2 is rejected, not decoded by a shim.

Historical TBK1 evidence (obsolete packed16 wire, **not** the current contract):
31 shared banks plus one routed owner had maximum388280 bytes and routed
size297208. Independent decoding checked6180 tiles/6328320 pixels,
866208 transparent and5462112 opaque positions (1171658 opaque black),
with zero coverage/RGB15 mismatches. The routed owner checked245760 positions,
10978 transparent. Those were RGB15/packet proofs, not full-index or
bit-exact DOS screen-compositing qualification.

### Staged LCLR normal-level colors

Every JLV2 contains a 1036-byte, big-endian LCLR section:

```
"LCLR"
u8 paletteEffect, u8 skyOrbFlag, u8 skyOrbTile, u8 reserved=0
u16be backgroundRGB15, u16be paletteCount=256
256 x u16be original sky-palette A
256 x u16be original sky-palette B
```

LCLR remains emitted by `tools/jz_convert.py:convert_level` and borrowed by
`src/level.c:_level_colors`. Its RGB15 words are retained metadata, not the
current indexed bank's palette authority; PAL4 below owns raw RGB6 colors.
The earlier all79/40448-word comparison is historical source evidence.

JLV2 uses a14-byte header: magic, u16be width/height, u8 startX/startY,
u32be grid bytes. Unlike the original column-major stream, the emitted
tile/event-byte grid is row-major (`convert_level`'s y-then-x loop).
After mask/JAN1/event/routing/water/animation metadata and LCLR, the required
tail is **NEN2(40), BHT1(40), TFO1(40)**, with no trailing bytes.

NEN2 is magic4,25 raw environment bytes,three zero reserved bytes,then
four original signed16BE completion denominators (easy/hard/turbo enemies,
items). `_level_native_environment` lends the raw bytes to scene sound/state
and retains signed totals; it does not normalize source counts. NENV is obsolete.

BHT1 retains native pre-Bonus owners: magic,version1,preceding PANEL grid
byte,full8-bit optimized tile76 byte63,reserved0,then two raw16-byte
descriptors: ordinary event-map hole alias and MAIN record96's first half.
These are lifecycle state, not new Bonus map records. Episode-cache entry
instead installs gridBB/eventC0; eventC0 shares mutable record96.
`encode_native_bonus_context` derives these bytes from original indices and
logical flags, never RGB555. Missing sections, unknown versions/nonzero reserved
bytes and trailing data are rejected; Bonus entry must not reseed from its own
previous map buffers.

The final TFO1 is exactly40 bytes (`encode_native_tile_formats`):

```
0..3   "TFO1"
4..5   u16be loadedPrefix (actual current BLOCKS tile count,1..240)
6..7   u16be reserved=0
8..39  32-byte logical OPT bitset
```

Bit `(i&7)` of bitset byte `(i>>3)` is set iff Original `tile_flags_raw[i] == 0`,
for all256 logical slots. It is **not** per-member physical RAW/OPT provenance:
Original only rewrote formats for its loaded prefix; retained physical owners
could have older formats. Current canonical indexed art does not synthesize
Original optimization's FF bytes. `src/level.c:_level_native_tile_formats`
admits loadedPrefix/reserved before `_level_load_tiles`, which requires every
loaded-prefix member; the bitset preserves source metadata, not a request to
reinterpret coded6 payloads.

For effect2, `src/palette.c:_palette_sky` scatters100 raw RGB6 source colors
into palette156..255: q=max(signed16(cameraY-10),0), source=floor(q/3),
first destination156+(floor(q/2)%100), wrapping255 to156.
`_palette_sky_color` implements the linked A/B/A boundaries (A255=B0,
B255=A0) and the later main-palette range. Terrain/history uses original
indices156+((worldY>>1)%100), not a stretched RGB15 sky substitute
(`src/level.c:_level_background_index`). Orb flag1 retains
tileBase+(cameraX&3), screenX256-(cameraX&3),y20 in high detail;
medium omits it and low disables environmental presentation updates.
No replacement weather art is generated: none of the supplied maps selects
sky flag2. Water/environment/fade/TNT arithmetic remains RGB6/index-defined.

### PAL4 immutable RGB6 palettes and live PLUTs

`tools/jz_palette.py:encode_rgb6_palette` emits one2336-byte `.pal` beside each
PTB1 bank. SBK2 banks share the active level palette; they have no patch sidecar.

```
0     "PAL4", u32be totalBytes=2336
8     u16be version=4, mainCount=256, skyCount=512, reserved=0
16    u32be mainOffset=32, skyOffset=800, reserved=0, reserved=0
32    768 bytes: original main256 RGB6 triples
800   1536 bytes: original sky A256 then B256 RGB6 triples
```

Every component must be0..63. `src/palette.c:NativePaletteBind` validates the
exact layout before borrowing immutable source bytes. BASE5cf8, SCRATCH6308
and displayed OUTPUT are separate mutable RGB6 authorities; `_palette_publish`
alone quantizes current output to eight stable32-word PLUTs using component>>1
and a clear high bit. Terrain, sprites and HUD retain full source identity
through fades, environmental remaps, water and TNT; no inverse-RGB lookup,
pixel patch stream, bank recolor or per-tick bank copy is used.
`Level`/`LevelEntry` and `tools/jz_convert.py` no longer carry `guardian_color`:
guardian art follows its original indexed source and live palette, not a
guardian-specific RGB remapping (`src/level.h`, `src/levels_gen.h`).

PAL3's bank-bound packed16 VALUE/delta patches and NIB1's low-nibble packet
streams are **obsolete historical formats**. They are not alternative current
inputs; current full-index layers replace both. Earlier ramp/retrace evidence
(59.712997Hz,59713 millihertz) does not qualify a current native run.
`NativePaletteAnimation` gates environmental animation separately from fades;
the None setting must not be described as an always-running ramp.

### Native event and indexed-history metadata

EVN1 retains each original template ID, including unplaced children. Its16-byte
record's byte13 is the original firing allowance (zero means unlimited);
byte12 remains shot speed, and bytes14..15 remain zero. EVM3's eight-byte record
uses byte6 for the original deferred/reflection flag and byte7 for original
template byte27 (movement-specific initial state), not reserved padding.
Raw bullet type4 names an event template, not a projectile animation.
`tools/jz_convert.py:convert_level` and `src/pickup.c` define/admit these records;
EVM2 is obsolete.

GDN3 stores a count byte after its magic, then28-byte guardian records: eight
one-byte movement/strength/points/bullet/period/difficulty/magnitude/sound fields,
six u16be animation IDs, u16be flat level, u8 template ID, u8 raw animation speed,
u16be movement divisor, u8 firing allowance and u8 reserved zero. Spawned
guardian definitions retain their real owner level and template identity.

HIX2 (`native_hud.bin`) is a47256-byte immutable oracle source with the same
120-original-ID order as HDB3; production rendering consumes HDB3, not HIX2.
`tools/jz_fonts.py:build_native_hud` emits a16-byte header: magic,u32be total bytes,
u16be count120,u16be reserved0,u32be stream offset1456. Each12-byte directory
record is u32be absolute offset,u16be width/height,u32be pixel bytes.
Payloads are four-byte aligned, retaining full source bytes; only original
FONTS key254 maps to0x80. No palette lookup or low-nibble stripping occurs.
HIX1's83-member/low-nibble description is obsolete.

`src/native_nibble.c` reconstructs each covered byte as group*32+VALUE from
current indexed members. Its legacy module name does not limit source art or
history to four bits. Movement42's0xfa operation deliberately uses source LOW4
and palette32..47 while preserving physical clipping, deferred slot order and
16-bit address wrap; this operation must not discard the high bits needed by
other native modes. LOW4 stores four nibbles at every16-bit physical address;
the140288-byte fullscreen borrow includes this shadow,scratch and patch storage
(`NativeNibble_STORAGE_BYTES`). HIGH4 is a separate atlas borrow through
addressBB08 inclusive,the proved water-write envelope (`NativeNibble_HIGH_BYTES`;
`src/level.c:_level_load_native_history`). Reflection explicitly needs only
LOW4 from sprite cache; RGB555 remains output only. Cold-scene protected page-gap
bands and active history remain separate
lifecycle authorities. See `docs/PORTING-NOTES.md` for bounded source evidence
and runtime qualifications; these format descriptions do not claim native
gate or public-release success.


### Native movement28 bridges and sprite heights

The35 shipped placements span10 level files (including the editor copy and
debug map). The largest scene, LEVEL0.032, contains six. Their modifier7
does not make them pickups: movement28 owns physical support and all pieces.
The runtime keeps six allocation-free owners, each with32 native Y/limit pairs.

Primary authority is FILE0001.EXE (SHA256
`928d2623282f7ddecb61946600dcdcc9e128beecb734233e8d38940992298078`):
8:0134..0282 constructs pieces, 8:029f..0509 owns contact/deformation/release,
and8:050b..0595 submits complete piece sprites in ascending piece order,
without an extra animated head. Count is unsigned multiA minus1 capped31;
multiB is unsigned maximum deflection, pieceSize is quarter-X spacing.
Integer sine phases and the asymmetric right-side divisor are retained.
Contact increments/clamps the actual loaded piece; unloading recovers one
pixel only under the current native e200 gate. Drawing never advances this state.

Every current EAN2 animation file ends with the264-byte collision chunk:

```
"SHGT", u16be count=256, u16be reserved=0
256 x u8 original sprite-header height low byte
```

The sprite loader writes this byte at1:03cf/08e7; bridge8:01b1 reads it.
Masked artwork decodes one extra row, so CEL height is not a valid substitute.
EAN2 is9494 bytes: magic,u16be original SPRITES inclusive comparison limit,
u16be count128,128 unchanged64-byte animation records,then SINF
(magic,u16be count256,256 x u16be X/Y anchors),then SHGT above.
`tools/jz_convert.py:encode_event_anims` preserves all19 raw sprite/OX/OY
slots, including undeclared frames. `src/pickup.c` admits exact extent and
normalizes raw sprite IDs above the original limit to255; frame offsets use
loader-normalized anchors. Bridge pieces reuse complete SBK2 members and
original unsigned X/Y offsets, with no source-column re-encoding or new bank.
EAN1 is obsolete; metadata regeneration is an offline producer operation,
not a runtime compatibility path.

`tools/tests/bridge_smoke.inc` exercises all35 original placements, raw
collision endpoints, central/end loads, e200 release, zero native steps,
production rider jump/death, pause, and draw purity. Rest/bent RGB15 canvas
fingerprints use original sprite pixels/palettes and the original executable's
sine bytes, not production geometry. Host metadata coverage is
`python3 tools/tests/test_bridge_assets.py`. These are acceptance fixtures;
their presence alone is not a claim that target/runtime checks were executed.

### Native display and UI owners

The display group is320x200 with no interpolation. Menus occupy all200
logical rows. Normal gameplay has167 world rows,32 panel rows and the retained
terminal row199, whose full index31 follows the live palette, including TNT.
Physical NTSC/PAL scanout can add letterboxing; assets are not resized to240 rows.

`hud.bin` is HDB3 from `tools/jz_fonts.py:_native_hud_members`/`build_hud_bank`.
The qualified private output is48028 bytes in the existing49152-byte startup
VRAM owner. This Source contract does not promote private assets into staging.
Its32-byte BE wrapper is magic,u16 originalCount120,u16 panelId42,u32 glyphOffset32,
glyphBytes,aligned panelOffset,panelBytes and two reserved zero words.
GDB3 contains119 genuine C6 glyphs, with unchanged payload bytes and original-ID
mapping id<42 to id, id>42 to id-1. Original42 is available only through the real
panel API and returns ABSENT from `font_hud_member`, never a blank C6 substitute.

IDs0..12 are PANEL digits,13..18 six weapon strips,19..21 message composites,
22..41 energy indices,42 the physical336x32 PANEL view,43..82 forty cache
glyphs,and83..119 the37 original proportional FONTS.000 glyphs. PANEL indices,
including0/black and128, are opaque; only original FONTS key254 is transparent.
HDB3/GDB3 carries no serialized palette: `src/font.c` uses shared live Level
PLUTs and the existing CCB clone pool. No generic FONTBIG owner remains.

QPN3 has a16-byte BE header: magic,u16 width336,height32,dictionaryCount1..2688,
rowCount32 and u32 encodedMapBytes. The dictionary immediately follows as u32
words `(LOW16<<16)|HIGH16`, then32 u16 row offsets, map bytes and zero align4
padding. Pixel lane0 is bits0..3 of each numeric LOW/HIGH word. Dictionary pairs
are unique and ranked by descending frequency then numeric value. IDs<128 use
one byte; others use `128|(id>>8),id&255`. Nonminimal escapes, invalid IDs,
nonexact84-quad rows, bad offsets/extents/ranking or padding fail admission.

Font validates the complete immutable wrapper/glyph/panel owner before publishing
state. `font_panel_copy` uses bounded disjoint caller-owned numeric u16 planes,
never a decoded resident duplicate. Seed copies84 quads/row, including the16-pixel
sourcepitch320 spill, before original special/terminal overrides; live restore
copies80 quads/row and preserves the four trailing words. No Source clock,
palette ownership or generic C6 failed-prefix contract changes.

`font_draw_pause` and `font_draw_game_message` walk original per-glyph members
through `_tally_draw_text`, not one precomposed R record. GET READY/TIME UP
center once using retained composite width, then submit each nonspace glyph;
space advances16, glyph width is its advance. `load_tally_glyphs` reads all
eight original header bytes (width word in four-pixel units, height word,
four further retained bytes); it invents no separate pitch field.
Weapon-scroll views retain their original crop/painter order.

`menufont.bin` is MNF3 from FONTMN2.0FN (`tools/jz_menus.py:font_bank`):
16-byte header `"MNF3"`,u32be count96,totalBytes,reserved0; raw MENU RGB6 at16,
eight mutable32-word group PLUTs at784 (normal group7 at1232),selected PLUT at1296,
96 u32be offset/length/advance entries at1360,then word-aligned packed coded6
glyph CELs. Empty entries have offset/length0 and retain advance. Glyphs retain
group7/local original index&31 with key0 skipped; serialized PLUT storage is
zero-initialized and refreshed from the owning scene's OUTPUT.
`src/menu.c:_load_menu_font` rejects wrong identity/order/extent.
SETUP uses MENU240..247,selected248..255. Resident GAME uses original
XLATgray[15,13,11,9,6,4,2,0],selected OR32; SAVE name-edit mode2 uses OR48.
Level/Bonus OUTPUT remains frozen with paused gameplay, not replaced by a
static MENU palette. MNF2/packed4bpp is obsolete.

The DOS menu selector is a calendar check, not an edition, unlock, RNG or
graphics setting. FILE0001.EXE `1:28b9..28f7` gets the DOS year/month/day
via `7:3a78` (`int 21h, AH=2Ah`), setting `DS:e668` from November 1
through January 14 inclusive. `2:1ccd` selects one whole palette, body
and highlight triple before the common difficulty data; the CD MENU.000
triples begin at byte offsets 0 and 39063. The second triple supplies
the green labels, alternate Jazz and gray plasma. `2:1ec3` copies the
selected row from the associated highlight, not an RGB remap of the body.
Stock Portfolio has no persistent time-of-day source (System Programmer's
Guide, Timer Device, `10spg003`). Supply `--menu-date YYYY-MM-DD` to
`tools/jz_menus.py` to choose a reproducible private media build. Omission
uses the standard arm; a single-triple input never acquires winter art.
This is a media choice, not an automatic wall clock on the console.

Winter `menuplasma.bin` appends the four bytes `SNOW` after its ordinary
67616 bytes. The `2:0549` and `2:0634` flag checks gate initialization
and motion of 512 snow particles, separate from the planet starfield.
`src/menu_snow.c` implements the two speed groups, signed sine drift,
left-before-right collision, saved-index restoration, and deposition on
the logical front/back pages. The MSB-first coded1 overlay is per-pixel;
the source-index classes are `<16`, `239`, `247`, and other solid. A snow
bank has a big-endian count, count+1 absolute offsets and run/literal-coded
16000-byte class rasters (four pixels per byte). Main, difficulty and
episode selections and non-world dialog CELs have separate rasters. Live
dialog glyphs/fills update their classes; resident Level/Bonus dialogs do
not borrow snow/plasma storage. `tools/tests/test_menu_snow.py` executes
the original x86 particle code when Unicorn is installed. The supplied
seed in that differential binds the simulation, not the phase of a DOS
boot. RGB equality or an exact snow location at arbitrary phases is not
the criterion for choosing the seasonal branch.

Gameplay dialog overlays are MDB2 count1,indexed320x200 members with key0
outside coverage (`emit_indexed_overlay`, `MenuLoadIndexedOverlay`), sharing
live Level/Bonus PLUTs. Main dialogs follow retail2:200f: retain title artwork,
fill the inner panel,and remap plasma indices0..15 to34 in three border strips.
The67616-byte plasma field reads directly into the dormant512KiB DRAM atlas.
The runtime masks field bytes modulo16 and prepares four word-aligned windows
in264224 borrowed bytes, avoiding ARM60 unaligned loads in the inner loop.
No new field owner is allocated; menu exit expires all views before level or
planet reuse. The32164-byte plasma CEL is unpacked coded8bpp in VRAM: original
indices0..15 retain their exact RGB15 PLUT, and slot16 is initially untouched
black. Each CPU word updates four pixels. Missed plasma ticks advance phase
but render only the last two alternating row sets; intermediate writes are
overwritten, not observable frames. Tick cadence and final pixels are unchanged.

Main, difficulty and episode pages preload independent CEL components, not
fullscreen highlight variants. Each has one shared base and separate normal
and highlighted artwork for every entry. Difficulty and episode pictures are
separate components too. MCP2 bundles contain 13/13/34 members respectively:

```
32-byte header, eight u32be words:
  "MCP2", version=2, total_bytes, member_count, selection_count,
  first_ordinal, total_members, reserved=0
32-byte directory entries, eight u32be words:
  kind, index, x, y, offset, length, alignment=4, reserved=0
word-aligned packed16 CEL templates in painter order
```

Every stored opaque pixel word in the template is `0x0100 | sourceIndex`,
including opaque palette index zero. Actual transparent packets remain
transparent. The runtime validates the tags before drawing, keeps one byte
per stored literal/repeat word to retain source identity, and publishes
real RGB555 into the templates. `<page>.rgb6` is the 768-byte source DAC
after original range copies. Main uses full intensity. The
difficulty and episode entry fades publish `(source * (8 * step)) >> 9`
per RGB555 channel for steps 0..31, including the slightly attenuated
last frame. Exit uses multiplier `floor(256 / duration) * step`. The shell
continues presenting while the palette gate is in effect. No finished
RGB555 palette is dimmed or reverse-mapped to recover source colors.

Kinds are base=0, normal entry=1, highlighted entry=2 and picture=3.
The base is always visible; the selected row uses its highlighted component
instead of its normal component. Only the selected picture is linked.
Main base artwork has holes for all six rows, so transparent highlight pixels
reveal plasma rather than the normal label underneath. Difficulty pictures
follow labels; episode pictures precede labels and preserve opaque black.
Episode base artwork omits the always-covered picture rectangle.

Admission validates directory ranges, identity/role coverage, alignment and
exact bank extents. Packed16 hardware geometry and every row/packet source
extent are bounded before in-place parsing. `.mcb0` borrows the atlas tail
after the 264224-byte plasma view, with 258048 bytes of sector-safe
capacity. Standard single-bank frontend pages can cache every component's
source indices in the remaining atlas space or the idle fullscreen owner.
That borrow excludes the protected history tail. Winter, split-bank and
resident-gameplay pages cache only the active source words in the atlas
tail. The winter classification workspace also uses the atlas tail; the
snow simulation and collision bank borrow the idle fullscreen owner on
component pages, or unused atlas tail on dialog pages.

Components are positioned once. Standard resident pages prepare every
component at the settled DAC factor. Fade changes republish only linked
components; cursor input is gated until the entering fade settles.
Navigation then relinks the CCB chain without rewriting packed pixels.
Pages with the active-only cache restore the outgoing tags and bind the
new visible set before relinking. Neither path allocates or reads the disc.
Plasma precedes the artwork in one synchronous DrawCels submission; its
borrowed next link is cleared afterward.
Exit expires all views before planet, bonus or level reuse. Page admission
and confirmed load/save operations remain separate I/O boundaries.

`tools/jz_menus.py --components-only` builds these components directly from DOS
artwork and fonts. Full generation also emits them; font/dialog generation
rebuilds the difficulty components. All requested bundles are read back and
checked before obsolete staged whole-screen CELs and MSB1 banks are removed.
`--component-oracle REFERENCES` compares decoded alpha and RGB555 output for
all 21 selections against independent preserved fullscreen CELs. References
and temporary per-component conversion files are not shipping assets.

PLN2 planet bundles have a576-byte header: magic/count3, three big-endian
offset/length pairs, and all256 original RGB15 palette words at byte32.
All39 bundles retain9984 source-matching palette words. Globe/name/caption
CELs follow the header; PLN1 is no longer a runtime contract.
The intro borrows480724 bytes of the resident512KiB atlas:65536 native
indices,65536 RGB15 words,501x129 exact unsigned projection words,256 widened
palette words,8192 bytes of word-aligned star state and16384 bytes of head
projection history. Signed16 numerators are multiples of256; magnitude
lookup plus sign restoration preserves native IDIV for all depths1..500.
ARM60 has no halfword load/store: word-aligned state and footprint offsets
avoid repeated byte reconstruction; raster pointers are cached per stamp.
At depth speed2 and tail distance16, each tail uses the head projection from
seven native ticks earlier. An eight-slot ring retains exact clipped offsets;
initial/reset tails wait eight updates before reading the warmed history.
Sparse head/tail stamps retain every native tick,16-bit pixel-offset wrapping,
protected indices and depth-dependent footprints; one opaque320x200 CEL
presents the background. No new owner or per-tick DrawTo replay.
Depth speed2 comes from initialized native DS:02b2; the highest active
index509 comes from retail4:10d9. Scene exit expires these atlas views
before the next level load.

SCN3 stores a u32be page count, six u32be words per page, then frame timelines.
The words are frame count, original animation-speed byte in Q8, raw5D time/control
word, animation-active flag, asset-frame count and absolute timeline offset.
A terminal CTL4 chunk has one52-byte record per page: NUL-padded32-byte music
path, then u32be animation slot, background brightness, transition, stop-music
flag and raw pre-B1 palette0 RGB555 clear color. Slot0 activation is meaningful.
Runtime accepts selectors0/2 only; there is no SCN2 or CTL3 compatibility path.
The explicit offline `--scene-controls-only` migration rewrites all14 programs
without reading or changing their CEL/ANM payloads.

Retired ANM4 pages retained every original source frame, including empty deltas:
magic, u32be frame count, u32be total bytes,256 RGB6 palette triples and
frame-count-plus-one absolute u32be offsets. Nonempty chunks start with a
flags/decoded-byte-count word. With bit31 clear, LZSS groups of eight tokens
follow, flags least-significant-bit first. Set bits encode literal bytes; clear
bits encode u16be distance-minus-one and u8 length-minus-three. The64KiB history
carries between frames. Decoded commands are unsigned LEB128 skip/count pairs
followed by palette indices; frame0 covers all64000 pixels. Backward playback
replays from frame0.

For noninitial records of1 through65536 decoded bytes, bit31 selects direct
mode and the remaining chunk is canonical literal/repeat RLE of those original
command bytes. The complete producer tries minimum decoded sizes1,4000,8000,
12000,16000 and20000, choosing the first direct-first cohort whose directory,
chunks and checkpoint fit802816 bytes. Larger thresholds retain more LZSS only
when required by that capacity; frame0 remains LZSS. Runtime parses direct
streams into RGB555 or indexed output without an LZSS token loop or intermediate
ring copy. Each direct record is an LZSS history barrier: the producer clears
prior match positions and later LZSS records can reference only their
post-barrier epoch. Controls128..255 encode2..128 copies of one byte;
controls0..127 encode1..128 literal bytes. RLE literals are maximal under the
greedy encoder. Empty deltas preserve the current history epoch.

The last directory offset locates a final-canvas checkpoint, not end-of-file:
u32be64000 followed by canonical RLE through the actual file end. Admission
independently replays the final canvas and rejects any checkpoint mismatch. The
file uses448KiB atlas DRAM plus336KiB dormant sprite VRAM; the remaining64KiB
atlas is the LZSS history. The fullscreen owner holds the128000-byte RGB555
surface. A uniform final checkpoint is retained as one source palette index;
a nonuniform checkpoint uses an immutable aligned atlas-tail index cache when
64000 bytes fit between the file and history. Other finals defer history-bank
checkpoint recovery until their first gain change. Playback applies final
deltas to the preceding RGB555 frame; empty deltas leave it unchanged.
Intermediate gain changes replay indices through that surface's low
64000 bytes and recolor backward in place. No frame file reads, static full-image
plane or new payload owners are required. All13 supplied animated pages,2103
source frames, fit; the largest is802016 of802816 bytes.

ANM5 replaces the resident ANM4 player. All fields are big-endian. The header
has the magic, source-frame count, padded file size, window count and padded
header length. It is followed by 256 RGB6 triples, window entries (first
source ordinal, file byte offset, logical used bytes), and one relative
record offset per source frame. Header and windows occupy contiguous
2,048-byte disc sectors, including zero padding.

The first frame covers the full canvas; each subsequent window begins with
a complete checkpoint of its preceding source frame. A frame or checkpoint
starts with a group count. Each group has an origin/PLUT-count word
(`x << 16 | y << 8 | count`), a width/height word (`width << 16 | height`),
the PDAT byte count, up to 32 source palette indices padded to a word,
and ordinary packed coded6 PDAT. Groups are disjoint. Transparent positions
leave the current pixel unchanged, and a zero-group record repeats the frame.

Two borrowed 224 KiB atlas windows alternate sector reads; the atlas header
has a 64 KiB limit. Each of the three display slots replays its pending
patches. A second CEL draw to an offscreen bitmap in the borrowed sprite
bank preserves exact source indices for seeks and fades, which cannot be
recovered from RGB555 alone. The existing 128,000-byte linear CEL surface is
used only when restoring a full RGB555 canvas; there is no ANM4 fallback.
Packed rows are validated before their CEL is submitted; completed disc
reads can advance this validation during unchanged HOLD frames. Forward
playback validates only the deltas it will apply. A later window's full
checkpoint is validated separately before a seek can use it.

Page clocks are distinct: VGA-retrace fades, BIOS-compatible18-tick-per-second
timeouts, and the PIT IRQ animation clock. Original animation speed14 waits six
IRQ ticks per frame, not14 frames per second. Fade input is ignored, timeout
includes fade-in, and animation starts after fade-in. B1 remaps only background
indices through the original RGB6 palette; it does not dim text or set fade time.
Default page control is256; an explicit source5D0000 remains0. Selector2 persists
until another source3F command or scene reset: normal15-step outgoing fade,
full incoming palette and the original circle reveal, radii0..221 in74 VGA
retraces, including the two-byte right-edge wrap. The raw clear color is not
derived from B1 or an animation palette override.
Its8200-byte row mask/span workspace borrows139384..147584 of the existing
screen front; the8064-byte protected history tail is untouched. Static CEL
admission is sector-safe139264 bytes; actual maximum57268 rounds to57344.
Complete original startup, instructional, order, quit and ten ending scripts
share this path. The current host and stock native corpus checks all 15
animated pages (2,119 authored frames), including Bonus and the level outro.
NTSC, PAL1 and PAL2 passed exact RGB555, RGB6 fade/restore and seek probes,
5,475 scheduled 30 Hz presentations per region, the five independent
circle-mask hashes, and the Help/Order/Quit routes.

The NVRAM profile is160 bytes/version2, including seven button bindings,
detail and color settings. Four named campaign slots are72 bytes each.
CRC and range checks precede publication. A slot reload restarts the source
scene at its checkpoint, with fresh health/lives/ammo/events/time, while
retaining episode/difficulty/route/world counters and cheat provenance;
it is not an emulator snapshot. Old256-byte profiles are rejected.


## Sprite banks: MAINCHAR.000 + SPRITES.###

The native loader reads each bank's own count and merges records by slot ID.
MAINCHAR.000 has231 slots; the supplied SPRITES banks have231..254 slots.
Only SPRITES files carry the two count-sized draw-offset tables:

```
u16 count
[count u8 x-offset]   SPRITES only, x stored >> 2
[count u8 y-offset]   SPRITES only
records...
```

Every absent two-byte marker in the supplied40 source files is exactly FFFF.
The shared decoder consumes both bytes; it does not treat the filler as the
next record. Present records have this layout:

```
u16 width/4           actual width is this value << 2 (multiple of 4)
u16 height
u16 per-plane bytes   used by native allocation/reads; unused by this decoder
u16 maskOffset        relative to end of this 10-byte header
u16 count/format      masked pixel-section bytes >> 2; FFFF selects plain DRAM
masked (maskOffset != 0):
    height += 1
    at header_end + maskOffset:
        mask   width/4 * height bytes, 1bpp row-major-ish, 4 px/byte,
               LSB first
        pixels whose mask bit is0 are transparent (key254); where1, bytes are
        consumed skipping any equal to that key. Index255 remains opaque.
    after the record, stream continues at mask_start + maskSize +
    (pixelBytes<<2)
plain (maskOffset == 0):
    width*height scrambled bytes inline (no trailing jump)
    stream continues immediately
```

Scrambling: output byte `count` comes from stored offset
`(count >> 2) + (count & 3) * (length / 4)` — four interleaved planes.

SPEC has an explicit three-way native branch: fifth word0 selects plain DRAM,
FFFF selects four DRAM planes with one extra destination byte between them,
and1..FFFE selects masked VRAM. The FFFF path reads only the original third-word
byte count per plane; its extra byte is destination spacing, not source padding.
MAIN masked admission also depends on the SPEC draw-offset pair. Applying those
actual guards to all39 bank pairs gives a maximum per-plane cache end of F1ED,
below movement42's wrapped source domain starting FC10. Treating every nonzero
fifth word as masked produces a false cache-overflow diagnosis.

The guard/file audit covers1125 present records and8324 absent markers with no
classification mismatches or unconsumed bytes. It is static source accounting,
not an observed runtime high-water measurement:
`/mnt/tmp/omp/native-all-worlds-authenticated-cache-guards-audit.json`.

Verified: SPRITES.038+MAINCHAR.000 decode 217/239 slots cleanly with
sensible dimensions.

## LEVEL#.### levels (CD-release layout)

```
39-byte prologue: "DD\x1a" + name/padding
RLE grid      256x64 cells, column major: cell(x,y) = raw[y + x*64],
              2 bytes: [tile][bit7 bg | bits6:0 event id]
RLE transp.   256 bytes (unused)
RLE masks     2048 bytes: 8x8 1bpp block per tile, 4 tiles per row-set;
              bit (y*8+x) of byte (tile*8+y)... see jj1fmt
RLE paths     16 x 512 bytes: u16 point count then (dy s8, dx s8<<2)
RLE events    127 x 32 property records
RLE evnames   127 x 16
RLE anims     128 x 64 animation records
RLE animnames 128 x 16
metadata tail (CD release; shifted vs floppy original):
  153 bytes   block names + compression info (zeros)
  64 bytes    32 x u16 sound sample rates
  288 bytes   32 sound names: len byte + up to 8 chars
  music       len byte + name + pad, NUL terminated ("song0.psm")
  13 bytes    start cutscene scene name, NUL terminated
  13 bytes    end cutscene scene name
  ~39+ bytes  misc; gameplay fields located by anchor:
    u16 startX, u16 startY(+1), s16 jumpHeight ((v-0xFFFF)/2, -5 typical),
    u16 waterLevel(+17), u8 jazzAnimSpeed (119 typical)
  tail ends:  u8 levelNum^210, u8 worldNum^4, 4 x u16 enemy/item counts,
              len byte + 3 digit BLOCKS extension ("999" = use world num)
```

Event record fields (offsets within 32 bytes): difficulty 0, reflection
2, movement 4, leftAnim 5, rightAnim 6, magnitude 8, strength 9,
modifier 10, points 11, bullet 12, bulletPeriod 13, speed 15 (+1),
animSpeed 17 (+1), sound 21, multiA/B 22/23, pieceSize 24, pieces 25,
angle 26, finish/shoot anims 28-31.

## FONT*.0FN fonts

```
18 bytes  "Digital Dimensions"
u8 0x1A
u8 spaceWidth
u8 lineHeight
per glyph until EOF:
  u16 decodedLength
  if <= 4: empty glyph slot
  else RLE block of decodedLength bytes:
    u16 width, u16 height, width*height indices (0 = transparent)
```

Glyph order starts at ASCII 32 (space). FONT2.0FN has 117 glyphs.

## *.0SC scenes (screens/cutscenes)

```
18 bytes  "Digital Dimensions"
u8 0x1A
u32 dataOffsetsTablePos
u16 scriptItems
scriptItems x u32 script offsets
at dataOffsetsTablePos:
  u16 n; n+1 x u32 data item offsets
each item:
  u16 len
  if len == 'AN' (0x4E41): animation playlist block
  else u8 type:
    3..7: image: u16 width, u8|u16 height (type 3: u8), unsized RLE w*h
    other: palette (item start doubles as RLE size word)
```

STARTUP.0SC holds the animated title screen (320x200 base image plus
palette and full-frame animation blocks).

## Music and sound

- `SONG*.PSM`, `XM*.PSM`: Epic MegaGames PSM tracker modules
  (`PSM ` magic, "FILE" chunked container). All35 tracks render offline through
  libxmp. M3B1 starts with magic plus u32be sample rate 44100, channels 2 and
  canonical interleaved PCM byte count. Bytes 16 through 2047 are zero; planar
  DMA owners begin at offset 2048. Each packet contains at most4094 frames per lane:
  u16be frame count, signed16 big-endian PCM and one zero word iff the count is
  even. Each lane is four-byte aligned. An owner stores all its left packets,
  then all its right packets.
  A final1..63-frame packet shares an owner with a64-frame prefix split from the
  preceding4094-frame packet; that preceding owner becomes4030 frames. Tracks
  shorter than64 frames repeat complete canonical cycles inside one packet until
  the owner is at least64 frames. No audible padding or target PCM copy is used;
  the canonical header length remains unchanged. The logical payload excludes
  sector padding. The file ends at the first 2048-byte boundary at or after
  the logical payload end, with any remaining bytes zero. Older formats are
  rejected at runtime.
  The authored original-Opera dual-FIFO instrument consumes metadata without
  inserting PCM frames. Its positive project-owned FunctionID is0x4A5A5033;
  a zero ID is rejected by the original instrument loader. Four16KiB buffers
  retain the64KiB PCM reservation and4096-byte worker stack. Paired completion
  ownership prevents reuse until both real lane cues complete. Refill is a
  finite owner sweep so continuous completions cannot starve commands.
  The 35-track M3B1 album preserves every MUS3 payload byte. The offline
  `tools/musenc.py migrate-mus3` command verifies the original admitted
  manifest and all source, renderer and staged track identities before replacing
  the complete album. The MUS3 payloads match the retained MUS2 canonical PCM
  byte-for-byte when decoded.
  This preserves libxmp stereo, not bit-exact original MASI-driver PCM. Native
  startup, packet-boundary continuity and stop/restart remain qualification gates.
- `SOUNDS.00#` + level/bonus sound tables: original digitized effects,
  referenced by name and played at each scene slot's decoded rate.
  `sfx.bin` contains 25 clips: 152352 original signed PCM bytes plus
  32 DMA-padding bytes, with 109 scene binding tables (79 + 30).
  BEGIN2, HARP, JUMP3, EXPLO5, MISSILE and BOMB are absent in the
  supplied original containers; their explicit absent bindings do
  not authorize substituting synthesized sounds.
  JSFX v3 keeps the existing target-endian layouts and requires binding
  identities `(kind, number, world)` in strict increasing order. Adjacent
  validation rejects duplicates and unordered tables. `src/sfx_gen.h` records
  the exact sector-rounded arena extent emitted by `tools/jz_sfx.py`;
  the current 198656-byte bundle needs no 224-KiB reservation.
- Effects use the original four-slot ring. Stopped or absent voices explicitly
  mute their DSP gains so a held sample cannot remain audible. World sounds
  project through the current native camera; ordinary descriptor pan and spatial
  center retain the original asymmetric integer gains. Hurt/bird/continuous
  sounds select original level environment bindings, not invented replacements.

## Current SBK2 event sprite owners

One `eventsNNN/sprites.bin` (or explicit world/BLOCKS-suffixed directory)
holds the merged MAINCHAR+SPRITES original slot space in the SBK2 wire
described above. `tools/jz_convert.py:event_sprite_groups` retains every
present original member, including unreferenced sprites, and publishes exact
presence masks; absent0/0 slots include original blank records. The SBK2 header
explicitly binds the physical masked-cache owner from original load order.
Present source key254 is transparent,255 remains opaque, and masked-source
flags do not replace packet coverage. `src/pickup.c` reads/binds the bank
directly in its fixed336KiB final VRAM owner; required admission failures
are fatal, not a negative cache or per-sprite fallback.

Historical SBK1 evidence (**obsolete packed16 wire**, not current indexed-bank
qualification): independent decoding covered39 banks/9181 renderable slots,
including780 unreferenced sprites,7503168 positions,zero coverage/RGB15
mismatches;81777 opaque black and104 opaque magenta positions remained opaque.
The historical maximum was338032 bytes;79 EAN1/JAN1 tables/presence masks
were cross-checked. That evidence established RGB15 quantized equality only;
it must not be presented as current lossless source-index or native-run proof.

## Staged BND2 bonus owners and native palette stepping

`BONUS.000` is a 91-record sprite bank, with a planar-record boundary
at slot 51; it is not a tileset. A map's Pascal tileset name chooses
BONUSY, BONUS2..6 or CDBONUS1..3. Maps 27..29 reuse CDBONUS1.

```
BND2 header: "BND2", u16be count=30, u16be reserved=0
30 fixed records, 133384 bytes each:
  8 bytes: time, quota, start x/y (u16be)
  65536 bytes: tile grid
  65536 bytes: event map
  256 bytes: event properties
  2048 bytes: animation records
```

The 4001528-byte archive is read one record at a time into the
scene's final arrays, not into an archive-sized temporary. Each of
the nine `Jazz/Bonus/<tileset>/` owners contains 60 KiB of indexed floor
tiles, masks, and `dac.bin`: one byte naming the number of packed horizon
layers (1 or 2), then 768 original RGB6 component bytes. `bg0.cel` and,
where needed, `bg1.cel` have disjoint coverage. The five unmasked actors and
40 native font CELs are shared across tilesets (`Jazz/Bonus/s046..s090.cel`).
Their 32 PLUT words name original palette indices, not precomputed colors.
Contiguous groups borrow the aligned live DAC directly. Other groups
refresh only when a writer can affect them. Masked actors use BNH1 directly.
Floor tiles and masks borrow 64 KiB of the resident screen owner while the
bonus scene owns the display. One `LoadFileHere` reads `tiles.btb` directly
into that owner; no payload copying or relocation occurs. The exact BTB1
layout is checked before exposing views:

```
64-byte header: 16 u32be words
  magic="BTB1", version=1, total=65344, member_count=2
  type="TILE", offset=64, size=61440, alignment=4
  type="MASK", offset=61504, size=3840, alignment=4
  four reserved zero words
61440 bytes: original indexed tile pixels
3840 bytes: original collision masks
```

The sector-rounded read is 65536 bytes and fits the unchanged owner.
The views expire on bonus exit and are never freed separately. Offline
conversion validates native bytes and removes obsolete `tiles.bin` and
`masks.bin` only after the combined file has been written and checked.

Retail `FILE0001.EXE` 3:036a reads the tileset RGB6 table at DS:427c.
3:469c clears BASE, 3:46a7 copies the table to DS:6308, and 3:46c5 arms
31-step nonblocking black-to-table interpolation. Each admitted retrace at
3:53eb/53ee rotates BASE before 6:2b11 interpolates the full DAC. Its last
write is `floor(component * 248 / 256)`, **not** the endpoint; the routine
then copies the exact table to BASE. Once inactive, only 3:3e10..3e50 writes
the five 16-entry ramps starting at 112, 192, 208, 224, and 240. Those
therefore regain exact raw colors: there is no global brightness rescale.
Forward-copy aliasing gives a 15-step cycle. Disabling color animation
suppresses rotation, not the fade. Terminal win uses white and trap, quit
and replay sentinel use black (63 steps); expired time starts a 31-step black
fade at spin 30. Any remaining exit iterations run the distinct blocking
6:2a33 endpoint writer, without advancing the actors. Rendering never advances
either writer. `tools/tests/test_bonus_dac.py` compares every RGB555 entry to
an independent RGB6-array implementation through those transitions.
The rotating colors occur in floor tiles and ten background
positions, not in the required gem/player sprites.
The 96 displayed sky indices come from the quartets at retail 3:376d.
HUD glyph 88 is the blue gem-times symbol. The HUD places quota text at
0,0 and min:ss at 230,0; QUIT Y/N at 104,20
freezes simulation, while PAUSE at124 follows its native rising trajectory.
The sky occupies rows0..95 and the original background strip rows96..115.
Retail3:1e47..26db draws84 floor rows upward from199 through116; deriving
the extent from half the new screen height incorrectly overwrote the horizon.

Before the live Bonus DAC cutover, independent decoding passed 1236 checks over all 30 map records,
nine palettes/tilesets, 99 sprite CELs, nine backgrounds and two
overlays. Palette/floor/background stepping also ran on target.

## Original required-music exception is not a fallback

Unreachable debug `LEVEL3.020` (flat ID 47) names missing LEV0.PSM.
It is neither an episode entry nor the destination of any decoded
campaign route. Original FILE0001.EXE music-enabled loading treats
a missing module as fatal; the port does likewise. Motion/projectile
diagnostics inspect this debug scene's real assets without invoking
its scene music loader. This is not a successful normal level load.

Native executable authority for these audits:
`orig/Jazz/FILE0001.EXE`, SHA256
`928d2623282f7ddecb61946600dcdcc9e128beecb734233e8d38940992298078`.

## Verification limits

- STARTUP, instructional pages and all ten episode ending scripts use the shared
  native-clock scene player. The focused NTSC I/O cohort passed all13 animated
  pages and2103 source-frame fingerprints; this is not whole-application or PAL
  qualification.
- Planet stars now use the original indexed head/tail raster rather than
  line trails. RGB15 quantization, scene-local random seeds and adaptive
  DOS frame scheduling do not establish bit-exact screen/phase equality.
- Unknown metadata-tail fields are not claimed DOS-identical. Supplied maps do
  not select weather flag2; an invented weather effect is not a parity fix.
- Offline PSM rendering and source PCM byte audits prove asset
  provenance, not bit-exact original-driver audio.
- No physical 3DO hardware or full input-only ten-episode campaign
  completion is claimed by the emulator evidence.
