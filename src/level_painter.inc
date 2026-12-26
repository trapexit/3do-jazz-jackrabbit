// The level owns both physical R pages and the immutable art borrowed by their
// journals. Hardware draws now; the journal accounts for the indexed writes
// until their canonical restore can safely make those writes irrelevant.

#include "native_painter_order.h"
#include "native_painter_seam.h"

enum PainterGeometry
{
  PainterGeometry_PITCH = 84,
  PainterGeometry_WIDTH = 324,
  PainterGeometry_PHYSICAL_WIDTH = (PainterGeometry_PITCH * 4),
  PainterGeometry_RING_FIRST = 0x0ad4,
  PainterGeometry_RING_LAST = 0x4590,
  PainterGeometry_RING_STEP = (PainterGeometry_RING_LAST - PainterGeometry_RING_FIRST),
  PainterGeometry_FOLD_FIRST = (PainterGeometry_RING_LAST + 1),
  PainterGeometry_TAINT_SHIFT = 6,
  PainterGeometry_TAINT_WORDS = 8,
  PainterGeometry_ORB_X = 256,
  PainterGeometry_ORB_QUAD = (PainterGeometry_ORB_X / 4),
  PainterGeometry_ORB_QUADS = 8,
  PainterGeometry_ORB_Y = 20,
  PainterGeometry_TAIL_SLOTS = 8,
  PainterGeometry_VIEW_WORDS = (GAME_VIEW_H * PainterGeometry_PITCH),
  PainterGeometry_HELD_WORDS = (((PainterGeometry_VIEW_WORDS + 1) + 31) / 32),
  PainterGeometry_BACKOFF_LIMIT = 64
};

typedef enum PainterStampKind
{
  PainterStampKind_SPRITE,
  PainterStampKind_FOREGROUND,
  PainterStampKind_ORB
} PainterStampKind;

typedef struct PainterRecipe
{
  union PainterSource
  {
    struct PainterSprite
    {
      IndexedCelMember member;
      s32              x;
      s32              y;
      u32              source_y;
      u32              rows;
      u32              material;
    } sprite;
    struct PainterTile
    {
      NativeTerrainTile      member;
      NativeNibbleForeground blit;
    } tile;
  } source;
  u8 kind;
} PainterRecipe;

// Keep edge-materialized stamps in the physical proof until R retires the
// whole epoch. An applied bit means the stamp must not be written again.
typedef struct PainterEpoch
{
  EpochStamp    entries[EpochDependencyLimit_STAMPS];
  PainterRecipe recipes[EpochDependencyLimit_STAMPS];
  u32           orb_gate[NativeHw_ORB_ROWS];
  EpochSpan     occupied;
  s32           camera_x;
  s32           camera_y;
  u32           count;
  u32           applied;
  u8            first_row;
  u8            end_row;
} PainterEpoch;

typedef struct PainterView
{
  s32 x;
  s32 y;
  s32 water;
  u32 width;
  u32 policy;
  u16 origin;
} PainterView;

typedef struct PainterTail
{
  const u8 *member;
  u32       row;
  u32       first;
  u32       end;
  int       ink;
} PainterTail;

typedef struct PainterSpriteBounds
{
  s32 physical_x;
  s32 first;
  s32 end;
  s32 top;
  s32 bottom;
} PainterSpriteBounds;

static PainterEpoch g_PAINTER_EPOCHS[EpochDependencyLimit_PAGES];
static PainterTail  g_PAINTER_TAILS[PainterGeometry_TAIL_SLOTS];
// The synchronous edge planner is not entered by recipe replay. Keep its
// bounded split workspace off the level task's stack.
static EpochEdgeSplits g_PAINTER_EDGE_SPLITS;
static u32          g_PAINTER_SEQUENCE;
static int          g_PAINTER_HUD_PENDING;
static u32          g_PAINTER_TAINT[PainterGeometry_TAINT_WORDS];
static PainterSeam  g_PAINTER_SEAM;
static u32          g_PAINTER_ORB_GATE[NativeHw_ORB_ROWS];
static int          g_PAINTER_ORB_VALID;
// One bit per physical halfword from the even base below one page's view.
// Set bits lie outside that view or inside a record R has yet to restore.
static u32          g_PAINTER_VIEW_HELD[PainterGeometry_HELD_WORDS];
// Failed re-admission proofs back off so a persistent difference cannot
// add a full-view comparison to every software frame.
static u32          g_PAINTER_READMIT_WAIT;
static u32          g_PAINTER_READMIT_BACKOFF;
// Set from a re-admission until the next paint; demotion meanwhile backs off.
static int          g_PAINTER_READMIT_FRESH;

// Materialize a previously skipped panel before abandoning hardware draw.
static
void
_level_copy_native_panel(void);

static
u16
_level_background_origin(void);


static
void
_painter_clear_epoch(PainterEpoch *epoch_)
{
  epoch_->count = 0U;
  epoch_->applied = 0U;
}


static
void
_painter_reset(int admitted_)
{
  _painter_clear_epoch(&g_PAINTER_EPOCHS[0]);
  _painter_clear_epoch(&g_PAINTER_EPOCHS[1]);
  memset(g_PAINTER_TAILS, 0, sizeof(g_PAINTER_TAILS));
  memset(g_PAINTER_TAINT, 0, sizeof(g_PAINTER_TAINT));
  g_PAINTER_SEQUENCE = 0U;
  g_PAINTER_HUD_PENDING = 0;
  g_PAINTER_ORB_VALID = 0;
  g_PAINTER_READMIT_WAIT = 0U;
  g_PAINTER_READMIT_BACKOFF = 0U;
  g_PAINTER_READMIT_FRESH = 0;
  g_PAINTER_LEASE = admitted_;
  g_PAINTER_ACTIVE = admitted_;
}


static
int
_painter_is_empty(void)
{
  return ((g_PAINTER_EPOCHS[0].count | g_PAINTER_EPOCHS[1].count) == 0U);
}


static
void
_painter_settle_hud(void)
{
  const NativeHwCommand *command;
  u32 index;
  int font_queue = g_NATIVE_FONT_QUEUE;

  if(!g_PAINTER_HUD_PENDING)
    return;
  g_PAINTER_HUD_PENDING = 0;
  _level_copy_native_panel();
  g_NATIVE_FONT_QUEUE = 0;
  for(index = 0; index < g_NATIVE_HW.hud_count; index++)
    {
      command = &g_NATIVE_HW.hud_commands[index];
      _level_stamp_indexed(&command->member,
                           command->x,
                           command->y,
                           command->source_y,
                           command->rows,
                           command->repeat_x,
                           command->material,
                           0);
    }

  g_NATIVE_FONT_QUEUE = font_queue;
}


static
void
_painter_select(const PainterView *view_)
{
  _level_nibble_require(native_nibble_begin(&g_NATIVE_NIBBLE,
                                            view_->origin,
                                            view_->x,
                                            view_->y),
                        "painter lease view");
  _level_nibble_require(native_nibble_set_width(&g_NATIVE_NIBBLE, view_->width),
                        "painter lease width");
  _level_nibble_require(native_nibble_terrain(&g_NATIVE_NIBBLE, view_->policy, view_->water),
                        "painter lease policy");
}


static
u32
_painter_first_word(const EpochRect *rect_)
{
  return ((rect_->origin + (rect_->first_row * PainterGeometry_PITCH)) + rect_->first_quad);
}


static
u32
_painter_end_word(const EpochRect *rect_)
{
  return ((rect_->origin + ((rect_->end_row - 1U) * PainterGeometry_PITCH)) + rect_->end_quad);
}


// Canonical dry edge writes replicate outside the inclusive endpoint and warm
// band. A unilateral write taints its normalized 64-word class until reset;
// a later R may propagate the taint but only within the same class.
static
void
_painter_taint_range(u32 first_, u32 last_)
{
  u32 first = ((first_ - PainterGeometry_RING_FIRST) >> PainterGeometry_TAINT_SHIFT);
  u32 last = ((last_ - PainterGeometry_RING_FIRST) >> PainterGeometry_TAINT_SHIFT);
  u32 i;
  u32 next;
  u32 bits;

  assert((first_ >= PainterGeometry_RING_FIRST) && (last_ < PainterGeometry_RING_LAST));
  for(i = first; i <= last; i = next)
    {
      next = ((i | 31U) + 1U);
      bits = (next <= last) ? ~0U : (~0U >> (31U - (last & 31U)));
      g_PAINTER_TAINT[i >> 5] |= ((~0U << (i & 31U)) & bits);
    }
}


// Taint an inclusive physical word span shorter than one replica.
static
void
_painter_taint_span(u32 first_, u32 last_)
{
  u32 first = first_;
  u32 boundary = PainterGeometry_RING_LAST;
  u32 offset = 0U;

  assert((last_ - first_) < PainterGeometry_RING_STEP);
  while(first >= boundary)
    {
      boundary += PainterGeometry_RING_STEP;
      offset += PainterGeometry_RING_STEP;
    }

  if(last_ >= boundary)
    {
      _painter_taint_range((first - offset), (PainterGeometry_RING_LAST - 1U));
      first = boundary;
      offset += PainterGeometry_RING_STEP;
    }

  _painter_taint_range((first - offset), (last_ - offset));
}


static
void
_painter_taint_rect(const EpochRect *rect_)
{
  _painter_taint_span(_painter_first_word(rect_), (_painter_end_word(rect_) - 1U));
}


// The orb's destination predicate is frozen at emission. Replay only those
// source-covered lanes; in particular, never sample the replay destination.
static
void
_painter_write_frozen_orb(const PainterEpoch  *epoch_,
                          const NativeTerrainTile *member_)
{
  u32 dst = (g_NATIVE_NIBBLE.page_origin +
             ((PainterGeometry_PITCH * PainterGeometry_ORB_Y) + PainterGeometry_ORB_QUAD));
  const u32 *words = member_->words;
  u32 y;
  u32 q;
  u32 lanes;
  u32 mask;
  u32 word;
  u32 gate;

  for(y = 0U; y < NativeHw_ORB_ROWS; y++)
    {
      gate = epoch_->orb_gate[y];
      for(q = 0U; gate != 0U; q++, gate >>= 4)
        {
          lanes = (gate & 15U);
          if(lanes == 0U)
            continue;
          word = NativeTerrain_WORD(words + q);
          if(lanes != 15U)
            {
              mask = (((lanes & 1U) | ((lanes & 2U) << 3) |
                       ((lanes & 4U) << 6) | ((lanes & 8U) << 9)) * 15U);
              g_NATIVE_NIBBLE.shadow[dst + q] =
                (u16)((g_NATIVE_NIBBLE.shadow[dst + q] & ~mask) | (word & mask));
              g_NATIVE_NIBBLE.high[dst + q] =
                (u16)((g_NATIVE_NIBBLE.high[dst + q] & ~mask) | ((word >> 16) & mask));
            }
          else
            {
              g_NATIVE_NIBBLE.shadow[dst + q] = (u16)word;
              g_NATIVE_NIBBLE.high[dst + q] = (u16)(word >> 16);
            }
        }

      dst += PainterGeometry_PITCH;
      words += NativeTerrain_ROW_WORDS;
    }
}


static
void
_painter_replay_entry(PainterEpoch *epoch_, u32 entry_)
{
  const EpochStamp *stamp = &epoch_->entries[entry_];
  const PainterRecipe *recipe = &epoch_->recipes[entry_];
  PainterView view;
  u32 bit = (1U << entry_);

  assert((epoch_->applied & bit) == 0U);
  view.x = epoch_->camera_x;
  view.y = epoch_->camera_y;
  view.water = 0;
  view.origin = stamp->rect.origin;
  view.width = PainterGeometry_WIDTH;
  view.policy = NativeNibbleTerrain_NORMAL;
  _painter_taint_rect(&stamp->rect);
  _painter_select(&view);
  if(recipe->kind == PainterStampKind_SPRITE)
    {
      // Replay changes the planes, not R publication or hardware submission.
      _level_stamp_indexed(&recipe->source.sprite.member,
                           recipe->source.sprite.x,
                           recipe->source.sprite.y,
                           recipe->source.sprite.source_y,
                           recipe->source.sprite.rows,
                           1U,
                           recipe->source.sprite.material,
                           0);
    }
  else if(recipe->kind == PainterStampKind_ORB)
    {
      _painter_write_frozen_orb(epoch_, &recipe->source.tile.member);
    }
  else
    {
      assert(recipe->kind == PainterStampKind_FOREGROUND);
      _level_nibble_require(native_nibble_foreground_terrain_tile(&g_NATIVE_NIBBLE,
                                                                  &recipe->source.tile.member,
                                                                  &recipe->source.tile.blit),
                            "painter lease foreground");
    }

  epoch_->applied |= bit;
}


static
u32
_painter_next_sequence(const PainterEpoch *epoch_, u32 mask_, u32 *index_)
{
  while((*index_ < epoch_->count) && ((mask_ & (1U << *index_)) == 0U))
    (*index_)++;

  return (*index_ < epoch_->count) ? epoch_->entries[*index_].sequence : ~0U;
}


// Both lists are ordered by the same sequence. Materialized entries remain
// in the proof but no subsequent settlement may restore their earlier value.
static
void
_painter_replay(u32 first_mask_, u32 second_mask_)
{
  PainterView saved;
  u32 first = 0U;
  u32 second = 0U;
  u32 first_sequence;
  u32 second_sequence;

  first_mask_ &= ~g_PAINTER_EPOCHS[0].applied;
  second_mask_ &= ~g_PAINTER_EPOCHS[1].applied;
  if((first_mask_ | second_mask_) == 0U)
    return;
  saved.x = g_NATIVE_NIBBLE.camera_x;
  saved.y = g_NATIVE_NIBBLE.camera_y;
  saved.water = g_NATIVE_NIBBLE.water_y;
  saved.origin = g_NATIVE_NIBBLE.page_origin;
  saved.width = g_NATIVE_NIBBLE.clip_width;
  saved.policy = g_NATIVE_NIBBLE.terrain;
  first_sequence = _painter_next_sequence(&g_PAINTER_EPOCHS[0], first_mask_, &first);
  second_sequence = _painter_next_sequence(&g_PAINTER_EPOCHS[1], second_mask_, &second);
  while((first_sequence & second_sequence) != ~0U)
    {
      if(first_sequence < second_sequence)
        {
          _painter_replay_entry(&g_PAINTER_EPOCHS[0], first++);
          first_sequence = _painter_next_sequence(&g_PAINTER_EPOCHS[0], first_mask_, &first);
        }
      else
        {
          _painter_replay_entry(&g_PAINTER_EPOCHS[1], second++);
          second_sequence = _painter_next_sequence(&g_PAINTER_EPOCHS[1], second_mask_, &second);
        }
    }

  _painter_select(&saved);
}


static
u32
_painter_epoch_mask(const PainterEpoch *epoch_)
{
  return (epoch_->count == 0U) ? 0U : (~0U >> (32U - epoch_->count));
}


// A held draw (including the first draw after a load) observes the indexed
// state without advancing it. Keep the applied geometry for the next R.
static
void
_painter_materialize(void)
{
  _painter_settle_hud();
  _painter_replay(_painter_epoch_mask(&g_PAINTER_EPOCHS[0]),
                  _painter_epoch_mask(&g_PAINTER_EPOCHS[1]));
}


static
void
_painter_backoff(void)
{
  g_PAINTER_READMIT_BACKOFF = ((g_PAINTER_READMIT_BACKOFF == 0U) ? 1U :
                               (g_PAINTER_READMIT_BACKOFF * 2U));
  if(g_PAINTER_READMIT_BACKOFF > PainterGeometry_BACKOFF_LIMIT)
    g_PAINTER_READMIT_BACKOFF = PainterGeometry_BACKOFF_LIMIT;
  g_PAINTER_READMIT_WAIT = g_PAINTER_READMIT_BACKOFF;
}


// A lease that survived its whole re-admission paint ends the backoff.
static
void
_painter_confirm_readmit(void)
{
  if(!g_PAINTER_READMIT_FRESH)
    return;
  g_PAINTER_READMIT_FRESH = 0;
  g_PAINTER_READMIT_BACKOFF = 0U;
}


static
void
_painter_demote(void)
{
  if(!g_PAINTER_ACTIVE)
    return;
  _painter_materialize();
  _painter_clear_epoch(&g_PAINTER_EPOCHS[0]);
  _painter_clear_epoch(&g_PAINTER_EPOCHS[1]);
  g_PAINTER_ACTIVE = 0;
  g_NATIVE_HW_RECORD = 0;
  g_NATIVE_HW_RECORD_HUD = 0;
  g_NATIVE_HW_FRAME = 0;
  // Hardware HUD reached the display buffers behind the software certificate.
  native_present_forget_hud();
  // A condition that persists across re-admission must not buy a proof per paint.
  if(g_PAINTER_READMIT_FRESH)
    {
      g_PAINTER_READMIT_FRESH = 0;
      _painter_backoff();
    }
}


static
void
_painter_hold_bits(u32 first_, u32 end_)
{
  u32 i;
  u32 next;

  assert(end_ <= (PainterGeometry_HELD_WORDS * 32U));
  for(i = first_; i < end_; i = next)
    {
      next = ((i | 31U) + 1U);
      if(next > end_)
        next = end_;
      g_PAINTER_VIEW_HELD[i >> 5] |= ((~0U << (i & 31U)) &
                                      (~0U >> (31U - ((next - 1U) & 31U))));
    }
}


// The two linear 167-row views never overlap, and each R source word is the
// replica of its destination outside both: the third copy up to the inclusive
// replica end, the leading copy beyond it. Only replicated terrain writes
// reach those copies. Equality outside pending records therefore proves the
// page holds no indexed write that R will not remove, as at level admission.
static
int
_painter_page_matches(u32 page_)
{
  const NativeNibbleRecordPage *records = &g_NATIVE_RECORD_PAGES[page_];
  const NativeNibbleRecord *record;
  const u16 *low = g_NATIVE_NIBBLE.shadow;
  const u16 *high = g_NATIVE_NIBBLE.high;
  const u32 *view_low;
  const u32 *view_high;
  const u32 *source_low;
  const u32 *source_high;
  u32 first = ((u32)_level_background_origin() + (page_ * PainterGeometry_RING_STEP));
  u32 base = (first & ~1U);
  u32 end = (first + PainterGeometry_VIEW_WORDS);
  u32 split = (PainterGeometry_RING_LAST + (page_ * PainterGeometry_RING_STEP));
  u32 below = ((2U - page_) * PainterGeometry_RING_STEP);
  u32 above = ((page_ + 1U) * PainterGeometry_RING_STEP);
  int aligned = ((((unsigned long)low | (unsigned long)high) & 3UL) == 0UL);
  u32 index;
  u32 row;
  u32 start;
  u32 stop;
  u32 block;
  u32 held;
  u32 bit;
  u32 x;
  u32 source;
  u32 diff;

  assert((page_ < EpochDependencyLimit_PAGES) && (low != NULL) && (high != NULL));
  assert((first >= (PainterGeometry_RING_FIRST + (page_ * PainterGeometry_RING_STEP))) &&
         (first <= split));
  memset(g_PAINTER_VIEW_HELD, 0, sizeof(g_PAINTER_VIEW_HELD));
  _painter_hold_bits(0U, (first - base));
  _painter_hold_bits((end - base), (PainterGeometry_HELD_WORDS * 32U));
  for(index = 0U; index < records->count; index++)
    {
      record = &records->records[index];
      if((record->width & NativeNibble_RECORD_VALID) == 0U)
        continue;
      start = record->destination;
      for(row = 0U; row < (u32)(record->height & NativeNibble_RECORD_HEIGHT_MASK); row++)
        {
          stop = (start + (record->width & (NativeNibble_RECORD_VALID - 1U)));
          if((start < end) && (stop > first))
            _painter_hold_bits((((start < first) ? first : start) - base),
                               (((stop > end) ? end : stop) - base));
          start += PainterGeometry_PITCH;
        }
    }

  // Painter draws patch this ring endpoint from the planes (PainterSeam), as
  // R copies BB08 there; it never needs to match the replicated terrain.
  if(first == PainterGeometry_RING_FIRST)
    index = PainterGeometry_RING_FIRST;
  else
    index = ((first <= PainterGeometry_RING_LAST) ? PainterGeometry_RING_LAST :
             (PainterGeometry_RING_LAST + PainterGeometry_RING_STEP));
  if((index >= first) && (index < end))
    _painter_hold_bits((index - base), ((index - base) + 1U));

  for(block = 0U; block < PainterGeometry_HELD_WORDS; block++)
    {
      held = g_PAINTER_VIEW_HELD[block];
      x = (base + (block * 32U));
      if(held == ~0U)
        continue;
      if(aligned && (held == 0U) && (((x + 31U) <= split) || (x > split)))
        {
          source = ((x <= split) ? (x + below) : (x - above));
          view_low = (const u32 *)(low + x);
          view_high = (const u32 *)(high + x);
          source_low = (const u32 *)(low + source);
          source_high = (const u32 *)(high + source);
          diff = 0U;
          for(bit = 0U; bit < 16U; bit++)
            diff |= ((view_low[bit] ^ source_low[bit]) | (view_high[bit] ^ source_high[bit]));
          if(diff != 0U)
            return 0;
          continue;
        }

      for(bit = 0U; bit < 32U; bit++, x++)
        {
          if((held & (1U << bit)) != 0U)
            continue;
          source = ((x <= split) ? (x + below) : (x - above));
          if((low[x] != low[source]) || (high[x] != high[source]))
            return 0;
        }
    }

  return 1;
}


// Re-admit after the selected page's R (software). Both pages must equal a
// fresh admission outside the records still due for R; those software writes
// are physical, so taint them and R keeps copying them as software would.
static
void
_painter_readmit(void)
{
  const NativeNibbleRecordPage *page;
  const NativeNibbleRecord *record;
  u32 index;
  u32 page_index;
  u32 rows;
  u32 width;
  u32 backoff = g_PAINTER_READMIT_BACKOFF;

  assert(g_PAINTER_LEASE && !g_PAINTER_ACTIVE && _painter_is_empty());
  if(g_PAINTER_READMIT_WAIT != 0U)
    {
      g_PAINTER_READMIT_WAIT--;
      return;
    }

  if(!_painter_page_matches(0U) || !_painter_page_matches(1U))
    {
      _painter_backoff();
      return;
    }

  _painter_reset(1);
  g_PAINTER_READMIT_BACKOFF = backoff;
  g_PAINTER_READMIT_FRESH = 1;
  for(page_index = 0U; page_index < EpochDependencyLimit_PAGES; page_index++)
    {
      page = &g_NATIVE_RECORD_PAGES[page_index];
      for(index = 0U; index < page->count; index++)
        {
          record = &page->records[index];
          rows = (record->height & NativeNibble_RECORD_HEIGHT_MASK);
          width = (record->width & (NativeNibble_RECORD_VALID - 1U));
          if(((record->width & NativeNibble_RECORD_VALID) == 0U) || (rows == 0U) || (width == 0U))
            continue;
          _painter_taint_span(record->destination,
                              ((record->destination + ((rows - 1U) * PainterGeometry_PITCH)) +
                               (width - 1U)));
        }
    }

  // Software frames replaced the HUD in every display buffer.
  native_hw_forget_hud(&g_NATIVE_HW);
}


static
int
_painter_span_hits(const PainterEpoch *epoch_, u32 first_, u32 end_)
{
  return ((epoch_->count != 0U) && (first_ < end_) &&
          (first_ < epoch_->occupied.end) && (epoch_->occupied.first < end_));
}


static
int
_painter_either_span_hits(u32 first_, u32 end_)
{
  return (_painter_span_hits(&g_PAINTER_EPOCHS[0], first_, end_) ||
          _painter_span_hits(&g_PAINTER_EPOCHS[1], first_, end_));
}


// Admission proved containment in each stamp's immutable R. For this quick
// ordinary sweep, bound all scheduled R, including unused quads and padding.
// A held writer must miss both the destination and either source branch. An
// applied stamp forces a copy via the class taint even when other R can skip.
static
int
_painter_can_drop_page(u32 selected_)
{
  const PainterEpoch *epoch = &g_PAINTER_EPOCHS[selected_];
  const PainterEpoch *other = &g_PAINTER_EPOCHS[selected_ ^ 1U];
  const NativeNibbleRecordPage *page = &g_NATIVE_RECORD_PAGES[selected_];
  u32 origin = page->origin;
  u32 offset = (selected_ * PainterGeometry_RING_STEP);
  u32 first;
  u32 end;
  u32 upper;

  if((epoch->count == 0U) || (sCamY < 0) || (sCamY > 2048) ||
     (page->camera_y < 0) || (page->camera_y > 2048) ||
     ((page->camera_y + epoch->first_row) < sCamY) ||
     ((page->camera_y + epoch->end_row) > (sCamY + GAME_VIEW_H)) ||
     (origin < (offset + PainterGeometry_RING_FIRST)) ||
     (origin > (offset + PainterGeometry_RING_LAST)))
    return 0;
  if(_painter_span_hits(other, origin, (origin + (GAME_VIEW_H * PainterGeometry_PITCH))))
    return 0;

  // The first R source branch includes BB08; the second starts at 0AD5.
  first = (origin - offset);
  end = (first + (GAME_VIEW_H * PainterGeometry_PITCH));
  upper = (end < PainterGeometry_FOLD_FIRST) ? end : PainterGeometry_FOLD_FIRST;
  return (!_painter_either_span_hits((first + (2U * PainterGeometry_RING_STEP)),
                                    (upper + (2U * PainterGeometry_RING_STEP))) &&
          ((end <= PainterGeometry_FOLD_FIRST) ||
           !_painter_either_span_hits((PainterGeometry_FOLD_FIRST - PainterGeometry_RING_STEP),
                                     (end - PainterGeometry_RING_STEP))));
}


// Ceil(2^22 / 84), exact over the complete physical HIGH4 word range.
static
u32
_painter_row(u32 offset_)
{
  assert(offset_ < NativeNibble_HIGH_WORDS);
  return ((offset_ * 49933U) >> 22);
}


static
int
_painter_record_contains(const NativeNibbleRecordPage *page_, u32 slot_, const EpochRect *rect_)
{
  const NativeNibbleRecord *record = &page_->records[slot_];
  u32 offset = (u16)(record->destination - page_->origin);
  u32 row;
  u32 column;

  if(((record->width & NativeNibble_RECORD_VALID) == 0U) ||
     (offset >= (GAME_VIEW_H * PainterGeometry_PITCH)))
    return 0;
  row = _painter_row(offset);
  column = (offset - (row * PainterGeometry_PITCH));
  return ((rect_->first_quad >= column) &&
          (rect_->end_quad <= (column + (record->width & (NativeNibble_RECORD_VALID - 1U)))) &&
          (rect_->first_row >= row) &&
          (rect_->end_row <= (row + (record->height & NativeNibble_RECORD_HEIGHT_MASK))));
}


static
int
_painter_plan_restore(const EpochPage *page_, u32 wrapped_, u32 *mask_)
{
  const EpochStamp *stamp;
  EpochRect residue;
  s32 delta;
  u32 gap_end;
  size_t i;

  *mask_ = 0U;
  for(i = 0U; i < page_->count; i++)
    {
      stamp = &page_->stamps[i];
      if(stamp->action == EpochAction_DROP)
        continue;
      if(wrapped_ || (stamp->action != EpochAction_REPLAY) ||
         !_painter_record_contains(page_->records, stamp->slot, &stamp->rect))
        return 0;

      // Preflight validated the signed R crop. The record contains the
      // complete stamp before clipping, so only this prefix or suffix lives.
      residue = stamp->rect;
      delta = (sCamY - page_->records->camera_y);
      gap_end = g_NATIVE_NIBBLE.page_origin;
      if(delta > residue.first_row)
        {
          if(delta < residue.end_row)
            residue.end_row = (u8)delta;
        }
      else if((delta + GAME_VIEW_H) < residue.end_row)
        {
          if((delta + GAME_VIEW_H) > residue.first_row)
            residue.first_row = (u8)(delta + GAME_VIEW_H);
          gap_end += PainterGeometry_RING_STEP;
        }
      else
        return 0;

      // The gap repeats at every replica, including before page zero.
      // Keep these words in history without entering either view or
      // its restore sources. Wrapped sweeps still settle both pages.
      if((_painter_first_word(&residue) <
          (gap_end - (PainterGeometry_RING_STEP - PainterGeometry_VIEW_WORDS))) ||
         (_painter_end_word(&residue) > gap_end))
        return 0;
      *mask_ |= (1U << i);
    }

  return 1;
}


// Replay in the original order before R. If a clipped write could survive
// in either view, settle both journals and let software observe the planes.
static
void
_painter_restore(u32 selected_, u32 wrapped_)
{
  EpochSweep sweep;
  u32 other = (selected_ ^ 1U);
  u32 page;
  u32 masks[EpochDependencyLimit_PAGES];

  assert(selected_ < EpochDependencyLimit_PAGES);
  if(_painter_is_empty())
    return;
  if(!wrapped_ && _painter_can_drop_page(selected_))
    {
      _painter_clear_epoch(&g_PAINTER_EPOCHS[selected_]);
      return;
    }

  for(page = 0U; page < EpochDependencyLimit_PAGES; page++)
    {
      sweep.page[page].records = &g_NATIVE_RECORD_PAGES[page];
      sweep.page[page].stamps = g_PAINTER_EPOCHS[page].entries;
      sweep.page[page].count = g_PAINTER_EPOCHS[page].count;
    }

  sweep.camera_y = sCamY;
  sweep.selected = (u8)selected_;
  sweep.wrapped = (u8)wrapped_;
  if((epoch_preflight_sweep(&sweep) != EpochStatus_OK) ||
     !_painter_plan_restore(&sweep.page[selected_], wrapped_, &masks[selected_]) ||
     (wrapped_ && !_painter_plan_restore(&sweep.page[other], wrapped_, &masks[other])))
    {
      _painter_demote();
      return;
    }

  if(masks[selected_] != 0U)
    {
      masks[other] = 0U;
      _painter_replay(masks[0], masks[1]);
    }
  if(wrapped_ != 0U)
    _painter_clear_epoch(&g_PAINTER_EPOCHS[other]);
  _painter_clear_epoch(&g_PAINTER_EPOCHS[selected_]);
}


static
u32
_painter_edge_hits(const EpochEdgeSplits *splits_, const PainterEpoch *epoch_)
{
  u32 hits = 0U;
  u32 piece;
  u32 index;
  u32 bit;

  for(piece = 0U; piece < splits_->count; piece++)
    {
      if(_painter_span_hits(epoch_, splits_->pieces[piece].first, splits_->pieces[piece].end))
        break;
    }

  if(piece == splits_->count)
    return 0U;
  for(index = 0U; index < epoch_->count; index++)
    {
      bit = (1U << index);
      if(((epoch_->applied & bit) == 0U) && epoch_edge_has_hit(splits_, &epoch_->entries[index].rect))
        hits |= bit;
    }

  return hits;
}


// Settle before the first edge word is written. Closure marks any preceding
// writer needed to preserve painter order; subsequent edges ignore applied
// writes but R still sees their possible physical footprint.
static
void
_painter_edge(u16 origin_, s32 x_, s32 y_, u32 width_, u32 rows_)
{
  EpochDependencyPage pages[EpochDependencyLimit_PAGES];
  EpochDependencyMasks masks;
  const PainterEpoch *epoch;
  EpochRect rect;
  u32 page;

  if(_painter_is_empty())
    return;
  assert((x_ >= 0) && (y_ >= 0) && ((x_ & 3) == 0) && ((width_ & 3U) == 0U));
  assert((((u32)x_ + width_) <= PainterGeometry_PHYSICAL_WIDTH) &&
         (((u32)y_ + rows_) <= (GAME_VIEW_H + 31U)));
  rect.origin = origin_;
  rect.first_quad = (u8)((u32)x_ / 4U);
  rect.end_quad = (u8)(((u32)x_ + width_) / 4U);
  rect.first_row = (u8)y_;
  rect.end_row = (u8)((u32)y_ + rows_);
  if(epoch_edge_split(&g_PAINTER_EDGE_SPLITS, &rect) != EpochStatus_OK)
    {
      _painter_demote();
      return;
    }

  for(page = 0U; page < EpochDependencyLimit_PAGES; page++)
    {
      epoch = &g_PAINTER_EPOCHS[page];
      pages[page].stamps = epoch->entries;
      pages[page].count = epoch->count;
      pages[page].edge_hits = _painter_edge_hits(&g_PAINTER_EDGE_SPLITS, epoch);
    }

  if((pages[0].edge_hits | pages[1].edge_hits) == 0U)
    return;
  masks = epoch_dependency_close(pages);
  _painter_replay(masks.page[0], masks.page[1]);
}


static
int
_painter_rects_overlap(const EpochRect *a_, const EpochRect *b_)
{
  u32 a = _painter_first_word(a_);
  u32 b = _painter_first_word(b_);
  u32 aw = (a_->end_quad - a_->first_quad);
  u32 bw = (b_->end_quad - b_->first_quad);
  u32 ah = (a_->end_row - a_->first_row);
  u32 delta;
  u32 row;
  u32 lane;
  u32 swap;

  if((_painter_end_word(a_) <= b) || (_painter_end_word(b_) <= a))
    return 0;
  if(a_->origin == b_->origin)
    return ((a_->first_row < b_->end_row) && (b_->first_row < a_->end_row) &&
            (a_->first_quad < b_->end_quad) && (b_->first_quad < a_->end_quad));
  if(a > b)
    {
      swap = a;
      a = b;
      b = swap;
      swap = aw;
      aw = bw;
      bw = swap;
      ah = (b_->end_row - b_->first_row);
    }

  // With equal pitch, the later first row either meets this row or carries
  // into the next; all subsequent rows have the same horizontal offset.
  delta = (b - a);
  row = _painter_row(delta);
  lane = (delta - (row * PainterGeometry_PITCH));
  return (((row < ah) && (lane < aw)) ||
          (((row + 1U) < ah) && ((lane + bw) > PainterGeometry_PITCH)));
}


static
int
_painter_has_view_overlap(const EpochRect *rect_)
{
  const PainterEpoch *epoch;
  u32 first = _painter_first_word(rect_);
  u32 end = _painter_end_word(rect_);
  u32 page;
  u32 index;

  for(page = 0; page < EpochDependencyLimit_PAGES; page++)
    {
      epoch = &g_PAINTER_EPOCHS[page];
      if(!_painter_span_hits(epoch, first, end))
        continue;
      for(index = 0U; index < epoch->count; index++)
        {
          if(_painter_rects_overlap(&epoch->entries[index].rect, rect_))
            return 1;
        }
    }

  return 0;
}


static
void
_painter_capture_seam(void)
{
  EpochRect view;

  if(!g_PAINTER_ACTIVE)
    return;
  view.origin = g_NATIVE_NIBBLE.page_origin;
  view.first_quad = 0U;
  view.end_quad = (PainterGeometry_WIDTH / 4U);
  view.first_row = 0U;
  view.end_row = GAME_VIEW_H;
  if(_painter_has_view_overlap(&view))
    {
      _painter_demote();
      return;
    }

  painter_seam_capture(&g_PAINTER_SEAM,
                       g_NATIVE_NIBBLE.shadow,
                       g_NATIVE_NIBBLE.high,
                       view.origin,
                       g_NATIVE_NIBBLE.phase);
}


static
void
_painter_include_rect(PainterEpoch *epoch_, const EpochRect *rect_)
{
  u32 first = _painter_first_word(rect_);
  u32 end = _painter_end_word(rect_);

  if(epoch_->count == 0U)
    {
      epoch_->camera_x = g_NATIVE_NIBBLE.camera_x;
      epoch_->camera_y = g_NATIVE_NIBBLE.camera_y;
      epoch_->occupied.first = first;
      epoch_->occupied.end = end;
      epoch_->first_row = rect_->first_row;
      epoch_->end_row = rect_->end_row;
      return;
    }

  if(first < epoch_->occupied.first)
    epoch_->occupied.first = first;
  if(end > epoch_->occupied.end)
    epoch_->occupied.end = end;
  if(rect_->first_row < epoch_->first_row)
    epoch_->first_row = rect_->first_row;
  if(rect_->end_row > epoch_->end_row)
    epoch_->end_row = rect_->end_row;
}


static
PainterRecipe *
_painter_defer(u32 slot_, s32 first_, s32 end_, s32 top_, s32 bottom_)
{
  PainterEpoch *epoch = &g_PAINTER_EPOCHS[g_NATIVE_RECORD_PAGE];
  const NativeNibbleRecordPage *page = &g_NATIVE_RECORD_PAGES[g_NATIVE_RECORD_PAGE];
  EpochStamp *stamp = &epoch->entries[0];
  EpochRect rect;

  if((epoch->count == EpochDependencyLimit_STAMPS) || (slot_ >= page->count) ||
     (first_ < 0) || (end_ > PainterGeometry_PITCH) || (first_ >= end_) ||
     (top_ < 0) || (top_ >= bottom_) || (bottom_ > GAME_VIEW_H))
    return NULL;
  rect.origin = page->origin;
  rect.first_quad = (u8)first_;
  rect.end_quad = (u8)end_;
  rect.first_row = (u8)top_;
  rect.end_row = (u8)bottom_;
  if(!_painter_record_contains(page, slot_, &rect))
    return NULL;

  // Reserve the all-ones sequence for merge exhaustion. A live epoch may
  // outlast the other page, so only reset numbering with no retained writes.
  if(g_PAINTER_SEQUENCE == (~0U - 1U))
    {
      if(!_painter_is_empty())
        return NULL;
      g_PAINTER_SEQUENCE = 0U;
    }

  assert(page->origin == g_NATIVE_NIBBLE.page_origin);
  assert((epoch->count == 0U) || (epoch->entries[0].rect.origin == rect.origin));
  _painter_include_rect(epoch, &rect);
  stamp = &epoch->entries[epoch->count];
  stamp->sequence = ++g_PAINTER_SEQUENCE;
  stamp->rect = rect;
  stamp->slot = (u16)slot_;
  stamp->action = EpochAction_PENDING;
  return &epoch->recipes[epoch->count++];
}


static
int
_painter_layer_row_has_ink(const IndexedCelMember *member_, u32 layer_, u32 y_, u32 first_, u32 end_)
{
  IndexedCelLayer layer;
  IndexedCelRow row;
  IndexedCelPacket packet;
  u32 offset = 0U;
  u32 y;
  u32 begin;

  // Refuse to shrink the write footprint if the source cannot be proved empty.
  if(indexed_cel_layer(member_, &layer, layer_) != IndexedCelStatus_OK)
    return 1;
  for(y = 0U; y <= y_; y++)
    {
      if(indexed_cel_row_init(&row,
                              (layer.pdat + offset),
                              (layer.pdat_bytes - offset),
                              member_->width) != IndexedCelStatus_OK)
        return 1;
      offset += row.row_bytes;
    }

  while(row.column < end_)
    {
      begin = row.column;
      if(indexed_cel_packet_next(&row, &packet) != IndexedCelStatus_OK)
        return 1;
      if(packet.kind == IndexedCel_PACKET_EOL)
        break;
      if((packet.kind != IndexedCel_PACKET_SKIP) && ((begin + packet.count) > first_))
        return 1;
    }

  return 0;
}


static
int
_painter_tail_has_ink(const IndexedCelMember *member_, u32 row_, u32 first_, u32 end_)
{
  u32 slot = (((unsigned long)member_->bytes >> 4) & (PainterGeometry_TAIL_SLOTS - 1U));
  PainterTail *tail = &g_PAINTER_TAILS[slot];
  u32 layer;

  if((tail->member == member_->bytes) && (tail->row == row_) &&
     (tail->first == first_) && (tail->end == end_))
    return tail->ink;
  tail->member = member_->bytes;
  tail->row = row_;
  tail->first = first_;
  tail->end = end_;
  tail->ink = 0;
  for(layer = 0U; layer < member_->layer_count; layer++)
    {
      if(_painter_layer_row_has_ink(member_, layer, row_, first_, end_))
        {
          tail->ink = 1;
          break;
        }
    }

  return tail->ink;
}


static
void
_painter_clip_sprite(PainterSpriteBounds *bounds_,
                     const IndexedCelMember *member_,
                     s32 x_,
                     s32 y_,
                     u32 rows_,
                     int sprite_)
{
  s32 phase = (s32)g_NATIVE_NIBBLE.phase;
  s32 clip = (s32)g_NATIVE_NIBBLE.clip_width;
  s32 mode;
  s32 source_left;
  s32 visible_end;

  bounds_->physical_x = (x_ + phase);
  bounds_->first = 0;
  bounds_->end = member_->width;
  bounds_->top = (y_ < 0) ? 0 : y_;
  bounds_->bottom = (y_ + (s32)rows_);
  if(sprite_)
    {
      mode = (s32)((u32)(x_ + g_NATIVE_NIBBLE.camera_x) & 3U);
      source_left = (bounds_->physical_x - mode);
      if(source_left < 0)
        bounds_->first = -source_left;
      visible_end = ((phase ? PainterGeometry_WIDTH : GAME_SCREEN_W) - source_left);
      if(bounds_->end > visible_end)
        bounds_->end = visible_end;
      if((member_->flags & IndexedCel_MEMBER_MASKED) != 0U)
        bounds_->physical_x -= mode;
      clip = PainterGeometry_PHYSICAL_WIDTH;
    }

  if((bounds_->first + bounds_->physical_x) < 0)
    bounds_->first = -bounds_->physical_x;
  if((bounds_->end + bounds_->physical_x) > clip)
    bounds_->end = (clip - bounds_->physical_x);
  if(bounds_->bottom > GAME_VIEW_H)
    bounds_->bottom = GAME_VIEW_H;
}


static
void
_painter_clip_empty_tail(PainterSpriteBounds *bounds_,
                         const IndexedCelMember *member_,
                         const NativeNibbleRecordPage *page_,
                         u32 slot_,
                         s32 y_,
                         u32 source_y_)
{
  const NativeNibbleRecord *record = &page_->records[slot_];
  u32 offset = (u16)(record->destination - page_->origin);
  u32 bottom;

  if(((record->width & NativeNibble_RECORD_VALID) == 0U) ||
     (offset >= (GAME_VIEW_H * PainterGeometry_PITCH)))
    return;
  bottom = (_painter_row(offset) + (record->height & NativeNibble_RECORD_HEIGHT_MASK));
  if(((u32)bounds_->bottom == (bottom + 1U)) &&
     !_painter_tail_has_ink(member_,
                            (source_y_ + (u32)((s32)bottom - y_)),
                            (u32)bounds_->first,
                            (u32)bounds_->end))
    bounds_->bottom--;
}


static
int
_painter_defer_sprite(const IndexedCelMember *member_,
                      s32                     x_,
                      s32                     y_,
                      u32                     source_y_,
                      u32                     rows_,
                      u32                     repeat_,
                      u32                     material_,
                      u32                     slot_)
{
  const NativeNibbleRecordPage *page = &g_NATIVE_RECORD_PAGES[g_NATIVE_RECORD_PAGE];
  int sprite = _level_is_sprite_member(member_);
  PainterSpriteBounds bounds;
  s32 hardware_first = (x_ < 0) ? -x_ : 0;
  PainterRecipe *recipe;

  if((repeat_ != 1U) || (!sprite && !g_NATIVE_FONT_QUEUE))
    return 0;
  _painter_clip_sprite(&bounds, member_, x_, y_, rows_, sprite);
  // A plain sprite may have a left source crop rounded farther inward than
  // the hardware rectangle. Never submit the extra pixels in that case.
  if(sprite && ((member_->flags & IndexedCel_MEMBER_MASKED) == 0U) &&
     (bounds.first > hardware_first) && (hardware_first < member_->width) &&
     (x_ < GAME_SCREEN_W) && (bounds.top < bounds.bottom) && (member_->layer_count != 0U))
    return 0;
  if((bounds.first >= bounds.end) || (bounds.top >= bounds.bottom) || (member_->layer_count == 0U))
    return 1;
  if(((material_ == 0U) && (member_->bytes == g_NATIVE_NIBBLE.cache_owner)) ||
     (page->count != (slot_ + 1U)))
    return 0;
  if((member_->flags & IndexedCel_MEMBER_MASKED) != 0U)
    _painter_clip_empty_tail(&bounds, member_, page, slot_, y_, source_y_);
  if(bounds.top >= bounds.bottom)
    return 1;
  recipe = _painter_defer(slot_,
                          ((bounds.physical_x + bounds.first) / 4),
                          ((bounds.physical_x + (bounds.end + 3)) / 4),
                          bounds.top,
                          bounds.bottom);
  if(recipe == NULL)
    return 0;
  recipe->kind = PainterStampKind_SPRITE;
  recipe->source.sprite.member = *member_;
  recipe->source.sprite.x = x_;
  recipe->source.sprite.y = y_;
  recipe->source.sprite.source_y = source_y_;
  recipe->source.sprite.rows = rows_;
  recipe->source.sprite.material = material_;
  return 1;
}


static
int
_painter_defer_foreground(const NativeTerrainTile      *member_,
                          const NativeNibbleForeground *blit_,
                          u32                            slot_)
{
  u32 delta = (u16)(blit_->destination - g_NATIVE_NIBBLE.page_origin);
  s32 top = (s32)_painter_row(delta);
  s32 first = (s32)(delta - ((u32)top * PainterGeometry_PITCH));
  PainterRecipe *recipe = _painter_defer(slot_,
                                         first,
                                         (first + blit_->width_quads),
                                         top,
                                         (top + blit_->height));

  if(recipe == NULL)
    return 0;
  recipe->kind = PainterStampKind_FOREGROUND;
  recipe->source.tile.member = *member_;
  recipe->source.tile.blit = *blit_;
  return 1;
}


static
u32
_painter_orb_coverage(const NativeTerrainTile *member_, u32 row_)
{
  const u8 *coverage = member_->coverage;

  if(coverage == NULL)
    return ~0U;
  coverage += (row_ * NativeTerrain_ROW_MASK_BYTES);
  return ((u32)coverage[0] | ((u32)coverage[1] << 8) |
          ((u32)coverage[2] << 16) | ((u32)coverage[3] << 24));
}


// Collapse indexed >=127 to one gate bit per lane for both quads of one
// big-endian word: XOR finds exactly 127 and HIGH4 bit3 finds 128..255. The
// multiply gathers lanes 0,4,8,12 of each halfword without carries, leaving
// the second (low) halfword in bits 0..3 and the first in bits 16..19.
static
u32
_painter_orb_pair_lanes(u32 lo_, u32 hi_)
{
  u32 d = ((lo_ ^ 0xffffffffU) | (hi_ ^ 0x77777777U));

  d |= (d >> 2);
  d |= (d >> 1);
  return (((((~d & 0x11111111U) | ((hi_ & 0x88888888U) >> 3)) * 0x249U) >> 9) & 0x000f000fU);
}


// Gate bit (4q + lane) for the eight quads at lo_/hi_, two quads per word read.
// An odd row start also reads the unused quads on either side. Words whose
// lanes the source never covers stay zero: the caller masks the final gate by
// that coverage after the lane-local actor corrections.
static
u32
_painter_orb_row_gate(const u16 *lo_, const u16 *hi_, u32 coverage_)
{
  u32 odd = (u32)(((unsigned long)lo_ >> 1) & 1UL);
  const u16 *lo = (lo_ - odd);
  const u16 *hi = (hi_ - odd);
#if defined(NATIVE_TERRAIN_SWAP_WORDS)
  int direct = 0;
#else
  int direct = ((((unsigned long)lo | (unsigned long)hi) & 3UL) == 0UL);
#endif
  u32 gate = 0U;
  u32 lead;
  u32 low;
  u32 high;
  u32 pair;
  u32 k;

  for(k = 0U; k < (4U + odd); k++)
    {
      // Word k holds quads (2k - odd) and (2k + 1 - odd).
      lead = ((odd != 0U) && (k == 0U));
      if((coverage_ & (lead ? 0x0000000fU : (0xffU << ((8U * k) - (4U * odd))))) == 0U)
        continue;
      if(direct)
        {
          low = ((const u32 *)lo)[k];
          high = ((const u32 *)hi)[k];
        }
      else
        {
          low = (((u32)lo[2U * k] << 16) | lo[(2U * k) + 1U]);
          high = (((u32)hi[2U * k] << 16) | hi[(2U * k) + 1U]);
        }

      pair = _painter_orb_pair_lanes(low, high);
      pair = ((pair >> 16) | ((pair & 15U) << 4));
      gate |= (lead ? (pair >> 4) : (pair << ((8U * k) - (4U * odd))));
    }

  return gate;
}


static
int
_painter_orb_apply_actor(const PainterRecipe *recipe_)
{
  const struct PainterSprite *sprite = &recipe_->source.sprite;
  NativeHwCommand command;

  if(recipe_->kind != PainterStampKind_SPRITE)
    return 0;
  command.member = sprite->member;
  command.x = (sprite->x + (s32)g_NATIVE_NIBBLE.phase);
  if((command.member.flags & IndexedCel_MEMBER_MASKED) != 0U)
    command.x -= (s32)((u32)(sprite->x + g_NATIVE_NIBBLE.camera_x) & 3U);
  command.y = sprite->y;
  command.source_y = sprite->source_y;
  command.rows = sprite->rows;
  command.repeat_x = 1U;
  command.material = sprite->material;
  command.queue_flags = 0U;
  return native_hw_painter_orb_actor(g_PAINTER_ORB_GATE, &command, PainterGeometry_ORB_X);
}


static
int
_painter_frozen_orb(const NativeTerrainTile *member_)
{
  PainterEpoch *epoch = &g_PAINTER_EPOCHS[g_NATIVE_RECORD_PAGE];
  const NativeNibbleRecordPage *records = &g_NATIVE_RECORD_PAGES[g_NATIVE_RECORD_PAGE];
  u32 dst = (g_NATIVE_NIBBLE.page_origin +
             ((PainterGeometry_PITCH * PainterGeometry_ORB_Y) + PainterGeometry_ORB_QUAD));
  PainterRecipe *orb;
  EpochRect rect;
  u32 y;
  u32 i;
  u32 any = 0U;
  u32 coverage[NativeHw_ORB_ROWS];

  assert((epoch->applied == 0U) && !g_PAINTER_ORB_VALID);
  if(member_->words == NULL)
    {
      memset(g_PAINTER_ORB_GATE, 0, sizeof(g_PAINTER_ORB_GATE));
      g_PAINTER_ORB_VALID = 1;
      return 1;
    }

  rect.origin = g_NATIVE_NIBBLE.page_origin;
  rect.first_quad = PainterGeometry_ORB_QUAD;
  rect.end_quad = (PainterGeometry_ORB_QUAD + PainterGeometry_ORB_QUADS);
  rect.first_row = PainterGeometry_ORB_Y;
  rect.end_row = (PainterGeometry_ORB_Y + NativeHw_ORB_ROWS);
  for(y = 0U; y < NativeHw_ORB_ROWS; y++, dst += PainterGeometry_PITCH)
    {
      coverage[y] = _painter_orb_coverage(member_, y);
      g_PAINTER_ORB_GATE[y] = ((coverage[y] == 0U) ? 0U :
                               _painter_orb_row_gate(&g_NATIVE_NIBBLE.shadow[dst],
                                                     &g_NATIVE_NIBBLE.high[dst],
                                                     coverage[y]));
    }

  for(i = 0U; i < epoch->count; i++)
    {
      if(_painter_rects_overlap(&epoch->entries[i].rect, &rect) &&
         !_painter_orb_apply_actor(&epoch->recipes[i]))
        return 0;
    }

  for(y = 0U; y < NativeHw_ORB_ROWS; y++)
    {
      g_PAINTER_ORB_GATE[y] &= coverage[y];
      any |= g_PAINTER_ORB_GATE[y];
    }

  if(any != 0U)
    {
      orb = _painter_defer((records->count - 1U),
                           rect.first_quad,
                           rect.end_quad,
                           rect.first_row,
                           rect.end_row);
      if(orb == NULL)
        return 0;
      orb->kind = PainterStampKind_ORB;
      orb->source.tile.member = *member_;
      memcpy(epoch->orb_gate, g_PAINTER_ORB_GATE, sizeof(epoch->orb_gate));
    }

  g_PAINTER_ORB_VALID = 1;
  return 1;
}
