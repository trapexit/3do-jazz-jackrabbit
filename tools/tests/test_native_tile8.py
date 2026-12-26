"""Authored tile cache preserves packet identity and hazard-folded pixels."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

CHECK = r'''
#include <assert.h>
#include <string.h>
#include "native_tile8.h"

static NativeTile8 cache;
static u32 arena[NativeTile8_STORAGE_BYTES / 4];
static u32 raw[2][NativeTerrain_WORD_BYTES / 4];
static u32 wire[NativeTile8_SLOT_BYTES / sizeof(u32)];
static u8 coverage[NativeTerrain_MASK_BYTES];
static u8 ordinary_pixels[NativeTile8_WIDTH * NativeTile8_HEIGHT];
static u8 hazard_pixels[NativeTile8_WIDTH * NativeTile8_HEIGHT];
static u8 expected_pixels[NativeTile8_WIDTH * NativeTile8_HEIGHT];
static NativeTile8 g_PREFLIGHT_CONTROL;
static u32 g_PREFLIGHT_CONTROL_ARENA[NativeTile8_STORAGE_BYTES / sizeof(u32)];
static u8 g_PREFLIGHT_INVALID_MASK[NativeTile8_MASK_BYTES];

static void check_pixels(const NativeTile8Cel *cel, unsigned color)
{
    NativeTile8Layer layer;
    const u8 *row;
    unsigned count, length, at, mode;

    assert(cel->layer_count == 1);
    assert(native_tile8_layer(cel, 0, &layer) == NativeTile8Status_OK);
    assert(layer.group == (color >> 5));
    row = layer.rows;
    for (count = 0; count != 32; ++count) {
        unsigned pixels = 0;
        at = 2;
        while ((mode = row[at] >> 6) != 0) {
            length = (row[at++] & 63U) + 1U;
            pixels += length;
            assert(pixels <= 32);
            if (mode == 1) {
                while (length-- != 0)
                    assert(row[at++] == (color & 31));
            } else {
                assert(mode == 3 && row[at++] == (color & 31));
            }
        }
        assert(pixels == 32);
        row += 4 * ((((row[0] & 3U) << 8) | row[1]) + 2U);
    }
    assert(row == layer.rows + layer.rows_bytes);
}

static void set_pixel(NativeTerrainTile *tile, unsigned x, unsigned y,
                      unsigned covered, unsigned index)
{
    u32 *word_ptr = (u32 *)tile->words + y * NativeTile8_ROW_WORDS + x / 4U;
    u8 *bytes = (u8 *)word_ptr;
    unsigned shift = (x & 3U) * 4U;
    u32 word = NativeTerrain_WORD(word_ptr);

    word &= ~((u32)15U << shift);
    word &= ~((u32)15U << (16U + shift));
    word |= (u32)(index & 15U) << shift;
    word |= (u32)(index >> 4) << (16U + shift);
    bytes[0] = (u8)(word >> 24);
    bytes[1] = (u8)(word >> 16);
    bytes[2] = (u8)(word >> 8);
    bytes[3] = (u8)word;
    if (covered)
        ((u8 *)tile->coverage)[y * NativeTerrain_ROW_MASK_BYTES + x / 8U] |=
            (u8)(1U << (x & 7U));
    else
        ((u8 *)tile->coverage)[y * NativeTerrain_ROW_MASK_BYTES + x / 8U] &=
            (u8)~(1U << (x & 7U));
}

static void make_mixed(NativeTerrainTile *tile)
{
    unsigned x, y;

    memset(raw[0], 0, sizeof(raw[0]));
    memset(coverage, 0, sizeof(coverage));
    tile->words = raw[0];
    tile->coverage = coverage;
    for (y = 0; y != NativeTile8_HEIGHT; ++y) {
        for (x = 0; x != NativeTile8_WIDTH; ++x) {
            unsigned covered = ((x + y) % 3U) != 0U;
            unsigned index = covered ? ((x + y * 32U) % 127U) : 0U;
            set_pixel(tile, x, y, covered, index);
        }
    }
    set_pixel(tile, 0, 0, 1, 0);
    set_pixel(tile, 1, 0, 1, 31);
    set_pixel(tile, 2, 0, 1, 63);
    set_pixel(tile, 3, 0, 1, 95);
}

static void decode_pixels(const NativeTile8Cel *cel, u8 *pixels)
{
    unsigned layer_index;

    memset(pixels, 0xff, NativeTile8_WIDTH * NativeTile8_HEIGHT);
    for (layer_index = 0; layer_index != cel->layer_count; ++layer_index) {
        NativeTile8Layer layer;
        const u8 *row;
        unsigned y;

        assert(native_tile8_layer(cel, layer_index, &layer) == NativeTile8Status_OK);
        assert(layer.group < NativeTile8_GROUPS);
        row = layer.rows;
        for (y = 0; y != NativeTile8_HEIGHT; ++y) {
            unsigned row_bytes = ((((unsigned)(row[0] & 3U) << 8) | row[1]) + 2U) * 4U;
            unsigned at = 2;
            unsigned x = 0;
            unsigned mode;

            assert(row_bytes >= NativeTile8_ROW_MIN);
            while ((mode = row[at] >> 6) != 0) {
                unsigned length = (row[at++] & 63U) + 1U;
                unsigned value = 0;

                assert(x + length <= NativeTile8_WIDTH);
                if (mode == 3)
                    value = row[at++];
                while (length-- != 0) {
                    if (mode == 1)
                        value = row[at++];
                    if (mode != 2) {
                        unsigned at_pixel = y * NativeTile8_WIDTH + x;
                        assert(value < NativeTile8_VALUES);
                        assert(pixels[at_pixel] == 0xffU);
                        pixels[at_pixel] = (u8)(layer.group * NativeTile8_VALUES + value);
                    }
                    ++x;
                }
            }
            assert(at <= row_bytes);
            row += row_bytes;
        }
        assert(row == layer.rows + layer.rows_bytes);
    }
}

static
void
_check_same_layers(const NativeTile8Cel *expected_,
                   const NativeTile8Cel *actual_)
{
  u32 layer;

  assert(expected_->layer_count == actual_->layer_count);
  for(layer = 0U; layer < expected_->layer_count; layer++)
    {
      NativeTile8Layer expected;
      NativeTile8Layer actual;

      assert(native_tile8_layer(expected_, layer, &expected) == NativeTile8Status_OK);
      assert(native_tile8_layer(actual_, layer, &actual) == NativeTile8Status_OK);
      assert(actual.group == expected.group);
      assert(actual.rows_bytes == expected.rows_bytes);
      assert(memcmp(actual.rows, expected.rows, expected.rows_bytes) == 0);
    }
}


static void check_cached_rows(const NativeTerrainTile *tile, const NativeTile8Cel *cached)
{
    NativeTile8Cel encoded;

    assert(native_tile8_encode(tile, wire, sizeof(wire), &encoded) == NativeTile8Status_OK);
    _check_same_layers(&encoded, cached);
}


static
void
_make_over_limit(NativeTerrainTile *tile_)
{
  u32 x;
  u32 y;

  for(y = 0U; y < NativeTile8_HEIGHT; y++)
    {
      for(x = 0U; x < NativeTile8_WIDTH; x++)
        set_pixel(tile_, x, y, 1U, ((x & (NativeTile8_GROUPS - 1U)) * NativeTile8_VALUES));
    }
}


static void check_over_limit(NativeTerrainTile *tile)
{
    NativeTile8Cel encoded, untouched;
    NativeTile8Key key;

    make_mixed(tile);
    _make_over_limit(tile);
    assert(native_tile8_key_source(&key, 250, 11) == NativeTile8Status_OK);
    memset(&encoded, 0, sizeof(encoded));
    memcpy(&untouched, &encoded, sizeof(encoded));
    assert(native_tile8_encode(tile, wire, sizeof(wire), &encoded) == NativeTile8Status_CAPACITY);
    assert(native_tile8_get(&cache, &key, tile, &encoded) == NativeTile8Status_CAPACITY);
    assert(memcmp(&encoded, &untouched, sizeof(encoded)) == 0);
    assert(native_tile8_lookup(&cache, &key, &encoded) == NativeTile8Status_ABSENT);
}


static void check_hazard_differential(const NativeTile8Cel *ordinary,
                                      const NativeTile8Cel *hazard)
{
    unsigned n;

    decode_pixels(ordinary, ordinary_pixels);
    decode_pixels(hazard, hazard_pixels);
    for (n = 0; n != NativeTile8_WIDTH * NativeTile8_HEIGHT; ++n) {
        expected_pixels[n] = ordinary_pixels[n] == 0xffU ? 31U : ordinary_pixels[n];
        assert(hazard_pixels[n] == expected_pixels[n]);
    }
    assert(ordinary_pixels[6] == 0xffU);
    assert(hazard_pixels[0] == 0U);
    assert(hazard_pixels[1] == 31U);
    assert(hazard_pixels[2] == 63U);
    assert(hazard_pixels[3] == 95U);
    assert(hazard_pixels[6] == 31U);
}

static void check_preflight_pressure(const NativeTerrainTile *tile, int fill_slots)
{
    NativeTile8Key key;
    NativeTile8Cel expected, hit;
    u32 generation, byte_slots, retain;

    assert(native_tile8_bind(&cache, arena, sizeof(arena)) == NativeTile8Status_OK);
    assert(native_tile8_key_raster(&key, tile, 1U) == NativeTile8Status_OK);
    assert(native_tile8_get(&g_PREFLIGHT_CONTROL, &key, tile, &expected) == NativeTile8Status_OK);
    byte_slots = ((sizeof(arena) - NativeTile8_SLOT_BYTES) / expected.bytes);
    assert(fill_slots ? (byte_slots > NativeTile8_SLOTS) : (byte_slots < NativeTile8_SLOTS));
    retain = fill_slots ? NativeTile8_SLOTS : byte_slots;
    assert(retain != 0U);
    for (generation = 1U; generation <= retain; ++generation)
        assert(native_tile8_preflight(&cache, tile, generation, 0, 1) == NativeTile8Status_OK);

    assert(native_tile8_preflight(&cache, tile, generation, 0, 1) == NativeTile8Status_ABSENT);
    assert(native_tile8_key_raster(&key, tile, generation) == NativeTile8Status_OK);
    assert(native_tile8_lookup(&cache, &key, &hit) == NativeTile8Status_ABSENT);
    for (generation = 1U; generation <= retain; ++generation) {
        assert(native_tile8_key_raster(&key, tile, generation) == NativeTile8Status_OK);
        assert(native_tile8_lookup(&cache, &key, &hit) == NativeTile8Status_OK);
        _check_same_layers(&expected, &hit);
    }
}


static void check_preflight(void)
{
    NativeTerrainTile mixed, other;
    NativeTile8Key hazard, invalid;
    NativeTile8Cel expected, hit;

    assert(native_tile8_bind(&cache, arena, sizeof(arena)) == NativeTile8Status_OK);
    assert(native_tile8_bind(&g_PREFLIGHT_CONTROL, g_PREFLIGHT_CONTROL_ARENA,
                            sizeof(g_PREFLIGHT_CONTROL_ARENA)) == NativeTile8Status_OK);
    make_mixed(&mixed);
    assert(native_tile8_key_raster(&hazard, &mixed, 1U) == NativeTile8Status_OK);
    assert(native_tile8_key_hazard(&hazard) == NativeTile8Status_OK);
    assert(native_tile8_get_hazard(&g_PREFLIGHT_CONTROL, &hazard, &mixed, &expected) ==
           NativeTile8Status_OK);
    assert(native_tile8_preflight(&cache, &mixed, 1U, 1, 0) == NativeTile8Status_OK);
    assert(native_tile8_lookup(&cache, &hazard, &hit) == NativeTile8Status_ABSENT);
    assert(native_tile8_preflight(&cache, &mixed, 1U, 1, 1) == NativeTile8Status_OK);
    assert(native_tile8_lookup(&cache, &hazard, &hit) == NativeTile8Status_OK);
    _check_same_layers(&expected, &hit);

    other.words = raw[1];
    other.coverage = g_PREFLIGHT_INVALID_MASK;
    memset(raw[1], 0, sizeof(raw[1]));
    set_pixel(&other, 0U, 0U, 0U, 5U);
    assert(native_tile8_key_raster(&invalid, &other, 1U) == NativeTile8Status_OK);
    assert(native_tile8_preflight(&cache, &other, 1U, 0, 0) == NativeTile8Status_FORMAT);
    _make_over_limit(&other);
    assert(native_tile8_preflight(&cache, &other, 1U, 0, 1) == NativeTile8Status_CAPACITY);
    assert(native_tile8_lookup(&cache, &invalid, &hit) == NativeTile8Status_ABSENT);
    assert(native_tile8_lookup(&cache, &hazard, &hit) == NativeTile8Status_OK);
    _check_same_layers(&expected, &hit);
    check_preflight_pressure(&mixed, 0);

    memset(raw[1], 0x66, sizeof(raw[1]));
    other.coverage = NULL;
    check_preflight_pressure(&other, 1);
}

int main(void)
{
    const NativeTerrainTile tile = {raw[0], 0};
    const NativeTerrainTile replacement = {raw[1], 0};
    NativeTerrainTile mixed = {raw[0], coverage};
    NativeTile8Key older, newer, source;
    NativeTile8Key ordinary_key, hazard_key, all_key, high;
    NativeTile8Cel old_cel, new_cel, hit;
    NativeTile8Cel ordinary_cel, hazard_cel;

    /* BE32 quartets: HIGH4 then LOW4. Repeated byte is host-independent. */
    memset(raw[0], 0x33, sizeof(raw[0]));
    memset(raw[1], 0x66, sizeof(raw[1]));
    assert(native_tile8_bind(&cache, arena, sizeof(arena)) == NativeTile8Status_OK);
    assert(native_tile8_key_raster(&older, &tile, 1) == NativeTile8Status_OK);
    assert(native_tile8_key_raster(&newer, &tile, 2) == NativeTile8Status_OK);
    assert(native_tile8_get(&cache, &older, &tile, &old_cel) == NativeTile8Status_OK);
    assert(native_tile8_get(&cache, &newer, &tile, &new_cel) == NativeTile8Status_OK);
    assert(old_cel.member != new_cel.member);
    assert(native_tile8_lookup(&cache, &older, &hit) == NativeTile8Status_OK);
    assert(hit.member == old_cel.member);
    assert(native_tile8_invalidate_key(&cache, &newer) == NativeTile8Status_OK);
    assert(native_tile8_lookup(&cache, &newer, &hit) == NativeTile8Status_ABSENT);
    assert(native_tile8_get(&cache, &older, &tile, &hit) == NativeTile8Status_OK);
    assert(hit.member == old_cel.member);
    check_pixels(&hit, 0x33);

    assert(native_tile8_key_source(&source, 21, 2) == NativeTile8Status_OK);
    assert(native_tile8_get(&cache, &source, &tile, &hit) == NativeTile8Status_OK);
    check_pixels(&hit, 0x33);
    assert(native_tile8_get(&cache, &source, &replacement, &hit) == NativeTile8Status_OK);
    check_pixels(&hit, 0x66);
    assert(native_tile8_invalidate_generation(&cache, 2) == NativeTile8Status_OK);
    assert(native_tile8_lookup(&cache, &older, &hit) == NativeTile8Status_ABSENT);
    assert(native_tile8_lookup(&cache, &source, &hit) == NativeTile8Status_OK);
    check_pixels(&hit, 0x66);

    make_mixed(&mixed);
    assert(native_tile8_key_raster(&ordinary_key, &mixed, 7) == NativeTile8Status_OK);
    hazard_key = ordinary_key;
    assert(native_tile8_key_hazard(&hazard_key) == NativeTile8Status_OK);
    assert(hazard_key.kind == ordinary_key.kind);
    assert(hazard_key.identity == ordinary_key.identity);
    assert(hazard_key.generation ==
           (ordinary_key.generation | (u32)NativeTile8_HAZARD_GENERATION));
    assert(hazard_key.generation != 0U);
    assert(native_tile8_get(&cache, &ordinary_key, &mixed, &ordinary_cel) ==
           NativeTile8Status_OK);
    assert(native_tile8_get_hazard(&cache, &hazard_key, &mixed, &hazard_cel) ==
           NativeTile8Status_OK);
    assert(ordinary_cel.member != hazard_cel.member);
    assert(hazard_cel.key.generation == hazard_key.generation);
    assert(cache.entries[ordinary_cel.slot].words == mixed.words);
    assert(cache.entries[ordinary_cel.slot].coverage == mixed.coverage);
    assert(cache.entries[hazard_cel.slot].words == mixed.words);
    assert(cache.entries[hazard_cel.slot].coverage == mixed.coverage);
    check_hazard_differential(&ordinary_cel, &hazard_cel);
    check_cached_rows(&mixed, &ordinary_cel);

    assert(native_tile8_lookup(&cache, &ordinary_key, &hit) == NativeTile8Status_OK);
    assert(hit.member == ordinary_cel.member);
    assert(native_tile8_lookup(&cache, &hazard_key, &hit) == NativeTile8Status_OK);
    assert(hit.member == hazard_cel.member);
    assert(native_tile8_get_hazard(&cache, &ordinary_key, &mixed, &hit) ==
           NativeTile8Status_ARG);
    assert(native_tile8_get_hazard(&cache, &hazard_key, &mixed, 0) ==
           NativeTile8Status_ARG);
    assert(native_tile8_key_hazard(&hazard_key) == NativeTile8Status_ARG);
    assert(native_tile8_key_hazard(0) == NativeTile8Status_ARG);
    high = ordinary_key;
    high.generation |= (u32)NativeTile8_HAZARD_GENERATION;
    assert(native_tile8_key_hazard(&high) == NativeTile8Status_ARG);

    assert(native_tile8_key_source(&all_key, 200, 8) == NativeTile8Status_OK);
    hazard_key = all_key;
    assert(native_tile8_key_hazard(&hazard_key) == NativeTile8Status_OK);
    assert(native_tile8_get(&cache, &all_key, 0, &ordinary_cel) == NativeTile8Status_OK);
    assert(native_tile8_get_hazard(&cache, &hazard_key, 0, &hazard_cel) ==
           NativeTile8Status_OK);
    assert(ordinary_cel.layer_count == 0U);
    assert(hazard_cel.layer_count == 0U);

    make_mixed(&mixed);
    set_pixel(&mixed, 0, 0, 0, 5);
    assert(native_tile8_key_raster(&ordinary_key, &mixed, 9) == NativeTile8Status_OK);
    hazard_key = ordinary_key;
    assert(native_tile8_key_hazard(&hazard_key) == NativeTile8Status_OK);
    assert(native_tile8_get(&cache, &ordinary_key, &mixed, &hit) ==
           NativeTile8Status_FORMAT);
    assert(native_tile8_get_hazard(&cache, &hazard_key, &mixed, &hit) ==
           NativeTile8Status_FORMAT);

    make_mixed(&mixed);
    set_pixel(&mixed, 0, 0, 1, 127);
    assert(native_tile8_key_raster(&ordinary_key, &mixed, 10) == NativeTile8Status_OK);
    hazard_key = ordinary_key;
    assert(native_tile8_key_hazard(&hazard_key) == NativeTile8Status_OK);
    assert(native_tile8_get(&cache, &ordinary_key, &mixed, &hit) ==
           NativeTile8Status_FORMAT);
    assert(native_tile8_get_hazard(&cache, &hazard_key, &mixed, &hit) ==
           NativeTile8Status_FORMAT);
    check_over_limit(&mixed);
    check_preflight();
    return 0;
}
'''


class NativeTile8Tests(unittest.TestCase):
    def test_colliding_generations_and_source_rebinding(self):
        (ROOT / 'tmp').mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=ROOT / 'tmp', prefix='tile8-') as name:
            work = Path(name)
            (work / 'types.h').write_text('#include <stdint.h>\n'
                                          'typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;\n')
            fixture = work / 'check.c'
            exe = work / 'check'
            fixture.write_text(CHECK)
            subprocess.run(['cc', '-std=gnu89', '-O2', '-no-pie', '-fno-pie',
                            '-Wall', '-Wextra', '-Werror', '-Wno-pointer-to-int-cast',
                            '-I', work, '-I', ROOT / 'src', ROOT / 'src/native_tile8.c',
                            fixture, '-o', exe], check=True)
            subprocess.run([exe], check=True)
