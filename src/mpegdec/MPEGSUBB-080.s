; NOTE: these routines use AMMX and E0-E23. The calling task must set SR bit 11 (ori.w #$800,sr; player.c does) so the OS saves E0-E23 on task switches.
;
; This file is part of MPEGALibrary.
; Copyright (C) 1999 Stephane Tavenard
;
; MPEGALibrary is free software: you can redistribute it and/or modify
; it under the terms of the GNU Lesser General Public License as published by
; the Free Software Foundation, either version 3 of the License, or
; (at your option) any later version.
;
; MPEGALibrary is distributed in the hope that it will be useful,
; but WITHOUT ANY WARRANTY; without even the implied warranty of
; MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
; GNU Lesser General Public License for more details.
;
; You should have received a copy of the GNU Lesser General Public License
; along with MPEGALibrary.  If not, see <http://www.gnu.org/licenses/>.
;
; Modified for ApolloRadio (Apollo 68080), 2026.
;
;------------------------------------------------------------------------------
;
;   File    :   MPEGSUBB.a
;
;   Author  :   Stéphane TAVENARD
;
;   (C) Copyright 1997-1998 Stéphane TAVENARD
;       All Rights Reserved
;
;   #Rev|   Date   |                      Comment
;   ----|----------|--------------------------------------------------------
;   0   |10/04/1997| Initial revision                                     ST
;   1   |18/05/1997| Optimized windowing for '060                         ST
;   2   |01/11/1997| Use link instead of static vars                      ST
;   3   |08/04/1998| Use overflow optimization from ... (IRC man)         ST
;   4   |21/06/1998| Use external dewindow                                ST
;
;   ------------------------------------------------------------------------
;
;   MPEG SUBroutines optimized !
;
;------------------------------------------------------------------------------
               XDEF     @MPEGSUBB_antialias
               XDEF     _MPEGSUBB_antialias

               XDEF     @MPEGSUBB_filter_band
               XDEF     _MPEGSUBB_filter_band

               XDEF     @MPEGSUBB_window_band
               XDEF     _MPEGSUBB_window_band

               XDEF     @MPEGSUBB_filter_band_mac
               XDEF     _MPEGSUBB_filter_band_mac

               XDEF     @MPEGSUBB_window_mac
               XDEF     _MPEGSUBB_window_mac

;               XDEF     @MPEGSUBB_config ; #2
;               XDEF     _MPEGSUBB_config ; #2

               section  .text,code         ; merged with the C code: one hunk (see Makefile)

INT_FACTOR     equ      14

ALIAS_BITS     equ      15

;
; ALIAS_U bu,csi,bd,cai,<tmp reg>,<reg>
; performs: (bu * csi) - (bd * cai) -> <reg>
; <tmp reg> is used for calculation
; d6 must be set to ALIAS_BITS, d4 to 1 << (ALIAS_BITS - 1) (rounded; MPEGA truncated)
;
ALIAS_U        MACRO
               move.w   \1,\6
               muls.w   \2,\6
               move.w   \3,\5
               muls.w   \4,\5
               sub.l    \5,\6
               add.l    d4,\6              ; rounding (d4 = $4000)
               asr.l    d6,\6
               ENDM
;
; ALIAS_D bd,csi,bu,cai,<tmp reg>,<reg>
; performs: (bd * csi) + (bu * cai) -> <reg>
; <tmp reg> is used for calculation
; d6 must be set to ALIAS_BITS, d4 to 1 << (ALIAS_BITS - 1)
;
ALIAS_D        MACRO
               move.w   \1,\6
               muls.w   \2,\6
               move.w   \3,\5
               muls.w   \4,\5
               add.l    \5,\6
               add.l    d4,\6              ; rounding (d4 = $4000)
               asr.l    d6,\6
               ENDM

bd             equr             a1
bu             equr             a2

;
; ALIAS_B csi,cai
; perform 1 alias butterfly
; uses d0..d3
;
ALIAS_B            MACRO
               move.w   -(bu),d2
               move.w   (bd),d3
               ALIAS_U  d2,\1,d3,\2,d0,d1
               move.w   d1,(bu)
               ALIAS_D  d3,\1,d2,\2,d0,d1
               move.w   d1,(bd)+
               ENDM

; Layer III antialiasing filter
;
; a0 = sample buffer xr (INT16)
; d0 = sblimit
;
_MPEGSUBB_antialias

               movem.l  d2-d7/a2,-(sp)

               move.w   d0,d7
               subq.w   #1,d7
               bmi.w      antialias2
               clr.l    d5              ; d5 =i = 0
               moveq.l  #ALIAS_BITS,d6  ; for alias mult
               move.l   #1<<(ALIAS_BITS-1),d4 ; rounding
antialias1
               add.l    #18,d5          ; i += SSLIMIT
               lea      (a0,d5.w*2),bu  ; bu = xr[ i ]
               move.l   bu,bd           ; bd = bu
               ALIAS_B  #28098,#-16858
               ALIAS_B  #28892,#-15457
               ALIAS_B  #31117,#-10268
               ALIAS_B  #32221,#-5960
               ALIAS_B  #32621,#-3099
               ALIAS_B  #32740,#-1342
               ALIAS_B  #32764,#-465
               ALIAS_B  #32767,#-121
               subq.w   #1,d7
               bge.w    antialias1
               ;dbra     d7,antialias1
antialias2
               movem.l  (sp)+,d2-d7/a2
               rts

; Layer III antialiasing on the V4 MAC, word mode (core 12894d+; mpeg3dec.c gates it with
; MPEGSUB_mac). Same arguments and bit-exact with MPEGSUBB_antialias: every product goes in
; exact ([w|0000] operands), movec returns the sum, + $4000, asr.l #15 and move.w as ALIAS_U/ALIAS_D.
; Loop order swapped: for each of the 8 butterflies k (one coefficient pair cs|ca in d5), all
; sblimit boundaries i (bu = xr[18i-1-k], bd = xr[18i+k], stride 36 bytes). The loop body
; does the MACs of boundary n and reads, scales and stores boundary n-1, so the movec of a
; sum comes a dozen instructions after its last MAC.
;
; a0 = sample buffer xr (INT16)
; d0 = sblimit
;
               XDEF     @MPEGSUBB_antialias_mac
               XDEF     _MPEGSUBB_antialias_mac
@MPEGSUBB_antialias_mac
_MPEGSUBB_antialias_mac
               movem.l  d2-d7/a2-a5,-(sp)
               move.w   d0,d4
               ext.l    d4
               ble.w    aamac9
               moveq.l  #15,d6
               dc.w     $4E7A,$081C               ; movec ACC0,d0: clear
               dc.w     $4E7A,$081D               ; movec ACC1,d0: clear
               lea      aamac_c(pc),a3            ; cs<<16 | ca per butterfly k
               lea      34(a0),a4                 ; &xr[17 - k]
               lea      36(a0),a5                 ; &xr[18 + k]
               movea.l  #$4000,a0                 ; rounding, as ALIAS_U/ALIAS_D's d4
aamac1
               move.l   (a3)+,d5
               movea.l  a4,a2
               movea.l  a5,a1
               move.l   d4,d1                     ; boundaries
               move.w   (a2),d2                   ; boundary 0: MACs only
               move.w   (a1),d3
               dc.w     $4C02,$D022               ; mac.w d2.L x d5.H -> ACC0  (+bu*cs)
               dc.w     $4C03,$5C22               ; msac.w d3.L x d5.L -> ACC0 (-bd*ca)
               dc.w     $4C03,$D033               ; mac.w d3.L x d5.H -> ACC1  (+bd*cs)
               dc.w     $4C02,$5033               ; mac.w d2.L x d5.L -> ACC1  (+bu*ca)
               lea      36(a2),a2
               lea      36(a1),a1
               subq.l   #1,d1
               beq.b    aamac3
aamac2
               move.w   (a2),d2
               move.w   (a1),d3
               dc.w     $4E7A,$081C               ; movec ACC0,d0: bu' of boundary n-1
               dc.w     $4C02,$D022               ; mac.w d2.L x d5.H -> ACC0
               dc.w     $4C03,$5C22               ; msac.w d3.L x d5.L -> ACC0
               dc.w     $4E7A,$781D               ; movec ACC1,d7: bd' of boundary n-1
               dc.w     $4C03,$D033               ; mac.w d3.L x d5.H -> ACC1
               dc.w     $4C02,$5033               ; mac.w d2.L x d5.L -> ACC1
               add.l    a0,d0
               add.l    a0,d7
               asr.l    d6,d0
               asr.l    d6,d7
               move.w   d0,-36(a2)
               move.w   d7,-36(a1)
               lea      36(a2),a2
               lea      36(a1),a1
               subq.l   #1,d1
               bne.b    aamac2
aamac3
               dc.w     $4E7A,$081C               ; movec ACC0,d0: last boundary
               add.l    a0,d0
               asr.l    d6,d0
               move.w   d0,-36(a2)
               dc.w     $4E7A,$781D               ; movec ACC1,d7
               add.l    a0,d7
               asr.l    d6,d7
               move.w   d7,-36(a1)
               subq.l   #2,a4
               addq.l   #2,a5
               cmpa.l   #aamac_e,a3
               bne.w    aamac1
aamac9
               movem.l  (sp)+,d2-d7/a2-a5
               rts

aamac_c        dc.w     28098,-16858,28892,-15457,31117,-10268,32221,-5960
               dc.w     32621,-3099,32740,-1342,32764,-465,32767,-121
aamac_e



ps1            equr     a3
ps2            equr     a4
pd1            equr     a5
;pd2            equr     a6 ; #2

;
;              Filter COS values for fast cosine transform
;
SH             equ      1      ; In order to preserve bits in multiply
MUL_SHIFT      equ      16-SH

COS1_64        equ      $8028>>SH
COS3_64        equ      $8167>>SH
COS5_64        equ      $83F4>>SH
COS7_64        equ      $87F2>>SH
COS9_64        equ      $8D98>>SH
COS11_64       equ      $953B>>SH
COS13_64       equ      $9F5C>>SH
COS15_64       equ      $ACC0>>SH
COS17_64       equ      $BE9A>>SH
COS19_64       equ      $D6E0>>SH
COS21_64       equ      $F8FA>>SH
COS23_64       equ      $12B60>>SH
COS25_64       equ      $17BF2>>SH
COS27_64       equ      $20ECB>>SH
COS29_64       equ      $36859>>SH
COS31_64       equ      $A30A4>>SH
COS1_32        equ      $809F>>SH
COS3_32        equ      $85C2>>SH
COS5_32        equ      $9123>>SH
COS7_32        equ      $A596>>SH
COS9_32        equ      $C9C5>>SH
COS11_32       equ      $10F89>>SH
COS13_32       equ      $1B8F2>>SH
COS15_32       equ      $519E5>>SH
COS1_16        equ      $8282>>SH
COS3_16        equ      $99F2>>SH
COS5_16        equ      $E665>>SH
COS7_16        equ      $2901B>>SH
COS1_8         equ      $8A8C>>SH
COS3_8         equ      $14E7B>>SH
COS1_4         equ      $B505>>SH

MUL32          MACRO
               muls.l   \1,\2
               asr.l    d6,\2
               ENDM

FFF_MUL        MACRO
               move.l   (ps1)+,d0
               move.l   d0,d1
               move.l   -(ps2),d2
               add.l    d2,d1
               move.l   d1,(pd1)+
               sub.l    d2,d0
               MUL32    #\1,d0
               move.l   d0,\2*4-4(pd1)
               ENDM

;
;              FF4_MUL s1,s2,s3,s4
;              s1..s4 must be registers
;              d0, s1, s2 modified
;
;              s1 + s4 -> (pd1)+
;              s2 + s3 -> (pd1)+
;              (s1 - s4) * COS1_8 -> (pd1)+
;              (s2 - s3) * COS3_8 -> (pd1)+
;
FF4_MUL        MACRO
               move.l   \1,d0
               add.l    \4,d0
               move.l   d0,(pd1)+
               move.l   \2,d0
               add.l    \3,d0
               move.l   d0,(pd1)+
               sub.l    \4,\1
               MUL32    #COS1_8,\1
               move.l   \1,(pd1)+
               sub.l    \3,\2
               MUL32    #COS3_8,\2
               move.l   \2,(pd1)+
               ENDM

;
;              FF2_MUL s1,s2,COSx
;              s1..s2, COSx must be registers
;              d0, s1 modified
;
;              s1 + s2 -> (pd1)+
;              (s1 - s2) * COSx -> (pd1)+
;
FF2_MUL        MACRO
               move.l   \1,d0
               add.l    \2,d0
               move.l   d0,(pd1)+
               sub.l    \2,\1
               MUL32    \3,\1
               move.l   \1,(pd1)+
               ENDM

; -DAPOLLORADIO (player build): freq_div is always 1, so this is left out

;
; GET_P <index> <dest ea>
; copy p[ index ] into a destination <ea>
; p is ps1
;
GET_P          MACRO
               move.l   \1*4(ps1),\2
               ENDM
;
; ADD_P <index> <dest ea>
; add p[ index ] to a destination <ea>
; p is ps1
;
ADD_P          MACRO
               add.l    \1*4(ps1),\2
               ENDM

;
; SET_S0 <index> <src ea>
; copy a source <ea> into s0[ index ]
; s0 is a1
;
SET_S0         MACRO
               move.w   \2,\1*2*16(a1)
               ENDM
;
; SET_S1 <index> <src ea>
; copy a source <ea> into s1[ index ]
; s1 is a2
;
SET_S1         MACRO
               move.w   \2,\1*2*16(a2)
               ENDM

;
; SET_S0_P <index> <src reg>
; copy <reg>  into s0[ index ]
; copy -<reg> into s0[ 32-index ]
; s0 is a1
; <reg> is modified
;
SET_S0_P       MACRO
               move.w   \2,\1*2*16(a1)
               neg.l    \2
               move.w   \2,-\1*2*16+1024(a1)
               ENDM
;
; SET_S1_P <index> <src reg>
; copy -<reg> into s1[ index ]
; copy -<reg> into s1[ 32-index ]
; s1 is a2
; <reg> is modified
;
SET_S1_P       MACRO
               neg.l    \2
               move.w   \2,\1*2*16(a2)
               move.w   \2,-\1*2*16+1024(a2)
               ENDM

;              Apply the FAST synthesis filter to a sub band
;              Generate full frequency sample
;
;              a0: bandPtr (=fraction)
;              a1: out_filter_buffer 0
;              a2: out_filter_buffer 1
;              d0.w: freq_div ; #2
;
; registers allocation: d6=MUL_SHIFT
;
_MPEGSUBB_filter_band
; ---- 68080 filter_band fast path, freq_div = 1 only (ApolloRadio, 2026-11) -----
; The exact integer DAG of the original routine, scheduled and register-allocated
; by a generator. Nothing is written to the stack except the
; movem: f(i)+-f(31-i) is rebuilt at each use in an A register (movea.w + adda.w /
; suba.w, exact 32-bit), A3-A6 are add/sub sources, and E0-E23 are spill slots via
; move.l Dn<->En only (no En as a banked source). Caller's task has SR
; bit 11 set (player.c), so E registers survive task switches.
; Multiplies: MPEGA's MUL32 (muls.l #K + asr #15) kept only the low 32 bits of x*K and
; overflowed on loud signals (a -3 dBFS sweep at 10-12 kHz decoded wrong; one subband
; at full scale gave 60000 LSB errors). Here x is shifted left by q (add.l / lsl.l)
; and muls.l M(pc),Dh:Dl, M = K << (17-q), leaves floor(x*K/2^15) in Dh from the full
; 64-bit product: MPEGA's exact value where it didn't overflow, right where it did.
; Same instruction count.
               movem.l  d2-d7/a3-a6,-(sp)
               movea.w  60(a0),a3
               adda.w   2(a0),a3
               movea.w  34(a0),a4
               adda.w   28(a0),a4
               movea.w  36(a0),a5
               adda.w   26(a0),a5
               adda.l   a4,a3
               movea.w  58(a0),a6
               adda.w   4(a0),a6
               movea.w  62(a0),a4
               adda.w   (a0),a4
               move.l   a3,d0
               movea.w  34(a0),a3
               adda.w   28(a0),a3
               adda.l   a5,a6
               movea.w  32(a0),a5
               adda.w   30(a0),a5
               move.l   a6,d1
               movea.w  60(a0),a6
               adda.w   2(a0),a6
               adda.l   a5,a4
               suba.l   a3,a6
               move.l   a6,d2
               add.l    d2,d2
               muls.l   M1122041856(pc),d3:d2
               clr.w    512(a1)
               movea.w  62(a0),a5
               adda.w   (a0),a5
               movea.w  56(a0),a3
               adda.w   6(a0),a3
               movea.w  32(a0),a6
               adda.w   30(a0),a6
               move.l   a4,d4
               movea.w  38(a0),a4
               adda.w   24(a0),a4
               suba.l   a6,a5
               adda.l   a4,a3
               movea.w  44(a0),a6
               adda.w   18(a0),a6
               move.l   a5,d5
               add.l    d5,d5
               muls.l   M1078919168(pc),d7:d5
               movea.w  50(a0),a4
               adda.w   12(a0),a4
               suba.l   a6,a4
               move.l   a4,d6
               lsl.l    #2,d6
               muls.l   M1849458688(pc),d2:d6
               move.l   d3,d5
               sub.l    d2,d5
               movea.w  46(a0),a5
               adda.w   16(a0),a5
               movea.w  48(a0),a6
               adda.w   14(a0),a6
               add.l    d5,d5
               muls.l   M1291386880(pc),d6:d5
               add.l    d2,d3
               movea.w  58(a0),a4
               adda.w   4(a0),a4
               adda.l   a5,a6
               movea.w  36(a0),a5
               adda.w   26(a0),a5
               move.l   d4,d5
               sub.l    a6,d5
               suba.l   a5,a4
               movea.w  56(a0),a5
               adda.w   6(a0),a5
               add.l    d5,d5
               muls.l   M1094778880(pc),d2:d5
               move.l   a4,d5
               add.l    d5,d5
               move.l   d6,a4
               muls.l   M1217462272(pc),d6:d5
               move.l   a4,d5
               movea.w  38(a0),a4
               adda.w   24(a0),a4
               add.l    a6,d4
               suba.l   a4,a5
               move.l   d5,a6
               move.l   a5,d5
               add.l    d5,d5
               move.l   d3,a4
               muls.l   M1389035520(pc),d3:d5
               movea.w  50(a0),a5
               adda.w   12(a0),a5
               move.l   a6,d5
               movea.w  44(a0),a6
               adda.w   18(a0),a6
               adda.l   a6,a5
               move.l   d5,a6
               move.l   d0,d5
               sub.l    a5,d5
               add.l    d5,d5
               move.l   d6,e0
               muls.l   M1291386880(pc),d6:d5
               move.l   a6,d5
               movea.w  54(a0),a6
               adda.w   8(a0),a6
               add.l    a5,d0
               movea.w  40(a0),a5
               adda.w   22(a0),a5
               adda.l   a5,a6
               move.l   d5,a5
               move.l   a3,d5
               sub.l    a6,d5
               lsl.l    #3,d5
               move.l   d7,e1
               muls.l   M1375944704(pc),d7:d5
               adda.l   a6,a3
               move.l   d4,d5
               sub.l    a3,d5
               movea.w  42(a0),a6
               adda.w   20(a0),a6
               add.l    d5,d5
               move.l   d3,e2
               muls.l   M1162215424(pc),d3:d5
               move.l   a5,d5
               movea.w  52(a0),a5
               adda.w   10(a0),a5
               move.l   d5,e3
               move.l   d2,d5
               sub.l    d7,d5
               adda.l   a6,a5
               add.l    a3,d4
               add.l    d5,d5
               move.l   d3,a6
               muls.l   M1162215424(pc),d3:d5
               move.l   d1,d5
               sub.l    a5,d5
               add.l    d7,d2
               add.l    d5,d5
               muls.l   M1932656640(pc),d7:d5
               add.l    a5,d1
               movea.w  40(a0),a3
               adda.w   22(a0),a3
               move.l   d0,d5
               sub.l    d1,d5
               lsl.l    #2,d5
               move.l   d3,a5
               muls.l   M1402896384(pc),d3:d5
               add.l    d1,d0
               move.l   d6,d5
               sub.l    d7,d5
               lsl.l    #2,d5
               muls.l   M1402896384(pc),d1:d5
               add.l    d7,d6
               move.l   d2,d5
               sub.l    d6,d5
               move.l   a4,d7
               movea.w  54(a0),a4
               adda.w   8(a0),a4
               add.l    d5,d5
               move.l   d7,e4
               muls.l   M1518469120(pc),d7:d5
               suba.l   a3,a4
               add.l    d6,d2
               move.l   a4,d5
               add.l    d5,d5
               muls.l   M1692532736(pc),d6:d5
               move.l   d4,d5
               sub.l    d0,d5
               add.l    d5,d5
               move.l   d3,a3
               muls.l   M1518469120(pc),d3:d5
               add.l    d0,d4
               neg.l    d4
               move.w   d4,512(a2)
               move.w   d3,(a1)
               neg.l    d3
               move.l   a5,d5
               sub.l    d1,d5
               move.w   d3,(a2)
               add.l    d5,d5
               muls.l   M1518469120(pc),d0:d5
               adda.l   d1,a5
               adda.l   d0,a5
               add.l    a5,d2
               neg.l    d2
               adda.l   d7,a5
               movea.w  48(a0),a4
               adda.w   14(a0),a4
               move.l   a5,d4
               neg.l    d4
               add.l    d0,d7
               movea.w  46(a0),a5
               adda.w   16(a0),a5
               move.l   e2,d3
               sub.l    d6,d3
               move.w   d0,384(a1)
               neg.l    d0
               suba.l   a5,a4
               lsl.l    #3,d3
               muls.l   M1375944704(pc),d5:d3
               move.w   d0,640(a1)
               move.l   a4,d1
               lsl.l    #4,d1
               muls.l   M1369325568(pc),d3:d1
               move.l   e2,d0
               add.l    d0,d6
               move.w   d4,128(a2)
               move.w   d4,896(a2)
               move.w   d2,384(a2)
               move.w   d2,640(a2)
               move.l   e1,d1
               sub.l    d3,d1
               move.w   d7,128(a1)
               neg.l    d7
               add.l    d1,d1
               muls.l   M1094778880(pc),d0:d1
               move.l   e1,d4
               add.l    d4,d3
               move.w   d7,896(a1)
               move.l   a6,d2
               sub.l    a3,d2
               add.l    d2,d2
               muls.l   M1518469120(pc),d1:d2
               adda.l   a3,a6
               movea.w  42(a0),a5
               adda.w   20(a0),a5
               movea.w  52(a0),a4
               adda.w   10(a0),a4
               move.l   d3,d4
               sub.l    d6,d4
               move.w   d1,256(a1)
               adda.l   d1,a6
               suba.l   a5,a4
               move.l   a6,d7
               neg.l    d7
               add.l    d4,d4
               muls.l   M1162215424(pc),d2:d4
               move.l   d0,d4
               sub.l    d5,d4
               move.l   d2,a3
               move.l   a4,d2
               lsl.l    #2,d2
               move.l   d0,a5
               muls.l   M1138884608(pc),d0:d2
               neg.l    d1
               add.l    d6,d3
               move.w   d1,768(a1)
               add.l    d4,d4
               muls.l   M1162215424(pc),d2:d4
               move.w   d7,256(a2)
               adda.l   d5,a5
               move.w   d7,768(a2)
               move.l   e0,d6
               sub.l    d0,d6
               add.l    d6,d6
               muls.l   M1932656640(pc),d1:d6
               move.l   e0,d4
               add.l    d4,d0
               move.l   e4,d5
               sub.l    d0,d5
               lsl.l    #2,d5
               muls.l   M1402896384(pc),d7:d5
               move.l   e4,d6
               add.l    d6,d0
               move.l   e3,d4
               sub.l    d1,d4
               move.l   e3,d5
               add.l    d5,d1
               lsl.l    #2,d4
               muls.l   M1402896384(pc),d6:d4
               move.l   a3,d5
               sub.l    d7,d5
               add.l    d5,d5
               muls.l   M1518469120(pc),d4:d5
               adda.l   d7,a3
               move.l   d3,d5
               sub.l    d0,d5
               adda.l   d4,a3
               move.l   d2,d7
               sub.l    d6,d7
               add.l    d5,d5
               move.l   d1,a6
               muls.l   M1518469120(pc),d1:d5
               add.l    d0,d3
               add.l    d7,d7
               muls.l   M1518469120(pc),d5:d7
               add.l    d6,d2
               move.l   a5,d0
               sub.l    a6,d0
               move.w   d5,448(a1)
               move.l   d4,d7
               add.l    d5,d7
               move.w   d7,320(a1)
               add.l    d0,d0
               muls.l   M1518469120(pc),d6:d0
               neg.l    d7
               adda.l   a6,a5
               move.w   d7,704(a1)
               add.l    d5,d6
               add.l    d6,d4
               adda.l   d2,a5
               adda.l   d5,a5
               add.l    d6,d2
               add.l    d1,d6
               add.l    d2,d1
               neg.l    d1
               neg.l    d5
               move.w   d5,576(a1)
               add.l    a5,d3
               neg.l    d3
               add.l    a3,d2
               movea.w  2(a0),a4
               suba.w   60(a0),a4
               adda.l   a3,a5
               move.l   a5,d0
               neg.l    d0
               movea.w  (a0),a6
               suba.w   62(a0),a6
               move.l   a4,d7
               add.l    d7,d7
               muls.l   M1085472768(pc),d5:d7
               neg.l    d2
               movea.w  4(a0),a3
               suba.w   58(a0),a3
               move.w   d4,192(a1)
               move.l   a6,d7
               add.l    d7,d7
               move.l   d5,a5
               muls.l   M1075052544(pc),d5:d7
               neg.l    d4
               movea.w  14(a0),a4
               suba.w   48(a0),a4
               move.w   d4,832(a1)
               move.l   a3,d7
               add.l    d7,d7
               muls.l   M1106903040(pc),d4:d7
               move.w   d2,832(a2)
               movea.w  10(a0),a6
               suba.w   52(a0),a6
               move.w   d2,192(a2)
               move.l   a4,d7
               add.l    d7,d7
               muls.l   M1449132032(pc),d2:d7
               move.w   d1,64(a2)
               movea.w  8(a0),a3
               suba.w   54(a0),a3
               move.w   d1,960(a2)
               move.l   a6,d7
               add.l    d7,d7
               muls.l   M1251803136(pc),d1:d7
               move.w   d3,448(a2)
               movea.w  30(a0),a4
               suba.w   32(a0),a4
               move.w   d3,576(a2)
               move.l   a3,d7
               add.l    d7,d7
               muls.l   M1187774464(pc),d3:d7
               move.w   d0,320(a2)
               movea.w  26(a0),a6
               suba.w   36(a0),a6
               move.w   d0,704(a2)
               move.l   a4,d7
               lsl.l    #5,d7
               muls.l   M1367678976(pc),d0:d7
               move.w   d6,64(a1)
               neg.l    d6
               movea.w  12(a0),a3
               suba.w   50(a0),a3
               move.l   a6,d7
               lsl.l    #3,d7
               move.l   d1,a4
               muls.l   M1104756736(pc),d1:d7
               move.w   d6,960(a1)
               move.l   a3,d7
               add.l    d7,d7
               muls.l   M1336803328(pc),d6:d7
               movea.w  20(a0),a6
               suba.w   42(a0),a6
               move.l   d5,d7
               sub.l    d0,d7
               movea.w  28(a0),a3
               suba.w   34(a0),a3
               move.l   d6,e5
               move.l   a6,d6
               add.l    d6,d6
               move.l   d4,a6
               muls.l   M2088566784(pc),d4:d6
               add.l    d7,d7
               muls.l   M1078919168(pc),d6:d7
               move.l   a5,d7
               movea.w  22(a0),a5
               suba.w   40(a0),a5
               move.l   d6,e6
               move.l   a3,d6
               lsl.l    #3,d6
               move.l   d7,a3
               muls.l   M1829437440(pc),d7:d6
               add.l    d0,d5
               move.l   a3,d6
               movea.w  16(a0),a3
               suba.w   46(a0),a3
               move.l   a5,d0
               lsl.l    #2,d0
               move.l   d6,a5
               muls.l   M1255669760(pc),d6:d0
               move.l   a3,d0
               add.l    d0,d0
               move.l   d7,a3
               muls.l   M1598881792(pc),d7:d0
               move.l   a5,d0
               movea.w  6(a0),a5
               suba.w   56(a0),a5
               move.l   d0,e7
               move.l   d2,d0
               sub.l    d7,d0
               move.l   d5,e8
               move.l   a5,d5
               add.l    d5,d5
               move.l   d4,a5
               muls.l   M1140391936(pc),d4:d5
               add.l    d7,d2
               lsl.l    #4,d0
               muls.l   M1369325568(pc),d5:d0
               move.l   d3,d7
               sub.l    d6,d7
               add.l    d7,d7
               muls.l   M1692532736(pc),d0:d7
               move.l   a6,d7
               sub.l    d1,d7
               add.l    d6,d3
               move.l   a3,d6
               movea.w  24(a0),a3
               suba.w   38(a0),a3
               add.l    d7,d7
               move.l   d5,e9
               muls.l   M1217462272(pc),d5:d7
               adda.l   d1,a6
               move.l   a4,d7
               sub.l    a5,d7
               move.l   a3,d1
               lsl.l    #2,d1
               move.l   d0,a3
               muls.l   M1593606144(pc),d0:d1
               adda.l   a5,a4
               lsl.l    #2,d7
               muls.l   M1138884608(pc),d1:d7
               move.l   d4,d7
               sub.l    d0,d7
               add.l    d0,d4
               add.l    d7,d7
               muls.l   M1389035520(pc),d0:d7
               move.l   a6,d7
               sub.l    a4,d7
               add.l    d7,d7
               move.l   d0,a5
               muls.l   M1932656640(pc),d0:d7
               move.l   d4,d7
               sub.l    d3,d7
               adda.l   a4,a6
               movea.w  18(a0),a4
               suba.w   44(a0),a4
               lsl.l    #3,d7
               move.l   d0,e10
               muls.l   M1375944704(pc),d0:d7
               move.l   e8,d7
               sub.l    d2,d7
               add.l    d3,d4
               move.l   a4,d3
               add.l    d3,d3
               move.l   d0,a4
               muls.l   M1802502144(pc),d0:d3
               add.l    d7,d7
               muls.l   M1094778880(pc),d3:d7
               move.l   e8,d7
               add.l    d7,d2
               move.l   d5,d7
               sub.l    d1,d7
               move.l   d3,e11
               move.l   e5,d3
               sub.l    d0,d3
               add.l    d7,d7
               move.l   d2,e12
               muls.l   M1932656640(pc),d2:d7
               add.l    d1,d5
               lsl.l    #2,d3
               muls.l   M1849458688(pc),d7:d3
               move.l   e5,d1
               add.l    d1,d0
               move.l   e7,d3
               sub.l    d6,d3
               move.l   e7,d1
               add.l    d1,d6
               add.l    d3,d3
               muls.l   M1122041856(pc),d1:d3
               move.l   d6,d3
               sub.l    d0,d3
               add.l    d3,d3
               move.l   d5,e13
               muls.l   M1291386880(pc),d5:d3
               add.l    d0,d6
               move.l   d1,d3
               sub.l    d7,d3
               add.l    d3,d3
               muls.l   M1291386880(pc),d0:d3
               add.l    d7,d1
               move.l   a5,d3
               sub.l    a3,d3
               lsl.l    #3,d3
               muls.l   M1375944704(pc),d7:d3
               move.l   e9,d3
               move.l   d5,e14
               move.l   e6,d5
               sub.l    d3,d5
               adda.l   a3,a5
               add.l    d5,d5
               move.l   d1,a3
               muls.l   M1094778880(pc),d1:d5
               move.l   e6,d5
               add.l    d5,d3
               move.l   d6,d5
               sub.l    a6,d5
               lsl.l    #2,d5
               move.l   d3,e15
               muls.l   M1402896384(pc),d3:d5
               add.l    a6,d6
               move.l   e12,d5
               sub.l    d4,d5
               add.l    d5,d5
               move.l   d3,a6
               muls.l   M1162215424(pc),d3:d5
               move.l   d1,d5
               sub.l    d7,d5
               move.l   d3,e16
               move.l   e12,d3
               add.l    d3,d4
               add.l    d5,d5
               muls.l   M1162215424(pc),d3:d5
               add.l    d7,d1
               move.l   d0,d5
               sub.l    d2,d5
               add.l    d2,d0
               lsl.l    #2,d5
               muls.l   M1402896384(pc),d7:d5
               move.l   d4,d2
               sub.l    d6,d2
               move.l   d3,d5
               sub.l    d7,d5
               add.l    d2,d2
               move.l   d1,e17
               muls.l   M1518469120(pc),d1:d2
               move.l   e15,d2
               sub.l    a5,d2
               add.l    d6,d4
               add.l    d5,d5
               muls.l   M1518469120(pc),d6:d5
               add.l    d7,d3
               add.l    d2,d2
               muls.l   M1162215424(pc),d5:d2
               move.l   e15,d7
               adda.l   d7,a5
               move.l   e13,d2
               move.l   a3,d7
               sub.l    d2,d7
               lsl.l    #2,d7
               move.l   d1,e18
               muls.l   M1402896384(pc),d1:d7
               adda.l   d2,a3
               move.w   d6,480(a1)
               move.l   e16,d7
               sub.l    a6,d7
               add.l    d7,d7
               muls.l   M1518469120(pc),d2:d7
               move.l   e16,d7
               adda.l   d7,a6
               move.l   d5,d7
               sub.l    d1,d7
               adda.l   d2,a6
               add.l    d7,d7
               move.l   d2,e19
               muls.l   M1518469120(pc),d2:d7
               add.l    d1,d5
               move.l   e17,d7
               sub.l    d0,d7
               add.l    d2,d5
               add.l    d7,d7
               muls.l   M1518469120(pc),d1:d7
               adda.l   d5,a6
               move.l   e17,d7
               add.l    d7,d0
               move.l   e11,d7
               sub.l    a4,d7
               add.l    d6,d1
               add.l    d7,d7
               move.l   d2,e20
               muls.l   M1162215424(pc),d2:d7
               add.l    d3,d0
               move.l   e11,d7
               adda.l   d7,a4
               move.l   e10,d7
               move.l   d5,e21
               move.l   e14,d5
               sub.l    d7,d5
               add.l    d6,d0
               lsl.l    #2,d5
               move.l   d6,e22
               muls.l   M1402896384(pc),d6:d5
               add.l    d1,d3
               move.l   e14,d5
               add.l    d5,d7
               move.l   a5,d5
               sub.l    a3,d5
               adda.l   a3,a5
               add.l    d5,d5
               move.l   d1,a3
               muls.l   M1518469120(pc),d1:d5
               add.l    a5,d4
               move.l   a4,d5
               sub.l    d7,d5
               add.l    d0,d4
               neg.l    d4
               add.l    d5,d5
               move.l   d1,e23
               muls.l   M1518469120(pc),d1:d5
               move.l   d2,d5
               sub.l    d6,d5
               move.w   d4,480(a2)
               adda.l   d7,a4
               move.w   d4,544(a2)
               add.l    d5,d5
               muls.l   M1518469120(pc),d7:d5
               add.l    d6,d2
               add.l    d7,d2
               adda.l   d2,a4
               adda.l   d0,a4
               add.l    d1,d2
               add.l    d3,d2
               add.l    a6,d0
               neg.l    d0
               adda.l   d3,a6
               move.l   a6,d4
               neg.l    d4
               adda.l   a4,a5
               move.l   a5,d5
               neg.l    d5
               move.l   e21,d6
               adda.l   d6,a4
               add.l    d2,d6
               move.l   d3,a6
               move.l   a4,d3
               neg.l    d3
               neg.l    d6
               move.l   d3,a5
               move.l   e23,d3
               add.l    d3,d2
               add.l    d7,d1
               neg.l    d2
               move.w   d4,800(a2)
               move.w   d4,224(a2)
               move.w   d5,608(a2)
               move.w   d5,416(a2)
               move.w   d0,288(a2)
               move.w   d0,736(a2)
               move.w   d2,928(a2)
               move.w   d2,96(a2)
               move.w   d6,160(a2)
               move.w   d6,864(a2)
               move.w   a5,352(a2)
               move.l   a3,d4
               add.l    d3,d4
               move.w   a5,672(a2)
               move.l   e20,d5
               adda.l   d5,a3
               move.l   e22,d0
               add.l    d0,d5
               move.l   e18,d2
               add.l    d2,d3
               add.l    a6,d3
               add.l    d4,d2
               add.l    d1,d4
               add.l    a3,d1
               neg.l    d3
               move.l   e19,d6
               adda.l   d6,a3
               add.l    d5,d6
               add.l    d7,d5
               add.l    d0,d7
               neg.l    d0
               move.w   d0,544(a1)
               move.w   a3,224(a1)
               move.l   a3,d0
               neg.l    d0
               move.w   d0,800(a1)
               move.w   d4,96(a1)
               neg.l    d4
               move.w   d4,928(a1)
               move.w   d7,416(a1)
               neg.l    d7
               move.w   d7,608(a1)
               move.w   d2,32(a1)
               neg.l    d2
               move.w   d2,992(a1)
               move.w   d1,160(a1)
               neg.l    d1
               move.w   d1,864(a1)
               move.w   d3,32(a2)
               move.w   d3,992(a2)
               move.w   d5,352(a1)
               neg.l    d5
               move.w   d5,672(a1)
               move.w   d6,288(a1)
               neg.l    d6
               move.w   d6,736(a1)
               movem.l  (sp)+,d2-d7/a3-a6
               rts
               cnop     0,4
M1075052544     dc.l     1075052544
M1078919168     dc.l     1078919168
M1085472768     dc.l     1085472768
M1094778880     dc.l     1094778880
M1104756736     dc.l     1104756736
M1106903040     dc.l     1106903040
M1122041856     dc.l     1122041856
M1138884608     dc.l     1138884608
M1140391936     dc.l     1140391936
M1162215424     dc.l     1162215424
M1187774464     dc.l     1187774464
M1217462272     dc.l     1217462272
M1251803136     dc.l     1251803136
M1255669760     dc.l     1255669760
M1291386880     dc.l     1291386880
M1336803328     dc.l     1336803328
M1367678976     dc.l     1367678976
M1369325568     dc.l     1369325568
M1375944704     dc.l     1375944704
M1389035520     dc.l     1389035520
M1402896384     dc.l     1402896384
M1449132032     dc.l     1449132032
M1518469120     dc.l     1518469120
M1593606144     dc.l     1593606144
M1598881792     dc.l     1598881792
M1692532736     dc.l     1692532736
M1802502144     dc.l     1802502144
M1829437440     dc.l     1829437440
M1849458688     dc.l     1849458688
M1932656640     dc.l     1932656640
M2088566784     dc.l     2088566784


               ; #2 End

;               section  ASMVARS,bss
;               CNOP     0,4

;filter_p       ds.l     16
;filter_pp      ds.l     16

               section  .text,code         ; merged with the C code: one hunk (see Makefile)


WINDOW_CLIP    equ      1

;
;              Window a sub band filtered sample
;
;              a0: out_filter_buffer
;              a1: out_sample_buffer
;              a2: dewindow (##4)
;              d0: buffer offset
;              d1.w: w_begin  (#2)
;              d2.w: w_width  (#2)
;              d3.w: freq_div (#2)
;              d4.l: dew_shift (##4)
;              -> a1 = out_sample_buffer + out_sample_length
_MPEGSUBB_window_band

               movem.l  d2-d7/a2-a6,-(sp)
; ---- 68080 AMMX fast path (floatTest session, 2026-11-02) -------------------
; Used when w_width = 16 and freq_div = 1 (quality HIGH, full rate): 32 outputs,
; 16 terms each. Bit-exact with the integer code below for ANY input:
;  each product p = s*w (16x16 signed) is split as p = 65536*hi + lo with
;  hi = pmulh (signed, floor) and lo = pmull (unsigned 16 bits). Per lane, hi is
;  summed mod 2^16 and lo exactly mod 2^16 with the carries counted (pcmphiw)
;  and added to hi. The lanes are then joined into 32-bit h:l longs and summed
;  in integer, giving the same 32-bit sum (mod 2^32) as muls.w/add.l.
;  Sample ring rotation: start = 4a + r. a3 = row + r, quads at 0/8/16(a3) are
;  clean, the 4th quad wraps: bsel of 24(a3) and -8(a3) with a mask for r.
;  The coefficient quad for sample group g is w[4*((g-a)&3)].
; Sets SR bit 11 (Apollo bit) so the OS saves 64-bit registers on task switch.
;              ori.w    #$800,sr   ; removed: nobit11 test variant
               lea      (a2,d1.w*2),a2       ; &dewindow[ w_begin ]
               add.w    d0,d1
               and.w    #15,d1               ; start
               moveq.l  #INT_FACTOR-15,d7
               add.l    d4,d7                ; shift
               moveq.l  #3,d2
               and.w    d1,d2                ; r
               lsr.w    #2,d1                ; a
               lea      (a0,d2.w*2),a3       ; samples + r
               moveq.l  #0,d3
               sub.w    d1,d3
               and.w    #3,d3
               lea      (a2,d3.w*8),a0       ; coef for g=0
               moveq.l  #1,d3
               sub.w    d1,d3
               and.w    #3,d3
               lea      (a2,d3.w*8),a4       ; g=1
               moveq.l  #2,d3
               sub.w    d1,d3
               and.w    #3,d3
               lea      (a2,d3.w*8),a5       ; g=2
               moveq.l  #3,d3
               sub.w    d1,d3
               and.w    #3,d3
               lea      (a2,d3.w*8),a6       ; g=3 (wrap quad)
               lea      winf_masks,a2
               load     (a2,d2.w*8),e23      ; lanes taken from -8(a3)
               move.l   #32767,d5
               move.l   #-32768,d4
               load     (a0),e8
               load     (a4),e9
               load     (a5),e10
               load     24(a3),e11
               bsel     -8(a3),e23,e11
               pmulh    (a3),e8,e12
               pmull    (a3),e8,e16
               pmulh    8(a3),e9,e13
               pmull    8(a3),e9,e17
               pmulh    16(a3),e10,e14
               pmull    16(a3),e10,e18
               pmulh    (a6),e11,e15
               pmull    (a6),e11,e19
               paddw    e12,e13,e12
               lea      32(a0),a0
               paddw    e16,e17,e20
               lea      32(a4),a4
               pcmphiw  e20,e16,e21
               lea      32(a5),a5
               paddw    e14,e15,e14
               lea      32(a6),a6
               paddw    e18,e19,e22
               lea      32(a3),a3
               pcmphiw  e22,e18,e16
               paddw    e12,e14,e0
               paddw    e20,e22,e4
               pcmphiw  e4,e20,e17
               psubw    e21,e0,e0
               psubw    e16,e0,e0
               psubw    e17,e0,e0
               vperm    #$01890189,e0,e4,d0
               vperm    #$23AB23AB,e0,e4,d1
               vperm    #$45CD45CD,e0,e4,d2
               vperm    #$67EF67EF,e0,e4,d3
               moveq.l  #30,d6
winf_loop
               load     (a0),e8
               add.l    d1,d0
               load     (a4),e9
               add.l    d3,d2
               load     (a5),e10
               add.l    d2,d0
               load     24(a3),e11
               asr.l    d7,d0
               bsel     -8(a3),e23,e11
               cmp.l    d5,d0
               pmulh    (a3),e8,e12
               ble.b    .c1L0
               move.l   d5,d0
.c1L0
               pmull    (a3),e8,e16
               cmp.l    d4,d0
               pmulh    8(a3),e9,e13
               bge.b    .c2L0
               move.l   d4,d0
.c2L0
               pmull    8(a3),e9,e17
               move.w   d0,(a1)+
               pmulh    16(a3),e10,e14
               pmull    16(a3),e10,e18
               pmulh    (a6),e11,e15
               pmull    (a6),e11,e19
               paddw    e12,e13,e12
               lea      32(a0),a0
               paddw    e16,e17,e20
               lea      32(a4),a4
               pcmphiw  e20,e16,e21
               lea      32(a5),a5
               paddw    e14,e15,e14
               lea      32(a6),a6
               paddw    e18,e19,e22
               lea      32(a3),a3
               pcmphiw  e22,e18,e16
               paddw    e12,e14,e0
               paddw    e20,e22,e4
               pcmphiw  e4,e20,e17
               psubw    e21,e0,e0
               psubw    e16,e0,e0
               psubw    e17,e0,e0
               vperm    #$01890189,e0,e4,d0
               vperm    #$23AB23AB,e0,e4,d1
               vperm    #$45CD45CD,e0,e4,d2
               vperm    #$67EF67EF,e0,e4,d3
               dbra     d6,winf_loop
               add.l    d1,d0
               add.l    d3,d2
               add.l    d2,d0
               asr.l    d7,d0
               cmp.l    d5,d0
               ble.b    .c1E
               move.l   d5,d0
.c1E
               cmp.l    d4,d0
               bge.b    .c2E
               move.l   d4,d0
.c2E
               move.w   d0,(a1)+
               movem.l  (sp)+,d2-d7/a2-a6
               rts


               CNOP     0,8
winf_masks     dc.w     0,0,0,0
               dc.w     0,0,0,-1
               dc.w     0,0,-1,-1
               dc.w     0,-1,-1,-1

; ---- generated by a script (MAC word mode) ----
; V4 MAC word-mode window (core 12894d+, see mpegsub.c MPEGSUB_mac). a0 = samples (32 rows
; of 16 words), a1 = out (32 words), a2 = coefficient rows (MPEGSUB.macw_dew, 64 bytes per
; row, already offset for the start), d1 = shift after the read (scaled_shift - 1).
@MPEGSUBB_window_mac
_MPEGSUBB_window_mac
               movem.l  d2-d7/a2-a3,-(sp)
               movea.l  a0,a3
               move.w   d1,d3
               dc.w     $4E7A,$081C      ; movec ACC0,d0
               dc.w     $4E7A,$081D      ; movec ACC1,d0
               move.l   (a3)+,d1
               move.l   (a2)+,d2
               dc.w     $4C09,$A022      ; mac.w d1.H x d2.H -> ACC0
               move.l   (a3)+,d4
               dc.w     $4C01,$2022      ; mac.w d1.L x d2.L -> ACC0
               move.l   (a2)+,d5
               dc.w     $4C0C,$D022      ; mac.w d4.H x d5.H -> ACC0
               move.l   (a3)+,d1
               dc.w     $4C04,$5022      ; mac.w d4.L x d5.L -> ACC0
               move.l   (a2)+,d2
               dc.w     $4C09,$A022      ; mac.w d1.H x d2.H -> ACC0
               move.l   (a3)+,d4
               dc.w     $4C01,$2022      ; mac.w d1.L x d2.L -> ACC0
               move.l   (a2)+,d5
               dc.w     $4C0C,$D022      ; mac.w d4.H x d5.H -> ACC0
               move.l   (a3)+,d1
               dc.w     $4C04,$5022      ; mac.w d4.L x d5.L -> ACC0
               move.l   (a2)+,d2
               dc.w     $4C09,$A022      ; mac.w d1.H x d2.H -> ACC0
               move.l   (a3)+,d4
               dc.w     $4C01,$2022      ; mac.w d1.L x d2.L -> ACC0
               move.l   (a2)+,d5
               dc.w     $4C0C,$D022      ; mac.w d4.H x d5.H -> ACC0
               move.l   (a3)+,d1
               dc.w     $4C04,$5022      ; mac.w d4.L x d5.L -> ACC0
               move.l   (a2)+,d2
               dc.w     $4C09,$A022      ; mac.w d1.H x d2.H -> ACC0
               move.l   (a3)+,d4
               dc.w     $4C01,$2022      ; mac.w d1.L x d2.L -> ACC0
               move.l   (a2)+,d5
               dc.w     $4C0C,$D022      ; mac.w d4.H x d5.H -> ACC0
               move.l   (a3)+,d1
               dc.w     $4C04,$5022      ; mac.w d4.L x d5.L -> ACC0
               lea      32(a2),a2
               move.l   (a2)+,d2
               dc.w     $4C09,$A033      ; mac.w d1.H x d2.H -> ACC1
               move.l   (a3)+,d4
               dc.w     $4C01,$2033      ; mac.w d1.L x d2.L -> ACC1
               move.l   (a2)+,d5
               dc.w     $4C0C,$D033      ; mac.w d4.H x d5.H -> ACC1
               move.l   (a3)+,d1
               dc.w     $4C04,$5033      ; mac.w d4.L x d5.L -> ACC1
               move.l   (a2)+,d2
               dc.w     $4C09,$A033      ; mac.w d1.H x d2.H -> ACC1
               move.l   (a3)+,d4
               dc.w     $4C01,$2033      ; mac.w d1.L x d2.L -> ACC1
               move.l   (a2)+,d5
               dc.w     $4C0C,$D033      ; mac.w d4.H x d5.H -> ACC1
               move.l   (a3)+,d1
               dc.w     $4C04,$5033      ; mac.w d4.L x d5.L -> ACC1
               move.l   (a2)+,d2
               dc.w     $4C09,$A033      ; mac.w d1.H x d2.H -> ACC1
               move.l   (a3)+,d4
               dc.w     $4C01,$2033      ; mac.w d1.L x d2.L -> ACC1
               move.l   (a2)+,d5
               dc.w     $4C0C,$D033      ; mac.w d4.H x d5.H -> ACC1
               move.l   (a3)+,d1
               dc.w     $4C04,$5033      ; mac.w d4.L x d5.L -> ACC1
               move.l   (a2)+,d2
               dc.w     $4C09,$A033      ; mac.w d1.H x d2.H -> ACC1
               move.l   (a3)+,d4
               dc.w     $4C01,$2033      ; mac.w d1.L x d2.L -> ACC1
               move.l   (a2)+,d5
               dc.w     $4C0C,$D033      ; mac.w d4.H x d5.H -> ACC1
               move.l   (a3)+,d1
               dc.w     $4C04,$5033      ; mac.w d4.L x d5.L -> ACC1
               lea      32(a2),a2
               move.l   (a2)+,d2
               dc.w     $4E7A,$081C      ; movec ACC0,d0
               asr.l    d3,d0
               cmp.l    #32767,d0
               ble.b    .h1
               move.l   #32767,d0
.h1
               cmp.l    #-32768,d0
               bge.b    .l1
               move.l   #-32768,d0
.l1
               move.w   d0,(a1)+
               moveq.l  #14,d6
wmac_loop
               dc.w     $4C09,$A022      ; mac.w d1.H x d2.H -> ACC0
               move.l   (a3)+,d4
               dc.w     $4C01,$2022      ; mac.w d1.L x d2.L -> ACC0
               move.l   (a2)+,d5
               dc.w     $4C0C,$D022      ; mac.w d4.H x d5.H -> ACC0
               move.l   (a3)+,d1
               dc.w     $4C04,$5022      ; mac.w d4.L x d5.L -> ACC0
               move.l   (a2)+,d2
               dc.w     $4C09,$A022      ; mac.w d1.H x d2.H -> ACC0
               move.l   (a3)+,d4
               dc.w     $4C01,$2022      ; mac.w d1.L x d2.L -> ACC0
               move.l   (a2)+,d5
               dc.w     $4C0C,$D022      ; mac.w d4.H x d5.H -> ACC0
               move.l   (a3)+,d1
               dc.w     $4C04,$5022      ; mac.w d4.L x d5.L -> ACC0
               move.l   (a2)+,d2
               dc.w     $4C09,$A022      ; mac.w d1.H x d2.H -> ACC0
               move.l   (a3)+,d4
               dc.w     $4C01,$2022      ; mac.w d1.L x d2.L -> ACC0
               move.l   (a2)+,d5
               dc.w     $4C0C,$D022      ; mac.w d4.H x d5.H -> ACC0
               move.l   (a3)+,d1
               dc.w     $4C04,$5022      ; mac.w d4.L x d5.L -> ACC0
               move.l   (a2)+,d2
               dc.w     $4C09,$A022      ; mac.w d1.H x d2.H -> ACC0
               move.l   (a3)+,d4
               dc.w     $4C01,$2022      ; mac.w d1.L x d2.L -> ACC0
               move.l   (a2)+,d5
               dc.w     $4C0C,$D022      ; mac.w d4.H x d5.H -> ACC0
               move.l   (a3)+,d1
               dc.w     $4C04,$5022      ; mac.w d4.L x d5.L -> ACC0
               lea      32(a2),a2
               move.l   (a2)+,d2
               dc.w     $4E7A,$081D      ; movec ACC1,d0
               asr.l    d3,d0
               cmp.l    #32767,d0
               ble.b    .h2
               move.l   #32767,d0
.h2
               cmp.l    #-32768,d0
               bge.b    .l2
               move.l   #-32768,d0
.l2
               move.w   d0,(a1)+
               dc.w     $4C09,$A033      ; mac.w d1.H x d2.H -> ACC1
               move.l   (a3)+,d4
               dc.w     $4C01,$2033      ; mac.w d1.L x d2.L -> ACC1
               move.l   (a2)+,d5
               dc.w     $4C0C,$D033      ; mac.w d4.H x d5.H -> ACC1
               move.l   (a3)+,d1
               dc.w     $4C04,$5033      ; mac.w d4.L x d5.L -> ACC1
               move.l   (a2)+,d2
               dc.w     $4C09,$A033      ; mac.w d1.H x d2.H -> ACC1
               move.l   (a3)+,d4
               dc.w     $4C01,$2033      ; mac.w d1.L x d2.L -> ACC1
               move.l   (a2)+,d5
               dc.w     $4C0C,$D033      ; mac.w d4.H x d5.H -> ACC1
               move.l   (a3)+,d1
               dc.w     $4C04,$5033      ; mac.w d4.L x d5.L -> ACC1
               move.l   (a2)+,d2
               dc.w     $4C09,$A033      ; mac.w d1.H x d2.H -> ACC1
               move.l   (a3)+,d4
               dc.w     $4C01,$2033      ; mac.w d1.L x d2.L -> ACC1
               move.l   (a2)+,d5
               dc.w     $4C0C,$D033      ; mac.w d4.H x d5.H -> ACC1
               move.l   (a3)+,d1
               dc.w     $4C04,$5033      ; mac.w d4.L x d5.L -> ACC1
               move.l   (a2)+,d2
               dc.w     $4C09,$A033      ; mac.w d1.H x d2.H -> ACC1
               move.l   (a3)+,d4
               dc.w     $4C01,$2033      ; mac.w d1.L x d2.L -> ACC1
               move.l   (a2)+,d5
               dc.w     $4C0C,$D033      ; mac.w d4.H x d5.H -> ACC1
               move.l   (a3)+,d1
               dc.w     $4C04,$5033      ; mac.w d4.L x d5.L -> ACC1
               lea      32(a2),a2
               move.l   (a2)+,d2
               dc.w     $4E7A,$081C      ; movec ACC0,d0
               asr.l    d3,d0
               cmp.l    #32767,d0
               ble.b    .h3
               move.l   #32767,d0
.h3
               cmp.l    #-32768,d0
               bge.b    .l3
               move.l   #-32768,d0
.l3
               move.w   d0,(a1)+
               dbra     d6,wmac_loop
               dc.w     $4E7A,$081D      ; movec ACC1,d0
               asr.l    d3,d0
               cmp.l    #32767,d0
               ble.b    .h4
               move.l   #32767,d0
.h4
               cmp.l    #-32768,d0
               bge.b    .l4
               move.l   #-32768,d0
.l4
               move.w   d0,(a1)+
               movem.l  (sp)+,d2-d7/a2-a3
               rts

; ---- generated by a script ----
; V4 MAC dct32 (MPEGSUBB_filter_band, freq_div 1): a0 = band, a1 = o0, a2 = o1.
; V4 MAC cores only (MOVS.W, MAC, E registers), see mpegsub.c MPEGSUB_mac. SR bit 11.
@MPEGSUBB_filter_band_mac
_MPEGSUBB_filter_band_mac
               movem.l  d2-d7/a3-a4,-(sp)
               lea      -32(sp),sp
               movea.l  sp,a4
               lea      fbmac_c(pc),a3
               dc.w     $4E7A,$081C        ; movec ACC0,d0
               dc.w     $4E7A,$081D        ; movec ACC1,d0
               dc.w     $0E68,$0014,$0000   ; movs.w 0(a0),d0
               dc.w     $0E68,$1014,$003E   ; movs.w 62(a0),d1
               dc.w     $0E68,$2014,$001E   ; movs.w 30(a0),d2
               dc.w     $0E68,$3014,$0020   ; movs.w 32(a0),d3
               move.l   d0,d4
               add.l    d1,d0
               sub.l    d1,d4
               move.l   d2,d5
               add.l    d3,d2
               sub.l    d3,d5
               move.l   d0,d1
               add.l    d2,d0
               sub.l    d2,d1
               lsl.l    #8,d4
               lsl.l    #8,d5
               lsl.l    #8,d1
               lsl.l    #8,d0
               move.l   d4,e0
               move.l   d5,e15
               move.l   d1,e16
               move.l   d0,(a4)+
               dc.w     $0E68,$0014,$0002   ; movs.w 2(a0),d0
               dc.w     $0E68,$1014,$003C   ; movs.w 60(a0),d1
               dc.w     $0E68,$2014,$001C   ; movs.w 28(a0),d2
               dc.w     $0E68,$3014,$0022   ; movs.w 34(a0),d3
               move.l   d0,d4
               add.l    d1,d0
               sub.l    d1,d4
               move.l   d2,d5
               add.l    d3,d2
               sub.l    d3,d5
               move.l   d0,d1
               add.l    d2,d0
               sub.l    d2,d1
               lsl.l    #8,d4
               lsl.l    #8,d5
               lsl.l    #8,d1
               lsl.l    #8,d0
               move.l   d4,e1
               move.l   d5,e14
               move.l   d1,e17
               move.l   d0,(a4)+
               dc.w     $0E68,$0014,$0004   ; movs.w 4(a0),d0
               dc.w     $0E68,$1014,$003A   ; movs.w 58(a0),d1
               dc.w     $0E68,$2014,$001A   ; movs.w 26(a0),d2
               dc.w     $0E68,$3014,$0024   ; movs.w 36(a0),d3
               move.l   d0,d4
               add.l    d1,d0
               sub.l    d1,d4
               move.l   d2,d5
               add.l    d3,d2
               sub.l    d3,d5
               move.l   d0,d1
               add.l    d2,d0
               sub.l    d2,d1
               lsl.l    #8,d4
               lsl.l    #8,d5
               lsl.l    #8,d1
               lsl.l    #8,d0
               move.l   d4,e2
               move.l   d5,e13
               move.l   d1,e18
               move.l   d0,(a4)+
               dc.w     $0E68,$0014,$0006   ; movs.w 6(a0),d0
               dc.w     $0E68,$1014,$0038   ; movs.w 56(a0),d1
               dc.w     $0E68,$2014,$0018   ; movs.w 24(a0),d2
               dc.w     $0E68,$3014,$0026   ; movs.w 38(a0),d3
               move.l   d0,d4
               add.l    d1,d0
               sub.l    d1,d4
               move.l   d2,d5
               add.l    d3,d2
               sub.l    d3,d5
               move.l   d0,d1
               add.l    d2,d0
               sub.l    d2,d1
               lsl.l    #8,d4
               lsl.l    #8,d5
               lsl.l    #8,d1
               lsl.l    #8,d0
               move.l   d4,e3
               move.l   d5,e12
               move.l   d1,e19
               move.l   d0,(a4)+
               dc.w     $0E68,$0014,$0008   ; movs.w 8(a0),d0
               dc.w     $0E68,$1014,$0036   ; movs.w 54(a0),d1
               dc.w     $0E68,$2014,$0016   ; movs.w 22(a0),d2
               dc.w     $0E68,$3014,$0028   ; movs.w 40(a0),d3
               move.l   d0,d4
               add.l    d1,d0
               sub.l    d1,d4
               move.l   d2,d5
               add.l    d3,d2
               sub.l    d3,d5
               move.l   d0,d1
               add.l    d2,d0
               sub.l    d2,d1
               lsl.l    #8,d4
               lsl.l    #8,d5
               lsl.l    #8,d1
               lsl.l    #8,d0
               move.l   d4,e4
               move.l   d5,e11
               move.l   d1,e20
               move.l   d0,(a4)+
               dc.w     $0E68,$0014,$000A   ; movs.w 10(a0),d0
               dc.w     $0E68,$1014,$0034   ; movs.w 52(a0),d1
               dc.w     $0E68,$2014,$0014   ; movs.w 20(a0),d2
               dc.w     $0E68,$3014,$002A   ; movs.w 42(a0),d3
               move.l   d0,d4
               add.l    d1,d0
               sub.l    d1,d4
               move.l   d2,d5
               add.l    d3,d2
               sub.l    d3,d5
               move.l   d0,d1
               add.l    d2,d0
               sub.l    d2,d1
               lsl.l    #8,d4
               lsl.l    #8,d5
               lsl.l    #8,d1
               lsl.l    #8,d0
               move.l   d4,e5
               move.l   d5,e10
               move.l   d1,e21
               move.l   d0,(a4)+
               dc.w     $0E68,$0014,$000C   ; movs.w 12(a0),d0
               dc.w     $0E68,$1014,$0032   ; movs.w 50(a0),d1
               dc.w     $0E68,$2014,$0012   ; movs.w 18(a0),d2
               dc.w     $0E68,$3014,$002C   ; movs.w 44(a0),d3
               move.l   d0,d4
               add.l    d1,d0
               sub.l    d1,d4
               move.l   d2,d5
               add.l    d3,d2
               sub.l    d3,d5
               move.l   d0,d1
               add.l    d2,d0
               sub.l    d2,d1
               lsl.l    #8,d4
               lsl.l    #8,d5
               lsl.l    #8,d1
               lsl.l    #8,d0
               move.l   d4,e6
               move.l   d5,e9
               move.l   d1,e22
               move.l   d0,(a4)+
               dc.w     $0E68,$0014,$000E   ; movs.w 14(a0),d0
               dc.w     $0E68,$1014,$0030   ; movs.w 48(a0),d1
               dc.w     $0E68,$2014,$0010   ; movs.w 16(a0),d2
               dc.w     $0E68,$3014,$002E   ; movs.w 46(a0),d3
               move.l   d0,d4
               add.l    d1,d0
               sub.l    d1,d4
               move.l   d2,d5
               add.l    d3,d2
               sub.l    d3,d5
               move.l   d0,d1
               add.l    d2,d0
               sub.l    d2,d1
               lsl.l    #8,d4
               lsl.l    #8,d5
               lsl.l    #8,d1
               lsl.l    #8,d0
               move.l   d4,e7
               move.l   d5,e8
               move.l   d1,e23
               move.l   d0,(a4)+
               movem.l  (sp),d0-d7
               neg.l    d7
               add.l    d0,d7
               add.l    d0,d0
               sub.l    d7,d0
               neg.l    d6
               add.l    d1,d6
               add.l    d1,d1
               sub.l    d6,d1
               neg.l    d5
               add.l    d2,d5
               add.l    d2,d2
               sub.l    d5,d2
               neg.l    d4
               add.l    d3,d4
               add.l    d3,d3
               sub.l    d4,d3
               neg.l    d3
               add.l    d0,d3
               add.l    d0,d0
               sub.l    d3,d0
               neg.l    d2
               add.l    d1,d2
               add.l    d1,d1
               sub.l    d2,d1
               neg.l    d1
               add.l    d0,d1
               add.l    d0,d0
               sub.l    d1,d0
               dc.w     $4C1B,$0020        ; mac.l (a3)+ x d0 -> ACC0
               dc.w     $4C1B,$1031        ; mac.l (a3)+ x d1 -> ACC1
               dc.w     $4E7A,$081C        ; movec ACC0,d0
               dc.w     $4C1B,$3020        ; mac.l (a3)+ x d3 -> ACC0
               add.l    #32,d0
               dc.w     $4C1B,$2020        ; mac.l (a3)+ x d2 -> ACC0
               asr.l    #6,d0
               move.w   d0,512(a2)
               dc.w     $4E7A,$181D        ; movec ACC1,d1
               dc.w     $4C1B,$3031        ; mac.l (a3)+ x d3 -> ACC1
               add.l    #32,d1
               dc.w     $4C1B,$2031        ; mac.l (a3)+ x d2 -> ACC1
               asr.l    #6,d1
               move.w   d1,0(a1)
               neg.w    d1
               move.w   d1,0(a2)
               dc.w     $4E7A,$081C        ; movec ACC0,d0
               dc.w     $4C1B,$7020        ; mac.l (a3)+ x d7 -> ACC0
               add.l    #32,d0
               dc.w     $4C1B,$6020        ; mac.l (a3)+ x d6 -> ACC0
               asr.l    #6,d0
               dc.w     $4C1B,$5020        ; mac.l (a3)+ x d5 -> ACC0
               move.w   d0,256(a1)
               dc.w     $4C1B,$4020        ; mac.l (a3)+ x d4 -> ACC0
               neg.w    d0
               move.w   d0,768(a1)
               dc.w     $4E7A,$181D        ; movec ACC1,d1
               dc.w     $4C1B,$7031        ; mac.l (a3)+ x d7 -> ACC1
               add.l    #32,d1
               dc.w     $4C1B,$6031        ; mac.l (a3)+ x d6 -> ACC1
               asr.l    #6,d1
               dc.w     $4C1B,$5031        ; mac.l (a3)+ x d5 -> ACC1
               move.w   d1,256(a2)
               dc.w     $4C1B,$4031        ; mac.l (a3)+ x d4 -> ACC1
               move.w   d1,768(a2)
               dc.w     $4E7A,$081C        ; movec ACC0,d0
               dc.w     $4C1B,$7020        ; mac.l (a3)+ x d7 -> ACC0
               add.l    #32,d0
               dc.w     $4C1B,$6020        ; mac.l (a3)+ x d6 -> ACC0
               asr.l    #6,d0
               dc.w     $4C1B,$5020        ; mac.l (a3)+ x d5 -> ACC0
               move.w   d0,128(a1)
               dc.w     $4C1B,$4020        ; mac.l (a3)+ x d4 -> ACC0
               neg.w    d0
               move.w   d0,896(a1)
               dc.w     $4E7A,$181D        ; movec ACC1,d1
               dc.w     $4C1B,$7031        ; mac.l (a3)+ x d7 -> ACC1
               add.l    #32,d1
               dc.w     $4C1B,$6031        ; mac.l (a3)+ x d6 -> ACC1
               asr.l    #6,d1
               dc.w     $4C1B,$5031        ; mac.l (a3)+ x d5 -> ACC1
               move.w   d1,384(a1)
               dc.w     $4C1B,$4031        ; mac.l (a3)+ x d4 -> ACC1
               neg.w    d1
               move.w   d1,640(a1)
               dc.w     $4E7A,$081C        ; movec ACC0,d0
               dc.w     $4C1B,$0060        ; mac.l (a3)+ x e0 -> ACC0
               add.l    #32,d0
               dc.w     $4C1B,$1060        ; mac.l (a3)+ x e1 -> ACC0
               asr.l    #6,d0
               dc.w     $4C1B,$2060        ; mac.l (a3)+ x e2 -> ACC0
               move.w   d0,128(a2)
               dc.w     $4C1B,$3060        ; mac.l (a3)+ x e3 -> ACC0
               move.w   d0,896(a2)
               dc.w     $4C1B,$4060        ; mac.l (a3)+ x e4 -> ACC0
               dc.w     $4C1B,$5060        ; mac.l (a3)+ x e5 -> ACC0
               dc.w     $4C1B,$6060        ; mac.l (a3)+ x e6 -> ACC0
               dc.w     $4C1B,$7060        ; mac.l (a3)+ x e7 -> ACC0
               dc.w     $4E7A,$181D        ; movec ACC1,d1
               dc.w     $4C1B,$00A0        ; mac.l (a3)+ x e8 -> ACC0
               add.l    #32,d1
               dc.w     $4C1B,$10A0        ; mac.l (a3)+ x e9 -> ACC0
               asr.l    #6,d1
               dc.w     $4C1B,$20A0        ; mac.l (a3)+ x e10 -> ACC0
               move.w   d1,384(a2)
               dc.w     $4C1B,$30A0        ; mac.l (a3)+ x e11 -> ACC0
               move.w   d1,640(a2)
               dc.w     $4C1B,$40A0        ; mac.l (a3)+ x e12 -> ACC0
               dc.w     $4C1B,$50A0        ; mac.l (a3)+ x e13 -> ACC0
               dc.w     $4C1B,$60A0        ; mac.l (a3)+ x e14 -> ACC0
               dc.w     $4C1B,$70A0        ; mac.l (a3)+ x e15 -> ACC0
               dc.w     $4C1B,$0071        ; mac.l (a3)+ x e0 -> ACC1
               dc.w     $4C1B,$1071        ; mac.l (a3)+ x e1 -> ACC1
               dc.w     $4C1B,$2071        ; mac.l (a3)+ x e2 -> ACC1
               dc.w     $4C1B,$3071        ; mac.l (a3)+ x e3 -> ACC1
               dc.w     $4C1B,$4071        ; mac.l (a3)+ x e4 -> ACC1
               dc.w     $4C1B,$5071        ; mac.l (a3)+ x e5 -> ACC1
               dc.w     $4C1B,$6071        ; mac.l (a3)+ x e6 -> ACC1
               dc.w     $4C1B,$7071        ; mac.l (a3)+ x e7 -> ACC1
               dc.w     $4E7A,$081C        ; movec ACC0,d0
               dc.w     $4C1B,$00B1        ; mac.l (a3)+ x e8 -> ACC1
               add.l    #32,d0
               dc.w     $4C1B,$10B1        ; mac.l (a3)+ x e9 -> ACC1
               asr.l    #6,d0
               dc.w     $4C1B,$20B1        ; mac.l (a3)+ x e10 -> ACC1
               move.w   d0,32(a1)
               dc.w     $4C1B,$30B1        ; mac.l (a3)+ x e11 -> ACC1
               neg.w    d0
               dc.w     $4C1B,$40B1        ; mac.l (a3)+ x e12 -> ACC1
               move.w   d0,992(a1)
               dc.w     $4C1B,$50B1        ; mac.l (a3)+ x e13 -> ACC1
               dc.w     $4C1B,$60B1        ; mac.l (a3)+ x e14 -> ACC1
               dc.w     $4C1B,$70B1        ; mac.l (a3)+ x e15 -> ACC1
               dc.w     $4C1B,$0060        ; mac.l (a3)+ x e0 -> ACC0
               dc.w     $4C1B,$1060        ; mac.l (a3)+ x e1 -> ACC0
               dc.w     $4C1B,$2060        ; mac.l (a3)+ x e2 -> ACC0
               dc.w     $4C1B,$3060        ; mac.l (a3)+ x e3 -> ACC0
               dc.w     $4C1B,$4060        ; mac.l (a3)+ x e4 -> ACC0
               dc.w     $4C1B,$5060        ; mac.l (a3)+ x e5 -> ACC0
               dc.w     $4C1B,$6060        ; mac.l (a3)+ x e6 -> ACC0
               dc.w     $4C1B,$7060        ; mac.l (a3)+ x e7 -> ACC0
               dc.w     $4E7A,$181D        ; movec ACC1,d1
               dc.w     $4C1B,$00A0        ; mac.l (a3)+ x e8 -> ACC0
               add.l    #32,d1
               dc.w     $4C1B,$10A0        ; mac.l (a3)+ x e9 -> ACC0
               asr.l    #6,d1
               dc.w     $4C1B,$20A0        ; mac.l (a3)+ x e10 -> ACC0
               move.w   d1,96(a1)
               dc.w     $4C1B,$30A0        ; mac.l (a3)+ x e11 -> ACC0
               neg.w    d1
               dc.w     $4C1B,$40A0        ; mac.l (a3)+ x e12 -> ACC0
               move.w   d1,928(a1)
               dc.w     $4C1B,$50A0        ; mac.l (a3)+ x e13 -> ACC0
               dc.w     $4C1B,$60A0        ; mac.l (a3)+ x e14 -> ACC0
               dc.w     $4C1B,$70A0        ; mac.l (a3)+ x e15 -> ACC0
               dc.w     $4C1B,$0071        ; mac.l (a3)+ x e0 -> ACC1
               dc.w     $4C1B,$1071        ; mac.l (a3)+ x e1 -> ACC1
               dc.w     $4C1B,$2071        ; mac.l (a3)+ x e2 -> ACC1
               dc.w     $4C1B,$3071        ; mac.l (a3)+ x e3 -> ACC1
               dc.w     $4C1B,$4071        ; mac.l (a3)+ x e4 -> ACC1
               dc.w     $4C1B,$5071        ; mac.l (a3)+ x e5 -> ACC1
               dc.w     $4C1B,$6071        ; mac.l (a3)+ x e6 -> ACC1
               dc.w     $4C1B,$7071        ; mac.l (a3)+ x e7 -> ACC1
               dc.w     $4E7A,$081C        ; movec ACC0,d0
               dc.w     $4C1B,$00B1        ; mac.l (a3)+ x e8 -> ACC1
               add.l    #32,d0
               dc.w     $4C1B,$10B1        ; mac.l (a3)+ x e9 -> ACC1
               asr.l    #6,d0
               dc.w     $4C1B,$20B1        ; mac.l (a3)+ x e10 -> ACC1
               move.w   d0,160(a1)
               dc.w     $4C1B,$30B1        ; mac.l (a3)+ x e11 -> ACC1
               neg.w    d0
               dc.w     $4C1B,$40B1        ; mac.l (a3)+ x e12 -> ACC1
               move.w   d0,864(a1)
               dc.w     $4C1B,$50B1        ; mac.l (a3)+ x e13 -> ACC1
               dc.w     $4C1B,$60B1        ; mac.l (a3)+ x e14 -> ACC1
               dc.w     $4C1B,$70B1        ; mac.l (a3)+ x e15 -> ACC1
               dc.w     $4C1B,$0060        ; mac.l (a3)+ x e0 -> ACC0
               dc.w     $4C1B,$1060        ; mac.l (a3)+ x e1 -> ACC0
               dc.w     $4C1B,$2060        ; mac.l (a3)+ x e2 -> ACC0
               dc.w     $4C1B,$3060        ; mac.l (a3)+ x e3 -> ACC0
               dc.w     $4C1B,$4060        ; mac.l (a3)+ x e4 -> ACC0
               dc.w     $4C1B,$5060        ; mac.l (a3)+ x e5 -> ACC0
               dc.w     $4C1B,$6060        ; mac.l (a3)+ x e6 -> ACC0
               dc.w     $4C1B,$7060        ; mac.l (a3)+ x e7 -> ACC0
               dc.w     $4E7A,$181D        ; movec ACC1,d1
               dc.w     $4C1B,$00A0        ; mac.l (a3)+ x e8 -> ACC0
               add.l    #32,d1
               dc.w     $4C1B,$10A0        ; mac.l (a3)+ x e9 -> ACC0
               asr.l    #6,d1
               dc.w     $4C1B,$20A0        ; mac.l (a3)+ x e10 -> ACC0
               move.w   d1,224(a1)
               dc.w     $4C1B,$30A0        ; mac.l (a3)+ x e11 -> ACC0
               neg.w    d1
               dc.w     $4C1B,$40A0        ; mac.l (a3)+ x e12 -> ACC0
               move.w   d1,800(a1)
               dc.w     $4C1B,$50A0        ; mac.l (a3)+ x e13 -> ACC0
               dc.w     $4C1B,$60A0        ; mac.l (a3)+ x e14 -> ACC0
               dc.w     $4C1B,$70A0        ; mac.l (a3)+ x e15 -> ACC0
               dc.w     $4C1B,$0071        ; mac.l (a3)+ x e0 -> ACC1
               dc.w     $4C1B,$1071        ; mac.l (a3)+ x e1 -> ACC1
               dc.w     $4C1B,$2071        ; mac.l (a3)+ x e2 -> ACC1
               dc.w     $4C1B,$3071        ; mac.l (a3)+ x e3 -> ACC1
               dc.w     $4C1B,$4071        ; mac.l (a3)+ x e4 -> ACC1
               dc.w     $4C1B,$5071        ; mac.l (a3)+ x e5 -> ACC1
               dc.w     $4C1B,$6071        ; mac.l (a3)+ x e6 -> ACC1
               dc.w     $4C1B,$7071        ; mac.l (a3)+ x e7 -> ACC1
               dc.w     $4E7A,$081C        ; movec ACC0,d0
               dc.w     $4C1B,$00B1        ; mac.l (a3)+ x e8 -> ACC1
               add.l    #32,d0
               dc.w     $4C1B,$10B1        ; mac.l (a3)+ x e9 -> ACC1
               asr.l    #6,d0
               dc.w     $4C1B,$20B1        ; mac.l (a3)+ x e10 -> ACC1
               move.w   d0,288(a1)
               dc.w     $4C1B,$30B1        ; mac.l (a3)+ x e11 -> ACC1
               neg.w    d0
               dc.w     $4C1B,$40B1        ; mac.l (a3)+ x e12 -> ACC1
               move.w   d0,736(a1)
               dc.w     $4C1B,$50B1        ; mac.l (a3)+ x e13 -> ACC1
               dc.w     $4C1B,$60B1        ; mac.l (a3)+ x e14 -> ACC1
               dc.w     $4C1B,$70B1        ; mac.l (a3)+ x e15 -> ACC1
               dc.w     $4C1B,$0060        ; mac.l (a3)+ x e0 -> ACC0
               dc.w     $4C1B,$1060        ; mac.l (a3)+ x e1 -> ACC0
               dc.w     $4C1B,$2060        ; mac.l (a3)+ x e2 -> ACC0
               dc.w     $4C1B,$3060        ; mac.l (a3)+ x e3 -> ACC0
               dc.w     $4C1B,$4060        ; mac.l (a3)+ x e4 -> ACC0
               dc.w     $4C1B,$5060        ; mac.l (a3)+ x e5 -> ACC0
               dc.w     $4C1B,$6060        ; mac.l (a3)+ x e6 -> ACC0
               dc.w     $4C1B,$7060        ; mac.l (a3)+ x e7 -> ACC0
               dc.w     $4E7A,$181D        ; movec ACC1,d1
               dc.w     $4C1B,$00A0        ; mac.l (a3)+ x e8 -> ACC0
               add.l    #32,d1
               dc.w     $4C1B,$10A0        ; mac.l (a3)+ x e9 -> ACC0
               asr.l    #6,d1
               dc.w     $4C1B,$20A0        ; mac.l (a3)+ x e10 -> ACC0
               move.w   d1,352(a1)
               dc.w     $4C1B,$30A0        ; mac.l (a3)+ x e11 -> ACC0
               neg.w    d1
               dc.w     $4C1B,$40A0        ; mac.l (a3)+ x e12 -> ACC0
               move.w   d1,672(a1)
               dc.w     $4C1B,$50A0        ; mac.l (a3)+ x e13 -> ACC0
               dc.w     $4C1B,$60A0        ; mac.l (a3)+ x e14 -> ACC0
               dc.w     $4C1B,$70A0        ; mac.l (a3)+ x e15 -> ACC0
               dc.w     $4C1B,$0071        ; mac.l (a3)+ x e0 -> ACC1
               dc.w     $4C1B,$1071        ; mac.l (a3)+ x e1 -> ACC1
               dc.w     $4C1B,$2071        ; mac.l (a3)+ x e2 -> ACC1
               dc.w     $4C1B,$3071        ; mac.l (a3)+ x e3 -> ACC1
               dc.w     $4C1B,$4071        ; mac.l (a3)+ x e4 -> ACC1
               dc.w     $4C1B,$5071        ; mac.l (a3)+ x e5 -> ACC1
               dc.w     $4C1B,$6071        ; mac.l (a3)+ x e6 -> ACC1
               dc.w     $4C1B,$7071        ; mac.l (a3)+ x e7 -> ACC1
               dc.w     $4E7A,$081C        ; movec ACC0,d0
               dc.w     $4C1B,$00B1        ; mac.l (a3)+ x e8 -> ACC1
               add.l    #32,d0
               dc.w     $4C1B,$10B1        ; mac.l (a3)+ x e9 -> ACC1
               asr.l    #6,d0
               dc.w     $4C1B,$20B1        ; mac.l (a3)+ x e10 -> ACC1
               move.w   d0,416(a1)
               dc.w     $4C1B,$30B1        ; mac.l (a3)+ x e11 -> ACC1
               neg.w    d0
               dc.w     $4C1B,$40B1        ; mac.l (a3)+ x e12 -> ACC1
               move.w   d0,608(a1)
               dc.w     $4C1B,$50B1        ; mac.l (a3)+ x e13 -> ACC1
               dc.w     $4C1B,$60B1        ; mac.l (a3)+ x e14 -> ACC1
               dc.w     $4C1B,$70B1        ; mac.l (a3)+ x e15 -> ACC1
               dc.w     $4C1B,$0060        ; mac.l (a3)+ x e0 -> ACC0
               dc.w     $4C1B,$1060        ; mac.l (a3)+ x e1 -> ACC0
               dc.w     $4C1B,$2060        ; mac.l (a3)+ x e2 -> ACC0
               dc.w     $4C1B,$3060        ; mac.l (a3)+ x e3 -> ACC0
               dc.w     $4C1B,$4060        ; mac.l (a3)+ x e4 -> ACC0
               dc.w     $4C1B,$5060        ; mac.l (a3)+ x e5 -> ACC0
               dc.w     $4C1B,$6060        ; mac.l (a3)+ x e6 -> ACC0
               dc.w     $4C1B,$7060        ; mac.l (a3)+ x e7 -> ACC0
               dc.w     $4E7A,$181D        ; movec ACC1,d1
               dc.w     $4C1B,$00A0        ; mac.l (a3)+ x e8 -> ACC0
               add.l    #32,d1
               dc.w     $4C1B,$10A0        ; mac.l (a3)+ x e9 -> ACC0
               asr.l    #6,d1
               dc.w     $4C1B,$20A0        ; mac.l (a3)+ x e10 -> ACC0
               move.w   d1,480(a1)
               dc.w     $4C1B,$30A0        ; mac.l (a3)+ x e11 -> ACC0
               neg.w    d1
               dc.w     $4C1B,$40A0        ; mac.l (a3)+ x e12 -> ACC0
               move.w   d1,544(a1)
               dc.w     $4C1B,$50A0        ; mac.l (a3)+ x e13 -> ACC0
               dc.w     $4C1B,$60A0        ; mac.l (a3)+ x e14 -> ACC0
               dc.w     $4C1B,$70A0        ; mac.l (a3)+ x e15 -> ACC0
               dc.w     $4C1B,$0071        ; mac.l (a3)+ x e0 -> ACC1
               dc.w     $4C1B,$1071        ; mac.l (a3)+ x e1 -> ACC1
               dc.w     $4C1B,$2071        ; mac.l (a3)+ x e2 -> ACC1
               dc.w     $4C1B,$3071        ; mac.l (a3)+ x e3 -> ACC1
               dc.w     $4C1B,$4071        ; mac.l (a3)+ x e4 -> ACC1
               dc.w     $4C1B,$5071        ; mac.l (a3)+ x e5 -> ACC1
               dc.w     $4C1B,$6071        ; mac.l (a3)+ x e6 -> ACC1
               dc.w     $4C1B,$7071        ; mac.l (a3)+ x e7 -> ACC1
               dc.w     $4E7A,$081C        ; movec ACC0,d0
               dc.w     $4C1B,$00B1        ; mac.l (a3)+ x e8 -> ACC1
               add.l    #32,d0
               dc.w     $4C1B,$10B1        ; mac.l (a3)+ x e9 -> ACC1
               asr.l    #6,d0
               dc.w     $4C1B,$20B1        ; mac.l (a3)+ x e10 -> ACC1
               move.w   d0,32(a2)
               dc.w     $4C1B,$30B1        ; mac.l (a3)+ x e11 -> ACC1
               move.w   d0,992(a2)
               dc.w     $4C1B,$40B1        ; mac.l (a3)+ x e12 -> ACC1
               dc.w     $4C1B,$50B1        ; mac.l (a3)+ x e13 -> ACC1
               dc.w     $4C1B,$60B1        ; mac.l (a3)+ x e14 -> ACC1
               dc.w     $4C1B,$70B1        ; mac.l (a3)+ x e15 -> ACC1
               dc.w     $4C1B,$0060        ; mac.l (a3)+ x e0 -> ACC0
               dc.w     $4C1B,$1060        ; mac.l (a3)+ x e1 -> ACC0
               dc.w     $4C1B,$2060        ; mac.l (a3)+ x e2 -> ACC0
               dc.w     $4C1B,$3060        ; mac.l (a3)+ x e3 -> ACC0
               dc.w     $4C1B,$4060        ; mac.l (a3)+ x e4 -> ACC0
               dc.w     $4C1B,$5060        ; mac.l (a3)+ x e5 -> ACC0
               dc.w     $4C1B,$6060        ; mac.l (a3)+ x e6 -> ACC0
               dc.w     $4C1B,$7060        ; mac.l (a3)+ x e7 -> ACC0
               dc.w     $4E7A,$181D        ; movec ACC1,d1
               dc.w     $4C1B,$00A0        ; mac.l (a3)+ x e8 -> ACC0
               add.l    #32,d1
               dc.w     $4C1B,$10A0        ; mac.l (a3)+ x e9 -> ACC0
               asr.l    #6,d1
               dc.w     $4C1B,$20A0        ; mac.l (a3)+ x e10 -> ACC0
               move.w   d1,96(a2)
               dc.w     $4C1B,$30A0        ; mac.l (a3)+ x e11 -> ACC0
               move.w   d1,928(a2)
               dc.w     $4C1B,$40A0        ; mac.l (a3)+ x e12 -> ACC0
               dc.w     $4C1B,$50A0        ; mac.l (a3)+ x e13 -> ACC0
               dc.w     $4C1B,$60A0        ; mac.l (a3)+ x e14 -> ACC0
               dc.w     $4C1B,$70A0        ; mac.l (a3)+ x e15 -> ACC0
               dc.w     $4C1B,$0071        ; mac.l (a3)+ x e0 -> ACC1
               dc.w     $4C1B,$1071        ; mac.l (a3)+ x e1 -> ACC1
               dc.w     $4C1B,$2071        ; mac.l (a3)+ x e2 -> ACC1
               dc.w     $4C1B,$3071        ; mac.l (a3)+ x e3 -> ACC1
               dc.w     $4C1B,$4071        ; mac.l (a3)+ x e4 -> ACC1
               dc.w     $4C1B,$5071        ; mac.l (a3)+ x e5 -> ACC1
               dc.w     $4C1B,$6071        ; mac.l (a3)+ x e6 -> ACC1
               dc.w     $4C1B,$7071        ; mac.l (a3)+ x e7 -> ACC1
               dc.w     $4E7A,$081C        ; movec ACC0,d0
               dc.w     $4C1B,$00B1        ; mac.l (a3)+ x e8 -> ACC1
               add.l    #32,d0
               dc.w     $4C1B,$10B1        ; mac.l (a3)+ x e9 -> ACC1
               asr.l    #6,d0
               dc.w     $4C1B,$20B1        ; mac.l (a3)+ x e10 -> ACC1
               move.w   d0,160(a2)
               dc.w     $4C1B,$30B1        ; mac.l (a3)+ x e11 -> ACC1
               move.w   d0,864(a2)
               dc.w     $4C1B,$40B1        ; mac.l (a3)+ x e12 -> ACC1
               dc.w     $4C1B,$50B1        ; mac.l (a3)+ x e13 -> ACC1
               dc.w     $4C1B,$60B1        ; mac.l (a3)+ x e14 -> ACC1
               dc.w     $4C1B,$70B1        ; mac.l (a3)+ x e15 -> ACC1
               dc.w     $4C1B,$0060        ; mac.l (a3)+ x e0 -> ACC0
               dc.w     $4C1B,$1060        ; mac.l (a3)+ x e1 -> ACC0
               dc.w     $4C1B,$2060        ; mac.l (a3)+ x e2 -> ACC0
               dc.w     $4C1B,$3060        ; mac.l (a3)+ x e3 -> ACC0
               dc.w     $4C1B,$4060        ; mac.l (a3)+ x e4 -> ACC0
               dc.w     $4C1B,$5060        ; mac.l (a3)+ x e5 -> ACC0
               dc.w     $4C1B,$6060        ; mac.l (a3)+ x e6 -> ACC0
               dc.w     $4C1B,$7060        ; mac.l (a3)+ x e7 -> ACC0
               dc.w     $4E7A,$181D        ; movec ACC1,d1
               dc.w     $4C1B,$00A0        ; mac.l (a3)+ x e8 -> ACC0
               add.l    #32,d1
               dc.w     $4C1B,$10A0        ; mac.l (a3)+ x e9 -> ACC0
               asr.l    #6,d1
               dc.w     $4C1B,$20A0        ; mac.l (a3)+ x e10 -> ACC0
               move.w   d1,224(a2)
               dc.w     $4C1B,$30A0        ; mac.l (a3)+ x e11 -> ACC0
               move.w   d1,800(a2)
               dc.w     $4C1B,$40A0        ; mac.l (a3)+ x e12 -> ACC0
               dc.w     $4C1B,$50A0        ; mac.l (a3)+ x e13 -> ACC0
               dc.w     $4C1B,$60A0        ; mac.l (a3)+ x e14 -> ACC0
               dc.w     $4C1B,$70A0        ; mac.l (a3)+ x e15 -> ACC0
               dc.w     $4C1B,$0071        ; mac.l (a3)+ x e0 -> ACC1
               dc.w     $4C1B,$1071        ; mac.l (a3)+ x e1 -> ACC1
               dc.w     $4C1B,$2071        ; mac.l (a3)+ x e2 -> ACC1
               dc.w     $4C1B,$3071        ; mac.l (a3)+ x e3 -> ACC1
               dc.w     $4C1B,$4071        ; mac.l (a3)+ x e4 -> ACC1
               dc.w     $4C1B,$5071        ; mac.l (a3)+ x e5 -> ACC1
               dc.w     $4C1B,$6071        ; mac.l (a3)+ x e6 -> ACC1
               dc.w     $4C1B,$7071        ; mac.l (a3)+ x e7 -> ACC1
               dc.w     $4E7A,$081C        ; movec ACC0,d0
               dc.w     $4C1B,$00B1        ; mac.l (a3)+ x e8 -> ACC1
               add.l    #32,d0
               dc.w     $4C1B,$10B1        ; mac.l (a3)+ x e9 -> ACC1
               asr.l    #6,d0
               dc.w     $4C1B,$20B1        ; mac.l (a3)+ x e10 -> ACC1
               move.w   d0,288(a2)
               dc.w     $4C1B,$30B1        ; mac.l (a3)+ x e11 -> ACC1
               move.w   d0,736(a2)
               dc.w     $4C1B,$40B1        ; mac.l (a3)+ x e12 -> ACC1
               dc.w     $4C1B,$50B1        ; mac.l (a3)+ x e13 -> ACC1
               dc.w     $4C1B,$60B1        ; mac.l (a3)+ x e14 -> ACC1
               dc.w     $4C1B,$70B1        ; mac.l (a3)+ x e15 -> ACC1
               dc.w     $4C1B,$0060        ; mac.l (a3)+ x e0 -> ACC0
               dc.w     $4C1B,$1060        ; mac.l (a3)+ x e1 -> ACC0
               dc.w     $4C1B,$2060        ; mac.l (a3)+ x e2 -> ACC0
               dc.w     $4C1B,$3060        ; mac.l (a3)+ x e3 -> ACC0
               dc.w     $4C1B,$4060        ; mac.l (a3)+ x e4 -> ACC0
               dc.w     $4C1B,$5060        ; mac.l (a3)+ x e5 -> ACC0
               dc.w     $4C1B,$6060        ; mac.l (a3)+ x e6 -> ACC0
               dc.w     $4C1B,$7060        ; mac.l (a3)+ x e7 -> ACC0
               dc.w     $4E7A,$181D        ; movec ACC1,d1
               dc.w     $4C1B,$00A0        ; mac.l (a3)+ x e8 -> ACC0
               add.l    #32,d1
               dc.w     $4C1B,$10A0        ; mac.l (a3)+ x e9 -> ACC0
               asr.l    #6,d1
               dc.w     $4C1B,$20A0        ; mac.l (a3)+ x e10 -> ACC0
               move.w   d1,352(a2)
               dc.w     $4C1B,$30A0        ; mac.l (a3)+ x e11 -> ACC0
               move.w   d1,672(a2)
               dc.w     $4C1B,$40A0        ; mac.l (a3)+ x e12 -> ACC0
               dc.w     $4C1B,$50A0        ; mac.l (a3)+ x e13 -> ACC0
               dc.w     $4C1B,$60A0        ; mac.l (a3)+ x e14 -> ACC0
               dc.w     $4C1B,$70A0        ; mac.l (a3)+ x e15 -> ACC0
               dc.w     $4C1B,$0071        ; mac.l (a3)+ x e0 -> ACC1
               dc.w     $4C1B,$1071        ; mac.l (a3)+ x e1 -> ACC1
               dc.w     $4C1B,$2071        ; mac.l (a3)+ x e2 -> ACC1
               dc.w     $4C1B,$3071        ; mac.l (a3)+ x e3 -> ACC1
               dc.w     $4C1B,$4071        ; mac.l (a3)+ x e4 -> ACC1
               dc.w     $4C1B,$5071        ; mac.l (a3)+ x e5 -> ACC1
               dc.w     $4C1B,$6071        ; mac.l (a3)+ x e6 -> ACC1
               dc.w     $4C1B,$7071        ; mac.l (a3)+ x e7 -> ACC1
               dc.w     $4E7A,$081C        ; movec ACC0,d0
               dc.w     $4C1B,$00B1        ; mac.l (a3)+ x e8 -> ACC1
               add.l    #32,d0
               dc.w     $4C1B,$10B1        ; mac.l (a3)+ x e9 -> ACC1
               asr.l    #6,d0
               dc.w     $4C1B,$20B1        ; mac.l (a3)+ x e10 -> ACC1
               move.w   d0,416(a2)
               dc.w     $4C1B,$30B1        ; mac.l (a3)+ x e11 -> ACC1
               move.w   d0,608(a2)
               dc.w     $4C1B,$40B1        ; mac.l (a3)+ x e12 -> ACC1
               dc.w     $4C1B,$50B1        ; mac.l (a3)+ x e13 -> ACC1
               dc.w     $4C1B,$60B1        ; mac.l (a3)+ x e14 -> ACC1
               dc.w     $4C1B,$70B1        ; mac.l (a3)+ x e15 -> ACC1
               dc.w     $4C1B,$00E0        ; mac.l (a3)+ x e16 -> ACC0
               dc.w     $4C1B,$10E0        ; mac.l (a3)+ x e17 -> ACC0
               dc.w     $4C1B,$20E0        ; mac.l (a3)+ x e18 -> ACC0
               dc.w     $4C1B,$30E0        ; mac.l (a3)+ x e19 -> ACC0
               dc.w     $4C1B,$40E0        ; mac.l (a3)+ x e20 -> ACC0
               dc.w     $4C1B,$50E0        ; mac.l (a3)+ x e21 -> ACC0
               dc.w     $4C1B,$60E0        ; mac.l (a3)+ x e22 -> ACC0
               dc.w     $4C1B,$70E0        ; mac.l (a3)+ x e23 -> ACC0
               dc.w     $4E7A,$181D        ; movec ACC1,d1
               dc.w     $4C1B,$00F1        ; mac.l (a3)+ x e16 -> ACC1
               add.l    #32,d1
               dc.w     $4C1B,$10F1        ; mac.l (a3)+ x e17 -> ACC1
               asr.l    #6,d1
               dc.w     $4C1B,$20F1        ; mac.l (a3)+ x e18 -> ACC1
               move.w   d1,480(a2)
               dc.w     $4C1B,$30F1        ; mac.l (a3)+ x e19 -> ACC1
               move.w   d1,544(a2)
               dc.w     $4C1B,$40F1        ; mac.l (a3)+ x e20 -> ACC1
               dc.w     $4C1B,$50F1        ; mac.l (a3)+ x e21 -> ACC1
               dc.w     $4C1B,$60F1        ; mac.l (a3)+ x e22 -> ACC1
               dc.w     $4C1B,$70F1        ; mac.l (a3)+ x e23 -> ACC1
               dc.w     $4E7A,$081C        ; movec ACC0,d0
               dc.w     $4C1B,$00E0        ; mac.l (a3)+ x e16 -> ACC0
               add.l    #32,d0
               dc.w     $4C1B,$10E0        ; mac.l (a3)+ x e17 -> ACC0
               asr.l    #6,d0
               dc.w     $4C1B,$20E0        ; mac.l (a3)+ x e18 -> ACC0
               move.w   d0,64(a1)
               dc.w     $4C1B,$30E0        ; mac.l (a3)+ x e19 -> ACC0
               neg.w    d0
               dc.w     $4C1B,$40E0        ; mac.l (a3)+ x e20 -> ACC0
               move.w   d0,960(a1)
               dc.w     $4C1B,$50E0        ; mac.l (a3)+ x e21 -> ACC0
               dc.w     $4C1B,$60E0        ; mac.l (a3)+ x e22 -> ACC0
               dc.w     $4C1B,$70E0        ; mac.l (a3)+ x e23 -> ACC0
               dc.w     $4E7A,$181D        ; movec ACC1,d1
               dc.w     $4C1B,$00F1        ; mac.l (a3)+ x e16 -> ACC1
               add.l    #32,d1
               dc.w     $4C1B,$10F1        ; mac.l (a3)+ x e17 -> ACC1
               asr.l    #6,d1
               dc.w     $4C1B,$20F1        ; mac.l (a3)+ x e18 -> ACC1
               move.w   d1,192(a1)
               dc.w     $4C1B,$30F1        ; mac.l (a3)+ x e19 -> ACC1
               neg.w    d1
               dc.w     $4C1B,$40F1        ; mac.l (a3)+ x e20 -> ACC1
               move.w   d1,832(a1)
               dc.w     $4C1B,$50F1        ; mac.l (a3)+ x e21 -> ACC1
               dc.w     $4C1B,$60F1        ; mac.l (a3)+ x e22 -> ACC1
               dc.w     $4C1B,$70F1        ; mac.l (a3)+ x e23 -> ACC1
               dc.w     $4E7A,$081C        ; movec ACC0,d0
               dc.w     $4C1B,$00E0        ; mac.l (a3)+ x e16 -> ACC0
               add.l    #32,d0
               dc.w     $4C1B,$10E0        ; mac.l (a3)+ x e17 -> ACC0
               asr.l    #6,d0
               dc.w     $4C1B,$20E0        ; mac.l (a3)+ x e18 -> ACC0
               move.w   d0,320(a1)
               dc.w     $4C1B,$30E0        ; mac.l (a3)+ x e19 -> ACC0
               neg.w    d0
               dc.w     $4C1B,$40E0        ; mac.l (a3)+ x e20 -> ACC0
               move.w   d0,704(a1)
               dc.w     $4C1B,$50E0        ; mac.l (a3)+ x e21 -> ACC0
               dc.w     $4C1B,$60E0        ; mac.l (a3)+ x e22 -> ACC0
               dc.w     $4C1B,$70E0        ; mac.l (a3)+ x e23 -> ACC0
               dc.w     $4E7A,$181D        ; movec ACC1,d1
               dc.w     $4C1B,$00F1        ; mac.l (a3)+ x e16 -> ACC1
               add.l    #32,d1
               dc.w     $4C1B,$10F1        ; mac.l (a3)+ x e17 -> ACC1
               asr.l    #6,d1
               dc.w     $4C1B,$20F1        ; mac.l (a3)+ x e18 -> ACC1
               move.w   d1,448(a1)
               dc.w     $4C1B,$30F1        ; mac.l (a3)+ x e19 -> ACC1
               neg.w    d1
               dc.w     $4C1B,$40F1        ; mac.l (a3)+ x e20 -> ACC1
               move.w   d1,576(a1)
               dc.w     $4C1B,$50F1        ; mac.l (a3)+ x e21 -> ACC1
               dc.w     $4C1B,$60F1        ; mac.l (a3)+ x e22 -> ACC1
               dc.w     $4C1B,$70F1        ; mac.l (a3)+ x e23 -> ACC1
               dc.w     $4E7A,$081C        ; movec ACC0,d0
               dc.w     $4C1B,$00E0        ; mac.l (a3)+ x e16 -> ACC0
               add.l    #32,d0
               dc.w     $4C1B,$10E0        ; mac.l (a3)+ x e17 -> ACC0
               asr.l    #6,d0
               dc.w     $4C1B,$20E0        ; mac.l (a3)+ x e18 -> ACC0
               move.w   d0,64(a2)
               dc.w     $4C1B,$30E0        ; mac.l (a3)+ x e19 -> ACC0
               move.w   d0,960(a2)
               dc.w     $4C1B,$40E0        ; mac.l (a3)+ x e20 -> ACC0
               dc.w     $4C1B,$50E0        ; mac.l (a3)+ x e21 -> ACC0
               dc.w     $4C1B,$60E0        ; mac.l (a3)+ x e22 -> ACC0
               dc.w     $4C1B,$70E0        ; mac.l (a3)+ x e23 -> ACC0
               dc.w     $4E7A,$181D        ; movec ACC1,d1
               dc.w     $4C1B,$00F1        ; mac.l (a3)+ x e16 -> ACC1
               add.l    #32,d1
               dc.w     $4C1B,$10F1        ; mac.l (a3)+ x e17 -> ACC1
               asr.l    #6,d1
               dc.w     $4C1B,$20F1        ; mac.l (a3)+ x e18 -> ACC1
               move.w   d1,192(a2)
               dc.w     $4C1B,$30F1        ; mac.l (a3)+ x e19 -> ACC1
               move.w   d1,832(a2)
               dc.w     $4C1B,$40F1        ; mac.l (a3)+ x e20 -> ACC1
               dc.w     $4C1B,$50F1        ; mac.l (a3)+ x e21 -> ACC1
               dc.w     $4C1B,$60F1        ; mac.l (a3)+ x e22 -> ACC1
               dc.w     $4C1B,$70F1        ; mac.l (a3)+ x e23 -> ACC1
               dc.w     $4E7A,$081C        ; movec ACC0,d0
               add.l    #32,d0
               asr.l    #6,d0
               move.w   d0,320(a2)
               move.w   d0,704(a2)
               nop
               dc.w     $4E7A,$181D        ; movec ACC1,d1
               add.l    #32,d1
               asr.l    #6,d1
               move.w   d1,448(a2)
               move.w   d1,576(a2)
               clr.w    512(a1)
               lea      32(sp),sp
               movem.l  (sp)+,d2-d7/a3-a4
               rts
               cnop     0,4
fbmac_c
               dc.l     -1073741824,759234560,410896780,-991977210
               dc.l     -992004492,-410919174,596528443,-1053089231
               dc.l     209459862,892753757,209473593,-596524381
               dc.l     892743162,-1053086013,-892774913,209459066
               dc.l     1053095508,596565297,-1053109503,-892799224
               dc.l     -596516112,-209484341,721071469,-862399267
               dc.l     -551994770,970614353,361728784,-1041495695
               dc.l     -157545883,1072413421,-52677021,-1062105614
               dc.l     260870572,1010937114,-459057994,-920962091
               dc.l     639568139,795680885,639619103,-1010931827
               dc.l     -52689082,1041517904,-551986922,-721023084
               dc.l     970621253,157538191,-1062093219,459078271
               dc.l     795562035,-920953520,-260893960,1072388012
               dc.l     -361768915,-862294840,552007939,-1072399140
               dc.l     459044630,639595357,-1062075903,361718186
               dc.l     721070782,-1041534492,260888702,795564012
               dc.l     -1010934040,157539623,862415000,-970577794
               dc.l     52614968,921044175,459078807,-1041509296
               dc.l     862386855,-52690501,-795560526,1062055390
               dc.l     -551978084,-361719229,1010954412,-920973690
               dc.l     157541242,721039360,-1072412776,639662755
               dc.l     260859850,-970542928,361729832,-920930559
               dc.l     1062053797,-721057246,52678804,639594189
               dc.l     -1041514372,970628062,-459074389,-260898875
               dc.l     862395230,-1072413033,795564923,-157456384
               dc.l     -552025607,1011010766,260895299,-721043925
               dc.l     1010904411,-1062083090,862408545,-459039961
               dc.l     -52676010,551999226,-920963306,1072418622
               dc.l     -970617268,639617627,-157547534,-361657209
               dc.l     795516595,-1041491996,157549791,-459062830
               dc.l     721031885,-920946215,1041528540,-1072360795
               dc.l     1010938154,-862418425,639616806,-361724135
               dc.l     52675841,260900003,-552002428,795584624
               dc.l     -970637431,1062122085,52685142,-157542038
               dc.l     260874658,-361719234,459066049,-551966291
               dc.l     639603183,-721064662,795577721,-862420136
               dc.l     920926324,-970614158,1010947159,-1041475271
               dc.l     1062074740,-1072414344,-795581038,639596613
               dc.l     920934813,-459055619,-1010959526,260881478
               dc.l     1062099922,-52653090,-1072462848,-157565643
               dc.l     1041542625,361746733,-970666499,-551936558
               dc.l     862463154,720973117,-862432721,361705637
               dc.l     1072403057,260923425,-920987061,-795555187
               dc.l     459090505,1062130646,157519913,-970643936
               dc.l     -721065619,551977633,1041559284,52761620
               dc.l     -1010947845,-639803411,-920977174,52668137
               dc.l     970619407,862447745,-157578961,-1010912033
               dc.l     -795567437,260873697,1041576796,721096041
               dc.l     -361754205,-1062114090,-639604573,459106778
               dc.l     1072438453,551878127,-970652528,-260909890
               dc.l     639614821,1072440343,721059920,-157514070
               dc.l     -920975863,-1010984281,-361711875,551999398
               dc.l     1062094791,795612788,-52708993,-862344273
               dc.l     -1041557955,-459271521,-1010978616,-552016209
               dc.l     157570392,795574394,1072436747,862409740
               dc.l     260883476,-459069335,-970660361,-1041581309
               dc.l     -639593701,52688486,721086861,1062094672
               dc.l     920944708,361572345,-1041568417,-795588575
               dc.l     -361703960,157540118,639624393,970597212
               dc.l     1072444996,920983176,552003400,52701858
               dc.l     -459088672,-862416866,-1062116459,-1010975209
               dc.l     -721106268,-261087871,-1062126345,-970639979
               dc.l     -795547026,-552012726,-260885145,52659267
               dc.l     361755726,639621212,862440622,1010972162
               dc.l     1072441844,1041551656,920969768,721032138
               dc.l     459008436,157371973,-1072455098,-1062099705
               dc.l     -1041529152,-1010964889,-970638289,-920961242
               dc.l     -862411275,-795588034,-721079637,-639654821
               dc.l     -551992059,-459096129,-361727808,-260988509
               dc.l     -157570260,-52871424,681150095,-946923695
               dc.l     -311681048,1068539196,-105232751,-1027464091
               dc.l     506147812,829985907,506141402,-1068529741
               dc.l     681124771,311674763,-1027468224,829991850
               dc.l     105261950,-946932223,311680831,-829978508
               dc.l     1068495189,-946933450,506139500,105254473
               dc.l     -681144809,1027486918,105241814,-311678892
               dc.l     506118461,-681157167,829986553,-946904948
               dc.l     1027479022,-1068553132,-829987548,506134142
               dc.l     1027455312,-105217744,-1068569553,-311689182
               dc.l     946956746,681207405,-946933696,-105261185
               dc.l     829986595,1027518820,311664204,-681136495
               dc.l     -1068565926,-506183501,-1027487540,-681181723
               dc.l     -105219553,506149738,946949786,1068555322
               dc.l     830010739,311704928,-1068553265,-1027500894
               dc.l     -946911062,-830016436,-681161919,-506178493
               dc.l     -311663248,-105248258,0
