        AREA    |C$$code|, CODE, READONLY
        EXPORT  menu_plasma_row_armv3

; APCS-32: destination r0, aligned immutable sources r1/r2.
; These are disjoint 160-byte rows. Both source bytes were masked at
; menu entry, so each sum is carry-free across bytes. The mask keeps
; the original low nibble of each of the four independent byte sums.
menu_plasma_row_armv3
        STMFD   sp!, {r4-r11, lr}
        LDR     r3, =&0f0f0f0f
        MOV     r12, #10
plasma_row_words
        LDMIA   r1!, {r4-r7}
        LDMIA   r2!, {r8-r11}
        ADD     r4, r4, r8
        ADD     r5, r5, r9
        ADD     r6, r6, r10
        ADD     r7, r7, r11
        AND     r4, r4, r3
        AND     r5, r5, r3
        AND     r6, r6, r3
        AND     r7, r7, r3
        STMIA   r0!, {r4-r7}
        SUBS    r12, r12, #1
        BNE     plasma_row_words
        LDMFD   sp!, {r4-r11, pc}
        LTORG
        END
