        AREA    |C$$code|, CODE, READONLY
        CODE32
        EXPORT  lrform_fill_pairs_armv3
        EXPORT  lrform_fill_blocks_armv3

        ; void lrform_fill_pairs_armv3(u32 *out, const u32 *pairs, u32 count);
        ; Writes count LRFORM row pairs of exactly 320 words each; every word
        ; of pair i is pairs[i] (upper row in the high halfword). count > 0.
lrform_fill_pairs_armv3
        STMFD   sp!,{r4-r9,lr}
FillPair
        LDR     r3,[r1],#4
        MOV     r4,r3
        MOV     r5,r3
        MOV     r6,r3
        MOV     r7,r3
        MOV     r8,r3
        MOV     r9,r3
        MOV     r12,r3
        MOV     lr,#10            ; 10 x 32 words = 320
FillWords
        STMIA   r0!,{r3-r9,r12}
        STMIA   r0!,{r3-r9,r12}
        STMIA   r0!,{r3-r9,r12}
        STMIA   r0!,{r3-r9,r12}
        SUBS    lr,lr,#1
        BNE     FillWords
        SUBS    r2,r2,#1
        BNE     FillPair
        LDMFD   sp!,{r4-r9,pc}

        ; r0 = destination, r1 = pair words, r2 = pair count, r3 = block width.
        ; Keep r10 (APCS stack limit) untouched.
lrform_fill_blocks_armv3
        STMFD   sp!,{r4-r9,r11,lr}
FillBlockPair
        LDR     r4,[r1],#4
        MOV     r5,r4
        MOV     r6,r4
        MOV     r7,r4
        MOV     r8,r4
        MOV     r9,r4
        MOV     r12,r4
        MOV     lr,r4
        MOVS    r11,r3,LSR #5    ; Complete 32-word groups.
        BEQ     FillBlockTail
FillBlockWords
        STMIA   r0!,{r4-r9,r12,lr}
        STMIA   r0!,{r4-r9,r12,lr}
        STMIA   r0!,{r4-r9,r12,lr}
        STMIA   r0!,{r4-r9,r12,lr}
        SUBS    r11,r11,#1
        BNE     FillBlockWords
FillBlockTail
        TST     r3,#16
        STMNEIA r0!,{r4-r9,r12,lr}
        STMNEIA r0!,{r4-r9,r12,lr}
        TST     r3,#8
        STMNEIA r0!,{r4-r9,r12,lr}
        SUBS    r2,r2,#1
        ADDNE   r0,r0,#1280      ; 320 LRFORM words per row pair.
        SUBNE   r0,r0,r3,LSL #2  ; Undo writeback to keep the same column.
        BNE     FillBlockPair
        LDMFD   sp!,{r4-r9,r11,pc}

        END
