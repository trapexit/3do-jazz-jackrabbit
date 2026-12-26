        AREA    |C$$code|, CODE, READONLY
        CODE32
        EXPORT  bonus_floor_row_armv3
        EXPORT  bonus_floor_retained_row_armv3
        EXPORT  bonus_floor_aperture_row_armv3
        EXPORT  bonus_floor_copy_tile_armv3

        ; u32 bonus_floor_row_armv3(u32 *out, const BonusNativeGround *ground,
        ;                          const BonusGroundPairRow *row, const u32 *dac);
        ; APCS-32 leaf: preserve r4-r9 and r11, leave sl untouched. The 32-byte
        ; save fits the APCS stack margin; the loop has no stack traffic.
        ; r14 caches Y:X:RGB555. The caller checks aligned upper-half
        ; accumulators, the exact quality-1 half steps and 13-bit anchors.
        MACRO
        CHECK   $miss
        EOR     r2,r14,r5
        TST     r2,#&ff000000
        EOREQ   r2,r14,r4,LSR #8
        TSTEQ   r2,#&00ff0000
        BNE     $miss
        MEND

        MACRO
        LOADTEXEL $bad,$rgb
        ; Add the two unsigned 13-bit anchors; no carry between halves.
        MOV     r2,r4,LSR #24
        ADD     r3,r12,r2,LSL #16
        ADD     r3,r3,r5,LSR #24
        BIC     r3,r3,#&20000000  ; x mod 8192; y modulo handled by masks
        MOV     r14,r3,LSL #3
        AND     r14,r14,#&ff00
        ORR     r14,r14,r3,LSR #21
        LDRB    r14,[r8,r14]
        AND     r14,r14,#63
        CMP     r14,#60
        BHS     $bad              ; never read outside the authored tile bank
        AND     r2,r3,#31
        MOV     r3,r3,LSR #16
        AND     r3,r3,#31
        ORR     r3,r3,r2,LSL #5
        ORR     r3,r3,r14,LSL #10
        LDRB    r3,[r9,r3]
        IF      $rgb = 1
        LDR     r3,[r11,r3,LSL #2]
        ENDIF
        AND     r14,r5,#&ff000000
        MOV     r2,r4,LSR #24
        ORR     r14,r14,r2,LSL #16
        IF      $rgb = 1
        ORR     r14,r14,r3,LSR #16 ; RGB555 from the replicated DAC word
        ELSE
        ORR     r14,r14,r3         ; unmodified 8-bit source index
        ENDIF
        MEND

        MACRO
        PHASE
        ; Two lifts of d/2 restore d. On the odd lift a .5 below bit 16
        ; rounds down on key extraction, for both positive and negative d.
        ; x's low 15 bits are otherwise free; decrement a 160-sample
        ; counter with each x advance without changing its upper phase.
        MOV     r6,r6,ASR #1
        MOV     r7,r7,ASR #1
        SUB     r6,r6,#1
        ORR     r4,r4,#160
        AND     r14,r5,#&ff000000
        EOR     r14,r14,#&01000000 ; first sample must miss even for key zero
        MEND

        MACRO
        ADVANCE
        ADD     r4,r4,r6
        ADD     r5,r5,r7
        MEND

        MACRO
        RGBROW  $tag
        PHASE
PairLoop$tag
        CHECK   MissA$tag
SampleA$tag
        MOV     r1,r14,LSL #16
        ADVANCE
        CHECK   MissB$tag
SampleB$tag
        MOV     r2,r14,LSL #16
        ORR     r1,r1,r2,LSR #16
        STR     r1,[r0],#4
        ADVANCE
        TST     r4,#255
        BNE     PairLoop$tag
        MOV     r0,#1
        LDMFD   sp!,{r4-r9,r11,pc}
        MEND

bonus_floor_row_armv3
        STMFD   sp!,{r4-r9,r11,lr}
        MOV     r11,r3
        LDMIA   r2,{r4-r7}        ; x,y,dx,dy in upper halves
        LDMIA   r1,{r8,r9}        ; grid,tiles
        LDR     r12,[r1,#28]      ; anchor_x
        LDR     r2,[r1,#32]       ; anchor_y
        ORR     r12,r2,r12,LSL #16
        RGBROW  Visible
MissAVisible
        LOADTEXEL BadTile,1
        B       SampleAVisible
MissBVisible
        LOADTEXEL BadTile,1
        B       SampleBVisible
BadTile
        MOV     r0,#0
        LDMFD   sp!,{r4-r9,r11,pc}

        ; u32 bonus_floor_retained_row_armv3(u16 *low, u16 *high,
        ;     const BonusNativeGround *ground, const BonusGroundPairRow *row,
        ;     const u16 *written);
        ; r0/r1 are independent plane cursors. r11 collects four indices
        ; before the two BE32 stores. lr caches Y:X:index across pairs.
        ; r4 bit 8 records whether to merge, separate from phase and count.
        ; Stack: [0] mask cursor, [4] cached sample during a dirty merge,
        ; [8..39] callee-saves/return, [40] caller's fifth argument.
bonus_floor_retained_row_armv3
        SUB     r12,sp,#40
        CMP     r12,r10           ; do not modify sl or cross the stack limit
        MOVLO   r0,#2             ; FALLBACK: no writes on insufficient headroom
        MOVLO   pc,lr
        STMFD   sp!,{r4-r9,r11,lr}
        SUB     sp,sp,#8
        LDMIA   r3,{r4-r7}
        LDMIA   r2,{r8,r9}
        LDR     r12,[r2,#28]
        LDR     r2,[r2,#32]
        ORR     r12,r2,r12,LSL #16
        PHASE
        LDR     r3,[sp,#40]
        CMP     r3,#0
        STRNE   r3,[sp]
        ORRNE   r4,r4,#256
RetainedPair
        CHECK   RetainedMissA0
RetainedA0
        MOV     r11,r14,LSL #24
        ADVANCE
        CHECK   RetainedMissB0
RetainedB0
        MOV     r11,r11,LSR #8
        ORR     r11,r11,r14,LSL #24
        ADVANCE
        CHECK   RetainedMissA1
RetainedA1
        AND     r2,r14,#255
        ORR     r11,r11,r2
        ADVANCE
        CHECK   RetainedMissB1
RetainedB1
        AND     r2,r14,#255
        ORR     r11,r11,r2,LSL #8  ; B0:A0:B1:A1, high to low in the paired word
        MOV     r2,#&f
        ORR     r2,r2,r2,LSL #8
        ORR     r2,r2,r2,LSL #16   ; one lower nibble mask in each index byte
        AND     r3,r2,r11,LSR #4   ; HIGH4 nibbles
        AND     r2,r2,r11          ; LOW4 nibbles
        ORR     r2,r2,r2,LSL #4
        ORR     r3,r3,r3,LSL #4
        TST     r4,#256
        BNE     RetainedMasked
RetainedStore
        STR     r2,[r0],#4
        STR     r3,[r1],#4
        ADVANCE
        TST     r4,#255
        BNE     RetainedPair
        MOV     r0,#1
RetainedReturn
        ADD     sp,sp,#8
        LDMFD   sp!,{r4-r9,r11,pc}
RetainedMasked
        LDR     r11,[sp]
        ADD     r11,r11,#4
        STR     r11,[sp]
        LDR     r11,[r11,#-4]      ; a BE32 mask has the same quartet order
        CMP     r11,#0
        BEQ     RetainedStore
        STR     lr,[sp,#4]
        LDR     lr,[r0]
        BIC     r2,r2,r11
        AND     lr,lr,r11
        ORR     r2,r2,lr
        LDR     lr,[r1]
        BIC     r3,r3,r11
        AND     lr,lr,r11
        ORR     r3,r3,lr
        LDR     lr,[sp,#4]
        B       RetainedStore
RetainedMissA0
        LOADTEXEL RetainedBadTile,0
        B       RetainedA0
RetainedMissB0
        LOADTEXEL RetainedBadTile,0
        B       RetainedB0
RetainedMissA1
        LOADTEXEL RetainedBadTile,0
        B       RetainedA1
RetainedMissB1
        LOADTEXEL RetainedBadTile,0
        B       RetainedB1
RetainedBadTile
        MOV     r0,#0
        B       RetainedReturn

        MACRO
        LOADAPERTURE
        ; Shift/truncate keeps each wrapped 9-bit coordinate in bits 31:23.
        ; Move x to 22:14 and let the byte load shift the merged y:x down.
        MOV     r2,r4,LSR #24
        ADD     r3,r9,r2,LSL #23
        ADD     r14,r12,r5,LSR #24
        MOV     r14,r14,LSL #23
        ORR     r3,r14,r3,LSR #9
        LDRB    r3,[r8,r3,LSR #14] ; offset in 0..512*512-1
        LDR     r3,[r11,r3,LSL #2] ; 8-bit index into 256 aligned words
        AND     r14,r5,#&ff000000
        ORR     r14,r14,r2,LSL #16
        ORR     r14,r14,r3,LSR #16 ; ignore the lower palette halfword
        MEND

        ; u32 bonus_floor_aperture_row_armv3(u32 *out, const BonusNativeGround *ground,
        ;     const BonusGroundPairRow *row, const u32 *colors, const u8 *pixels);
        ; The caller admits the complete 512x512 byte aperture. colors holds
        ; RGB555 in each upper halfword and zero below. The 36-byte packed
        ; frame contains only callee saves; there are no nested calls.
bonus_floor_aperture_row_armv3
        STMFD   sp!,{r4-r11,lr}
        ; Low halfword packs x16, high halfword packs y16. The signed
        ; increments cannot overflow x into y if both ends of the
        ; monotone sample span stay in the same x16 window.
        LDR     r12,[r2,#8]
        MOV     r4,r12,ASR #16
        RSB     r5,r4,r4,LSL #4   ; 15*dx
        ADD     r5,r5,r4,LSL #6   ; 79*dx
        ADD     r5,r5,r12,ASR #17
        LDR     r4,[r2]
        ADD     r5,r5,r4,LSR #16
        MOVS    r7,r5,LSR #16
        BNE     ApertureSplitPhase

        ; Samples are i*step and i*step+floor(step/2), i=0..79. Both
        ; alternating increments have the sign of step or are zero.
        ; Verify Y16 and both absolute sectors at the first and last samples.
        LDR     r7,[r2,#12]
        MOV     r11,r7,ASR #16
        RSB     r8,r11,r11,LSL #4
        ADD     r8,r8,r11,LSL #6
        ADD     r8,r8,r7,ASR #17
        LDR     r6,[r2,#4]
        ADD     r8,r8,r6,LSR #16
        MOVS    r11,r8,LSR #16
        BNE     AperturePackedPhase
        ADD     r9,r1,#28
        LDMIA   r9,{r9,r10}
        ADD     r11,r9,r4,LSR #24
        ADD     lr,r9,r5,LSR #8
        MOV     r11,r11,LSR #9
        CMP     r11,lr,LSR #9
        BNE     AperturePackedPhase
        SUB     r9,r9,r11,LSL #9
        ADD     r11,r10,r6,LSR #24
        ADD     lr,r10,r8,LSR #8
        MOV     r11,r11,LSR #9
        CMP     r11,lr,LSR #9
        BNE     AperturePackedPhase
        SUB     r10,r10,r11,LSL #9
        B       ApertureAdjustedPhase

AperturePackedPhase
        MOV     r11,r3
        LDR     r5,[r2,#4]
        ORR     r4,r5,r4,LSR #16
        LDR     r6,[r2,#20]
        ADD     r6,r6,r12,ASR #17 ; packed first half-step
        LDR     r7,[r2,#12]
        ADD     r7,r7,r12,ASR #16
        SUB     r7,r7,r6          ; residual half preserves odd signed steps
        LDR     r8,[sp,#36]
        ADD     r1,r1,#28
        LDMIA   r1,{r9,r12}
        MOV     r9,r9,LSL #23
        MOV     r3,r12
        ADD     r10,r0,#320
        LDR     r5,=&ff00ff00
        EOR     lr,r4,#&100       ; first sample must load even for key zero
        MACRO
        LOADPACKED
        AND     r2,r4,#&ff00
        ADD     r2,r9,r2,LSL #15
        ADD     r12,r3,r4,LSR #24
        MOV     r12,r12,LSL #23
        ORR     r2,r12,r2,LSR #9
        LDRB    r2,[r8,r2,LSR #14]
        LDR     r12,[r11,r2,LSL #2]
        MOV     lr,r4
        MEND

        ; One pair word. After A, lr/r12 name A's texel, so a B hit
        ; replicates A's upper-halfword color into the lower half.
        MACRO
        PACKEDPAIR $n,$path
        EOR     r2,r4,lr
        TST     r2,r5
        BNE     PackedMissA$path$n
PackedA$path$n
        ADD     r4,r4,r6
        EOR     r2,r4,lr
        TST     r2,r5
        BNE     PackedMissB$path$n
        ORR     r1,r12,r12,LSR #16
PackedB$path$n
        STR     r1,[r0],#4
        ADD     r4,r4,r7
        MEND

        MACRO
        PACKEDMISS $n,$path,$load
PackedMissA$path$n
        $load
        B       PackedA$path$n
PackedMissB$path$n
        MOV     r1,r12
        $load
        ORR     r1,r1,r12,LSR #16
        B       PackedB$path$n
        MEND

PackedQuad
        PACKEDPAIR 0,Wrapped
        PACKEDPAIR 1,Wrapped
        PACKEDPAIR 2,Wrapped
        PACKEDPAIR 3,Wrapped
        CMP     r0,r10
        BNE     PackedQuad
        MOV     r0,#1
        LDMFD   sp!,{r4-r11,pc}
        PACKEDMISS 0,Wrapped,LOADPACKED
        PACKEDMISS 1,Wrapped,LOADPACKED
        PACKEDMISS 2,Wrapped,LOADPACKED
        PACKEDMISS 3,Wrapped,LOADPACKED
        LTORG

ApertureSplitPhase
        LDMFD   sp!,{r4-r11,lr}
        STMFD   sp!,{r4-r9,r11,lr}
        MOV     r11,r3
        LDMIA   r2,{r4-r7}
        LDR     r8,[sp,#32]       ; caller's fifth argument
        ADD     r1,r1,#28
        LDMIA   r1,{r9,r12}       ; anchor_x, anchor_y
        MOV     r9,r9,LSL #23
        RGBROW  Aperture
MissAAperture
        LOADAPERTURE
        B       SampleAAperture
MissBAperture
        LOADAPERTURE
        B       SampleBAperture

        MACRO
        LOADADJUSTED
        MOV     r2,r4,LSR #24
        ADD     r2,r8,r2,LSL #9
        AND     r3,r4,#&ff00
        LDRB    r2,[r2,r3,LSR #8]
        LDR     r12,[r11,r2,LSL #2]
        MOV     lr,r4
        MEND

ApertureAdjustedPhase
        ; Rebase each axis at its smallest sampled whole texel. With at
        ; most &7f00 Q8 units of travel, both unsigned Q9 lanes fit in
        ; sixteen bits, including the original half-step's half bit.
        MOV     r1,r4,LSR #16
        SUBS    r11,r5,r1
        RSBMI   r11,r11,#0
        CMP     r11,#&7f00
        BHI     ApertureWidePhase
        MOV     r1,r6,LSR #16
        SUBS    r11,r8,r1
        RSBMI   r11,r11,#0
        CMP     r11,#&7f00
        BHI     ApertureWidePhase
        CMP     r4,r5,LSL #16
        MOVLS   r1,r4,LSR #24
        MOVHI   r1,r5,LSR #8
        ADD     r9,r9,r1
        SUB     r4,r4,r1,LSL #24
        CMP     r6,r8,LSL #16
        MOVLS   r1,r6,LSR #24
        MOVHI   r1,r8,LSR #8
        ADD     r10,r10,r1
        SUB     r6,r6,r1,LSL #24
        MOV     r4,r4,LSL #1
        ORR     r4,r4,r6,LSR #15   ; high X Q9, low Y Q9

        ; A sign xor cheaply estimates |dx|+|dy|; this selects work
        ; only, never sampling. Wide-slope groups use the scalar loop.
        MOV     r1,r12,ASR #16
        EOR     r1,r1,r1,ASR #31
        MOV     r11,r7,ASR #16
        EOR     r11,r11,r11,ASR #31
        ADD     r1,r1,r11
        CMP     r1,#72
        MOV     r6,r7,ASR #16
        ADD     r6,r6,r12          ; dx in high lane, signed dy below
        MOV     r11,r3
        LDR     r8,[sp,#36]
        ADD     r8,r8,r9
        ADD     r8,r8,r10,LSL #9
        ADD     r10,r0,#320
        LDR     r5,=&fe00fe00
        EOR     lr,r4,#&200
        RSB     r9,r6,r6,LSL #3   ; advance from sample 0 to sample 7
        ADRLS   r12,RunProof
        ADRHI   r12,NarrowQuad
        MOV     pc,r12

ApertureWidePhase
        ; The shared sector bias can be negative; only the final effective
        ; address is dereferenced, and it is always inside the aperture.
        LDR     r8,[sp,#36]
        ADD     r8,r8,r9
        ADD     r8,r8,r10,LSL #9
        MOV     r11,r3
        ORR     r4,r6,r4,LSR #16
        LDR     r6,[r2,#20]
        ADD     r6,r6,r12,ASR #17
        ADD     r7,r7,r12,ASR #16
        SUB     r7,r7,r6
        ADD     r10,r0,#320
        LDR     r5,=&ff00ff00
        EOR     lr,r4,#&100
AdjustedQuad
        PACKEDPAIR 0,Adjusted
        PACKEDPAIR 1,Adjusted
        PACKEDPAIR 2,Adjusted
        PACKEDPAIR 3,Adjusted
        CMP     r0,r10
        BNE     AdjustedQuad
        MOV     r0,#1
        LDMFD   sp!,{r4-r11,pc}
        PACKEDMISS 0,Adjusted,LOADADJUSTED
        PACKEDMISS 1,Adjusted,LOADADJUSTED
        PACKEDMISS 2,Adjusted,LOADADJUSTED
        PACKEDMISS 3,Adjusted,LOADADJUSTED

        MACRO
        LOADNARROW
        AND     r2,r4,#&fe00
        ORR     r2,r2,r4,LSR #25
        LDRB    r2,[r8,r2]
        LDR     r7,[r11,r2,LSL #2]
        MOV     lr,r4
        ORR     r7,r7,r7,LSR #16
        MEND

        MACRO
        NARROWPAIR $n
        EOR     r2,r4,lr
        TST     r2,r5
        BNE     NarrowMissA$n
NarrowA$n
        ADD     r4,r4,r6
        EOR     r2,r4,lr
        TST     r2,r5
        BNE     NarrowMissB$n
        STR     r7,[r0],#4
NarrowFinish$n
        ADD     r4,r4,r6
        MEND

        MACRO
        NARROWMISS $n
NarrowMissA$n
        LOADNARROW
        B       NarrowA$n
NarrowMissB$n
        EOR     r1,r7,r7,LSR #16   ; A's upper-halfword only
        LOADNARROW
        ORR     r1,r1,r7,LSR #16
        STR     r1,[r0],#4
        B       NarrowFinish$n
        MEND

RunProof
        ; Sample 7 is the final *written* sample, not the next group's
        ; first phase. Neither axis can change and then return between
        ; the ends: both are monotone in the admitted single sector.
        ADD     r2,r4,r9
        EOR     r2,r2,r4
        TST     r2,r5
        BEQ     RunCheckCache
NarrowQuad
        NARROWPAIR 0
        NARROWPAIR 1
        NARROWPAIR 2
        NARROWPAIR 3
        CMP     r0,r10
        MOVNE   pc,r12
        MOV     r0,#1
        LDMFD   sp!,{r4-r11,pc}
        NARROWMISS 0
        NARROWMISS 1
        NARROWMISS 2
        NARROWMISS 3

RunCheckCache
        EOR     r2,r4,lr
        TST     r2,r5
        BNE     RunMiss
RunStore
        MOV     r1,r7
        MOV     r2,r7
        MOV     r3,r7
        STMIA   r0!,{r1-r3,r7}
        ADD     r4,r4,r6,LSL #3
        CMP     r0,r10
        BNE     RunProof
        MOV     r0,#1
        LDMFD   sp!,{r4-r11,pc}
RunMiss
        LOADNARROW
        B       RunStore
        LTORG

        ; 32 contiguous 32-byte source rows to 32 rows at 512-byte pitch.
        ; r0 and r1 are aligned; APCS-32 leaf with a 24-byte save.
bonus_floor_copy_tile_armv3
        STMFD   sp!,{r4-r8,lr}
        MOV     lr,#32
ApertureCopyRow
        LDMIA   r1!,{r2-r8,r12}
        STMIA   r0,{r2-r8,r12}
        ADD     r0,r0,#512
        SUBS    lr,lr,#1
        BNE     ApertureCopyRow
        LDMFD   sp!,{r4-r8,pc}
        END
