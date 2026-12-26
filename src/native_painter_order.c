// Proves when pending physical writes can be deferred past restores or dry edges.

#include "native_painter_order.h"

#include "assert.h"

enum EpochGeometry
{
  EPOCH_STRIDE_QUADS = 84,
  EPOCH_WORLD_ROWS = 167,
  EPOCH_CORE_QUADS = 81,
  EPOCH_RECORD_MAX_QUADS = 82,
  EPOCH_BACKGROUND_FIRST = 0x0ad4,
  EPOCH_BACKGROUND_LAST = 0x4590,
  EPOCH_PAGE_QUADS = (EPOCH_BACKGROUND_LAST - EPOCH_BACKGROUND_FIRST),
  EPOCH_FOLD_FIRST = (EPOCH_BACKGROUND_LAST + 1),
  EPOCH_RAW_END = (EPOCH_FOLD_FIRST + EPOCH_PAGE_QUADS),
  // Bottom edge batches constrain their last origin to BACKGROUND_LAST.
  EPOCH_EDGE_RAW_LAST = ((EPOCH_BACKGROUND_LAST + ((EPOCH_WORLD_ROWS - 1) * EPOCH_STRIDE_QUADS)) +
                         (EPOCH_CORE_QUADS - 1)),
  EPOCH_Y_MIN = -32768,
  EPOCH_Y_MAX = 32767,
  EPOCH_ROW_RECIPROCAL = 49933,
  EPOCH_ROW_SHIFT = 22
};

typedef struct EpochBounds
{
  EpochSpan page[EpochDependencyLimit_PAGES];
} EpochBounds;

typedef struct DependencyWrite
{
  const EpochRect *rect;
  u32              first;
  u32              end;
} DependencyWrite;

// Only intentionally unmaterialized entries are hazards for a sweep.
static
EpochStatus
_collect_bounds(EpochBounds *bounds_, const EpochSweep *sweep_);

static
EpochStatus
_collect_page(EpochSpan *bound_, const EpochSweep *sweep_, u32 page_);

static
int
_is_scheduled(const EpochSweep *sweep_, u32 page_);

static
int
_is_page(const EpochPage *page_, u32 index_);

static
int
_is_stamp(const EpochPage *page_, size_t index_);

static
int
_has_unique_sequence(const EpochSweep *sweep_);

static
void
_widen_span(EpochSpan *span_, const EpochRect *rect_);

static
u32
_first_word(const EpochRect *rect_);

static
u32
_end_word(const EpochRect *rect_);

static
int
_is_rect(const EpochRect *rect_);

static
EpochStatus
_stamp_action(EpochAction *action_, const EpochPage *page_, const EpochStamp *stamp_, s32 camera_y_);

static
EpochStatus
_restore_rect(EpochRect *rect_, const EpochPage *page_, u32 slot_, s32 camera_y_);

static
EpochStatus
_preflight_copies(const EpochSweep  *sweep_,
                  const EpochBounds *hazards_,
                  u32                page_);

static
int
_has_source_hazard(const EpochRect *rect_, const EpochSpan *bound_, u32 page_);

// Restrict the unshifted rectangle to the indicated physical branch first.
static
int
_is_shifted_hit(const EpochRect *rect_,
                const EpochSpan *span_,
                const EpochSpan *domain_,
                s32              shift_);

static
int
_is_rect_hit(const EpochRect *rect_, const EpochSpan *span_);

static
EpochStatus
_preflight_replay(const EpochSweep *sweep_, const EpochBounds *hazards_);

static
void
_mark_scheduled(const EpochSweep *sweep_, u32 page_);

static
int
_edge_word_rect(EpochEdgeWords *words_, const EpochRect *rect_, u32 quad_limit_);

static
void
_edge_append_replicas(EpochEdgeSplits *splits_, u32 first_, u32 end_, u32 width_);

static
void
_edge_split_seam(EpochEdgeSplits *splits_, const EpochEdgeWords *words_);

static
int
_edge_words_have_hit(const EpochEdgeWords *a_, const EpochEdgeWords *b_);

// The reciprocal is exact on the whole physical HIGH4 word range.
static
u32
_edge_row(u32 words_);

static
u32
_slot_bits(size_t count_);

static
size_t
_latest_page(const EpochDependencyPage pages_[EpochDependencyLimit_PAGES],
             const size_t              remaining_[EpochDependencyLimit_PAGES]);

static
void
_add_earlier_hits(EpochDependencyMasks      *mask_,
                  const EpochDependencyPage  pages_[EpochDependencyLimit_PAGES],
                  const u32                  live_[EpochDependencyLimit_PAGES],
                  const EpochRect           *later_);

static
u32
_find_hits(const DependencyWrite *later_,
           const EpochStamp      *stamps_,
           u32                    candidates_);

static
int
_has_overlap(const DependencyWrite *later_,
             const EpochRect       *earlier_);

static
void
_describe_write(DependencyWrite *write_,
                const EpochRect *rect_);

static
int
_has_word_overlap(const DependencyWrite *a_,
                  const DependencyWrite *b_);

EpochStatus
epoch_preflight_sweep(const EpochSweep *sweep_)
{
  EpochBounds hazards;
  EpochStatus status = _collect_bounds(&hazards, sweep_);
  u32 other;

  if(status != EpochStatus_OK)
    return status;
  other = (sweep_->selected ^ 1U);
  if(sweep_->wrapped != 0U)
    {
      status = _preflight_copies(sweep_, &hazards, other);
      if(status != EpochStatus_OK)
        return status;
    }

  status = _preflight_copies(sweep_, &hazards, sweep_->selected);
  if(status != EpochStatus_OK)
    return status;
  status = _preflight_replay(sweep_, &hazards);
  if(status != EpochStatus_OK)
    return status;
  if(sweep_->wrapped != 0U)
    _mark_scheduled(sweep_, other);
  _mark_scheduled(sweep_, sweep_->selected);
  return EpochStatus_OK;
}


EpochStatus
epoch_edge_split(EpochEdgeSplits *splits_, const EpochRect *raw_)
{
  EpochEdgeWords words;

  if(splits_ == NULL)
    return EpochStatus_UNKNOWN;
  splits_->count = 0U;
  if((!_edge_word_rect(&words, raw_, EPOCH_CORE_QUADS)) ||
     (words.first < EPOCH_BACKGROUND_FIRST) || (words.end > (EPOCH_EDGE_RAW_LAST + 1U)))
    return EpochStatus_UNKNOWN;
  if(words.end <= EPOCH_FOLD_FIRST)
    _edge_append_replicas(splits_, words.first, words.end, words.width);
  else if(words.first >= EPOCH_FOLD_FIRST)
    _edge_append_replicas(splits_, (words.first - EPOCH_PAGE_QUADS),
                          (words.end - EPOCH_PAGE_QUADS), words.width);
  else
    _edge_split_seam(splits_, &words);
  return EpochStatus_OK;
}


int
epoch_edge_has_hit(const EpochEdgeSplits *splits_, const EpochRect *pending_)
{
  EpochEdgeWords words;
  u32 i;

  if((splits_ == NULL) || (splits_->count == 0U) ||
     (splits_->count > EpochEdgeLimit_PIECES) ||
     (!_edge_word_rect(&words, pending_, EPOCH_STRIDE_QUADS)) ||
     (words.end > NativeNibble_HIGH_WORDS))
    return 1;
  for(i = 0U; i < splits_->count; i++)
    {
      if(_edge_words_have_hit(&words, &splits_->pieces[i]))
        return 1;
    }

  return 0;
}


EpochDependencyMasks
epoch_dependency_close(const EpochDependencyPage pages_[EpochDependencyLimit_PAGES])
{
  EpochDependencyMasks mask;
  size_t remaining[EpochDependencyLimit_PAGES];
  size_t page;
  u32 live[EpochDependencyLimit_PAGES];
  u32 bit;

  assert(pages_ != NULL);
  for(page = 0U; page < EpochDependencyLimit_PAGES; page++)
    {
      remaining[page] = pages_[page].count;
      live[page] = _slot_bits(remaining[page]);
      mask.page[page] = pages_[page].edge_hits;
      assert((remaining[page] == 0U) || (pages_[page].stamps != NULL));
      assert((mask.page[page] & ~live[page]) == 0U);
    }

  // Live bits identify earlier (unvisited) writers. No visited writer can
  // gain a mark from an earlier writer, so a single reverse merge suffices.
  while(((mask.page[0] & live[0]) | (mask.page[1] & live[1])) != 0U)
    {
      page = _latest_page(pages_, remaining);
      remaining[page]--;
      bit = ((u32)1U << remaining[page]);
      live[page] ^= bit;
      if((mask.page[page] & bit) != 0U)
        _add_earlier_hits(&mask, pages_, live, &pages_[page].stamps[remaining[page]].rect);
    }

  return mask;
}


static
EpochStatus
_collect_bounds(EpochBounds *bounds_, const EpochSweep *sweep_)
{
  EpochStatus status;
  u32 page;

  if((sweep_ == NULL) || (sweep_->selected >= EpochDependencyLimit_PAGES) ||
     (sweep_->camera_y < EPOCH_Y_MIN) || (sweep_->camera_y > (EPOCH_Y_MAX - EPOCH_WORLD_ROWS)))
    return EpochStatus_UNKNOWN;
  for(page = 0; page < EpochDependencyLimit_PAGES; page++)
    {
      status = _collect_page(&bounds_->page[page], sweep_, page);
      if(status != EpochStatus_OK)
        return status;
    }

  return _has_unique_sequence(sweep_) ? EpochStatus_OK : EpochStatus_UNKNOWN;
}


static
EpochStatus
_collect_page(EpochSpan *bound_, const EpochSweep *sweep_, u32 page_)
{
  const EpochPage *page = &sweep_->page[page_];
  int scheduled = _is_scheduled(sweep_, page_);
  EpochAction action;
  EpochStatus status;
  size_t entry;

  if(!_is_page(page, page_))
    return EpochStatus_UNKNOWN;
  bound_->first = 0;
  bound_->end = 0;
  for(entry = 0; entry < page->count; entry++)
    {
      if(!_is_stamp(page, entry))
        return EpochStatus_UNKNOWN;
      if(scheduled)
        {
          status = _stamp_action(&action, page, &page->stamps[entry], sweep_->camera_y);
          if(status != EpochStatus_OK)
            return status;
          if(action != EpochAction_DROP)
            continue;
        }

      _widen_span(bound_, &page->stamps[entry].rect);
    }

  return EpochStatus_OK;
}


static
int
_is_scheduled(const EpochSweep *sweep_, u32 page_)
{
  return ((sweep_->wrapped != 0U) || (page_ == sweep_->selected));
}


static
int
_is_page(const EpochPage *page_, u32 index_)
{
  const NativeNibbleRecordPage *records = page_->records;
  u32 offset = (index_ * EPOCH_PAGE_QUADS);

  if((records == NULL) || (records->count > NativeNibble_RECORD_CAPACITY) ||
     (page_->count > NativeNibble_RECORD_CAPACITY) ||
     ((page_->count != 0U) && (page_->stamps == NULL)))
    return 0;
  // A never-used R page may have an unset origin.
  return ((records->count == 0U) ||
          ((records->origin >= (offset + EPOCH_BACKGROUND_FIRST)) &&
           (records->origin <= (offset + EPOCH_BACKGROUND_LAST))));
}


static
int
_is_stamp(const EpochPage *page_, size_t index_)
{
  const EpochStamp *stamp = &page_->stamps[index_];

  return ((stamp->slot < page_->records->count) && (stamp->action == EpochAction_PENDING) &&
          (stamp->rect.origin == page_->records->origin) && (_is_rect(&stamp->rect)) &&
          (_end_word(&stamp->rect) <= NativeNibble_HIGH_WORDS) &&
          ((index_ == 0U) || (page_->stamps[(index_ - 1U)].sequence < stamp->sequence)));
}


static
int
_has_unique_sequence(const EpochSweep *sweep_)
{
  const EpochPage *first = &sweep_->page[0];
  const EpochPage *second = &sweep_->page[1];
  size_t left = 0;
  size_t right = 0;

  while((left < first->count) && (right < second->count))
    {
      if(first->stamps[left].sequence == second->stamps[right].sequence)
        return 0;
      if(first->stamps[left].sequence < second->stamps[right].sequence)
        left++;
      else
        right++;
    }

  return 1;
}


static
void
_widen_span(EpochSpan *span_, const EpochRect *rect_)
{
  u32 first = _first_word(rect_);
  u32 end = _end_word(rect_);

  assert(first < end);
  if((span_->end == 0U) || (first < span_->first))
    span_->first = first;
  if(end > span_->end)
    span_->end = end;
}


static
u32
_first_word(const EpochRect *rect_)
{
  return ((rect_->origin + (EPOCH_STRIDE_QUADS * (u32)rect_->first_row)) + rect_->first_quad);
}


static
u32
_end_word(const EpochRect *rect_)
{
  return ((rect_->origin + (EPOCH_STRIDE_QUADS * (rect_->end_row - 1U))) + rect_->end_quad);
}


static
int
_is_rect(const EpochRect *rect_)
{
  return ((rect_->first_quad < rect_->end_quad) && (rect_->end_quad <= EPOCH_STRIDE_QUADS) &&
          (rect_->first_row < rect_->end_row) && (rect_->end_row <= EPOCH_WORLD_ROWS));
}


static
EpochStatus
_stamp_action(EpochAction *action_, const EpochPage *page_, const EpochStamp *stamp_, s32 camera_y_)
{
  EpochRect copy;
  EpochStatus status = _restore_rect(&copy, page_, stamp_->slot, camera_y_);
  const EpochRect *write = &stamp_->rect;

  if(status != EpochStatus_OK)
    return status;
  *action_ = EpochAction_REPLAY;
  if((copy.first_row < copy.end_row) && (copy.first_row <= write->first_row) &&
     (copy.end_row >= write->end_row) && (copy.first_quad <= write->first_quad) &&
     (copy.end_quad >= write->end_quad))
    *action_ = EpochAction_DROP;
  return EpochStatus_OK;
}


static
EpochStatus
_restore_rect(EpochRect *rect_, const EpochPage *page_, u32 slot_, s32 camera_y_)
{
  const NativeNibbleRecord *record = &page_->records->records[slot_];
  u32 width = (record->width & (NativeNibble_RECORD_VALID - 1U));
  s32 height = (record->height & NativeNibble_RECORD_HEIGHT_MASK);
  s32 view_end = (camera_y_ + EPOCH_WORLD_ROWS);
  s32 world_y;
  s32 delta;
  u32 diff;
  u32 row;
  u32 quad;

  rect_->first_row = 0;
  rect_->end_row = 0;
  if((record->width & NativeNibble_RECORD_VALID) == 0U)
    return EpochStatus_OK;
  diff = (u16)(record->destination - page_->records->origin);
  row = (diff / EPOCH_STRIDE_QUADS);
  quad = (diff % EPOCH_STRIDE_QUADS);
  world_y = (page_->records->camera_y + (s32)row);
  // Reject nonordinary row spills and signed-Y narrowing, not canonical errors.
  if((row >= EPOCH_WORLD_ROWS) || (quad >= EPOCH_CORE_QUADS) ||
     (width > EPOCH_RECORD_MAX_QUADS) || ((quad + width) > EPOCH_STRIDE_QUADS) ||
     ((row + (u32)height) > EPOCH_WORLD_ROWS) || ((world_y + height) > EPOCH_Y_MAX))
    return EpochStatus_UNKNOWN;
  if(world_y < camera_y_)
    {
      delta = (camera_y_ - world_y);
      if(delta > EPOCH_Y_MAX)
        return EpochStatus_UNKNOWN;
      height -= delta;
      row += (u32)delta;
    }
  else if(world_y > view_end)
    {
      return EpochStatus_OK;
    }
  else if((world_y + height) > view_end)
    {
      height = (view_end - world_y);
    }

  if((height <= 0) || (width == 0U))
    return EpochStatus_OK;
  rect_->origin = page_->records->origin;
  rect_->first_quad = (u8)quad;
  rect_->end_quad = (u8)(quad + width);
  rect_->first_row = (u8)row;
  rect_->end_row = (u8)(row + (u32)height);
  return (_end_word(rect_) <= NativeNibble_HIGH_WORDS) ? EpochStatus_OK : EpochStatus_UNKNOWN;
}


static
EpochStatus
_preflight_copies(const EpochSweep  *sweep_,
                  const EpochBounds *hazards_,
                  u32                page_)
{
  const EpochPage *page = &sweep_->page[page_];
  u32 other = (page_ ^ 1U);
  EpochStatus status;
  EpochRect copy;
  u32 slot;

  for(slot = 0; slot < page->records->count; slot++)
    {
      status = _restore_rect(&copy, page, slot, sweep_->camera_y);
      if(status != EpochStatus_OK)
        return status;
      if(copy.first_row == copy.end_row)
        continue;
      if((_has_source_hazard(&copy, &hazards_->page[0], page_)) ||
         (_has_source_hazard(&copy, &hazards_->page[1], page_)))
        return EpochStatus_SOURCE;
      if((!_is_scheduled(sweep_, other)) && (_is_rect_hit(&copy, &hazards_->page[other])))
        return EpochStatus_DESTINATION;
    }

  return EpochStatus_OK;
}


static
int
_has_source_hazard(const EpochRect *rect_, const EpochSpan *bound_, u32 page_)
{
  u32 offset = (page_ * EPOCH_PAGE_QUADS);
  EpochSpan before_fold;
  EpochSpan after_fold;

  if(bound_->first == bound_->end)
    return 0;
  // D = B + page*M. Sources are B+2*M through BB08 inclusive, B-M thereafter.
  before_fold.first = (EPOCH_BACKGROUND_FIRST + offset);
  before_fold.end = (EPOCH_FOLD_FIRST + offset);
  after_fold.first = before_fold.end;
  after_fold.end = (EPOCH_RAW_END + offset);
  return ((_is_shifted_hit(rect_, bound_, &before_fold, ((2 * EPOCH_PAGE_QUADS) - (s32)offset))) ||
          (_is_shifted_hit(rect_, bound_, &after_fold, -(EPOCH_PAGE_QUADS + (s32)offset))));
}


static
int
_is_shifted_hit(const EpochRect *rect_,
                const EpochSpan *span_,
                const EpochSpan *domain_,
                s32              shift_)
{
  s32 first = ((s32)span_->first - shift_);
  s32 end = ((s32)span_->end - shift_);
  EpochSpan intersection;

  if(first < (s32)domain_->first)
    first = (s32)domain_->first;
  if(end > (s32)domain_->end)
    end = (s32)domain_->end;
  if(first >= end)
    return 0;
  intersection.first = (u32)first;
  intersection.end = (u32)end;
  return _is_rect_hit(rect_, &intersection);
}


static
int
_is_rect_hit(const EpochRect *rect_, const EpochSpan *span_)
{
  u32 start = _first_word(rect_);
  u32 end = _end_word(rect_);
  u32 first = (start > span_->first) ? start : span_->first;
  u32 last = (end < span_->end) ? end : span_->end;
  u32 width = (u32)(rect_->end_quad - rect_->first_quad);
  u32 column;

  if(first >= last)
    return 0;
  column = ((first - start) % EPOCH_STRIDE_QUADS);
  // If the first overlap falls in row padding, only check the next row start.
  return ((column < width) || ((first + (EPOCH_STRIDE_QUADS - column)) < last));
}


static
EpochStatus
_preflight_replay(const EpochSweep *sweep_, const EpochBounds *hazards_)
{
  const EpochPage *selected = &sweep_->page[sweep_->selected];
  u32 other = (sweep_->selected ^ 1U);
  const EpochPage *held = &sweep_->page[other];
  EpochAction action;
  EpochStatus status;
  const EpochStamp *stamp;
  size_t entry;

  if((sweep_->wrapped != 0U) || (held->count == 0U))
    return EpochStatus_OK;
  for(entry = 0; entry < selected->count; entry++)
    {
      stamp = &selected->stamps[entry];
      if((stamp->sequence < held->stamps[0].sequence) ||
         (!_is_rect_hit(&stamp->rect, &hazards_->page[other])))
        continue;
      status = _stamp_action(&action, selected, stamp, sweep_->camera_y);
      if(status != EpochStatus_OK)
        return status;
      if(action == EpochAction_REPLAY)
        return EpochStatus_ORDER;
    }

  return EpochStatus_OK;
}


static
void
_mark_scheduled(const EpochSweep *sweep_, u32 page_)
{
  const EpochPage *page = &sweep_->page[page_];
  EpochAction action = EpochAction_PENDING;
  EpochStatus status;
  size_t entry;

  for(entry = 0; entry < page->count; entry++)
    {
      status = _stamp_action(&action, page, &page->stamps[entry], sweep_->camera_y);
      assert(status == EpochStatus_OK);
      (void)status;
      page->stamps[entry].action = (u8)action;
    }
}


static
int
_edge_word_rect(EpochEdgeWords *words_, const EpochRect *rect_, u32 quad_limit_)
{
  if((rect_ == NULL) || (rect_->first_quad >= rect_->end_quad) ||
     (rect_->end_quad > quad_limit_) || (rect_->first_row >= rect_->end_row))
    return 0;
  words_->first = ((rect_->origin + (EPOCH_STRIDE_QUADS * (u32)rect_->first_row)) +
                   rect_->first_quad);
  words_->end = ((rect_->origin + (EPOCH_STRIDE_QUADS * (rect_->end_row - 1U))) + rect_->end_quad);
  words_->width = ((u32)rect_->end_quad - rect_->first_quad);
  return 1;
}


static
void
_edge_append_replicas(EpochEdgeSplits *splits_, u32 first_, u32 end_, u32 width_)
{
  EpochEdgeWords *piece = &splits_->pieces[splits_->count];
  u32 replica;

  assert((first_ >= EPOCH_BACKGROUND_FIRST) && (first_ < end_) && (end_ <= EPOCH_FOLD_FIRST));
  assert((splits_->count + EpochEdgeLimit_REPLICAS) <= EpochEdgeLimit_PIECES);
  for(replica = 0U; replica < EpochEdgeLimit_REPLICAS; replica++)
    {
      piece->first = first_;
      piece->end = end_;
      piece->width = width_;
      first_ += EPOCH_PAGE_QUADS;
      end_ += EPOCH_PAGE_QUADS;
      piece++;
    }

  splits_->count += EpochEdgeLimit_REPLICAS;
}


static
void
_edge_split_seam(EpochEdgeSplits *splits_, const EpochEdgeWords *words_)
{
  u32 row = (words_->first + (EPOCH_STRIDE_QUADS * _edge_row(EPOCH_FOLD_FIRST - words_->first)));
  u32 width = words_->width;
  u32 row_end = (row + width);

  // If the seam falls in a gap, both neighboring rows remain whole.
  if(row_end <= EPOCH_FOLD_FIRST)
    row += EPOCH_STRIDE_QUADS;
  if(row != words_->first)
    _edge_append_replicas(splits_, words_->first, ((row - EPOCH_STRIDE_QUADS) + width), width);
  if(row < EPOCH_FOLD_FIRST)
    {
      _edge_append_replicas(splits_, row, EPOCH_FOLD_FIRST, (EPOCH_FOLD_FIRST - row));
      _edge_append_replicas(splits_, (EPOCH_FOLD_FIRST - EPOCH_PAGE_QUADS),
                            (row_end - EPOCH_PAGE_QUADS), (row_end - EPOCH_FOLD_FIRST));
      row += EPOCH_STRIDE_QUADS;
    }

  if(row < words_->end)
    _edge_append_replicas(splits_, (row - EPOCH_PAGE_QUADS),
                          (words_->end - EPOCH_PAGE_QUADS), width);
}


static
int
_edge_words_have_hit(const EpochEdgeWords *a_, const EpochEdgeWords *b_)
{
  const EpochEdgeWords *early = a_;
  const EpochEdgeWords *late = b_;
  u32 advance;
  u32 lane;

  if((a_->end <= b_->first) || (b_->end <= a_->first))
    return 0;
  if(a_->first > b_->first)
    {
      early = b_;
      late = a_;
    }

  // The later first row can meet only the nearest two earlier rows. Each
  // later row has the same lane and no additional earlier rows to meet.
  lane = (late->first - early->first);
  if(lane >= EPOCH_STRIDE_QUADS)
    lane -= (EPOCH_STRIDE_QUADS * _edge_row(lane));
  if(lane < early->width)
    return 1;
  advance = (EPOCH_STRIDE_QUADS - lane);
  return ((advance < late->width) && (advance < (early->end - late->first)));
}


static
u32
_edge_row(u32 words_)
{
  // 49933 * 84 = 2^22 + 68; words * 68 < 2^22 and the product fits u32.
  // Thus the reciprocal's error is smaller than the last 1/84 before rounding.
  assert(words_ < NativeNibble_HIGH_WORDS);
  return ((words_ * EPOCH_ROW_RECIPROCAL) >> EPOCH_ROW_SHIFT);
}


static
u32
_slot_bits(size_t count_)
{
  assert(count_ <= EpochDependencyLimit_STAMPS);
  if(count_ == EpochDependencyLimit_STAMPS)
    return ~(u32)0U;
  return (((u32)1U << count_) - 1U);
}


static
size_t
_latest_page(const EpochDependencyPage pages_[EpochDependencyLimit_PAGES],
             const size_t              remaining_[EpochDependencyLimit_PAGES])
{
  u32 seq0;
  u32 seq1;

  if(remaining_[0] == 0U)
    return 1U;
  if(remaining_[1] == 0U)
    return 0U;
  seq0 = pages_[0].stamps[(remaining_[0] - 1U)].sequence;
  seq1 = pages_[1].stamps[(remaining_[1] - 1U)].sequence;
  assert(seq0 != seq1);
  return ((seq0 > seq1) ? 0U : 1U);
}


static
void
_add_earlier_hits(EpochDependencyMasks      *mask_,
                  const EpochDependencyPage  pages_[EpochDependencyLimit_PAGES],
                  const u32                  live_[EpochDependencyLimit_PAGES],
                  const EpochRect           *later_)
{
  DependencyWrite write;
  u32 open0 = (live_[0] & ~mask_->page[0]);
  u32 open1 = (live_[1] & ~mask_->page[1]);

  if((open0 | open1) == 0U)
    return;
  _describe_write(&write, later_);
  mask_->page[0] |= _find_hits(&write, pages_[0].stamps, open0);
  mask_->page[1] |= _find_hits(&write, pages_[1].stamps, open1);
}


static
u32
_find_hits(const DependencyWrite *later_,
           const EpochStamp      *stamps_,
           u32                    candidates_)
{
  u32 bit = 1U;
  u32 hits = 0U;

  while(candidates_ != 0U)
    {
      if(((candidates_ & 1U) != 0U) && (_has_overlap(later_, &stamps_->rect)))
        hits |= bit;
      candidates_ >>= 1U;
      bit <<= 1U;
      stamps_++;
    }

  return hits;
}


static
int
_has_overlap(const DependencyWrite *later_,
             const EpochRect       *earlier_)
{
  const EpochRect *rect = later_->rect;
  DependencyWrite earlier;

  if(earlier_->origin == rect->origin)
    return ((earlier_->first_row < rect->end_row) && (rect->first_row < earlier_->end_row) &&
            (earlier_->first_quad < rect->end_quad) && (rect->first_quad < earlier_->end_quad));
  _describe_write(&earlier, earlier_);
  if(earlier.first <= later_->first)
    return _has_word_overlap(&earlier, later_);
  return _has_word_overlap(later_, &earlier);
}


static
void
_describe_write(DependencyWrite *write_,
                const EpochRect *rect_)
{
  assert((rect_->first_row < rect_->end_row) && (rect_->first_quad < rect_->end_quad) &&
         (rect_->end_quad <= EPOCH_STRIDE_QUADS));
  write_->rect = rect_;
  write_->first = ((rect_->origin + (EPOCH_STRIDE_QUADS * (u32)rect_->first_row)) +
                   rect_->first_quad);
  write_->end = ((rect_->origin + (EPOCH_STRIDE_QUADS * (rect_->end_row - 1U))) + rect_->end_quad);
  assert(write_->end <= NativeNibble_HIGH_WORDS);
}


static
int
_has_word_overlap(const DependencyWrite *a_,
                  const DependencyWrite *b_)
{
  u32 lane;
  u32 advance;
  u32 rows;

  if(a_->end <= b_->first)
    return 0;
  lane = (b_->first - a_->first);
  if(lane >= EPOCH_STRIDE_QUADS)
    {
      // Same exact HIGH4 reciprocal as _edge_row, without an extra call.
      rows = ((lane * EPOCH_ROW_RECIPROCAL) >> EPOCH_ROW_SHIFT);
      lane -= (EPOCH_STRIDE_QUADS * rows);
    }

  // The later first row can meet only the current or the next earlier row.
  // Every subsequent row pair has the same phase with no new earlier rows.
  if(lane < (u32)(a_->rect->end_quad - a_->rect->first_quad))
    return 1;
  advance = (EPOCH_STRIDE_QUADS - lane);
  return ((advance < (u32)(b_->rect->end_quad - b_->rect->first_quad)) &&
          (advance < (a_->end - b_->first)));
}
