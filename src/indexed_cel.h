#pragma once

#include "graphics.h"
#include "types.h"

enum
  {
    IndexedCel_GROUPS = 8,
    IndexedCel_COLORS_PER_GROUP = 32,
    IndexedCel_MEMBER_MASKED = 1,
    IndexedCel_NO_CACHE_OWNER = 256,
    IndexedCel_PACKET_EOL = 0,
    IndexedCel_PACKET_LITERAL = 1,
    IndexedCel_PACKET_SKIP = 2,
    IndexedCel_PACKET_REPEAT = 3
  };

typedef enum IndexedCelStatus
  {
    IndexedCelStatus_OK = 0,
    IndexedCelStatus_ARG,
    IndexedCelStatus_FORMAT,
    IndexedCelStatus_ABSENT,
    IndexedCelStatus_STATE
  } IndexedCelStatus;

typedef struct IndexedCelBank
  {
    u8 *bytes;
    u32 size;
    u32 members;
    u32 generation;
    u32 cache_owner;
  } IndexedCelBank;

typedef struct IndexedCelMember
  {
    const u8 *bytes;
    u32 size;
    u16 width;
    u16 height;
    u16 layer_count;
    u16 flags;
  } IndexedCelMember;

typedef struct IndexedCelLayer
  {
    const CCB *cel;
    const u8 *pdat;
    u32 pdat_bytes;
    u32 group;
  } IndexedCelLayer;

typedef struct IndexedCelList
  {
    Item bitmap;
    CCB *head;
    CCB *tail;
    u32 count;
    u32 queue_flags;
  } IndexedCelList;

typedef struct IndexedCelRow
  {
    const u8 *bytes;
    u32 row_bytes;
    u32 bits;
    u32 bit;
    u32 column;
    u32 width;
  } IndexedCelRow;

typedef struct IndexedCelPacket
  {
    const u8 *bytes;
    u32 bit;
    u32 kind;
    u32 count;
  } IndexedCelPacket;

// Recognizes TBK2/SBK2(256), MDB2(1), and complete GDB3(119) glyph banks only.
// HDB3 is a Font wrapper, not a generic CEL bank; PANEL42 has no C6 member.
// Binds fresh, aligned, writable final-owner bytes once. Replaces only layer
// directory offset words with native CCB pointers; payloads never move or copy.
// FORMAT can leave partial fixups, so required-data callers must panic, not retry.
IndexedCelStatus indexed_cel_bind(IndexedCelBank *bank_,
                                   void *bytes_, u32 size_,
                                   const char *magic_, u32 members_);
// Only the event owner can supply storage after its separately reserved EAN.
IndexedCelStatus indexed_cel_bind_event(IndexedCelBank *bank_, void *bytes_, u32 size_,
                                        u32 capacity_, u32 orb_at_);
// Exclusive owner offset after the terminating orb word; zero without a live table.
u32 indexed_cel_orb_end(const IndexedCelBank *bank_);
// Borrow an immutable row table only for an exact member in the live event bank.
const u32 *indexed_cel_orb_rows(const IndexedCelBank *bank_, const IndexedCelMember *member_);
IndexedCelStatus indexed_cel_member(const IndexedCelBank *bank_,
                                     IndexedCelMember *out_, u32 member_);
IndexedCelStatus indexed_cel_layer(const IndexedCelMember *member_,
                                    IndexedCelLayer *out_, u32 layer_);
// Reports union coverage only after proving disjoint layers; no RGB inspection.
IndexedCelStatus indexed_cel_opaque(const IndexedCelMember *member_, int *opaque_);
IndexedCelStatus indexed_cel_clone(CCB *out_, const IndexedCelLayer *layer_,
                                    const u16 *plut_, s32 x_, s32 y_);
// Crops a clone vertically by walking retained row offsets, without source copies.
// Clone X/Y geometry is otherwise unchanged; caller owns final screen placement.
IndexedCelStatus indexed_cel_crop(CCB *out_, const IndexedCelLayer *layer_,
                                   u32 source_y_, u32 rows_);
// Strict, bounded coded6 packet reader shared by admission and native history.
IndexedCelStatus indexed_cel_row_init(IndexedCelRow *row_, const u8 *bytes_,
                                       u32 available_, u32 width_);
IndexedCelStatus indexed_cel_packet_next(IndexedCelRow *row_, IndexedCelPacket *out_);
// Requires an admitted literal/repeat packet and pixel less than packet count.
u32 indexed_cel_packet_value(const IndexedCelPacket *packet_, u32 pixel_);
