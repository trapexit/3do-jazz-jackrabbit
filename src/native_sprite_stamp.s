        AREA    |C$$code|, CODE, READONLY
        EXPORT  native_sprite_stamp_armv3
        EXPORT  native_sprite_stamp_shift_armv3

; A collapsed pair mask covers both planes. Skip empty pairs before touching
; any colors; full pairs need neither destination load. The packed source
; is zero outside coverage, so partial pairs OR against only retained lanes.
        MACRO
        SPRITE_STAMP_PAIR $empty,$store
        CMP     r9, #0
        BEQ     $empty
        LDMIA   r2!, {r10, r11}         ; [AH,AL], [BH,BL]
        EOR     r12, r11, r10, ROR #16
        MOV     r12, r12, LSL #16      ; [BL xor AH,0]
        EOR     r10, r10, r12
        EOR     r11, r11, r12, LSR #16
        MOV     r10, r10, ROR #16      ; [AL,BL] in big-endian memory
        MOV     r11, r11, ROR #16      ; [AH,BH]
        CMN     r9, #1
        BEQ     $store
        LDR     r12, [r0]
        BIC     r12, r12, r9
        ORR     r10, r10, r12
        LDR     r12, [r1]
        BIC     r12, r12, r9
        ORR     r11, r11, r12
$store  STR     r10, [r0], #4
        STR     r11, [r1], #4
        MEND

; ARMv3 has no LDRH/STRH. Use exact byte accesses for single-quad edges,
; without reading the neighboring mask or accessing the neighboring history.
        MACRO
        SPRITE_STAMP_HALF $empty,$store
        LDRB    r9, [r3], #1
        LDRB    r12, [r3], #1
        MOV     r12, r12, LSL #16
        ORRS    r9, r12, r9, LSL #24    ; [M,0]
        BEQ     $empty
        LDR     r10, [r2]              ; [H,L]
        CMN     r9, #&10000
        BCS     $store                ; only &FFFF0000 produces carry
        LDRB    r11, [r0]
        LDRB    r12, [r0, #1]
        ORR     r11, r12, r11, LSL #8
        LDRB    r12, [r1]
        ORR     r11, r11, r12, LSL #24
        LDRB    r12, [r1, #1]
        ORR     r11, r11, r12, LSL #16
        BIC     r11, r11, r9
        BIC     r11, r11, r9, LSR #16
        ORR     r10, r10, r11
$store  STRB    r10, [r0, #1]
        MOV     r12, r10, LSR #8
        STRB    r12, [r0]
        MOV     r12, r10, LSR #16
        STRB    r12, [r1, #1]
        MOV     r12, r10, LSR #24
        STRB    r12, [r1]
$empty  ADD     r0, r0, #2
        ADD     r1, r1, #2
        ADD     r2, r2, #4
        MEND

; Big-endian APCS-32: r0/r1 = cropped LOW4/HIGH4 (same halfword parity),
; r2/r3 = cropped u32 colors/u16 nibble masks. [sp] = source stride in
; quads, [sp,#4] = cropped quads, [sp,#8] = cropped rows, all positive.
; Dest stride = 84 quads. C admits at least one aligned pair per row and
; valid disjoint storage. No callbacks, replicas, shifts, or material OR.
; No loads or stores cross either end of a cropped row in any array.
native_sprite_stamp_armv3
        STMFD   sp!, {r4-r11, lr}
        LDR     r7, [sp, #36]          ; source stride
        LDR     r5, [sp, #40]          ; crop quads
        LDR     r4, [sp, #44]          ; crop rows
        RSB     r6, r5, #84
        SUB     r7, r7, r5
        MOV     r6, r6, LSL #1        ; destination gap in bytes
        MOV     r7, r7, LSL #1        ; mask gap (colors use twice this)
        MOV     r12, #0
        TST     r0, #2
        MOVNE   r12, #1
        SUB     r5, r5, r12
        ORR     r5, r12, r5, LSL #1    ; [pair count : tail : head]

sprite_stamp_row
        TST     r5, #1
        BEQ     sprite_stamp_pairs
        SPRITE_STAMP_HALF sprite_stamp_head_empty,sprite_stamp_head_store

sprite_stamp_pairs
        MOV     r8, r5, LSR #2
        CMP     r8, #0
        BEQ     sprite_stamp_tail
        TST     r3, #2
        BNE     sprite_stamp_odd_masks
sprite_stamp_aligned_next
        LDR     r9, [r3], #4
sprite_stamp_aligned_pair
        SPRITE_STAMP_PAIR sprite_stamp_aligned_empty,sprite_stamp_aligned_store
sprite_stamp_aligned_step
        SUBS    r8, r8, #1
        BNE     sprite_stamp_aligned_next


sprite_stamp_tail
        TST     r5, #2
        BEQ     sprite_stamp_next_row
        SPRITE_STAMP_HALF sprite_stamp_tail_empty,sprite_stamp_tail_store
sprite_stamp_next_row
        ADD     r0, r0, r6
        ADD     r1, r1, r6
        ADD     r2, r2, r7, LSL #1
        ADD     r3, r3, r7
        SUBS    r4, r4, #1
        BNE     sprite_stamp_row
        LDMFD   sp!, {r4-r11, pc}

sprite_stamp_aligned_empty
        ADD     r0, r0, #4
        ADD     r1, r1, #4
        ADD     r2, r2, #8
        B       sprite_stamp_aligned_step

; For an odd mask origin, carry A in the high half of lr, and advance the
; read cursor to the next aligned word [B,C]. Each interior iteration uses
; B now and keeps C for the next pair. Use exact bytes for the last pair
; (no speculative read of a mask beyond the crop or the allocation).
sprite_stamp_odd_masks
        LDRB    r12, [r3], #1
        LDRB    r9, [r3], #1
        MOV     lr, r12, LSL #24
        ORR     lr, lr, r9, LSL #16
        SUBS    r8, r8, #1
        BEQ     sprite_stamp_odd_last
sprite_stamp_odd_next
        LDR     r12, [r3], #4
        ORR     r9, lr, r12, LSR #16
        MOV     lr, r12, LSL #16
        SPRITE_STAMP_PAIR sprite_stamp_odd_empty,sprite_stamp_odd_store
sprite_stamp_odd_step
        SUBS    r8, r8, #1
        BNE     sprite_stamp_odd_next
sprite_stamp_odd_last
        LDRB    r12, [r3], #1
        LDRB    r9, [r3], #1
        ORR     r9, r9, lr
        ORR     r9, r9, r12, LSL #8
        MOV     r8, #1
        B       sprite_stamp_aligned_pair

sprite_stamp_odd_empty
        ADD     r0, r0, #4
        ADD     r1, r1, #4
        ADD     r2, r2, #8
        B       sprite_stamp_odd_step


; Shifted material0 rows carry coverage and both color planes across quads.
; r4/r5/r6 hold HIGH4/mask/LOW4 carry tails. Pair destinations are aligned;
; single source quads and the final carry use exact bytes on any halfword.
        MACRO
        SPRITE_SHIFT_PAIR $shift,$empty,$store
        ORRS    r12, r9, r5
        BEQ     $empty
        LDMIA   r2, {r10, r11}          ; [AH,AL], [BH,BL]
        EOR     r12, r11, r10, ROR #16
        MOV     r12, r12, LSL #16
        EOR     r10, r10, r12
        EOR     r11, r11, r12, LSR #16
        MOV     r10, r10, ROR #16      ; [AL,BL]
        MOV     r11, r11, ROR #16      ; [AH,BH]
        MOV     r12, r9, LSR #(32 - $shift)
        ORR     r12, r12, r5, LSL #16
        MOV     r5, r9, LSL #16
        MOV     r5, r5, LSR #(32 - $shift)
        MOV     r9, r9, LSL #$shift
        BIC     r9, r9, r5, LSL #16
        ORR     r9, r9, r12
        MOV     r12, r10, LSR #(32 - $shift)
        ORR     r12, r12, r6, LSL #16
        MOV     r6, r10, LSL #16
        MOV     r6, r6, LSR #(32 - $shift)
        MOV     r10, r10, LSL #$shift
        BIC     r10, r10, r6, LSL #16
        ORR     r10, r10, r12
        MOV     r12, r11, LSR #(32 - $shift)
        ORR     r12, r12, r4, LSL #16
        MOV     r4, r11, LSL #16
        MOV     r4, r4, LSR #(32 - $shift)
        MOV     r11, r11, LSL #$shift
        BIC     r11, r11, r4, LSL #16
        ORR     r11, r11, r12
        CMP     r9, #0
        BEQ     $empty
        CMN     r9, #1
        BEQ     $store
        LDR     r12, [r0]
        BIC     r12, r12, r9
        ORR     r10, r10, r12
        LDR     r12, [r1]
        BIC     r12, r12, r9
        ORR     r11, r11, r12
$store  STR     r10, [r0], #4
        STR     r11, [r1], #4
        ADD     r2, r2, #8
        MEND

        MACRO
        SPRITE_SHIFT_SINGLE $shift,$store,$advance
        LDRB    r12, [r3], #1
        LDRB    r9, [r3], #1
        ORR     r9, r9, r12, LSL #8
        ORRS    r12, r9, r5
        BEQ     $advance
        LDR     r10, [r2]              ; [H,L]
        MOV     r11, r10, LSR #16
        MOV     r10, r10, LSL #16
        MOV     r10, r10, LSR #16
        MOV     r12, r9, LSR #(16 - $shift)
        MOV     r9, r9, LSL #$shift
        ORR     r9, r9, r5
        MOV     r5, r12
        MOV     r9, r9, LSL #16       ; [shifted mask,0]
        MOV     r12, r10, LSR #(16 - $shift)
        MOV     r10, r10, LSL #$shift
        ORR     r10, r10, r6
        MOV     r6, r12
        MOV     r10, r10, LSL #16
        MOV     r10, r10, LSR #16
        MOV     r12, r11, LSR #(16 - $shift)
        MOV     r11, r11, LSL #$shift
        ORR     r11, r11, r4
        MOV     r4, r12
        MOV     r11, r11, LSL #16
        ORR     r10, r10, r11         ; [shifted H,shifted L]
        CMP     r9, #0
        BEQ     $advance
        CMN     r9, #&10000
        BCS     $store
        LDRB    r11, [r0]
        LDRB    r12, [r0, #1]
        ORR     r11, r12, r11, LSL #8
        LDRB    r12, [r1]
        ORR     r11, r11, r12, LSL #24
        LDRB    r12, [r1, #1]
        ORR     r11, r11, r12, LSL #16
        BIC     r11, r11, r9
        BIC     r11, r11, r9, LSR #16
        ORR     r10, r10, r11
$store  STRB    r10, [r0, #1]
        MOV     r12, r10, LSR #8
        STRB    r12, [r0]
        MOV     r12, r10, LSR #16
        STRB    r12, [r1, #1]
        MOV     r12, r10, LSR #24
        STRB    r12, [r1]
$advance ADD     r0, r0, #2
        ADD     r1, r1, #2
        ADD     r2, r2, #4
        MEND

        MACRO
        SPRITE_SHIFT_CARRY $store,$advance
        CMP     r5, #0
        BEQ     $advance
        MOV     r9, r5, LSL #16
        ORR     r10, r6, r4, LSL #16
        CMN     r9, #&10000
        BCS     $store
        LDRB    r11, [r0]
        LDRB    r12, [r0, #1]
        ORR     r11, r12, r11, LSL #8
        LDRB    r12, [r1]
        ORR     r11, r11, r12, LSL #24
        LDRB    r12, [r1, #1]
        ORR     r11, r11, r12, LSL #16
        BIC     r11, r11, r9
        BIC     r11, r11, r9, LSR #16
        ORR     r10, r10, r11
$store  STRB    r10, [r0, #1]
        MOV     r12, r10, LSR #8
        STRB    r12, [r0]
        MOV     r12, r10, LSR #16
        STRB    r12, [r1, #1]
        MOV     r12, r10, LSR #24
        STRB    r12, [r1]
$advance ADD     r0, r0, #2
        ADD     r1, r1, #2
        MEND

        MACRO
        SPRITE_SHIFT_LOOP $shift,$tag
ShiftRow$tag
        LDR     r5, [sp, #4]
        TST     r0, #2
        SUBNE   r5, r5, #1
        MOV     r8, r5, LSR #1
        AND     r12, r5, #1
        STR     r12, [sp, #12]
        MOV     r4, #0
        MOV     r5, #0
        MOV     r6, #0
        BEQ     ShiftPairs$tag
        SPRITE_SHIFT_SINGLE $shift,ShiftHeadStore$tag,ShiftHeadAdvance$tag
ShiftPairs$tag
        CMP     r8, #0
        BEQ     ShiftSourceTail$tag
        TST     r3, #2
        BNE     ShiftOddMasks$tag
ShiftAlignedNext$tag
        LDR     r9, [r3], #4
ShiftAlignedPair$tag
        SPRITE_SHIFT_PAIR $shift,ShiftAlignedEmpty$tag,ShiftAlignedStore$tag
ShiftAlignedStep$tag
        SUBS    r8, r8, #1
        BNE     ShiftAlignedNext$tag
        B       ShiftSourceTail$tag
ShiftAlignedEmpty$tag
        ADD     r0, r0, #4
        ADD     r1, r1, #4
        ADD     r2, r2, #8
        B       ShiftAlignedStep$tag
ShiftOddMasks$tag
        LDRB    r12, [r3], #1
        LDRB    r9, [r3], #1
        MOV     lr, r12, LSL #24
        ORR     lr, lr, r9, LSL #16
        SUBS    r8, r8, #1
        BEQ     ShiftOddLast$tag
ShiftOddNext$tag
        LDR     r12, [r3], #4
        ORR     r9, lr, r12, LSR #16
        MOV     lr, r12, LSL #16
        SPRITE_SHIFT_PAIR $shift,ShiftOddEmpty$tag,ShiftOddStore$tag
ShiftOddStep$tag
        SUBS    r8, r8, #1
        BNE     ShiftOddNext$tag
ShiftOddLast$tag
        LDRB    r12, [r3], #1
        LDRB    r9, [r3], #1
        ORR     r9, r9, lr
        ORR     r9, r9, r12, LSL #8
        MOV     r8, #1
        B       ShiftAlignedPair$tag
ShiftOddEmpty$tag
        ADD     r0, r0, #4
        ADD     r1, r1, #4
        ADD     r2, r2, #8
        B       ShiftOddStep$tag
ShiftSourceTail$tag
        LDR     r12, [sp, #12]
        CMP     r12, #0
        BEQ     ShiftCarry$tag
        SPRITE_SHIFT_SINGLE $shift,ShiftTailStore$tag,ShiftTailAdvance$tag
ShiftCarry$tag
        SPRITE_SHIFT_CARRY ShiftCarryStore$tag,ShiftCarryAdvance$tag
        LDR     r12, [sp, #8]
        ADD     r0, r0, r12
        ADD     r1, r1, r12
        ADD     r2, r2, r7, LSL #1
        ADD     r3, r3, r7
        LDR     r12, [sp]
        SUBS    r12, r12, #1
        STR     r12, [sp]
        BNE     ShiftRow$tag
        ADD     sp, sp, #16
        LDMFD   sp!, {r4-r11, pc}
        MEND

; Eight APCS arguments: cropped planes/colors/masks in r0-r3, then source
; stride, cropped quads, rows and shift on the stack. Strides are in quads,
; destination stride is 84, and shift is exactly 4, 8 or 12. C guarantees
; positive rows, at least one aligned pair per row and disjoint valid storage.
; Unsupported shifts return without reading or writing any raster storage.
native_sprite_stamp_shift_armv3
        STMFD   sp!, {r4-r11, lr}
        SUB     sp, sp, #16
        LDR     r7, [sp, #52]
        LDR     r5, [sp, #56]
        LDR     r4, [sp, #60]
        LDR     r12, [sp, #64]
        STR     r4, [sp]
        STR     r5, [sp, #4]
        RSB     r6, r5, #83
        MOV     r6, r6, LSL #1
        STR     r6, [sp, #8]
        SUB     r7, r7, r5
        MOV     r7, r7, LSL #1
        CMP     r12, #4
        BEQ     ShiftRowS4
        CMP     r12, #8
        BEQ     ShiftRowS8
        CMP     r12, #12
        BEQ     ShiftRowS12
        ADD     sp, sp, #16
        LDMFD   sp!, {r4-r11, pc}

        SPRITE_SHIFT_LOOP 4,S4
        SPRITE_SHIFT_LOOP 8,S8
        SPRITE_SHIFT_LOOP 12,S12

        END
