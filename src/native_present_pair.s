        AREA    |C$$code|, CODE, READONLY
        EXPORT  native_present_pair_armv3
        EXPORT  native_present_group_pair_armv3
        EXPORT  native_present_repeat_pair_armv3

        MACRO
        PACK_INDICES $low,$high
        ; From two raw plane words form byte indices, MSB to LSB:
        ; low = [A2,A0,B2,B0], high = [A3,A1,B3,B1].
        EOR     r12, $low, $high, LSL #4
        AND     $low, r12, r5
        EOR     $low, $low, $high, LSL #4
        BIC     r12, r12, r5
        EOR     $high, $high, r12, LSR #4
        MEND

        MACRO
        MAKE_COLUMN $out,$even,$odd,$mask,$rotate
        ; Rotate the selected byte into bits 9:2 for a u32 palette offset.
        AND     $out, $even, #$mask
        AND     lr, $odd, #$mask
        LDR     $out, [r3, $out, ROR #$rotate]
        LDR     lr, [r3, lr, ROR #$rotate]
        ORR     $out, lr, $out, LSL #16
        MEND

        MACRO
        STORE_PALETTE_PAIR
        PACK_INDICES r6,r7
        PACK_INDICES r8,r9

        ; Big-endian source word: quad A above B, each quad pixel 0
        ; starts at its least significant nibble. Store even row above odd.
        MAKE_COLUMN r10,r6,r8,&00ff0000,14  ; A0
        MAKE_COLUMN r11,r7,r9,&00ff0000,14  ; A1
        MAKE_COLUMN r12,r6,r8,&ff000000,22  ; A2
        STMIA   r0!, {r10-r12}
        MAKE_COLUMN r10,r7,r9,&ff000000,22  ; A3
        MAKE_COLUMN r11,r6,r8,&000000ff,30  ; B0
        MAKE_COLUMN r12,r7,r9,&000000ff,30  ; B1
        STMIA   r0!, {r10-r12}
        MAKE_COLUMN r10,r6,r8,&0000ff00,6   ; B2
        MAKE_COLUMN r11,r7,r9,&0000ff00,6   ; B3
        STMIA   r0!, {r10-r11}
        MEND

        MACRO
        GROUP_COLUMN $out,$indices,$mask,$rotate
        AND     $out, $indices, #$mask
        LDR     $out, [r9, $out, ROR #$rotate]
        MEND

        MACRO
        STORE_GROUP_PAIR
        PACK_INDICES r6,r8
        GROUP_COLUMN r10,r6,&00ff0000,14  ; A0
        GROUP_COLUMN r11,r8,&00ff0000,14  ; A1
        GROUP_COLUMN r12,r6,&ff000000,22  ; A2
        STMIA   r0!, {r10-r12}
        GROUP_COLUMN r10,r8,&ff000000,22  ; A3
        GROUP_COLUMN r11,r6,&000000ff,30  ; B0
        GROUP_COLUMN r12,r8,&000000ff,30  ; B1
        STMIA   r0!, {r10-r12}
        GROUP_COLUMN r10,r6,&0000ff00,6   ; B2
        GROUP_COLUMN r11,r8,&0000ff00,6   ; B3
        STMIA   r0!, {r10-r11}
        MEND

; APCS-32 leaf: r0 = destination, r1/r2 = aligned LOW/HIGH even row,
; r3 = palette, [sp] = positive count of two-quad blocks. C handles all
; fragments. Return the advanced destination in r0.
native_present_pair_armv3
        STMFD   sp!, {r4-r11, lr}
        LDR     r4, [sp, #36]
        LDR     r5, =&0f0f0f0f

present_pair_block
        ; The odd row is 84 quads (168 bytes) after the even row.
        LDR     r8, [r1, #168]
        LDR     r9, [r2, #168]
        LDR     r6, [r1], #4
        LDR     r7, [r2], #4
        STORE_PALETTE_PAIR
        SUBS    r4, r4, #1
        BNE     present_pair_block

        LDMFD   sp!, {r4-r11, pc}
        LTORG

; Same ABI except r3 = group table; its live palette snapshot starts at
; byte 16384. A group slice maps evenLo | oddLo<<4 to one LRFORM word.
native_present_group_pair_armv3
        STMFD   sp!, {r4-r11, lr}
        LDR     r4, [sp, #36]
        LDR     r5, =&0f0f0f0f

present_group_pair_block
        LDR     r8, [r1, #168]
        LDR     r9, [r2, #168]
        LDR     r6, [r1], #4
        LDR     r7, [r2], #4
        TEQ     r7, r9
        TEQEQ   r7, r7, ROR #4
        BNE     present_group_pair_generic

        AND     r9, r7, #15
        ADD     r9, r3, r9, LSL #10
        STORE_GROUP_PAIR
        SUBS    r4, r4, #1
        BNE     present_group_pair_block
        LDMFD   sp!, {r4-r11, pc}

present_group_pair_generic
        ADD     r3, r3, #16384
        STORE_PALETTE_PAIR
        SUB     r3, r3, #16384
        SUBS    r4, r4, #1
        BNE     present_group_pair_block
        LDMFD   sp!, {r4-r11, pc}
        LTORG

REPEAT_INPUT_BYTES EQU 16

        MACRO
        COMPARE_REPEAT_PLANE $current,$rejected
        SUB     lr, $current, r5
        LDMIA   $current, {r6-r9}
        LDMIA   lr, {r10-r12, lr}  ; No writeback when the base is in the list.
        TEQ     r6, r10
        TEQEQ   r7, r11
        TEQEQ   r8, r12
        TEQEQ   r9, lr
        BNE     $rejected
        MEND

        ; One complete block loop per table mode. Group mode is invariant for
        ; a call, so each loop's back edges stay inside that loop. $grouped
        ; adds the same-bank group projection ahead of the palette fallback.
        MACRO
        REPEAT_PASS $m,$grouped
repeat_project_$m
        LDR     r8, [r1, #168]
        LDR     r9, [r2, #168]
        LDR     r6, [r1], #4
        LDR     r7, [r2], #4
        ; Rotation by one nibble tests each row's own solid color.
        TEQ     r6, r6, ROR #4
        TEQEQ   r8, r8, ROR #4
        TEQEQ   r7, r7, ROR #4
        TEQEQ   r9, r9, ROR #4
        BEQ     repeat_solid_$m
        IF $grouped <> 0
        TEQ     r7, r9
        TEQEQ   r7, r7, ROR #4
        BNE     repeat_palette_$m
        AND     r7, r7, #15
        SUB     r9, r3, #16384
        ADD     r9, r9, r7, LSL #10
        STORE_GROUP_PAIR
        B       repeat_next_$m
        ENDIF

repeat_palette_$m
        STORE_PALETTE_PAIR

repeat_next_$m
        ; Each step increases consumed by 64 and decreases remaining by 1.
        ADD     r4, r4, #63
        TST     r4, #63
        BEQ     present_repeat_done
        TST     r4, #&c0
        BNE     repeat_project_$m

repeat_candidate_$m
        ; At least one whole 32-column block was written. Never compare
        ; or copy a partial tail, and try at most the two preceding blocks.
        AND     r6, r4, #63
        CMP     r6, #4
        BLO     repeat_project_$m
        LDR     r6, [r1]
        LDR     r7, [r1, #-REPEAT_INPUT_BYTES]
        TEQ     r6, r7
        MOVEQ   r5, #REPEAT_INPUT_BYTES
        BEQ     repeat_check_$m

repeat_second_$m
        TST     r4, #&e00
        BEQ     repeat_project_$m
        LDR     r7, [r1, #-(2 * REPEAT_INPUT_BYTES)]
        TEQ     r6, r7
        BNE     repeat_project_$m
        MOV     r5, #(2 * REPEAT_INPUT_BYTES)

repeat_check_$m
        ; The guard already checked the first LOW word of the even row.
        ADD     r12, r1, #4
        SUB     lr, r12, r5
        LDMIA   r12, {r6-r8}
        LDMIA   lr, {r9-r11}
        TEQ     r6, r9
        TEQEQ   r7, r10
        TEQEQ   r8, r11
        BNE     repeat_rejected_$m
        COMPARE_REPEAT_PLANE r2,repeat_rejected_$m
        ADD     r12, r1, #168
        COMPARE_REPEAT_PLANE r12,repeat_rejected_$m
        ADD     r12, r2, #168
        COMPARE_REPEAT_PLANE r12,repeat_rejected_$m

        ; r5 is the source distance in plane bytes. LRFORM needs eight
        ; times that distance. Every word loaded belongs to this row pair.
        SUB     r5, r0, r5, LSL #3
        LDMIA   r5!, {r6-r12, lr}
        STMIA   r0!, {r6-r12, lr}
        LDMIA   r5!, {r6-r12, lr}
        STMIA   r0!, {r6-r12, lr}
        LDMIA   r5!, {r6-r12, lr}
        STMIA   r0!, {r6-r12, lr}
        LDMIA   r5!, {r6-r12, lr}
        STMIA   r0!, {r6-r12, lr}
        ADD     r1, r1, #REPEAT_INPUT_BYTES
        ADD     r2, r2, #REPEAT_INPUT_BYTES
        ADD     r4, r4, #(4 * 63)
        TST     r4, #63
        BEQ     present_repeat_done
        LDR     r5, =&0f0f0f0f
        B       repeat_candidate_$m

repeat_rejected_$m
        TEQ     r5, #REPEAT_INPUT_BYTES
        LDR     r5, =&0f0f0f0f
        BNE     repeat_project_$m
        LDR     r6, [r1]
        B       repeat_second_$m

repeat_solid_$m
        AND     r6, r6, #15
        ORR     r6, r6, r7, LSL #4
        AND     r6, r6, #255
        AND     r8, r8, #15
        ORR     r8, r8, r9, LSL #4
        AND     r8, r8, #255
        LDR     r6, [r3, r6, LSL #2]
        LDR     r8, [r3, r8, LSL #2]
        ORR     r6, r8, r6, LSL #16
        MOV     r7, r6
        MOV     r8, r6
        MOV     r9, r6
        MOV     r10, r6
        MOV     r11, r6
        MOV     r12, r6
        MOV     lr, r6
        STMIA   r0!, {r6-r12, lr}
        B       repeat_next_$m
        MEND

; Same first five arguments as the other leaves, with 1..40 eight-column
; blocks in one WORLD row pair. [entry sp + 4] selects the group table.
; r4 packs consumed (11:6) and remaining (5:0).
; r3 is always the live palette, even in group mode.
native_present_repeat_pair_armv3
        STMFD   sp!, {r4-r11, lr}
        LDR     r4, [sp, #36]
        LDR     r12, [sp, #40]
        LDR     r5, =&0f0f0f0f
        TEQ     r12, #0
        BEQ     repeat_project_plain
        ADD     r3, r3, #16384
        REPEAT_PASS group,1
        REPEAT_PASS plain,0

present_repeat_done
        LDMFD   sp!, {r4-r11, pc}
        LTORG

        EXPORT  hudcert_equal32

        MACRO
        COMPARE16 $left,$right
        LDMIA   $left, {r4-r7}
        LDMIA   $right, {r8-r11}
        CMP     r4, r8
        CMPEQ   r5, r9
        CMPEQ   r6, r10
        CMPEQ   r7, r11
        BNE     hudcert_unequal
        MEND

; APCS-32. Compare four word-aligned spans without overread.
; r0/r1: live LOW/HIGH, r2/r3: reference LOW/HIGH,
; [sp]: second reference row displacement (bytes).
hudcert_equal32
        STMFD   sp!, {r4-r11, lr}
        COMPARE16 r0,r2
        LDR     r12,[sp,#36]
        ADD     r0,r0,#168
        ADD     r2,r2,r12
        COMPARE16 r0,r2
        COMPARE16 r1,r3
        ADD     r1,r1,#168
        ADD     r3,r3,r12
        COMPARE16 r1,r3
        MOV     r0,#1
        LDMFD   sp!, {r4-r11, pc}
hudcert_unequal
        MOV     r0,#0
        LDMFD   sp!, {r4-r11, pc}
        END
