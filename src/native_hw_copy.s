        AREA    |C$$code|, CODE, READONLY
        CODE32
        EXPORT  native_hw_copy_words_armv3

        ; void native_hw_copy_words_armv3(u32 *dst, const u32 *src, u32 words);
        ; Copies words (> 0) between word-aligned, non-overlapping buffers in
        ; eight-word bursts, then a 4/2/1-word tail. Keeps r10/r11 (APCS).
native_hw_copy_words_armv3
        STMFD   sp!,{r4-r9,lr}
        SUBS    r2,r2,#8
        BLT     CopyTail
CopyBurst
        LDMIA   r1!,{r3-r9,r12}
        STMIA   r0!,{r3-r9,r12}
        SUBS    r2,r2,#8
        BGE     CopyBurst
CopyTail
        ADDS    r2,r2,#8
        BEQ     CopyDone
        TST     r2,#4
        LDMNEIA r1!,{r3-r6}
        STMNEIA r0!,{r3-r6}
        TST     r2,#2
        LDMNEIA r1!,{r3,r4}
        STMNEIA r0!,{r3,r4}
        TST     r2,#1
        LDRNE   r3,[r1]
        STRNE   r3,[r0]
CopyDone
        LDMFD   sp!,{r4-r9,pc}

        END
