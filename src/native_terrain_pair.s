        AREA    |C$$code|, CODE, READONLY
        EXPORT  native_terrain_pair_armv3
        EXPORT  native_terrain_column_armv3
        EXPORT  native_terrain_pair_xor_armv3
        EXPORT  native_terrain_column_span_armv3

        MACRO
        TERRAIN_COLUMN_ROW
        LDR     r4, [r2], #32
        EOR     r4, r4, r3
        MOV     r5, r4, LSR #8
        MOV     r9, r4, LSR #16
        MOV     lr, r4, LSR #24
        STRB    r4, [r0, #1]
        STRB    r5, [r0]
        STRB    r9, [r1, #1]
        STRB    lr, [r1]
        ; Replica-0 (r0/r1 +0) is the only plane reads normalize into
        ; ([0, 0x4590]); replicas at r6/r12/r8 are write-only and skipped.
        ADD     r0, r0, #168
        ADD     r1, r1, #168
        MEND
; APCS-32, big-endian ARMv3. r0/r1 = aligned LOW4/HIGH4 origins,
; r2 = disjoint packed u32 source, r3 = 2..4 pairs | 0 or &88888888.
; C admits full source coverage and one physical segment, and handles edges.
native_terrain_pair_armv3
        STMFD   sp!, {r4-r6, lr}
        BIC     r6, r3, #7
        AND     r3, r3, #7
        LDR     r12, =&7578             ; 2 bytes * &3abc words per replica

terrain_pair_next
        LDMIA   r2!, {r4, r5}           ; r4 = [AH,AL], r5 = [BH,BL]
        EOR     lr, r5, r4, ROR #16
        MOV     lr, lr, LSL #16        ; [BL xor AH,0]
        EOR     r4, r4, lr              ; [BL,AL]
        EOR     r5, r5, lr, LSR #16     ; [BH,AH]
        MOV     r4, r4, ROR #16        ; [AL,BL] in big-endian memory
        ORR     r5, r6, r5, ROR #16    ; [AH,BH] with ROW wet OR

        STR     r4, [r0, r12]
        STR     r5, [r1, r12]
        STR     r4, [r0, r12, LSL #1]
        STR     r5, [r1, r12, LSL #1]
        STR     r4, [r0], #4
        STR     r5, [r1], #4
        SUBS    r3, r3, #1
        BNE     terrain_pair_next
        LDMFD   sp!, {r4-r6, pc}

; Same admitted pair layout and control as native_terrain_pair_armv3, but
; INITIAL shoreline words apply wet high nibbles with XOR instead of ROW's OR.
native_terrain_pair_xor_armv3
        STMFD   sp!, {r4-r6, lr}
        BIC     r6, r3, #7
        AND     r3, r3, #7
        LDR     r12, =&7578             ; 2 bytes * &3abc words per replica

terrain_pair_xor_next
        LDMIA   r2!, {r4, r5}
        EOR     lr, r5, r4, ROR #16
        MOV     lr, lr, LSL #16
        EOR     r4, r4, lr
        EOR     r5, r5, lr, LSR #16
        MOV     r4, r4, ROR #16
        EOR     r5, r6, r5, ROR #16

        STR     r4, [r0, r12]
        STR     r5, [r1, r12]
        STR     r4, [r0, r12, LSL #1]
        STR     r5, [r1, r12, LSL #1]
        STR     r4, [r0], #4
        STR     r5, [r1], #4
        SUBS    r3, r3, #1
        BNE     terrain_pair_xor_next
        LDMFD   sp!, {r4-r6, pc}

; APCS-32, big-endian ARMv3. r0/r1 = normalized LOW4/HIGH4 origins,
; r2 = first packed word of a complete column, r3 = 0 or &88880000.
; C admits exactly 32 fully covered rows with one water and ring regime.
; Byte stores leave the adjacent word untouched without a read/modify/write.
native_terrain_column_armv3
        STMFD   sp!, {r4-r9, lr}
        LDR     r12, =&7578             ; 2 bytes * &3abc words per replica
        ADD     r6, r12, #1
        ADD     r8, r6, r12             ; second byte of third replica
        MOV     r7, #32

terrain_column_next
        TERRAIN_COLUMN_ROW
        SUBS    r7, r7, #1
        BNE     terrain_column_next
        LDMFD   sp!, {r4-r9, pc}

; Same layout as native_terrain_column_armv3, with a fifth stack argument
; holding 1..32 rows. C splits one admitted physical column at the shoreline;
; each call retains one water regime and complete four-pixel source coverage.
native_terrain_column_span_armv3
        STMFD   sp!, {r4-r9, lr}
        LDR     r7, [sp, #28]           ; incoming fifth argument above saved regs
        LDR     r12, =&7578             ; 2 bytes * &3abc words per replica
        ADD     r6, r12, #1
        ADD     r8, r6, r12             ; second byte of third replica

        TST     r7, #1
        BEQ     terrain_column_span_pairs
        TERRAIN_COLUMN_ROW
        SUBS    r7, r7, #1
        BEQ     terrain_column_span_return

terrain_column_span_pairs
        TERRAIN_COLUMN_ROW
        TERRAIN_COLUMN_ROW
        SUBS    r7, r7, #2
        BNE     terrain_column_span_pairs

terrain_column_span_return
        LDMFD   sp!, {r4-r9, pc}


        LTORG

        EXPORT  native_restore_planar_armv3
        EXPORT  native_restore_rect_armv3

        MACRO
        PLANAR_RESTORE_HALF
        LDRB    r12, [r1], #1
        STRB    r12, [r0], #1
        LDRB    r12, [r1], #1
        STRB    r12, [r0], #1
        LDRB    r12, [r3], #1
        STRB    r12, [r2], #1
        LDRB    r12, [r3], #1
        STRB    r12, [r2], #1
        MEND

        MACRO
        PLANAR_RESTORE_PAIR
        LDR     r12, [r1], #4
        STR     r12, [r0], #4
        LDR     r12, [r3], #4
        STR     r12, [r2], #4
        MEND

; Big-endian ARMv3, APCS-32: r0/r1 = LOW4 dst/src, r2/r3 = HIGH4 dst/src,
; [sp] = 1..82 halfwords. All four addresses end in 0 or all end in 2
; (mod 4). C admits four disjoint, complete spans; no ring/prefix here.
; Copy each unit LOW4 then HIGH4, with increasing addresses in each plane.
; Byte-only edges never touch the adjacent halfword, even at &BB08.
native_restore_planar_armv3
        TST     r0, #2
        BNE     planar_restore_peel
        LDR     r12, [sp]
planar_restore_aligned
        CMP     r12, #8
        BHI     planar_restore_blocks

planar_restore_small
        ; C flag remembers the odd tail through dispatch and all pairs.
        MOVS    r12, r12, LSR #1
        RSB     r12, r12, #4
        ADD     pc, pc, r12, LSL #4    ; PC reads ADD address + 8
        MOV     r0, r0                 ; skipped; pairs begin at ADD + 8
        PLANAR_RESTORE_PAIR
        PLANAR_RESTORE_PAIR
        PLANAR_RESTORE_PAIR
        PLANAR_RESTORE_PAIR
        MOVCC   pc, lr
        PLANAR_RESTORE_HALF
        MOV     pc, lr

planar_restore_peel
        PLANAR_RESTORE_HALF            ; now all four pointers are aligned
        LDR     r12, [sp]
        SUBS    r12, r12, #1
        MOVEQ   pc, lr
        B       planar_restore_aligned

planar_restore_blocks
        STMFD   sp!, {r4-r7}
        SUB     r12, r12, #8            ; precharge the first eight halfwords
planar_restore_next_block
        LDMIA   r1!, {r4-r7}
        STMIA   r0!, {r4-r7}
        LDMIA   r3!, {r4-r7}
        STMIA   r2!, {r4-r7}
        SUBS    r12, r12, #8
        BCS     planar_restore_next_block
        ADD     r12, r12, #8            ; recover the 0..7 halfwords left
        LDMFD   sp!, {r4-r7}
        B       planar_restore_small

; Same plane ABI as the row leaf, [sp + 4] = positive row count. The C
; caller has proved the 84-word stride never crosses a range or alias
; boundary. The row leaf advances all four pointers exactly width words.
native_restore_rect_armv3
        STMFD   sp!, {r4-r6, lr}
        LDR     r4, [sp, #16]
        LDR     r5, [sp, #20]
        RSB     r6, r4, #84
        STMFD   sp!, {r4}
planar_restore_next_row
        BL      native_restore_planar_armv3
        SUBS    r5, r5, #1
        ADDNE   r0, r0, r6, LSL #1
        ADDNE   r1, r1, r6, LSL #1
        ADDNE   r2, r2, r6, LSL #1
        ADDNE   r3, r3, r6, LSL #1
        BNE     planar_restore_next_row
        ADD     sp, sp, #4
        LDMFD   sp!, {r4-r6, pc}

        EXPORT  native_water_span_armv3
        EXPORT  native_water_rect_armv3

        MACRO
        WATER_HALF
        LDRB    r12, [r0]
        AND     r12, r12, r2
        ORR     r12, r12, r3
        STRB    r12, [r0], #1
        LDRB    r12, [r0]
        AND     r12, r12, r2
        ORR     r12, r12, r3
        STRB    r12, [r0], #1
        MEND

; r0 = halfword-aligned HIGH4, r1 = nonzero halfwords, r2/r3 = repeated
; AND/OR masks (same value in every byte). Do not access either neighbor.
native_water_span_armv3
        TST     r0, #2
        BEQ     water_span_ready
        WATER_HALF
        SUB     r1, r1, #1
water_span_ready
        CMP     r1, #8
        BLO     water_word
        STMFD   sp!, {r4-r7}
water_span_bulk
        LDMIA   r0, {r4-r7}
        AND     r4, r4, r2
        AND     r5, r5, r2
        AND     r6, r6, r2
        AND     r7, r7, r2
        ORR     r4, r4, r3
        ORR     r5, r5, r3
        ORR     r6, r6, r3
        ORR     r7, r7, r3
        STMIA   r0!, {r4-r7}
        SUB     r1, r1, #8
        CMP     r1, #8
        BHS     water_span_bulk
        LDMFD   sp!, {r4-r7}
water_word
        CMP     r1, #2
        BLO     water_tail
water_word_next
        LDR     r12, [r0]
        AND     r12, r12, r2
        ORR     r12, r12, r3
        STR     r12, [r0], #4
        SUB     r1, r1, #2
        CMP     r1, #2
        BHS     water_word_next
water_tail
        TST     r1, #1
        MOVEQ   pc, lr
        WATER_HALF
        MOV     pc, lr

; r0 = halfword-aligned HIGH4, r1 = nonzero halfwords (<= 83),
; r2 = nonzero height. Every next row starts 168 bytes later.
        MACRO
        WET_RECT_HALF
        LDRB    r6, [r3]
        LDRB    r7, [r3, #1]
        ORR     r6, r6, #&88
        ORR     r7, r7, #&88
        STRB    r6, [r3], #1
        STRB    r7, [r3], #1
        MEND

native_water_rect_armv3
        STMFD   sp!, {r4-r8, lr}
        MOV     r5, #&88
        ORR     r5, r5, r5, LSL #8
        ORR     r5, r5, r5, LSL #16
water_rect_row
        MOV     r3, r0
        MOV     r4, r1
        TST     r3, #2
        BEQ     water_rect_bulk
        WET_RECT_HALF
        SUB     r4, r4, #1
water_rect_bulk
        SUBS    r4, r4, #8
        BLO     water_rect_tail
water_rect_next
        LDMIA   r3, {r6-r8, r12}
        ORR     r6, r6, r5
        ORR     r7, r7, r5
        ORR     r8, r8, r5
        ORR     r12, r12, r5
        STMIA   r3!, {r6-r8, r12}
        SUBS    r4, r4, #8
        BHS     water_rect_next
water_rect_tail
        TST     r4, #4
        LDMNEIA r3, {r6-r7}
        ORRNE   r6, r6, r5
        ORRNE   r7, r7, r5
        STMNEIA r3!, {r6-r7}
        TST     r4, #2
        LDRNE   r6, [r3]
        ORRNE   r6, r6, r5
        STRNE   r6, [r3], #4
        TST     r4, #1
        BEQ     water_rect_advance
        WET_RECT_HALF
water_rect_advance
        ADD     r0, r0, #168
        SUBS    r2, r2, #1
        BNE     water_rect_row
        LDMFD   sp!, {r4-r8, pc}
        END
