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

;               XDEF     @MPEGSUBB_config ; #2
;               XDEF     _MPEGSUBB_config ; #2

               section  .text,code         ; merged with the C code: one hunk (see Makefile)

INT_FACTOR     equ      14

ALIAS_BITS     equ      15

;
; ALIAS_U bu,csi,bd,cai,<tmp reg>,<reg>
; performs: (bu * csi) - (bd * cai) -> <reg>
; <tmp reg> is used for calculation
; d6 must be set to ALIAS_BITS
;
ALIAS_U        MACRO
               move.w   \1,\6
               muls.w   \2,\6
               move.w   \3,\5
               muls.w   \4,\5
               sub.l    \5,\6
               asr.l    d6,\6
               ENDM
;
; ALIAS_D bd,csi,bu,cai,<tmp reg>,<reg>
; performs: (bd * csi) + (bu * cai) -> <reg>
; <tmp reg> is used for calculation
; d6 must be set to ALIAS_BITS
;
ALIAS_D        MACRO
               move.w   \1,\6
               muls.w   \2,\6
               move.w   \3,\5
               muls.w   \4,\5
               add.l    \5,\6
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

