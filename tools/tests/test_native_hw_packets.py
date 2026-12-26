"""Host tests for native terrain plans and their coded 8-bit CEL output."""
import ctypes
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import textwrap
import unittest

ROOT = Path(__file__).resolve().parents[2]
CANDIDATE = (ROOT / os.environ.get('PROBE', 'src/native_hw.c')).resolve()
OK = 0
GRAPHICS = 2
FLUSH_ERROR = -77
BATCH_CAPACITY = 16
MAX_BATCH_DRAWS = 48


class PlanFixtureDraw(ctypes.Structure):
    _fields_ = [
        ('rows', ctypes.c_void_p), ('bytes', ctypes.c_uint32),
        ('height', ctypes.c_uint32), ('column', ctypes.c_uint32),
        ('row', ctypes.c_uint32), ('pass_', ctypes.c_uint32),
    ]


class PlanFixtureResult(ctypes.Structure):
    _fields_ = [
        ('status', ctypes.c_uint32), ('count', ctypes.c_uint32),
        ('open', ctypes.c_uint32 * 96),
        ('draws', PlanFixtureDraw * 320),
    ]


class BatchDraw(ctypes.Structure):
    _fields_ = [
        ('source', ctypes.c_uint32), ('x', ctypes.c_int32), ('y', ctypes.c_int32),
        ('height', ctypes.c_uint32), ('color', ctypes.c_uint32),
    ]


class BatchResult(ctypes.Structure):
    _fields_ = [
        ('status', ctypes.c_uint32), ('error', ctypes.c_int32),
        ('count', ctypes.c_uint32), ('flushes', ctypes.c_uint32),
        ('batch_ends', ctypes.c_uint32 * 4), ('draws', BatchDraw * MAX_BATCH_DRAWS),
    ]


class PairPaint(ctypes.Structure):
    _fields_ = [('rows', ctypes.c_void_p), ('bytes', ctypes.c_uint32),
                ('plut', ctypes.c_uint16 * 32)]


def read_bits(row, bit, count):
    value = 0
    for _ in range(count):
        value = (value << 1) | ((row[bit // 8] >> (7 - bit % 8)) & 1)
        bit += 1
    return value, bit


def decode_tile8_layer(raw):
    rows = []
    offset = 0
    for _ in range(32):
        if offset + 8 > len(raw):
            raise AssertionError('truncated tile8 row')
        row_bytes = ((((raw[offset] & 3) << 8) | raw[offset + 1]) + 2) * 4
        if row_bytes < 8 or offset + row_bytes > len(raw):
            raise AssertionError('invalid tile8 row extent')
        row = raw[offset:offset + row_bytes]
        bit = 16
        pixels = []
        while len(pixels) < 32:
            header, bit = read_bits(row, bit, 8)
            kind = header >> 6
            if kind == 0:
                pixels.extend([None] * (32 - len(pixels)))
                break
            count = (header & 63) + 1
            if count > 32 - len(pixels):
                raise AssertionError('tile8 packet exceeds CCB width')
            if kind == 2:
                pixels.extend([None] * count)
            elif kind == 3:
                value, bit = read_bits(row, bit, 8)
                pixels.extend([value] * count)
            else:
                for _ in range(count):
                    value, bit = read_bits(row, bit, 8)
                    pixels.append(value)
        rows.append(pixels)
        offset += row_bytes
    if offset != len(raw):
        raise AssertionError('tile8 layer has trailing storage')
    return rows


def plan_pixels(draws, column, row=0):
    selected = [draw for draw in draws
                if draw.column == column and draw.row == row]
    pixels = [None] * 1024
    for draw in sorted(selected, key=lambda item: item.pass_):
        group = 0 if draw.pass_ == 0 else draw.pass_ - 1
        decoded = decode_tile8_layer(ctypes.string_at(draw.rows, draw.bytes))
        for y, decoded_row in enumerate(decoded):
            for x, value in enumerate(decoded_row):
                if value is not None:
                    pixels[y * 32 + x] = group * 32 + value
    return pixels


class NativeHwTerrainPlanTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cc = shutil.which('cc') or shutil.which('gcc')
        if cc is None:
            raise unittest.SkipTest('a host C compiler is required')
        scratch = ROOT / 'tmp'
        scratch.mkdir(exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix='native-hw-packets-', dir=scratch)
        cls.addClassCleanup(cls.temp.cleanup)
        work = Path(cls.temp.name)
        sdk = Path(os.environ.get('TDO_DEVKIT_PATH') or
                    (ROOT / '.devkit-path').read_text().strip()).resolve()
        headers = work / 'sdk3do'
        shutil.copytree(sdk / 'include/3do', headers)
        # ARM long is 32-bit; host long is 64-bit. Keep ctypes and C ABI equal.
        (headers / 'types_ints.h').write_text(
            (headers / 'types_ints.h').read_text()
            .replace('signed long', 'signed int')
            .replace('unsigned long', 'unsigned int'))
        (work / 'fixture.c').write_text(textwrap.dedent(f'''\
            #include "native_hw.h"

            #include "stddef.h"
            #include "stdint.h"
            #include "string.h"

            #include {json.dumps(str(ROOT / 'src/native_tile8.c'))}
            #include {json.dumps(str(ROOT / 'src/native_terrain.c'))}
            #include {json.dumps(str(CANDIDATE))}
            typedef struct PlanFixtureDraw
              {{
                const u8 *rows;
                u32 bytes;
                u32 height;
                u32 column;
                u32 row;
                u32 pass;
              }} PlanFixtureDraw;

            typedef struct PlanFixtureResult
              {{
                u32 status;
                u32 count;
                u32 open[NativeHw_PLAN_ROWS * NativeHw_PLAN_COLUMNS];
                PlanFixtureDraw draws[NativeHw_PLAN_SINGLES];
              }} PlanFixtureResult;

            enum
              {{
                PLAN_DATA_OFFSET = 528,
                PLAN_BANK_BYTES = (PLAN_DATA_OFFSET + NativeTerrain_WORD_BYTES +
                                   NativeTerrain_MASK_BYTES)
              }};

            static NativeHw g_PLAN_HW;
            static NativeTerrainBank g_PLAN_BANK;
            static u32 g_PLAN_ARENA[NativeTile8_STORAGE_BYTES / 4U];
            static union
              {{
                u32 alignment;
                u8 bytes[PLAN_BANK_BYTES];
              }} g_PLAN_BYTES;

            static void _fixture_plan_put16(u8 *out, u32 value)
            {{
              out[0] = (u8)(value >> 8);
              out[1] = (u8)value;
            }}

            static void _fixture_plan_pixel(u8 *words, u8 *coverage,
                                            u32 x, u32 y, u32 covered, u32 index)
            {{
              u8 *bytes = words + ((y * NativeTerrain_ROW_WORDS + x / 4U) * 4U);
              u32 shift = ((x & 3U) * 4U);
              u32 word = (((u32)bytes[0] << 24) | ((u32)bytes[1] << 16) |
                          ((u32)bytes[2] << 8) | bytes[3]);

              word &= ~((u32)15U << shift);
              word &= ~((u32)15U << (16U + shift));
              word |= ((index & 15U) << shift);
              word |= ((index >> 4) << (16U + shift));
              bytes[0] = (u8)(word >> 24);
              bytes[1] = (u8)(word >> 16);
              bytes[2] = (u8)(word >> 8);
              bytes[3] = (u8)word;
              if(covered != 0U)
                coverage[(y * NativeTerrain_ROW_MASK_BYTES) + (x / 8U)] |=
                  (u8)(1U << (x & 7U));
            }}

            static void _fixture_plan_prepare(void)
            {{
              u8 *words = g_PLAN_BYTES.bytes + PLAN_DATA_OFFSET;
              u8 *coverage = words + NativeTerrain_WORD_BYTES;
              u8 *solid = (u8 *)g_PLAN_HW.solid31_rows;
              u32 x;
              u32 y;

              memset(&g_PLAN_HW, 0, sizeof(g_PLAN_HW));
              memset(&g_PLAN_BANK, 0, sizeof(g_PLAN_BANK));
              memset(&g_PLAN_BYTES, 0, sizeof(g_PLAN_BYTES));
              memset(solid, 0, NativeTile8_HEIGHT * NativeTile8_ROW_MIN);
              _fixture_plan_put16(g_PLAN_BYTES.bytes + 16U + (2U * 2U), 0xfffeU);
              _fixture_plan_put16(g_PLAN_BYTES.bytes + 16U + (3U * 2U), 0xffffU);
              g_PLAN_BANK.bytes = g_PLAN_BYTES.bytes;
              g_PLAN_BANK.size = PLAN_BANK_BYTES;
              g_PLAN_BANK.generation = 1U;
              g_PLAN_BANK.entry_count = 1U;
              for(y = 0U; y < NativeTile8_HEIGHT; y++)
                {{
                  solid[(y * NativeTile8_ROW_MIN) + 2U] = 0xdfU;
                  solid[(y * NativeTile8_ROW_MIN) + 3U] = 31U;
                  for(x = 0U; x < NativeTile8_WIDTH; x++)
                    {{
                      u32 covered = (((x + y) % 3U) != 0U);
                      u32 index = covered ? ((x + (y * 32U)) % 127U) : 0U;
                      _fixture_plan_pixel(words, coverage, x, y, covered, index);
                    }}
                }}
              _fixture_plan_pixel(words, coverage, 0U, 0U, 1U, 0U);
              _fixture_plan_pixel(words, coverage, 1U, 0U, 1U, 31U);
              _fixture_plan_pixel(words, coverage, 2U, 0U, 1U, 63U);
              _fixture_plan_pixel(words, coverage, 3U, 0U, 1U, 95U);
            }}


            static
            int
            _fixture_plan_fill_arena(NativeHw              *hw_,
                                     const NativeTerrainBank *bank_)
            {{
              NativeTerrainTile raster;
              NativeTile8Key key;
              NativeTile8Cel cel;
              NativeTile8 *cache = &hw_->tiles;

              if(!native_terrain_get(bank_, 0U, &raster))
                return 0;
              if(native_tile8_key_raster(&key, &raster, hw_->terrain_generation) !=
                 NativeTile8Status_OK)
                return 0;
              if(native_tile8_get(cache, &key, &raster, &cel) != NativeTile8Status_OK)
                return 0;

              // Preserve the ordinary hit at offset zero, but leave no append
              // space for the hazard variant that will replace its bytes.
              cache->arena_used = ((cache->bytes - (u32)NativeTile8_SLOT_BYTES) & ~3U);
              return 1;
            }}


            __attribute__((visibility("default")))
            void
            fixture_plan(PlanFixtureResult *result_,
                         const u32         *keys_,
                         u32                count_,
                         u32                columns_,
                         u32                rows_,
                         u32                fill_arena_)
            {{
              u32 index;

              memset(result_, 0, sizeof(*result_));
              if((keys_ == NULL) || (columns_ == 0U) || (rows_ == 0U) ||
                 (count_ > (NativeHw_PLAN_ROWS * NativeHw_PLAN_COLUMNS)) ||
                 (count_ != (columns_ * rows_)))
                {{
                  result_->status = 2U;
                  return;
                }}
              _fixture_plan_prepare();
              if(native_tile8_bind(&g_PLAN_HW.tiles, g_PLAN_ARENA,
                                   sizeof(g_PLAN_ARENA)) != NativeTile8Status_OK)
                {{
                  result_->status = 3U;
                  return;
                }}
              g_PLAN_HW.terrain_generation = 1U;
              if((fill_arena_ != 0U) && !_fixture_plan_fill_arena(&g_PLAN_HW, &g_PLAN_BANK))
                {{
                  result_->status = 3U;
                  return;
                }}

              g_PLAN_HW.plan_columns = columns_;
              g_PLAN_HW.plan_rows = rows_;
              for(index = 0U; index < count_; index++)
                g_PLAN_HW.plan_cells[index] = keys_[index];
              result_->status = _hw_rebuild_plan(&g_PLAN_HW, &g_PLAN_BANK) ? 0U : 1U;
              if(result_->status != 0U)
                return;
              result_->count = g_PLAN_HW.plan_single_count;
              for(index = 0U; index < result_->count; index++)
                {{
                  const NativeHwTileDraw *draw = &g_PLAN_HW.plan_singles[index];

                  result_->draws[index].rows = draw->rows;
                  result_->draws[index].bytes = draw->bytes;
                  result_->draws[index].height = draw->height;
                  result_->draws[index].column = draw->column;
                  result_->draws[index].row = draw->row;
                  result_->draws[index].pass = draw->pass;
                }}

              for(index = 0U; index < count_; index++)
                result_->open[index] = g_PLAN_HW.plan_cell_open[index];
            }}

            __attribute__((visibility("default")))
            u32
            fixture_mixed_capacity(u32 capacity_, u32 layers_, s32 water_, int visible_)
            {{
              static NativeHw hw;
              HwViewPass pass;
              u32 index;

              if(layers_ > NativeHw_MAX_TILE_LAYERS)
                return 99U;
              memset(&hw, 0, sizeof(hw));
              memset(&pass, 0, sizeof(pass));
              hw.terrain_capacity = capacity_;
              hw.plan_layers = layers_;
              pass.origin_y = ((visible_ != 0) ? 0 : GAME_VIEW_H);
              for(index = 0U; index < layers_; index++)
                {{
                  hw.tile_order[index] = (u16)index;
                  hw.tile_draws[index].row = 0U;
                  hw.tile_draws[index].height = NativeTile8_HEIGHT;
                }}
              return (u32)_hw_mixed_capacity(&hw, &pass, water_);
            }}


            enum
              {{
                BatchFixture_CAPACITY = {BATCH_CAPACITY},
                BatchFixture_MAX_DRAWS = {MAX_BATCH_DRAWS},
                BatchFixture_MAX_FLUSHES = 4,
                BatchFixture_FLUSH_ERROR = {FLUSH_ERROR},
                BatchFixture_BAD_CCB = -78,
                BatchFixture_ORIGIN_X = -11,
                BatchFixture_ORIGIN_Y = -7,
                BatchFixture_REPLAY_X = 6,
                BatchFixture_REPLAY_Y = 3,
                BatchFixture_CLIP_TOP = 22,
                BatchFixture_CLIP_BOTTOM = 89,
                BatchFixture_SAMPLE = 3,
                BatchFixture_RUN32 = 0xdf,
                BatchFixture_PALETTE_A = 0x0800,
                BatchFixture_PALETTE_B = 0x2400,
                BatchFixture_PALETTE_WORDS = (NativeTile8_GROUPS * NativeTile8_VALUES),
                BatchFixture_SOURCE_WORDS = ((NativeTile8_HEIGHT * NativeTile8_ROW_MIN) / 4)
              }};

            typedef struct BatchTile
            {{
              u32 column;
              u32 row;
              u32 height;
              u32 pass;
            }} BatchTile;

            typedef struct BatchDraw
            {{
              u32 source;
              s32 x;
              s32 y;
              u32 height;
              u32 color;
            }} BatchDraw;

            typedef struct BatchResult
            {{
              u32 status;
              Err error;
              u32 count;
              u32 flushes;
              u32 batch_ends[BatchFixture_MAX_FLUSHES];
              BatchDraw draws[BatchFixture_MAX_DRAWS];
            }} BatchResult;

            typedef struct BatchRegisters
            {{
              s32 size[4];
              s32 perspective[2];
              u32 pixc;
              const u16 *plut;
            }} BatchRegisters;

            static CCB g_BATCH_CELS[BatchFixture_CAPACITY];
            static u32 g_BATCH_SOURCES[BatchFixture_MAX_DRAWS][BatchFixture_SOURCE_WORDS];
            static u16 g_BATCH_PALETTES[2][BatchFixture_PALETTE_WORDS];
            static BatchResult *g_BATCH_RESULT;
            static u32 g_BATCH_FAIL_FLUSH;

            typedef struct PairPaint
            {{
              const u8 *rows;
              u32 bytes;
              u16 plut[NativeTile8_VALUES];
            }} PairPaint;

            static PairPaint *g_PAIR_PAINTS;
            static NativeHwAux g_PAIR_AUX;

            static
            Err
            _fixture_pair_submission(CCB *cel_)
            {{
              const u16 *plut = NULL;
              u32 i;

              for(i = 0U; i < NativeTile8_MAX_LAYERS; i++)
                {{
                  if((cel_->ccb_Flags & CCB_LDPLUT) != 0U)
                    plut = (const u16 *)cel_->ccb_PLUTPtr;
                  if(plut == NULL)
                    return BatchFixture_BAD_CCB;
                  g_PAIR_PAINTS[i].rows = (const u8 *)cel_->ccb_SourcePtr;
                  memcpy(g_PAIR_PAINTS[i].plut, plut, sizeof(g_PAIR_PAINTS[i].plut));
                  if((cel_->ccb_Flags & CCB_LAST) != 0U)
                    return 0;
                  cel_ = cel_->ccb_NextPtr;
                }}

              return BatchFixture_BAD_CCB;
            }}

            static
            int
            _fixture_batch_is_palette(const u16 *plut_)
            {{
              u32 group;

              for(group = 0U; group < NativeTile8_GROUPS; group++)
                {{
                  u32 offset = (group * NativeTile8_VALUES);

                  if((plut_ == &g_BATCH_PALETTES[0][offset]) ||
                     (plut_ == &g_BATCH_PALETTES[1][offset]))
                    return 1;
                }}

              return 0;
            }}


            static
            u32
            _fixture_batch_read_registers(BatchRegisters *regs_, const CCB *cel_)
            {{
              const u8 *word = ((const u8 *)cel_ + offsetof(CCB, ccb_HDX));
              u32 flags = cel_->ccb_Flags;
              u32 pre0;

              // Only the header contains host-width pointers. Decode the
              // following command words by load flags, not SDK member names.
              if((flags & CCB_LDSIZE) != 0U)
                {{
                  memcpy(regs_->size, word, sizeof(regs_->size));
                  word += sizeof(regs_->size);
                }}

              if((flags & CCB_LDPRS) != 0U)
                {{
                  memcpy(regs_->perspective, word, sizeof(regs_->perspective));
                  word += sizeof(regs_->perspective);
                }}

              if((flags & CCB_LDPPMP) != 0U)
                {{
                  memcpy(&regs_->pixc, word, sizeof(regs_->pixc));
                  word += sizeof(regs_->pixc);
                }}

              if((flags & CCB_LDPLUT) != 0U)
                regs_->plut = (const u16 *)cel_->ccb_PLUTPtr;
              memcpy(&pre0, word, sizeof(pre0));
              return pre0;
            }}


            static
            int
            _fixture_batch_record(BatchDraw *draw_, BatchRegisters *regs_, const CCB *cel_)
            {{
              const u8 *source = (const u8 *)cel_->ccb_SourcePtr;
              uintptr_t offset = ((uintptr_t)source - (uintptr_t)g_BATCH_SOURCES);
              u32 required = (CCB_NPABS | CCB_SPABS | CCB_PPABS | CCB_YOXY |
                              CCB_PACKED | CCB_CCBPRE);
              u32 pre0;

              if(((cel_->ccb_Flags & (required | CCB_SKIP)) != required) ||
                 (offset >= sizeof(g_BATCH_SOURCES)) ||
                 ((offset % sizeof(g_BATCH_SOURCES[0])) != 0U))
                return 0;
              pre0 = _fixture_batch_read_registers(regs_, cel_);
              if(((pre0 & ~PRE0_VCNT_MASK) != PRE0_BPP_8) ||
                 (regs_->size[0] != NativeTile8_CCB_HDX) || (regs_->size[1] != 0) ||
                 (regs_->size[2] != 0) || (regs_->size[3] != NativeTile8_CCB_VDY) ||
                 (regs_->perspective[0] != 0) || (regs_->perspective[1] != 0) ||
                 (regs_->pixc != NativeTile8_CCB_PIXC) || (!_fixture_batch_is_palette(regs_->plut)))
                return 0;
              draw_->source = (u32)(offset / sizeof(g_BATCH_SOURCES[0]));
              draw_->x = cel_->ccb_XPos;
              draw_->y = cel_->ccb_YPos;
              draw_->height = (((pre0 & PRE0_VCNT_MASK) >> PRE0_VCNT_SHIFT) + PRE0_VCNT_PREFETCH);
              draw_->color = regs_->plut[source[BatchFixture_SAMPLE]];
              return 1;
            }}


            Err
            DrawCels(Item bitmap_, CCB *cel_)
            {{
              BatchResult *result = g_BATCH_RESULT;
              BatchRegisters regs;
              u32 index;

              (void)bitmap_;
              if(g_PAIR_PAINTS != NULL)
                return _fixture_pair_submission(cel_);
              // A submission must seed its own registers before inheriting any.
              memset(&regs, 0xa5, sizeof(regs));
              regs.plut = NULL;
              if(result->flushes == BatchFixture_MAX_FLUSHES)
                return BatchFixture_BAD_CCB;
              for(index = 0U; index < BatchFixture_CAPACITY; index++)
                {{
                  uintptr_t offset = ((uintptr_t)cel_ - (uintptr_t)g_BATCH_CELS);

                  if((offset >= sizeof(g_BATCH_CELS)) || ((offset % sizeof(*cel_)) != 0U) ||
                     (result->count == BatchFixture_MAX_DRAWS) ||
                     (!_fixture_batch_record(&result->draws[result->count], &regs, cel_)))
                    return BatchFixture_BAD_CCB;
                  result->count++;
                  if((cel_->ccb_Flags & CCB_LAST) != 0U)
                    {{
                      result->batch_ends[result->flushes++] = result->count;
                      // Include attempted submissions without claiming their pixels landed.
                      return ((result->flushes == g_BATCH_FAIL_FLUSH) ? BatchFixture_FLUSH_ERROR : 0);
                    }}

                  cel_ = cel_->ccb_NextPtr;
                }}

              return BatchFixture_BAD_CCB;
            }}


            static
            void
            _fixture_batch_seed_tile(NativeHwTileDraw *draw_, const BatchTile *tile_, u32 source_)
            {{
              u8 *row = (u8 *)g_BATCH_SOURCES[source_];
              u32 y;

              assert((tile_->height > 0U) && (tile_->height <= NativeTile8_HEIGHT));
              draw_->rows = row;
              draw_->column = (u8)tile_->column;
              draw_->row = (u8)tile_->row;
              draw_->height = (u16)tile_->height;
              draw_->pass = (u8)tile_->pass;
              for(y = 0U; y < draw_->height; y++, row += NativeTile8_ROW_MIN)
                {{
                  row[(BatchFixture_SAMPLE - 1U)] = BatchFixture_RUN32;
                  row[BatchFixture_SAMPLE] = (u8)(source_ % NativeTile8_VALUES);
                }}
            }}


            static
            void
            _fixture_batch_prepare(NativeHw *hw_, const BatchTile *tiles_, u32 count_)
            {{
              u32 index;

              memset(hw_, 0, sizeof(*hw_));
              memset(g_BATCH_CELS, 0, sizeof(g_BATCH_CELS));
              hw_->terrain_cels = g_BATCH_CELS;
              hw_->terrain_capacity = BatchFixture_CAPACITY;
              hw_->palette = g_BATCH_PALETTES[0];
              hw_->plan_layers = count_;
              _hw_bind_background(hw_);
              for(index = 0U; index < BatchFixture_PALETTE_WORDS; index++)
                {{
                  g_BATCH_PALETTES[0][index] = (u16)(BatchFixture_PALETTE_A + index);
                  g_BATCH_PALETTES[1][index] = (u16)(BatchFixture_PALETTE_B + index);
                }}

              for(index = 0U; index < count_; index++)
                {{
                  // Reverse storage order so iteration must honor tile_order.
                  u32 slot = ((count_ - 1U) - index);

                  hw_->tile_order[index] = (u16)slot;
                  _fixture_batch_seed_tile(&hw_->tile_draws[slot], &tiles_[index], index);
                }}
            }}


            __attribute__((visibility("default")))
            void
            fixture_batch(BatchResult     *result_,
                          const BatchTile *tiles_,
                          u32              count_,
                          u32              fail_flush_,
                          u32              replay_)
            {{
              NativeHw *hw = &g_PLAN_HW;
              s32 top = ((replay_ != 0U) ? 0 : BatchFixture_CLIP_TOP);
              s32 bottom = ((replay_ != 0U) ? NativeHw_VIEW_ROWS : BatchFixture_CLIP_BOTTOM);

              memset(result_, 0, sizeof(*result_));
              assert(count_ <= BatchFixture_MAX_DRAWS);
              _fixture_batch_prepare(hw, tiles_, count_);
              g_BATCH_RESULT = result_;
              g_BATCH_FAIL_FLUSH = fail_flush_;
              result_->status = _hw_emit_terrain_plan(hw,
                                                     BatchFixture_ORIGIN_X,
                                                     BatchFixture_ORIGIN_Y,
                                                     1U,
                                                     top,
                                                     bottom,
                                                     (replay_ == 0U),
                                                     &result_->error);
              if((replay_ != 0U) && (result_->status == NativeHwStatus_OK) &&
                 (hw->plan_batch_palette != NULL))
                {{
                  hw->palette = g_BATCH_PALETTES[1];
                  _hw_patch_terrain_batch(hw, BatchFixture_REPLAY_X, BatchFixture_REPLAY_Y);
                  result_->status = _hw_submit(hw, (hw->terrain_cels + 1U), &result_->error);
                }}

              g_BATCH_RESULT = NULL;
            }}


            __attribute__((visibility("default")))
            int
            fixture_pair_reset(void)
            {{
              NativeHw *hw = &g_PLAN_HW;

              memset(hw, 0, sizeof(*hw));
              memset(&g_PAIR_AUX, 0, sizeof(g_PAIR_AUX));
              if(native_tile8_bind(&hw->tiles, g_PLAN_ARENA, sizeof(g_PLAN_ARENA)) !=
                 NativeTile8Status_OK)
                return 0;
              hw->tiles.pair_enabled = 1U;
              hw->palette_seen = g_PAIR_AUX.terrain_palette;
              hw->terrain_cels = g_BATCH_CELS;
              hw->terrain_capacity = BatchFixture_CAPACITY;
              _hw_bind_background(hw);
              return 1;
            }}


            __attribute__((visibility("default")))
            u32
            fixture_pair_paint(PairPaint *out_, const u16 *palette_, const u32 *words_,
                               const u8 *coverage_, int hazard_, u32 wet_)
            {{
              NativeHw *hw = &g_PLAN_HW;
              NativeTerrainTile tile;
              NativeTile8Cel packet;
              NativeTile8Key key;
              NativeHwStatus status;
              u32 i;

              tile.words = words_;
              tile.coverage = coverage_;
              if(native_tile8_preflight(&hw->tiles, &tile, 1U, hazard_, 1) != NativeTile8Status_OK)
                return 0U;
              if(native_tile8_key_raster(&key, &tile, 1U) != NativeTile8Status_OK)
                return 0U;
              if(hazard_ && (native_tile8_key_hazard(&key) != NativeTile8Status_OK))
                return 0U;
              if(native_tile8_lookup(&hw->tiles, &key, &packet) != NativeTile8Status_OK)
                return 0U;
              hw->palette = palette_;
              _hw_track_palette(hw);
              hw->plan_layers = packet.layer_count;
              _hw_append_packet_layers(hw->tile_draws, packet.member, packet.layer_count, 0U, 0U);
              for(i = 0U; i < packet.layer_count; i++)
                {{
                  NativeTile8Layer layer;

                  if(native_tile8_layer(&packet, i, &layer) != NativeTile8Status_OK)
                    return 0U;
                  if((layer.group + 1U) != hw->tile_draws[i].pass)
                    return 0U;
                  hw->tile_order[i] = (u16)i;
                  out_[i].bytes = layer.rows_bytes;
                }}

              g_PAIR_PAINTS = out_;
              status = _hw_emit_terrain_plan(hw, 0, 0, 1U, 0, GAME_VIEW_H, wet_, NULL);
              g_PAIR_PAINTS = NULL;
              return (status == NativeHwStatus_OK) ? packet.layer_count : 0U;
            }}


            static u32 g_FIX_BITS[(GAME_SCREEN_W * 200U) / 2U];
            static Bitmap g_FIX_BITMAP;
            static u8 g_FIX_ROWS[NativeHw_VIEW_ROWS];

            void *
            LookupItem(Item item_)
            {{
              (void)item_;
              g_FIX_BITMAP.bm_Buffer = (ubyte *)g_FIX_BITS;
              g_FIX_BITMAP.bm_Width = GAME_SCREEN_W;
              return &g_FIX_BITMAP;
            }}


            void
            lrform_fill_blocks_armv3(u32 *out_, const u32 *pairs_, u32 count_, u32 words_)
            {{
              u32 pair;
              u32 x;

              assert((count_ != 0U) && (words_ >= 8U) && (words_ <= GAME_SCREEN_W) &&
                     ((words_ & 7U) == 0U));
              for(pair = 0U; pair < count_; pair++)
                for(x = 0U; x < words_; x++)
                  out_[(pair * GAME_SCREEN_W) + x] = pairs_[pair];
            }}


            void
            lrform_fill_pairs_armv3(u32 *out_, const u32 *pairs_, u32 count_)
            {{
              lrform_fill_blocks_armv3(out_, pairs_, count_, GAME_SCREEN_W);
            }}


            static
            void
            _fixture_palettes(void)
            {{
              u32 index;

              for(index = 0U; index < BatchFixture_PALETTE_WORDS; index++)
                {{
                  g_BATCH_PALETTES[0][index] = (u16)(BatchFixture_PALETTE_A + index);
                  g_BATCH_PALETTES[1][index] = (u16)(BatchFixture_PALETTE_B + index);
                }}
            }}


            static
            void
            _fixture_plan_record(PlanFixtureResult *result_, const NativeHw *hw_)
            {{
              u32 index;

              result_->count = hw_->plan_single_count;
              for(index = 0U; index < result_->count; index++)
                {{
                  const NativeHwTileDraw *draw = &hw_->plan_singles[index];

                  result_->draws[index].rows = draw->rows;
                  result_->draws[index].bytes = draw->bytes;
                  result_->draws[index].height = draw->height;
                  result_->draws[index].column = draw->column;
                  result_->draws[index].row = draw->row;
                  result_->draws[index].pass = draw->pass;
                }}

              for(index = 0U; index < (hw_->plan_columns * hw_->plan_rows); index++)
                result_->open[index] = hw_->plan_cell_open[index];
            }}


            static
            void
            _fixture_window(const u32 *grid_, u32 grid_columns_, s32 left_, s32 top_,
                            u32 columns_, u32 rows_)
            {{
              NativeHw *hw = &g_PLAN_HW;
              u32 row;

              hw->plan_left = left_;
              hw->plan_top = top_;
              hw->plan_columns = columns_;
              hw->plan_rows = rows_;
              for(row = 0U; row < rows_; row++)
                memcpy(&hw->plan_cells[row * columns_],
                       &grid_[(((u32)top_ + row) * grid_columns_) + (u32)left_],
                       (columns_ * sizeof(u32)));
            }}


            static
            int
            _fixture_rebuild_window(u32 *arena_, const u32 *grid_, u32 grid_columns_,
                                    s32 left_, s32 top_, u32 columns_, u32 rows_)
            {{
              _fixture_plan_prepare();
              if(native_tile8_bind(&g_PLAN_HW.tiles, arena_,
                                   sizeof(g_PLAN_ARENA)) != NativeTile8Status_OK)
                return 0;
              g_PLAN_HW.terrain_generation = 1U;
              _fixture_window(grid_, grid_columns_, left_, top_, columns_, rows_);
              return _hw_rebuild_plan(&g_PLAN_HW, &g_PLAN_BANK);
            }}


            static u32 g_FIX_ARENA[NativeTile8_STORAGE_BYTES / 4U];

            static
            u32
            _fixture_joins(const NativeHw *hw_)
            {{
              u16 next[NativeHw_PLAN_SINGLES];
              u32 joins = 0U;
              u32 index;

              _hw_link_strips(hw_->plan_singles, next, hw_->plan_single_count);
              for(index = 0U; index < hw_->plan_single_count; index++)
                joins += (next[index] != 0U);
              return joins;
            }}


            // Shift a rebuilt window incrementally, then rebuild the same window
            // in a separate tile arena so both results stay readable.
            __attribute__((visibility("default")))
            void
            fixture_incremental(PlanFixtureResult *incremental_,
                                PlanFixtureResult *rebuilt_,
                                u32               *joins_,
                                const u32         *grid_,
                                u32                grid_columns_,
                                const s32         *old_,
                                const s32         *new_)
            {{
              NativeHw *hw = &g_PLAN_HW;
              u32 old_cells[NativeHw_PLAN_ROWS * NativeHw_PLAN_COLUMNS];
              u8 old_open[NativeHw_PLAN_ROWS * NativeHw_PLAN_COLUMNS];

              memset(incremental_, 0, sizeof(*incremental_));
              memset(rebuilt_, 0, sizeof(*rebuilt_));
              incremental_->status = 1U;
              rebuilt_->status = 1U;
              if(!_fixture_rebuild_window(g_PLAN_ARENA, grid_, grid_columns_, old_[0], old_[1],
                                          (u32)old_[2], (u32)old_[3]))
                return;
              hw->plan_single_layers = hw->plan_single_count;
              memcpy(old_cells, hw->plan_cells, sizeof(old_cells));
              memcpy(old_open, hw->plan_cell_open, sizeof(old_open));
              _fixture_window(grid_, grid_columns_, new_[0], new_[1], (u32)new_[2], (u32)new_[3]);
              if(!_hw_plan_incremental(hw, &g_PLAN_BANK, old_[0], old_[1], (u32)old_[2],
                                       (u32)old_[3], old_cells, old_open))
                return;
              incremental_->status = 0U;
              _fixture_plan_record(incremental_, hw);
              joins_[0] = _fixture_joins(hw);

              if(!_fixture_rebuild_window(g_FIX_ARENA, grid_, grid_columns_, new_[0], new_[1],
                                          (u32)new_[2], (u32)new_[3]))
                return;
              rebuilt_->status = 0U;
              _fixture_plan_record(rebuilt_, hw);
              joins_[1] = _fixture_joins(hw);
            }}


            // Fill the backdrop over a seeded bitmap; before_ and after_ hold
            // the first 200 LRFORM scanlines.
            __attribute__((visibility("default")))
            void
            fixture_backdrop(u32       *before_,
                             u32       *after_,
                             const u32 *closed_,
                             u32        rows_,
                             u32        columns_,
                             const s32 *origin_,
                             const u32 *span_,
                             u32        wet_,
                             u32        plan_)
            {{
              NativeHw *hw = &g_PLAN_HW;
              HwViewPass pass;
              u32 index;

              memset(hw, 0, sizeof(*hw));
              memset(&pass, 0, sizeof(pass));
              _fixture_palettes();
              for(index = 0U; index < (sizeof(g_FIX_BITS) / sizeof(g_FIX_BITS[0])); index++)
                g_FIX_BITS[index] = (0x13579bdfU ^ (index * 2654435761U));
              for(index = 0U; index < NativeHw_VIEW_ROWS; index++)
                g_FIX_ROWS[index] = (u8)((index * 37U) & 127U);
              hw->palette = g_BATCH_PALETTES[0];
              hw->background_rows = g_FIX_ROWS;
              hw->terrain_cels = g_BATCH_CELS;
              hw->bitmap = 1;
              hw->plan_valid = (int)plan_;
              hw->plan_rows = rows_;
              hw->plan_columns = columns_;
              for(index = 0U; index < rows_; index++)
                hw->plan_closed_columns[index] = closed_[index];
              _hw_bind_background(hw);
              pass.origin_x = origin_[0];
              pass.origin_y = origin_[1];
              pass.backdrop = ((span_[0] << HW_BACKGROUND_ROW_SHIFT) | (span_[1] - span_[0]));
              memcpy(before_, g_FIX_BITS, sizeof(g_FIX_BITS));
              _hw_fill_background(hw, &pass, span_[2], span_[3], wet_);
              memcpy(after_, g_FIX_BITS, sizeof(g_FIX_BITS));
            }}


            __attribute__((visibility("default")))
            u32
            fixture_material(u16 *plut_, u32 material_, u32 masked_, u32 wet_)
            {{
              IndexedCelMember member;
              NativeHw *hw = &g_PLAN_HW;
              u32 key;

              memset(&member, 0, sizeof(member));
              memset(hw, 0, sizeof(*hw));
              _fixture_palettes();
              member.flags = ((masked_ != 0U) ? IndexedCel_MEMBER_MASKED : 0U);
              hw->palette = g_BATCH_PALETTES[0];
              key = _hw_material_key(&member, material_, wet_);
              _hw_material_plut(hw, key, plut_);
              return key;
            }}


            __attribute__((visibility("default")))
            int
            fixture_orb_masks(u32 *high_, u32 *uncovered_, const void *data_, u32 size_)
            {{
              HwOrbMaskEntry mask;
              NativeTerrainBank bank;
              NativeTerrainTile tile;

              if(!native_terrain_bind(&bank, data_, size_) || !native_terrain_get(&bank, 0U, &tile))
                return 0;
              _hw_orb_build_mask(&mask, &tile, 0U);
              memcpy(high_, mask.high, sizeof(mask.high));
              memcpy(uncovered_, mask.uncovered, sizeof(mask.uncovered));
              return 1;
            }}


            __attribute__((visibility("default")))
            void
            fixture_orb_values(u8 *out_, const u32 *words_, const u8 *coverage_)
            {{
              NativeHw *hw = &g_PLAN_HW;
              NativeTerrainTile tile;

              memset(hw, 0, sizeof(*hw));
              hw->orb_values = (u8 (*)[NativeHw_ORB_ROWS * 32])out_;
              tile.words = words_;
              tile.coverage = coverage_;
              _hw_orb_select_values(hw, &tile);
            }}
        '''))
        library = work / 'fixture.so'
        compile_result = subprocess.run(
            [cc, '-D__swi(x)=', '-std=gnu89', '-O0', '-fPIC', '-shared',
             '-ffunction-sections', '-fdata-sections', '-fvisibility=hidden',
             '-Wl,--gc-sections', '-Wno-pointer-to-int-cast',
             '-Wno-int-to-pointer-cast', '-I', str(work), '-I', str(ROOT / 'src'),
             '-I', str(headers), '-I', str(sdk / 'include/community'),
             '-I', str(sdk / 'include/ttl'),
             str(work / 'fixture.c'), '-o', str(library)], capture_output=True, text=True)
        if compile_result.returncode:
            raise RuntimeError(compile_result.stderr)
        cls.library = ctypes.CDLL(str(library))
        cls.library.fixture_plan.argtypes = [
            ctypes.POINTER(PlanFixtureResult), ctypes.c_void_p,
            ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32,
        ]
        cls.library.fixture_plan.restype = None
        cls.library.fixture_batch.argtypes = [
            ctypes.POINTER(BatchResult), ctypes.c_void_p,
            ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32,
        ]
        cls.library.fixture_batch.restype = None
        cls.library.fixture_incremental.argtypes = [
            ctypes.POINTER(PlanFixtureResult), ctypes.POINTER(PlanFixtureResult),
            ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint32,
            ctypes.c_void_p, ctypes.c_void_p,
        ]
        cls.library.fixture_incremental.restype = None
        cls.library.fixture_backdrop.argtypes = [
            ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint32,
            ctypes.c_uint32, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint32,
            ctypes.c_uint32,
        ]
        cls.library.fixture_backdrop.restype = None
        cls.library.fixture_material.argtypes = [
            ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32,
        ]
        cls.library.fixture_material.restype = ctypes.c_uint32
        cls.library.fixture_mixed_capacity.argtypes = [
            ctypes.c_uint32, ctypes.c_uint32, ctypes.c_int32, ctypes.c_int,
        ]
        cls.library.fixture_mixed_capacity.restype = ctypes.c_uint32
        cls.library.fixture_pair_reset.argtypes = []
        cls.library.fixture_pair_reset.restype = ctypes.c_int
        cls.library.fixture_pair_paint.argtypes = [ctypes.POINTER(PairPaint), ctypes.c_void_p,
                                                  ctypes.c_void_p, ctypes.c_void_p,
                                                  ctypes.c_int, ctypes.c_uint32]
        cls.library.fixture_pair_paint.restype = ctypes.c_uint32
        cls.library.fixture_orb_masks.argtypes = [ctypes.c_void_p] * 3 + [ctypes.c_uint32]
        cls.library.fixture_orb_masks.restype = ctypes.c_int
        cls.library.fixture_orb_values.argtypes = [ctypes.c_void_p] * 3
        cls.library.fixture_orb_values.restype = None

    def plan(self, keys, columns, rows, *, fill_arena=False):
        source = (ctypes.c_uint32 * len(keys))(*keys)
        result = PlanFixtureResult()
        self.library.fixture_plan(ctypes.byref(result), source, len(keys),
                                  columns, rows, fill_arena)
        return result, list(result.draws[:result.count])

    @staticmethod
    def tile_words(pixels):
        words = bytearray()
        coverage = bytearray(128) if None in pixels else None
        for position in range(0, 1024, 4):
            word = 0
            for lane, index in enumerate(pixels[position:position + 4]):
                if index is None:
                    continue
                if coverage is not None:
                    p = position + lane
                    coverage[p // 8] |= 1 << (p % 8)
                word |= (((index >> 4) << 16) | (index & 15)) << (lane * 4)
            words.extend(word.to_bytes(4, 'big'))
        return ((ctypes.c_uint32 * 256).from_buffer_copy(words),
                None if coverage is None else (ctypes.c_uint8 * 128).from_buffer_copy(coverage))

    def check_pair_paint(self, pixels, tile, palette, *, wet=False, hazard=False):
        layers = (PairPaint * 8)()
        count = self.library.fixture_pair_paint(layers, palette, *tile, hazard, wet)
        self.assertIn(count, range(1, 9))
        actual = [None] * 1024
        for layer in layers[:count]:
            rows = decode_tile8_layer(ctypes.string_at(layer.rows, layer.bytes))
            for y, row in enumerate(rows):
                for x, value in enumerate(row):
                    if value is not None:
                        actual[y * 32 + x] = layer.plut[value]
        expected = [31 if p is None and hazard else p for p in pixels]
        self.assertEqual(actual, [None if p is None else palette[p | (128 if wet else 0)]
                                  for p in expected])
        return count

    def test_paired_pluts_preserve_fades_wet_v_holes_and_third_half(self):
        self.assertTrue(self.library.fixture_pair_reset())
        palette = (ctypes.c_uint16 * 256)(*[((i * 317) & 0xffff) for i in range(256)])
        pixels = [((96 if (p % 3) else 16) + (p % 16)) for p in range(1024)]
        masked = [None if p % 13 == 0 else value for p, value in enumerate(pixels)]
        overlap = pixels.copy()
        overlap[-1] = 0  # A third half (but still only two ordinary 32-color groups).
        cases = [(pixels, self.tile_words(pixels), False, 1),
                 (masked, self.tile_words(masked), False, 2),
                 (masked, self.tile_words(masked), True, 1),
                 (overlap, self.tile_words(overlap), False, 2)]
        for phase in range(2):
            for art, tile, hazard, expected in cases:
                for wet in (False, True):
                    with self.subTest(phase=phase, hazard=hazard, wet=wet, layers=expected):
                        self.assertEqual(self.check_pair_paint(art, tile, palette, wet=wet,
                                                               hazard=hazard), expected)
            # The same cached packets must consume these changed RGB and V bits.
            for i in (16, 31, 96, 111, 144, 159, 224, 239):
                palette[i] ^= 0x801f

    def test_pair_palette_exhaustion_preserves_earlier_residents(self):
        self.assertTrue(self.library.fixture_pair_reset())
        palette = (ctypes.c_uint16 * 256)(*[((i * 521) & 0xffff) for i in range(256)])
        residents = []
        counts = []
        for base in range(32, 241, 16):
            pixels = [base, 0] * 512
            tile = self.tile_words(pixels)
            residents.append((pixels, tile))
            counts.append(self.check_pair_paint(pixels, tile, palette))
        self.assertEqual(counts[0], 1)
        self.assertEqual(counts[-1], 2)
        for (pixels, tile), count in zip(residents, counts):
            self.assertEqual(self.check_pair_paint(pixels, tile, palette, wet=True), count)

    def test_hazard_fold_matches_underlay_with_shared_source_re_resolution(self):
        result, draws = self.plan([0, 256, 0], 3, 1)
        self.assertEqual(result.status, OK)
        self.assertEqual(list(result.open[:3]), [1, 0, 1])
        ordinary = plan_pixels(draws, 0)
        hazard = plan_pixels(draws, 1)
        repeated = plan_pixels(draws, 2)
        expected = [31 if value is None else value for value in ordinary]
        self.assertIn(None, ordinary)
        self.assertEqual(hazard, expected)
        self.assertEqual(repeated, ordinary)
        self.assertEqual(hazard[:4], [0, 31, 63, 95])
        self.assertIsNone(ordinary[6])
        self.assertEqual(hazard[6], 31)
        for column in range(3):
            cell = [draw for draw in draws if draw.column == column]
            self.assertEqual([draw.pass_ for draw in cell], list(range(1, 5)))
        first_rows = [draw.rows for draw in draws if draw.column == 0]
        hazard_rows = [draw.rows for draw in draws if draw.column == 1]
        repeated_rows = [draw.rows for draw in draws if draw.column == 2]
        self.assertEqual(repeated_rows, first_rows)
        self.assertTrue(all(left != right for left, right in
                            zip(hazard_rows, first_rows)))

    def test_plan_rebuild_keeps_both_tile_payloads_after_arena_recycle(self):
        result, draws = self.plan([0, 256], 2, 1, fill_arena=True)
        self.assertEqual(result.status, OK)

        ordinary = [(x + y * 32) % 127 if (x + y) % 3 else None
                    for y in range(32) for x in range(32)]
        ordinary[:4] = [0, 31, 63, 95]
        hazard = [31 if value is None else value for value in ordinary]
        self.assertEqual(plan_pixels(draws, 0), ordinary)
        self.assertEqual(plan_pixels(draws, 1), hazard)

    def test_all_key_hazard_keeps_underlay_and_absent_cells_stay_open(self):
        result, draws = self.plan([2, 258, 3, 259], 4, 1)
        self.assertEqual(result.status, OK)
        self.assertEqual(list(result.open[:4]), [1, 0, 1, 1])
        self.assertEqual(len(draws), 1)
        self.assertEqual((draws[0].column, draws[0].pass_), (1, 0))
        self.assertEqual(plan_pixels(draws, 1), [31] * 1024)
        self.assertEqual(plan_pixels(draws, 0), [None] * 1024)
        self.assertEqual(plan_pixels(draws, 2), [None] * 1024)
        self.assertEqual(plan_pixels(draws, 3), [None] * 1024)

    def test_mixed_hazard_capacity_failure_retains_plan_fallback(self):
        result, draws = self.plan([0, 256] * 48, 12, 8)
        self.assertEqual(result.status, 1)
        self.assertEqual(draws, [])

    def batch(self, layers, *, fail_flush=0, replay=False):
        tile = ctypes.c_uint32 * 4
        tiles = (tile * len(layers))(*(tile(*layer) for layer in layers))
        result = BatchResult()
        self.library.fixture_batch(ctypes.byref(result), tiles, len(tiles), fail_flush, replay)
        draws = [(d.source, d.x, d.y, d.height, d.color) for d in result.draws[:result.count]]
        return result.status, result.error, list(result.batch_ends[:result.flushes]), draws

    @staticmethod
    def expected_draw(source, layer, *, origin=(-11, -7), palette=0x0800, wet=False):
        column, row, height, pass_ = layer
        group = max(0, pass_ - 1) + (4 if wet else 0)
        return (source, (origin[0] + 32 * column) * 65536, (origin[1] + 32 * row) * 65536,
                height, palette + 32 * group + source % 32)

    def test_clipped_wet_terrain_paints_in_order_and_stops_on_second_flush_error(self):
        # Pass 0 and pass 1 share one PLUT. The first and second flushes
        # end inside other PLUT groups, not at their transitions.
        passes = [0] * 2 + [1] * 4 + [2] * 13 + [3] * 14 + [4] * 2
        layers = [(i % 11, 1 + i % 2, 1 + (7 * i) % 32, p) for i, p in enumerate(passes)]
        layers[0] = (0, 0, 30, 0)  # Overlaps the clip by one row; its CCB is not shortened.
        layers.insert(1, (1, 0, 29, 0))  # Ends exactly at the top, excluded.
        layers.insert(19, (4, 3, 8, 2))  # Starts exactly at the bottom, excluded.
        expected = [self.expected_draw(i, layer, wet=True) for i, layer in enumerate(layers)
                    if i not in (1, 19)]

        self.assertEqual(self.batch(layers), (OK, 0, [15, 31, 35], expected))
        self.assertEqual(self.batch(layers, fail_flush=2),
                         (GRAPHICS, FLUSH_ERROR, [15, 31], expected[:31]))

    def test_complete_dry_batch_reuses_chain_with_new_origin_and_palette(self):
        layers = [(i % 5, i % 3, 32 - i, p)
                  for i, p in enumerate([0, 1, 1, 2, 2, 3, 4])]
        first = [self.expected_draw(i, layer) for i, layer in enumerate(layers)]
        reused = [self.expected_draw(i, layer, origin=(6, 3), palette=0x2400)
                  for i, layer in enumerate(layers)]
        self.assertEqual(self.batch(layers, replay=True), (OK, 0, [7, 14], first + reused))

    # Keys: 0/1/4 share opaque-with-holes art, +256 folds it as hazard,
    # 2 is all-key (open), 258 its hazard underlay, 3/259 absent (open).
    GRID_COLUMNS = 14
    GRID = [
        [0, 1, 0, 256, 0, 4, 2, 0, 258, 0, 1, 0, 3, 0],
        [0, 1, 0, 256, 0, 4, 0, 0, 258, 0, 1, 0, 0, 0],
        [0, 1, 2, 257, 0, 4, 0, 259, 258, 0, 1, 0, 0, 1],
        [0, 1, 0, 256, 0, 4, 0, 0, 258, 0, 1, 2, 0, 1],
        [0, 3, 0, 256, 0, 4, 0, 0, 0, 0, 1, 0, 0, 1],
        [0, 1, 0, 256, 2, 4, 0, 0, 258, 0, 1, 0, 0, 1],
        [0, 1, 0, 256, 0, 4, 0, 1, 258, 0, 1, 0, 256, 1],
        [0, 1, 0, 0, 0, 4, 0, 1, 258, 0, 1, 0, 256, 1],
        [258, 1, 0, 256, 0, 4, 0, 1, 258, 0, 1, 0, 256, 1],
    ]

    def incremental(self, old, new):
        grid = [key for row in self.GRID for key in row]
        cells = (ctypes.c_uint32 * len(grid))(*grid)
        windows = [(ctypes.c_int32 * 4)(*window) for window in (old, new)]
        joins = (ctypes.c_uint32 * 2)()
        shifted = PlanFixtureResult()
        rebuilt = PlanFixtureResult()
        self.library.fixture_incremental(ctypes.byref(shifted), ctypes.byref(rebuilt),
                                         joins, cells, self.GRID_COLUMNS, *windows)
        return shifted, rebuilt, list(joins)

    @staticmethod
    def plan_pixels_signature(result, columns, rows):
        draws = list(result.draws[:result.count])
        pixels = [plan_pixels(draws, column, row)
                  for row in range(rows) for column in range(columns)]
        return pixels, list(result.open[:(columns * rows)])

    def test_incremental_plan_matches_rebuild_pixels(self):
        moves = [
            ((1, 2, 11, 6), (1, 1, 11, 6)),  # entering top row joins the column below
            ((1, 1, 11, 6), (1, 2, 11, 6)),  # entering bottom row joins the column above
            ((2, 2, 11, 6), (1, 1, 11, 6)),  # diagonal
            ((1, 1, 11, 6), (2, 3, 11, 6)),
            ((0, 1, 11, 6), (3, 1, 11, 6)),  # horizontal, three entering columns
            ((1, 1, 11, 5), (1, 0, 11, 7)),  # window grows by one row at each edge
            ((1, 0, 11, 7), (1, 2, 11, 7)),
        ]
        for old, new in moves:
            with self.subTest(old=old, new=new):
                shifted, rebuilt, joins = self.incremental(old, new)
                self.assertEqual((shifted.status, rebuilt.status), (OK, OK))
                columns, rows = new[2], new[3]
                self.assertEqual(self.plan_pixels_signature(shifted, columns, rows),
                                 self.plan_pixels_signature(rebuilt, columns, rows))
                self.assertGreater(joins[1], 0)

    def backdrop(self, closed, columns, origin, span, *, clip=(0, 167), wet=False, plan=True):
        words = 320 * 100
        before = (ctypes.c_uint32 * words)()
        after = (ctypes.c_uint32 * words)()
        masks = (ctypes.c_uint32 * 8)(*closed)
        self.library.fixture_backdrop(before, after, masks, len(closed), columns,
                                      (ctypes.c_int32 * 2)(*origin),
                                      (ctypes.c_uint32 * 4)(*span, *clip), wet, plan)
        palette = [0x0800 + index for index in range(256)]
        rows = [(index * 37) & 127 for index in range(167)]
        first, last = max(span[0], clip[0]), min(span[1], clip[1])
        skipped = set()
        for y in range(200):
            shift = 0 if y & 1 else 16
            color = palette[rows[y] | (128 if wet else 0)] if first <= y < last else None
            tile_row = (y - origin[1]) // 32 if y >= origin[1] else -1
            row_mask = closed[tile_row] if plan and 0 <= tile_row < len(closed) else 0
            for x in range(320):
                word = (y >> 1) * 320 + x
                old = (before[word] >> shift) & 0xffff
                new = (after[word] >> shift) & 0xffff
                column = (x - origin[0]) // 32 if x >= origin[0] else -1
                covered = 0 <= column < columns and (row_mask >> column) & 1
                if color is None:
                    self.assertEqual(new, old, (x, y))
                elif covered and new == old != color:
                    skipped.add((x, y))
                else:
                    self.assertEqual(new, color, (x, y))
        return skipped

    def test_backdrop_skips_only_closed_cells_on_odd_tile_boundaries(self):
        closed = [0x7ff, 0x7ff, 0x3f8, 0x7fe, 0x0f0, 0x7ff]
        skipped = self.backdrop(closed, 11, (-11, -7), (0, 167))
        # The pair 24/25 straddles two wholly closed rows; 166 is a lone lane.
        self.assertIn((160, 24), skipped)
        self.assertIn((160, 25), skipped)
        self.assertIn((160, 166), skipped)
        # Row 1 to row 2 straddle: only columns closed in both rows may skip.
        self.assertIn((150, 56), skipped)
        self.assertNotIn((30, 56), skipped)
        skipped = self.backdrop(closed, 11, (-11, -7), (3, 167), clip=(0, 91))
        self.assertIn((160, 3), skipped)
        self.assertIn((160, 90), skipped)
        self.backdrop(closed, 11, (-11, -7), (3, 167), clip=(91, 167), wet=True)

    def test_backdrop_keeps_world_edges_and_planless_fill(self):
        closed = [0x1ff] * 6
        skipped = self.backdrop(closed, 9, (40, -1), (0, 167))
        self.assertTrue(all(40 <= x < 328 for x, _ in skipped))
        self.assertIn((100, 31), skipped)
        self.assertEqual(self.backdrop(closed, 9, (40, -1), (0, 167), plan=False), set())
        self.backdrop([0x7ff] * 6, 11, (-11, 13), (1, 166))

    def test_mixed_capacity_keeps_wet_ccbs_disjoint_from_dry_batch(self):
        capacity = self.library.fixture_mixed_capacity
        # Dry CCBs occupy 1..layers; wet CCBs begin at layers+1.
        self.assertEqual(capacity(128, 63, 16, 1), 1)
        self.assertEqual(capacity(129, 64, 16, 1), 1)
        self.assertEqual(capacity(128, 64, 16, 1), 0)
        self.assertEqual(capacity(127, 63, 16, 1), 1)
        self.assertEqual(capacity(126, 63, 16, 1), 0)
        self.assertEqual(capacity(65, 64, 16, 0), 1)
        self.assertEqual(capacity(64, 64, 16, 0), 0)

    def test_orb_gate_keeps_127_threshold_and_coverage_in_each_lane(self):
        def check(pixels):
            words, coverage = self.tile_words(pixels)
            present = any(p is not None for p in pixels)
            header = struct.pack('>4s6H', b'PTB1', 256, int(coverage is None),
                                 int(present), 0, 528, 0)
            slots = struct.pack('>H', 0 if present else 0xfffe) + bytes([0xff]) * 510
            data = header + slots
            if present:
                data += bytes(words)
                if coverage is not None:
                    data += bytes(coverage)
            bank = (ctypes.c_uint32 * (len(data) // 4)).from_buffer_copy(data)
            high = (ctypes.c_uint32 * 32)()
            uncovered = (ctypes.c_uint32 * 32)()
            admitted = self.library.fixture_orb_masks(high, uncovered, bank, len(data))
            # PTB1 stores holes as zero plus a coverage bit, never as index 127.
            self.assertEqual(admitted, int(127 not in pixels))
            if not admitted:
                return
            for y in range(32):
                row = pixels[y * 32:(y + 1) * 32]
                self.assertEqual(high[y], sum(1 << x for x, p in enumerate(row)
                                              if p is not None and p >= 127))
                self.assertEqual(uncovered[y], sum(1 << x for x, p in enumerate(row)
                                                   if p is None))

        for half in range(2):
            pixels = [(128 * half + p // 8 + 31 * (p % 8)) % 256 for p in range(1024)]
            check(pixels)
            pixels = [126 if p == 127 else p for p in pixels]
            check(pixels)
            masked = [None if (p + p // 32) % 3 == 0 else src
                      for p, src in enumerate(pixels)]
            check(masked)
        for lane in range(8):
            invalid = [128] * 1024
            invalid[lane] = 127
            check(invalid)
            invalid[-1] = None
            check(invalid)
        check([None] * 1024)

    def test_orb_value_cache_preserves_index_and_writes_only_28_rows(self):
        extent = 28 * 32
        sentinel = 0xAC
        values = ((17 * p + p // 32) % 255 for p in range(1024))
        pixels = [255 if value == 127 else value for value in values]
        words, _ = self.tile_words(pixels)
        masked = [None if (p + 3 * (p // 32)) % 11 < 4 else src
                  for p, src in enumerate(pixels)]
        packed_masked, coverage = self.tile_words(masked)
        for payload, mask, expected in ((words, None, pixels),
                                        (packed_masked, coverage, masked)):
            out = (ctypes.c_uint8 * 1024)(*([sentinel] * 1024))
            self.library.fixture_orb_values(out, payload, mask)
            self.assertEqual(bytes(out[:extent]),
                             bytes(127 if p is None else p for p in expected[:extent]))
            self.assertEqual(bytes(out[extent:]), bytes([sentinel]) * (1024 - extent))

    def test_material_keys_share_only_identical_pluts(self):
        palette = [0x0800 + index for index in range(256)]
        seen = {}
        for material in list(range(1, 16)) + [0x35]:
            for masked in (0, 1):
                for wet in (0, 1):
                    plut = (ctypes.c_uint16 * 32)()
                    key = self.library.fixture_material(plut, material, masked, wet)
                    if material <= 15:
                        colors = [material] * 32
                    elif masked:
                        colors = [53] * 32
                    else:
                        colors = [32 | (index & 15) for index in range(32)]
                    expected = [palette[color | (128 if wet else 0)] for color in colors]
                    self.assertEqual(list(plut), expected)
                    self.assertEqual(seen.setdefault(key, expected), expected)
        self.assertEqual(len(set(map(tuple, seen.values()))), len(seen))


if __name__ == '__main__':
    unittest.main()
