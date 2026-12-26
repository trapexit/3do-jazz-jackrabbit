        AREA    |C$$code|, CODE, READONLY
        EXPORT  menu_plasma_winter_row_armv3
        IMPORT  menu_plasma_row_armv3

; Big-endian APCS-32. r0: aligned destination (160 bytes). r1/r2: any
; contiguous 160-byte windows of the same word-aligned, low-nibble field.
; Select the shifts once per row. Each aligned source word that intersects
; a window is fetched once, including its partial head/tail if unaligned.
menu_plasma_winter_row_armv3
        AND     r3, r1, #3
        AND     r12, r2, #3
        ORRS    r3, r12, r3, LSL #2
        BEQ     menu_plasma_row_armv3
        STMFD   sp!, {r4-r11, lr}
        BIC     r1, r1, #3
        BIC     r2, r2, #3
        LDR     r11, winter_mask
        MOV     r12, #10
        ADD     pc, pc, r3, LSL #2
        ; PC reads as the address of this ADD + 8; index zero took BEQ.
winter_done
        LDMFD   sp!, {r4-r11, pc}
winter_mask
        DCD     &0f0f0f0f
        B       row01
        B       row02
        B       row03
        B       swap01
        B       row11
        B       row12
        B       row13
        B       swap02
        B       swap12
        B       row22
        B       row23
        B       swap03
        B       swap13
        B       swap23
        B       row33

; r3 no longer holds the dispatch index: use it as the per-byte mask.
; For equal alignments, add the aligned input words *before* shifting;
; nibble sums are at most 30 and cannot carry into neighbouring bytes.
        MACRO
$entry  SAME    $loop,$shift
$entry  MOV     r3, r11
        LDR     lr, [r1], #4
        LDR     r4, [r2], #4
        ADD     lr, lr, r4
$loop   LDMIA   r1!, {r4-r7}
        LDMIA   r2!, {r8-r11}
        ADD     r8, r4, r8
        ADD     r9, r5, r9
        ADD     r10, r6, r10
        ADD     r11, r7, r11
        MOV     r4, lr, LSL #$shift
        ORR     r4, r4, r8, LSR #(32-$shift)
        MOV     r5, r8, LSL #$shift
        ORR     r5, r5, r9, LSR #(32-$shift)
        MOV     r6, r9, LSL #$shift
        ORR     r6, r6, r10, LSR #(32-$shift)
        MOV     r7, r10, LSL #$shift
        ORR     r7, r7, r11, LSR #(32-$shift)
        MOV     lr, r11
        STORE4  $loop
        MEND

        MACRO
        STORE4  $loop
        AND     r4, r4, r3
        AND     r5, r5, r3
        AND     r6, r6, r3
        AND     r7, r7, r3
        STMIA   r0!, {r4-r7}
        SUBS    r12, r12, #1
        BNE     $loop
        B       winter_done
        MEND

; Distinct alignments. By commutativity we need only six loops. Feed
; the two disjoint pieces of each B word directly into the lane sums.
        MACRO
$swap   MIXED   $entry,$loop,$a,$b
$swap   MOV     r4, r1
        MOV     r1, r2
        MOV     r2, r4
$entry  MOV     r3, r11
        LDR     r8, [r2], #4
        IF      $a <> 0
        LDR     lr, [r1], #4
        ENDIF
$loop
        IF      $a = 0
        LDMIA   r1!, {r4-r7}
        ELSE
        ; Build the A outputs in ascending order, retaining the last
        ; aligned word in lr until the next iteration.
        MOV     r4, lr, LSL #$a
        LDMIA   r1!, {r5-r7, lr}
        ORR     r4, r4, r5, LSR #(32-$a)
        MOV     r5, r5, LSL #$a
        ORR     r5, r5, r6, LSR #(32-$a)
        MOV     r6, r6, LSL #$a
        ORR     r6, r6, r7, LSR #(32-$a)
        MOV     r7, r7, LSL #$a
        ORR     r7, r7, lr, LSR #(32-$a)
        ENDIF
        IF      $a = 0
        LDMIA   r2!, {r9-r11, lr}
        ELSE
        LDMIA   r2!, {r9-r11}
        ENDIF
        ADD     r4, r4, r8, LSL #$b
        ADD     r4, r4, r9, LSR #(32-$b)
        ADD     r5, r5, r9, LSL #$b
        ADD     r5, r5, r10, LSR #(32-$b)
        ADD     r6, r6, r10, LSL #$b
        ADD     r6, r6, r11, LSR #(32-$b)
        IF      $a = 0
        MOV     r8, lr
        ELSE
        LDR     r8, [r2], #4
        ENDIF
        ADD     r7, r7, r11, LSL #$b
        ADD     r7, r7, r8, LSR #(32-$b)
        STORE4  $loop
        MEND

swap01  MIXED   row01, loop01, 0, 8
swap02  MIXED   row02, loop02, 0, 16
swap03  MIXED   row03, loop03, 0, 24
swap12  MIXED   row12, loop12, 8, 16
swap13  MIXED   row13, loop13, 8, 24
swap23  MIXED   row23, loop23, 16, 24
row11   SAME    loop11, 8
row22   SAME    loop22, 16
row33   SAME    loop33, 24
        END
