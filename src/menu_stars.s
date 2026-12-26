        AREA    |C$$code|, CODE, READONLY
        EXPORT  menu_stars_tick_armv3
        EXPORT  menu_stars_rgb_armv3

; r5 = pixels - 2*index. Near centers (including wrapped rows) fit
; in unsigned 16-bit raster coordinates; r5 + 2*pointer gives the
; corresponding opaque RGB555 address. ARMv3 has no halfword stores.
        MACRO
        RGBWRITE $base,$offset
        AND     r12,r12,#255
        LDR     r12,[r11,r12,LSL #2]
        ADD     r6,r5,$base,LSL #1
        STRB    r12,[r6,#(2*$offset+1)]
        MOV     r12,r12,LSR #8
        STRB    r12,[r6,#(2*$offset)]
        MEND

        MACRO
        RGBPIX $ins,$base,$offset,$weight
        LDRB    r12,[$base,#$offset]
        TST     r12,#128
        BEQ     %FT01
        $ins    r12,r12,#$weight
        STRB    r12,[$base,#$offset]
        RGBWRITE $base,$offset
01
        MEND

; r11 is the bitwise AND of every *changed* result. A bit missing from
; bits 7:5 means that coded transport must retire, including on 255+1.
; Ignore old values below 128 even after an earlier write wrapped.
        MACRO
        PIXEL $ins,$base,$offset,$weight
        LDRB    r12,[$base,#$offset]
        TST     r12,#128
        $ins.NE r12,r12,#$weight
        STRNEB  r12,[$base,#$offset]
        ANDNE   r11,r11,r12
        MEND

; Valid projections have x=3..316, y=2..197. The four-row near form can
; cross address zero, but the three same-row neighbors never straddle it.
; All other offsets stay in the 65536-byte native raster. Preserve actual
; head-before-tail ordering and update every state slot even when clipped.
        MACRO
        FOOT $ins,$depth,$tag,$done,$pixel,$rgb
        CMP     $depth,#300
        BLT     larger$tag
        LDRB    r12,[r9]
        CMP     r12,#128
        BLO     $done
        CMP     $depth,#400
        $ins.GE r12,r12,#1
        $ins.LT r12,r12,#2
        STRB    r12,[r9]
        IF      $rgb
        RGBWRITE r9,0
        ELSE
        AND     r11,r11,r12
        ENDIF
        B       $done
larger$tag
        CMP     $depth,#200
        BLT     close$tag
        $pixel  $ins,r9,0,2
        $pixel  $ins,r9,1,1
        $pixel  $ins,r9,320,1
        $pixel  $ins,r9,321,2
        B       $done
close$tag
        CMP     $depth,#100
        BLT     near$tag
        SUB     r9,r9,#320
        $pixel  $ins,r9,0,2
        $pixel  $ins,r9,-1,2
        $pixel  $ins,r9,1,2
        $pixel  $ins,r9,-320,2
        $pixel  $ins,r9,320,2
        B       $done
near$tag
        SUB     r9,r9,#640
        $pixel  $ins,r9,0,2
        $pixel  $ins,r9,-2,2
        $pixel  $ins,r9,2,2
        $pixel  $ins,r9,-1,2
        $pixel  $ins,r9,1,2
        SUB     r10,r9,#320
        CMP     r10,r3
        ADDLO   r10,r10,#65536
        $pixel  $ins,r10,0,2
        SUB     lr,r9,#640
        CMP     lr,r3
        ADDLO   lr,lr,#65536
        $pixel  $ins,lr,0,2
        $pixel  $ins,r9,320,2
        $pixel  $ins,r9,640,2
        $pixel  $ins,r10,-1,2
        $pixel  $ins,r10,1,2
        $pixel  $ins,r9,319,2
        $pixel  $ins,r9,321,2
        B       $done
        MEND

; APCS-32 leaf. Nonaliasing arrays each have 512 32-bit words, in the
; order X, Y, head, tail. History rows each hold eight signed offsets.
; r0 = X, r1 = first head-history slot, r2 = packed projection table,
; r3 = 65536-byte raster, arguments 5,6 are count and signed slot stride.
        MACRO
        TICK $entry,$tag,$pixel,$rgb
$entry
        STMFD   sp!,{r4-r11,lr}
        LDR     r6,[sp,#36]
        LDR     r5,[sp,#40]
        ADD     r6,r0,r6,LSL #2
        ADD     r4,r0,#4096
        IF      $rgb
        LDR     r11,[sp,#44]
        RSB     r5,r3,#65536
        STMFD   sp!,{r6}
        ELSE
        MVN     r11,#0
        ENDIF
        CMP     r0,r6
        BHS     star_done$tag
star_loop$tag
        LDR     r7,[r4]
        LDR     r8,[r4,#2048]
        SUBS    r7,r7,#2
        STR     r7,[r4]
        BLE     head_clipped$tag
        ADD     lr,r2,r7,LSL #2
        LDR     r10,[r0]
        LDR     r12,[r0,#2048]
        LDRB    r9,[lr,r10]
        LDRB    r12,[lr,r12]
        CMP     r9,#255
        CMPNE   r12,#255
        BEQ     head_clipped$tag
        TST     r10,#1
        ADDEQ   r9,r9,#160
        ADD     r12,r12,r12,LSL #2
        ADD     r9,r9,r12,LSL #6
        STR     r9,[r1]
        ADD     r9,r3,r9
        FOOT    SUB,r7,head$tag,tail_start$tag,$pixel,$rgb
head_clipped$tag
        MVN     r9,#0
        STR     r9,[r1]
tail_start$tag
        CMP     r8,#0
        BLT     tail_move$tag
        ADD     r12,r7,#16
        CMP     r8,r12
        BLT     star_next$tag
tail_move$tag
        SUB     r8,r8,#2
        STR     r8,[r4,#2048]
        CMP     r8,#500
        BGE     star_next$tag
        IF      $rgb
        LDR     r6,[sp,#44]
        LDR     r9,[r1,r6]
        ELSE
        LDR     r9,[r1,r5]
        ENDIF
        CMP     r9,#0
        BLT     tail_reset$tag
        ADD     r9,r3,r9
        FOOT    ADD,r8,tail$tag,star_next$tag,$pixel,$rgb
tail_reset$tag
        MOV     r12,#500
        STR     r12,[r4]
        STR     r12,[r4,#2048]
star_next$tag
        ADD     r4,r4,#4
        ADD     r1,r1,#32
        ADD     r0,r0,#4
        IF      $rgb
        LDR     r6,[sp]
        ENDIF
        CMP     r0,r6
        BLO     star_loop$tag
star_done$tag
        IF      $rgb
        ADD     sp,sp,#4
        ELSE
        AND     r0,r11,#224
        CMP     r0,#224
        MOVNE   r0,#1
        MOVEQ   r0,#0
        ENDIF
        LDMFD   sp!,{r4-r11,pc}
        MEND

        TICK    menu_stars_tick_armv3,coded,PIXEL,{FALSE}
        TICK    menu_stars_rgb_armv3,rgb,RGBPIX,{TRUE}
        END
